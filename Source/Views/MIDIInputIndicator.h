// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Status bar item (MIDIInputIndicator.swift): the MIDI inputs being received,
// each with a light that shows while MIDI arrives from it
// ("MIDI: ● Keyboard ● Interface"), or "MIDI not connected". A click shows or
// hides the MIDI monitor.

#pragma once

#include "../Audio/MIDIInputService.h"
#include "../Models/Localization.h"
#include "Theme.h"

namespace mydaw
{
class MIDIInputIndicator : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit MIDIInputIndicator (MIDIInputService& s) : service (s) { setTooltip (tr ("Click to show the MIDI monitor")); }

    std::function<void()> onClick;

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (onClick && ! e.mods.isPopupMenu() && getLocalBounds().contains (e.getPosition()))
            onClick();
    }

    int preferredWidth() const
    {
        const auto f = Theme::font (10.0f, true);
        auto width = [&f] (const juce::String& text) { return (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, text)); };
        if (service.devices().empty())
            return width (tr ("MIDI not connected"));
        int total = width ("MIDI:");
        for (const auto& d : service.devices())
            total += 6 + 7 + 4 + std::min (maximumNameWidth, width (d.name));
        return total;
    }

    void paint (juce::Graphics& g) override
    {
        using namespace Theme;
        const auto f = font (10.0f, true);
        g.setFont (f);
        auto r = getLocalBounds().toFloat();
        if (service.devices().empty())
        {
            g.setColour (white (0.5));
            g.drawText (tr ("MIDI not connected"), r, juce::Justification::centredLeft, true);
            return;
        }
        g.setColour (white (0.85));
        const float labelWidth = std::ceil (juce::GlyphArrangement::getStringWidth (f, "MIDI:"));
        g.drawText ("MIDI:", r.removeFromLeft (labelWidth), juce::Justification::centredLeft, false);
        for (const auto& d : service.devices())
        {
            r.removeFromLeft (6.0f);
            const auto light = r.removeFromLeft (7.0f);
            g.setColour (d.receiving ? green : white (0.18));
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (light.getCentre()));
            r.removeFromLeft (4.0f);
            const float nameWidth = std::min ((float) maximumNameWidth, std::ceil (juce::GlyphArrangement::getStringWidth (f, d.name)));
            g.setColour (white (0.85));
            g.drawText (d.name, r.removeFromLeft (nameWidth), juce::Justification::centredLeft, true);
        }
    }

private:
    static constexpr int maximumNameWidth = 160;
    MIDIInputService& service;
};
} // namespace mydaw
