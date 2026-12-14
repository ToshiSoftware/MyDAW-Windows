// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// About MyDAW: version, copyright, the AGPLv3 notice with the link to the
// source code, the license and third-party notices (embedded in the exe),
// and the ASIO Compatible logo with the trademark lines.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class AboutDialog : public juce::Component
{
public:
    AboutDialog();

    void paint (juce::Graphics&) override;
    void resized() override;

    static void show (juce::Component* parent);

    /** Opens a window showing text (the license or the notices). */
    static void showText (juce::Component* parent, const juce::String& title, const juce::String& text);

private:
    juce::Image icon, asioLogo;
    juce::HyperlinkButton sourceLink;
    juce::TextButton licenseButton, noticesButton, closeButton;
    juce::Rectangle<int> iconBounds, logoBounds, textBounds;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AboutDialog)
};
} // namespace mydaw
