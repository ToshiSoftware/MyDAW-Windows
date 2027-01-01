// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ARAHost.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginGuard.h"

// ThirdParty/ara, and the VST3 SDK's interface headers bundled with JUCE
// (the include paths are set for this file only, CMakeLists.txt).
#include <ARAInterface.h>
#include <ARAVST3.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace mydaw::ara
{
using namespace ARA;

namespace
{
constexpr int blockFrames = 4096;
/** The largest block the engine renders at once (AudioEngine::maxChunkFrames). */
constexpr int editorBlockFrames = 2048;

/** The transport as the plug-in sees it. */
struct PlayHead final : juce::AudioPlayHead
{
    double sampleRate = 48000.0;
    std::atomic<juce::int64> frame { 0 };
    std::atomic<bool> playing { true };

    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        const double seconds = (double) frame.load() / sampleRate;
        info.setTimeInSamples (frame.load());
        info.setTimeInSeconds (seconds);
        info.setBpm (120.0);
        info.setTimeSignature (TimeSignature { 4, 4 });
        info.setPpqPosition (seconds * 2.0);
        info.setPpqPositionOfLastBarStart (std::floor (seconds / 2.0) * 4.0);
        info.setIsPlaying (playing.load());
        return info;
    }
};
} // namespace

struct Source
{
    Document* document = nullptr;
    juce::File file;
    std::string objectID;
    juce::int64 frames = 0;
    double sampleRate = 0.0;
    int channels = 0;
    ARAAudioSourceRef ref = nullptr;
    // Set by the plug-in's reports, which arrive in poll.
    bool isAnalysing = false;
    double progress = 0.0;
    std::vector<Modification*> modifications;
};

struct Modification
{
    Source* source = nullptr;
    std::string objectID;
    ARAAudioModificationRef ref = nullptr;
    std::vector<Renderer*> renderers;
    std::vector<Region*> regions;
    // Its sound has changed since takeChange was last called.
    bool isChanged = false;
};

// A track as the plug-in's window shows it.
struct Track
{
    Document* document = nullptr;
    ARARegionSequenceRef ref = nullptr;
};

// A clip on it.
struct Region
{
    Modification* modification = nullptr;
    Track* track = nullptr;
    ARAPlaybackRegionRef ref = nullptr;
};

struct Renderer
{
    Modification* modification = nullptr;
    PlayHead playHead;   // outlives the instance, which refers to it
    std::unique_ptr<juce::AudioPluginInstance> instance;
    const ARAPlugInExtensionInstance* extension = nullptr;
    ARAPlaybackRegionRef region = nullptr;
    juce::int64 latency = 0;
};

// The plug-in's window, and the sound of a note held in it.
struct Editor
{
    Document* document = nullptr;
    // Held while the instance renders and while what it renders changes. The
    // audio thread never waits for it.
    std::atomic<bool> isLocked { false };
    PlayHead playHead;
    std::unique_ptr<juce::AudioPluginInstance> instance;
    const ARAPlugInExtensionInstance* extension = nullptr;
    Track* track = nullptr;
    std::unique_ptr<juce::AudioProcessorEditor> view;
    // Audio thread only.
    juce::AudioBuffer<float> samples;
    juce::MidiBuffer midi;
};

struct Document
{
    // The plug-in threw an exception or hangs: it is not called any more, and
    // what it holds is never freed.
    std::atomic<bool> isBroken { false };
    MakeInstance makeInstance;
    // Kept so that the factory stays loaded; never rendered.
    std::unique_ptr<juce::AudioPluginInstance> provider;
    const ARAFactory* factory = nullptr;
    ARADocumentControllerHostInstance host {};
    const ARADocumentControllerInterface* controller = nullptr;
    ARADocumentControllerRef ref = nullptr;
    ARAMusicalContextRef musicalContext = nullptr;
    // The regions clips are rendered from, apart from any that are shown.
    ARARegionSequenceRef renderSequence = nullptr;
    std::vector<Source*> sources;
    std::vector<Track*> tracks;
    // Of a bridge: bound to the document, never rendered either.
    struct Companion
    {
        PlayHead playHead;   // outlives the instance, which refers to it
        std::unique_ptr<juce::AudioPluginInstance> instance;
        const ARAPlugInExtensionInstance* extension = nullptr;
        Region* region = nullptr;
    } companion;
    std::vector<ARAContentTempoEntry> tempos { { 0.0, 0.0 }, { 0.5, 1.0 } };
    std::vector<ARAContentBarSignature> bars { { 4, 4, 0.0 } };
};

