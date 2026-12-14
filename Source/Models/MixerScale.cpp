// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MixerScale.h"

#include <cmath>
#include <limits>

namespace mydaw::MixerScale
{
namespace
{
struct TaperPoint { double db, fraction; };
constexpr std::array<TaperPoint, 9> taper { {
    { -96, 0.0 }, { -72, 0.04 }, { -48, 0.126 }, { -36, 0.231 }, { -24, 0.391 },
    { -12, 0.551 }, { -6, 0.68 }, { 0, 0.84 }, { 6, 1.0 } } };

/** Double(text) in Swift: a whole decimal number, nothing else. */
std::optional<double> parseNumber (const juce::String& text)
{
    if (text.isEmpty() || ! text.containsOnly ("+-.0123456789eE"))
        return std::nullopt;
    const auto utf8 = text.toStdString();
    char* end = nullptr;
    const double value = std::strtod (utf8.c_str(), &end);
    if (end == utf8.c_str() || *end != '\0')
        return std::nullopt;
    return value;
}

juce::String formatOneDecimal (double value, bool plusSign)
{
    juce::String s (value, 1);
    if (! s.containsChar ('.'))
        s << ".0";
    return plusSign && value > 0 ? "+" + s : s;
}
} // namespace

double decibels (float gain)
{
    return gain > 0.0f ? 20.0 * std::log10 ((double) gain) : -std::numeric_limits<double>::infinity();
}

float gain (double db)
{
    return db <= floorDecibels ? 0.0f : (float) std::pow (10.0, db / 20.0);
}

double fraction (double db)
{
    if (! (db > taper.front().db))
        return 0.0;
    if (! (db < taper.back().db))
        return 1.0;
    for (size_t i = 1; i < taper.size(); ++i)
        if (db <= taper[i].db)
        {
            const auto& lower = taper[i - 1];
            const auto& upper = taper[i];
            return lower.fraction + (db - lower.db) / (upper.db - lower.db) * (upper.fraction - lower.fraction);
        }
    return 1.0;
}

double decibelsForFraction (double f)
{
    if (! (f > 0.0))
        return -std::numeric_limits<double>::infinity();
    if (! (f < 1.0))
        return taper.back().db;
    for (size_t i = 1; i < taper.size(); ++i)
        if (f <= taper[i].fraction)
        {
            const auto& lower = taper[i - 1];
            const auto& upper = taper[i];
            return lower.db + (f - lower.fraction) / (upper.fraction - lower.fraction) * (upper.db - lower.db);
        }
    return taper.back().db;
}

double fractionForGain (float g)
{
    return fraction (decibels (g));
}

float gainForFraction (double f)
{
    const double db = decibelsForFraction (f);
    return std::isfinite (db) ? gain (db) : 0.0f;
}

juce::String label (float g)
{
    const double db = decibels (g);
    if (! std::isfinite (db) || db <= floorDecibels)
        return juce::String::fromUTF8 ("-∞");
    if (std::abs (db) < 0.05)
        return "0dB";
    return formatOneDecimal (db, true);
}

std::optional<float> parseGain (const juce::String& text)
{
    const auto trimmed = text.trim().toLowerCase().replace ("db", "");
    if (trimmed.contains ("inf") || trimmed.contains (juce::String::fromUTF8 ("∞")))
        return 0.0f;
    const auto db = parseNumber (trimmed.trim());
    if (! db.has_value() || ! std::isfinite (*db))
        return std::nullopt;
    return std::min (MixerGain::maximum, gain (*db));
}

juce::String panLabel (float pan)
{
    const int amount = (int) std::round (std::abs (pan) * 100.0f);
    if (amount == 0)
        return "<C>";
    return (pan < 0.0f ? "L" : "R") + juce::String (amount);
}

std::optional<float> parsePan (const juce::String& text)
{
    const auto trimmed = text.trim().toUpperCase().replace ("<", "").replace (">", "");
    if (trimmed == "C" || trimmed.isEmpty())
        return 0.0f;
    const bool left = trimmed.startsWith ("L");
    const float sign = left ? -1.0f : 1.0f;
    const auto digits = left || trimmed.startsWith ("R") ? trimmed.substring (1) : trimmed;
    const auto value = parseNumber (digits);
    if (! value.has_value() || std::isnan (*value))
        return std::nullopt;
    return juce::jlimit (-1.0f, 1.0f, sign * (float) *value / 100.0f);
}
} // namespace mydaw::MixerScale
