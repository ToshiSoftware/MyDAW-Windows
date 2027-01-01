// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The chord track (ProjectState+ChordTrack.swift, V5.0): showing and hiding
// it, and editing its chords. Chord edits are undo steps like clip edits;
// showing or hiding the track itself is not.

#include "ProjectState.h"
#include "ClipEditing.h"
#include "Localization.h"
#include "SnapIndicator.h"

#include <cmath>

namespace mydaw
{
// Units ---------------------------------------------------------------------------

namespace
{
constexpr double ticksPerQuarter = (double) MIDITiming::ticksPerBeat;

/** Chord positions are quarter-note beats. */
juce::int64 chordTick (double beat)
{
    return (juce::int64) juce::jlimit (0.0, (double) MIDITiming::maximumTicks, std::floor (std::max (0.0, beat) * ticksPerQuarter));
}
} // namespace

double ProjectState::chordMinimumLength (double beat) const
{
    return snapToGrid() ? 4.0 / (double) std::max (1, doc.tempoMap.meterAtTick (chordTick (beat)).beatUnit) : ChordTrack::minimumLengthBeats;
}

double ProjectState::snappedChordBeat (double beat) const
{
    beat = std::max (0.0, beat);
    if (! snapToGrid())
        return beat;
    SnapIndicator::instance().noteSnap();
    return (double) doc.tempoMap.nearestBeat (beat * ticksPerQuarter) / ticksPerQuarter;
}

// Track ---------------------------------------------------------------------------

void ProjectState::showChordTrack()
{
    if (! doc.chordTrack.has_value())
        doc.chordTrack = ChordTrackDocument {};
    doc.showsChordTrack = true;
    sendChangeMessage();
}

void ProjectState::hideChordTrack()
{
    chordSelection.clear();
    doc.showsChordTrack = false;
    sendChangeMessage();
}

// Chords --------------------------------------------------------------------------

std::optional<std::pair<double, double>> ProjectState::chordSlot (double beat) const
{
    if (! doc.chordTrack.has_value() || ChordTrack::at (doc.chordTrack->chords, beat) != nullptr)
        return std::nullopt;
    const auto barHere = doc.tempoMap.barAtTick (chordTick (beat));
    const double bar = (double) MIDITiming::ticksPerBar (barHere.meter) / ticksPerQuarter;
    double start = snapToGrid() ? (double) barHere.startTick / ticksPerQuarter : std::max (0.0, beat);
    const auto [gapStart, gapEnd] = ChordTrack::gap (doc.chordTrack->chords, beat);
    start = std::max (start, gapStart);
    const double end = std::min (start + bar, gapEnd);
    if (end - start < ChordTrack::minimumLengthBeats - 1e-9)
        return std::nullopt;
    return std::make_pair (start, end - start);
}

std::optional<ChordEvent> ProjectState::addChord (double beat, const juce::String& name)
{
    const auto slot = chordSlot (beat);
    if (! slot.has_value())
        return std::nullopt;
    ChordEvent chord;
    chord.id = ClipEdit::newID();
    chord.startBeat = slot->first;
    chord.lengthBeats = slot->second;
    chord.name = name;
    beginClipEdit();
    ChordTrack::insert (doc.chordTrack->chords, chord);
    endClipEdit (false);
    return chord;
}

std::optional<ChordEvent> ProjectState::placeChord (double startBeat, double lengthBeats, const juce::String& name)
{
    if (! doc.chordTrack.has_value() || ! (lengthBeats > 1e-6))
        return std::nullopt;
    ChordEvent chord;
    chord.id = ClipEdit::newID();
    chord.startBeat = std::max (0.0, startBeat);
    chord.lengthBeats = lengthBeats;
    chord.name = name;
    beginClipEdit();
    auto chords = ChordTrack::cleared (doc.chordTrack->chords, chord);
    chords.push_back (chord);
    ChordTrack::sortByStart (chords);
    doc.chordTrack->chords = std::move (chords);
    endClipEdit (false);
    return chord;
}

void ProjectState::setChord (const ChordEvent& chord)
{
    if (! doc.chordTrack.has_value())
        return;
    const auto* old = ChordTrack::find (doc.chordTrack->chords, chord.id);
    if (old == nullptr || *old == chord)
        return;
    ChordTrack::replace (doc.chordTrack->chords, chord);
    sendChangeMessage();
}

void ProjectState::renameChord (const juce::String& id, const juce::String& name)
{
    if (! doc.chordTrack.has_value())
        return;
    const auto* old = ChordTrack::find (doc.chordTrack->chords, id);
    const auto trimmed = name.trim();
    if (old == nullptr || old->name == trimmed)
        return;
    auto chord = *old;
    chord.name = trimmed;
    beginClipEdit();
    ChordTrack::replace (doc.chordTrack->chords, chord);
    endClipEdit (false);
}

void ProjectState::deleteChords (const std::set<juce::String>& ids)
{
    if (! doc.chordTrack.has_value() || ids.empty())
        return;
    beginClipEdit();
    auto& chords = doc.chordTrack->chords;
    chords.erase (std::remove_if (chords.begin(), chords.end(), [&] (const ChordEvent& c) { return ids.count (c.id) > 0; }),
                  chords.end());
    for (const auto& id : ids)
        chordSelection.erase (id);
    endClipEdit (false);
}

bool ProjectState::deleteSelectedChords()
{
    if (! doc.chordTrack.has_value() || chordSelection.empty())
        return false;
    deleteChords (chordSelection);
    return true;
}

void ProjectState::setChordSelection (std::set<juce::String> ids)
{
    if (ids == chordSelection)
        return;
    chordSelection = std::move (ids);
    sendChangeMessage();
}

void ProjectState::clearChordSelection()
{
    setChordSelection ({});
}
} // namespace mydaw
