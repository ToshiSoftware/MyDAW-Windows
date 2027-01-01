// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ARAClipHost.h"
#include "ARAClipEditor.h"
#include "ARAWatchdog.h"
#include "PluginCatalog.h"
#include "TimeStretch.h"
#include "../Models/AppSettings.h"
#include "../Models/BinaryPlist.h"
#include "../Models/Localization.h"
#include "../Models/SafeFile.h"
#include "../Platform/ProcessUtils.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <cmath>
#include <set>
#include <thread>

namespace mydaw
{
// ARAPlugin ------------------------------------------------------------------------------

const std::vector<ARAPlugin>& ARAPlugin::all()
{
    static const std::vector<ARAPlugin> plugins { { "celemony.melodyne", "Melodyne" } };
    return plugins;
}

const ARAPlugin* ARAPlugin::find (const juce::String& id)
{
    for (const auto& plugin : all())
        if (plugin.id == id)
            return &plugin;
    return nullptr;
}

juce::String ARAPlugin::nameOf (const juce::String& id)
{
    const auto* plugin = find (id);
    return plugin != nullptr ? plugin->name : id;
}

// ARAError -------------------------------------------------------------------------------

ARAError ARAError::notAvailable (const juce::String& plugin) { return ARAError (trFormat ("%@ could not be opened.", { plugin })); }
ARAError ARAError::notLicensed (const juce::String& plugin) { return ARAError (trFormat ("%@ can't be used on this PC because its license is not activated.", { plugin })); }
ARAError ARAError::failed (const juce::String& plugin) { return ARAError (trFormat ("%@ could not process the recording.", { plugin })); }
ARAError ARAError::stopped (const juce::String& plugin) { return ARAError (trFormat ("%@ stopped responding. It is not used again until MyDAW is restarted.", { plugin })); }

// ARADocument ------------------------------------------------------------------------------

namespace
{
ara::Document* opened (const ARAPlugin& plugin, ara::MakeInstance makeInstance)
{
    auto* document = ara::openDocument (std::move (makeInstance));
    if (document == nullptr)
        throw ARAError::notAvailable (plugin.name);
    return document;
}

/** What a plug-in found in a recording, in Recordings\ARA: saves analysing it
    again, and keeps corrections of the detected notes. The same file as the
    Mac version's. */
struct AnalysisFile
{
    juce::String archiveID, objectID;
    juce::int64 frames = 0;   // length of the recording
    juce::MemoryBlock archive;

    static std::optional<AnalysisFile> read (const juce::File& file)
    {
        juce::MemoryBlock bytes;
        if (! file.existsAsFile() || ! file.loadFileAsData (bytes))
            return std::nullopt;
        const auto content = BinaryPlist::read (bytes);
        if (! content)
            return std::nullopt;
        const auto frameCount = content->getProperty ("frames", {});
        const auto stored = content->getProperty ("archive", {});
        const auto* archive = stored.getBinaryData();
        if (archive == nullptr || archive->isEmpty() || ! (frameCount.isInt() || frameCount.isInt64()))
            return std::nullopt;
        return AnalysisFile { content->getProperty ("archiveID", {}).toString(), content->getProperty ("objectID", {}).toString(),
                              (juce::int64) frameCount, *archive };
    }

    bool write (const juce::File& file) const
    {
        auto* content = new juce::DynamicObject();
        const juce::var holder (content);
        content->setProperty ("archive", juce::var (archive));
        content->setProperty ("archiveID", archiveID);
        content->setProperty ("frames", frames);
        content->setProperty ("objectID", objectID);
        const auto bytes = BinaryPlist::write (holder);
        file.getParentDirectory().createDirectory();
        juce::TemporaryFile part (file);
        return part.getFile().replaceWithData (bytes.getData(), bytes.getSize()) && part.overwriteTargetFileWithTemporary();
    }
};
} // namespace

ARADocument::ARADocument (const ARAPlugin& p, ara::MakeInstance makeInstance)
    : plugin (p), host (opened (p, std::move (makeInstance))), archiveID (ara::archiveID (host))
{
}

juce::File ARADocument::analysisFile (const juce::File& recording, const juce::File& folder) const
{
    return folder.getChildFile (recording.getFileNameWithoutExtension() + "." + plugin.id + ".araanalysis");
}

void ARADocument::prepare (const juce::File& recording, const juce::File& folder)
{
    const auto key = recording.getFullPathName();
    if (sources.count (key) > 0)
        return;
    Source source;
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (recording));
        if (reader == nullptr || reader->lengthInSamples <= 0 || ! (reader->sampleRate > 0.0))
            throw ARAError::failed (plugin.name);
        if (reader->numChannels > 2)
            throw ARAError (trFormat ("%@ has more than two channels.", { recording.getFileName() }));
        source.frames = reader->lengthInSamples;
        source.sampleRate = reader->sampleRate;
        source.channels = (int) reader->numChannels;
    }
    source.objectID = juce::Uuid().toDashedString().toUpperCase();
    source.host = ara::addSource (host, recording, source.objectID, source.frames, source.sampleRate, source.channels);
    if (source.host == nullptr)
        throw ARAError::failed (plugin.name);
    if (const auto saved = AnalysisFile::read (analysisFile (recording, folder));
        saved && saved->frames == source.frames && ara::canRead (host, saved->archiveID))
        source.isSaved = ara::restoreSource (source.host, saved->archive, saved->archiveID, saved->objectID);
    sources[key] = source;
    if (ara::analysisProgress (source.host) < 1.0)
        ara::startAnalysis (source.host);
}

