// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Playback, recording, metronome and meters (the transport and mixing parts of
// AudioEngineManager.swift).
//
// The Mac version builds an AVAudioEngine graph and schedules everything
// against host times. Here one audio callback renders the whole mix, so the
// timeline position is a frame counter and everything in it is sample
// accurate.
//
//   Channel (a track of any kind, in the mixer's sense):
//          its source — clips (TrackRenderer) + input monitoring for an audio
//          track; the instrument's main output for an instrument track; one
//          of its instrument's other outputs for an instrument output
//          channel; nothing for a bus — plus what the channels routed to it
//          put out → fader and mute / solo → mono downmix (mono tracks)
//          → inserts → volume automation → pan → meter → sends (post-pan, one
//          gain per FX channel) and the dry path (off while only an FX solo
//          needs the channel) → its output destination: MASTER (delayed by D)
//          or another channel's input (a bus, or an output channel's own
//          instrument track). Channels render sources first, so every input
//          is complete before its channel runs.
//   FX:    sum of the sends → fader (before the inserts, as on the Mac)
//          → inserts → pan → mute / solo → meter → delay (D − its own
//          inserts' latency) → master.
//   Master: sum + click → master fader → plug-ins → master volume
//          automation → meter → output.
//
// Instruments render first in each block, at the timeline position their
// sound will have reached the master in time: they get the MIDI of their
// track's clips (MIDIPlaybackPlan) and the keyboard's.
//
// Plug-in latency compensation (updateLatencies, as updateLatencyCompensation
// on the Mac): D is the largest latency of any FX channel's inserts. A
// channel's own latency is its inserts' and its instrument's, plus the
// inserts of every channel its output passes through. Each channel is read
// ahead by that plus D, so everything meets the master in time; an
// instrument's outputs wait for its slowest path. Playback starts the
// largest read-ahead earlier (the pre-roll, silent before the start position)
// so the start position is still heard from its first sample. A channel's
// automation is read where its sound is when it reaches the automation; the
// master's at the clock. Latencies that change while playing move the read
// positions at once.
//
// Threads: the public functions are for the message thread. The audio thread
// gets the graph (channels, FX channels, send routes, plug-in chains,
// instruments) and each automation line through RealtimeSwap, parameters and
// latencies through atomics and transport commands through a command
// generation; it never locks, allocates or frees. Plug-ins are created,
// prepared and destroyed on the message thread.
//
// Master export (exportMasterMix on the Mac): playback from the start without
// the click, and what the master puts out (after its plug-ins and automation)
// from the frame where the start is heard, for the length of the range, into
// a 32-bit float WAV at the device's rate. ExportEncoder makes the final file.
// Offline (renderMasterOffline on the Mac) the engine leaves the device: a
// thread of its own calls the audio callback instead, as fast as the plug-ins
// and the disk allow, and is "the audio thread" until the export ends.

#pragma once

#include "ARAHost.h"
#include "AudioDeviceService.h"
#include "AudioLoadMonitor.h"
#include "ChannelMeterCapture.h"
#include "InstrumentHost.h"
#include "MIDIInputService.h"
#include "PluginHost.h"
#include "RealtimeSwap.h"
#include "TrackRenderer.h"
#include "../BuiltIn/MyTuner.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <optional>
#include <set>

namespace mydaw
{
/** Left / right peak (StereoPeak.swift). */
struct StereoPeak
{
    float left = 0.0f, right = 0.0f;
    float maximum() const { return std::max (left, right); }
};

/** The channel shown in the channel meter (ChannelMeterHost.swift). */
struct ChannelMeterTarget
{
    enum class Kind { track, fx, master } kind = Kind::master;
    juce::String id;   // empty for MASTER
    bool operator== (const ChannelMeterTarget&) const = default;
};

/** A finished take, handed to ProjectState to become a clip. */
struct RecordedTake
{
    juce::String trackID;
    juce::File file;
    /** Where the file's first sample belongs on the timeline (may be negative). */
    double fileTimelineStart = 0.0;
    /** The punch range the take is trimmed to (a punch or rollback pass). */
    std::optional<std::pair<double, double>> punch;
    /** The song end flag the take is cut at (the transport stopped there). */
    std::optional<double> songEndCut;
};

class ARATempoBridge;

class AudioEngine : public juce::AudioIODeviceCallback,
                    private juce::Timer
{
public:
    static constexpr double punchCrossfadeDuration = 0.01;

    AudioEngine (AudioDeviceService& devices, PluginCatalog& catalog);
    ~AudioEngine() override;

    /** Told about transport state changes (play, stop, record, punch). */
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void transportStateChanged() = 0;
        /** New meter readings (30 Hz): see meters(). */
        virtual void metersChanged() {}
    };
    void addListener (Listener* l) { listeners.add (l); }
    void removeListener (Listener* l) { listeners.remove (l); }

