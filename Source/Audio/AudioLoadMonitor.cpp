// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "AudioLoadMonitor.h"

#ifndef NOMINMAX
 #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
 #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace mydaw
{
namespace
{
/** Cycles after a (re)start that are neither measured nor counted as dropouts:
    the first renders after a start are often slow without being heard yet. */
constexpr int warmupCycleCount = 16;

/** CPU time (user + kernel) of this process, in 100 ns units. */
std::optional<juce::int64> processCPUTime()
{
    FILETIME creation, exit, kernel, user;
    if (! GetProcessTimes (GetCurrentProcess(), &creation, &exit, &kernel, &user))
        return std::nullopt;
    auto value = [] (const FILETIME& t) { return ((juce::int64) t.dwHighDateTime << 32) | t.dwLowDateTime; };
    return value (kernel) + value (user);
}
} // namespace

AudioLoadMonitor::AudioLoadMonitor (juce::AudioDeviceManager& manager) : deviceManager (manager)
{
    ticksPerSecond = (double) juce::Time::getHighResolutionTicksPerSecond();
    testLoadOffset = std::max (0, juce::SystemStats::getEnvironmentVariable ("MYDAW_LOAD_TEST_OFFSET", "0").getIntValue()) / 100.0;
    startTimerHz (10);
}

AudioLoadMonitor::~AudioLoadMonitor()
{
    stopTimer();
}

// Audio thread -------------------------------------------------------------------

void AudioLoadMonitor::cycleBegin() noexcept
{
    const auto now = juce::Time::getHighResolutionTicks();
    const double idleSeconds = (double) (now - lastCycleEnd) / ticksPerSecond;
    // The device stopped and started again, or sat idle.
    if (restartPending.exchange (false) || lastCycleEnd == 0 || idleSeconds > 0.25)
    {
        warmupCycles = warmupCycleCount;
        restartTime.store (now);
    }
    else if (warmupCycles == 0 && lastBudgetTicks > 0.0
             && (double) (now - cycleStart) > 2.0 * lastBudgetTicks + 0.005 * ticksPerSecond)
    {
        // The callback came more than a cycle late: cycles were skipped.
        overruns.fetch_add (1, std::memory_order_relaxed);
    }
    cycleStart = now;
}

void AudioLoadMonitor::cycleEnd (int frames, double sampleRate) noexcept
{
    const auto now = juce::Time::getHighResolutionTicks();
    lastCycleEnd = now;
    if (cycleStart == 0 || sampleRate <= 0.0)
        return;
    const double budget = (double) frames / sampleRate * ticksPerSecond;
    lastBudgetTicks = budget;
    if (warmupCycles > 0)
    {
        --warmupCycles;
        return;
    }
    if (budget <= 0.0)
        return;
    const double busy = (double) (now - cycleStart) + testLoadOffset * budget;
    const double cycleLoad = busy / budget;
    // Rendering the cycle took longer than the cycle lasts.
    if (cycleLoad > 1.0)
        overruns.fetch_add (1, std::memory_order_relaxed);
    if (cycleLoad > windowPeak.load (std::memory_order_relaxed))
        windowPeak.store (cycleLoad, std::memory_order_relaxed);
    busyTicks.fetch_add ((juce::uint64) busy, std::memory_order_relaxed);
    budgetTicks.fetch_add ((juce::uint64) budget, std::memory_order_relaxed);
    cycles.fetch_add (1, std::memory_order_relaxed);
}

// Message thread -----------------------------------------------------------------

void AudioLoadMonitor::timerCallback()
{
    ++tickCount;
    const double previousShown = shownLoad;
    const bool previousShowing = showingDropout;

    if (tickCount % 10 == 0)
        updateProcessCPU();
    checkDeviceXRuns();

    const auto c = cycles.load();
    const auto busy = busyTicks.load();
    const auto budget = budgetTicks.load();
    const auto o = overruns.load();
    const double window = windowPeak.exchange (0.0);

    if (o != previousOverruns)
    {
        previousOverruns = o;
        noteDropout();
    }

    // No cycles: the device is stopped (or still warming up).
    const double target = c == previousCycles ? 0.0 : window;
    secondBusy += busy - previousBusy;
    secondBudget += budget - previousBudget;
    secondPeak = std::max (secondPeak, target);
    previousCycles = c;
    previousBusy = busy;
    previousBudget = budget;

    if (tickCount % 10 == 0)
    {
        average = secondBudget == 0 ? 0.0 : (double) secondBusy / (double) secondBudget;
        peak = secondPeak;
        secondBusy = secondBudget = 0;
        secondPeak = 0.0;
    }

    // Rises at once, falls back gradually.
    double shown = target >= shownLoad ? target : shownLoad * 0.75 + target * 0.25;
    shownLoad = std::round (shown * 200.0) / 200.0;

    if (showingDropout && juce::Time::getMillisecondCounter() >= hideDropoutAt)
        showingDropout = false;

    if ((shownLoad != previousShown || showingDropout != previousShowing) && onChange)
        onChange();
}

void AudioLoadMonitor::setSuspended (bool shouldSuspend)
{
    suspended = shouldSuspend;
    previousXRuns = -1;
}

void AudioLoadMonitor::checkDeviceXRuns()
{
    if (suspended)
        return;
    auto* device = deviceManager.getCurrentAudioDevice();
    if (device != previousDevice)
    {
        previousDevice = device;
        previousXRuns = -1;
    }
    if (device == nullptr || ! device->isPlaying())
    {
        previousXRuns = -1;
        return;
    }
    const int xruns = device->getXRunCount();
    if (xruns < 0)
        return;
    // Starting or reconfiguring the device can report an xrun.
    const auto since = restartTime.load();
    const bool settled = since != 0 && (double) (juce::Time::getHighResolutionTicks() - since) / ticksPerSecond > 1.0;
    if (previousXRuns >= 0 && xruns > previousXRuns && settled)
        noteDropout();
    previousXRuns = xruns;
}

void AudioLoadMonitor::updateProcessCPU()
{
    const auto time = processCPUTime();
    const auto now = juce::Time::getHighResolutionTicks();
    if (! time.has_value())
        return;
    if (previousCPUTime.has_value())
    {
        const double elapsed = (double) (now - previousCPUSample) / ticksPerSecond;
        const double cores = (double) std::max (1, juce::SystemStats::getNumCpus());
        if (elapsed > 0.0)
            cpu = std::max (0.0, (double) (*time - *previousCPUTime) / 1.0e7 / elapsed / cores);
    }
    previousCPUTime = time;
    previousCPUSample = now;
}

void AudioLoadMonitor::noteDropout()
{
    const auto now = juce::Time::getCurrentTime();
    // The same dropout often arrives from more than one source.
    if (! (lastDropout.has_value() && (now - *lastDropout).inSeconds() < 0.3))
        ++dropouts;
    lastDropout = now;
    showingDropout = true;
    hideDropoutAt = juce::Time::getMillisecondCounter() + (juce::uint32) (dropoutDisplaySeconds * 1000.0);
}
} // namespace mydaw
