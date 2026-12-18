// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "StartupSplash.h"
#include "../Models/Localization.h"
#include "../Models/Resources.h"
#include "../AppInfo.h"

namespace mydaw
{
StartupSplash::StartupSplash()
{
    icon = Resources::getImage ("AppIcon.png");

    setOpaque (true);
    centreWithSize (420, 132);
    addToDesktop (juce::ComponentPeer::windowAppearsOnTaskbar);
    auto* peer = getPeer();
    // The caller blocks the message thread next, so this window must paint at
    // once. Direct2D only draws on its next vertical blank; the software
    // renderer can paint right away (performAnyPendingRepaintsNow).
    if (peer != nullptr)
    {
        const auto software = peer->getAvailableRenderingEngines().indexOf ("Software Renderer");
        if (software >= 0)
            peer->setCurrentRenderingEngine (software);
        if (icon.isValid())
            peer->setIcon (icon);
    }
    setVisible (true);
    toFront (true);
    if (peer != nullptr)
        peer->performAnyPendingRepaintsNow();
    juce::MouseCursor::showWaitCursor();
}

StartupSplash::~StartupSplash()
{
    juce::MouseCursor::hideWaitCursor();
}

void StartupSplash::paint (juce::Graphics& g)
{
    // The Mac's startup dialog: black, with a light rounded border.
    g.fillAll (juce::Colours::black);
    g.setColour (juce::Colours::white.withAlpha (0.45f));
    g.drawRect (getLocalBounds(), 1);

    auto area = getLocalBounds().reduced (24);
    if (icon.isValid())
    {
        const auto iconArea = area.removeFromLeft (84).withSizeKeepingCentre (84, 84);
        g.setOpacity (1.0f);
        g.drawImage (icon, iconArea.toFloat(), juce::RectanglePlacement::centred);
        area.removeFromLeft (20);
    }

    auto title = area.removeFromTop (area.getHeight() / 2);
    g.setColour (juce::Colours::white);
    g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
    g.drawText (juce::String ("MyDAW ") + AppInfo::version,
                title, juce::Justification::bottomLeft, true);

    area.removeFromTop (6);
    g.setColour (juce::Colours::white.withAlpha (0.7f));
    g.setFont (juce::FontOptions (15.0f));
    g.drawText (tr ("Starting MyDAW..."), area, juce::Justification::topLeft, true);
}
} // namespace mydaw
