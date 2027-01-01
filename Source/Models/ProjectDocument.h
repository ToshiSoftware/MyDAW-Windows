// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The .mydaw file (JSON, version 8, or 9 when only a newer MyDAW can read all of it). Mirrors ../MyDAW/Sources/Models/
// ProjectDocument.swift and the Codable types it contains: the same keys,
// the same defaults for absent keys, the same clamping on reading, and the
// same rules for what makes a file unreadable. A project saved here opens in
// the Mac version and the other way round.
//
// Swift Codable conventions reproduced here:
//  - UUID: uppercase hyphenated string.  Data: base64 string (kept as is).
//  - Optional properties are left out when nil (encodeIfPresent).
//  - Enums with raw values are their raw value; FadeCurve (an enum with an
//    associated value) is {"auto":{}}, {"equalPower":{}} or {"bend":{"midpoint":x}}.
//  - MIDINote / MIDIChannelEvent are arrays of integers.

#pragma once

#include "ChordTrack.h"
#include "ClipTempo.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <optional>
#include <vector>

namespace mydaw
{
/** ProjectFileLimits in the Swift source. */
namespace ProjectFileLimits
{
    constexpr double maximumSeconds = 1e8;   // about three years
    double seconds (double value);
    constexpr double maximumBeats = 1e8;
    double beats (double value);
    constexpr juce::int64 maximumInputChannel = 1023;
    std::optional<double> sampleRate (std::optional<double> value);
}

struct ColorDocument
{
    double red = 1.0, green = 1.0, blue = 1.0, opacity = 1.0;
};

struct VolumeAutomationPoint
{
    juce::String id;
    double time = 0.0;
    double level = 0.0;
    /** Bends the line from this dot to the next: 0 straight, up to +1 bulging
        upwards, down to -1 downwards (V5.0; saved only when not 0). */
    double curve = 0.0;
};

struct PluginCompatibilityProfile
{
    juce::String ui = "automatic";   // automatic, custom, customMainThread, genericOnly, disabled
    juce::int64 requestTimeoutMs = 3000;
    std::optional<juce::String> notes;
};

struct TrackPluginDescriptor
{
    juce::String id;
    juce::String name = "Audio Unit";
    juce::String kind = "AU";        // "AU" or "VST3"
    std::optional<juce::String> bundleURL;
    juce::int64 componentType = 0;
    juce::int64 componentSubType = 0;
    juce::int64 componentManufacturer = 0;
    juce::int64 componentFlags = 0;
    std::optional<juce::String> pluginUID;
    std::optional<juce::String> version;
    bool enabled = true;
    PluginCompatibilityProfile compatibility;
};

struct FXSend
{
    juce::String id;
    juce::String fxChannelID;
    float level = 0.0f;
    bool enabled = true;
};

struct FadeCurve
{
    enum class Kind { automatic, equalPower, bend };
    Kind kind = Kind::automatic;
    double midpoint = 0.5;           // bend only
};

/** Length (seconds; 0: none) and shape of the fades clips get by themselves
    (ClipFadeSettings in ClipLayering.swift, AutomaticFades.h). */
struct ClipFadeSettings
{
    static constexpr double defaultDuration = 0.01;   // as for punch-in takes
    /** Longest fade the dialog or a project file can ask for. */
    static constexpr double maximumDuration = 10.0;

    double inDuration = defaultDuration;
    double outDuration = defaultDuration;
    /** .automatic: worked out from what the fade crosses. */
    FadeCurve inCurve, outCurve;

    double duration (bool atStart) const { return atStart ? inDuration : outDuration; }
    const FadeCurve& curve (bool atStart) const { return atStart ? inCurve : outCurve; }
    bool isDefault() const
    {
        return inDuration == defaultDuration && outDuration == defaultDuration
            && inCurve.kind == FadeCurve::Kind::automatic && outCurve.kind == FadeCurve::Kind::automatic;
    }
};

struct ClipDocument
{
    static constexpr double maximumGainDB = 36.0;   // AudioClip.maximumGainDB

    juce::String id;
    double startTime = 0.0;
    double sourceStartTime = 0.0;
    double duration = 0.0;
    double originalDuration = 0.0;
    double gainDB = 0.0;
    bool isMuted = false;
    double fadeInDuration = 0.0;
    double fadeOutDuration = 0.0;
    FadeCurve fadeInCurve;
    FadeCurve fadeOutCurve;
    /** The number of the take a clip on a track was copied or moved from, shown on
        the clip. Absent for clips in takes and all others (V5.2). */
    std::optional<int> sourceTakeNumber;
    /** The tempo it was recorded at; absent until the song's tempo changes or
        the clip is taken out of following it (V6.0). */
    std::optional<ClipTempo> tempo;
    juce::String filePath;           // relative to the project folder, "/" separators