    // Project ------------------------------------------------------------------

    /** Builds or updates every track's playback and the FX channels from the
        document (clips, sends, mixer values, input monitoring, automation).
        Cheap to call after any change. */
    void syncTracks (const ProjectDocument& doc, const juce::File& projectFolder);

    /** Only the mixer values (volume, pan, mute, solo, sends, arm, monitoring). */
    void updateMixerLevels (const ProjectDocument& doc);

    /** The volume automation lines of the tracks and the master, after an edit
        of a line or an [A] button: takes effect at once, also while playing. */
    void updateVolumeAutomation (const ProjectDocument& doc);

    // Plug-ins ---------------------------------------------------------------------

    /** ON / OFF of an insert (the bypass; also while playing). */
    void setPluginEnabled (const juce::String& pluginID, bool enabled);
    /** In a chain but not loaded: not installed, or it cannot run here. */
    bool isPluginUnavailable (const juce::String& pluginID) const { return unavailablePlugins.count (pluginID) != 0; }
    /** The loaded insert, or nullptr. */
    std::shared_ptr<PluginSlot> pluginSlot (const juce::String& pluginID) const;
    /** The loaded instrument of an instrument track, or nullptr. */
    std::shared_ptr<InstrumentSlot> instrumentSlot (const juce::String& trackID) const;
    /** The loaded instrument whose descriptor has pluginID, or nullptr. */
    std::shared_ptr<InstrumentSlot> instrumentSlotForPlugin (const juce::String& pluginID) const;
    /** The plug-in (insert or instrument) of pluginID, for its editor; nullptr when not loaded. */
    juce::AudioPluginInstance* pluginInstance (const juce::String& pluginID) const;
    /** One channel message to an instrument track's instrument (the piano
        roll's auditioning); message thread. */
    void sendMIDI (const juce::String& trackID, juce::uint32 packed);
    /** A message from a MIDI keyboard (the MIDI input thread), arrived at
        timeMs (Time::getMillisecondCounterHiRes): to the instruments of the
        armed instrument tracks, and into the MIDI recording. */
    void receiveLiveMIDI (juce::uint32 packed, double timeMs);

    // MIDI recording ------------------------------------------------------------------

    /** A keyboard message and where it belongs on the timeline (what was heard when it came). */
    struct CapturedMIDI
    {
        double seconds = 0.0;
        juce::uint32 message = 0;
    };
    /** The messages captured since the last call (message thread). */
    std::vector<CapturedMIDI> drainCapturedMIDI();
    /** The time range a MIDI recording takes notes in (from the start or punch-in to the punch-out). */
    std::pair<double, double> midiRecordingRange() const { return midiRange; }
    /** Told when a record pass with MIDI tracks ends, with the heard time it ended at;
        the last messages can still be drained then. Before onTakesRecorded. */
    std::function<void (double stopTime)> onMIDIRecordingStopped;
    /** The current settings of a loaded insert or instrument ("vst3-state" or "binary-plist", base64). */
    std::optional<PluginStateDocument> capturePluginState (const juce::String& pluginID) const;
    /** Drops every loaded plug-in: the next syncTracks loads them anew with
        the document's saved settings (a project being opened). */
    void releasePlugins();
    /** Called in it: windows that hold on to a plug-in close. */
    std::function<void()> onPluginsReleased;
    PluginCatalog& pluginCatalog() { return host.catalog(); }
    /** The master plug-ins' latency in seconds (heard later than played). */
    double masterPluginLatency() const;

    /** The clicks and the plug-ins' bars and beats; the MIDI clips follow at syncTracks. */
    void setTempoMap (const TempoMap& tempoMap);
    /** Passes the song's tempos to instruments that take them through ARA. */
    ARATempoBridge& araTempoBridge() { return *tempoBridge; }
    void setMetronome (bool enabled, double timingOffsetMs, double volume);
    void setMasterVolume (float volume);
    void setManualRecordingCompensationMs (double ms);

