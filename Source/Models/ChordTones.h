// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The notes of the chord track's chords (ChordTones.swift, V6.3), for the
// piano roll's colouring.

#pragma once

#include "ChordTrack.h"

#include <optional>
#include <set>
#include <vector>

namespace mydaw
{
/** The notes a chord name stands for ("C", "Am7", "F#m7(b5)", "G7/B", "D on E"),
    as pitch classes (0 = C ... 11 = B). */
namespace ChordName
{
/** nullopt when the name is not understood, or is no chord ("N.C."). */
std::optional<std::set<int>> pitchClasses (const juce::String& name);
} // namespace ChordName

/** The chord track's chords as the notes they hold. Made again when the chords change. */
class ChordTones
{
public:
    ChordTones() = default;
    explicit ChordTones (std::vector<ChordEvent> source);

    const std::vector<ChordEvent>& chords() const { return sourceChords; }

    /** Whether pitch belongs to the chord where the note starts (timeline
        ticks). nullopt where there is no chord, or one whose name is not
        understood. A note played a little early counts for the chord it was
        meant for. */
    std::optional<bool> holds (int pitch, juce::int64 startTick, juce::int64 lengthTicks) const;

private:
    struct Span
    {
        juce::int64 start = 0, end = 0;
        std::optional<std::set<int>> pitchClasses;
    };
    std::vector<ChordEvent> sourceChords;
    std::vector<Span> spans;
    static constexpr juce::int64 slackTicks = 60;
};
} // namespace mydaw
