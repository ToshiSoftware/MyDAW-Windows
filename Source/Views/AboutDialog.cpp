// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "AboutDialog.h"
#include "Theme.h"
#include "../AppInfo.h"
#include "../Models/Localization.h"
#include "../Models/Resources.h"

namespace mydaw
{
namespace
{
constexpr int width = 520;
constexpr int margin = 24;
constexpr int trademarksTop = margin + 206;
constexpr int logoWidth = 180;      // the logo's small print must stay readable
constexpr int logoHeight = 90;
const juce::Colour background (0xff2a2a2d);

class TextViewer : public juce::Component
{
public:
    explicit TextViewer (const juce::String& text)
    {
        editor.setMultiLine (true);
        editor.setReadOnly (true);
        editor.setScrollbarsShown (true);
        editor.setCaretVisible (false);
        editor.setFont (Theme::monoFont (12.5f));
        editor.setText (text, false);
        addAndMakeVisible (editor);
        setSize (760, 640);
    }

    void resized() override { editor.setBounds (getLocalBounds().reduced (8)); }

private:
    juce::TextEditor editor;
};
} // namespace

AboutDialog::AboutDialog()
{
    icon = Resources::getImage ("AppIcon.png");
    asioLogo = Resources::getImage ("ASIO-compatible-logo-Steinberg-TM-BW.png");

    sourceLink.setButtonText (AppInfo::sourceUrl);
    sourceLink.setURL (juce::URL (AppInfo::sourceUrl));
    sourceLink.setFont (Theme::font (13.0f), false, juce::Justification::centredLeft);
    sourceLink.setColour (juce::HyperlinkButton::textColourId, juce::Colour (0xffff9f0a));
    addAndMakeVisible (sourceLink);

    licenseButton.setButtonText (tr ("License"));
    licenseButton.onClick = [this] { showText (this, tr ("License"), Resources::getText ("LICENSE")); };
    addAndMakeVisible (licenseButton);

    noticesButton.setButtonText (tr ("Third-Party Notices"));
    noticesButton.onClick = [this] { showText (this, tr ("Third-Party Notices"), Resources::getText ("THIRD_PARTY_NOTICES.md")); };
    addAndMakeVisible (noticesButton);

    closeButton.setButtonText (tr ("Close"));
    closeButton.addShortcut (juce::KeyPress (juce::KeyPress::returnKey));
    closeButton.onClick = [this]
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);
    };
    addAndMakeVisible (closeButton);

    setSize (width, trademarksTop + (asioLogo.isValid() ? logoHeight : 40) + 24 + 28 + margin);
}

void AboutDialog::resized()
{
    iconBounds = { margin, margin, 96, 96 };
    textBounds = { margin + 96 + 20, margin, width - margin * 2 - 116, 200 };

    // Below the texts: source link, ASIO, then buttons.
    sourceLink.setBounds (textBounds.getX(), margin + 166, textBounds.getWidth(), 22);

    logoBounds = asioLogo.isValid() ? juce::Rectangle<int> (margin, trademarksTop, logoWidth, logoHeight)
                                    : juce::Rectangle<int>();

    const auto y = getHeight() - margin - 28;
    closeButton.setBounds (getWidth() - margin - 96, y, 96, 28);
    noticesButton.setBounds (margin + 120 + 8, y, 180, 28);
    licenseButton.setBounds (margin, y, 120, 28);
}

void AboutDialog::paint (juce::Graphics& g)
{
    g.fillAll (background);

    if (icon.isValid())
        g.drawImage (icon, iconBounds.toFloat(), juce::RectanglePlacement::centred);

    auto area = textBounds;
    g.setColour (juce::Colours::white);
    g.setFont (Theme::font (22.0f, true));
    g.drawText (tr ("MyDAW for Windows"), area.removeFromTop (30), juce::Justification::centredLeft);

    g.setColour (juce::Colours::white.withAlpha (0.75f));
    g.setFont (Theme::font (13.0f));
    g.drawText (trFormat ("Version %@", { AppInfo::version }), area.removeFromTop (20), juce::Justification::centredLeft);
    g.drawText (AppInfo::copyright, area.removeFromTop (20), juce::Justification::centredLeft);
    area.removeFromTop (8);

    g.setFont (Theme::font (12.0f));
    g.setColour (juce::Colours::white.withAlpha (0.6f));
    g.drawFittedText (tr ("This program is free software: you can redistribute it and/or modify it under the terms of the GNU Affero General Public License, version 3.")
                          + "\n" + tr ("This program comes with ABSOLUTELY NO WARRANTY."),
                      area.removeFromTop (78), juce::Justification::topLeft, 6, 1.0f);
    g.drawText (tr ("Source code:"), textBounds.getX(), sourceLink.getY() - 16, textBounds.getWidth(), 16, juce::Justification::centredLeft);

    // Trademarks
    auto tmArea = juce::Rectangle<int> (margin, trademarksTop + 8, width - margin * 2, 60);
    if (! logoBounds.isEmpty())
    {
        // The black and white logo on its white ground, as the guidelines allow.
        g.setColour (juce::Colours::white);
        g.fillRoundedRectangle (logoBounds.toFloat(), 4.0f);
        g.drawImage (asioLogo, logoBounds.reduced (4).toFloat(), juce::RectanglePlacement::centred);
        tmArea = tmArea.withTrimmedLeft (logoBounds.getWidth() + 14);
    }
    g.setColour (juce::Colours::white.withAlpha (0.5f));
    g.setFont (Theme::font (11.5f));
    juce::String trademarks;
    if (asioLogo.isValid())
        trademarks << "ASIO is a registered trademark of Steinberg Media Technologies GmbH.\n";
    trademarks << "VST is a registered trademark of Steinberg Media Technologies GmbH.";
    g.drawFittedText (trademarks, tmArea, juce::Justification::topLeft, 5, 1.0f);
}

void AboutDialog::show (juce::Component* parent)
{
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (new AboutDialog());
    options.dialogTitle = tr ("About MyDAW");
    options.dialogBackgroundColour = background;
    options.componentToCentreAround = parent;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.escapeKeyTriggersCloseButton = true;
    options.launchAsync();
}

void AboutDialog::showText (juce::Component* parent, const juce::String& title, const juce::String& text)
{
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (new TextViewer (text));
    options.dialogTitle = title;
    options.dialogBackgroundColour = background;
    options.componentToCentreAround = parent;
    options.useNativeTitleBar = true;
    options.resizable = true;
    options.escapeKeyTriggersCloseButton = true;
    options.launchAsync();
}
} // namespace mydaw
