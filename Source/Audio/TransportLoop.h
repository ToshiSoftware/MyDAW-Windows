// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Where the running transport clock is in the song (TransportLoop.swift). The
// clock (output-rate frames) never stops or jumps while playing; with a range
// being repeated, the song position goes back to the range's start each time
// it reaches its end. The tracks, the instruments, the volume lines, the click
// and the playhead each work their position out of the clock with this, so all
// of them turn back at the same frame and no gap is heard.

#pragma once

#include <juce_core/juce_core.h>

#include <cmath>
#include <limits>

namespace mydaw
{
struct TransportLoop
{
    static constexpr juce::int64 noEnd = std::numeric_limits<juce::int64>::max();
    /** A shorter range is not repeated. */
    static constexpr double minimumSeconds = 0.05;

    /** What the clock is ahead of the song position before the next return. */
    juce::int64 offset = 0;
    juce::int64 start = 0;
    /** noEnd when nothing is repeated. */
    juce::int64 end = noEnd;

    bool isRepeating() const noexcept { return end != noEnd; }
    juce::int64 length() const noexcept { return end - start; }

    /** The song position (frames) at a clock frame. */
    juce::int64 position (juce::int64 clock) const noexcept
    {
        const auto frame = clock - offset;
        return frame < end ? frame : start + (frame - end) % (end - start);
    }

    /** Whether the position at a clock frame is past a return to the start. */
    bool hasReturned (juce::int64 clock) const noexcept { return clock - offset >= end; }

    /** Frames left before the song position turns back. */
    juce::int64 framesLeft (juce::int64 from) const noexcept { return isRepeating() ? end - from : noEnd; }

    /** The song position at a clock time, both in seconds. */
    double position (double seconds, double rate) const noexcept
    {
        if (*this == TransportLoop() || rate <= 0.0)
            return seconds;
        const auto clock = (juce::int64) std::floor (seconds * rate);
        return (double) position (clock) / rate + (seconds - (double) clock / rate);
    }

    bool operator== (const TransportLoop& o) const noexcept { return offset == o.offset && start == o.start && end == o.end; }
    bool operator!= (const TransportLoop& o) const noexcept { return ! (*this == o); }
};
} // namespace mydaw