double ARADocument::progress (const juce::File& recording) const
{
    const auto found = sources.find (recording.getFullPathName());
    return found != sources.end() ? ara::analysisProgress (found->second.host) : 1.0;
}

void ARADocument::saveAnalysis (const juce::File& recording, const juce::File& folder)
{
    const auto found = sources.find (recording.getFullPathName());
    if (found == sources.end() || found->second.isSaved)
        return;
    auto& source = found->second;
    AnalysisFile file { archiveID, source.objectID, source.frames, {} };
    if (! ara::storeSource (source.host, file.archive))
        return;
    source.isSaved = file.write (analysisFile (recording, folder));
    if (! source.isSaved)
        juce::Logger::writeToLog ("Could not save the analysis of " + recording.getFullPathName());
}

ara::Modification* ARADocument::addModification (const juce::File& recording)
{
    const auto found = sources.find (recording.getFullPathName());
    return found != sources.end() ? ara::addModification (found->second.host, recording.getFileName(), juce::Uuid().toDashedString().toUpperCase()) : nullptr;
}

std::optional<ClipARAEdit> ARADocument::edit (ara::Modification* modification) const
{
    juce::MemoryBlock stored;
    if (! ara::storeModification (modification, stored))
        return std::nullopt;
    return ClipARAEdit (plugin.id, archiveID, ara::objectID (modification), std::move (stored));
}

bool ARADocument::restore (const ClipARAEdit& edit, ara::Modification* modification)
{
    return ara::restoreModification (modification, edit.archive(), edit.archiveID(), edit.objectID());
}

void ARADocument::withRenderer (const ARARenderJob& job, const std::function<void (ara::Renderer*, double, int)>& body)
{
    auto* modification = addModification (job.original);
    if (modification == nullptr)
        throw ARAError::failed (plugin.name);
    const struct Remove
    {
        ara::Modification* modification;
        ~Remove() { ara::removeModification (modification); }   // its renderer with it
    } whenDone { modification };
    auto* renderer = restore (job.edit, modification) ? ara::makeRenderer (modification, job.start, job.duration) : nullptr;
    if (renderer == nullptr)
        throw ARAError::failed (plugin.name);
    const auto& source = sources.at (job.original.getFullPathName());
    body (renderer, source.sampleRate, source.channels);
}

bool ARADocument::close()
{
    if (! ara::closeDocument (host))
        return false;
    sources.clear();
    return true;
}

// ARAClipHost --------------------------------------------------------------------------------

