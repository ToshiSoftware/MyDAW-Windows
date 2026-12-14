// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyFX.h"

#include <cmath>
#include <cstdio>

namespace mydaw::fx
{
juce::String format (const char* pattern, double value)
{
    char text[64];
    std::snprintf (text, sizeof (text), pattern, value);
    return juce::String::fromUTF8 (text);
}

float Parameter::plainClamp (float value) const
{
    if (! std::isfinite (value))
        return defaultValue;
    return std::min (std::max (value, minimum), maximum);
}

float Parameter::clamp (float value) const
{
    return customClamp ? customClamp (value) : plainClamp (value);
}

std::optional<NumberAndUnit> splitNumber (const juce::String& text, bool allowPlus)
{
    const auto trimmed = text.trim();
    const juce::String accepted (allowPlus ? "0123456789.-+" : "0123456789.-");
    int length = 0;
    while (length < trimmed.length() && accepted.containsChar (trimmed[length]))
        ++length;
    const auto number = trimmed.substring (0, length);
    // Float("…") on the Mac: one optional leading sign, digits with at most one point.
    const auto unsignedPart = number.startsWithChar ('-') || number.startsWithChar ('+') ? number.substring (1) : number;
    if (unsignedPart.isEmpty() || unsignedPart == "." || unsignedPart.containsAnyOf ("+-")
        || unsignedPart.indexOfChar ('.') != unsignedPart.lastIndexOfChar ('.'))
        return std::nullopt;
    NumberAndUnit result;
    result.number = (float) number.getDoubleValue();
    result.unit = trimmed.substring (length).trim().toLowerCase();
    return result;
}

// MeterPeaks ----------------------------------------------------------------------------

Peaks MeterPeaks::take() noexcept
{
    Peaks p;
    p.inputLeft = peaks[0].exchange (0.0f, std::memory_order_relaxed);
    p.inputRight = peaks[1].exchange (0.0f, std::memory_order_relaxed);
    p.outputLeft = peaks[2].exchange (0.0f, std::memory_order_relaxed);
    p.outputRight = peaks[3].exchange (0.0f, std::memory_order_relaxed);
    return p;
}

void MeterPeaks::record (const float* left, const float* right, int count, int slot) noexcept
{
    float peakLeft = peaks[slot].load (std::memory_order_relaxed);
    float peakRight = peaks[slot + 1].load (std::memory_order_relaxed);
    for (int i = 0; i < count; ++i)
    {
        peakLeft = std::max (peakLeft, std::abs (left[i]));
        peakRight = std::max (peakRight, std::abs (right[i]));
    }
    peaks[slot].store (peakLeft, std::memory_order_relaxed);
    peaks[slot + 1].store (peakRight, std::memory_order_relaxed);
}

// Note values ---------------------------------------------------------------------------

juce::String noteLengthName (NoteLength length)
{
    switch (length)
    {
        case NoteLength::sixtyFourth:  return "1/64";
        case NoteLength::thirtySecond: return "1/32";
        case NoteLength::sixteenth:    return "1/16";
        case NoteLength::eighth:       return "1/8";
        case NoteLength::quarter:      return "1/4";
        case NoteLength::half:         return "1/2";
        case NoteLength::oneBar:       return "1 bar";
        case NoteLength::twoBars:      return "2 bar";
        case NoteLength::fourBars:     return "4 bar";
    }
    return {};
}

juce::String noteTypeName (NoteType type)
{
    switch (type)
    {
        case NoteType::normal:  return "Normal";
        case NoteType::triplet: return "Triplet";
        case NoteType::dotted:  return "Dotted";
    }
    return {};
}

juce::String noteTypeSuffix (NoteType type)
{
    return type == NoteType::triplet ? "T" : type == NoteType::dotted ? "D" : "";
}

double noteTypeFactor (NoteType type)
{
    return type == NoteType::triplet ? 2.0 / 3.0 : type == NoteType::dotted ? 1.5 : 1.0;
}

double quarterNotes (NoteLength length, double beatsPerBar)
{
    switch (length)
    {
        case NoteLength::oneBar:   return beatsPerBar;
        case NoteLength::twoBars:  return 2 * beatsPerBar;
        case NoteLength::fourBars: return 4 * beatsPerBar;
        default:                   return 4.0 / (double) (64 >> (int) length);
    }
}

NoteLength noteLengthFrom (float value)
{
    const int raw = std::isfinite (value) ? (int) std::lround (value) : (int) NoteLength::quarter;
    return (NoteLength) juce::jlimit (0, noteLengthCount - 1, raw);
}

NoteType noteTypeFrom (float value)
{
    const int raw = std::isfinite (value) ? (int) std::lround (value) : 0;
    return (NoteType) juce::jlimit (0, noteTypeCount - 1, raw);
}

juce::String noteValueString (NoteLength length, NoteType type)
{
    return noteLengthName (length) + noteTypeSuffix (type);
}

std::optional<std::pair<NoteLength, NoteType>> parseNoteValue (const juce::String& string)
{
    auto text = string.toLowerCase().removeCharacters (" ");
    auto type = NoteType::normal;
    if (text.endsWith ("t"))
    {
        type = NoteType::triplet;
        text = text.dropLastCharacters (1);
    }
    else if (text.endsWith ("d") || text.endsWith ("."))
    {
        type = NoteType::dotted;
        text = text.dropLastCharacters (1);
    }
    if (text.endsWith ("bars"))
        text = text.dropLastCharacters (1);
    for (int i = 0; i < noteLengthCount; ++i)
        if (noteLengthName ((NoteLength) i).removeCharacters (" ") == text)
            return std::make_pair ((NoteLength) i, type);
    return std::nullopt;
}

// Tempo -------------------------------------------------------------------------------

void Tempo::update (double beatsPerMinute, double numerator, int denominator) noexcept
{
    if (std::isfinite (beatsPerMinute) && beatsPerMinute >= 1.0 && beatsPerMinute <= 999.0)
        bpm.store (beatsPerMinute, std::memory_order_relaxed);
    if (numerator > 0 && denominator > 0)
        barQuarters.store (numerator * 4 / (double) denominator, std::memory_order_relaxed);
}

void Tempo::updatePosition (std::optional<double> beatPosition) noexcept
{
    ++renders;
    if (beatPosition.has_value() && std::isfinite (*beatPosition))
    {
        position.store (*beatPosition, std::memory_order_relaxed);
        moving.store (true, std::memory_order_relaxed);
    }
    else
    {
        moving.store (false, std::memory_order_relaxed);
    }
}

double Tempo::quarterNotes (NoteLength length, NoteType type) const noexcept
{
    return fx::quarterNotes (length, beatsPerBar()) * noteTypeFactor (type);
}

std::optional<double> Tempo::cyclePhase (NoteLength length, NoteType type) const noexcept
{
    if (! isMoving())
        return std::nullopt;
    const double cycle = beatPosition() / quarterNotes (length, type);
    return cycle - std::floor (cycle);
}

double Tempo::seconds (NoteLength length, NoteType type) const noexcept
{
    return fx::quarterNotes (length, beatsPerBar()) * noteTypeFactor (type) * 60 / beatsPerMinute();
}

// Kernel ------------------------------------------------------------------------------

Kernel::Kernel (const ParameterList& parameters) : parameterList (parameters)
{
    int largest = 0;
    for (const auto& p : parameters)
        largest = std::max (largest, p.address);
    indexOfAddress.assign ((size_t) largest + 1, -1);
    targets = std::make_unique<std::atomic<float>[]> (parameters.size());
    for (size_t i = 0; i < parameters.size(); ++i)
    {
        indexOfAddress[(size_t) parameters[i].address] = (int) i;
        targets[i].store (parameters[i].defaultValue);
    }
}

const Parameter* Kernel::parameter (int address) const
{
    if (address < 0 || address >= (int) indexOfAddress.size() || indexOfAddress[(size_t) address] < 0)
        return nullptr;
    return &parameterList[(size_t) indexOfAddress[(size_t) address]];
}

void Kernel::applyParameter (int address, float value) noexcept
{
    setTarget (address, value);
}

void Kernel::setTarget (int address, float value) noexcept
{
    if (auto* p = parameter (address))
        targets[(size_t) indexOfAddress[(size_t) address]].store (p->clamp (value), std::memory_order_relaxed);
}

float Kernel::targetValue (int address) const noexcept
{
    if (address < 0 || address >= (int) indexOfAddress.size() || indexOfAddress[(size_t) address] < 0)
        return 0.0f;
    return targets[(size_t) indexOfAddress[(size_t) address]].load (std::memory_order_relaxed);
}

bool Kernel::takeResetRequest() noexcept
{
    const int requested = resetRequests.load();
    if (requested == handledResets)
        return false;
    handledResets = requested;
    return true;
}
} // namespace mydaw::fx