namespace
{
// The message thread is in a call to a plug-in.
std::atomic<int> mainCalls { 0 };

struct MainCall
{
    const bool isMain = juce::MessageManager::existsAndIsCurrentThread();
    MainCall() { if (isMain) ++mainCalls; }
    ~MainCall() { if (isMain) --mainCalls; }
};

Transport transport;

struct Reader
{
    std::unique_ptr<juce::AudioFormatReader> file;
    int channels = 0;
    bool isDouble = false, isSilent = false;
    std::vector<float> samples;
    std::vector<float*> pointers;
};

struct Archive
{
    const juce::MemoryBlock* bytes = nullptr;
    std::string archiveID;
    std::vector<ARAByte> written;
};

template <typename Ref>
Ref hostRef (void* pointer) { return reinterpret_cast<Ref> (pointer); }

template <typename Object, typename Ref>
Object* object (Ref ref) { return reinterpret_cast<Object*> (ref); }

// Nothing a plug-in throws may end MyDAW.
template <typename Result, typename Call>
Result guarded (Document* document, Result fallback, Call&& call)
{
    if (document->isBroken)
        return fallback;
    const MainCall mainCall;
    juce::String error;
    auto result = guardedPluginCall ("ARA", std::move (fallback), std::forward<Call> (call), &error);
    if (error.isNotEmpty())
        document->isBroken = true;
    return result;
}

// Nor may anything of ours reach the plug-in, such as a lack of memory.
template <typename Call>
ARABool answered (Call&& call)
{
    try
    {
        return call();
    }
    catch (...)
    {
        return kARAFalse;
    }
}

// Reading the recordings (any thread) ----------------------------------------------

std::unique_ptr<juce::AudioFormatReader> openRecording (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    return std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
}

ARAAudioReaderHostRef ARA_CALL createReader (ARAAudioAccessControllerHostRef, ARAAudioSourceHostRef sourceRef, ARABool isDouble)
{
    auto* source = object<Source> (sourceRef);
    auto* reader = new Reader;
    reader->channels = source->channels;
    reader->isDouble = isDouble != kARAFalse;
    reader->isSilent = source->file == juce::File();
    // Without a file the reader is still made: reading it then fails.
    if (! reader->isSilent)
        answered ([&] { reader->file = openRecording (source->file); return kARATrue; });
    return hostRef<ARAAudioReaderHostRef> (reader);
}

ARABool ARA_CALL readSamples (ARAAudioAccessControllerHostRef, ARAAudioReaderHostRef readerRef, ARASamplePosition position,
                              ARASampleCount frames, void* const buffers[])
{
    auto* reader = object<Reader> (readerRef);
    return answered ([&]() -> ARABool
    {
        const auto count = (size_t) std::max<ARASampleCount> (0, frames);
        const auto channels = (size_t) reader->channels;
        reader->pointers.resize (channels);
        if (reader->isDouble)
            reader->samples.resize (count * channels);
        for (size_t channel = 0; channel < channels; ++channel)
            reader->pointers[channel] = reader->isDouble ? reader->samples.data() + count * channel : static_cast<float*> (buffers[channel]);
        // (JUCE gives silence before and after the recording.)
        bool isRead = reader->file != nullptr;
        if (reader->isSilent)
            for (size_t channel = 0; channel < channels; ++channel)
                std::fill_n (reader->pointers[channel], count, 0.0f);
        constexpr size_t step = 1 << 20;
        std::vector<float*> targets (channels);
        for (size_t done = 0; done < count && isRead; done += step)
        {
            for (size_t channel = 0; channel < channels; ++channel)
                targets[channel] = reader->pointers[channel] + done;
            isRead = reader->file->read (targets.data(), (int) channels, position + (juce::int64) done, (int) std::min (step, count - done));
        }
        for (size_t channel = 0; channel < channels; ++channel)
        {
            if (! isRead && ! reader->isSilent)
                std::fill_n (reader->pointers[channel], count, 0.0f);
            if (reader->isDouble)
                std::copy_n (reader->pointers[channel], count, static_cast<double*> (buffers[channel]));
        }
        return isRead || reader->isSilent ? kARATrue : kARAFalse;
    });
}

void ARA_CALL destroyReader (ARAAudioAccessControllerHostRef, ARAAudioReaderHostRef readerRef) { delete object<Reader> (readerRef); }

const ARAAudioAccessControllerInterface audioAccess { sizeof (audioAccess), createReader, readSamples, destroyReader };

// Saved states -----------------------------------------------------------------------

ARASize ARA_CALL archiveSize (ARAArchivingControllerHostRef, ARAArchiveReaderHostRef reader) { return object<Archive> (reader)->bytes->getSize(); }

ARABool ARA_CALL readArchive (ARAArchivingControllerHostRef, ARAArchiveReaderHostRef reader, ARASize position, ARASize length, ARAByte buffer[])
{
    const auto& bytes = *object<Archive> (reader)->bytes;
    if (position > bytes.getSize() || length > bytes.getSize() - position)
        return kARAFalse;
    std::memcpy (buffer, static_cast<const char*> (bytes.getData()) + position, length);
    return kARATrue;
}

ARABool ARA_CALL writeArchive (ARAArchivingControllerHostRef, ARAArchiveWriterHostRef writer, ARASize position, ARASize length, const ARAByte buffer[])
{
    return answered ([&]() -> ARABool
    {
        auto& bytes = object<Archive> (writer)->written;
        if (bytes.size() < position + length)
            bytes.resize (position + length);
        std::memcpy (bytes.data() + position, buffer, length);
        return kARATrue;
    });
}

void ARA_CALL archiveProgress (ARAArchivingControllerHostRef, float) {}

ARAPersistentID ARA_CALL idOfArchive (ARAArchivingControllerHostRef, ARAArchiveReaderHostRef reader) { return object<Archive> (reader)->archiveID.c_str(); }

const ARAArchivingControllerInterface archiving { sizeof (archiving), archiveSize, readArchive, writeArchive, archiveProgress, archiveProgress, idOfArchive };

// The song (rendering a clip does not depend on it) ----------------------------------

ARABool ARA_CALL hasSongContent (ARAContentAccessControllerHostRef, ARAMusicalContextHostRef, ARAContentType type)
{
    return type == kARAContentTypeTempoEntries || type == kARAContentTypeBarSignatures ? kARATrue : kARAFalse;
}

ARAContentGrade ARA_CALL songContentGrade (ARAContentAccessControllerHostRef, ARAMusicalContextHostRef, ARAContentType) { return kARAContentGradeAdjusted; }

ARAContentReaderHostRef ARA_CALL readSongContent (ARAContentAccessControllerHostRef, ARAMusicalContextHostRef, ARAContentType type, const ARAContentTimeRange*)
{
    return hostRef<ARAContentReaderHostRef> (reinterpret_cast<void*> ((std::intptr_t) type));
}

ARABool ARA_CALL hasSourceContent (ARAContentAccessControllerHostRef, ARAAudioSourceHostRef, ARAContentType) { return kARAFalse; }
ARAContentGrade ARA_CALL sourceContentGrade (ARAContentAccessControllerHostRef, ARAAudioSourceHostRef, ARAContentType) { return kARAContentGradeInitial; }
ARAContentReaderHostRef ARA_CALL readSourceContent (ARAContentAccessControllerHostRef, ARAAudioSourceHostRef, ARAContentType, const ARAContentTimeRange*) { return nullptr; }

bool readsTempos (ARAContentReaderHostRef reader) { return reinterpret_cast<std::intptr_t> (reader) == kARAContentTypeTempoEntries; }

ARAInt32 ARA_CALL contentCount (ARAContentAccessControllerHostRef controller, ARAContentReaderHostRef reader)
{
    const auto* document = object<Document> (controller);
    return (ARAInt32) (readsTempos (reader) ? document->tempos.size() : document->bars.size());
}

const void* ARA_CALL contentEvent (ARAContentAccessControllerHostRef controller, ARAContentReaderHostRef reader, ARAInt32 index)
{
    const auto* document = object<Document> (controller);
    return readsTempos (reader) ? static_cast<const void*> (&document->tempos[(size_t) index]) : &document->bars[(size_t) index];
}

void ARA_CALL destroyContentReader (ARAContentAccessControllerHostRef, ARAContentReaderHostRef) {}

const ARAContentAccessControllerInterface contentAccess {
    sizeof (contentAccess), hasSongContent, songContentGrade, readSongContent, hasSourceContent, sourceContentGrade, readSourceContent,
    contentCount, contentEvent, destroyContentReader };

// Reports from the plug-in -------------------------------------------------------------

void ARA_CALL analysisReport (ARAModelUpdateControllerHostRef, ARAAudioSourceHostRef sourceRef, ARAAnalysisProgressState state, float value)
{
    auto* source = object<Source> (sourceRef);
    source->isAnalysing = state != kARAAnalysisProgressCompleted;
    source->progress = value;
}

void ARA_CALL sourceChanged (ARAModelUpdateControllerHostRef, ARAAudioSourceHostRef, const ARAContentTimeRange*, ARAContentUpdateFlags) {}
void ARA_CALL modificationChanged (ARAModelUpdateControllerHostRef, ARAAudioModificationHostRef modification, const ARAContentTimeRange*, ARAContentUpdateFlags flags)
{
    if ((flags & kARAContentUpdateSignalScopeRemainsUnchanged) == 0)
        object<Modification> (modification)->isChanged = true;
}
void ARA_CALL regionChanged (ARAModelUpdateControllerHostRef, ARAPlaybackRegionHostRef, const ARAContentTimeRange*, ARAContentUpdateFlags) {}
void ARA_CALL documentChanged (ARAModelUpdateControllerHostRef) {}

const ARAModelUpdateControllerInterface modelUpdates { sizeof (modelUpdates), analysisReport, sourceChanged, modificationChanged, regionChanged, documentChanged };

// Requests from the plug-in's window (any thread) ---------------------------------------

void ARA_CALL startPlayback (ARAPlaybackControllerHostRef) { if (transport.play != nullptr) transport.play(); }
void ARA_CALL stopPlayback (ARAPlaybackControllerHostRef) { if (transport.stop != nullptr) transport.stop(); }
void ARA_CALL setPosition (ARAPlaybackControllerHostRef, ARATimePosition time) { if (transport.locate != nullptr) transport.locate (time); }
// The repeat range is MyDAW's own.
void ARA_CALL setCycle (ARAPlaybackControllerHostRef, ARATimePosition, ARATimeDuration) {}
void ARA_CALL enableCycle (ARAPlaybackControllerHostRef, ARABool) {}

const ARAPlaybackControllerInterface playback { sizeof (playback), startPlayback, stopPlayback, setPosition, setCycle, enableCycle };

// The VST3 ------------------------------------------------------------------------------

/** call (entry point) on the component's ARA interface; nullptr when it has none. */
template <typename EntryPoint, typename Call>
auto withEntryPoint (juce::AudioPluginInstance& instance, const Steinberg::TUID& iid, Call&& call) -> decltype (call (*(EntryPoint*) nullptr))
{
    struct Visitor : juce::ExtensionsVisitor
    {
        Steinberg::FUnknown* component = nullptr;
        void visitVST3Client (const VST3Client& client) override { component = reinterpret_cast<Steinberg::FUnknown*> (client.getIComponentPtr()); }
    } visitor;
    instance.getExtensions (visitor);
    void* found = nullptr;
    if (visitor.component == nullptr || visitor.component->queryInterface (iid, &found) != Steinberg::kResultOk || found == nullptr)
        return nullptr;
    auto* entryPoint = static_cast<EntryPoint*> (found);
    auto result = call (*entryPoint);
    entryPoint->release();
    return result;
}

const ARAFactory* factoryOf (juce::AudioPluginInstance& instance)
{
    return withEntryPoint<IPlugInEntryPoint> (instance, IPlugInEntryPoint_iid, [] (IPlugInEntryPoint& e) { return e.getFactory(); });
}

const ARAPlugInExtensionInstance* bind (juce::AudioPluginInstance& instance, Document* document, ARAPlugInInstanceRoleFlags roles)
{
    return withEntryPoint<IPlugInEntryPoint2> (instance, IPlugInEntryPoint2_iid, [&] (IPlugInEntryPoint2& e)
    {
        return e.bindToDocumentControllerWithRoles (document->ref, kARAPlaybackRendererRole | kARAEditorRendererRole | kARAEditorViewRole, roles);
    });
}

/** Main buses with that many channels, any others off. */
bool setChannels (juce::AudioPluginInstance& instance, int channels)
{
    auto layout = instance.getBusesLayout();
    for (auto* buses : { &layout.inputBuses, &layout.outputBuses })
        for (int i = 0; i < buses->size(); ++i)
            buses->getReference (i) = i == 0 ? juce::AudioChannelSet::canonicalChannelSet (channels) : juce::AudioChannelSet::disabled();
    return instance.setBusesLayout (layout) && instance.getTotalNumOutputChannels() == channels;
}

void prepare (juce::AudioPluginInstance& instance, PlayHead& playHead, double sampleRate, int block, bool isOffline)
{
    playHead.sampleRate = sampleRate;
    instance.setPlayHead (&playHead);
    instance.setNonRealtime (isOffline);
    instance.setRateAndBufferSizeDetails (sampleRate, block);
    instance.prepareToPlay (sampleRate, block);
}

bool store (Document* document, const ARAStoreObjectsFilter& filter, juce::MemoryBlock& stored)
{
    Archive archive;
    if (document->controller->storeObjectsToArchive (document->ref, hostRef<ARAArchiveWriterHostRef> (&archive), &filter) == kARAFalse || archive.written.empty())
        return false;
    stored = juce::MemoryBlock (archive.written.data(), archive.written.size());
    return true;
}

bool restore (Document* document, const ARARestoreObjectsFilter& filter, const juce::MemoryBlock& stored, const juce::String& savedFormat)
{
    if (stored.isEmpty())
        return false;
    Archive archive;
    archive.bytes = &stored;
    archive.archiveID = savedFormat.toStdString();
    document->controller->beginEditing (document->ref);
    const auto isDone = document->controller->restoreObjectsFromArchive (document->ref, hostRef<ARAArchiveReaderHostRef> (&archive), &filter);
    document->controller->endEditing (document->ref);
    return isDone != kARAFalse;
}

template <typename Object>
void erase (std::vector<Object*>& objects, Object* entry)
{
    objects.erase (std::remove (objects.begin(), objects.end(), entry), objects.end());
}

/** An instance that may have thrown: not even its destructor is called again. */
void leave (std::unique_ptr<juce::AudioPluginInstance>& instance) { juce::ignoreUnused (instance.release()); }
} // namespace