namespace ARAClipHost
{
double patience = 60.0, cancelPatience = 3.0;

namespace
{
PluginCatalog* pluginCatalog = nullptr;
std::map<juce::String, std::unique_ptr<ARADocument>> documents;
/** Not tried again until another project is opened. */
std::set<juce::String> unavailable;

/** Those that threw an exception or hung, kept with all they hold, and their
    plug-ins, not used again until MyDAW is restarted. */
std::vector<std::unique_ptr<ARADocument>>& broken()
{
    static auto* kept = new std::vector<std::unique_ptr<ARADocument>>;   // never destroyed
    return *kept;
}

bool isBroken (const juce::String& id)
{
    return std::any_of (broken().begin(), broken().end(), [&] (const auto& d) { return d->plugin.id == id; });
}

void setAsideBroken()
{
    for (auto it = documents.begin(); it != documents.end();)
        if (it->second->isBroken())
        {
            broken().push_back (std::move (it->second));
            it = documents.erase (it);
        }
        else
            ++it;
}

/** The installed VST3 of that name. */
const TrackPluginDescriptor* installed (const juce::String& name)
{
    if (pluginCatalog != nullptr)
        for (const auto& p : pluginCatalog->available())
            if (p.kind == "VST3" && p.name == name)
                return &p;
    return nullptr;
}

} // namespace

/** What the plug-in's file holds is read once. */
ara::MakeInstance instanceMaker (const juce::String& pluginName)
{
    const auto* descriptor = installed (pluginName);
    if (descriptor == nullptr)
        return [] { return std::unique_ptr<juce::AudioPluginInstance>(); };
    const auto format = std::make_shared<juce::VST3PluginFormat>();
    const auto description = std::make_shared<juce::PluginDescription>();
    return [format, description, path = pluginCatalog->locate (*descriptor).getFullPathName(), name = pluginName]
    {
        if (description->name.isEmpty())
        {
            juce::OwnedArray<juce::PluginDescription> found;
            format->findAllTypesForFile (found, path);
            for (const auto* type : found)
                if (type->name == name)
                    *description = *type;
        }
        juce::String error;
        auto instance = description->name.isNotEmpty() ? format->createInstanceFromDescription (*description, 48000.0, 512, error) : nullptr;
        if (instance == nullptr)
            juce::Logger::writeToLog ("ARA: " + name + " could not be loaded. " + error);
        return instance;
    };
}

namespace
{
ARADocument& documentFor (const juce::String& id)
{
    setAsideBroken();
    if (! isOn())
        throw ARAError::notAvailable (ARAPlugin::nameOf (id));
    if (isBroken (id))
        throw ARAError::stopped (ARAPlugin::nameOf (id));
    if (const auto found = documents.find (id); found != documents.end())
        return *found->second;
    const auto* plugin = ARAPlugin::find (id);
    if (unavailable.count (id) > 0 || plugin == nullptr || installed (plugin->name) == nullptr)
        throw ARAError::notAvailable (ARAPlugin::nameOf (id));
    try
    {
        ARAWatchdog::instance().start (plugin->name);
        return *(documents[id] = std::make_unique<ARADocument> (*plugin, instanceMaker (plugin->name)));
    }
    catch (...)
    {
        documents.erase (id);
        unavailable.insert (id);
        throw;
    }
}

double now() { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

/** Runs out when nothing moves for patience. */
class Patience
{
public:
    bool isOver (double progress)
    {
        const double time = now();
        if (! juce::exactlyEqual (progress, last))
        {
            last = progress;
            since = time;
        }
        return time - since > patience;
    }

private:
    double last = -1.0, since = now();
};

/** The file being written, filled on the rendering thread. */
struct Output
{
    std::unique_ptr<juce::AudioFormatWriter> writer;
    std::atomic<juce::int64> written { 0 };
    std::atomic<bool> isCancelled { false }, isDone { false }, isComplete { false }, hasFailedToWrite { false };
};

void write (const ARARenderJob& job, ara::Renderer* renderer, double sampleRate, int channels, ARADocument& document,
            const std::function<void (Output&, juce::int64 frames)>& wait)
{
    const auto fail = [] (const juce::File& file) { return ARAError (file.getFullPathName()); };
    job.destination.getParentDirectory().createDirectory();
    const auto frames = std::max<juce::int64> (1, (juce::int64) std::round (job.duration * sampleRate));
    // Named when complete: a file under its final name is a whole one.
    const auto part = job.destination.getSiblingFile (job.destination.getFileNameWithoutExtension() + ".part.wav");
    part.deleteFile();
    const struct Delete
    {
        const juce::File& file;
        ~Delete() { file.deleteFile(); }
    } whenDone { part };
    // Shared with the thread, which a plug-in that hangs never lets go.
    const auto output = std::make_shared<Output>();
    {
        std::unique_ptr<juce::OutputStream> stream = part.createOutputStream();
        if (stream != nullptr)
            // Float: edited peaks can pass 0 dB.
            output->writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions()
                .withSampleRate (sampleRate).withNumChannels (channels).withBitsPerSample (32)
                .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    }
    if (output->writer == nullptr)
        throw fail (part);
    std::thread thread ([output, renderer, frames]
    {
        output->isComplete = ara::render (renderer, frames, [&] (const float* const* samples, int count)
        {
            if (output->isCancelled)
                return false;
            if (! output->writer->writeFromFloatArrays (samples, (int) output->writer->getNumChannels(), count))
            {
                output->hasFailedToWrite = true;
                return false;
            }
            output->written += count;
            return true;
        });
        output->isDone = true;
    });
    try
    {
        wait (*output, frames);
    }
    catch (...)
    {
        // The renderer goes only once its thread has left it.
        output->isCancelled = true;
        const double end = now() + cancelPatience;
        while (! output->isDone)
        {
            if (now() > end)
            {
                ara::abandon (document.host);
                thread.detach();
                throw ARAError::stopped (document.plugin.name);
            }
            // The thread may itself wait in the plug-in for its windows' messages.
            ProcessUtils::dispatchPluginMessages();
            juce::Thread::sleep (1);
        }
        thread.join();
        output->writer.reset();
        throw;
    }
    thread.join();
    output->writer.reset();
    if (output->hasFailedToWrite)
        throw fail (part);
    if (! output->isComplete)
        throw ARAError::failed (document.plugin.name);
    // What a full disk refused at closing shows only in the length.
    if (! hasLength (part, frames) || ! moveIntoPlace (part, job.destination))
        throw fail (job.destination);
}
} // namespace

void setCatalog (PluginCatalog* catalog) { pluginCatalog = catalog; }

bool isInstalled (const ARAPlugin& plugin) { return installed (plugin.name) != nullptr; }

juce::String nameOfInstalled (const juce::String& pluginUID)
{
    if (pluginCatalog != nullptr)
        for (const auto* list : { &pluginCatalog->available(), &pluginCatalog->instruments() })
            for (const auto& p : *list)
                if (p.kind == "VST3" && p.pluginUID.has_value() && p.pluginUID->equalsIgnoreCase (pluginUID))
                    return p.name;
    return {};
}

bool canUse (const ClipARAEdit& edit)
{
    try
    {
        auto& document = documentFor (edit.plugin());
        return document.canRead (edit) && document.isLicensed();
    }
    catch (const std::exception&)
    {
        return false;
    }
}

ARADocument& editableDocument (const ARAPlugin& plugin)
{
    auto& document = documentFor (plugin.id);
    if (! document.isLicensed())
        throw ARAError::notLicensed (plugin.name);
    return document;
}

bool isOn() { return AppSettings::get().properties().getBoolValue (AppSettings::usesARAPluginsKey, true); }

void setOn (bool on)
{
    AppSettings::get().properties().setValue (AppSettings::usesARAPluginsKey, on);
    if (! on)
        closeAll();
}

void closeAll()
{
    ARAClipEditor::instance().close();
    setAsideBroken();
    for (auto& [id, document] : documents)
        if (! document->close())
            broken().push_back (std::move (document));
    documents.clear();
    unavailable.clear();
    ARAWatchdog::instance().stop();
}

void render (const std::vector<ARARenderJob>& jobs, const Wait& wait)
{
    const struct SetAside
    {
        ~SetAside() { setAsideBroken(); }
    } whenDone;
    for (size_t index = 0; index < jobs.size(); ++index)
    {
        const auto& job = jobs[index];
        const auto overall = [&] (double share) { return ((double) index + share) / (double) jobs.size(); };
        const auto folder = job.destination.getParentDirectory();
        auto& document = documentFor (job.edit.plugin());
        const auto& name = document.plugin.name;
        if (! document.canRead (job.edit))
            throw ARAError::failed (name);
        if (! document.isLicensed())
            throw ARAError::notLicensed (name);
        document.prepare (job.original, folder);
        Patience analysis;
        wait ([&] { return overall (0.8 * document.progress (job.original)); }, [&]
        {
            document.poll();
            const double progress = document.progress (job.original);
            return progress >= 1.0 || document.isBroken() || analysis.isOver (progress);
        });
        // One still unfinished may not be used.
        if (document.isBroken() || document.progress (job.original) < 1.0)
            throw ARAError::failed (name);
        document.saveAnalysis (job.original, folder);
        document.withRenderer (job, [&] (ara::Renderer* renderer, double sampleRate, int channels)
        {
            write (job, renderer, sampleRate, channels, document, [&] (Output& output, juce::int64 frames)
            {
                Patience rendering;
                wait ([&] { return overall (0.8 + 0.2 * (double) output.written / (double) frames); },
                      [&] { return output.isDone || rendering.isOver ((double) output.written); });
                if (! output.isDone)
                    throw ARAError::stopped (name);
            });
        });
    }
}
} // namespace ARAClipHost
} // namespace mydaw
