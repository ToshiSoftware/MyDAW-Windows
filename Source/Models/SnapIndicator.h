// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Makes the snap buttons blink while the mouse does something the grid has a
// say in: from there until the button is let go (SnapIndicator.swift). The
// places that snap report it, so what ignores the grid (snap off, a clip kept
// at its time with Shift) does not blink.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace mydaw
{
class SnapIndicator : public juce::ChangeBroadcaster,
                      private juce::Timer
{
public:
    static SnapIndicator& instance();

    /** Something was just put on the grid. Without the mouse (a menu, a key,
        external control) nothing blinks. */
    void noteSnap();
    /** The buttons are shown dimmed. */
    bool isDimmed() const { return dimmed; }

    std::function<bool()> isMousePressed;

private:
    SnapIndicator();
    bool dimmed = false;
    double changedAt = 0.0;
    void dim (bool isDimmed);
    void timerCallback() override;
};

/** The blinking of a snap button. */
class SnapBlink : private juce::ChangeListener
{
public:
    SnapBlink (juce::Component& snapButton, std::function<bool()> isSnapOn) : button (snapButton), isOn (std::move (isSnapOn))
    {
        SnapIndicator::instance().addChangeListener (this);
    }
    ~SnapBlink() override { SnapIndicator::instance().removeChangeListener (this); }

private:
    juce::Component& button;
    std::function<bool()> isOn;
    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        button.setAlpha (SnapIndicator::instance().isDimmed() && isOn() ? 0.25f : 1.0f);
    }
};
} // namespace mydaw