// Document -------------------------------------------------------------------------------

Document* openDocument (MakeInstance makeInstance)
{
    auto* document = new Document;
    document->makeInstance = std::move (makeInstance);
    // After an exception the plug-in may still hold on to the document.
    return guarded (document, static_cast<Document*> (nullptr), [&]() -> Document*
    {
        document->provider = document->makeInstance();
        document->factory = document->provider != nullptr ? factoryOf (*document->provider) : nullptr;
        if (document->factory == nullptr || document->factory->highestSupportedApiGeneration < kARAAPIGeneration_2_0_Final
            || document->factory->lowestSupportedApiGeneration > kARAAPIGeneration_2_3_Final)
        {
            delete document;
            return nullptr;
        }
        static ARAAssertFunction noAssert = nullptr;
        const ARAInterfaceConfiguration configuration {
            sizeof (configuration), std::min<ARAAPIGeneration> (document->factory->highestSupportedApiGeneration, kARAAPIGeneration_2_3_Final), &noAssert };
        document->factory->initializeARAWithConfiguration (&configuration);

        document->host = { sizeof (ARADocumentControllerHostInstance),
                           hostRef<ARAAudioAccessControllerHostRef> (document), &audioAccess,
                           hostRef<ARAArchivingControllerHostRef> (document), &archiving,
                           hostRef<ARAContentAccessControllerHostRef> (document), &contentAccess,
                           hostRef<ARAModelUpdateControllerHostRef> (document), &modelUpdates,
                           hostRef<ARAPlaybackControllerHostRef> (document), &playback };
        const ARADocumentProperties properties { sizeof (properties), "MyDAW" };
        const auto* instance = document->factory->createDocumentControllerWithDocument (&document->host, &properties);
        if (instance == nullptr)
        {
            document->factory->uninitializeARA();
            delete document;
            return nullptr;
        }
        document->controller = instance->documentControllerInterface;
        document->ref = instance->documentControllerRef;

        document->controller->beginEditing (document->ref);
        const ARAMusicalContextProperties song { sizeof (song), nullptr, 0, nullptr };
        document->musicalContext = document->controller->createMusicalContext (document->ref, hostRef<ARAMusicalContextHostRef> (document), &song);
        const ARARegionSequenceProperties sequence { sizeof (sequence), nullptr, 0, document->musicalContext, nullptr };
        document->renderSequence = document->controller->createRegionSequence (document->ref, hostRef<ARARegionSequenceHostRef> (document), &sequence);
        document->controller->endEditing (document->ref);
        return document;
    });
}