    // Transport ----------------------------------------------------------------

    struct StartOptions
    {
        bool recordArmedTracks = true;
        std::optional<double> punchIn, punchOut;   // seconds, only when the punch range is on
        double rollbackDuration = 0.0;             // seconds; 0 = off
        std::optional<double> songEndTime;
        juce::File recordingsFolder;
        /** Instrument tracks recording the keyboard (when recordArmedTracks). */
        std::vector<juce::String> midiRecordTracks;
        /** Quiet before the pre-roll (an offline export: delays and plug-ins settle). */
        juce::int64 leadInFrames = 0;
    };

    /** Starts playback, or recording on armed audio tracks. */
    void start (const ProjectDocument& doc, const StartOptions& options);

    /** Why the last start() did not record (nothing plays then). */
    /** missingInputs: armed tracks are set to inputs the device does not have. */
    enum class RecordingStart { ok, noInput, cannotCreateFile, missingInputs };
    RecordingStart recordingStart() const { return recordingStartResult; }

    /** Stops; with atSongEnd the playhead is left on the song end flag and takes are cut there. */
    void stop (bool atSongEnd = false);

    bool isPlaying() const { return playing; }
    bool isRecording() const { return recording; }
    bool isPunchRecording() const { return punchRecording; }
    /** True from the start of a recording pass to its stop (also while waiting for punch-in). */
    bool isRecordPass() const { return recordPass; }
    /** A record pass that records the keyboard into instrument tracks. */
    bool isMIDIRecordPass() const { return midiRecordPass; }

    /** The position heard now while playing; the playhead otherwise. */
    double currentTime() const;
    /** Repeats this range (quarter-note beats) in plain playback; nullopt: no
        range. entering: playback running before the range goes to its start at
        once, instead of when it gets there. */
    void setRepeatRange (const std::optional<std::pair<double, double>>& beats, bool entering = false);
    /** Moves the playhead (stopped only; ProjectState stops first). */
    void setCurrentTime (double seconds);

    /** The punch range of the take being recorded, for drawing it. */
    std::optional<std::pair<double, double>> recordingTakePunch() const { return takePunch; }
    /** Where the takes being recorded start on the timeline (nullopt when not recording). */
    std::optional<double> recordingTakeStart() const;

    /** The waveform of a take being recorded: per livePeakFrames frames of
        the file, min and max of the first and the second channel. */
    struct LiveTake
    {
        int numChannels = 2;
        std::vector<float> peaks;   // minL, maxL, minR, maxR, …
        int count() const { return (int) (peaks.size() / 4); }
    };
    static constexpr int livePeakFrames = 512;
    /** The take being recorded on the track, or nullptr. */
    const LiveTake* liveTake (const juce::String& trackID) const;

    std::function<void (std::vector<RecordedTake>)> onTakesRecorded;
    std::function<void()> onReachSongEnd;
    /** Playback went to the start of the repeated range, at that time. */
    std::function<void (double)> onReturnToRepeatStart;
    /** A changed range reaches into what is already being played: the owner
        starts playback anew from that time. */
    std::function<void (double)> onRestartPlayback;
    /** A recording is not on the disk completely (the disk is full); it has
        been stopped and what there is handed to onTakesRecorded. */
    std::function<void()> onRecordingWriteFailed;

    // Master export ---------------------------------------------------------------

