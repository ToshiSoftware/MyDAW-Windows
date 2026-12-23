// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "VolumeAutomation.h"

#include <cmath>

namespace mydaw::VolumeAutomationScale
{
namespace
{
constexpr double floorDB = -60.0;
constexpr double silenceBand = 0.06;
constexpr double floorGain = 0.001;   // -60 dB
constexpr double silenceDB = -120.0;  // numeric entries at or below this mean silence
} // namespace

double clamped (double level)
{
    return std::min (1.0, std::max (0.0, level));
}

double gain (double level)
{
    level = clamped (level);
    if (level < silenceBand)
        return floorGain * level / silenceBand;
    const double fraction = (level - silenceBand) / (1.0 - silenceBand);
    return std::pow (10.0, (floorDB + fraction * (maximumDB - floorDB)) / 20.0);
}

double levelForDB (double db)
{
    if (! (db > silenceDB))
        return 0.0;
    if (db < floorDB)
        return silenceBand * std::pow (10.0, db / 20.0) / floorGain;
    const double fraction = (std::min (db, maximumDB) - floorDB) / (maximumDB - floorDB);
    return silenceBand + fraction * (1.0 - silenceBand);
}

double unityLevel()
{
    return silenceBand + (0.0 - floorDB) / (maximumDB - floorDB) * (1.0 - silenceBand);
}

juce::String text (double level)
{
    if (! (clamped (level) > 0.0))
        return juce::String::fromUTF8 ("-∞ dB");
    const double db = 20.0 * std::log10 (gain (level));
    double rounded = std::round (db * 10.0) / 10.0;
    if (rounded == 0.0)
        rounded = 0.0;   // no "-0.0"
    juce::String s (rounded, 1);
    if (! s.containsChar ('.'))
        s << ".0";
    return (rounded > 0.0 ? "+" : "") + s + " dB";
}

std::optional<double> parse (const juce::String& text)
{
    const auto cleaned = text.toLowerCase().replace ("db", "").replace (",", ".").trim();
    if (cleaned == "-inf" || cleaned == "inf" || cleaned == juce::String::fromUTF8 ("-∞")
        || cleaned == juce::String::fromUTF8 ("∞"))
        return 0.0;
    if (cleaned.isEmpty() || ! cleaned.containsOnly ("+-.0123456789eE"))
        return std::nullopt;
    const auto utf8 = cleaned.toStdString();
    char* end = nullptr;
    const double db = std::strtod (utf8.c_str(), &end);
    if (end == utf8.c_str() || *end != '\0' || ! std::isfinite (db) || db > maximumDB)
        return std::nullopt;
    return levelForDB (db);
}

double levelAt (double time, const VolumeAutomationPoint* points, size_t count) noexcept
{
    if (count == 0)
        return unityLevel();
    if (time <= points[0].time)
        return points[0].level;
    if (time >= points[count - 1].time)
        return points[count - 1].level;
    size_t low = 0, high = count - 1;
    while (high - low > 1)
    {
        const size_t middle = (low + high) / 2;
        if (points[middle].time <= time)
            low = middle;
        else
            high = middle;
    }
    const double span = points[high].time - points[low].time;
    if (! (span > 0.0))
        return points[high].level;
    return segmentLevel (points[low], points[high], (time - points[low].time) / span);
}

namespace
{
constexpr double maximumBend = 6.0;   // how far a curve of 1 bends: the exponent of the segment's shape

/** Negative exponents rise early (bulge up on a rising line). */
double shapeExponent (double curve, double rise) noexcept
{
    if (curve == 0.0 || rise == 0.0)
        return 0.0;
    return (rise > 0.0 ? -1.0 : 1.0) * maximumBend * clampedCurve (curve);
}
} // namespace

double clampedCurve (double curve) noexcept
{
    if (! std::isfinite (curve))
        return 0.0;
    return std::min (1.0, std::max (-1.0, curve));
}

double segmentLevel (const VolumeAutomationPoint& start, const VolumeAutomationPoint& end, double fraction) noexcept
{
    const double rise = end.level - start.level;
    const double bend = shapeExponent (start.curve, rise);
    if (std::abs (bend) <= 1e-6)
        return start.level + rise * fraction;
    return start.level + rise * (std::exp (bend * fraction) - 1.0) / (std::exp (bend) - 1.0);
}

std::pair<double, double> splitCurve (double curve, double fraction) noexcept
{
    fraction = std::min (1.0, std::max (0.0, fraction));
    return { curve * fraction, curve * (1.0 - fraction) };
}
} // namespace mydaw::VolumeAutomationScale
