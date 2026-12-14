// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyDelay (DelayKernel.swift, DelayParameter.swift):
//
//     input ─┬─ mode routing ─ delay lines (feedback) ─ width ─┐ (wet)
//            └──────────────────────────────────────────────────┴─ mix ─ output

#pragma once

#include "MyFX.h"

namespace mydaw::fx
{
/** How the two delay lines are fed and heard (saved values). */
enum class DelayMode { mono = 0, stereo = 1, doubler = 2, pingPong = 3 };
constexpr int delayModeCount = 4;
juce::String delayModeName (DelayMode mode);
inline bool delayModeUsesFeedback (DelayMode m) { return m != DelayMode::doubler; }
inline bool delayModeUsesWidth (DelayMode m) { return m != DelayMode::mono; }

namespace DelayParameter
{
enum : int { mode = 0, time = 1, feedback = 2, width = 3, mix = 4, sync = 5, syncNote = 6, syncType = 7 };
const ParameterList& list();
} // namespace DelayParameter

/** One delay line, crossfading to a new delay time. Per sample: read once, then write once. */
class DelayLine
{
public:
    void prepare (int maximumDelay, int fadeLength);
    void reset (int delay);
    float read (int delay) noexcept
    {
        if (fadeRemaining == 0)
        {
            const int target = clampDelay (delay);
            if (target != currentDelay)
            {
                previousDelay = currentDelay;
                currentDelay = target;
                fadeRemaining = fadeLength;
            }
        }
        const float current = buffer[(size_t) ((writeIndex - currentDelay) & mask)];
        if (fadeRemaining <= 0)
            return current;
        const float previous = buffer[(size_t) ((writeIndex - previousDelay) & mask)];
        const float previousWeight = (float) fadeRemaining / (float) fadeLength;
        fadeRemaining -= 1;
        return current + previousWeight * (previous - current);
    }
    void write (float value) noexcept
    {
        buffer[(size_t) writeIndex] = value;
        writeIndex = (writeIndex + 1) & mask;
    }

private:
    std::vector<float> buffer { 0.0f };
    int size = 1, mask = 0, writeIndex = 0, currentDelay = 1, previousDelay = 1, fadeLength = 1, fadeRemaining = 0;
    int maximumDelay = 1;
    int clampDelay (int delay) const noexcept { return std::min (std::max (delay, 1), maximumDelay); }
};

class DelayKernel : public Kernel
{
public:
    static constexpr double maximumDelaySeconds = 10.0;
    static constexpr double doublerRightRatio = 1.5;

    DelayKernel();
    void prepare (double sampleRate, int maximumFrames) override;
    void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                  int frames) noexcept override;
    double tailTime() const override;
    Tempo* tempo() override { return &hostTempo; }

    DelayMode targetMode() const;
    /** TIME in seconds: the fader, or with SYNC the note length at the host's tempo. */
    double effectiveTime() const;
    void reset();

private:
    double sampleRate = 48000.0;
    bool isPrepared = false;
    Tempo hostTempo;
    DelayLine left, right;
    DelayMode mode = DelayMode::stereo;
    float gate = 1.0f, gateStep = 0.0f, feedback = 0.0f, width = 1.0f, mix = 1.0f, smoothing = 0.0f;

    std::pair<int, int> delays (DelayMode m) const;
};
} // namespace mydaw::fx