    enum class ExportStart { started, playing, noDevice, cannotCreateFile };
    /** Captures the master over [start, end) into file (32-bit float WAV, the
        device's rate): in real time as it plays, or offline (silently, usually faster). */
    ExportStart startExport (const ProjectDocument& doc, double start, double end, const juce::File& file, bool inRealTime);
    bool isExporting() const { return exportRun != nullptr; }
    /** How much of the range is captured, 0…1. */
    double exportFraction() const;
    bool isExportComplete() const;
    /** False once nothing more will be captured: complete, stopped or failed. */
    bool isExportRunning() const;
    enum class ExportProblem { none, readTimeout, writeFailed };
    /** Why an offline export ended early. */
    ExportProblem exportProblem() const;
    /** True while an instrument reads its sounds: a mix made now would lack them. */
    bool areInstrumentSoundsLoading() const;
    /** Stops playback, closes the file and puts the playhead back. True when
        the whole range was captured without a frame lost. */
    bool finishExport();
    /** Asks an offline render to end and waits for it up to the given seconds. False
        while it still runs (a plug-in may hang in there): finishExport would
        wait for it without limit, and nothing of the engine may be taken down. */
    bool stopExportRender (double seconds);
    /** For how many seconds the block an offline render is at has been under way
        (0 between blocks): a fraction of a second, unless a plug-in hangs in it. */
    double exportBlockAge() const;
    /** Where the playhead was before the export, and will be after it. */
    double timeBeforeExport() const { return exportPreviousTime; }
    /** The capture's sample rate (the device's when it started). */
    double exportSampleRate() const { return exportRate; }

    // Meters --------------------------------------------------------------------

    /** The peaks since the previous reading, taken 30 times a second; the
        listeners hear metersChanged() after each. Every view reads the same
        values (the meters fall back on their own). */
    struct MeterReadings
    {
        std::map<juce::String, StereoPeak> tracks, fx;
        StereoPeak master;
        std::vector<float> inputs;

        StereoPeak track (const juce::String& id) const { auto it = tracks.find (id); return it != tracks.end() ? it->second : StereoPeak {}; }
        StereoPeak fxChannel (const juce::String& id) const { auto it = fx.find (id); return it != fx.end() ? it->second : StereoPeak {}; }
        float input (juce::int64 channel) const { return channel >= 0 && channel < (juce::int64) inputs.size() ? inputs[(size_t) channel] : 0.0f; }
    };
    const MeterReadings& meters() const { return meterReadings; }

    /** Processing load and dropouts (the status bar's CPU indicator). */
    AudioLoadMonitor& loadMonitor() { return load; }

    double sampleRate() const { return rate.load(); }
    int inputChannelCount() const { return inputChannels.load(); }
    /** Whether the device in use has the input channels track is set to. */
    bool hasInput (const TrackDocument& track) const { return track.hasInput (inputChannels.load()); }
    /** Input + output latency of the device, plus the manual compensation, in seconds (±5 s). */
    double recordingPlacementCompensation() const;

    /** The tuner (TunerHost.swift / TunerFeed): MyTuner's kernel, fed with one
        input channel (0-based, of the active inputs) while it is active. It
        never touches the mix, so it opens and closes freely while playing. */
    fx::TunerKernel& tunerKernel() { return tuner; }
    void setTunerActive (bool active) { tunerActive.store (active); }
    void setTunerChannel (int channel) { tunerChannel.store (std::max (0, channel)); }

    /** The channel whose sound goes to the two captures below, or none. Only
        the metered channel copies its sound, and the copy never touches the
        mix, so it changes freely while playing or recording. Called again and
        again while a channel is metered: its object may be a new one. */
    void setMeteredChannel (const std::optional<ChannelMeterTarget>& target);
    /** What comes into the metered channel, just before its fader. */
    const ChannelMeterCapture& channelMeterInput() const { return meterInput; }
    /** What the metered channel sends on: after plug-ins, fader and pan. */
    const ChannelMeterCapture& channelMeterOutput() const { return meterOutput; }

    /** The window of an ARA plug-in showing clips of that track: a note held
        there is heard through the track, and it follows the transport. Called
        again and again while it is open. nullptr: none. */
    void setARAPreview (ara::Editor* editor, const juce::String& trackID);

private:
    /** The largest block rendered at once (longer device buffers are split). */
    static constexpr int maxChunkFrames = 2048;
    /** Automation lines are read every this many frames, the gain ramped between. */
    static constexpr int automationStepFrames = 64;

    /** A volume automation line as the audio thread reads it; no points = bypassed. */
    struct AutomationCurve
    {
        std::vector<VolumeAutomationPoint> points;
    };

    /** A line and the gain it gave last (audio thread), for the ramp. */
    struct Automation
    {
        RealtimeSwap<AutomationCurve> curve;
        std::vector<VolumeAutomationPoint> published;   // message thread: what curve holds
        bool hasPublished = false;                      // message thread
        float gain = 1.0f;                              // audio thread
        void set (std::vector<VolumeAutomationPoint> points);
    };

