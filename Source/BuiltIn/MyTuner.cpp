// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyTuner.h"

#include <cmath>

namespace mydaw::fx
{
juce::String tunerModeName (TunerMode mode)
{
    return mode == TunerMode::guitar ? "Guitar" : "Chromatic";
}

// Parameters --------------------------------------------------------------------------

namespace
{
ParameterList makeTunerParameters()
{
    using namespace TunerParameter;
    ParameterList list;
    {
        Parameter p;
        p.address = calibration;
        p.identifier = "calibration";
        p.displayName = "Calibration";
        p.minimum = 430;
        p.maximum = 450;
        p.defaultValue = 440;
        p.customClamp = [] (float value)
        {
            if (! std::isfinite (value))
                return 440.0f;
            return std::round (std::min (std::max (value, 430.0f), 450.0f) * 2) / 2;
        };
        p.display = [] (float value) { return format ("%.1f Hz", value); };
        list.push_back (p);
    }
    {
        Parameter p;
        p.address = mode;
        p.identifier = "mode";
        p.displayName = "Mode";
        p.minimum = 0;
        p.maximum = 1;
        p.defaultValue = 0;
        p.valueStrings = { tunerModeName (TunerMode::chromatic), tunerModeName (TunerMode::guitar) };
        p.display = [] (float value) { return tunerModeName (std::round (value) == 1.0f ? TunerMode::guitar : TunerMode::chromatic); };
        list.push_back (p);
    }
    {
        Parameter p;
        p.address = strobe;
        p.identifier = "strobe";
        p.displayName = "Strobe";
        p.minimum = 0;
        p.maximum = 1;
        p.defaultValue = 0;
        p.valueStrings = { "Off", "On" };
        p.display = [] (float value) { return juce::String (value >= 0.5f ? "On" : "Off"); };
        list.push_back (p);
    }
    for (auto& p : list)
    {
        if (! p.customClamp)
        {
            const float lo = p.minimum, hi = p.maximum, def = p.defaultValue;
            p.customClamp = [lo, hi, def] (float value)
            {
                if (! std::isfinite (value))
                    return def;
                return std::round (std::min (std::max (value, lo), hi));
            };
        }
        const auto strings = p.valueStrings;
        const auto clampFn = p.customClamp;
        p.parse = [strings, clampFn] (const juce::String& string) -> std::optional<float>
        {
            const auto trimmed = string.trim();
            for (int i = 0; i < strings.size(); ++i)
                if (strings[i].equalsIgnoreCase (trimmed))
                    return (float) i;
            const auto n = splitNumber (trimmed, true);
            if (! n.has_value())
                return std::nullopt;
            return clampFn (n->number);
        };
    }
    return list;
}
} // namespace

const ParameterList& TunerParameter::list()
{
    static const ParameterList parameters = makeTunerParameters();
    return parameters;
}

// Notes ---------------------------------------------------------------------------------

juce::String TunerNote::name() const
{
    static const char* const names[] = { "C", "C\xe2\x99\xaf", "D", "D\xe2\x99\xaf", "E", "F",
                                         "F\xe2\x99\xaf", "G", "G\xe2\x99\xaf", "A", "A\xe2\x99\xaf", "B" };
    return juce::String::fromUTF8 (names[((midiNote % 12) + 12) % 12]);
}

std::optional<TunerNote> TunerNote::nearest (double frequency, double calibration, TunerMode mode)
{
    if (! (frequency > 0) || ! (calibration > 0) || ! std::isfinite (frequency))
        return std::nullopt;
    const double note = 69 + 12 * std::log2 (frequency / calibration);
    TunerNote result;
    if (mode == TunerMode::chromatic)
    {
        const int nearestNote = (int) std::round (note);
        result.midiNote = nearestNote;
        result.cents = (note - (double) nearestNote) * 100;
        return result;
    }
    int index = 0;
    for (int i = 1; i < 6; ++i)
        if (std::abs ((double) guitarStrings[i] - note) < std::abs ((double) guitarStrings[index] - note))
            index = i;
    result.midiNote = guitarStrings[index];
    result.cents = (note - (double) guitarStrings[index]) * 100;
    result.guitarString = 6 - index;
    return result;
}

// Low-pass --------------------------------------------------------------------------------

TunerLowPass::Section::Section (double cutoff, double sampleRate, double q)
{
    const double w = 2 * juce::MathConstants<double>::pi * std::min (cutoff, 0.45 * sampleRate) / sampleRate;
    const double alpha = std::sin (w) / (2 * q);
    const double cosW = std::cos (w);
    const double a0 = 1 + alpha;
    b0 = (float) ((1 - cosW) / 2 / a0);
    b1 = (float) ((1 - cosW) / a0);
    b2 = b0;
    a1 = (float) (-2 * cosW / a0);
    a2 = (float) ((1 - alpha) / a0);
}

TunerLowPass::TunerLowPass (double cutoff, double sampleRate)
    : first (cutoff, sampleRate, 0.541196), second (cutoff, sampleRate, 1.306563)
{
}

// Kernel ------------------------------------------------------------------------------

namespace
{
constexpr double targetRate = 12000.0;
} // namespace

TunerKernel::TunerKernel() : Kernel (TunerParameter::list()) {}

void TunerKernel::prepare (double sampleRate, int)
{
    factor = std::max (1, (int) std::round (sampleRate / targetRate));
    const double decimated = sampleRate / (double) factor;
    filter = TunerLowPass (0.2 * decimated, sampleRate);
    rate.store (decimated);
    written.store (0);
    isPrepared = true;
    reset();
}

void TunerKernel::reset()
{
    filter.clear();
    phase = 0;
    takeResetRequest();
}

std::optional<int> TunerKernel::copyLatest (int count, float* destination) const noexcept
{
    jassert (count <= ringCapacity / 2);
    const int end = written.load (std::memory_order_acquire);
    if (end < count)
        return std::nullopt;
    for (int i = 0; i < count; ++i)
        destination[i] = ring[(size_t) ((end - count + i) & (ringCapacity - 1))];
    if (written.load (std::memory_order_acquire) - end > ringCapacity - count)
        return std::nullopt;
    return end;
}

void TunerKernel::analyze (const float* left, const float* right, int frameCount) noexcept
{
    if (! isPrepared || frameCount <= 0)
        return;
    if (takeResetRequest())
        reset();
    meterPeaks.recordInput (left, right, frameCount);
    if (! isAnalyzing.load (std::memory_order_relaxed))
        return;
    int end = written.load (std::memory_order_relaxed);
    constexpr int mask = ringCapacity - 1;
    for (int frame = 0; frame < frameCount; ++frame)
    {
        const float filtered = filter.process (0.5f * (left[frame] + right[frame]));
        phase += 1;
        if (phase >= factor)
        {
            phase = 0;
            ring[(size_t) (end & mask)] = filtered;
            end += 1;
        }
    }
    written.store (end, std::memory_order_release);
}

void TunerKernel::process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                           int frameCount) noexcept
{
    analyze (inputLeft, inputRight, frameCount);
    copySamples (inputLeft, outputLeft, frameCount);
    if (outputRight != nullptr)
        copySamples (inputRight, outputRight, frameCount);
    meterPeaks.recordOutput (outputLeft, outputRight != nullptr ? outputRight : outputLeft, frameCount);
}

