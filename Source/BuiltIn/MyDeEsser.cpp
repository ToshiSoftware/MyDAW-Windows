// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyDeEsser.h"

#include <cmath>
#include <numeric>

namespace mydaw::fx
{
// Parameters --------------------------------------------------------------------------

namespace
{
ParameterList makeDeEsserParameters()
{
    using namespace DeEsserParameter;
    struct Spec { int address; const char* id; const char* name; float lo, hi, def; };
    const Spec specs[] = {
        { inputGain, "input_gain", "INPUT", -24, 24, 0 },
        { frequency, "frequency", "FREQ", 2000, 15000, 6500 },
        { threshold, "threshold", "THRESH", -60, 0, -12 },
        { attack, "attack", "ATTACK", 0, 5, 0 },
        { release, "release", "RELEASE", 5, 50, 10 },
        { stereoLink, "stereo_link", "STEREO LINK", 0, 1, 1 },
        { listen, "listen", "LISTEN", 0, 1, 0 },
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
        const bool isSwitch = address == stereoLink || address == listen;
        const float lo = s.lo, hi = s.hi, def = s.def;
        p.customClamp = [isSwitch, lo, hi, def] (float value)
        {
            if (! std::isfinite (value))
                return def;
            const float inRange = std::min (std::max (value, lo), hi);
            return isSwitch ? std::round (inRange) : inRange;
        };
        p.display = [address] (float value) -> juce::String
        {
            switch (address)
            {
                case inputGain: return format ("%+.1f dB", value);
                case threshold: return format ("%.1f dB", value);
                case frequency: return format (value >= 10000.0f ? "%.1fk" : "%.2fk", value / 1000.0f);
                case attack:    return format ("%.1f ms", value);
                case release:   return format ("%.0f ms", value);
                default:        return value >= 0.5f ? "On" : "Off";
            }
        };
        const auto clampFn = p.customClamp;
        p.parse = [address, isSwitch, clampFn] (const juce::String& string) -> std::optional<float>
        {
            const auto trimmed = string.trim();
            if (isSwitch)
            {
                if (trimmed.toLowerCase() == "on") return 1.0f;
                if (trimmed.toLowerCase() == "off") return 0.0f;
            }
            const auto n = splitNumber (trimmed, true);
            if (! n.has_value())
                return std::nullopt;
            float value = n->number;
            if (address == frequency && (n->unit.startsWith ("k") || value < 100.0f))
                value *= 1000.0f;
            return clampFn (value);
        };
        list.push_back (p);
    }
    return list;
}

inline float linear (float decibels) { return std::pow (10.0f, decibels / 20); }
inline float decibelsOf (float gain) { return gain < 1.0f ? 20 * std::log10 (std::max (gain, 1e-6f)) : 0.0f; }

double coefficient (float milliseconds, double sampleRate)
{
    if (! (milliseconds > 0.0f))
        return 1.0;
    return 1 - std::exp (-1 / ((double) milliseconds / 1000 * sampleRate));
}

constexpr double glideSeconds = 0.02;
constexpr double fadeSeconds = 0.01;
} // namespace

const ParameterList& DeEsserParameter::list()
{
    static const ParameterList parameters = makeDeEsserParameters();
    return parameters;
}

// Filters -------------------------------------------------------------------------------

const double DeEsserFilterCoefficients::damping = std::sqrt (2.0);

DeEsserFilterCoefficients::DeEsserFilterCoefficients (double frequency, double sampleRate)
{
    const double g = std::tan (juce::MathConstants<double>::pi * std::min (frequency, sampleRate * 0.49) / sampleRate);
    a1 = 1 / (1 + g * (g + damping));
    a2 = g * a1;
    a3 = g * a2;
}

double DeEsserCrossover::response (double frequency, double crossover, double gain, double sampleRate)
{
    const double nyquist = sampleRate * 0.4999;
    const double r = std::tan (juce::MathConstants<double>::pi * std::min (frequency, nyquist) / sampleRate)
                   / std::tan (juce::MathConstants<double>::pi * std::min (crossover, sampleRate * 0.49) / sampleRate);
    const double r4 = r * r * r * r;
    return (1 + gain * r4) / (1 + r4);
}

// Gain chain ----------------------------------------------------------------------------

void DeEsserGainChain::prepare (int lookAhead)
{
    window = lookAhead + 1;
    smoothedRing.assign ((size_t) window, 1.0);
    dequeValues.assign ((size_t) window, 1.0f);
    dequeTimes.assign ((size_t) window, 0);
    reset();
}

void DeEsserGainChain::reset()
{
    std::fill (smoothedRing.begin(), smoothedRing.end(), 1.0);
    time = 0;
    dequeHead = 0;
    dequeCount = 0;
    smoothed = 1.0;
    sum = (double) window;
    gain = 1.0f;
}

void DeEsserGainChain::process (float wanted, double attack, double release) noexcept
{
    if (dequeCount > 0 && dequeTimes[(size_t) dequeHead] <= time - window)
    {
        dequeHead = dequeHead + 1 == window ? 0 : dequeHead + 1;
        dequeCount -= 1;
    }
    while (dequeCount > 0)
    {
        const int last = (dequeHead + dequeCount - 1) % window;
        if (! (dequeValues[(size_t) last] >= wanted))
            break;
        dequeCount -= 1;
    }
    const int slot = (dequeHead + dequeCount) % window;
    dequeValues[(size_t) slot] = wanted;
    dequeTimes[(size_t) slot] = time;
    dequeCount += 1;
    const double hold = (double) dequeValues[(size_t) dequeHead];

    if (hold < smoothed)
    {
        smoothed += (hold - smoothed) * attack;
    }
    else if (hold > smoothed)
    {
        smoothed += (hold - smoothed) * release;
        if (hold - smoothed < 1e-7)
            smoothed = hold;
    }

    const int index = time % window;
    sum += smoothed - smoothedRing[(size_t) index];
    smoothedRing[(size_t) index] = smoothed;
    if (index == 0)
        sum = std::accumulate (smoothedRing.begin(), smoothedRing.end(), 0.0);
    gain = std::min (1.0f, (float) (sum / (double) window));
    time += 1;
}

// Kernel ------------------------------------------------------------------------------

DeEsserKernel::DeEsserKernel() : Kernel (DeEsserParameter::list()) {}

int DeEsserKernel::lookAheadFrames (double rate)
{
    return std::max (1, (int) std::round (lookAheadSeconds * rate));
}

DeEsserReadings DeEsserKernel::takeReadings() noexcept
{
    DeEsserReadings r;
    r.sibilanceLeft = readings[0].exchange (0.0f);
    r.sibilanceRight = readings[1].exchange (0.0f);
    r.reductionLeft = decibelsOf (readings[2].exchange (1.0f));
    r.reductionRight = decibelsOf (readings[3].exchange (1.0f));
    return r;
}

void DeEsserKernel::prepare (double rate, int maximumFrames)
{
    sampleRate = rate;
    lookAhead = lookAheadFrames (rate);
    const size_t window = (size_t) lookAhead + 1;
    lowLeft.assign (window, 0.0f);
    lowRight.assign (window, 0.0f);
    highLeft.assign (window, 0.0f);
    highRight.assign (window, 0.0f);
    gainedLeft.assign ((size_t) std::max (1, maximumFrames), 0.0f);
    gainedRight.assign ((size_t) std::max (1, maximumFrames), 0.0f);
    chainLeft.prepare (lookAhead);
    chainRight.prepare (lookAhead);
    smoothing = (float) (1 - std::exp (-1 / (glideSeconds * rate)));
    frequencySmoothing = 1 - std::exp (-1 / (glideSeconds * rate));
    fadeStep = (float) (1 / (fadeSeconds * rate));
    isPrepared = true;
    reset();
}

void DeEsserKernel::reset()
{
    using namespace DeEsserParameter;
    crossoverLeft.reset();
    crossoverRight.reset();
    chainLeft.reset();
    chainRight.reset();
    std::fill (lowLeft.begin(), lowLeft.end(), 0.0f);
    std::fill (lowRight.begin(), lowRight.end(), 0.0f);
    std::fill (highLeft.begin(), highLeft.end(), 0.0f);
    std::fill (highRight.begin(), highRight.end(), 0.0f);
    ringIndex = 0;
    inputGain = linear (target (DeEsserParameter::inputGain));
    threshold = linear (target (DeEsserParameter::threshold));
    logFrequency = std::log ((double) target (frequency));
    coefficients = DeEsserFilterCoefficients (std::exp (logFrequency), sampleRate);
    listenMix = target (listen) >= 0.5f ? 1.0f : 0.0f;
    takeResetRequest();
}

void DeEsserKernel::process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                             int frameCount) noexcept
{
    using namespace DeEsserParameter;
    if (! isPrepared || frameCount <= 0)
        return;
    if (takeResetRequest())
        reset();
    if (frameCount > (int) gainedLeft.size())
    {
        for (int start = 0; start < frameCount;)
        {
            const int count = std::min ((int) gainedLeft.size(), frameCount - start);
            process (inputLeft + start, inputRight + start, outputLeft + start,
                     outputRight != nullptr ? outputRight + start : nullptr, count);
            start += count;
        }
        return;
    }

    const bool isStereo = outputRight != nullptr;
    const float gainTarget = linear (target (DeEsserParameter::inputGain));
    const float thresholdTarget = linear (target (DeEsserParameter::threshold));
    const double logFrequencyTarget = std::log ((double) target (frequency));
    const bool isLinked = target (stereoLink) >= 0.5f;
    const float listenTarget = target (listen) >= 0.5f ? 1.0f : 0.0f;
    const double attackC = coefficient (target (attack), sampleRate);
    const double releaseC = coefficient (target (release), sampleRate);
    const int window = (int) lowLeft.size();

    float sibilanceLeft = readings[0].load (std::memory_order_relaxed);
    float sibilanceRight = readings[1].load (std::memory_order_relaxed);
    float lowestLeft = readings[2].load (std::memory_order_relaxed);
    float lowestRight = readings[3].load (std::memory_order_relaxed);

    for (int frame = 0; frame < frameCount; ++frame)
    {
        const float inLeft = inputLeft[frame];
        const float inRight = isStereo ? inputRight[frame] : inLeft;

        if (inputGain != gainTarget)
        {
            inputGain += (gainTarget - inputGain) * smoothing;
            if (std::abs (gainTarget - inputGain) < 1e-6f)
                inputGain = gainTarget;
        }
        const float left = inputGain == 1.0f ? inLeft : inLeft * inputGain;
        const float right = inputGain == 1.0f ? inRight : inRight * inputGain;
        gainedLeft[(size_t) frame] = left;
        gainedRight[(size_t) frame] = right;

        if (logFrequency != logFrequencyTarget)
        {
            logFrequency += (logFrequencyTarget - logFrequency) * frequencySmoothing;
            if (std::abs (logFrequencyTarget - logFrequency) < 1e-6)
                logFrequency = logFrequencyTarget;
            coefficients = DeEsserFilterCoefficients (std::exp (logFrequency), sampleRate);
        }
        double lowL, highL, lowR, highR;
        crossoverLeft.process ((double) left, coefficients, lowL, highL);
        if (isStereo)
            crossoverRight.process ((double) right, coefficients, lowR, highR);
        else
        {
            lowR = lowL;
            highR = highL;
        }

        if (threshold != thresholdTarget)
        {
            threshold += (thresholdTarget - threshold) * smoothing;
            if (std::abs (thresholdTarget - threshold) < 1e-7f)
                threshold = thresholdTarget;
        }
        const float levelLeft = (float) std::abs (highL);
        const float levelRight = (float) std::abs (highR);
        sibilanceLeft = std::max (sibilanceLeft, levelLeft);
        sibilanceRight = std::max (sibilanceRight, levelRight);
        const float detectedLeft = isLinked ? std::max (levelLeft, levelRight) : levelLeft;
        const float detectedRight = isLinked ? std::max (levelLeft, levelRight) : levelRight;
        chainLeft.process (detectedLeft > threshold ? threshold / detectedLeft : 1.0f, attackC, releaseC);
        const float gainLeft = chainLeft.gain;
        float gainRight = gainLeft;
        if (isStereo)
        {
            chainRight.process (detectedRight > threshold ? threshold / detectedRight : 1.0f, attackC, releaseC);
            gainRight = chainRight.gain;
        }

        const int readIndex = ringIndex + 1 == window ? 0 : ringIndex + 1;
        lowLeft[(size_t) ringIndex] = (float) lowL;
        highLeft[(size_t) ringIndex] = (float) highL;
        lowRight[(size_t) ringIndex] = (float) lowR;
        highRight[(size_t) ringIndex] = (float) highR;
        ringIndex = readIndex;

        float outLeft = lowLeft[(size_t) readIndex] + gainLeft * highLeft[(size_t) readIndex];
        float outRight = lowRight[(size_t) readIndex] + gainRight * highRight[(size_t) readIndex];

        if (listenMix != listenTarget)
            listenMix = listenTarget > listenMix ? std::min (1.0f, listenMix + fadeStep) : std::max (0.0f, listenMix - fadeStep);
        if (listenMix > 0.0f)
        {
            outLeft += (highLeft[(size_t) readIndex] - outLeft) * listenMix;
            outRight += (highRight[(size_t) readIndex] - outRight) * listenMix;
        }

        outputLeft[frame] = outLeft;
        if (outputRight != nullptr)
            outputRight[frame] = outRight;
        lowestLeft = std::min (lowestLeft, gainLeft);
        lowestRight = std::min (lowestRight, gainRight);
    }

    readings[0].store (sibilanceLeft, std::memory_order_relaxed);
    readings[1].store (sibilanceRight, std::memory_order_relaxed);
    readings[2].store (lowestLeft, std::memory_order_relaxed);
    readings[3].store (lowestRight, std::memory_order_relaxed);
    meterPeaks.recordInput (gainedLeft.data(), isStereo ? gainedRight.data() : gainedLeft.data(), frameCount);
    meterPeaks.recordOutput (outputLeft, outputRight != nullptr ? outputRight : outputLeft, frameCount);
}
} // namespace mydaw::fx