namespace
{
void removeSource (Source*);
void removeRegion (Region*);
void freeRenderer (Renderer*);
} // namespace

bool closeDocument (Document* document)
{
    return guarded (document, false, [&]
    {
        if (auto& companion = document->companion; companion.instance != nullptr)
        {
            companion.instance->releaseResources();
            if (companion.extension != nullptr && companion.extension->playbackRendererInterface != nullptr)
                companion.extension->playbackRendererInterface->removePlaybackRegion (companion.extension->playbackRendererRef, companion.region->ref);
            companion.instance.reset();
        }
        while (! document->sources.empty() && ! document->isBroken)
            removeSource (document->sources.back());
        while (! document->tracks.empty() && ! document->isBroken)
            removeTrack (document->tracks.back());
        if (document->isBroken)
            return false;
        document->controller->beginEditing (document->ref);
        document->controller->destroyRegionSequence (document->ref, document->renderSequence);
        document->controller->destroyMusicalContext (document->ref, document->musicalContext);
        document->controller->endEditing (document->ref);
        document->controller->destroyDocumentController (document->ref);
        document->factory->uninitializeARA();
        delete document;
        return true;
    });
}

Document* openBridge (MakeInstance makeInstance)
{
    auto* document = openDocument (std::move (makeInstance));
    if (document == nullptr)
        return nullptr;
    constexpr double sampleRate = 48000.0;
    auto* source = addSource (document, {}, "silence", (juce::int64) sampleRate, sampleRate, 1);
    auto* modification = source != nullptr ? addModification (source, "MyDAW", "silence") : nullptr;
    auto* track = modification != nullptr ? addTrack (document, "MyDAW") : nullptr;
    auto* region = track != nullptr ? placeRegion (nullptr, modification, track, { 0.0, 1.0, 0.0, 1.0 }, "MyDAW") : nullptr;
    const bool isOpen = region != nullptr && guarded (document, false, [&]
    {
        auto& companion = document->companion;
        companion.region = region;
        companion.playHead.playing = false;
        companion.instance = document->makeInstance();
        if (companion.instance == nullptr)
            return false;
        companion.extension = bind (*companion.instance, document, kARAPlaybackRendererRole | kARAEditorRendererRole | kARAEditorViewRole);
        if (companion.extension == nullptr || companion.extension->playbackRendererInterface == nullptr)
            return false;
        companion.extension->playbackRendererInterface->addPlaybackRegion (companion.extension->playbackRendererRef, region->ref);
        if (! setChannels (*companion.instance, 2))
            return false;
        prepare (*companion.instance, companion.playHead, sampleRate, editorBlockFrames, false);
        return true;
    });
    if (isOpen)
        return document;
    closeDocument (document);
    return nullptr;
}

