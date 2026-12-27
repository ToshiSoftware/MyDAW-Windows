// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The volume automation lane's scale (VolumeAutomationScale in
// VolumeAutomation.swift). Level 1 is the top of the lane (+12 dB), level 0
// its bottom (-∞). Decibels are linear from +12 down to -60 dB; the short band
// below that fades to silence. Dots are joined in level (straight, or along
// a dot's curve), so what the line shows is what is heard.

#pragma once

#include "ProjectDocument.h"

#include <algorithm>
#include <optional>
#include <set>

namespace mydaw::VolumeAutomationScale
{
constexpr double maximumDB = 12.0;

double clamped (double level);
double gain (double level);
double levelForDB (double db);
/** Level of 0 dB. */
double unityLevel();

/** Where a level lies in a lane of this height, from its top, with room for a dot at the top and bottom. */
constexpr double laneInset = 6.0;
inline double laneY (double level, double height) { return laneInset + (1.0 - level) * std::max (1.0, height - laneInset * 2.0); }

/** "+3.2 dB", "0.0 dB", "-∞ dB". */
juce::String text (double level);
/** The text as a level; nullopt when it is no value within the range. "-inf" and "-∞" mean silence. */
std::optional<double> parse (const juce::String& text);

/** -1…1 (0 for a value that is not finite). */
double clampedCurve (double curve) noexcept;
/** The level fraction (0…1) of the way from start to end, along start's
    curve: an exponential segment, so a positive curve bulges upwards whether
    the line rises or falls. */
double segmentLevel (const VolumeAutomationPoint& start, const VolumeAutomationPoint& end, double fraction) noexcept;
/** The curves of the two halves when a dot is added fraction of the way along
    a segment with curve: together they keep its exact shape. */
std::pair<double, double> splitCurve (double curve, double fraction) noexcept;

/** offset limited so that no dot of ids passes the start of the song or a
    neighbour that stays where it is, on any of lines. */
double groupTimeOffset (double offset, const std::set<juce::String>& ids,
                        const std::vector<const std::vector<VolumeAutomationPoint>*>& lines, double spacing);
/** New dots like those of ids in points. A curve is kept only where the dot it leads to is copied too. */
std::vector<VolumeAutomationPoint> copies (const std::set<juce::String>& ids, const std::vector<VolumeAutomationPoint>& points);
/** points with copies (in time order) in place of the dots in the time they cover. */
std::vector<VolumeAutomationPoint> lineReplacedBy (const std::vector<VolumeAutomationPoint>& points,
                                                   const std::vector<VolumeAutomationPoint>& copies, double spacing);

/** The line's height at time: held before the first dot and after the last;
    without dots, 0 dB. Also used on the audio thread: no allocation, no locks. */
double levelAt (double time, const VolumeAutomationPoint* points, size_t count) noexcept;
inline double levelAt (double time, const std::vector<VolumeAutomationPoint>& points) noexcept
{
    return levelAt (time, points.data(), points.size());
}
} // namespace mydaw::VolumeAutomationScale
