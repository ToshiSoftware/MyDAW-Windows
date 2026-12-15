// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyMaximizer (MaximizerKernel.swift, MaximizerLimiter.swift,
// MaximizerUpward.swift, MaximizerModernLimiter.swift,
// MaximizerModernUpward.swift, MaximizerHistory.swift, MaximizerParameter.swift):
//
//     input ─ INPUT GAIN ─ UPWARD ─ look-ahead limiter (ceiling = OUTPUT) ─ output
//
// UPWARD and the limiter come in two versions, CLASSIC and MODERN (MODE), with
// the same latency. Only the chosen one runs; a switch first runs the other
// for 20 ms, then crossfades in 10 ms.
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
/** mode: 0 = CLASSIC, 1 = MODERN; settings saved before it existed are CLASSIC. */
enum : int { mode = 1, inputGain = 0, upward = 10, threshold = 22, character = 24, attack = 31, release = 30, outputLevel = 20 };
inline constexpr const char* modeNames[] = { "CLASSIC", "MODERN" };
/** In fader order; MODERN shows CHARACTER in place of ATTACK and RELEASE. */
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

/** Running maximum over the last window + 1 values (monotonic deque, O(1) per
    value). Shared by MODERN's two stages. */
class MaximizerSlidingMaximum
{
public:
    /** Allocates for windows up to maximum. Not while rendering. */
    void prepare (int maximum);
    void reset() noexcept { head = 0; count = 0; time = 0; }
    /** Empties the deque for a new window; the caller pushes the values the window already covers. */
    void restart (int newWindow) noexcept;
    float push (float value) noexcept;

private:
    std::vector<float> values { 0.0f, 0.0f };
    std::vector<int> times { 0, 0 };
    int head = 0, count = 0, time = 0, window = 0;
};

/** MODERN's UPWARD: the lifted sound is added to the original, and its share w
    fades out smoothly as the music gets louder:

        gain = 1 + (10^(UPWARD / 20) - 1) * w

    Full below -16 dBFS, nothing at 0 dBFS, slightly negative above (less drive
    into the limiter where it already works hard). The share drops within about
    1 ms, ahead of the peak (3 ms look-ahead). It comes back quickly after a
    short peak (27 ms) and slowly after sustained loudness (290 ms): the slow
    detector has then charged up. The audio is delayed by the look-ahead. */
class MaximizerModernUpward
{
public:
    static constexpr double lookAheadSeconds = 0.003;
    /** The slow detector sees a peak for this long, look-ahead included, so
        repeated short peaks add up in it and the share stays down. */
    static constexpr double holdSeconds = 0.010;
    static constexpr double attackSeconds = 0.001;
    static constexpr double fastReleaseSeconds = 0.027;
    /** Sustained loudness charges the slow detector fully in this time. */
    static constexpr double chargeSeconds = 0.085;
    static constexpr double slowReleaseSeconds = 0.290;
    static constexpr float lowestShare = -0.097f;

    /** Current gain (a little below 1 where the music is over 0 dBFS). */
    float gain = 1.0f;

    void prepare (double sampleRate, int lookAheadFrames);
    void reset (float amount) noexcept;
    static float liftFor (float decibels) noexcept;
    /** The share (1 ... -0.097) for a peak level in dBFS. */
    static float share (float decibels) noexcept;
    /** Takes one frame in and gives back the one from the look-ahead ago, lifted. */
    void process (float& left, float& right, float liftTarget) noexcept;

private:
    int lookAhead = 0, index = 0;
    std::vector<float> delayLeft { 0.0f }, delayRight { 0.0f };
    MaximizerSlidingMaximum peaks, heldPeaks;
    float lastPeak = -1.0f, lastHeldPeak = -1.0f;
    /** 1 - share for the current peak (0 ... 1.097), and for the peak held longer, which charges slow. */
    float dip = 0.0f, heldDip = 0.0f;
    float slow = 0.0f, fast = 0.0f;
    /** 10^(UPWARD / 20) - 1, smoothed. */
    float lift = 0.0f;
    float liftSmoothing = 1.0f, attack = 1.0f, fastRelease = 1.0f, charge = 1.0f, slowRelease = 1.0f;

    void resetDetector() noexcept;
    static float dipFor (float peak) noexcept;
};

