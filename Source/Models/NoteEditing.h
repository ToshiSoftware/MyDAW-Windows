// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The piano roll's note edits that need no project (MIDINote.overlapFixes,
// MIDIClip.timelineTick / audibleNotes, the controller lanes of
// PianoRollController.Lane, and the pieces of its edits).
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

/** For notes of the same channel and pitch: a note overlapping the next one
    ends where that one starts; of two starting together the shorter is removed
    (MIDINote.overlapFixes). Indices into notes. */
struct OverlapFixes
{
    std::map<size_t, juce::int64> lengths;
    std::set<size_t> removed;
};
OverlapFixes overlapFixes (const std::vector<MIDINote>& notes);

/** Moves the notes at indices to the nearest grid lines, or strength percent
    of the way there: starts, ends, or the start keeping the length. A note
    whose end would reach its start keeps one step. swing: how late every second
    grid line is, in percent of a step (TempoMap::nearestGridLine). */
void quantize (MIDIClipDocument& clip, const std::vector<size_t>& indices, juce::int64 step, const TempoMap& tempoMap,
               bool starts, bool ends, bool keepLength, int strength = 100, int swing = 0);

/** Notes starting closer together than this (a 32nd note) are a chord for
    the legato, even when not played at quite the same time. */
constexpr juce::int64 chordSpreadTicks = 960 / 8;
/** Each note at indices ends where the next one of them starts, longer or
    shorter; the last ones keep their length. When they are one note or chord,
    the clip's next note counts instead. */
void legato (MIDIClipDocument& clip, const std::vector<int>& indices);

/** How far after the notes from first to last (timeline ticks) their copies
    go. The block runs over whole bars when it is longer than a bar, whole
    beats when longer than a beat, else whole grid steps: a pattern whose last
    note ends early still repeats in time. */
juce::int64 duplicateOffset (juce::int64 first, juce::int64 last, const TempoMap& tempoMap, juce::int64 gridTicks);

/** The velocities at a press (by note index) after the one of index anchor
    changed by change: all by the same ratio, each within 1-127. */
std::map<int, int> scaledVelocities (const std::map<int, int>& originals, int anchor, int change);

/** The notes of after that were not in before (a multiset difference): what an edit added or changed. */
std::vector<MIDINote> changedNotes (const std::vector<MIDINote>& before, const std::vector<MIDINote>& after);

// A time range on MIDI clips ------------------------------------------------------

/** From first to second (not included), in timeline ticks. */
using TickRange = std::pair<juce::int64, juce::int64>;
/** The part of the clip inside range; nullopt when it is outside. An edge very
    close to an end of the clip counts as that end, so a drag that just misses
    it leaves no sliver. */
std::optional<TickRange> partOf (const MIDIClipDocument& clip, TickRange range);
/** Cuts the clip down to range, its notes staying in place. */
void keepRange (MIDIClipDocument& clip, TickRange range);
/** The MIDI inside range, as new clips. */
std::vector<MIDIClipDocument> piecesIn (const std::vector<MIDIClipDocument>& clips, TickRange range);
/** Splits the clips at both edges of range and puts the pieces cut out on top,
    as ProjectState::splitAtTimeSelection does with audio. */
void splitAtRange (std::vector<MIDIClipDocument>& clips, TickRange range);
/** Removes the MIDI inside range. */
void removeRange (std::vector<MIDIClipDocument>& clips, TickRange range);
/** Keeps only the MIDI inside range. */
void cropToRange (std::vector<MIDIClipDocument>& clips, TickRange range);

/** Widens the clip (to the bar) so the notes lie inside it, keeping them where they are. */
void fitClip (MIDIClipDocument& clip, const std::vector<MIDINote>& notes, const TempoMap& tempoMap);

/** What the lane under the notes shows and edits (its tabs): the velocity,
    pitch bend, aftertouch, or a control change, whose value is its number
    (controlLane). */
enum class Lane { velocity = -3, pitchBend = -2, aftertouch = -1 };