// Detector ------------------------------------------------------------------------------

TunerPitchDetector::TunerPitchDetector (double rate)
    : sampleRate (rate),
      windowSize (std::max (64, (int) (rate * 0.085))),
      maximumLag ((int) (rate / lowestFrequency) + 2),
      minimumLag (std::max (2, (int) (rate / highestFrequency))),
      difference ((size_t) maximumLag + 2, 0.0f),
      normalized ((size_t) maximumLag + 2, 1.0f)
{
}

std::optional<TunerPitchDetector::Result> TunerPitchDetector::detect (const float* samples, int count)
{
    if (count < inputSize())
        return std::nullopt;
    const float* x = samples + (count - inputSize());

    float meanSquare = 0;
    for (int i = 0; i < windowSize; ++i)
        meanSquare += x[i] * x[i];
    meanSquare /= (float) windowSize;
    if (std::sqrt (meanSquare) < gate)
        return std::nullopt;

    difference[0] = 0;
    normalized[0] = 1;
    float runningSum = 0;
    for (int lag = 1; lag <= maximumLag; ++lag)
    {
        float distance = 0;
        for (int i = 0; i < windowSize; ++i)
        {
            const float d = x[i] - x[i + lag];
            distance += d * d;
        }
        difference[(size_t) lag] = distance;
        runningSum += distance;
        normalized[(size_t) lag] = runningSum > 0 ? distance * (float) lag / runningSum : 1.0f;
    }

    int lag = minimumLag;
    while (lag < maximumLag && normalized[(size_t) lag] >= threshold)
        ++lag;
    if (lag >= maximumLag)
        return std::nullopt;
    while (lag + 1 < maximumLag && normalized[(size_t) lag + 1] < normalized[(size_t) lag])
        ++lag;
    const double confidence = (double) (1 - normalized[(size_t) lag]);
    const double coarse = interpolatedMinimum (lag);

    double period = coarse;
    const int multiples = (int) ((double) (maximumLag - 1) / coarse);
    if (multiples >= 2)
        for (int multiple = multiples; multiple >= 2; --multiple)
        {
            const double expected = coarse * (double) multiple;
            const auto bottom = localMinimum ((int) std::round (expected));
            if (! bottom.has_value() || ! (normalized[(size_t) *bottom] < 2 * threshold))
                continue;
            const double refined = interpolatedMinimum (*bottom) / (double) multiple;
            if (std::abs (refined - coarse) < 0.02 * coarse)
            {
                period = refined;
                break;
            }
        }
    return Result { sampleRate / period, confidence };
}

