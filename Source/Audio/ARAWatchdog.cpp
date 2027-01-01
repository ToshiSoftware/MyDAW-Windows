// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ARAWatchdog.h"
#include "ARAHost.h"
#include "../Models/AppSettings.h"
#include "../Models/Localization.h"
#include "../Platform/ProcessUtils.h"

#include <thread>

namespace mydaw
{
namespace
{
// Without the message thread.

std::wstring wide (const juce::String& text) { return text.toWideCharPointer(); }

ARAWatchdog::Answer askUser (const juce::String& plugin, const std::function<bool()>& isOver)
{
    switch (ProcessUtils::askAside (wide (trFormat ("MyDAW is waiting for %@, which does not respond.", { plugin })),
                                    wide (tr ("You can wait, or restart MyDAW with ARA turned off. After a restart, MyDAW offers the project as it was last autosaved or saved. Changes made since then are lost. ARA can be turned on again in the settings.")),
                                    wide (tr ("Wait")), wide (tr ("Restart with ARA Off")), isOver))
    {
        case 1: return ARAWatchdog::Answer::wait;
        case 2: return ARAWatchdog::Answer::restart;
        default: return ARAWatchdog::Answer::none;
    }
}

void restartWithoutARA()
{
    AppSettings::get().properties().setValue (AppSettings::usesARAPluginsKey, false);
    AppSettings::get().saveNow();
    // The new MyDAW waits until this process is gone, and takes that for an
    // abnormal end: it then offers the autosave.
    const auto command = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getFullPathName().quoted()
                       + " --wait-for-pid " + juce::String ((juce::int64) ProcessUtils::currentProcessId()) + " --after-hang";
    if (ProcessUtils::startProcess (wide (command)))
        ProcessUtils::exitNow();
}
} // namespace

ARAWatchdog& ARAWatchdog::instance()
{
    static auto* watchdog = new ARAWatchdog;   // never destroyed: its thread may still look at it
    return *watchdog;
}

ARAWatchdog::ARAWatchdog() : ask (askUser), restart (restartWithoutARA) {}

void ARAWatchdog::start (const juce::String& pluginName)
{
    ++beats;
    {
        const juce::ScopedLock guard (lock);
        plugin = pluginName;
    }
    if (isTimerRunning())
        return;
    startTimer (500);
    const int watched = ++generation;
    try
    {
        std::thread ([this, watched] { watch (watched); }).detach();
    }
    catch (const std::exception&)   // no thread left: unwatched then
    {
        stop();
    }
}

void ARAWatchdog::stop()
{
    if (! isTimerRunning())
        return;
    stopTimer();
    ++generation;
}

void ARAWatchdog::during (const juce::String& pluginName, const std::function<void()>& call)
{
    const bool wasWatching = isTimerRunning();
    const auto before = plugin;   // written on this thread only
    const juce::ScopeGuard whenDone { [&]
    {
        if (wasWatching)
            start (before);
        else
            stop();
    } };
    start (pluginName);
    call();
}

void ARAWatchdog::watch (int watched)
{
    auto lastBeat = beats.load();
    auto lastLook = juce::Time::getMillisecondCounterHiRes();
    double away = 0.0;
    /** After "Wait": asked again only after this much longer. */
    double allowed = patience;
    while (generation == watched)
    {
        juce::Thread::sleep (250);
        const auto time = juce::Time::getMillisecondCounterHiRes();
        // Time the PC sleeps does not count.
        away += std::min (1.0, (time - lastLook) * 0.001);
        lastLook = time;
        if (const auto beat = beats.load(); beat != lastBeat)
        {
            lastBeat = beat;
            away = 0.0;
            allowed = patience;
            continue;
        }
        // MyDAW's own long work is not the plug-in's doing.
        if (away <= allowed || ! (ara::isInCall() || editorIsOpen))
            continue;
        juce::String name;
        {
            const juce::ScopedLock guard (lock);
            name = plugin;
        }
        if (ask (name, [&] { return beats != lastBeat; }) == Answer::restart)
            return restart();
        allowed = away + patience * 3.0;
    }
}
} // namespace mydaw