/** MODERN's limiter, stereo linked. Works on the reduction in dB:

        needed       soft knee from THRESHOLD to the ceiling, per frame
        bass hold    while a long (low) wave is over, its reduction is kept
                     until the next half wave, so the gain does not move
                     within the wave (which would distort it)
        look-ahead   maximum over a window of W
        slow tails   never less than the sum of two decaying parts
                     (9.5 ms; about 0.1 s from CHARACTER 4 up)
        smooth       two means of W/2: an S-shaped ramp that ends at the peak
        output       the delayed frame, reduced

    CHARACTER sets W and the tails: 0 is a plain clip, low values are loud and
    fast, high values smooth. The delay is fixed, so the latency never changes.
    The reduction is never less than the one the output frame needs; the final
    clip only catches rounding (safetyClips). */
class MaximizerModernLimiter
{
public:
    /** What one CHARACTER value stands for. */
    struct Shape
    {
        float window;   // look-ahead window in ms
        float middle;   // share of the 9.5 ms tail at 12 dB of reduction
        float slow;     // share of the slow tail
    };
    static constexpr double middleSeconds = 0.0095;
    /** Bass hold: as long as the wave was over, less the first 0.5 ms. */
    static constexpr double holdSkipSeconds = 0.0005;
    static constexpr double longestHoldSeconds = 0.006;
    static Shape shapeFor (float character) noexcept;

    /** Current gain (<= 1). */
    float gain = 1.0f;
    int safetyClips = 0;

    void prepare (double sampleRate, int lookAheadFrames);
    void reset() noexcept;
    /** CHARACTER (cheap when unchanged). */
    void setCharacter (float value) noexcept;
    /** Takes one frame in and gives back the one from the look-ahead ago,
        limited to the ceiling it came in with (linear values). */
    void process (float& left, float& right, float ceiling, float threshold) noexcept;

private:
    double sampleRate = 48000.0;
    float character = -1.0f;
    Shape shape { 0.0f, 0.0f, 0.0f };
    /** W in frames, and the two means' lengths (frames looked back). */
    int window = 0, firstLength = 0, secondLength = 0;

    // Rings over the last lookAhead + 1 frames; index is the current one.
    int lookAhead = 0, size = 1, index = 0;
    std::vector<float> delayLeft { 0.0f }, delayRight { 0.0f }, delayCeiling { 1.0f };
    /** The reduction each frame needs, without and with the bass hold. */
    std::vector<float> neededRing { 0.0f }, heldRing { 0.0f };
    /** Inputs of the two means. */
    std::vector<double> firstRing { 0.0 }, secondRing { 0.0 };
    double firstSum = 0.0, secondSum = 0.0;
    MaximizerSlidingMaximum peaks;

    float middleTail = 0.0f, slowTail = 0.0f, middleDecay = 0.0f, slowDecay = 0.0f;

    // Bass hold.
    float runSign = 0.0f, runPeak = 0.0f, heldReduction = 0.0f;
    int runLength = 0, heldLength = 0, holdFrames = 0, holdSkip = 0, longestHold = 0;

    /** After W changes, the jump in the smoothed reduction fades out. */
    float offset = 0.0f, offsetDecay = 0.0f, lastSmoothed = 0.0f;

    float smoothed() const noexcept;
    /** Ring slot back frames before the current one (0 ... lookAhead). */
    int slot (int back) const noexcept { return index - back < 0 ? index - back + size : index - back; }
    void rebuildSums (bool includingCurrent) noexcept;
    float bassHold (float needed, float sample) noexcept;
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
    /** Times a final clip had to catch a sample (should stay 0). */
    int safetyClips() const { return limiter.safetyClips + modernLimiter.safetyClips; }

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
    MaximizerModernUpward modernUpward;
    MaximizerModernLimiter modernLimiter;
    /** The chain being heard, and whether the other one is coming in. */
    bool isModern = true, isSwitching = false;
    int warmUpLeft = 0, warmUpFrames = 0;
    /** 0 = the old chain, 1 = the new one, while switching. */
    float switchMix = 0.0f, fadeStep = 0.0f;
    ColumnBuilder column;
    float inputGain = 1.0f, ceiling = 1.0f, threshold = 1.0f, smoothing = 0.0f;

    struct ChainReading { float gain, boost; };
    void resetChain (bool modern) noexcept;
    /** One frame through UPWARD and the limiter of one chain. */
    ChainReading runChain (bool modern, float& left, float& right, float amount, float modernLift, bool runsUpward) noexcept;
};
} // namespace mydaw::fx
