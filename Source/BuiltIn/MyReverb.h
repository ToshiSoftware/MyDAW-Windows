// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyReverb (ReverbKernel.swift, ReverbComponents.swift, ReverbParameter.swift):
//
//     input ─┬─ pre-delay ─ diffusion ─ tank ─ stereo image (WIDTH) ─ HPF ─ LPF ─┐ (wet)
//            └──────────────────────────────────────────────────────────────────┴─ mix ─ output

#pragma once

#include "MyFX.h"

namespace mydaw::fx
{
namespace ReverbParameter
{
enum : int { hpf = 0, lpf = 1, rt = 2, preDelay = 3, mix = 4, width = 5 };
const ParameterList& list();
/** HPF below 1 Hz and LPF at its top end are "Thru" (filter off). */
inline bool isHighPassThru (float value) { return value < 1.0f; }
inline bool isLowPassThru (float value) { return value >= 24000.0f - 0.5f; }
} // namespace ReverbParameter

constexpr float reverbFlushThreshold = 1e-20f;

/** Stereo delay of 0 to maximumSeconds, crossfading to a new delay time. */
class ReverbPreDelay
{
public:
    void prepare (double sampleRate, double maximumSeconds, double fadeSeconds);
    void reset (int delaySamples);
    void process (float inputLeft, float inputRight, int delaySamples, float& outLeft, float& outRight) noexcept;

private:
    std::vector<float> left { 0.0f }, right { 0.0f };
    int size = 1, mask = 0, writeIndex = 0, currentDelay = 0, previousDelay = 0, fadeLength = 1, fadeRemaining = 0;
    int maximumDelaySamples = 0;
};

/** Schroeder all-pass. */
class ReverbAllpass
{
public:
    explicit ReverbAllpass (float g) : gain (g) {}
    void prepare (int delaySamples);
    void reset();
    float process (float input) noexcept
    {
        const float delayed = buffer[(size_t) ((writeIndex - delay) & mask)];
        const float v = input - gain * delayed;
        buffer[(size_t) writeIndex] = v;
        writeIndex = (writeIndex + 1) & mask;
        return delayed + gain * v;
    }

private:
    std::vector<float> buffer { 0.0f };
    int size = 1, mask = 0, delay = 1, writeIndex = 0;
    const float gain;
};

/** The side signal raised below 200 Hz, then scaled by WIDTH. */
struct ReverbStereoImage
{
    static constexpr float sideBoost = 1.3f;
    static constexpr double sideBoostCutoff = 200.0;
    float lowPassCoefficient = 0.0f, sideLow = 0.0f;

    ReverbStereoImage() = default;
    explicit ReverbStereoImage (double sampleRate);
    void reset() { sideLow = 0.0f; }
    void flushDenormals() { if (std::abs (sideLow) < reverbFlushThreshold) sideLow = 0.0f; }
    void process (float left, float right, float width, float& outLeft, float& outRight) noexcept
    {
        const float mid = 0.5f * (left + right);
        float side = 0.5f * (left - right);
        sideLow += lowPassCoefficient * (side - sideLow);
        side += (sideBoost - 1.0f) * sideLow;
        side *= width;
        outLeft = mid + side;
        outRight = mid - side;
    }
};

/** Eight-line feedback delay network with a Hadamard feedback matrix. */
class ReverbTank
{
public:
    static constexpr int lineCount = 8;
    double highFrequencyRatio = 0.85;
    float loopDiffusion = 0.3f;
    float loudnessCompensation = 1.0f;

    void prepare (double sampleRate);
    void reset();
    void configure (double reverbTime);
    void renormalizeModulation() noexcept;
    void process (float left, float right, float& outLeft, float& outRight) noexcept;

private:
    double sampleRate = 48000.0;
    std::vector<float> buffer { 0.0f };
    int lineSize = 1, lineMask = 0, writeIndex = 0;
    float modulationDepth = 0.0f;
    float delays[lineCount] {}, lfoSin[lineCount] {}, lfoCos[lineCount] {}, lfoStepSin[lineCount] {},
        lfoStepCos[lineCount] {}, feedbackA[lineCount] {}, feedbackB[lineCount] {}, filterState[lineCount] {},
        lines[lineCount] {}, interpolatorState[lineCount] {};
    int taps[lineCount] { 1, 1, 1, 1, 1, 1, 1, 1 }, loopAllpassDelays[lineCount] { 1, 1, 1, 1, 1, 1, 1, 1 };
    std::vector<float> loopAllpassBuffer { 0.0f };
    int loopAllpassSize = 1, loopAllpassMask = 0, loopAllpassIndex = 0;
    ReverbAllpass diffuserLeft1 { 0.45f }, diffuserLeft2 { 0.375f }, diffuserRight1 { 0.45f }, diffuserRight2 { 0.375f };
    double configuredRT = -1.0;
};

/** 3rd-order Butterworth (TPT): a one-pole and a Q = 1 state-variable section. */
struct Butterworth3Coefficients
{
    float onePole = 0.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    Butterworth3Coefficients() = default;
    Butterworth3Coefficients (double cutoff, double sampleRate);
};

struct Butterworth3State
{
    float onePole = 0.0f, ic1 = 0.0f, ic2 = 0.0f;
    void flushDenormals()
    {
        if (std::abs (onePole) < reverbFlushThreshold) onePole = 0.0f;
        if (std::abs (ic1) < reverbFlushThreshold) ic1 = 0.0f;
        if (std::abs (ic2) < reverbFlushThreshold) ic2 = 0.0f;
    }
    float process (float input, const Butterworth3Coefficients& c, bool highPass) noexcept
    {
        const float v = (input - onePole) * c.onePole;
        const float low = v + onePole;
        onePole = low + v;
        const float first = highPass ? input - low : low;
        const float v3 = first - ic2;
        const float v1 = c.a1 * ic1 + c.a2 * v3;
        const float v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        return highPass ? first - v1 - v2 : v2;
    }
};

class ReverbKernel : public Kernel
{
public:
    static constexpr double maximumPreDelaySeconds = 1.0;

    ReverbKernel();
    void prepare (double sampleRate, int maximumFrames) override;
    void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                  int frames) noexcept override;
    double tailTime() const override;

    /** Clears all audio state and jumps every smoothed value to its target. */
    void reset();

private:
    double sampleRate = 48000.0;
    bool wasBypassed = false, isPrepared = false;
    ReverbPreDelay preDelay;
    ReverbTank tank;
    ReverbStereoImage stereoImage;
    Butterworth3State highPassLeft, highPassRight, lowPassLeft, lowPassRight;
    Butterworth3Coefficients highPassCoefficients, lowPassCoefficients;
    float mix = 1.0f, width = 1.0f, highPassEngage = 0.0f, lowPassEngage = 0.0f;
    double highPassCutoff = 0.0, lowPassCutoff = 0.0, logReverbTime = 0.0;
    float mixCoefficient = 0.0f;

    int preDelayTargetSamples() const;
    double highPassCutoffTarget() const;
    double lowPassCutoffTarget() const;
    void updateCoefficients (int chunkFrames);
};
} // namespace mydaw::fx
