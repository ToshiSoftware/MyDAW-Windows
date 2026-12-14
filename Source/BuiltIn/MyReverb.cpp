// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyReverb.h"

#include <cmath>

namespace mydaw::fx
{
// Parameters --------------------------------------------------------------------------

namespace
{
juce::String frequencyString (float value)
{
    return value < 1000.0f ? format ("%.0f Hz", value) : format ("%.2f kHz", value / 1000.0f);
}

Parameter reverbParameter (int address, const char* identifier, const char* name, float lo, float hi, float def)
{
    Parameter p;
    p.address = address;
    p.identifier = identifier;
    p.displayName = name;
    p.minimum = lo;
    p.maximum = hi;
    p.defaultValue = def;
    p.display = [address] (float value) -> juce::String
    {
        using namespace ReverbParameter;
        switch (address)
        {
            case hpf:      return isHighPassThru (value) ? juce::String ("Thru") : frequencyString (value);
            case lpf:      return isLowPassThru (value) ? juce::String ("Thru") : frequencyString (value);
            case rt:       return value < 10.0f ? format ("%.2f s", value) : format ("%.1f s", value);
            case preDelay: return format ("%.0f ms", value * 1000.0f);
            default:       return format ("%.0f%%", value);
        }
    };
    return p;
}

ParameterList makeReverbParameters()
{
    using namespace ReverbParameter;
    ParameterList list {
        reverbParameter (hpf, "hpf", "HPF", 0.0f, 1000.0f, 80.0f),
        reverbParameter (lpf, "lpf", "LPF", 200.0f, 24000.0f, 8000.0f),
        reverbParameter (rt, "rt", "RT", 0.1f, 60.0f, 2.0f),
        reverbParameter (preDelay, "preDelay", "PD", 0.0f, 1.0f, 0.020f),
        reverbParameter (mix, "mix", "MIX", 0.0f, 100.0f, 100.0f),
        reverbParameter (width, "width", "WIDTH", 0.0f, 100.0f, 100.0f),
    };
    for (auto& p : list)
    {
        const auto address = p.address;
        const auto lo = p.minimum, hi = p.maximum;
        const Parameter copy = p;
        p.parse = [address, lo, hi, copy] (const juce::String& string) -> std::optional<float>
        {
            const auto trimmed = string.trim();
            if (trimmed.toLowerCase() == "thru")
            {
                if (address == hpf) return lo;
                if (address == lpf) return hi;
                return std::nullopt;
            }
            const auto parsed = splitNumber (trimmed);
            if (! parsed.has_value())
                return std::nullopt;
            float value = parsed->number;
            const auto& unit = parsed->unit;
            switch (address)
            {
                case hpf:
                case lpf:      if (unit.startsWith ("k")) value *= 1000.0f; break;
                case rt:       if (unit.startsWith ("ms")) value /= 1000.0f; break;
                case preDelay: if (! unit.startsWith ("s")) value /= 1000.0f; break;   // ms unless "s"
                default:       break;
            }
            return copy.clamp (value);
        };
    }
    return list;
}
} // namespace

const ParameterList& ReverbParameter::list()
{
    static const ParameterList parameters = makeReverbParameters();
    return parameters;
}

// Pre-delay ---------------------------------------------------------------------------

void ReverbPreDelay::prepare (double sampleRate, double maximumSeconds, double fadeSeconds)
{
    maximumDelaySamples = (int) (sampleRate * maximumSeconds);
    size = nextPowerOfTwo (maximumDelaySamples + 4);
    mask = size - 1;
    left.assign ((size_t) size, 0.0f);
    right.assign ((size_t) size, 0.0f);
    fadeLength = std::max ((int) (sampleRate * fadeSeconds), 1);
    reset (0);
}

void ReverbPreDelay::reset (int delaySamples)
{
    std::fill (left.begin(), left.end(), 0.0f);
    std::fill (right.begin(), right.end(), 0.0f);
    writeIndex = 0;
    currentDelay = std::min (std::max (delaySamples, 0), maximumDelaySamples);
    previousDelay = currentDelay;
    fadeRemaining = 0;
}

void ReverbPreDelay::process (float inputLeft, float inputRight, int delaySamples, float& outLeft, float& outRight) noexcept
{
    left[(size_t) writeIndex] = inputLeft;
    right[(size_t) writeIndex] = inputRight;
    if (fadeRemaining == 0)
    {
        const int target = std::min (std::max (delaySamples, 0), maximumDelaySamples);
        if (target != currentDelay)
        {
            previousDelay = currentDelay;
            currentDelay = target;
            fadeRemaining = fadeLength;
        }
    }
    const int index = (writeIndex - currentDelay) & mask;
    outLeft = left[(size_t) index];
    outRight = right[(size_t) index];
    if (fadeRemaining > 0)
    {
        const int oldIndex = (writeIndex - previousDelay) & mask;
        const float oldWeight = (float) fadeRemaining / (float) fadeLength;
        outLeft += oldWeight * (left[(size_t) oldIndex] - outLeft);
        outRight += oldWeight * (right[(size_t) oldIndex] - outRight);
        fadeRemaining -= 1;
    }
    writeIndex = (writeIndex + 1) & mask;
}

// Diffusion ---------------------------------------------------------------------------

void ReverbAllpass::prepare (int delaySamples)
{
    delay = std::max (delaySamples, 1);
    size = nextPowerOfTwo (delay + 1);
    mask = size - 1;
    buffer.assign ((size_t) size, 0.0f);
    reset();
}

void ReverbAllpass::reset()
{
    std::fill (buffer.begin(), buffer.end(), 0.0f);
    writeIndex = 0;
}

ReverbStereoImage::ReverbStereoImage (double sampleRate)
    : lowPassCoefficient ((float) (1 - std::exp (-2 * juce::MathConstants<double>::pi * sideBoostCutoff / sampleRate)))
{
}

// Tank --------------------------------------------------------------------------------

namespace
{
constexpr double baseLengths[] = { 1381, 1669, 1847, 2341, 2617, 2999, 3491, 4289 };
constexpr double modulationRates[] = { 0.31, 0.47, 0.53, 0.67, 0.71, 0.83, 0.97, 1.09 };
constexpr double modulationDepthSeconds = 0.00017;
constexpr double tapFractions[] = { 0.11, 0.29, 0.17, 0.37, 0.23, 0.41, 0.13, 0.31 };
constexpr float tapGain = 0.7f;
constexpr double loopAllpassLengths[] = { 241, 113, 373, 167, 421, 199, 331, 283 };
constexpr float memorySteps = 131072.0f;
constexpr float productSteps = 2097152.0f;

/** Rounds toward zero to a grid of steps per unit. */
inline float truncateTo (float value, float steps) noexcept
{
    return std::trunc (value * steps) / steps;
}
} // namespace

void ReverbTank::prepare (double rate)
{
    sampleRate = rate;
    const double scale = rate / 44100.0;
    modulationDepth = (float) (modulationDepthSeconds * rate);
    double longest = 0.0;
    int longestAllpass = 0;
    for (int i = 0; i < lineCount; ++i)
    {
        loopAllpassDelays[i] = std::max ((int) (loopAllpassLengths[i] * scale), 1);
        longestAllpass = std::max (longestAllpass, loopAllpassDelays[i]);
        const double length = baseLengths[i] * scale;
        delays[i] = (float) length;
        taps[i] = std::max ((int) (length * tapFractions[i]), 1);
        longest = std::max (longest, length);
        const double step = 2 * juce::MathConstants<double>::pi * modulationRates[i] / rate;
        lfoStepSin[i] = (float) std::sin (step);
        lfoStepCos[i] = (float) std::cos (step);
    }
    lineSize = nextPowerOfTwo ((int) longest + (int) modulationDepth + 4);
    lineMask = lineSize - 1;
    buffer.assign ((size_t) (lineSize * lineCount), 0.0f);
    loopAllpassSize = nextPowerOfTwo (longestAllpass + 1);
    loopAllpassMask = loopAllpassSize - 1;
    loopAllpassBuffer.assign ((size_t) (loopAllpassSize * lineCount), 0.0f);
    diffuserLeft1.prepare ((int) (142 * scale));
    diffuserLeft2.prepare ((int) (379 * scale));
    diffuserRight1.prepare ((int) (107 * scale));
    diffuserRight2.prepare ((int) (277 * scale));
    configuredRT = -1.0;
    reset();
}

void ReverbTank::reset()
{
    std::fill (buffer.begin(), buffer.end(), 0.0f);
    std::fill (std::begin (filterState), std::end (filterState), 0.0f);
    std::fill (std::begin (interpolatorState), std::end (interpolatorState), 0.0f);
    std::fill (loopAllpassBuffer.begin(), loopAllpassBuffer.end(), 0.0f);
    loopAllpassIndex = 0;
    writeIndex = 0;
    for (int i = 0; i < lineCount; ++i)
    {
        const double phase = (double) i * 2 * juce::MathConstants<double>::pi / (double) lineCount;
        lfoSin[i] = (float) std::sin (phase);
        lfoCos[i] = (float) std::cos (phase);
    }
    diffuserLeft1.reset();
    diffuserLeft2.reset();
    diffuserRight1.reset();
    diffuserRight2.reset();
}

void ReverbTank::configure (double reverbTime)
{
    if (reverbTime == configuredRT)
        return;
    configuredRT = reverbTime;
    const double ratio = std::min (std::max (highFrequencyRatio, 0.05), 1.0);
    double meanLength = 0.0;
    for (int i = 0; i < lineCount; ++i)
    {
        const double length = (double) delays[i] + (loopDiffusion != 0.0f ? (double) loopAllpassDelays[i] : 0.0);
        meanLength += length / (double) lineCount;
        const double dcGain = std::pow (10.0, -3 * length / (reverbTime * sampleRate));
        const double nyquistGain = std::pow (10.0, -3 * length / (reverbTime * ratio * sampleRate));
        const double b = (dcGain - nyquistGain) / (dcGain + nyquistGain);
        feedbackA[i] = (float) (dcGain * (1 - b));
        feedbackB[i] = (float) b;
    }
    const double gain = std::pow (10.0, -3 * meanLength / (reverbTime * sampleRate));
    const double referenceGain = std::pow (10.0, -3 * meanLength / (2 * sampleRate));
    loudnessCompensation = (float) std::min (1.0, std::sqrt ((1 - gain * gain) / (1 - referenceGain * referenceGain)));
}

void ReverbTank::renormalizeModulation() noexcept
{
    for (int i = 0; i < lineCount; ++i)
    {
        const float magnitude = lfoSin[i] * lfoSin[i] + lfoCos[i] * lfoCos[i];
        const float correction = (3 - magnitude) * 0.5f;
        lfoSin[i] *= correction;
        lfoCos[i] *= correction;
    }
}

void ReverbTank::process (float left, float right, float& outLeft, float& outRight) noexcept
{
    const float diffusedLeft = diffuserLeft2.process (diffuserLeft1.process (left));
    const float diffusedRight = diffuserRight2.process (diffuserRight1.process (right));

    float tapLeft = 0.0f, tapRight = 0.0f;
    for (int i = 0; i < lineCount; ++i)
    {
        const float tap = buffer[(size_t) (i * lineSize + ((writeIndex - taps[i]) & lineMask))];
        const float signedTap = (i & 2) == 0 ? tap : -tap;
        if ((i & 1) == 0)
            tapLeft += signedTap;
        else
            tapRight += signedTap;
    }

    for (int i = 0; i < lineCount; ++i)
    {
        const float sine = lfoSin[i];
        const float cosine = lfoCos[i];
        lfoSin[i] = sine * lfoStepCos[i] + cosine * lfoStepSin[i];
        lfoCos[i] = cosine * lfoStepCos[i] - sine * lfoStepSin[i];
        const float delay = delays[i] + modulationDepth * sine;
        int whole = (int) delay;
        float fraction = delay - (float) whole;
        if (fraction < 0.1f)
        {
            whole -= 1;
            fraction += 1.0f;
        }
        const float coefficient = (1 - fraction) / (1 + fraction);
        const int base = i * lineSize;
        const float newer = buffer[(size_t) (base + ((writeIndex - whole) & lineMask))];
        const float older = buffer[(size_t) (base + ((writeIndex - whole - 1) & lineMask))];
        const float read = truncateTo (coefficient * (newer - interpolatorState[i]) + older, productSteps);
        interpolatorState[i] = read;
        const float filtered = truncateTo (feedbackA[i] * read + feedbackB[i] * filterState[i], productSteps);
        filterState[i] = filtered;
        if (loopDiffusion != 0.0f)
        {
            const int slot = i * loopAllpassSize;
            const float delayed = loopAllpassBuffer[(size_t) (slot + ((loopAllpassIndex - loopAllpassDelays[i]) & loopAllpassMask))];
            const float v = truncateTo (filtered - loopDiffusion * delayed, memorySteps);
            loopAllpassBuffer[(size_t) (slot + loopAllpassIndex)] = v;
            lines[i] = delayed + loopDiffusion * v;
        }
        else
        {
            lines[i] = filtered;
        }
    }

    outLeft = 0.5f * (lines[0] - lines[2] + lines[4] - lines[6]) + tapGain * tapLeft;
    outRight = 0.5f * (lines[1] - lines[3] + lines[5] - lines[7]) + tapGain * tapRight;

    for (int half = 1; half < lineCount; half *= 2)
        for (int start = 0; start < lineCount; start += half * 2)
            for (int i = start; i < start + half; ++i)
            {
                const float a = lines[i];
                const float b = lines[i + half];
                lines[i] = a + b;
                lines[i + half] = a - b;
            }

    constexpr float scale = 0.35355339f;
    for (int i = 0; i < lineCount; ++i)
    {
        const float input = (i & 1) == 0 ? diffusedLeft : diffusedRight;
        const float signedInput = (i & 2) == 0 ? input : -input;
        buffer[(size_t) (i * lineSize + writeIndex)] = truncateTo (scale * lines[i] + signedInput, memorySteps);
    }
    writeIndex = (writeIndex + 1) & lineMask;
    loopAllpassIndex = (loopAllpassIndex + 1) & loopAllpassMask;
}

Butterworth3Coefficients::Butterworth3Coefficients (double cutoff, double sampleRate)
{
    const double g = std::tan (juce::MathConstants<double>::pi * std::min (std::max (cutoff, 1.0), 0.49 * sampleRate) / sampleRate);
    onePole = (float) (g / (1 + g));
    const double k = 1.0;
    const double d = 1 / (1 + g * (g + k));
    a1 = (float) d;
    a2 = (float) (g * d);
    a3 = (float) (g * g * d);
}

// Kernel ------------------------------------------------------------------------------

namespace
{
constexpr int chunkSize = 32;
constexpr float wetGain = 0.245f;
constexpr double mixSmoothingSeconds = 0.02;
constexpr double preDelayFadeSeconds = 0.03;
constexpr double cutoffSmoothingSeconds = 0.03;
constexpr double reverbTimeSmoothingSeconds = 0.05;

double approach (double current, double target, double frames, double seconds, double sampleRate, double snapWithin)
{
    const double next = current + (target - current) * (1 - std::exp (-frames / (seconds * sampleRate)));
    return std::abs (target - next) < snapWithin ? target : next;
}
} // namespace

ReverbKernel::ReverbKernel() : Kernel (ReverbParameter::list()) {}

double ReverbKernel::tailTime() const
{
    return (double) target (ReverbParameter::preDelay) + (double) target (ReverbParameter::rt);
}

int ReverbKernel::preDelayTargetSamples() const
{
    return (int) std::round ((double) target (ReverbParameter::preDelay) * sampleRate);
}

double ReverbKernel::highPassCutoffTarget() const
{
    return (double) std::max (target (ReverbParameter::hpf), 10.0f);
}

double ReverbKernel::lowPassCutoffTarget() const
{
    return std::min ((double) target (ReverbParameter::lpf), 0.49 * sampleRate);
}

void ReverbKernel::prepare (double rate, int)
{
    sampleRate = rate;
    preDelay.prepare (rate, maximumPreDelaySeconds, preDelayFadeSeconds);
    tank.prepare (rate);
    stereoImage = ReverbStereoImage (rate);
    mixCoefficient = (float) (1 - std::exp (-1 / (mixSmoothingSeconds * rate)));
    isPrepared = true;
    reset();
}

void ReverbKernel::reset()
{
    using namespace ReverbParameter;
    preDelay.reset (preDelayTargetSamples());
    tank.reset();
    stereoImage.reset();
    highPassLeft = highPassRight = lowPassLeft = lowPassRight = Butterworth3State();
    takeResetRequest();

    mix = target (ReverbParameter::mix) / 100;
    width = target (ReverbParameter::width) / 100;
    highPassEngage = isHighPassThru (target (hpf)) ? 0.0f : 1.0f;
    lowPassEngage = isLowPassThru (target (lpf)) ? 0.0f : 1.0f;
    highPassCutoff = highPassCutoffTarget();
    lowPassCutoff = lowPassCutoffTarget();
    logReverbTime = std::log ((double) target (rt));
    highPassCoefficients = Butterworth3Coefficients (highPassCutoff, sampleRate);
    lowPassCoefficients = Butterworth3Coefficients (lowPassCutoff, sampleRate);
    tank.configure (std::exp (logReverbTime));
}

void ReverbKernel::updateCoefficients (int chunkFrames)
{
    const double frames = (double) chunkFrames;
    const double rtTarget = std::log ((double) target (ReverbParameter::rt));
    if (rtTarget != logReverbTime)
    {
        logReverbTime = approach (logReverbTime, rtTarget, frames, reverbTimeSmoothingSeconds, sampleRate, 1e-4);
        tank.configure (std::exp (logReverbTime));
    }
    const double highTarget = highPassCutoffTarget();
    if (highTarget != highPassCutoff)
    {
        highPassCutoff = approach (highPassCutoff, highTarget, frames, cutoffSmoothingSeconds, sampleRate, 0.01);
        highPassCoefficients = Butterworth3Coefficients (highPassCutoff, sampleRate);
    }
    const double lowTarget = lowPassCutoffTarget();
    if (lowTarget != lowPassCutoff)
    {
        lowPassCutoff = approach (lowPassCutoff, lowTarget, frames, cutoffSmoothingSeconds, sampleRate, 0.01);
        lowPassCoefficients = Butterworth3Coefficients (lowPassCutoff, sampleRate);
    }
}

void ReverbKernel::process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                            int frameCount) noexcept
{
    using namespace ReverbParameter;
    if (! isPrepared || frameCount <= 0)
        return;
    if (takeResetRequest())
        reset();
    meterPeaks.recordInput (inputLeft, inputRight, frameCount);

    for (int offset = 0; offset < frameCount;)
    {
        const int count = std::min (chunkSize, frameCount - offset);
        updateCoefficients (count);
        const auto highPass = highPassCoefficients;
        const auto lowPass = lowPassCoefficients;
        const float wetScale = wetGain * tank.loudnessCompensation;
        const float mixTarget = target (ReverbParameter::mix) / 100;
        const float widthTarget = target (ReverbParameter::width) / 100;
        const int preDelayTarget = preDelayTargetSamples();
        const float highPassEngageTarget = isHighPassThru (target (hpf)) ? 0.0f : 1.0f;
        const float lowPassEngageTarget = isLowPassThru (target (lpf)) ? 0.0f : 1.0f;

        for (int frame = offset; frame < offset + count; ++frame)
        {
            mix += (mixTarget - mix) * mixCoefficient;
            width += (widthTarget - width) * mixCoefficient;
            highPassEngage += (highPassEngageTarget - highPassEngage) * mixCoefficient;
            lowPassEngage += (lowPassEngageTarget - lowPassEngage) * mixCoefficient;

            const float dryLeft = inputLeft[frame];
            const float dryRight = inputRight[frame];
            float delayedLeft, delayedRight, wetLeft, wetRight;
            preDelay.process (dryLeft, dryRight, preDelayTarget, delayedLeft, delayedRight);
            tank.process (delayedLeft, delayedRight, wetLeft, wetRight);
            stereoImage.process (wetLeft * wetScale, wetRight * wetScale, width, wetLeft, wetRight);

            wetLeft += highPassEngage * (highPassLeft.process (wetLeft, highPass, true) - wetLeft);
            wetRight += highPassEngage * (highPassRight.process (wetRight, highPass, true) - wetRight);
            wetLeft += lowPassEngage * (lowPassLeft.process (wetLeft, lowPass, false) - wetLeft);
            wetRight += lowPassEngage * (lowPassRight.process (wetRight, lowPass, false) - wetRight);

            if (outputRight != nullptr)
            {
                outputLeft[frame] = dryLeft + mix * (wetLeft - dryLeft);
                outputRight[frame] = dryRight + mix * (wetRight - dryRight);
            }
            else
            {
                outputLeft[frame] = dryLeft + mix * (0.5f * (wetLeft + wetRight) - dryLeft);
            }
        }
        tank.renormalizeModulation();
        stereoImage.flushDenormals();
        highPassLeft.flushDenormals();
        highPassRight.flushDenormals();
        lowPassLeft.flushDenormals();
        lowPassRight.flushDenormals();
        offset += count;
    }
    meterPeaks.recordOutput (outputLeft, outputRight != nullptr ? outputRight : outputLeft, frameCount);
}
} // namespace mydaw::fx
