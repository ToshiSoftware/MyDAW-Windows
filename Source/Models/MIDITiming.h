// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MIDI positions (MIDITiming in MIDIClip.swift): whole ticks of a quarter
// note, so notes stay on the bar grid when the tempo changes (audio clips are
// kept in seconds). The tempo is always in quarter notes, whatever the meter.
// Turning ticks into seconds and back is TempoMap's work (TempoMap.h).

#pragma once

#include <juce_core/juce_core.h>

#include <cmath>

namespace mydaw
{
struct MusicalMeter
{
    int beatsPerBar = 4;
    int beatUnit = 4;
    /** 1 to 16 over 4 or 8. */
    bool isSelectable() const { return beatsPerBar >= 1 && beatsPerBar <= 16 && (beatUnit == 4 || beatUnit == 8); }
    bool operator== (const MusicalMeter&) const = default;
};
} // namespace mydaw

namespace mydaw::MIDITiming
{
constexpr juce::int64 ticksPerBeat = 960;
/** Far past any song, and small enough that adding positions and lengths cannot overflow. */
constexpr juce::int64 maximumTicks = (juce::int64) 1 << 45;

inline juce::int64 clamped (juce::int64 ticks) { return juce::jlimit (-maximumTicks, maximumTicks, ticks); }

/** Ticks in one beat of the meter (an eighth-note beat is half a quarter's). */
inline juce::int64 ticksPerMeterBeat (const MusicalMeter& m) { return ticksPerBeat * 4 / std::max (1, m.beatUnit); }
inline juce::int64 ticksPerBar (const MusicalMeter& m) { return ticksPerMeterBeat (m) * std::max (1, m.beatsPerBar); }
} // namespace mydaw::MIDITiming
