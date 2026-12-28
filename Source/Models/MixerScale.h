// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The mixer's gain limits (MixerGain in AudioTrack.swift) and the dB taper
// shared by every fader, send bar and meter (MixerScale in MixerControls.swift).

#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <optional>

namespace mydaw
{
namespace MixerGain
{
    constexpr float unity = 1.0f;
    /** +6 dB. */
    inline const float maximum = (float) std::pow (10.0, 6.0 / 20.0);
}

namespace MixerScale
{
    /** Fader labels: +6 … -72 dB. */
    constexpr std::array<double, 8> ticks { 0, -72, 6, -24, -12, -48, -6, -36 };   // the most useful first: a short fader leaves out the others
    constexpr double floorDecibels = -96.0;

    /** -inf for 0. */
    double decibels (float gain);
    /** 0 at or below floorDecibels. */
    float gain (double decibels);

    /** Fader travel: 0 dB sits at 84 %, the region around unity is widest. */
    double fraction (double decibels);
    double decibelsForFraction (double fraction);
    double fractionForGain (float gain);
    float gainForFraction (double fraction);

    /** "-∞", "0dB", "+1.5", "-3.0". */
    juce::String label (float gain);
    /** Accepts "-3.5", "+2", "0", "-inf", "-∞" (and a "dB" suffix); at most +6 dB. */
    std::optional<float> parseGain (const juce::String& text);

    /** "<C>", "L56", "R20". */
    juce::String panLabel (float pan);
    /** Accepts "C", "L56", "R20" or -100 … 100. */
    std::optional<float> parsePan (const juce::String& text);
}
} // namespace mydaw