    /** Every clip does, unless the user took it out. */
    bool followsTempo() const { return ! tempo || tempo->follows; }
    /** Plays a converted copy of its recording (another tempo or pitch). */
    bool playsCopy() const { return tempo && tempo->rendered; }
    /** Heard at another tempo than it was recorded at. */
    bool isStretched() const { return tempo && tempo->isStretched(); }
    std::optional<ClipPitch> pitch() const { return tempo ? tempo->pitch : std::nullopt; }
    /** What was changed in an ARA plug-in. */
    std::optional<ClipARAEdit> araEdit() const { return tempo ? tempo->ara : std::nullopt; }
    /** The recording, also when a converted copy of it is played. */
    const juce::String& recordingPath() const { return playsCopy() ? tempo->rendered->original : filePath; }
    /** Every file the clip needs: the one it plays and, for a converted copy, what it is made from. */
    std::vector<juce::String> filePaths() const;
    /** Writes every one of them another way (another base folder). */
    void changeFilePaths (const std::function<juce::String (const juce::String&)>& change);
};

struct MIDINote
{
    juce::int64 startTick = 0;
    juce::int64 lengthTicks = 1;
    int pitch = 60;
    int velocity = 100;
    int channel = 0;
    bool isMuted = false;
};

struct MIDIChannelEvent
{
    juce::int64 tick = 0;
    int status = 0xB0;
    int data1 = 0;
    int data2 = 0;
};

struct MIDIClipDocument
{
    juce::String id;
    juce::int64 startTick = 0;
    juce::int64 lengthTicks = 0;
    juce::int64 contentOffsetTicks = 0;
    bool isMuted = false;
    std::vector<MIDINote> notes;
    std::vector<MIDIChannelEvent> events;
};

struct ExportSettings
{
    juce::String format = "wav";     // wav, mp3
    double sampleRate = 48000.0;
    juce::int64 wavBitDepth = 24;
    juce::String mp3Mode = "constant";   // constant, variable
    juce::int64 mp3Bitrate = 320;
    juce::int64 mp3VBRQuality = 0;   // 0, 2, 4
    /** Rendered as it plays (for plug-ins that cannot work offline) instead of
        offline, as fast as the PC can. */
    bool rendersInRealTime = false;
    void normalize();
};

struct TrackDocument
{
    static constexpr double defaultTrackHeight = 170.0;
    static constexpr double defaultTakeHeight = 85.0;
    double defaultHeight() const { return kind == "take" ? defaultTakeHeight : defaultTrackHeight; }
    /** Whether an audio device with this many inputs has the one the track is
        set to. A stereo track on input 1 of a one-channel device takes it on
        both sides. */
    bool hasInput (int deviceInputs) const
    {
        const auto last = channelMode != "Mono" && inputChannelIndex > 0 ? inputChannelIndex + 1 : inputChannelIndex;
        return inputChannelIndex >= 0 && last < std::max (1, deviceInputs);
    }