    /** What a channel plays before its fader. */
    enum class Source { clips, instrument, instrumentOutput, none };

    struct Channel
    {
        juce::String id;
        Source source = Source::clips;
        std::shared_ptr<TrackRenderer> renderer;   // audio tracks only
        std::atomic<float> volume { 1.0f }, pan { 0.0f };
        std::atomic<bool> audible { true }, dryAudible { true }, mono { false }, monitor { false }, inputStereo { true };
        std::atomic<ara::Editor*> preview { nullptr };   // never freed (ARAHost.h)
        std::atomic<bool> mainSilent { false };    // an instrument's main output off (solo through an output channel)
        std::atomic<int> inputOffset { 0 };
        std::atomic<float> peakLeft { 0.0f }, peakRight { 0.0f };
        // Latency compensation in frames (updateLatencies).
        std::atomic<int> readAhead { 0 };        // sources: where the sound starts, ahead of the transport
        std::atomic<int> insertLead { 0 };       // the sound entering the inserts
        std::atomic<int> automationLead { 0 };   // the sound reaching the automation gain
        std::atomic<int> alignDelay { 0 };       // an instrument's outputs waiting for its slowest one
        std::atomic<int> dryDelay { 0 };         // D for a channel going to MASTER
        Automation automation;
        float faderGain = 0.0f, gainLeft = 0.0f, gainRight = 0.0f, dryGain = 0.0f, mainGain = 1.0f;   // audio thread

        // Message thread.
        TrackPlaybackPlan plan;
        juce::String planKey;                      // what plan was made from
        juce::String kind, parentID, destinationID;   // destinationID empty: MASTER
        int outputBus = 0;                         // an output channel's bus of its instrument
        std::vector<MIDIClipDocument> midiClips;   // instrument tracks: what midiPlan is made from
        MIDIPlaybackPlan midiPlan;
        juce::uint64 midiPlanKey = 0;
        const InstrumentSlot* midiPlanSlot = nullptr;   // the instrument midiPlan was handed to
    };

    struct FXBus
    {
        juce::String id;
        std::atomic<float> volume { 1.0f }, pan { 0.0f };
        std::atomic<bool> audible { true };
        std::atomic<float> peakLeft { 0.0f }, peakRight { 0.0f };
        float inputGain = 0.0f, gainLeft = 0.0f, gainRight = 0.0f, outputGain = 0.0f;   // audio thread
    };

    /** One track's send to one FX channel: the level is 0 while the send is off. */
    struct SendSlot
    {
        std::atomic<float> level { 0.0f };
        float gain = 0.0f;   // audio thread
    };

    using Chain = std::vector<std::shared_ptr<PluginSlot>>;
    static int latencyOf (const Chain& chain) noexcept;

    /** A stereo delay of up to a second (the latency compensation). */
    struct Delay
    {
        juce::AudioBuffer<float> buffer;
        int size = 0, position = 0;
        void allocate (double sampleRate);
        void process (float* left, float* right, int frames, int delay) noexcept;
    };

    /** What the audio thread renders; replaced as a whole when tracks, FX
        channels, sends or plug-in chains change. */
    struct Graph
    {
        struct Route { int fx = 0; std::shared_ptr<SendSlot> slot; };
        struct Track
        {
            std::shared_ptr<Channel> channel;
            std::shared_ptr<InstrumentSlot> instrument;   // its own, or its parent's for an output channel
            int outputBus = 0;                            // the instrument's output it plays
            int destination = -1;                         // index in tracks; -1: MASTER
            bool hasInput = false;                        // other channels go to it
            std::vector<Route> sends;
            Chain chain;
            Delay dryDelay, alignDelay;
        };
        /** Sources before their destinations. */
        std::vector<Track> tracks;
        /** Each instrument once, with the channel whose read-ahead it renders at. */
        std::vector<std::pair<std::shared_ptr<InstrumentSlot>, std::shared_ptr<Channel>>> instruments;
        std::vector<std::shared_ptr<FXBus>> fx;
        std::vector<Chain> fxChains;
        std::vector<Delay> fxDelays;
        Chain master;
        juce::AudioBuffer<float> fxBuffers;     // two channels per FX channel, maxChunkFrames long
        juce::AudioBuffer<float> inputBuffers;  // two channels per track, maxChunkFrames long
    };

