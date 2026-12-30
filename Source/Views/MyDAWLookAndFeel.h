// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// What the whole application draws alike: in every dialog the button that
// Return presses is blue, as on the Mac.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class MyDAWLookAndFeel final : public juce::LookAndFeel_V4, private juce::FocusChangeListener
{
public:
    /** Makes itself the default one, until it is deleted. */
    MyDAWLookAndFeel();
    ~MyDAWLookAndFeel() override;

    /** Whether Return presses the button in its dialog: the one with the focus,
        or without one the button that has Return as its shortcut. */
    static bool isPressedByReturn (const juce::Button& button);

    void drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& background, bool isHighlighted, bool isDown) override;
    /** With three buttons JUCE leaves the first one without Return. */
    juce::AlertWindow* createAlertWindow (const juce::String& title, const juce::String& message, const juce::String& button1,
                                          const juce::String& button2, const juce::String& button3, juce::MessageBoxIconType icon,
                                          int numButtons, juce::Component* associatedComponent) override;

private:
    void globalFocusChanged (juce::Component* focused) override;
};
} // namespace mydaw
