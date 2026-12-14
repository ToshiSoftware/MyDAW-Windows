// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyDeEsser (DeEsserKernel.swift, DeEsserCrossover.swift, DeEsserGainChain.swift,
// DeEsserParameter.swift):
//
//     input ─ INPUT GAIN ─ LR4 crossover at FREQ ─┬─ low ─────────── delay D ─┬─ + ─ output
//                                                 └─ high ─┬──────── delay D ─ × g ┘
//                                                          └─ level ─ gain chain ─ g
//
// The output lags the input by the 2 ms look-ahead D, reported as latency.
// (The Mac unit's own bypass is not used here: MyDAW's slot bypasses.)

#pragma once

#include "MyFX.h"

namespace mydaw::fx
{
namespace DeEsserParameter
{
enum : int { inputGain = 0, frequency = 10, threshold = 20, attack = 21, release = 22, stereoLink = 23, listen = 30 };
const ParameterList& list();
} // namespace DeEsserParameter

/** 2nd-order Butterworth TPT state-variable coefficients. */
struct DeEsserFilterCoefficients
{
    static const double damping;
    double a1 = 1.0, a2 = 0.0, a3 = 0.0;
    DeEsserFilterCoefficients() = default;
    DeEsserFilterCoefficients (double frequency, double sampleRate);
};

struct DeEsserFilterStage
{
    double ic1 = 0.0, ic2 = 0.0;
    void reset() { ic1 = ic2 = 0.0; }
    void process (double x, const DeEsserFilterCoefficients& c, double& low, double& high) noexcept
    {
        const double v3 = x - ic2;
        const double v1 = c.a1 * ic1 + c.a2 * v3;
        const double v2 = ic2 + c.a2 * ic1 + c.a3 * v3;
        ic1 = 2 * v1 - ic1;
        ic2 = 2 * v2 - ic2;
        low = v2;
        high = x - DeEsserFilterCoefficients::damping * v1 - v2;
    }
};

/** Linkwitz-Riley 4th-order crossover for one channel. */
struct DeEsserCrossover
{
    DeEsserFilterStage split, low, high;
    void reset() { split.reset(); low.reset(); high.reset(); }
    void process (double x, const DeEsserFilterCoefficients& c, double& lowOut, double& highOut) noexcept
    {
        double firstLow, firstHigh, unused;
        split.process (x, c, firstLow, firstHigh);
        low.process (firstLow, c, lowOut, unused);
        high.process (firstHigh, c, unused, highOut);
    }
    /** |L + g·H| at frequency for a crossover at crossover. */
    static double response (double frequency, double crossover, double gain, double sampleRate);
};

/** The consonant limiter's gain for one channel, with a look-ahead of D frames. */
class DeEsserGainChain
{
public:
    float gain = 1.0f;
    void prepare (int lookAhead);
    void reset();
    void process (float wanted, double attack, double release) noexcept;

private:
    int window = 1, time = 0;
    std::vector<double> smoothedRing { 1.0 };
    std::vector<float> dequeValues { 1.0f };
    std::vector<int> dequeTimes { 0 };
    int dequeHead = 0, dequeCount = 0;
    double smoothed = 1.0, sum = 1.0;
};

struct DeEsserReadings
{
    float sibilanceLeft = 0.0f, sibilanceRight = 0.0f;   // linear peaks of the high band
    float reductionLeft = 0.0f, reductionRight = 0.0f;   // dB (≤ 0)
};

class DeEsserKernel : public Kernel
{
public:
    static constexpr double lookAheadSeconds = 0.002;

    DeEsserKernel();
    void prepare (double sampleRate, int maximumFrames) override;
    void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                  int frames) noexcept override;
    double tailTime() const override { return 0.0; }
    int latencySamples() const override { return lookAheadFrames (sampleRate); }
    static int lookAheadFrames (double sampleRate);

    DeEsserReadings takeReadings() noexcept;
    double currentSampleRate() const { return sampleRate; }
    void reset();

private:
    double sampleRate = 48000.0;
    bool isPrepared = false;
    std::atomic<float> readings[4] { 0.0f, 0.0f, 1.0f, 1.0f };   // SIB L, SIB R, lowest gain L, R
    DeEsserCrossover crossoverLeft, crossoverRight;
    DeEsserGainChain chainLeft, chainRight;
    DeEsserFilterCoefficients coefficients;
    std::vector<float> lowLeft { 0.0f }, lowRight { 0.0f }, highLeft { 0.0f }, highRight { 0.0f };
    int ringIndex = 0;
    std::vector<float> gainedLeft, gainedRight;
    int lookAhead = 1;
    float inputGain = 1.0f, threshold = 1.0f;
    double logFrequency = std::log (6500.0);
    float listenMix = 0.0f, smoothing = 0.0f, fadeStep = 0.0f;
    double frequencySmoothing = 0.0;
};
} // namespace mydaw::fx
