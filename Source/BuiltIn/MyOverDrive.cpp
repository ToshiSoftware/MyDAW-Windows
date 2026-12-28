// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyOverDrive.h"

namespace mydaw::fx
{
// Parameters --------------------------------------------------------------------------

namespace
{
ParameterList makeOverDriveParameters()
{
    using namespace OverDriveParameter;
    struct Spec { int address; const char* id; const char* name; float lo, hi, def; };
    const Spec specs[] = {
        { gain, "gain", "GAIN", 0.0f, 36.0f, 12.0f },
        { threshold, "threshold", "THRESH", -24.0f, 0.0f, -12.0f },
        { softness, "softness", "SOFT", 0.0f, 100.0f, 100.0f },   // clip type: 0 % hard ... 100 % soft
        { asymmetry, "asymmetry", "ASYM", 0.0f, 100.0f, 0.0f },
        { crushOn, "crush_on", "CRUSH", 0.0f, 1.0f, 0.0f },
        { crushBits, "crush_bits", "BITS", 2.0f, 16.0f, 8.0f },
        { crushRate, "crush_rate", "RATE", 1000.0f, 48000.0f, 12000.0f },
        { lowCut, "low_cut", "LOW CUT", 20.0f, 500.0f, 20.0f },
        { tone, "tone", "TONE", 1000.0f, 20000.0f, 20000.0f },
        { level, "level", "LEVEL", -24.0f, 24.0f, 0.0f },
        { mix, "mix", "MIX", 0.0f, 100.0f, 100.0f },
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
        const bool stepped = address == crushOn || address == crushBits;
        p.customClamp = [stepped, lo, hi, def] (float value)
        {
            if (! std::isfinite (value))
                return def;
            const float inRange = std::min (std::max (value, lo), hi);
            return stepped ? std::round (inRange) : inRange;
        };
        p.display = [address] (float value) -> juce::String
        {
            if ((address == lowCut && isLowCutOff (value)) || (address == tone && isToneOff (value)))
                return "OFF";
            switch (address)
            {
                case gain: case level: return format ("%+.1f dB", value);
                case threshold:        return format ("%.1f dB", value);
                case softness:
                    if (value < 0.5f) return "HARD";
                    return value > 99.5f ? juce::String ("SOFT") : format ("%.0f%%", value);
                case asymmetry: case mix: return format ("%.0f%%", value);
                case crushOn:          return value >= 0.5f ? "On" : "Off";
                case crushBits:        return format ("%.0f bit", value);
                default:
                    if (value < 1000.0f) return format ("%.0f Hz", value);
                    return format (value < 10000.0f ? "%.2fk" : "%.1fk", value / 1000.0f);
            }
        };
        const auto clampFn = p.customClamp;
        // What display makes; "8k" is 8000 Hz, and for RATE and TONE a bare number below 100 is kHz.
        p.parse = [address, lo, hi, clampFn] (const juce::String& string) -> std::optional<float>
        {
            const auto trimmed = string.trim().toLowerCase();
            if ((address == softness && trimmed == "hard") || (address == crushOn && trimmed == "off")) return 0.0f;
            if (address == softness && trimmed == "soft") return 100.0f;
            if (address == crushOn && trimmed == "on") return 1.0f;
            if (address == lowCut && trimmed == "off") return lo;
            if (address == tone && trimmed == "off") return hi;
            const auto n = splitNumber (trimmed, true);
            if (! n.has_value())
                return std::nullopt;
            float value = n->number;
            if (isLogarithmic (address) && (n->unit.startsWith ("k") || (address != lowCut && value < 100.0f)))
                value *= 1000.0f;
            return clampFn (value);
        };
        list.push_back (p);
    }
    return list;
}

constexpr double overDriveGlideSeconds = 0.02;
constexpr double overDriveFadeSeconds = 0.01;
constexpr double blockerFrequency = 10.0;

inline double linearGain (float decibels) noexcept { return std::pow (10.0, (double) decibels / 20); }

/** Modified Bessel function of the first kind, order 0. */
double bessel (double x)
{
    double sum = 1, term = 1;
    for (int k = 1; k < 40; ++k)
    {
        term *= (x / 2 / (double) k) * (x / 2 / (double) k);
        sum += term;
    }
    return sum;
}
} // namespace

const ParameterList& OverDriveParameter::list()
{
    static const ParameterList parameters = makeOverDriveParameters();
    return parameters;
}

// Oversampling --------------------------------------------------------------------------

/** Kaiser window with about 80 dB of rejection. */
OverDriveHalfBand::OverDriveHalfBand (int h)
    : half (h), length (2 * h), taps ((size_t) length), upHistory ((size_t) length * 2),
      downHistory ((size_t) length * 2), oddHistory ((size_t) length * 2)
{
    const double pi = juce::MathConstants<double>::pi;
    const double centre = (double) (2 * half - 1);
    std::vector<double> values;
    double sum = 0;
    for (int i = 0; i < length; ++i)
    {
        const double offset = (double) (2 * i) - centre;
        const double position = offset / centre;
        const double window = bessel (7.857 * std::sqrt (std::max (0.0, 1 - position * position))) / bessel (7.857);
        values.push_back (std::sin (pi * offset / 2) / (pi * offset) * window);
        sum += values.back();
    }
    for (int i = 0; i < length; ++i)
        taps[(size_t) i] = (float) (values[(size_t) i] * 0.5 / sum);
}

void OverDriveHalfBand::reset() noexcept
{
    std::fill (upHistory.begin(), upHistory.end(), 0.0f);
    std::fill (downHistory.begin(), downHistory.end(), 0.0f);
    std::fill (oddHistory.begin(), oddHistory.end(), 0.0f);
    upIndex = downIndex = 0;
}

void OverDriveOversampler::reset() noexcept
{
    outer.reset();
    inner.reset();
    pending = 0.0f;
}

// Kernel ------------------------------------------------------------------------------

OverDriveKernel::OverDriveKernel() : Kernel (OverDriveParameter::list()) {}

double OverDriveKernel::onePole (double frequency) const noexcept
{
    return 1 - std::exp (-2 * juce::MathConstants<double>::pi * frequency / sampleRate);
}

double OverDriveKernel::prewarped (double frequency) const noexcept
{
    return std::tan (juce::MathConstants<double>::pi * std::min (frequency, 0.45 * sampleRate) / sampleRate);
}

void OverDriveKernel::prepare (double rate, int)
{
    sampleRate = rate;
    smoothing = Glide::coefficient (overDriveGlideSeconds, rate);
    fadeStep = (float) (1 / (overDriveFadeSeconds * rate));
    blockerCoefficient = onePole (blockerFrequency);
    isPrepared = true;
    reset();
}

void OverDriveKernel::reset()
{
    namespace P = OverDriveParameter;
    oversamplerLeft.reset();
    oversamplerRight.reset();
    filtersLeft = {};
    filtersRight = {};
    dryLeft.fill (0.0f);
    dryRight.fill (0.0f);
    ringIndex = 0;
    holdPhase = 1.0;
    heldLeft = heldRight = 0.0f;
    gain.jump (linearGain (target (P::gain)));
    threshold.jump (linearGain (target (P::threshold)));
    softness.jump ((double) target (P::softness) / 100);
    asymmetry.jump ((double) target (P::asymmetry) / 100);
    level.jump (linearGain (target (P::level)));
    mix.jump ((double) target (P::mix) / 100);
    lowCut.jump (std::log ((double) target (P::lowCut)));
    tone.jump (std::log ((double) target (P::tone)));
    lowCutCoefficient = onePole (std::exp (lowCut.value));
    toneCoefficient = prewarped (std::exp (tone.value));
    lowCutFade.jump (! P::isLowCutOff (target (P::lowCut)));
    toneFade.jump (! P::isToneOff (target (P::tone)));
    blockerFade.jump (target (P::asymmetry) > 0);
    crushFade.jump (target (P::crushOn) >= 0.5f);
    takeResetRequest();
}

void OverDriveKernel::process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                               int frameCount) noexcept
{
    namespace P = OverDriveParameter;
    if (! isPrepared || frameCount <= 0)
        return;
    if (takeResetRequest())
        reset();
    // Before processing: output may be the same memory as input.
    meterPeaks.recordInput (inputLeft, inputRight, frameCount);

    const bool isStereo = outputRight != nullptr;
    const double gainTarget = linearGain (target (P::gain));
    const double thresholdTarget = linearGain (target (P::threshold));
    const double softnessTarget = (double) target (P::softness) / 100;
    const double asymmetryTarget = (double) target (P::asymmetry) / 100;
    const double levelTarget = linearGain (target (P::level));
    const double mixTarget = (double) target (P::mix) / 100;
    const double lowCutTarget = std::log ((double) target (P::lowCut));
    const double toneTarget = std::log ((double) target (P::tone));
    const bool cutsLow = ! P::isLowCutOff (target (P::lowCut));
    const bool cutsHigh = ! P::isToneOff (target (P::tone));
    const bool crushes = target (P::crushOn) >= 0.5f;
    const OverDriveQuantizer quantizer ((int) target (P::crushBits));
    const double holdStep = std::min (1.0, (double) target (P::crushRate) / sampleRate);
    float highest = driveReading.load (std::memory_order_relaxed);

    for (int frame = 0; frame < frameCount; ++frame)
    {
        const float inLeft = inputLeft[frame];
        const float inRight = inputRight[frame];
        const float delayedLeft = std::exchange (dryLeft[(size_t) ringIndex], inLeft);
        const float delayedRight = std::exchange (dryRight[(size_t) ringIndex], inRight);
        ringIndex = ringIndex + 1 == OverDriveOversampler::latency ? 0 : ringIndex + 1;

        gain.step (gainTarget, smoothing);
        threshold.step (thresholdTarget, smoothing);
        softness.step (softnessTarget, smoothing);
        asymmetry.step (asymmetryTarget, smoothing);
        level.step (levelTarget, smoothing);
        mix.step (mixTarget, smoothing);
        if (lowCut.value != lowCutTarget)
        {
            lowCut.step (lowCutTarget, smoothing);
            lowCutCoefficient = onePole (std::exp (lowCut.value));
        }
        if (tone.value != toneTarget)
        {
            tone.step (toneTarget, smoothing);
            toneCoefficient = prewarped (std::exp (tone.value));
        }
        lowCutFade.step (cutsLow, fadeStep);
        toneFade.step (cutsHigh, fadeStep);
        blockerFade.step (asymmetryTarget > 0 || asymmetry.value > 0, fadeStep);
        crushFade.step (crushes, fadeStep);

        // LOW CUT and GAIN.
        float left = inLeft;
        float right = inRight;
        if (lowCutFade.value > 0)
        {
            left = filtersLeft.lowCut (left, lowCutCoefficient, lowCutFade.value);
            if (isStereo)
                right = filtersRight.lowCut (right, lowCutCoefficient, lowCutFade.value);
        }
        else
        {
            filtersLeft.lowCutState = filtersRight.lowCutState = 0;
        }
        highest = std::max ({ highest, std::abs (left), isStereo ? std::abs (right) : 0.0f });
        const float drive = (float) gain.value;

        // Clip.
        const OverDriveShaper shaper ((float) threshold.value, (float) softness.value, (float) asymmetry.value);
        left = oversamplerLeft.process (left * drive, shaper);
        if (isStereo)
            right = oversamplerRight.process (right * drive, shaper);
        if (blockerFade.value > 0)
        {
            left = filtersLeft.blockDC (left, blockerCoefficient, blockerFade.value);
            if (isStereo)
                right = filtersRight.blockDC (right, blockerCoefficient, blockerFade.value);
        }
        else
        {
            filtersLeft.blockerState = filtersRight.blockerState = 0;
        }

        // CRUSH: hold samples at RATE, round them to BITS.
        if (crushFade.value > 0)
        {
            if (holdPhase >= 1)
            {
                holdPhase -= 1;
                heldLeft = left;
                heldRight = right;
            }
            holdPhase += holdStep;
            left += (quantizer (heldLeft, shaper.ceiling) - left) * crushFade.value;
            if (isStereo)
                right += (quantizer (heldRight, shaper.ceiling) - right) * crushFade.value;
        }
        else
        {
            holdPhase = 1;
        }

        if (toneFade.value > 0)
        {
            left = filtersLeft.tone (left, toneCoefficient, toneFade.value);
            if (isStereo)
                right = filtersRight.tone (right, toneCoefficient, toneFade.value);
        }
        else
        {
            filtersLeft.tone1 = filtersLeft.tone2 = filtersRight.tone1 = filtersRight.tone2 = 0;
        }

        // MIX with the delayed input.
        const float wet = (float) (level.value * mix.value);
        const float dry = (float) (1 - mix.value);
        outputLeft[frame] = delayedLeft * dry + left * wet;
        if (isStereo)
            outputRight[frame] = delayedRight * dry + right * wet;
    }

    driveReading.store (highest, std::memory_order_relaxed);
    meterPeaks.recordOutput (outputLeft, outputRight != nullptr ? outputRight : outputLeft, frameCount);
}
} // namespace mydaw::fx
