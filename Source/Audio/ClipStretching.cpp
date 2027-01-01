// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ClipStretching.h"
#include "../Models/Localization.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

#if JUCE_WINDOWS
// As JUCE's own file chooser does: the message loop goes on without
// JUCE_MODAL_LOOPS_PERMITTED, which would also change the plug-ins' menus.
namespace juce::detail { bool dispatchNextMessageOnSystemQueue (bool returnIfNoPendingMessages); }
#endif

namespace mydaw::ClipStretcher
{
namespace
{
bool running = false;   // message thread only

class Work
{
public:
    explicit Work (const std::vector<StretchJob>& jobsToDo) : jobs (jobsToDo)
    {
        for (const auto& job : jobs)
            totalSeconds += job.duration;
        // Some cores are left for the rest of the computer.
        const auto count = std::min ((size_t) juce::jlimit (1, 6, juce::SystemStats::getNumCpus() - 2), jobs.size());
        threads.reserve (count);
        active = count;
        for (size_t i = 0; i < count; ++i)
        {
            try
            {
                threads.emplace_back ([this] { work(); });
            }
            catch (const std::exception& e)
            {
                // Windows has no thread left: the ones that run do the work.
                const std::lock_guard<std::mutex> guard (lock);
                active -= count - i;
                if (i == 0)
                {
                    failed = true;
                    error = e.what();
                }
                break;
            }
        }
    }

    ~Work()
    {
        *cancelled = true;   // when an exception ends the wait early
        for (auto& thread : threads)
            thread.join();
    }

    /** Whether everything was done (or given up) within the time. */
    bool wait (int milliseconds)
    {
        std::unique_lock<std::mutex> guard (lock);
        return finished.wait_for (guard, std::chrono::milliseconds (milliseconds), [this] { return active == 0; });
    }

    /** Set to stop. Shared: the progress window's callback can come when this is gone. */
    const std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>> (false);

    double progress()
    {
        const std::lock_guard<std::mutex> guard (lock);
        return totalSeconds > 0.0 ? std::min (1.0, doneSeconds / totalSeconds) : 1.0;
    }

    Outcome outcome()
    {
        const std::lock_guard<std::mutex> guard (lock);
        Outcome o;
        o.ok = ! failed && madeCount == jobs.size();
        o.cancelled = *cancelled && ! failed;
        o.error = error;
        return o;
    }

private:
    const std::vector<StretchJob>& jobs;
    std::vector<std::thread> threads;
    std::atomic<size_t> next { 0 };
    std::atomic<bool> stopped { false };
    std::mutex lock;
    std::condition_variable finished;
    size_t active = 0, madeCount = 0;
    double totalSeconds = 0.0, doneSeconds = 0.0;
    bool failed = false;
    juce::String error;

    void work()
    {
        while (! *cancelled && ! stopped)
        {
            const auto index = next++;
            if (index >= jobs.size())
                break;
            // An exception that leaves a thread would end MyDAW.
            auto result = juce::Result::ok();
            try
            {
                result = renderStretched (jobs[index], [this] (double seconds)
                {
                    const std::lock_guard<std::mutex> guard (lock);
                    doneSeconds += seconds;
                    return ! *cancelled && ! stopped;
                });
            }
            catch (...)
            {
                result = juce::Result::fail (jobs[index].destinations.empty() ? juce::String() : jobs[index].destinations.front().getFullPathName());
            }
            const std::lock_guard<std::mutex> guard (lock);
            if (result.wasOk())
                ++madeCount;
            else if (! *cancelled && ! stopped)
            {
                failed = true;
                error = tr (result.getErrorMessage());   // a file name stays as it is
                stopped = true;
            }
        }
        const std::lock_guard<std::mutex> guard (lock);
        --active;
        finished.notify_all();
    }
};

class ProgressWindow final : public juce::AlertWindow, private juce::Timer
{
public:
    explicit ProgressWindow (std::function<double()> progressToShow)
        : juce::AlertWindow (tr ("Convert Recordings"), tr ("Converting recordings…"), juce::MessageBoxIconType::NoIcon),
          progress (std::move (progressToShow))
    {
        addProgressBarComponent (fraction);
        addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        getButton (0)->setWantsKeyboardFocus (false);   // a Return meant for the dialog before must not cancel
        setWantsKeyboardFocus (true);
        startTimerHz (20);
    }

private:
    std::function<double()> progress;
    double fraction = 0.0;

