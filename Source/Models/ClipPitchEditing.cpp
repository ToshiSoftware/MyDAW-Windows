// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ClipPitchEditing.h"
#include "../BuiltIn/MyTuner.h"

#include <cmath>

namespace mydaw
{
namespace
{
juce::String minus() { return juce::String::charToString ((juce::juce_wchar) 0x2212); }

/** The value they all have. */
template <typename Value>
std::optional<Value> shared (const std::vector<Value>& values)
{
    for (const auto value : values)
        if (value != values.front())
            return std::nullopt;
    return values.empty() ? std::nullopt : std::optional<Value> (values.front());
}
} // namespace

ClipPitchEditor::ClipPitchEditor (std::vector<std::vector<juce::String>> s, const std::vector<std::optional<ClipPitch>>& pitches)
    : sets (std::move (s))
{
    std::vector<int> whole, rest, formants;
    for (const auto& pitch : pitches)
    {
        const int value = pitch ? pitch->cents : 0;
        whole.push_back (value / 100);
        rest.push_back (value % 100);
        formants.push_back (pitch && pitch->keepsFormants ? 1 : 0);
    }
    wholeSemitones = shared (whole);
    restCents = shared (rest);
    if (const auto value = shared (formants))
        keepsFormants = *value != 0;
}

int ClipPitchEditor::clipCount() const
{
    size_t count = 0;
    for (const auto& set : sets)
        count += set.size();
    return (int) count;
}

void ClipPitchEditor::setSemitones (int value)
{
    wholeSemitones = juce::jlimit (-highestSemitones, highestSemitones, value);
    if (std::abs (*wholeSemitones) >= highestSemitones && restCents && *restCents * *wholeSemitones > 0)
        restCents = 0;
}

void ClipPitchEditor::setCents (int value)
{
    restCents = juce::jlimit (-highestCents, highestCents, value);
    if (wholeSemitones && std::abs (*wholeSemitones) >= highestSemitones && *restCents * *wholeSemitones > 0)
        restCents = 0;
}

void ClipPitchEditor::resetToZero()
{
    wholeSemitones = 0;
    restCents = 0;
}

std::optional<ClipPitch> ClipPitchEditor::changing (const std::optional<ClipPitch>& pitch) const
{
    const int present = pitch ? pitch->cents : 0;
    return ClipPitch::make (wholeSemitones.value_or (present / 100) * 100 + restCents.value_or (present % 100),
                            keepsFormants.value_or (pitch && pitch->keepsFormants));
}

juce::String ClipPitchEditor::nameOfFrequency (double frequency)
{
    const auto note = fx::TunerNote::nearest (frequency, 440.0, fx::TunerMode::chromatic);
    if (! note)
        return {};
    const int cents = (int) std::lround (note->cents);
    return note->name() + juce::String (note->octave()) + " "
         + (cents > 0 ? juce::String ("+") : cents < 0 ? minus() : juce::String::charToString ((juce::juce_wchar) 0xb1))
         + juce::String (std::abs (cents));
}

std::optional<int> ClipPitchEditor::number (const juce::String& text)
{
    juce::String plain;
    for (auto p = text.getCharPointer(); ! p.isEmpty();)
    {
        auto c = p.getAndAdvance();
        if (c == 0x2212 || c == 0x30fc || c == 0xff70)   // minus sign, long vowel marks
            c = '-';
        else if (c >= 0xff01 && c <= 0xff5e)             // full-width forms
            c -= 0xfee0;
        plain += juce::String::charToString (c);
    }
    plain = plain.trim();
    const auto digits = plain.startsWithChar ('-') || plain.startsWithChar ('+') ? plain.substring (1) : plain;
    if (digits.isEmpty() || digits.length() > 9 || ! digits.containsOnly ("0123456789"))
        return std::nullopt;
    return plain.startsWithChar ('-') ? -digits.getIntValue() : digits.getIntValue();
}

juce::String ClipPitchEditor::formatted (std::optional<int> value)
{
    if (! value)
        return {};
    return *value > 0 ? "+" + juce::String (*value) : *value < 0 ? minus() + juce::String (-*value) : juce::String ("0");
}
} // namespace mydaw
