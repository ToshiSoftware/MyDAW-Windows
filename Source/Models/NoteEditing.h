// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The piano roll's note edits that need no project (MIDINote.overlapFixes,
// MIDIClip.timelineTick / audibleNotes, the controller lanes of
// PianoRollController.Lane, and the pieces of its quantize and endEdit).
// Notes keep content ticks; the clip maps them to the timeline.

#pragma once

#include "ProjectDocument.h"

#include <map>
#include <optional>
#include <set>

namespace mydaw::NoteEditing
{
inline juce::int64 timelineTick (const MIDIClipDocument& clip, juce::int64 contentTick)
{
    return clip.startTick + contentTick - clip.contentOffsetTicks;
}

inline juce::int64 endTick (const MIDIClipDocument& clip) { return clip.startTick + clip.lengthTicks; }

/** A note starting inside the visible part of the clip (it sounds). */
bool isAudible (const MIDIClipDocument& clip, const MIDINote& note);

bool sameNote (const MIDINote& a, const MIDINote& b);

/** Ticks of one grid step: division 4 = quarter, 16 = sixteenth; a triplet is 2/3 of it. */
juce::int64 gridTicks (int division, bool triplet);
/** tick on the nearest step (not below 0). */
juce::int64 nearestStep (juce::int64 tick, juce::int64 step);
/** The step at or before tick (not below 0). */
juce::int64 stepAtOrBefore (juce::int64 tick, juce::int64 step);

/** For notes of the same channel and pitch: a note overlapping the next one
    ends where that one starts; of two starting together the shorter is removed
    (MIDINote.overlapFixes). Indices into notes. */
struct OverlapFixes
{
    std::map<size_t, juce::int64> lengths;
    std::set<size_t> removed;
};
OverlapFixes overlapFixes (const std::vector<MIDINote>& notes);

/** Moves the notes at indices to the nearest grid lines: starts, ends, or the
    start keeping the length. A note whose end would reach its start keeps one step. */
void quantize (MIDIClipDocument& clip, const std::vector<size_t>& indices, juce::int64 step,
               bool starts, bool ends, bool keepLength);

/** The notes of after that were not in before (a multiset difference): what an edit added or changed. */
std::vector<MIDINote> changedNotes (const std::vector<MIDINote>& before, const std::vector<MIDINote>& after);

/** Widens the clip (to the bar) so the notes lie inside it, keeping them where they are. */
void fitClip (MIDIClipDocument& clip, const std::vector<MIDINote>& notes, juce::int64 ticksPerBar);

/** The lane under the notes (its tabs). */
enum class Lane { velocity, pitchBend, modulation, aftertouch };

/** 16383 for pitch bend, 127 for the others. */
int laneMaximum (Lane lane);
/** Where the graph starts before the first event (bend centred). */
int laneRestingValue (Lane lane);
/** Pitch bend, CC1 (modulation wheel) and channel pressure; never velocity. */
bool laneShows (Lane lane, const MIDIChannelEvent& event);
int laneValue (Lane lane, const MIDIChannelEvent& event);
std::optional<MIDIChannelEvent> laneEvent (Lane lane, juce::int64 tick, int value, int channel);
inline int eventChannel (const MIDIChannelEvent& e) { return e.status & 0x0F; }
} // namespace mydaw::NoteEditing