    void timerCallback() override { fraction = progress(); }
};

/** Lets windows and timers go on for a moment. False when MyDAW is quitting. */
bool dispatchMessages()
{
   #if JUCE_WINDOWS
    for (int i = 0; i < 100 && juce::detail::dispatchNextMessageOnSystemQueue (true); ++i) {}
    return ! juce::MessageManager::getInstance()->hasStopMessageBeenSent();
   #elif JUCE_MODAL_LOOPS_PERMITTED
    return juce::MessageManager::getInstance()->runDispatchLoopUntil (5);
   #else
    return true;
   #endif
}

/** Waits until isDone, which takes up to the milliseconds it is given, with a
    progress window when it takes longer than a moment. */
void waitFor (const std::function<double()>& progress, const std::shared_ptr<std::atomic<bool>>& cancelled,
              const std::function<bool (int milliseconds)>& isDone)
{
    if (isDone (500))
        return;
    auto window = std::make_unique<ProgressWindow> (progress);
    window->enterModalState (true, juce::ModalCallbackFunction::create ([cancelled] (int) { *cancelled = true; }), false);
    while (! isDone (15))
        if (! dispatchMessages())
            *cancelled = true;
    // Read first: closing the window sets it as cancelled.
    const bool wasCancelled = *cancelled;
    window->exitModalState (0);
    window.reset();
    *cancelled = wasCancelled;
}

struct Cancelled : std::exception {};

/** One wait of the ARA plug-ins' work. */
void waitForPlugin (const std::function<double()>& progress, const std::function<bool()>& isDone)
{
    const auto cancelled = std::make_shared<std::atomic<bool>> (false);
    waitFor (progress, cancelled, [&] (int milliseconds)
    {
        const auto end = juce::Time::getMillisecondCounterHiRes() + milliseconds;
        while (! *cancelled && ! isDone())
        {
            if (juce::Time::getMillisecondCounterHiRes() >= end)
                return false;
            juce::Thread::sleep (2);
        }
        return true;
    });
    if (*cancelled)
        throw Cancelled();
}
} // namespace

bool isRunning() { return running; }

Outcome run (const std::vector<StretchJob>& jobs, const std::vector<ARARenderJob>& ara)
{
    if (jobs.empty() && ara.empty())
        return {};
    // Not from within the wait for another edit: that one goes on, and this
    // edit is taken back as if cancelled.
    if (running)
        return { false, true, {} };
    const juce::ScopedValueSetter<bool> isBusy (running, true, false);
    Outcome outcome;
    try
    {
        ARAClipHost::render (ara, waitForPlugin);
        if (jobs.empty())
            return outcome;
        Work work (jobs);
        waitFor ([&] { return work.progress(); }, work.cancelled, [&] (int milliseconds) { return work.wait (milliseconds); });
        outcome = work.outcome();
    }
    catch (const Cancelled&)
    {
        outcome = { false, true, {} };
    }
    catch (const ARAError& e)
    {
        outcome = { false, false, e.message };
    }
    catch (const std::exception& e)
    {
        outcome = { false, false, e.what() };
    }
    return outcome;
}

void whenIdle (std::function<void()> action)
{
    if (running)
        juce::Timer::callAfterDelay (50, [action = std::move (action)] { whenIdle (action); });
    else
        action();
}
} // namespace mydaw::ClipStretcher