    juce::String id;
    juce::String kind = "audio";     // audio, instrument, instrumentOutput, bus, take (Takes.h)
    juce::String name;
    juce::String channelMode = "Stereo";   // Mono, Stereo
    juce::int64 inputChannelIndex = 0;
    bool isRecordArmed = false;
    bool isMuted = false;
    bool isSoloed = false;
    bool isInputMonitoring = false;
    float volume = 1.0f;
    float pan = 0.0f;
    double trackHeight = defaultTrackHeight;
    ColorDocument color;
    std::optional<juce::String> folderID;
    std::optional<juce::String> selectedClipId;
    std::vector<ClipDocument> clips;
    std::vector<TrackPluginDescriptor> plugins;
    std::vector<FXSend> fxSends;
    std::optional<TrackPluginDescriptor> instrument;
    std::vector<MIDIClipDocument> midiClips;
    std::optional<juce::String> parentTrackID;
    juce::int64 outputBus = 0;
    std::optional<juce::String> outputDestinationID;
    bool areOutputChannelsHidden = false;
    bool isVolumeAutomationEnabled = false;
    std::vector<VolumeAutomationPoint> volumeAutomation;
    /** An audio track's takes are shown (V5.2). */
    bool areTakesShown = false;
    /** In the file only: the number of the take whose R is on (Takes::forSaving). */
    std::optional<int> armedTakeNumber;
};

struct TrackFolderDocument
{
    juce::String id;
    juce::String name = "Folder";
    ColorDocument color { 0.55, 0.65, 0.70, 1.0 };
    bool isOpen = true;
    bool isMuted = false;
    bool isSoloed = false;
    bool isGroup = false;   // its audio tracks are operated as one (FolderGroup.h); absent before 5.4
    juce::int64 position = std::numeric_limits<juce::int64>::max();
};

struct FXChannelDocument
{
    juce::String id;
    juce::String name;
    float volume = 1.0f;
    float pan = 0.0f;
    bool isMuted = false;
    bool isSoloed = false;
    ColorDocument color;
    std::vector<TrackPluginDescriptor> plugins;
};

struct PluginStateDocument
{
    juce::String pluginID;
    juce::String stateData;          // base64, as Swift encodes Data
    juce::String format = "binary-plist";
};

/** The range shared by the punch and the repeat. */
struct PunchRangeDocument
{
    double startBeat = 4.0;
    double endBeat = 8.0;
    bool enabled = false;
    /** Playback repeats the range. Never on together with enabled (the punch). */
    bool repeats = false;
};

struct SongRangeDocument
{
    std::optional<double> startBeat;
    std::optional<double> endBeat;
};

struct ProjectDocument
{
    /** The newest format this version writes and reads. */
    static constexpr int currentVersion = 11;

    int version = 8;                 // as read; written by versionToWrite()
    /** Only what older versions cannot read makes it a newer file: tempo or
        time signature changes, stretched clips, clips that do not follow (9),
        changes of pitch (10), edits made in ARA plug-ins (11). */
    int versionToWrite() const;
    double pixelsPerSecond = 80.0;
    std::optional<juce::String> selectedTrackId;
    double currentTime = 0.0;
    double timelineScrollTime = 0.0;
    bool showsBeats = true;
    /** Saved as "bpm" and "meter" (its start) and, when anything changes in
        the song, "tempoMap". */
    TempoMap tempoMap;
    /** The tempo track's row under the ruler. */
    bool showsTempoTrack = false;
    bool metronomeEnabled = false;
    double metronomeTimingOffsetMs = 0.0;
    double metronomeVolume = 1.0;
    float masterVolume = 1.0f;
    bool isMasterVolumeAutomationEnabled = false;
    std::vector<VolumeAutomationPoint> masterVolumeAutomation;
    double manualRecordingCompensationMs = 0.0;
    double waveformVerticalScale = 1.0;
    double trackHeightScale = 1.0;
    std::vector<TrackDocument> tracks;
    std::vector<TrackFolderDocument> folders;
    std::vector<FXChannelDocument> fxChannels;
    std::vector<TrackPluginDescriptor> masterPlugins;
    std::vector<PluginStateDocument> pluginStates;
    PunchRangeDocument punchRange;
    SongRangeDocument songRange;
    /** Absent until it is first shown (and before V5.0). */
    std::optional<ChordTrackDocument> chordTrack;
    /** Hiding the row keeps its chords. */
    bool showsChordTrack = false;
    /** The chord track while its row is shown. */
    const ChordTrackDocument* visibleChordTrack() const { return showsChordTrack && chordTrack ? &*chordTrack : nullptr; }
    std::optional<juce::String> masterExportFileName;
    std::optional<ExportSettings> masterExportSettings;
    std::optional<juce::String> masterExportFolderPath;
    std::optional<double> sampleRate;
    /** The fades given to clip edges from now on; absent in the file when they are the defaults (6.0). */
    ClipFadeSettings fadeSettings;
    /** In an autosave only: the file name of the project it was made from. */
    std::optional<juce::String> autosaveOf;

    /** What ProjectState starts with: the tracks "Audio 1" (armed) and "Audio 2". */
    static ProjectDocument makeDefault();

    /** Parses a .mydaw file's text. On failure returns nullopt and fills errors. */
    static std::optional<ProjectDocument> fromJSON (const juce::String& text, juce::StringArray& errors);

    juce::var toVar() const;
    juce::String toJSON() const;
    /** Text that differs only when the project itself does, not its view:
        playhead, scroll, zoom and selection are left out. */
    juce::String contentJSON() const;
};

/** The track colours new tracks cycle through (ProjectState.defaultColors). */
ColorDocument defaultTrackColor (int index);

} // namespace mydaw
