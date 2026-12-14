// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MIDI positions (MIDITiming in MIDIClip.swift): whole ticks of a quarter
// note, so notes stay on the bar grid when the tempo changes (audio clips are
// kept in seconds). The tempo is always in quarter notes, whatever the meter.

#pragma once

#include "ProjectDocument.h"

#include <cmath>

namespace mydaw::MIDITiming
{
constexpr juce::int64 ticksPerBeat = 960;
/** Far past any song, and small enough that adding positions and lengths cannot overflow. */
constexpr juce::int64 maximumTicks = (juce::int64) 1 << 45;

inline juce::int64 clamped (juce::int64 ticks) { return juce::jlimit (-maximumTicks, maximumTicks, ticks); }

inline double clampedBPM (double bpm) { return juce::jlimit (20.0, 400.0, bpm); }

inline double seconds (juce::int64 ticks, double bpm)
{
    return (double) ticks / (double) ticksPerBeat * 60.0 / clampedBPM (bpm);
}

inline juce::int64 ticks (double seconds, double bpm)
{
    const double t = std::round (seconds * clampedBPM (bpm) / 60.0 * (double) ticksPerBeat);
    if (! std::isfinite (t))
        return t > 0 ? maximumTicks : -maximumTicks;
    return clamped ((juce::int64) juce::jlimit (-9.0e18, 9.0e18, t));
}

/** Ticks in one beat of the meter (an eighth-note beat is half a quarter's). */
inline juce::int64 ticksPerMeterBeat (const MusicalMeter& m) { return ticksPerBeat * 4 / std::max (1, m.beatUnit); }
inline juce::int64 ticksPerBar (const MusicalMeter& m) { return ticksPerMeterBeat (m) * std::max (1, m.beatsPerBar); }
} // namespace mydaw::MIDITiming