constexpr Lane controlLane (int number) { return static_cast<Lane> (number); }
/** The control change's number; nullopt for the others. */
std::optional<int> controlNumber (Lane lane);
/** "CC 064" for a control change, empty for the others. */
juce::String controlNumberText (Lane lane);
/** Pedals and switches (CC 64-69): off below 64, on from 64. */
bool laneIsSwitch (Lane lane);
/** As saved in the settings: "velocity", "pitchBend", "aftertouch", "cc64". */
juce::String laneID (Lane lane);
/** Every lane the dialog offers, in the order of the tabs. */
const std::vector<Lane>& allLanes();
/** The tabs shown until the user chooses others. */
const std::set<Lane>& defaultLanes();
/** The lanes the clips have events for in their visible parts. */
std::set<Lane> usedLanes (const std::vector<MIDIClipDocument>& clips);
/** Lanes in the order of the tabs: control changes the dialog does not offer
    come last, by number. */
std::vector<Lane> laneTabs (const std::set<Lane>& lanes);

/** 16383 for pitch bend, 127 for the others. */
int laneMaximum (Lane lane);
/** Where the graph starts before the first event (bend centred). */
int laneRestingValue (Lane lane);
/** Pitch bend, channel pressure or one control change; never velocity. */
bool laneShows (Lane lane, const MIDIChannelEvent& event);
int laneValue (Lane lane, const MIDIChannelEvent& event);
/** A value of the lane from as the lane to's: pitch bend has 14 bits, its
    centre against 64. */
int convertedLaneValue (int value, Lane from, Lane to);
std::optional<MIDIChannelEvent> laneEvent (Lane lane, juce::int64 tick, int value, int channel);
bool sameEvent (const MIDIChannelEvent& a, const MIDIChannelEvent& b);
bool sameEvents (const std::vector<MIDIChannelEvent>& a, const std::vector<MIDIChannelEvent>& b);

/** A lane's events with their index in the clip's events, in time order. */
using LaneEvents = std::vector<std::pair<int, MIDIChannelEvent>>;
/** Those in the clip's visible part. */
LaneEvents laneEvents (Lane lane, const MIDIClipDocument& clip);
/** Those a trim or split hides before and behind the clip. */
std::pair<LaneEvents, LaneEvents> hiddenLaneEvents (Lane lane, const MIDIClipDocument& clip);

/** events with the lane's ones (of channel) between the two content ticks
    replaced by a straight line, an event every step ticks. On a pedal's or
    switch's lane the values are 0 (the lower half) and 127, with an event
    only where the line changes them, unless allowsHalfPedal. */
std::vector<MIDIChannelEvent> lineInLane (Lane lane, const std::vector<MIDIChannelEvent>& events, int channel,
                                          std::pair<juce::int64, int> from, std::pair<juce::int64, int> to,
                                          juce::int64 step, bool allowsHalfPedal);

/** Moves the points targets of events by ticks in time, all by the same
    amount and inside the clip's visible part, into clip.events; returns their
    new indices. events is the state at the press, so a drag back restores all.

    Points selected side by side move as one piece of the graph: other points
    of the lane (and channel) where the piece lands are replaced. Those it only
    jumps over stay. */
std::set<int> moveLanePoints (MIDIClipDocument& clip, Lane lane, const std::vector<MIDIChannelEvent>& events,
                              const std::set<int>& targets, juce::int64 ticks);
/** Changes the values of the points targets of events by the same amount,
    each within the lane's range, into clip.events. */
void changeLanePoints (MIDIClipDocument& clip, Lane lane, const std::vector<MIDIChannelEvent>& events,
                       const std::set<int>& targets, int change);
/** Puts copied points (of the lane from, their ticks counted from the first
    one, in time order) into the clip's lane to, the first at content tick
    origin. The lane's points they cover (on the same channels) are replaced;
    what falls outside the clip's visible part is left out. Returns the new
    points' indices, empty (the clip unchanged) when none falls inside. */
std::set<int> pasteLanePoints (MIDIClipDocument& clip, Lane from, Lane to, const std::vector<MIDIChannelEvent>& copied,
                               juce::int64 origin);
inline int eventChannel (const MIDIChannelEvent& e) { return e.status & 0x0F; }
} // namespace mydaw::NoteEditing
