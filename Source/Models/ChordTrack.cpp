// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ChordTrack.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mydaw::ChordTrack
{
void sortByStart (std::vector<ChordEvent>& chords)
{
    std::stable_sort (chords.begin(), chords.end(), [] (const ChordEvent& a, const ChordEvent& b) { return a.startBeat < b.startBeat; });
}

std::vector<ChordEvent> normalized (std::vector<ChordEvent> chords)
{
    std::vector<ChordEvent> sorted;
    for (auto chord : chords)
    {
        if (! std::isfinite (chord.startBeat) || ! std::isfinite (chord.lengthBeats))
            continue;
        chord.startBeat = std::max (0.0, chord.startBeat);
        sorted.push_back (chord);
    }
    sortByStart (sorted);
    for (size_t i = 0; i + 1 < sorted.size(); ++i)
    {
        const double next = sorted[i + 1].startBeat;
        if (sorted[i].endBeat() > next)
            sorted[i].lengthBeats = next - sorted[i].startBeat;
    }
    sorted.erase (std::remove_if (sorted.begin(), sorted.end(), [] (const ChordEvent& c) { return ! (c.lengthBeats > 1e-6); }),
                  sorted.end());
    return sorted;
}

const ChordEvent* find (const std::vector<ChordEvent>& chords, const juce::String& id)
{
    for (const auto& c : chords)
        if (c.id == id)
            return &c;
    return nullptr;
}

const ChordEvent* at (const std::vector<ChordEvent>& chords, double beat)
{
    for (const auto& c : chords)
        if (beat >= c.startBeat && beat < c.endBeat())
            return &c;
    return nullptr;
}

std::pair<double, double> gap (const std::vector<ChordEvent>& chords, double beat, const juce::String& excluding)
{
    double start = 0.0, end = std::numeric_limits<double>::max();
    for (const auto& c : chords)
    {
        if (c.id == excluding)
            continue;
        if (c.endBeat() <= beat + 1e-9)
            start = std::max (start, c.endBeat());
        if (c.startBeat >= beat - 1e-9)
            end = std::min (end, c.startBeat);
    }
    return { start, end };
}

void replace (std::vector<ChordEvent>& chords, const ChordEvent& chord)
{
    for (auto& c : chords)
        if (c.id == chord.id)
        {
            c = chord;
            sortByStart (chords);
            return;
        }
}

void insert (std::vector<ChordEvent>& chords, const ChordEvent& chord)
{
    chords.push_back (chord);
    sortByStart (chords);
}

std::vector<ChordEvent> cleared (const std::vector<ChordEvent>& chords, const ChordEvent& chord)
{
    std::vector<ChordEvent> result;
    for (auto other : chords)
    {
        if (other.id == chord.id)
            continue;
        if (other.endBeat() <= chord.startBeat || other.startBeat >= chord.endBeat())
        {
            result.push_back (other);
        }
        else if (other.startBeat < chord.startBeat)
        {
            // Starts before: keep its head.
            other.lengthBeats = chord.startBeat - other.startBeat;
            result.push_back (other);
        }
        else if (other.endBeat() > chord.endBeat())
        {
            // Ends after: keep its tail.
            other.lengthBeats = other.endBeat() - chord.endBeat();
            other.startBeat = chord.endBeat();
            result.push_back (other);
        }
    }
    return result;
}
} // namespace mydaw::ChordTrack
