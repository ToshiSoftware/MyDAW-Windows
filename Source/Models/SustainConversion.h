// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Works out what writing the sustain pedal (CC 64) into the notes of the
// selected MIDI clips changes (SustainConversion in
// ProjectState+MIDIClips.swift). A note let go while the pedal is down lasts
// until the pedal comes up, or until the same key sounds again. The pedal and
// the keys are those of the whole track, as in playback: a press may end in
// the next clip. As in instruments that know only on and off, 64 and up is
// down.

#pragma once

#include "ProjectDocument.h"

#include <map>
#include <optional>
#include <set>

namespace mydaw
{
struct SustainConversion
{
    struct ClipChange
    {
        juce::String trackID, clipID;
        std::vector<MIDINote> notes;
        std::vector<MIDIChannelEvent> events;
        juce::int64 lengthTicks = 0;
    };

    /** A press that holds notes of a clip and is not released in the clip nor
        within two bars after its end, in timeline ticks. */
    struct LongPress
    {
        juce::String trackName;
        juce::int64 startTick = 0, clipEndTick = 0;
        std::optional<juce::int64> endTick;   // nullopt: never released
    };

    std::vector<ClipChange> changes;
    std::vector<LongPress> longPresses;
    /** Notes whose length changes, and clips that grow. */
    int noteCount = 0, grownClipCount = 0;

    /** For the selected clips (clip IDs by track ID); nullopt when the pedal
        does nothing there. */
    static std::optional<SustainConversion> make (const std::vector<TrackDocument>& tracks,
                                                  const std::map<juce::String, std::set<juce::String>>& selection,
                                                  const TempoMap& tempoMap);
};
} // namespace mydaw
