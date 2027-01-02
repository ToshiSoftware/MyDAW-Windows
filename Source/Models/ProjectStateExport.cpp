// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Master export (the export parts of ProjectState.swift): the master is
// captured, offline or in real time, into a float file in the temp folder
// (AudioEngine), once MyDAW's own instruments have read their sounds, then
// converted on a background thread to the chosen format (ExportEncoder).
// The format, the file name and the folder are saved with the project (as on
// the Mac: only once something has been exported).

#include "ProjectState.h"
#include "../Audio/ARATempoBridge.h"
#include "ExportEncoder.h"
#include "Localization.h"
#include "MIDITiming.h"
#include "Takes.h"
#include "../Audio/ARAClipEditor.h"
#include "../Audio/AudioEngine.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace mydaw
{
namespace
{
class ExportTimer : public juce::Timer
{
public:
    explicit ExportTimer (std::function<void()> f) : callback (std::move (f)) {}
    void timerCallback() override { callback(); }

private:
    std::function<void()> callback;
};

const juce::StringArray exportExtensions { "wav", "mp3" };

/** How long an export waits for the instruments' sounds. */
constexpr double instrumentSoundsTimeoutMs = 300000.0;

juce::String encoderMessage (ExportEncoder::Error error)
{
    switch (error)
    {
        case ExportEncoder::Error::cannotCreateFile: return tr ("Could not create the export file.");
        case ExportEncoder::Error::mp3Unavailable:   return tr ("The MP3 encoder (libmp3lame) was not found in the app.");
        case ExportEncoder::Error::mp3StartFailed:   return tr ("Could not start the MP3 encoder.");
        case ExportEncoder::Error::mp3EncoderFailed: return tr ("The MP3 encoder reported an error.");
        case ExportEncoder::Error::writeFailed:      return tr ("Could not create the export file.");
        case ExportEncoder::Error::none:             break;
    }
    return {};
}

/** Converts the capture to the export file; tells done on the message thread. */
class ExportConversion final : public juce::Thread
{
public:
    ExportConversion (juce::File capture, juce::File exportFile, ExportSettings chosen, std::atomic<double>& progressOut,
                      std::function<void (bool ok, juce::String error, bool cancelled)> onDone)
        : juce::Thread ("MyDAW.MasterExport"), source (std::move (capture)), destination (std::move (exportFile)),
          settings (std::move (chosen)), progress (progressOut), done (std::move (onDone))
    {
    }

    ~ExportConversion() override { stopThread (10000); }

    void run() override
    {
        juce::String error;
        bool ok = false;
        // juce::Thread drops an exception: the export would never end.
        try
        {
            juce::WavAudioFormat wav;
            std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (new juce::FileInputStream (source), true));
            if (reader == nullptr || reader->numChannels < 1)
            {
                error = tr ("Could not prepare the master output.");
            }
            else
            {
                ExportEncoder encoder (settings, reader->sampleRate, destination);
                ok = encoder.error() == ExportEncoder::Error::none;
                juce::AudioBuffer<float> buffer ((int) std::max (2u, reader->numChannels), ExportEncoder::chunkFrames);
                const auto total = std::max<juce::int64> (1, reader->lengthInSamples);
                juce::int64 position = 0;
                while (ok && position < reader->lengthInSamples)
                {
                    if (threadShouldExit())
                        break;
                    const auto frames = (int) std::min<juce::int64> (ExportEncoder::chunkFrames, reader->lengthInSamples - position);
                    reader->read (&buffer, 0, frames, position, true, true);
                    const float* right = reader->numChannels > 1 ? buffer.getReadPointer (1) : buffer.getReadPointer (0);
                    ok = encoder.write (buffer.getReadPointer (0), right, frames);
                    position += frames;
                    progress.store ((double) position / (double) total);
                }
                if (ok && ! threadShouldExit())
                    ok = encoder.finish();
                if (! ok)
                    error = encoderMessage (encoder.error());
            }
        }
        catch (...)
        {
            ok = false;
            error = tr ("Could not create the export file.");
        }
        const bool cancelled = threadShouldExit();
        if (cancelled)
            ok = false;
        juce::MessageManager::callAsync ([callback = done, ok, error, cancelled] { callback (ok, error, cancelled); });
    }

private:
    juce::File source, destination;
    ExportSettings settings;
    std::atomic<double>& progress;
    std::function<void (bool, juce::String, bool)> done;
};
} // namespace

