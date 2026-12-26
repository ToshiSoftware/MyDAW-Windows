// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Audio processing load and dropouts for the status bar (AudioLoadMonitor.swift).
//
// - Load: the time the audio callback takes ÷ the length of the cycle it
//   renders, measured with the high-resolution counter around the callback.
// - Dropouts: a cycle that took longer than its length, a callback that came
//   much later than the previous one ended (skipped cycles), and the device's
//   own count of over- and underruns (AudioIODevice::getXRunCount).
//
// The audio thread writes running totals (atomics, no locks); the message
// thread samples them ten times a second and keeps its own previous values.
//
// Test aid (as the Mac's MyDAW.loadTestOffset): the environment variable
// MYDAW_LOAD_TEST_OFFSET=70 adds 70 % to every measured cycle.

#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>
#include <functional>

namespace mydaw
{
class AudioLoadMonitor : private juce::Timer
{
public:
    static constexpr double dropoutDisplaySeconds = 3.0;

    explicit AudioLoadMonitor (juce::AudioDeviceManager& manager);
    ~AudioLoadMonitor() override;

    // Audio thread ----------------------------------------------------------------
    void cycleBegin() noexcept;
    void cycleEnd (int frames, double sampleRate) noexcept;
    /** The device (re)started: the next cycles warm up. */
    void deviceStarted() noexcept { restartPending.store (true); }

    // Message thread ----------------------------------------------------------------
    /** While an offline export renders: it has no cycle length to measure
        against, and the idle device's dropouts mean nothing. */
    void setSuspended (bool shouldSuspend);
    /** Smoothed load for the bar: 0 = idle, 1 = the whole cycle is used. */
    double load() const { return shownLoad; }
    bool isShowingDropout() const { return showingDropout; }
    double averageLoad() const { return average; }
    double peakLoad() const { return peak; }
    /** CPU time of the whole process over the last second, as a share of all cores. */
    double processCPU() const { return cpu; }
    int dropoutCount() const { return dropouts; }
    std::optional<juce::Time> lastDropoutTime() const { return lastDropout; }
    /** The test offset in percent (0 when off). */
    int testOffsetPercent() const { return juce::roundToInt (testLoadOffset * 100.0); }

    /** Called (on the message thread) when load or isShowingDropout changes. */
    std::function<void()> onChange;

private:
    juce::AudioDeviceManager& deviceManager;
    double ticksPerSecond = 1.0;
    double testLoadOffset = 0.0;

    // Audio thread only.
    juce::int64 cycleStart = 0, lastCycleEnd = 0;
    int warmupCycles = 0;
    double lastBudgetTicks = 0.0;

    // Written by the audio thread.
    std::atomic<bool> restartPending { true };
    std::atomic<juce::int64> restartTime { 0 };
    std::atomic<juce::uint64> cycles { 0 }, busyTicks { 0 }, budgetTicks { 0 }, overruns { 0 };
    std::atomic<double> windowPeak { 0.0 };

    // Message thread.
    int tickCount = 0;
    juce::uint64 previousCycles = 0, previousBusy = 0, previousBudget = 0, previousOverruns = 0;
    juce::uint64 secondBusy = 0, secondBudget = 0;
    double secondPeak = 0.0;
    int previousXRuns = -1;
    bool suspended = false;
    juce::AudioIODevice* previousDevice = nullptr;
    std::optional<juce::int64> previousCPUTime;   // 100 ns units
    juce::int64 previousCPUSample = 0;           // high-resolution ticks
    double shownLoad = 0.0, average = 0.0, peak = 0.0, cpu = 0.0;
    bool showingDropout = false;
    int dropouts = 0;
    std::optional<juce::Time> lastDropout;
    juce::uint32 hideDropoutAt = 0;

    void timerCallback() override;
    void checkDeviceXRuns();
    void updateProcessCPU();
    void noteDropout();

    JUCE_DECLARE_NON_COPYABLE (AudioLoadMonitor)
};
} // namespace mydaw
