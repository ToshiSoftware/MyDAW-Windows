// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The volume automation lane's scale (VolumeAutomationScale in
// VolumeAutomation.swift). Level 1 is the top of the lane (+12 dB), level 0
// its bottom (-∞). Decibels are linear from +12 down to -60 dB; the short band
// below that fades to silence. Dots are joined straight in level, so what the
// line shows is what is heard.

#pragma once

#include "ProjectDocument.h"

#include <optional>

namespace mydaw::VolumeAutomationScale
{
constexpr double maximumDB = 12.0;

double clamped (double level);
double gain (double level);
double levelForDB (double db);
/** Level of 0 dB. */
double unityLevel();

/** "+3.2 dB", "0.0 dB", "-∞ dB". */
juce::String text (double level);
/** The text as a level; nullopt when it is no value within the range. "-inf" and "-∞" mean silence. */
std::optional<double> parse (const juce::String& text);

/** The line's height at time: held before the first dot and after the last;
    without dots, 0 dB. Also used on the audio thread: no allocation, no locks. */
double levelAt (double time, const VolumeAutomationPoint* points, size_t count) noexcept;
inline double levelAt (double time, const std::vector<VolumeAutomationPoint>& points) noexcept
{
    return levelAt (time, points.data(), points.size());
}
} // namespace mydaw::VolumeAutomationScale