    struct RecordSession
    {
        struct Take
        {
            juce::String trackID;
            juce::File file;
            int firstChannel = 0, secondChannel = 0;   // input channels (the same for a mono take)
            int numChannels = 2;
            std::shared_ptr<std::atomic<bool>> writeFailed = std::make_shared<std::atomic<bool>> (false);
            std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;
            std::atomic<juce::int64> written { 0 }, dropped { 0 };   // frames

            // Live waveform: min, max per channel for each livePeakFrames
            // frames, from the audio thread to the message thread.
            juce::AbstractFifo fifo { 16384 };
            std::vector<float> fifoData = std::vector<float> (16384 * 4);
            float accumulatedMin[2] { 0, 0 }, accumulatedMax[2] { 0, 0 };   // audio thread
            int accumulatedFrames = 0;                                      // audio thread

            bool hasLostFrames() const { return writeFailed->load() || dropped.load() > 0; }
        };
        std::vector<std::unique_ptr<Take>> takes;
    };

    class OfflineRender;
    /** A master export being captured: the frames heard from startFrame to endFrame. */
    struct ExportRun
    {
        ExportRun();
        ~ExportRun();
        juce::File file;
        std::shared_ptr<std::atomic<bool>> writeFailed = std::make_shared<std::atomic<bool>> (false);
        std::unique_ptr<juce::AudioFormatWriter::ThreadedWriter> writer;   // real time
        std::unique_ptr<juce::AudioFormatWriter> fileWriter;               // offline: written directly
        juce::int64 startFrame = 0, endFrame = 0;   // heard timeline frames
        int latency = 0;                            // the master plug-ins', at the start
        std::atomic<juce::int64> written { 0 }, dropped { 0 };

        // Offline.
        bool offline = false;
        double startSeconds = 0.0;
        juce::uint32 renderFrom = 0;                // when the thread starts (getMillisecondCounter)
        BlockWait wait;
        std::atomic<bool> ended { false };          // the thread has nothing more to do
        std::atomic<double> blockStart { 0.0 };     // of the block under way (hi-res ms), or 0
        std::atomic<ExportProblem> problem { ExportProblem::none };
        std::unique_ptr<OfflineRender> render;      // last: gone before what it uses
    };
    /** Offline blocks, the Mac's OfflineMasterRender.framesPerCycle. */
    static constexpr int offlineBlockFrames = 512;
    static constexpr double offlineLeadSeconds = 0.5;
    std::atomic<bool> renderingOffline { false };   // the engine is off its device
    BlockWait* blockWait = nullptr;                 // set only while no audio thread runs
    void enterOfflineRendering();
    void beginOfflineRender();
    void leaveOfflineRendering();
    std::unique_ptr<ExportRun> exportRun;           // message thread
    std::atomic<ExportRun*> audioExport { nullptr }; // what the audio thread writes to
    double exportRate = 0.0, exportPreviousTime = 0.0;
    void writeExport (ExportRun& run, const float* left, const float* right, int frames) noexcept;

    enum class Command { none, start, stop };

    AudioDeviceService& devices;
    PluginHost host;   // outlives every plug-in below
    juce::ListenerList<Listener> listeners;