double ProjectState::audioContentEndTime() const
{
    double end = 0.0;
    for (const auto& t : doc.tracks)
    {
        if (Takes::isTake (t))
            continue;   // in the mix only while its S is on
        for (const auto& c : Takes::playedTrack (doc, t).clips)
            end = std::max (end, c.startTime + c.duration);
        for (const auto& c : t.midiClips)
            end = std::max (end, doc.tempoMap.seconds (c.startTick + c.lengthTicks));
    }
    return end;
}

std::pair<double, double> ProjectState::masterExportDefaultRange() const
{
    if (doc.punchRange.enabled)
        return { doc.tempoMap.secondsAtBeat (doc.punchRange.startBeat), doc.tempoMap.secondsAtBeat (doc.punchRange.endBeat) };
    return { songStartTime().value_or (0.0), songEndTime().value_or (audioContentEndTime()) };
}

juce::File ProjectState::masterExportFolder() const
{
    if (exportFolderOverride.has_value())
        return *exportFolderOverride;
    return projectOpen ? projectFolder() : takesFolder().getParentDirectory();
}

bool ProjectState::beginMasterExportDialog()
{
    if (audioEngine->isPlaying() || exportState.exporting)
        return false;

    // The settings follow the project; what was chosen without exporting is
    // kept while it stays open (as the Mac's published masterExportSettings).
    if (exportStateProject != currentProjectFile)
    {
        exportStateProject = currentProjectFile;
        const bool saved = doc.masterExportSettings.has_value();
        exportState.settings = doc.masterExportSettings.value_or (ExportSettings());
        if (! saved)
        {
            // First export of this project: the rate it is recorded at.
            const double rate = audioEngine->sampleRate();
            for (const double r : { 44100.0, 48000.0, 96000.0 })
                if (std::abs (rate - r) < 0.5)
                    exportState.settings.sampleRate = r;
        }
        exportFolderOverride.reset();
        if (doc.masterExportFolderPath.has_value())
            exportFolderOverride = *doc.masterExportFolderPath == "." ? projectFolder()
                                                                      : resolvePath (*doc.masterExportFolderPath, projectFolder());
    }
    exportState.settings.normalize();
    if (exportFolderOverride.has_value() && ! exportFolderOverride->isDirectory())
        exportFolderOverride.reset();

    const auto savedName = doc.masterExportFileName.value_or (openProjectName().isNotEmpty() ? openProjectName() + "_Master_Mix"
                                                                                             : juce::String ("MyDAW_Master_Mix"));
    const auto extension = savedName.fromLastOccurrenceOf (".", false, false).toLowerCase();
    exportState.baseName = savedName.containsChar ('.') && exportExtensions.contains (extension)
                               ? savedName.upToLastOccurrenceOf (".", false, false)
                               : savedName;
    exportState.completed = false;
    exportState.converting = false;
    exportState.loadingInstruments = false;
    exportState.error.clear();
    exportState.progress = 0.0;
    return true;
}

void ProjectState::chooseMasterExportFolder (std::function<void()> chosen)
{
    chooser = std::make_unique<juce::FileChooser> (tr ("Choose Export Folder"), masterExportFolder());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [weak = juce::WeakReference<ProjectState> (this), chosen] (const juce::FileChooser& fc)
                          {
                              auto* self = weak.get();
                              if (self == nullptr || fc.getResult() == juce::File())
                                  return;
                              self->exportFolderOverride = fc.getResult();
                              self->exportState.completed = false;
                              self->exportState.error.clear();
                              if (chosen)
                                  chosen();
                          });
}

