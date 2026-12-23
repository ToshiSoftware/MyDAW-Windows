// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The chord track (ProjectState+ChordTrack.swift, V5.0): adding and removing
// it, and editing its chords. Chord edits are undo steps like clip edits;
// adding or removing the track itself is not undone, as with tracks.

#include "ProjectState.h"
#include "ClipEditing.h"
#include "Localization.h"

#include <cmath>

namespace mydaw
{
// Units ---------------------------------------------------------------------------

double ProjectState::secondsPerQuarterBeat() const
{
    return 60.0 / std::max (20.0, std::min (400.0, doc.bpm));
}

double ProjectState::chordGridBeats() const
{
    return 4.0 / (double) std::max (1, doc.meter.beatUnit);
}

double ProjectState::chordBarBeats() const
{
    return (double) std::max (1, doc.meter.beatsPerBar) * chordGridBeats();
}

double ProjectState::chordMinimumLength() const
{
    return snapToGrid() ? chordGridBeats() : ChordTrack::minimumLengthBeats;
}

double ProjectState::snappedChordBeat (double beat) const
{
    beat = std::max (0.0, beat);
    if (! snapToGrid())
        return beat;
    const double grid = chordGridBeats();
    return std::round (beat / grid) * grid;
}

// Track ---------------------------------------------------------------------------

void ProjectState::addChordTrack()
{
    if (doc.chordTrack.has_value())
        return;
    doc.chordTrack = ChordTrackDocument {};
    sendChangeMessage();
}

void ProjectState::removeChordTrack()
{
    if (! doc.chordTrack.has_value())
        return;
    doc.chordTrack.reset();
    chordSelection.clear();
    sendChangeMessage();
}

void ProjectState::confirmRemoveChordTrack()
{
    if (! doc.chordTrack.has_value())
        return;
    if (doc.chordTrack->chords.empty())
    {
        removeChordTrack();
        return;
    }
    auto* window = new juce::AlertWindow (tr ("Delete the chord track?"), tr ("Its chords are deleted too. This cannot be undone."),
                                          juce::MessageBoxIconType::WarningIcon);
    window->addButton (tr ("Delete"), 1);
    // Return and Escape both cancel, so a stray key press never deletes.
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::returnKey), juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([weak = juce::WeakReference<ProjectState> (this)] (int result)
    {
        if (auto* self = weak.get(); self != nullptr && result == 1)
            self->removeChordTrack();
    }), true);
}

// Chords --------------------------------------------------------------------------

std::optional<std::pair<double, double>> ProjectState::chordSlot (double beat) const
{
    if (! doc.chordTrack.has_value() || ChordTrack::at (doc.chordTrack->chords, beat) != nullptr)
        return std::nullopt;
    const double bar = chordBarBeats();
    double start = snapToGrid() ? std::floor (std::max (0.0, beat) / bar) * bar : std::max (0.0, beat);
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
