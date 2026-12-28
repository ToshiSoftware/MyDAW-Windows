// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyOverDrive (OverDriveKernel.swift, OverDriveShaper.swift,
// OverDriveOversampler.swift, OverDriveParameter.swift):
//
//     input ─┬─ LOW CUT ─ GAIN ─ clip (4x) ─ DC blocker ─ CRUSH ─ TONE ─ LEVEL ─ × MIX ─┬─ output
//            └─ delay (the 4x filters' latency) ───────────────────────── × (1 - MIX) ──┘
//
// The dry sound is delayed as much as the clipped one, so the two add up in
// phase; the latency is reported. CRUSH runs at the project's rate: the
// aliasing it makes is the effect. Filters that are off, and the DC blocker
// without ASYM, are not computed.

#pragma once

#include "MyFX.h"

#include <array>
#include <cmath>

namespace mydaw::fx
{
namespace OverDriveParameter
{
enum : int
{
    gain = 0, threshold = 1, softness = 2, asymmetry = 3,
    crushOn = 10, crushBits = 11, crushRate = 12,
    lowCut = 20, tone = 21,
    level = 30, mix = 31
};
const ParameterList& list();
/** LOW CUT at its lowest and TONE at its highest are not computed. */
inline bool isLowCutOff (float value) { return value <= 20.0f; }
inline bool isToneOff (float value) { return value >= 20000.0f; }
inline bool isLogarithmic (int address) { return address == crushRate || address == lowCut || address == tone; }
} // namespace OverDriveParameter

/** The clipper, shared by the kernel and the picture. Below the knee the input
    passes unchanged; above it bends towards the ceiling with a tanh (at SOFT 0
    it stops dead). The slope is continuous and the output never passes the ceiling. */
struct OverDriveShaper
{
    /** How far ASYM 100 % lowers the negative ceiling. */
    static constexpr float deepestAsymmetry = 0.7f;
    float ceiling, negativeCeiling, straight;

    /** ceiling linear; softness and asymmetry 0 ... 1. */
    OverDriveShaper (float c, float softness, float asymmetry) noexcept
        : ceiling (c), negativeCeiling (c * (1 - deepestAsymmetry * asymmetry)), straight (1 - softness) {}

    float operator() (float x) const noexcept { return x >= 0 ? bend (x, ceiling) : -bend (-x, negativeCeiling); }

private:
    float bend (float x, float top) const noexcept
    {
        const float knee = top * straight;
        if (x <= knee)
            return x;
        const float room = top - knee;
        return room > 1e-6f * top ? std::min (knee + room * std::tanh ((x - knee) / room), top) : top;
    }
};

/** Bit depth: 2^(bits-1) - 1 steps on each side of zero, up to the ceiling, so
    silence stays silent and lowering THRESH costs no steps. */
struct OverDriveQuantizer
{
    float steps;
    explicit OverDriveQuantizer (int bits) noexcept : steps ((float) ((1 << (std::max (bits, 2) - 1)) - 1)) {}
    float operator() (float x, float ceiling) const noexcept
    {
        const float level = std::round (x / ceiling * steps);
        return std::min (std::max (level, -steps), steps) / steps * ceiling;
    }
};

/** One 2x step up and one down through linear-phase half-band filters. Every
    second tap of a half-band filter is zero but the centre (0.5), so each step
    is one short FIR and one plain delay. */
class OverDriveHalfBand
{
public:
    /** Taps in all: 4 * half - 1, with a delay of 2 * half - 1 at the high rate. */
    explicit OverDriveHalfBand (int half);
    void reset() noexcept;

    /** One sample in, two out (the even one first). */
    void up (float x, float& even, float& odd) noexcept
    {
        upIndex = upIndex == 0 ? length - 1 : upIndex - 1;
        upHistory[(size_t) upIndex] = upHistory[(size_t) (upIndex + length)] = x;
        const float* recent = upHistory.data() + upIndex;
        even = 2 * convolve (recent);
        odd = recent[half - 1];
    }
    /** Two samples in, one out. */
    float down (float even, float odd) noexcept
    {
        downIndex = downIndex == 0 ? length - 1 : downIndex - 1;
        downHistory[(size_t) downIndex] = downHistory[(size_t) (downIndex + length)] = even;
        oddHistory[(size_t) downIndex] = oddHistory[(size_t) (downIndex + length)] = odd;
        return convolve (downHistory.data() + downIndex) + 0.5f * oddHistory[(size_t) (downIndex + half)];
    }

private:
    const int half, length;
    std::vector<float> taps, upHistory, downHistory, oddHistory;   // histories written twice, so a read never wraps
    int upIndex = 0, downIndex = 0;