juce::String archiveID (const Document* document) { return juce::String::fromUTF8 (document->factory->documentArchiveID); }

bool canRead (const Document* document, const juce::String& archive)
{
    const auto* factory = document->factory;
    if (archive == juce::String::fromUTF8 (factory->documentArchiveID))
        return true;
    for (ARASize i = 0; i < factory->compatibleDocumentArchiveIDsCount; ++i)
        if (archive == juce::String::fromUTF8 (factory->compatibleDocumentArchiveIDs[i]))
            return true;
    return false;
}

void poll (Document* document)
{
    guarded (document, false, [&] { document->controller->notifyModelUpdates (document->ref); return true; });
}

bool isLicensed (Document* document)
{
    return guarded (document, false, [&]
    {
        const auto* controller = document->controller;
        const auto* factory = document->factory;
        // Asked about no content at all, Melodyne says no even with a license.
        if (factory->analyzeableContentTypesCount == 0 || ! ARA_IMPLEMENTS_FIELD (controller, ARADocumentControllerInterface, isLicensedForCapabilities))
            return true;
        return controller->isLicensedForCapabilities (document->ref, kARAFalse, factory->analyzeableContentTypesCount, factory->analyzeableContentTypes,
                                                      kARAPlaybackTransformationNoChanges) != kARAFalse;
    });
}

void abandon (Document* document) { document->isBroken = true; }
bool isBroken (const Document* document) { return document->isBroken; }

// Recordings -----------------------------------------------------------------------------

Source* addSource (Document* document, const juce::File& recording, const juce::String& objectIDText, juce::int64 frames, double sampleRate, int channels)
{
    return guarded (document, static_cast<Source*> (nullptr), [&]
    {
        auto* source = new Source;
        source->document = document;
        source->file = recording;
        source->objectID = objectIDText.toStdString();
        source->frames = frames;
        source->sampleRate = sampleRate;
        source->channels = channels;
        const auto name = recording.getFileNameWithoutExtension();
        const ARAAudioSourceProperties properties { sizeof (properties), name.toRawUTF8(), source->objectID.c_str(), frames, sampleRate, channels,
                                                    kARAFalse, kARAChannelArrangementUndefined, nullptr };
        document->controller->beginEditing (document->ref);
        source->ref = document->controller->createAudioSource (document->ref, hostRef<ARAAudioSourceHostRef> (source), &properties);
        document->controller->endEditing (document->ref);
        document->controller->enableAudioSourceSamplesAccess (document->ref, source->ref, kARATrue);
        document->sources.push_back (source);
        return source;
    });
}

namespace
{
void removeSource (Source* source)
{
    auto* document = source->document;
    guarded (document, false, [&]
    {
        while (! source->modifications.empty() && ! document->isBroken)
            removeModification (source->modifications.back());
        if (document->isBroken)
            return false;
        // Ends an analysis that is still running.
        document->controller->enableAudioSourceSamplesAccess (document->ref, source->ref, kARAFalse);
        document->controller->beginEditing (document->ref);
        document->controller->destroyAudioSource (document->ref, source->ref);
        document->controller->endEditing (document->ref);
        erase (document->sources, source);
        delete source;
        return true;
    });
}
} // namespace

