// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyMaximizer (MaximizerKernel.swift, MaximizerLimiter.swift,
// MaximizerUpward.swift, MaximizerHistory.swift, MaximizerParameter.swift):
//
//     input ─ INPUT GAIN ─ UPWARD ─ look-ahead limiter (ceiling = OUTPUT) ─ output
//
// The output lags the input by the 10 ms look-ahead, reported as latency.
// (The Mac unit's own bypass is not used here: MyDAW's slot bypasses.)

#pragma once

#include "MyFX.h"

#include <array>

namespace mydaw::fx
{
namespace MaximizerParameter
{
enum : int { inputGain = 0, upward = 10, threshold = 22, attack = 31, release = 30, outputLevel = 20 };
/** In fader order. */
const ParameterList& list();
} // namespace MaximizerParameter

/** One slice of the history graph. */
struct MaximizerColumn
{
    float peak = 0.0f;        // output peak (linear)
    float reduction = 0.0f;   // deepest limiter gain reduction, dB (≤ 0)
    float boost = 0.0f;       // mean UPWARD boost, dB (≥ 0)
    bool isBypassed = false;
};

namespace MaximizerHistory
{
constexpr int viewColumns = 568;
constexpr float viewWidth = 284.0f;
constexpr double spans[] = { 3, 6, 12 };
constexpr int capacity = 2400;
int columnFrames (double sampleRate);
} // namespace MaximizerHistory

/** Columns written on the render thread and read by the editor. */
class MaximizerHistoryRing
{
public:
    int count() const noexcept { return written.load (std::memory_order_acquire); }
    void write (const MaximizerColumn& column) noexcept;
    /** The columns after the first since, oldest first; the count to pass next time. */
    std::pair<std::vector<MaximizerColumn>, int> read (int since) const;

private:
    std::array<std::atomic<float>, MaximizerHistory::capacity * 4> values {};
    std::atomic<int> written { 0 };
};

struct MaximizerReadings
{
    float reduction = 0.0f;   // deepest limiter reduction, dB (≤ 0)
    float boost = 0.0f;       // mean UPWARD boost, dB (≥ 0)
};

class MaximizerLimiter
{
public:
    static constexpr double lookAheadSeconds = 0.01;
    static constexpr float margin = 0.99999f;

    int lookAhead = 0, attack = 0, safetyClips = 0;
    float gain = 1.0f;

    void prepare (double sampleRate);
    static float curve (float x, float threshold, float ceiling);
    static int lookAheadFrames (double sampleRate);
    void reset();
    void setRelease (float milliseconds);
    void setAttack (float milliseconds);
    void process (float& left, float& right, float ceiling, float threshold) noexcept;

private:
    int size = 1, index = 0, time = 0;
    std::vector<float> delayLeft { 0.0f }, delayRight { 0.0f }, delayCeiling { 1.0f }, wantedRing { 1.0f };
    std::vector<double> releasedRing { 1.0 };
    std::vector<float> dequeValues { 1.0f };
    std::vector<int> dequeTimes { 0 };
    int dequeHead = 0, dequeCount = 0;
    float released = 1.0f, releaseCoefficient = 1.0f, releaseMilliseconds = -1.0f;
    double smoothSum = 1.0, sampleRate = 48000.0;

    static int slot (int frameTime, int size) { return (frameTime % size + size) % size; }
    void push (float value, int frameTime) noexcept;
};

class MaximizerUpward
{
public:
    static constexpr float threshold = -6.0f;
    static constexpr double detectorFallSeconds = 0.05;
    static constexpr double releaseFactor = 10.0;
    static constexpr float silence = -60.0f;

    float boost = 0.0f;

    void prepare (double sampleRate);
    void reset() { boost = 0.0f; envelope = 0.0f; }
    void setTimes (float attackMilliseconds, float releaseMilliseconds);
    bool isIdle (float amount) const noexcept { return amount <= 0.0f && boost == 0.0f; }
    float gain (float level, float amount) noexcept;

private:
    float envelope = 0.0f, detectorFall = 0.0f, attackCoefficient = 1.0f, releaseCoefficient = 0.0f;
    float attackMs = -1.0f, releaseMs = -1.0f;
    double sampleRate = 48000.0;
};

class MaximizerKernel : public Kernel
{
public:
    MaximizerKernel();
    void prepare (double sampleRate, int maximumFrames) override;
    void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                  int frames) noexcept override;
    double tailTime() const override { return 0.0; }
    int latencySamples() const override { return MaximizerLimiter::lookAheadFrames (sampleRate); }

    MaximizerReadings takeReadings() noexcept;
    MaximizerHistoryRing history;
    double currentSampleRate() const { return sampleRate; }
    void reset();

private:
    struct ColumnBuilder
    {
        int frames = 0, length = 1, bypassedFrames = 0;
        float peak = 0.0f, lowestGain = 1.0f, boostSum = 0.0f;
        void reset (int newLength);
        bool add (float framePeak, float gain, float boost, bool bypassed, MaximizerColumn& finished) noexcept;
    };

    double sampleRate = 48000.0;
    bool isPrepared = false;
    std::atomic<float> readReduction { 0.0f }, readBoostSum { 0.0f }, readFrames { 0.0f };
    MaximizerUpward upward;
    MaximizerLimiter limiter;
    ColumnBuilder column;
    float inputGain = 1.0f, ceiling = 1.0f, threshold = 1.0f, smoothing = 0.0f;
};
} // namespace mydaw::fx
