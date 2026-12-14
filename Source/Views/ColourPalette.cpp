// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ColourPalette.h"
#include "../Models/Localization.h"

#include <juce_gui_extra/juce_gui_extra.h>

namespace mydaw
{
using namespace Theme;

namespace
{
const ColorDocument presets[] = {
    { 0.20, 0.60, 1.00, 1.0 }, { 0.35, 0.80, 0.95, 1.0 }, { 0.25, 0.85, 0.60, 1.0 }, { 0.55, 0.85, 0.25, 1.0 },
    { 0.95, 0.85, 0.25, 1.0 }, { 1.00, 0.65, 0.15, 1.0 }, { 1.00, 0.45, 0.20, 1.0 }, { 0.90, 0.35, 0.45, 1.0 },
    { 0.95, 0.30, 0.70, 1.0 }, { 0.70, 0.45, 0.95, 1.0 }, { 0.45, 0.45, 0.95, 1.0 }, { 0.60, 0.40, 0.25, 1.0 },
    { 0.55, 0.65, 0.70, 1.0 }, { 0.80, 0.80, 0.80, 1.0 }, { 0.40, 0.70, 0.55, 1.0 }, { 0.85, 0.55, 0.55, 1.0 },
};

constexpr int swatchSize = 22, spacing = 6, padding = 10, columns = 4;

bool sameColour (const ColorDocument& a, const ColorDocument& b)
{
    // As the Mac version compares them: in 8-bit sRGB.
    return colour (a).withAlpha (1.0f) == colour (b).withAlpha (1.0f);
}

ColorDocument document (juce::Colour c)
{
    return { c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), 1.0 };
}

/** The system-style picker behind "Custom…". */
class CustomPicker : public juce::ColourSelector, private juce::ChangeListener
{
public:
    CustomPicker (ColorDocument current, std::function<void (ColorDocument)> pick)
        : juce::ColourSelector (juce::ColourSelector::showColourAtTop | juce::ColourSelector::showColourspace
                                | juce::ColourSelector::showSliders),
          onPick (std::move (pick))
    {
        setCurrentColour (Theme::colour (current).withAlpha (1.0f), juce::dontSendNotification);
        addChangeListener (this);
        setSize (260, 300);
    }

    ~CustomPicker() override { removeChangeListener (this); }

private:
    std::function<void (ColorDocument)> onPick;

    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        if (onPick)
            onPick (document (getCurrentColour()));
    }
};

class Palette : public juce::Component
{
public:
    Palette (ColorDocument c, std::function<void (ColorDocument)> pick) : current (c), onPick (std::move (pick))
    {
        customButton.setButtonText (tr ("Custom…"));
        customButton.onClick = [this]
        {
            const auto area = customButton.getScreenBounds();
            auto picker = std::make_unique<CustomPicker> (current, onPick);
            closeBox();
            juce::CallOutBox::launchAsynchronously (std::move (picker), area, nullptr);
        };
        addAndMakeVisible (customButton);
        const int gridWidth = columns * swatchSize + (columns - 1) * spacing;
        const int rows = (int) (std::size (presets) + columns - 1) / columns;
        setSize (gridWidth + padding * 2, rows * swatchSize + (rows - 1) * spacing + padding * 2 + 8 + 24);
    }

    void paint (juce::Graphics& g) override
    {
        for (int i = 0; i < (int) std::size (presets); ++i)
        {
            const auto r = swatchBounds (i).toFloat();
            g.setColour (colour (presets[i]));
            g.fillRoundedRectangle (r, 4.0f);
            if (sameColour (presets[i], current))
            {
                g.setColour (juce::Colours::white);
                g.drawRoundedRectangle (r.reduced (1.0f), 4.0f, 2.0f);
            }
        }
    }

    void resized() override
    {
        const int top = swatchBounds ((int) std::size (presets) - 1).getBottom() + 8;
        customButton.setBounds (padding, top, getWidth() - padding * 2, 24);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        for (int i = 0; i < (int) std::size (presets); ++i)
            if (swatchBounds (i).contains (e.getPosition()))
            {
                if (onPick)
                    onPick (presets[i]);
                closeBox();
                return;
            }
    }

private:
    ColorDocument current;
    std::function<void (ColorDocument)> onPick;
    juce::TextButton customButton;

    juce::Rectangle<int> swatchBounds (int index) const
    {
        return { padding + (index % columns) * (swatchSize + spacing), padding + (index / columns) * (swatchSize + spacing),
                 swatchSize, swatchSize };
    }

    void closeBox()
    {
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
    }
};
} // namespace

void ColourPalette::show (juce::Rectangle<int> screenArea, ColorDocument current, std::function<void (ColorDocument)> onPick)
{
    juce::CallOutBox::launchAsynchronously (std::make_unique<Palette> (current, std::move (onPick)), screenArea, nullptr);
}
} // namespace mydaw