std::optional<int> TunerPitchDetector::localMinimum (int center) const
{
    const int lower = std::max (1, center - 2);
    const int upper = std::min (maximumLag - 1, center + 2);
    if (lower > upper)
        return std::nullopt;
    int best = lower;
    for (int lag = lower; lag <= upper; ++lag)
        if (difference[(size_t) lag] < difference[(size_t) best])
            best = lag;
    if (! (difference[(size_t) best] <= difference[(size_t) best - 1] && difference[(size_t) best] <= difference[(size_t) best + 1]))
        return std::nullopt;
    return best;
}

double TunerPitchDetector::interpolatedMinimum (int lag) const
{
    if (lag <= 0 || lag >= maximumLag)
        return (double) lag;
    const double before = (double) difference[(size_t) lag - 1];
    const double at = (double) difference[(size_t) lag];
    const double after = (double) difference[(size_t) lag + 1];
    const double curvature = before - 2 * at + after;
    if (! (curvature > 0))
        return (double) lag;
    const double offset = 0.5 * (before - after) / curvature;
    return (double) lag + std::min (std::max (offset, -1.0), 1.0);
}

// Analyzer ------------------------------------------------------------------------------

TunerAnalyzer::Update TunerAnalyzer::update()
{
    const double rate = kernel.decimatedSampleRate();
    if (rate <= 0)
        return {};
    if (detector == nullptr || detector->sampleRate != rate)
    {
        detector = std::make_unique<TunerPitchDetector> (rate);
        buffer.assign ((size_t) detector->inputSize(), 0.0f);
        lastEnd = 0;
        lastPitch.reset();
        pendingOctave.reset();
    }
    const int writtenNow = kernel.writtenCount();
    if (writtenNow < lastEnd)
        lastEnd = 0;
    if (writtenNow - lastEnd < std::max (1, (int) (rate * hopSeconds)))
        return {};
    const int count = (int) buffer.size();
    const auto end = kernel.copyLatest (count, buffer.data());
    if (! end.has_value())
        return {};
    lastEnd = *end;
    const auto result = detector->detect (buffer.data(), count);
    if (! result.has_value())
    {
        lastPitch.reset();
        pendingOctave.reset();
        return { Update::Kind::silence, 0.0 };
    }
    return { Update::Kind::pitch, acceptingOctaveJumps (result->frequency) };
}

double TunerAnalyzer::acceptingOctaveJumps (double frequency)
{
    if (! lastPitch.has_value())
    {
        lastPitch = frequency;
        return frequency;
    }
    const double previous = *lastPitch;
    const double ratio = frequency / previous;
    const bool isOctaveJump = std::abs (ratio - 2) < 0.06 || std::abs (ratio - 0.5) < 0.015;
    if (isOctaveJump && (! pendingOctave.has_value() || std::abs (frequency / *pendingOctave - 1) >= 0.03))
    {
        pendingOctave = frequency;
        return previous;
    }
    pendingOctave.reset();
    lastPitch = frequency;
    return frequency;
}

// Display -------------------------------------------------------------------------------

std::optional<TunerNote> TunerDisplayState::note (double calibration, TunerMode mode) const
{
    if (! frequency.has_value())
        return std::nullopt;
    return TunerNote::nearest (*frequency, calibration, mode);
}

void TunerDisplayState::advance (const TunerAnalyzer::Update& update, double calibration, TunerMode mode, double interval)
{
    switch (update.kind)
    {
        case TunerAnalyzer::Update::Kind::pitch:
            frequency = update.frequency;
            isSounding = true;
            silentSeconds = 0;
            brightness = 1;
            break;
        case TunerAnalyzer::Update::Kind::silence:
            isSounding = false;
            break;
        case TunerAnalyzer::Update::Kind::none:
            break;
    }
    if (! isSounding && frequency.has_value())
    {
        silentSeconds += interval;
        if (silentSeconds > holdSeconds)
        {
            brightness = std::max (0.0, 1 - (silentSeconds - holdSeconds) / fadeSeconds);
            if (brightness == 0)
            {
                frequency.reset();
                midiNote.reset();
                needleCents = 0;
            }
        }
    }
    const auto n = note (calibration, mode);
    if (! n.has_value())
        return;
    const double targetCents = std::min (std::max (n->cents, TunerNote::centsLow), TunerNote::centsHigh);
    if (! midiNote.has_value() || n->midiNote != *midiNote)
    {
        midiNote = n->midiNote;
        needleCents = targetCents;
    }
    else
    {
        needleCents += (targetCents - needleCents) * (1 - std::exp (-interval / needleTimeConstant));
    }
    if (isSounding)
    {
        strobePhase += needleCents * strobeStripesPerCent * interval;
        strobePhase -= std::floor (strobePhase);
    }
}
} // namespace mydaw::fx
