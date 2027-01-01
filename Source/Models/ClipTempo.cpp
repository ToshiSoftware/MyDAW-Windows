// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ClipTempo.h"
#include "../Platform/UnicodeText.h"

#include <juce_cryptography/juce_cryptography.h>

#include <cmath>

namespace mydaw
{
namespace
{
constexpr int samples = 256;

juce::String lastComponent (const juce::String& path)
{
    return path.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);
}
} // namespace

std::optional<ClipPitch> ClipPitch::make (double cents, bool keepsFormants)
{
    const int whole = std::isfinite (cents)
        ? (int) std::round (juce::jlimit ((double) lowestCents, (double) highestCents, cents)) : 0;
    if (whole == 0)
        return std::nullopt;
    return ClipPitch { whole, keepsFormants };
}

juce::String ClipPitch::label() const
{
    const int whole = std::abs (cents) / 100, rest = std::abs (cents) % 100;
    auto text = cents < 0 ? juce::String::fromUTF8 ("\xe2\x88\x92") : juce::String ("+");
    text << whole;
    if (rest != 0)
        text << (rest % 10 == 0 ? "." + juce::String (rest / 10) : juce::String::formatted (".%02d", rest));
    return keepsFormants ? text + " F" : text;
}

std::optional<ClipWarp> ClipTempo::warp() const
{
    if (! rendered)
        return std::nullopt;
    return ClipWarp (*this, rendered->tempos, rendered->offset, rendered->start.value_or (0.0));
}

double ClipTempo::contentTick (double fileTime) const
{
    const TempoMap recorded (tempos, {});
    const auto w = warp();
    return recorded.ticks (origin + (rendered ? rendered->start.value_or (0.0) : 0.0) + (w ? w->recordingTime (fileTime) : fileTime));
}

ClipWarp::ClipWarp (const ClipTempo& tempo, const std::vector<TempoPoint>& tempos, double o, double partStart)
    : recorded (tempo.tempos, {}), origin (tempo.origin + partStart), song (tempos, {}), offset (o),
      start (song.seconds (recorded.ticks (origin) + offset))
{
}

bool ClipWarp::isUnchanged (double duration) const
{
    if (recorded.tempos() == song.tempos() && (recorded.hasOneTempo() || std::abs (offset) < 0.001))
        return true;
    for (int i = 0; i <= samples; ++i)
    {
        const double time = duration * (double) i / (double) samples;
        if (! (std::abs (heardTime (time) - time) < 0.0001))
            return false;
    }
    return true;
}

juce::String ClipWarp::fileName (const juce::String& original, const std::vector<juce::String>& together, double duration,
                                 std::optional<double> partStart, const std::optional<ClipPitch>& pitch,
                                 const juce::String& araEditID) const
{
    auto text = UnicodeText::precomposed (lastComponent (original));
    for (const auto& path : together)
        text << "/" << UnicodeText::precomposed (lastComponent (path));
    for (int i = 0; i <= samples; ++i)
    {
        const double time = heardTime (duration * (double) i / (double) samples);
        // In 10 µs, off the round values so that noise does not matter.
        text << "/" << juce::String ((juce::int64) juce::jlimit (-9.0e18, 9.0e18, std::round (time * 100000.0 + 0.37)));
    }
    // Copies without these keep the names they had in MyDAW 6.0.
    if (pitch)
        text << "/pitch " << pitch->cents << (pitch->keepsFormants ? "F" : "");
    if (partStart)
        text << "/from " << juce::String ((juce::int64) std::round (*partStart * 1000.0));
    if (araEditID.isNotEmpty())
        text << "/ara " << araEditID;
    const auto hash = juce::SHA256 (text.toUTF8()).toHexString().substring (0, 10);
    const auto name = lastComponent (original);
    return (name.containsChar ('.') ? name.upToLastOccurrenceOf (".", false, false) : name) + "_" + hash + ".wav";
}
} // namespace mydaw