    // Plug-ins (message thread).
    std::map<juce::String, std::shared_ptr<PluginSlot>> pluginSlots;
    std::map<juce::String, Chain> trackChains, fxChains;
    Chain masterChain;
    std::set<juce::String> unavailablePlugins;
    std::map<juce::String, int> failedPlugins;   // plug-in ID → catalog generation it failed at
    std::atomic<int> masterLatencyFrames { 0 };
    std::map<juce::String, std::shared_ptr<InstrumentSlot>> instrumentSlots;   // by track ID
    // Out of the engine, for the next track that wants one (parkInstrument).
    std::vector<std::shared_ptr<InstrumentSlot>> parkedInstruments;
    double lastParked = 0.0;   // Time::getMillisecondCounterHiRes
    void parkInstrument (const std::shared_ptr<InstrumentSlot>& slot);
    std::shared_ptr<InstrumentSlot> takeParkedInstrument (const TrackPluginDescriptor& descriptor, const juce::MemoryBlock* state, double sampleRate);
    void disposeOfParkedInstruments();
    void emptyGraph();
    std::unique_ptr<ARATempoBridge> tempoBridge;
    void instrumentsChanged();
    // The keyboard (MIDI input thread) under midiTargetsLock: the instruments
    // of the armed instrument tracks, and the recording's capture.
    juce::SpinLock midiTargetsLock;
    std::vector<std::shared_ptr<InstrumentSlot>> midiTargets;
    bool capturingMIDI = false;
    std::vector<std::pair<double, juce::uint32>> capturedMIDI;   // arrival time (ms), message
    std::set<juce::String> armedInstrumentTracks;                // message thread
    void updateLiveMIDITargets();
    std::pair<double, double> midiRange { 0.0, 0.0 };
    bool midiRecordPass = false;
    /** The heard timeline position at a time of Time::getMillisecondCounterHiRes. */
    double heardTimeAt (double timeMs) const;
    // The last callback's start: its time and transport frame (a sequence lock).
    std::atomic<juce::uint32> clockSequence { 0 };
    std::atomic<double> clockTimeMs { 0.0 };
    std::atomic<juce::int64> clockFrame { 0 };
    void syncPlugins (const ProjectDocument& doc);
    void syncInstrumentPlans (const TempoMap& tempoMap);
    /** Where a track's output goes: a valid destination's ID, empty for MASTER. */
    static juce::String resolvedDestination (const TrackDocument& track, const std::map<juce::String, const TrackDocument*>& byID);
    /** Sets every channel's latency compensation; true when D or a read-ahead changed. */
    bool updateLatencies();
    /** D + the largest channel latency: how much earlier playback starts. */
    int preRollFrames() const { return preRoll; }
    int preRoll = 0;
    std::atomic<int> compensation { 0 };   // D, frames
    TempoMap planTempoMap, currentTempoMap;
    juce::TimeSliceThread writerThread { "MyDAW.RecordingWriter" };

    // Message thread state.
    std::map<juce::String, std::shared_ptr<Channel>> channels;
    std::vector<juce::String> channelOrder;
    std::map<juce::String, std::shared_ptr<FXBus>> fxBuses;
    std::vector<juce::String> fxOrder;
    std::map<std::pair<juce::String, juce::String>, std::shared_ptr<SendSlot>> sendSlots;   // (track, FX channel)
    juce::String graphKey;
    Automation masterAutomation;
    MeterReadings meterReadings;
    void readMeters();
    double rendererRate = 0.0;
    bool playing = false, recording = false, punchRecording = false, recordPass = false;
    bool rollbackPass = false;
    double storedTime = 0.0;
    double startTime = 0.0;
    std::optional<double> punchIn, punchOut, songEnd;
    std::optional<std::pair<double, double>> takePunch;
    std::set<juce::String> punchArmedTracks;
    int punchState = 0;
    /** Let go past the song end flag: as if started there, it stops nothing. */
    bool reachedSongEnd = false;

    /** The range plain playback repeats, in quarter-note beats (nullopt: none).
        Recordings and exports never do. */
    std::optional<std::pair<double, double>> repeatBeats;
    /** Plain playback runs: not a recording, not an export. */
    bool isRepeatablePass = false;
    /** Where the running clock is in the song. */
    TransportLoop transportLoop;
    double lastTimerTime = 0.0;   // to see the position go back
    std::optional<std::pair<double, double>> repeatSeconds() const;
    TransportLoop loopOver (const std::optional<std::pair<double, double>>& range, juce::int64 offset) const;
    void updateTransportLoop (bool entering);
    void applyTransportLoop (const TransportLoop& loop);
    /** The clock heard now, in seconds: the position if no range had turned back. */
    double heardClock() const;
    double recordingStartTime = 0.0;
    double recordingCompensation = 0.0;
    std::unique_ptr<RecordSession> session;
    /** Sessions the audio thread had taken but did not give back when recording
        stopped (a device that stalled); see collectAbandonedSessions(). */
    std::vector<std::unique_ptr<RecordSession>> abandonedSessions;
    static bool closeTake (RecordSession::Take&);
    void collectAbandonedSessions();
    std::map<juce::String, LiveTake> liveTakes;
    double manualCompensationMs = 0.0;
    void drainLivePeaks();

