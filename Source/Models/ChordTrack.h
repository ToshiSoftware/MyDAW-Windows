// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The chord track (ChordTrack.swift, V5.0): one per project, a row of chord
// names under the ruler. Positions are in quarter-note beats like the song
// flags, so the boxes follow a tempo change. It only shows names: nothing
// sounds.

#pragma once

#include <juce_core/juce_core.h>

#include <optional>
#include <set>
#include <vector>

namespace mydaw
{
/** One chord name: a box from startBeat lasting lengthBeats (ChordEvent). */
struct ChordEvent
{
    juce::String id;   // UUID, upper case
    double startBeat = 0.0;
    double lengthBeats = 4.0;
    juce::String name;

    double endBeat() const { return startBeat + lengthBeats; }
    bool operator== (const ChordEvent& other) const
    {
        return id == other.id && startBeat == other.startBeat && lengthBeats == other.lengthBeats && name == other.name;
    }
};

/** The chord track as saved ("chordTrack": {"chords": […]}; absent when there is none). */
struct ChordTrackDocument
{
    /** In time order, never overlapping. */
    std::vector<ChordEvent> chords;
};

namespace ChordTrack
{
/** Fixed height of the lane (it does not follow the track height zoom). */
constexpr int laneHeight = 26;
/** Shortest chord, in quarter-note beats, when the grid is off. */
constexpr double minimumLengthBeats = 0.25;

/** Sorted, start at 0 or later, finite, each chord cut where the next starts,
    and none shorter than 1e-6 (ChordTrack.normalized). */
std::vector<ChordEvent> normalized (std::vector<ChordEvent> chords);

const ChordEvent* find (const std::vector<ChordEvent>& chords, const juce::String& id);
/** The chord at beat, if any. */
const ChordEvent* at (const std::vector<ChordEvent>& chords, double beat);

/** The free span around beat (or around the chord excluding): from the end of
    the chord before to the start of the chord after. */
std::pair<double, double> gap (const std::vector<ChordEvent>& chords, double beat, const juce::String& excluding = {});

/** Replaces a chord (same ID) and keeps the order. */
void replace (std::vector<ChordEvent>& chords, const ChordEvent& chord);
void insert (std::vector<ChordEvent>& chords, const ChordEvent& chord);
void sortByStart (std::vector<ChordEvent>& chords);

/** chords with the span of chord made free: chords it covers are removed,
    chords it overlaps are shortened (clearedChords). */
std::vector<ChordEvent> cleared (const std::vector<ChordEvent>& chords, const ChordEvent& chord);
} // namespace ChordTrack
} // namespace mydaw