void startAnalysis (Source* source)
{
    guarded (source->document, false, [&]
    {
        const auto* factory = source->document->factory;
        if (factory->analyzeableContentTypesCount == 0)
            return false;
        source->progress = 0.0;
        source->document->controller->requestAudioSourceContentAnalysis (source->document->ref, source->ref, factory->analyzeableContentTypesCount,
                                                                         factory->analyzeableContentTypes);
        return true;
    });
}

double analysisProgress (Source* source)
{
    return guarded (source->document, 0.0, [&]
    {
        const auto* document = source->document;
        const auto* factory = document->factory;
        bool isIncomplete = source->isAnalysing;
        for (ARASize i = 0; i < factory->analyzeableContentTypesCount && ! isIncomplete; ++i)
            isIncomplete = document->controller->isAudioSourceContentAnalysisIncomplete (document->ref, source->ref, factory->analyzeableContentTypes[i]) != kARAFalse;
        return isIncomplete ? std::min (source->progress, 0.999) : 1.0;
    });
}

// Edits ------------------------------------------------------------------------------------

Modification* addModification (Source* source, const juce::String& name, const juce::String& objectIDText)
{
    return guarded (source->document, static_cast<Modification*> (nullptr), [&]
    {
        auto* document = source->document;
        auto* modification = new Modification;
        modification->source = source;
        modification->objectID = objectIDText.toStdString();
        const ARAAudioModificationProperties properties { sizeof (properties), name.toRawUTF8(), modification->objectID.c_str() };
        document->controller->beginEditing (document->ref);
        modification->ref = document->controller->createAudioModification (document->ref, source->ref, hostRef<ARAAudioModificationHostRef> (modification), &properties);
        document->controller->endEditing (document->ref);
        source->modifications.push_back (modification);
        return modification;
    });
}

void removeModification (Modification* modification)
{
    auto* document = modification->source->document;
    guarded (document, false, [&]
    {
        while (! modification->regions.empty() && ! document->isBroken)
            removeRegion (modification->regions.back());
        while (! modification->renderers.empty() && ! document->isBroken)
            freeRenderer (modification->renderers.back());
        if (document->isBroken)
            return false;
        document->controller->beginEditing (document->ref);
        document->controller->destroyAudioModification (document->ref, modification->ref);
        document->controller->endEditing (document->ref);
        erase (modification->source->modifications, modification);
        delete modification;
        return true;
    });
}

juce::String objectID (const Modification* modification) { return juce::String (modification->objectID); }

// Saving and restoring ------------------------------------------------------------------------

bool storeSource (Source* source, juce::MemoryBlock& stored)
{
    return guarded (source->document, false, [&]
    {
        const ARAStoreObjectsFilter filter { sizeof (filter), kARAFalse, 1, &source->ref, 0, nullptr };
        return store (source->document, filter, stored);
    });
}

bool restoreSource (Source* source, const juce::MemoryBlock& stored, const juce::String& archive, const juce::String& savedIDText)
{
    return guarded (source->document, false, [&]
    {
        const ARAPersistentID currentID = source->objectID.c_str(), savedID = savedIDText.toRawUTF8();
        const ARARestoreObjectsFilter filter { sizeof (filter), kARAFalse, 1, &savedID, &currentID, 0, nullptr, nullptr };
        return restore (source->document, filter, stored, archive);
    });
}

bool storeModification (Modification* modification, juce::MemoryBlock& stored)
{
    return guarded (modification->source->document, false, [&]
    {
        const ARAStoreObjectsFilter filter { sizeof (filter), kARAFalse, 0, nullptr, 1, &modification->ref };
        return store (modification->source->document, filter, stored);
    });
}

bool restoreModification (Modification* modification, const juce::MemoryBlock& stored, const juce::String& archive, const juce::String& savedIDText)
{
    return guarded (modification->source->document, false, [&]
    {
        const ARAPersistentID currentID = modification->objectID.c_str(), savedID = savedIDText.toRawUTF8();
        const ARARestoreObjectsFilter filter { sizeof (filter), kARAFalse, 0, nullptr, nullptr, 1, &savedID, &currentID };
        return restore (modification->source->document, filter, stored, archive);
    });
}

// Rendering -------------------------------------------------------------------------------------

Renderer* makeRenderer (Modification* modification, double start, double duration)
{
    return guarded (modification->source->document, static_cast<Renderer*> (nullptr), [&]() -> Renderer*
    {
        auto* source = modification->source;
        auto* document = source->document;
        auto* renderer = new Renderer;
        renderer->modification = modification;

        ARAPlaybackRegionProperties properties {};
        properties.structSize = sizeof (properties);
        properties.transformationFlags = kARAPlaybackTransformationNoChanges;
        properties.startInModificationTime = start;
        properties.durationInModificationTime = duration;
        properties.startInPlaybackTime = 0.0;
        properties.durationInPlaybackTime = duration;
        properties.regionSequenceRef = document->renderSequence;
        document->controller->beginEditing (document->ref);
        renderer->region = document->controller->createPlaybackRegion (document->ref, modification->ref, hostRef<ARAPlaybackRegionHostRef> (renderer), &properties);
        document->controller->endEditing (document->ref);
        modification->renderers.push_back (renderer);

        // The role is given before anything else is set.
        renderer->instance = document->makeInstance();
        if (renderer->instance != nullptr)
            renderer->extension = bind (*renderer->instance, document, kARAPlaybackRendererRole);
        if (renderer->extension == nullptr || renderer->extension->playbackRendererInterface == nullptr || ! setChannels (*renderer->instance, source->channels))
        {
            freeRenderer (renderer);
            return nullptr;
        }
        renderer->extension->playbackRendererInterface->addPlaybackRegion (renderer->extension->playbackRendererRef, renderer->region);
        prepare (*renderer->instance, renderer->playHead, source->sampleRate, blockFrames, true);
        renderer->latency = juce::jlimit (0, (int) (60.0 * source->sampleRate), renderer->instance->getLatencySamples());
        return renderer;
    });
}