    // Shared with the audio thread.
    RealtimeSwap<Graph> graphSwap;
    RealtimeSwap<TempoMap> tempoSwap;
    RealtimeSwap<TransportLoop> loopSwap;
    AudioLoadMonitor load;
    std::atomic<double> idleTime { 0.0 };   // the playhead while stopped (automation holds there)
    std::atomic<double> rate { 0.0 };
    std::atomic<int> inputChannels { 0 };
    std::atomic<int> inputLatency { 0 }, outputLatency { 0 };
    std::atomic<bool> deviceRunning { false };
    std::atomic<int> commandGeneration { 0 }, handledGeneration { 0 };
    std::atomic<Command> command { Command::none };
    std::atomic<juce::int64> commandFrame { 0 }, commandStartFrame { 0 };
    std::atomic<RecordSession*> commandSession { nullptr };   // whoever exchanges it for null has the session
    std::atomic<juce::int64> renderedFrame { 0 };
    std::atomic<bool> metronomeOn { false };
    std::atomic<double> metronomeOffsetMs { 0.0 }, metronomeVolume { 1.0 };
    std::atomic<float> masterVolume { 1.0f };
    std::atomic<float> masterPeakLeft { 0.0f }, masterPeakRight { 0.0f };
    std::array<std::atomic<float>, 256> inputPeaks;   // as many as AudioDeviceService opens
    fx::TunerKernel tuner;
    std::atomic<bool> tunerActive { false }, tunerReady { false };
    std::atomic<int> tunerChannel { 0 };
    /** The metered Channel or FXBus, or this engine for MASTER; only compared
        on the audio thread, never followed. */
    std::atomic<const void*> metered { nullptr };
    ChannelMeterCapture meterInput, meterOutput;

    // Audio thread state.
    const TempoMap* audioTempoMap = nullptr;   // for one callback
    bool audioPlaying = false;
    juce::int64 transportFrame = 0;   // the clock; audioLoop gives the song position
    TransportLoop audioLoop;
    juce::int64 audioStartFrame = 0;   // the start position; before it is the pre-roll
    RecordSession* audioSession = nullptr;
    float masterGain = 1.0f;
    juce::AudioBuffer<float> mixBuffer, trackBuffer;
    juce::AudioBuffer<float> clickNormal, clickAccent;
    struct ClickVoice { const float* data = nullptr; int length = 0, position = 0; float gain = 0.0f; };
    std::array<ClickVoice, 4> clickVoices {};
    juce::HeapBlock<float> silence;
    int chunkFrames = 0;

    // AudioIODeviceCallback
    void audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs, float* const* outputs,
                                           int numOutputs, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override;

    void timerCallback() override;

    void renderChunk (const float* const* inputs, int numInputs, int inputOffset, float* left, float* right,
                      int frames, Graph* graph) noexcept;
    /** Multiplies by the line's gain, read every automationStepFrames frames from the clock frame on. */
    void applyAutomation (Automation& automation, float* l, float* r, int frames, juce::int64 clock) noexcept;
    /** The transport for the plug-ins of the next chain; clock: the clock frame its sound is due at. */
    void setPlayHead (juce::int64 clock) noexcept;
    void publishGraph();
    void setStoredTime (double t);
    void addClicks (float* left, float* right, int frames) noexcept;
    void writeTakes (const float* const* inputs, int numInputs, int inputOffset, int frames) noexcept;
    void postCommand (Command c, juce::int64 frame, RecordSession* s, juce::int64 startFrame = 0);
    bool waitForAudioThread();
    void rebuildForSampleRate();
    void updatePunchState();
    static constexpr int recordingBits = 24;
    RecordingStart recordingStartResult = RecordingStart::ok;
    void setRecordingMuted (const std::set<juce::String>& trackIDs);
    /** The files of the armed tracks; nullptr when one cannot be made (recordingStartResult says why). */
    std::unique_ptr<RecordSession> createSession (const ProjectDocument& doc, const std::vector<const TrackDocument*>& armed,
                                                  const juce::File& folder);
    void notify();

    // Last, so the inputs close before anything they deliver to goes.
    MIDIInputService midiInputService;

public:
    /** The MIDI inputs (for the status bar). */
    MIDIInputService& midiInputs() { return midiInputService; }

private:
    JUCE_DECLARE_WEAK_REFERENCEABLE (AudioEngine)
    JUCE_DECLARE_NON_COPYABLE (AudioEngine)
};
} // namespace mydaw
