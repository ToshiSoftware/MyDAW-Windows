// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Units and references of the command layer (ControlReferences.swift;
// docs/AI_CONTROL_PLAN §4.2, §4.3), and the project as JSON
// (StateSerializer.swift, §7).
//
// Positions: a "bar:beat:tick" string (1-based bar and beat of the time
// signature there, ticks at 960 per quarter note scaled to its beat), a number
// of quarter-note beats from the start (the unit the project file uses), or
// an object {"sec": s} / {"beat": b} / {"bbt": "…"} / {"tick": t}.
//
// The TrackDocument pointers returned point into the document's vectors:
// look a track up again by its ID after anything that adds or removes tracks.

#pragma once

#include "ControlProtocol.h"
#include "../Models/ProjectDocument.h"

namespace mydaw
{
class ProjectState;
}

namespace mydaw::control
{
namespace Units
{
    /** "4/4". */
    juce::String meterText (const MusicalMeter& meter);

    double secondsOfTicks (double ticks, const ProjectState& state);
    double ticksOfSeconds (double seconds, const ProjectState& state);
    /** Ticks from the start for a "bar:beat:tick" string. */
    double ticksOfBBT (const juce::String& text, const ProjectState& state, const juce::String& field);
    /** A position in seconds from any of the accepted forms. */
    double secondsFrom (const juce::var& value, const ProjectState& state, const juce::String& field);
    std::optional<double> position (const Params& params, const juce::String& key, const ProjectState& state);
    juce::String bbtText (double ticks, const ProjectState& state);
    /** How positions are returned: {sec, beat, bbt}. */
    juce::var positionJSON (double seconds, const ProjectState& state);
    juce::var positionJSONOfTicks (juce::int64 ticks, const ProjectState& state);

    /** dB of a linear gain, -inf for silence (rounded to 0.01 dB). */
    double decibels (double gain);
    float gainOfDecibels (double decibels);
    /** A dB parameter: a number or "-inf". */
    std::optional<double> decibels (const Params& params, const juce::String& key);
}

namespace References
{
    /** Every track in row order (folder rows left out), as numbered by "track": 3.
        Takes are not tracks here: they go by "track" and "take". */
    std::vector<TrackDocument*> arrangerTracks (ProjectState& state);
    std::vector<TrackFolderDocument*> folders (ProjectState& state);

    /** A track by ID, arranger index (1-based) or exact name. */
    TrackDocument& track (const juce::var& value, ProjectState& state, const juce::String& field = "track");
    TrackDocument& track (const Params& params, ProjectState& state, const juce::String& key = "track");
    /** The take named by "take" (its number) of the track named by "track". */
    TrackDocument& take (const Params& params, ProjectState& state, const juce::String& key = "take");
    TrackDocument& take (const Params& params, const juce::String& key, const TrackDocument& parent, ProjectState& state);
    /** 1-based arranger index, nullopt when not found. */
    std::optional<int> arrangerIndex (const TrackDocument& track, ProjectState& state);

    FXChannelDocument& fxChannel (const juce::var& value, ProjectState& state, const juce::String& field = "fx");
    TrackFolderDocument& folder (const juce::var& value, ProjectState& state, const juce::String& field = "folder");
    TrackDocument& bus (const juce::var& value, ProjectState& state, const juce::String& field = "bus");

    /** A plug-in from a list by exact name, by name without the vendor
        ("Vendor: Bass" → "Bass"), or by a unique case-insensitive part. */
    TrackPluginDescriptor plugin (const juce::String& text, const std::vector<TrackPluginDescriptor>& list,
                                  const juce::String& kindName, const juce::String& field);

    bool isUUID (const juce::String& text);
}

namespace Colors
{
    /** "#RRGGBB" or a few names. */
    std::optional<ColorDocument> color (const Params& params, const juce::String& key);
}

namespace StateSerializer
{
    /** Every tempo and time signature of the song (project.get_tempo_map). */
    juce::var tempoMap (ProjectState& state);
    juce::var state (ProjectState& state, bool full);
    juce::var transport (ProjectState& state);
    juce::var track (const TrackDocument& track, std::optional<int> index, ProjectState& state, bool full);
    juce::var audioClip (const ClipDocument& clip, int index, ProjectState& state);
    juce::var midiClip (const MIDIClipDocument& clip, int index, ProjectState& state);
    juce::var plugins (const std::vector<TrackPluginDescriptor>& plugins, bool full);
    /** -1…1 as -100…100 (0.1 steps). */
    double pan (double value);
    juce::String outputName (const TrackDocument& track, ProjectState& state);
    /** From the first clip's start to the last clip's end, in seconds. */
    std::optional<std::pair<double, double>> contentRange (const TrackDocument& track, ProjectState& state);
    /** The chord track's chords (ChordCommands.cpp). */
    juce::var chordsJSON (ProjectState& state);
}
} // namespace mydaw::control