namespace
{
void freeRenderer (Renderer* renderer)
{
    auto* document = renderer->modification->source->document;
    guarded (document, false, [&]
    {
        if (renderer->instance != nullptr)
        {
            renderer->instance->releaseResources();
            if (renderer->extension != nullptr && renderer->extension->playbackRendererInterface != nullptr)
                renderer->extension->playbackRendererInterface->removePlaybackRegion (renderer->extension->playbackRendererRef, renderer->region);
            renderer->instance.reset();
        }
        document->controller->beginEditing (document->ref);
        document->controller->destroyPlaybackRegion (document->ref, renderer->region);
        document->controller->endEditing (document->ref);
        erase (renderer->modification->renderers, renderer);
        delete renderer;
        return true;
    });
}
} // namespace

bool render (Renderer* renderer, juce::int64 frames, const std::function<bool (const float* const*, int)>& write)
{
    return guarded (renderer->modification->source->document, false, [&]
    {
        const int channels = renderer->modification->source->channels;
        juce::AudioBuffer<float> samples (std::max (channels, renderer->instance->getTotalNumInputChannels()), blockFrames);
        juce::MidiBuffer midi;
        std::vector<const float*> output ((size_t) channels);
        // From the start to the end without a gap: the phase after an edit
        // depends on where the rendering began.
        const auto end = frames + renderer->latency;
        for (juce::int64 position = 0; position < end; position += blockFrames)
        {
            const int count = (int) std::min<juce::int64> (blockFrames, end - position);
            renderer->playHead.frame = position;
            samples.clear();
            midi.clear();
            juce::AudioBuffer<float> block (samples.getArrayOfWritePointers(), samples.getNumChannels(), count);
            renderer->instance->processBlock (block, midi);
            const int skipped = (int) std::min<juce::int64> (count, std::max<juce::int64> (0, renderer->latency - position));
            if (skipped == count)
                continue;
            for (int channel = 0; channel < channels; ++channel)
                output[(size_t) channel] = block.getReadPointer (channel, skipped);
            if (! write (output.data(), count - skipped))
                return false;
        }
        return true;
    });
}

// The plug-in's window ------------------------------------------------------------------------------

void setTransport (Transport t) { transport = t; }
bool isInCall() { return mainCalls > 0; }

bool takeChange (Modification* modification) { return std::exchange (modification->isChanged, false); }

bool isUnedited (Modification* modification)
{
    auto* document = modification->source->document;
    return guarded (document, false, [&]
    {
        const auto* controller = document->controller;
        return ARA_IMPLEMENTS_FIELD (controller, ARADocumentControllerInterface, isAudioModificationPreservingAudioSourceSignal)
            && controller->isAudioModificationPreservingAudioSourceSignal (document->ref, modification->ref) != kARAFalse;
    });
}

void setSong (Document* document, const Song& song)
{
    guarded (document, false, [&]
    {
        document->controller->beginEditing (document->ref);
        document->tempos.clear();
        for (const auto& point : song.tempos)
            document->tempos.push_back ({ point.seconds, point.quarters });
        document->bars.clear();
        for (const auto& bar : song.bars)
            document->bars.push_back ({ bar.numerator, bar.denominator, bar.quarters });
        document->controller->updateMusicalContextContent (document->ref, document->musicalContext, nullptr, kARAContentUpdateEverythingChanged);
        document->controller->endEditing (document->ref);
        return true;
    });
}

Track* addTrack (Document* document, const juce::String& name)
{
    return guarded (document, static_cast<Track*> (nullptr), [&]
    {
        auto* track = new Track;
        track->document = document;
        const ARARegionSequenceProperties properties { sizeof (properties), name.toRawUTF8(), 1, document->musicalContext, nullptr };
        document->controller->beginEditing (document->ref);
        track->ref = document->controller->createRegionSequence (document->ref, hostRef<ARARegionSequenceHostRef> (track), &properties);
        document->controller->endEditing (document->ref);
        document->tracks.push_back (track);
        return track;
    });
}

void removeTrack (Track* track)
{
    auto* document = track->document;
    guarded (document, false, [&]
    {
        document->controller->beginEditing (document->ref);
        document->controller->destroyRegionSequence (document->ref, track->ref);
        document->controller->endEditing (document->ref);
        erase (document->tracks, track);
        delete track;
        return true;
    });
}

Region* placeRegion (Region* region, Modification* modification, Track* track, const Place& place, const juce::String& name)
{
    auto* document = track->document;
    auto* const present = region;
    return guarded (document, present, [&]
    {
        ARAPlaybackRegionProperties properties {};
        properties.structSize = sizeof (properties);
        properties.startInModificationTime = place.recordedStart;
        properties.durationInModificationTime = place.recordedDuration;
        properties.startInPlaybackTime = place.start;
        properties.durationInPlaybackTime = place.duration;
        properties.transformationFlags = kARAPlaybackTransformationNoChanges;
        if (! juce::exactlyEqual (place.recordedDuration, place.duration))
        {
            if ((document->factory->supportedPlaybackTransformationFlags & kARAPlaybackTransformationTimestretch) != 0)
                properties.transformationFlags = kARAPlaybackTransformationTimestretch;
            else
                properties.durationInPlaybackTime = place.recordedDuration;
        }
        properties.regionSequenceRef = track->ref;
        properties.name = name.toRawUTF8();
        document->controller->beginEditing (document->ref);
        if (region != nullptr)
            document->controller->updatePlaybackRegionProperties (document->ref, region->ref, &properties);
        else
        {
            region = new Region { modification, track, nullptr };
            region->ref = document->controller->createPlaybackRegion (document->ref, modification->ref, hostRef<ARAPlaybackRegionHostRef> (region), &properties);
            modification->regions.push_back (region);
        }
        document->controller->endEditing (document->ref);
        return region;
    });
}