    /** Newest sample first; the taps are symmetric. */
    float convolve (const float* recent) const noexcept
    {
        float sum = 0;
        for (int i = 0; i < half; ++i)
            sum += taps[(size_t) i] * (recent[i] + recent[length - 1 - i]);
        return sum;
    }
};

/** Runs the clipper at four times the sample rate, so that the harmonics it
    makes do not fold back as audible noise. One channel. */
class OverDriveOversampler
{
public:
    /** Samples the output lags the input: 31 from the first step, 5.5 from the
        second, and half a sample added to make it whole. */
    static constexpr int latency = 37;
    void reset() noexcept;
    float process (float x, const OverDriveShaper& shape) noexcept
    {
        float a, b, a0, a1, b0, b1;
        outer.up (x, a, b);
        inner.up (a, a0, a1);
        const float first = inner.down (shape (a0), shape (a1));
        inner.up (b, b0, b1);
        const float second = inner.down (shape (b0), shape (b1));
        // One sample later at twice the rate (half a sample in all).
        const float out = outer.down (pending, first);
        pending = second;
        return out;
    }

private:
    OverDriveHalfBand outer { 16 }, inner { 6 };
    float pending = 0.0f;
};

/** The filters of one channel: LOW CUT (6 dB/oct) before the clipper, the DC
    blocker after it, TONE (12 dB/oct low-pass) at the end. Each is mixed in by
    its fade, which is 0 while it is off. */
struct OverDriveFilters
{
    double lowCutState = 0, blockerState = 0, tone1 = 0, tone2 = 0;

    float lowCut (float x, double coefficient, float mix) noexcept
    {
        lowCutState += ((double) x - lowCutState) * coefficient;
        return x - (float) lowCutState * mix;
    }
    float blockDC (float x, double coefficient, float mix) noexcept
    {
        blockerState += ((double) x - blockerState) * coefficient;
        return x - (float) blockerState * mix;
    }
    /** Butterworth low-pass as a trapezoidal state variable filter: steady
        while its frequency moves. g = tan (pi f / fs). */
    float tone (float x, double g, float mix) noexcept
    {
        constexpr double k = 1.4142135623730951;
        const double high = ((double) x - (k + g) * tone1 - tone2) / (1 + g * (g + k));
        const double band = g * high + tone1;
        const double low = g * band + tone2;
        tone1 = g * high + band;
        tone2 = g * band + low;
        return x + ((float) low - x) * mix;
    }
};

class OverDriveKernel : public Kernel
{
public:
    OverDriveKernel();
    void prepare (double sampleRate, int maximumFrames) override;
    void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                  int frames) noexcept override;
    double tailTime() const override { return 0.0; }
    int latencySamples() const override { return OverDriveOversampler::latency; }

    double currentSampleRate() const { return sampleRate; }
    /** Highest level going into GAIN since the last call (linear). */
    float takeDriveLevel() noexcept { return driveReading.exchange (0.0f, std::memory_order_relaxed); }
    void reset();

private:
    double sampleRate = 48000.0;
    bool isPrepared = false;
    std::atomic<float> driveReading { 0.0f };
    OverDriveOversampler oversamplerLeft, oversamplerRight;
    OverDriveFilters filtersLeft, filtersRight;
    std::array<float, OverDriveOversampler::latency> dryLeft {}, dryRight {};
    int ringIndex = 0;
    double holdPhase = 1.0;   // sample and hold: 1 or more takes a new sample
    float heldLeft = 0.0f, heldRight = 0.0f;
    Glide gain, threshold, softness, asymmetry, level, mix;
    Glide lowCut, tone;       // natural logarithms of the frequencies
    double lowCutCoefficient = 0, toneCoefficient = 0, blockerCoefficient = 0;
    Fade lowCutFade, toneFade, blockerFade, crushFade;
    double smoothing = 0;
    float fadeStep = 0;

    double onePole (double frequency) const noexcept;
    double prewarped (double frequency) const noexcept;
};
} // namespace mydaw::fx
