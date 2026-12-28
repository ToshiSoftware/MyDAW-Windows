// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyExpander.h"

#include <cmath>

namespace mydaw::fx
{
// Parameters --------------------------------------------------------------------------

namespace
{
ParameterList makeExpanderParameters()
{
    using namespace ExpanderParameter;
    struct Spec { int address; const char* id; const char* name; float lo, hi, def; };
    const Spec specs[] = {
        { threshold, "threshold", "THRESH", -80.0f, 0.0f, -45.0f },
        { ratio, "ratio", "RATIO", 1.0f, 20.0f, 5.0f },
        { range, "range", "RANGE", -80.0f, 0.0f, -30.0f },
        { attack, "attack", "ATTACK", 0.1f, 100.0f, 0.5f },
        { hold, "hold", "HOLD", 0.0f, 500.0f, 50.0f },
        { release, "release", "RELEASE", 5.0f, 2000.0f, 250.0f },
        { lookAhead, "look_ahead", "LOOK AHEAD", 0.0f, 1.0f, 1.0f },
    };
    ParameterList list;
    for (const auto& s : specs)
    {
        Parameter p;
        p.address = s.address;
        p.identifier = s.id;
        p.displayName = s.name;
        p.minimum = s.lo;
        p.maximum = s.hi;
        p.defaultValue = s.def;
        const int address = s.address;
        const float lo = s.lo, hi = s.hi, def = s.def;
        p.customClamp = [address, lo, hi, def] (float value)
        {
            if (! std::isfinite (value))
                return def;
            const float inRange = std::min (std::max (value, lo), hi);
            return address == lookAhead ? std::round (inRange) : inRange;
        };
        p.display = [address] (float value) -> juce::String
        {
            switch (address)
            {
                case threshold: case range: return format ("%.1f dB", value);
                case ratio:                 return format ("1:%.1f", value);
                case lookAhead:             return value >= 0.5f ? "On" : "Off";
                default:                    return format (value < 10.0f ? "%.1f ms" : "%.0f ms", value);
            }
        };
        const auto clampFn = p.customClamp;
        // What display makes; a ratio also as a bare "5".
        p.parse = [address, clampFn] (const juce::String& string) -> std::optional<float>
        {
            auto trimmed = string.trim().toLowerCase();
            if (address == lookAhead && (trimmed == "on" || trimmed == "off"))
                return trimmed == "on" ? 1.0f : 0.0f;
            if (address == ratio && trimmed.containsChar (':'))
                trimmed = trimmed.fromFirstOccurrenceOf (":", false, false).trim();
            const auto n = splitNumber (trimmed, true);
            return n.has_value() ? std::optional<float> (clampFn (n->number)) : std::nullopt;
        };
        list.push_back (p);
    }
    return list;
}

constexpr double lookAheadSeconds = 0.002;
constexpr double detectorSeconds = 0.01;
constexpr double expanderGlideSeconds = 0.02;
/** Below any setting; what silence reads as. */
constexpr double silenceLevel = -200.0;

inline float factorOf (double decibels) noexcept
{
    return decibels == 0 ? 1.0f : (float) std::pow (10.0, decibels / 20);
}
} // namespace

const ParameterList& ExpanderParameter::list()
{
    static const ParameterList parameters = makeExpanderParameters();
    return parameters;
}

void ExpanderPeakWindow::prepare (int windowSize)
{
    window = std::max (1, windowSize);
    values.assign ((size_t) window, 0.0f);
    times.assign ((size_t) window, 0);
    reset();
}

// Kernel ------------------------------------------------------------------------------

ExpanderKernel::ExpanderKernel() : Kernel (ExpanderParameter::list()) {}

int ExpanderKernel::lookAhead (double rate)
{
    return std::max (1, (int) std::round (lookAheadSeconds * rate));
}

ExpanderReadings ExpanderKernel::takeReadings() noexcept
{
    ExpanderReadings r;
    r.level = readLevel.exchange (0.0f, std::memory_order_relaxed);
    r.reduction = readReduction.load (std::memory_order_relaxed);
    return r;
}

void ExpanderKernel::prepare (double rate, int)
{
    sampleRate = rate;
    delayLeft.assign ((size_t) latencySamples(), 0.0f);
    delayRight = delayLeft;
    delayLevel = delayLeft;
    peakWindow.prepare ((int) std::round (detectorSeconds * rate));
    smoothing = Glide::coefficient (expanderGlideSeconds, rate);
    isPrepared = true;
    reset();
}

/** The gate starts closed. */
void ExpanderKernel::reset()
{
    std::fill (delayLeft.begin(), delayLeft.end(), 0.0f);
    std::fill (delayRight.begin(), delayRight.end(), 0.0f);
    std::fill (delayLevel.begin(), delayLevel.end(), 0.0f);
    ringIndex = 0;
    peakWindow.reset();
    threshold.jump ((double) target (ExpanderParameter::threshold));
    ratio.jump ((double) target (ExpanderParameter::ratio));
    range.jump ((double) target (ExpanderParameter::range));
    gain = ExpanderCurve { threshold.value, ratio.value, range.value }.gain (silenceLevel);
    factor = factorOf (gain);
    holdLeft = 0;
    takeResetRequest();
}

void ExpanderKernel::process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                              int frameCount) noexcept
{
    if (! isPrepared || frameCount <= 0)
        return;
    if (takeResetRequest())
        reset();
    // Before processing: output may be the same memory as input.
    meterPeaks.recordInput (inputLeft, inputRight, frameCount);

    const double thresholdTarget = (double) target (ExpanderParameter::threshold);
    const double ratioTarget = (double) target (ExpanderParameter::ratio);
    const double rangeTarget = (double) target (ExpanderParameter::range);
    const double attack = Glide::coefficient ((double) target (ExpanderParameter::attack) / 1000, sampleRate);
    const double release = Glide::coefficient ((double) target (ExpanderParameter::release) / 1000, sampleRate);
    const int holdFrames = (int) ((double) target (ExpanderParameter::hold) / 1000 * sampleRate);
    const bool looksAhead = target (ExpanderParameter::lookAhead) >= 0.5f;
    const int delay = (int) delayLeft.size();

    ExpanderCurve curve { threshold.value, ratio.value, range.value };
    float highest = readLevel.load (std::memory_order_relaxed);
    // The curve is worked out again only when the peak or a setting moves.
    float lastPeak = -1.0f;
    double wanted = 0.0;

    for (int frame = 0; frame < frameCount; ++frame)
    {
        const float inLeft = inputLeft[frame];
        const float inRight = inputRight[frame];
        const float level = std::max (std::abs (inLeft), std::abs (inRight));
        const auto slot = (size_t) ringIndex;
        const float delayedLeft = std::exchange (delayLeft[slot], inLeft);
        const float delayedRight = std::exchange (delayRight[slot], inRight);
        const float delayedLevel = std::exchange (delayLevel[slot], level);
        ringIndex = ringIndex + 1 == delay ? 0 : ringIndex + 1;

        if (curve.threshold != thresholdTarget || curve.ratio != ratioTarget || curve.range != rangeTarget)
        {
            threshold.step (thresholdTarget, smoothing);
            ratio.step (ratioTarget, smoothing);
            range.step (rangeTarget, smoothing);
            curve = { threshold.value, ratio.value, range.value };
            lastPeak = -1.0f;
        }
        const float detected = looksAhead ? level : delayedLevel;
        highest = std::max (highest, detected);
        const float peak = peakWindow.push (detected);
        if (peak != lastPeak)
        {
            lastPeak = peak;
            wanted = curve.gain (peak > 1e-10f ? 20 * std::log10 ((double) peak) : silenceLevel);
        }

        // Up over ATTACK; down after HOLD, over RELEASE.
        if (wanted >= gain)
        {
            holdLeft = holdFrames;
            if (wanted > gain)
            {
                gain += (wanted - gain) * attack;
                if (wanted - gain < 1e-3)
                    gain = wanted;
                factor = factorOf (gain);
            }
        }
        else if (holdLeft > 0)
        {
            holdLeft -= 1;
        }
        else
        {
            gain += (wanted - gain) * release;
            if (gain - wanted < 1e-3)
                gain = wanted;
            factor = factorOf (gain);
        }

        outputLeft[frame] = factor == 1.0f ? delayedLeft : delayedLeft * factor;
        if (outputRight != nullptr)
            outputRight[frame] = factor == 1.0f ? delayedRight : delayedRight * factor;
    }

    readLevel.store (highest, std::memory_order_relaxed);
    readReduction.store ((float) gain, std::memory_order_relaxed);
    meterPeaks.recordOutput (outputLeft, outputRight != nullptr ? outputRight : outputLeft, frameCount);
}
} // namespace mydaw::fx