void ProjectState::exportMasterMix (double start, double end)
{
    if (exportState.exporting)
        return;
    exportState.settings.normalize();

    auto name = exportState.baseName.trim();
    const auto typed = name.fromLastOccurrenceOf (".", false, false).toLowerCase();
    if (name.containsChar ('.') && exportExtensions.contains (typed))
        name = name.upToLastOccurrenceOf (".", false, false);
    if (! isValidProjectName (name))
    {
        exportState.error = tr ("The name cannot be empty, start with \".\", or contain any of \\ / : * ? \" < > |.");
        masterExportChanged();
        return;
    }
    exportState.baseName = name;
    const auto fileName = name + "." + exportState.settings.format;
    const auto destination = masterExportFolder().getChildFile (fileName);

    if (destination.exists())
    {
        auto* window = new juce::AlertWindow (trFormat ("%@ already exists. Do you want to replace it?", { fileName }), {},
                                              juce::MessageBoxIconType::WarningIcon);
        window->addButton (tr ("Replace"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        window->enterModalState (true, juce::ModalCallbackFunction::create (
            [weak = juce::WeakReference<ProjectState> (this), start, end, destination] (int result)
            {
                if (auto* self = weak.get(); self != nullptr && result == 1)
                    self->startMasterExport (start, end, destination);
            }), true);
        return;
    }
    startMasterExport (start, end, destination);
}

juce::String ProjectState::controlExportMasterMix (double start, double end, const ExportSettings& settings, const juce::File& destination)
{
    if (! beginMasterExportDialog())
        return tr ("Stop playback before exporting.");
    // How this one is rendered is the command's; the user's choice stays.
    const bool usersChoice = exportState.settings.rendersInRealTime;
    exportState.settings = settings;
    exportState.settings.normalize();
    exportState.baseName = destination.getFileNameWithoutExtension();
    if (destination.getParentDirectory() != masterExportFolder())
        exportFolderOverride = destination.getParentDirectory();
    startMasterExport (start, end, destination);
    exportFromControl = exportState.exporting;
    exportState.settings.rendersInRealTime = usersChoice;
    if (doc.masterExportSettings.has_value())
        doc.masterExportSettings->rendersInRealTime = usersChoice;
    return exportState.exporting ? juce::String() : exportState.error;
}

void ProjectState::startMasterExport (double start, double end, const juce::File& destination)
{
    if (exportState.exporting)
        return;
    exportState.error.clear();
    exportState.completed = false;
    if (audioEngine->isPlaying())
    {
        exportState.error = tr ("Stop playback before exporting.");
        masterExportChanged();
        return;
    }

    // Saved with the project from now on (as the Mac's hasSavedMasterExportSettings).
    doc.masterExportFileName = destination.getFileName();
    doc.masterExportSettings = exportState.settings;
    if (exportFolderOverride.has_value())
        doc.masterExportFolderPath = *exportFolderOverride == projectFolder() ? juce::String (".")
                                                                               : relativePath (*exportFolderOverride, projectFolder());
    else
        doc.masterExportFolderPath.reset();

    // A note held in the plug-in's window is not part of the mix.
    ARAClipEditor::instance().close();
    syncEngine();
    // Left behind when MyDAW ended during an export.
    const auto temporary = juce::File::getSpecialLocation (juce::File::tempDirectory);
    for (const auto& old : temporary.findChildFiles (juce::File::findFiles, false, "MyDAW-export-*.wav"))
        old.deleteFile();
    exportCapture = temporary.getChildFile ("MyDAW-export-" + juce::Uuid().toString() + ".wav");
    exportDestination = destination;
    exportStart = start;
    exportEnd = end;
    exportInRealTime = exportState.settings.rendersInRealTime;
    exportScrollTime = doc.timelineScrollTime;
    exportState.exporting = true;
    exportCancelled = false;
    exportState.converting = false;
    exportState.progress = 0.0;
    exportTimer = std::make_unique<ExportTimer> ([this] { pollMasterExport(); });
    exportTimer->startTimerHz (20);
    // The instruments read their sounds in the background, for some seconds
    // after a project opens: a mix made before that lacks them.
    // So does a tempo changed a moment ago.
    audioEngine->araTempoBridge().sendBeforeStart();
    exportReadyMs = 0.0;
    exportState.loadingInstruments = isExportWaitingForTempos() || audioEngine->areInstrumentSoundsLoading();
    if (exportState.loadingInstruments)
    {
        exportDeadlineMs = juce::Time::getMillisecondCounterHiRes() + instrumentSoundsTimeoutMs;
        masterExportChanged();
        return;
    }
    beginMasterCapture();
}

/** Instruments that sing make it anew for a new song: heard as a gap when the
    export keeps to real time, which gets 2 s more. */
bool ProjectState::isExportWaitingForTempos()
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (const double wait = audioEngine->araTempoBridge().secondsToWait(); wait > 0.0)
        exportReadyMs = std::max (exportReadyMs, now + (wait + (exportInRealTime ? 2.0 : 0.0)) * 1000.0);
    return now < exportReadyMs;
}

void ProjectState::beginMasterCapture()
{
    exportState.loadingInstruments = false;
    exportPluginStates.reset();
    if (! exportInRealTime)
        exportPluginStates = currentPluginStates();
    juce::String error;
    switch (audioEngine->startExport (doc, exportStart, exportEnd, exportCapture, exportInRealTime))
    {
        case AudioEngine::ExportStart::started:
            break;
        case AudioEngine::ExportStart::playing:
            error = tr ("Stop playback before exporting.");
            break;
        case AudioEngine::ExportStart::cannotCreateFile:
            error = tr ("Could not create the export file.");
            break;
        case AudioEngine::ExportStart::noDevice:
            exportCapture.deleteFile();
            error = tr ("Could not prepare the master output.");
            break;
    }
    if (error.isNotEmpty())
    {
        finishMasterExport (false, error, false);
        return;
    }
    // Real time: the range, the pre-roll and the master plug-ins' latency, and
    // a little more. Offline it takes what it takes.
    exportDeadlineMs = juce::Time::getMillisecondCounterHiRes()
                     + ((exportEnd - exportStart) + audioEngine->masterPluginLatency() + 4.0) * 1000.0;
    revealPlayhead (exportStart);
    masterExportChanged();
}

/** The playhead is back where it was after an export; so is the view. */
void ProjectState::restoreViewAfterExport()
{
    if (autoScrollEnabled())
        setTimelineScrollTime (exportScrollTime);
}

/** The user stopped or moved the transport while export.mix ran: the export
    ends without a file, and the playhead stays where it was heard. False when
    no such export is being captured. */
bool ProjectState::interruptControlExport()
{
    if (! exportFromControl || ! exportState.exporting || exportState.converting || exportState.loadingInstruments)
        return false;
    const double now = currentTime();
    const double asked = juce::Time::getMillisecondCounterHiRes();
    if (! audioEngine->stopExportRender (exportCancelled ? 0.0 : 0.5))
    {
        awaitExportEnd (asked);   // pollMasterExport does the rest
        return false;
    }
    audioEngine->finishExport();
    exportCapture.deleteFile();
    audioEngine->setCurrentTime (now);
    doc.currentTime = now;
    sendChangeMessage();
    finishMasterExport (false, "The export ended early: playback was stopped or moved in MyDAW.", false);
    return true;
}

void ProjectState::pollMasterExport()
{
    if (! exportState.exporting)
        return;
    if (exportState.converting)
    {
        exportState.progress = conversionProgress.load();
        masterExportChanged();
        return;
    }

    if (exportState.loadingInstruments)
    {
        const bool waits = isExportWaitingForTempos();
        if (! waits && ! audioEngine->areInstrumentSoundsLoading())
            beginMasterCapture();   // may end the export, and this timer with it
        else if (juce::Time::getMillisecondCounterHiRes() >= exportDeadlineMs)
            finishMasterExport (false, tr ("The instruments' sounds could not be loaded in time."), false);
        return;
    }

    if (exportCancelled)
    {
        if (! audioEngine->isExportRunning())
            endMasterCapture (exportEndTimeout);   // and this timer with it
        return;
    }

    exportState.progress = audioEngine->exportFraction();
    const bool complete = audioEngine->isExportComplete();
    if (! complete && audioEngine->isExportRunning()
        && (! exportInRealTime || juce::Time::getMillisecondCounterHiRes() < exportDeadlineMs))
    {
        masterExportChanged();
        return;
    }

    const auto problem = audioEngine->exportProblem();
    const bool captured = audioEngine->finishExport();
    restoreViewAfterExport();
    sendChangeMessage();
    if (! captured)
    {
        exportCapture.deleteFile();
        finishMasterExport (false,
                            problem == AudioEngine::ExportProblem::readTimeout ? tr ("The audio files could not be read in time.")
                            : problem == AudioEngine::ExportProblem::writeFailed ? tr ("Could not create the export file.")
                                                                                 : tr ("The export ended before the whole range was captured."),
                            false);
        return;
    }

    exportState.converting = true;
    exportState.progress = 0.0;
    conversionProgress.store (0.0);
    exportConversion = std::make_unique<ExportConversion> (
        exportCapture, exportDestination, exportState.settings, conversionProgress,
        [weak = juce::WeakReference<ProjectState> (this)] (bool ok, juce::String error, bool cancelled)
        {
            if (auto* self = weak.get())
            {
                self->exportConversion.reset();
                self->exportCapture.deleteFile();
                self->finishMasterExport (ok, error, cancelled);
            }
        });
    exportConversion->startThread (juce::Thread::Priority::high);
    masterExportChanged();
}

void ProjectState::finishMasterExport (bool ok, const juce::String& error, bool cancelled)
{
    exportTimer.reset();
    exportCancelled = false;
    exportPluginStates.reset();
    exportFromControl = false;
    // A partly written file is not kept.
    if (! ok && exportState.converting)
        exportDestination.deleteFile();
    exportState.exporting = false;
    exportState.converting = false;
    exportState.loadingInstruments = false;
    exportState.completed = ok;
    exportState.progress = ok ? 1.0 : 0.0;
    exportState.error = ok || cancelled ? juce::String() : error;
    masterExportChanged();
}

void ProjectState::cancelMasterExport()
{
    if (! exportState.exporting)
        return;
    if (exportState.converting)
    {
        // The thread ends at its next chunk and reports back (cancelled).
        if (exportConversion != nullptr)
            exportConversion->signalThreadShouldExit();
        return;
    }
    endMasterCapture (0.5);
}

/** Ends a capture without a file. False when its render still runs after
    the given seconds: it was asked to end, and pollMasterExport does the rest once it
    has. Views/ExportGuard keeps the user from the engine meanwhile. */
bool ProjectState::endMasterCapture (double seconds)
{
    if (! exportState.exporting || exportState.converting)
        return true;
    const double asked = juce::Time::getMillisecondCounterHiRes();
    if (! audioEngine->stopExportRender (seconds))
    {
        awaitExportEnd (asked);
        return false;
    }
    audioEngine->finishExport();
    restoreViewAfterExport();
    exportCapture.deleteFile();
    sendChangeMessage();
    finishMasterExport (false, {}, true);
    return true;
}

void ProjectState::awaitExportEnd (double since)
{
    if (! exportCancelled)
        exportCancelledMs = since;
    exportCancelled = true;
    masterExportChanged();
    if (onExportEndAwaited)
        onExportEndAwaited();
}

bool ProjectState::isExportRenderHung() const
{
    return exportCancelled && audioEngine->isExportRunning()
        && juce::Time::getMillisecondCounterHiRes() - exportCancelledMs >= exportEndTimeout * 1000.0;
}

double ProjectState::exportStallSeconds() const
{
    return exportState.exporting && ! exportState.converting ? audioEngine->exportBlockAge() : 0.0;
}

bool ProjectState::endExportForQuit()
{
    return audioEngine->stopExportRender (isExportRenderHung() ? 0.0 : exportEndTimeout);
}

void ProjectState::shutDownMasterExport()
{
    exportTimer.reset();
    if (exportConversion != nullptr)
    {
        exportConversion->signalThreadShouldExit();
        exportConversion.reset();   // waits for the thread
        exportDestination.deleteFile();
    }
    if (audioEngine != nullptr && audioEngine->isExporting())
        audioEngine->finishExport();
    if (exportCapture != juce::File())
        exportCapture.deleteFile();
    onMasterExportChanged = nullptr;
}

void ProjectState::masterExportChanged()
{
    if (onMasterExportChanged)
        onMasterExportChanged();
}
} // namespace mydaw