namespace
{
void removeRegion (Region* region)
{
    auto* document = region->track->document;
    guarded (document, false, [&]
    {
        document->controller->beginEditing (document->ref);
        document->controller->destroyPlaybackRegion (document->ref, region->ref);
        document->controller->endEditing (document->ref);
        erase (region->modification->regions, region);
        delete region;
        return true;
    });
}

bool tryLock (Editor* editor) noexcept { return ! editor->isLocked.exchange (true, std::memory_order_acquire); }
void unlock (Editor* editor) noexcept { editor->isLocked.store (false, std::memory_order_release); }

/** Once the audio thread is out of the instance. False when it does not come
    back: the plug-in hangs there. */
bool lock (Editor* editor)
{
    for (int tries = 0; tries < 3000; ++tries)
    {
        if (tryLock (editor))
            return true;
        juce::Thread::sleep (1);
    }
    editor->document->isBroken = true;
    return false;
}
} // namespace

Editor* openEditor (Document* document, double sampleRate)
{
    auto* editor = new Editor;
    editor->document = document;
    editor->samples.setSize (2, editorBlockFrames);
    editor->midi.ensureSize (256);
    editor->playHead.playing = false;
    const bool isOpen = guarded (document, false, [&]
    {
        auto instance = document->makeInstance();
        if (instance == nullptr)
            return false;
        editor->extension = bind (*instance, document, kARAEditorRendererRole | kARAEditorViewRole);
        const bool isBound = editor->extension != nullptr && editor->extension->editorViewInterface != nullptr;
        editor->instance = std::move (instance);
        if (! isBound || ! setChannels (*editor->instance, 2))
            return false;
        prepare (*editor->instance, editor->playHead, sampleRate, editorBlockFrames, false);
        editor->view.reset (editor->instance->createEditor());
        if (editor->view == nullptr)
            return false;
        // What clips are rendered from is not for the eye.
        editor->extension->editorViewInterface->notifyHideRegionSequences (editor->extension->editorViewRef, 1, &document->renderSequence);
        return true;
    });
    if (isOpen)
        return editor;
    closeEditor (editor);
    return nullptr;
}

juce::AudioProcessorEditor* view (Editor* editor) { return editor->view.get(); }

void show (Editor* editor, Track* track, Region* region)
{
    guarded (editor->document, false, [&]
    {
        const auto* extension = editor->extension;
        const auto* renderer = extension->editorRendererInterface;
        if (track != editor->track && renderer != nullptr)
        {
            if (! lock (editor))
                return false;
            const struct Unlock
            {
                Editor* editor;
                ~Unlock() { unlock (editor); }
            } whenDone { editor };
            if (editor->track != nullptr)
                renderer->removeRegionSequence (extension->editorRendererRef, editor->track->ref);
            if (track != nullptr)
                renderer->addRegionSequence (extension->editorRendererRef, track->ref);
            editor->track = track;
        }
        if (track != nullptr && region != nullptr)
        {
            const ARAViewSelection selection { sizeof (selection), 1, &region->ref, 1, &track->ref, nullptr };
            extension->editorViewInterface->notifySelection (extension->editorViewRef, &selection);
        }
        return true;
    });
}

void closeEditor (Editor* editor)
{
    const bool isClosed = guarded (editor->document, false, [&]
    {
        if (editor->extension != nullptr && editor->track != nullptr)
            show (editor, nullptr, nullptr);
        if (editor->document->isBroken || ! lock (editor))
            return false;
        auto instance = std::move (editor->instance);
        unlock (editor);
        editor->view.reset();
        if (instance != nullptr)
            instance->releaseResources();
        return true;
    });
    if (! isClosed)
    {
        // Broken: nothing of the plug-in is touched, but the view is ours to hide.
        if (editor->view != nullptr)
            editor->view->setVisible (false);
        juce::ignoreUnused (editor->view.release());
        leave (editor->instance);
    }
    // The structure stays: the audio thread may still hold its address.
}

void renderEditor (Editor* editor, int frames, bool isPlaying, juce::int64 position, float* left, float* right) noexcept
{
    if (frames <= 0 || frames > editorBlockFrames || ! tryLock (editor))
        return;
    // A closed editor has no instance, and its document may be gone.
    if (auto* document = editor->instance != nullptr ? editor->document : nullptr; document != nullptr && ! document->isBroken)
    {
        try
        {
            editor->playHead.playing = isPlaying;
            editor->playHead.frame = position;
            editor->samples.clear (0, frames);
            editor->midi.clear();
            juce::AudioBuffer<float> block (editor->samples.getArrayOfWritePointers(), 2, frames);
            editor->instance->processBlock (block, editor->midi);
            if (! isPlaying)
            {
                juce::FloatVectorOperations::add (left, block.getReadPointer (0), frames);
                juce::FloatVectorOperations::add (right, block.getReadPointer (1), frames);
            }
        }
        catch (...)
        {
            document->isBroken = true;
        }
    }
    unlock (editor);
}
} // namespace mydaw::ara
