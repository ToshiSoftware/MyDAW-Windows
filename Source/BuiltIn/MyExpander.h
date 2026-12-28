// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyExpander (ExpanderKernel.swift, ExpanderCurve.swift, ExpanderParameter.swift):
//
//     input ─┬───────────────────────────────────── delay D ─ × gain ─ output
//            └─ louder channel ─ (delay D) ─ peak of 10 ms ─ curve ─ ATTACK / HOLD / RELEASE
//
// The audio always lags by D = 2 ms, reported as latency, so LOOK AHEAD does
// not shift the sound. With LOOK AHEAD the detector hears the input undelayed
// and the gain starts opening D before a note comes out; without it the
// detector is delayed too. The 10 ms peak keeps the gain still between the
// crests of low notes (down to 50 Hz). Both channels get one gain, from the
// louder. Fully open, the output is the delayed input bit for bit.

#pragma once

#include "MyFX.h"

namespace mydaw::fx
{
namespace ExpanderParameter
{
enum : int { threshold = 0, ratio = 1, range = 2, attack = 10, hold = 11, release = 12, lookAhead = 20 };
const ParameterList& list();
} // namespace ExpanderParameter

/** The static curve in dB, shared by the kernel and the graph: unchanged from
    THRESH up; below it turned down by (THRESH - input)(RATIO - 1), at most RANGE. */
struct ExpanderCurve
{
    double threshold = 0, ratio = 1;
    double range = 0;   // most negative gain (<= 0)

    /** Gain (<= 0) for a level. */
    double gain (double level) const noexcept
    {
        return level >= threshold ? 0.0 : std::max ((level - threshold) * (ratio - 1), range);
    }
    double output (double level) const noexcept { return level + gain (level); }
    /** The level at which RANGE is reached; nullopt when nothing is turned down. */
    std::optional<double> floorLevel() const
    {
        return ratio > 1 && range < 0 ? std::optional<double> (threshold + range / (ratio - 1)) : std::nullopt;
    }
    /** RATIO and RANGE that put the lower corner at level, output. */
    static std::pair<double, double> settings (double cornerLevel, double cornerOutput, double threshold)
    {
        const double range = std::min (0.0, cornerOutput - cornerLevel);
        const double distance = std::max (threshold - cornerLevel, 0.01);
        return { 1 - range / distance, range };
    }
};

/** Highest value of the last window samples (monotonic deque, O(1)). */
class ExpanderPeakWindow
{
public:
    void prepare (int windowSize);
    void reset() noexcept { head = count = 0; time = 0; }
    float push (float value) noexcept
    {
        if (count > 0 && times[(size_t) head] <= time - window)
        {
            head = head + 1 == window ? 0 : head + 1;
            count -= 1;
        }
        while (count > 0)
        {
            int last = head + count - 1;
            if (last >= window)
                last -= window;
            if (! (values[(size_t) last] <= value))
                break;
            count -= 1;
        }
        int slot = head + count;
        if (slot >= window)
            slot -= window;
        values[(size_t) slot] = value;
        times[(size_t) slot] = time;
        count += 1;
        time += 1;
        return values[(size_t) head];
    }

private:
    std::vector<float> values { 0.0f };
    std::vector<juce::int64> times { 0 };
    int window = 1, head = 0, count = 0;
    juce::int64 time = 0;
};

struct ExpanderReadings
{
    float level = 0.0f;       // highest detected level since the editor last asked, linear
    float reduction = 0.0f;   // the gain now, dB (<= 0)
};

class ExpanderKernel : public Kernel
{
public:
    ExpanderKernel();
    void prepare (double sampleRate, int maximumFrames) override;
    void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                  int frames) noexcept override;
    double tailTime() const override { return 0.0; }
    int latencySamples() const override { return lookAhead (sampleRate); }
    static int lookAhead (double sampleRate);

    ExpanderReadings takeReadings() noexcept;
    void reset();

private:
    double sampleRate = 48000.0;
    bool isPrepared = false;
    std::atomic<float> readLevel { 0.0f }, readReduction { 0.0f };
    ExpanderPeakWindow peakWindow;
    std::vector<float> delayLeft { 0.0f }, delayRight { 0.0f }, delayLevel { 0.0f };
    int ringIndex = 0;
    Glide threshold, ratio, range;
    double gain = 0.0;     // dB
    float factor = 1.0f;
    int holdLeft = 0;
    double smoothing = 0.0;
};
} // namespace mydaw::fx
