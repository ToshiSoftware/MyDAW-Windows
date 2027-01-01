// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Notices when the message thread does not come back from an ARA plug-in,
// which nothing in MyDAW could then tell the user, and offers to wait or to
// start again without ARA (ARAWatchdog.swift). The project is brought back as
// after any abnormal end.

#pragma once

#include <juce_events/juce_events.h>

#include <atomic>
#include <functional>

namespace mydaw
{
class ARAWatchdog : private juce::Timer
{
public:
    static ARAWatchdog& instance();

    enum class Answer { none, wait, restart };

    /** Seconds the message thread may be away. */
    double patience = 10.0;
    /** Shows the question until it is answered or isOver(), on the watching thread. */
    std::function<Answer (const juce::String& plugin, const std::function<bool()>& isOver)> ask;
    std::function<void()> restart;

    void start (const juce::String& pluginName);
    void stop();
    /** Watches one call to a plug-in, beside one that is watched all the time. */
    void during (const juce::String& pluginName, const std::function<void()>& call);
    /** Its window's own event handling can hang as well. */
    void noteEditor (bool isOpen) { editorIsOpen = isOpen; }

private:
    ARAWatchdog();

    std::atomic<unsigned> beats { 0 };
    std::atomic<int> generation { 0 };   // odd while watching
    std::atomic<bool> editorIsOpen { false };
    juce::CriticalSection lock;
    juce::String plugin;

    void timerCallback() override { ++beats; }
    void watch (int watched);
};
} // namespace mydaw
