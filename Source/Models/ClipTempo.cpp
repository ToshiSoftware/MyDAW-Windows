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

std::optional<ClipWarp> ClipTempo::warp() const
{
    if (! rendered)
        return std::nullopt;
    return ClipWarp (*this, rendered->tempos, rendered->offset);
}

double ClipTempo::contentTick (double fileTime) const
{
    const TempoMap recorded (tempos, {});
    const auto w = warp();
    return recorded.ticks (origin + (w ? w->recordingTime (fileTime) : fileTime));
}

ClipWarp::ClipWarp (const ClipTempo& tempo, const std::vector<TempoPoint>& tempos, double o)
    : recorded (tempo.tempos, {}), origin (tempo.origin), song (tempos, {}), offset (o),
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

juce::String ClipWarp::fileName (const juce::String& original, const std::vector<juce::String>& together, double duration) const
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
    const auto hash = juce::SHA256 (text.toUTF8()).toHexString().substring (0, 10);
    const auto name = lastComponent (original);
    return (name.containsChar ('.') ? name.upToLastOccurrenceOf (".", false, false) : name) + "_" + hash + ".wav";
}
} // namespace mydaw
