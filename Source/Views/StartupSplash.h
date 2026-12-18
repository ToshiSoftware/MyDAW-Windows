// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The small window shown the moment MyDAW starts, until the main window is up
// (Windows only). Opening the audio device can take many seconds with some
// ASIO drivers, and without it nothing would answer the double-click.
// It looks like the Mac version's startup dialog and uses its first line,
// "Starting MyDAW...".

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class StartupSplash : public juce::Component
{
public:
    /** Puts the window on the desktop and paints it at once, before the caller
        goes on with work that keeps the message thread busy. */
    StartupSplash();
    ~StartupSplash() override;

    void paint (juce::Graphics&) override;

private:
    juce::Image icon;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (StartupSplash)
};
} // namespace mydaw
