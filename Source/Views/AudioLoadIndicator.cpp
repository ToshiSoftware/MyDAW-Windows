// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "AudioLoadIndicator.h"
#include "../Models/Localization.h"
#include "Theme.h"

namespace mydaw
{
using namespace Theme;

namespace
{
constexpr float barWidth = 64.0f, spacing = 6.0f, percentWidth = 32.0f;
const juce::Colour textColour = white (0.85);

juce::Font labelFont() { return font (10.0f, true); }
juce::Font dropoutFont() { return font (10.0f, true); }
juce::Font testFont() { return font (9.0f, true); }
float widthOf (const juce::Font& f, const juce::String& s) { return juce::GlyphArrangement::getStringWidth (f, s); }
int percent (double value) { return juce::roundToInt (value * 100.0); }
} // namespace

AudioLoadIndicator::AudioLoadIndicator (AudioLoadMonitor& m) : monitor (m)
{
    if (monitor.testOffsetPercent() > 0)
        testLabel = "TEST +" + juce::String (monitor.testOffsetPercent()) + "%";
    monitor.onChange = [this] { refresh(); };
    refresh();
}

AudioLoadIndicator::~AudioLoadIndicator()
{
    monitor.onChange = nullptr;
}

void AudioLoadIndicator::refresh()
{
    if (monitor.load() == load && monitor.isShowingDropout() == showingDropout)
        return;
    load = monitor.load();
    showingDropout = monitor.isShowingDropout();
    repaint();
}

int AudioLoadIndicator::preferredWidth() const
{
    float width = widthOf (labelFont(), "CPU") + spacing + barWidth + spacing + percentWidth + spacing
                  + 7.0f + 3.0f + widthOf (dropoutFont(), tr ("Dropout"));
    if (testLabel.isNotEmpty())
        width += widthOf (testFont(), testLabel) + 6.0f + spacing;
    return (int) std::ceil (width);
}

void AudioLoadIndicator::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    float x = 0.0f;
    g.setColour (textColour);
    g.setFont (labelFont());
    g.drawText ("CPU", juce::Rectangle<float> (x, b.getY(), widthOf (labelFont(), "CPU") + 1.0f, b.getHeight()), juce::Justification::centredLeft, false);
    x += widthOf (labelFont(), "CPU") + spacing;

    if (testLabel.isNotEmpty())
    {
        const auto box = juce::Rectangle<float> (x, b.getCentreY() - 7.0f, widthOf (testFont(), testLabel) + 6.0f, 14.0f);
        g.setColour (yellow);
        g.fillRoundedRectangle (box, 2.0f);
        centredText (g, testLabel, box, juce::Colours::black, testFont());
        x += box.getWidth() + spacing;
    }

    const auto track = juce::Rectangle<float> (x, b.getCentreY() - 3.5f, barWidth, 7.0f);
    g.setColour (white (0.12));
    g.fillRoundedRectangle (track, 3.5f);
    const float fillWidth = barWidth * (float) std::min (1.0, load);
    if (fillWidth > 0.0f)
    {
        g.setColour (colourFor (load));
        g.fillRoundedRectangle (track.withWidth (fillWidth), std::min (3.5f, fillWidth / 2.0f));
    }
    x += barWidth + spacing;

    g.setColour (textColour);
    g.setFont (monoFont (10.0f, true));
    g.drawText (juce::String (percent (load)) + "%", juce::Rectangle<float> (x, b.getY(), percentWidth, b.getHeight()),
                juce::Justification::centredRight, false);
    x += percentWidth + spacing;

    if (showingDropout)
    {
        g.setColour (red);
        g.fillEllipse (x, b.getCentreY() - 3.5f, 7.0f, 7.0f);
        g.setFont (dropoutFont());
        g.drawText (tr ("Dropout"), juce::Rectangle<float> (x + 10.0f, b.getY(), b.getRight() - x - 10.0f, b.getHeight()),
                    juce::Justification::centredLeft, false);
    }
}

juce::String AudioLoadIndicator::getTooltip()
{
    juce::StringArray lines;
    lines.add (trFormat ("Audio processing load: %lld%% (peak %lld%%)",
                         { juce::String (percent (monitor.averageLoad())), juce::String (percent (monitor.peakLoad())) }));
    lines.add (trFormat ("MyDAW CPU usage (all cores): %lld%%", { juce::String (percent (monitor.processCPU())) }));
    lines.add (trFormat ("Dropouts since launch: %lld", { juce::String (monitor.dropoutCount()) }));
    if (auto last = monitor.lastDropoutTime())
        lines.add (trFormat ("Last dropout: %@", { last->toString (false, true, true, true) }));
    return lines.joinIntoString ("\n");
}

juce::Colour AudioLoadIndicator::colourFor (double value)
{
    struct Stop { double at, r, g, b; };
    static constexpr Stop stops[] = {
        { 0.0, 0.30, 0.82, 0.40 },
        { 0.6, 0.95, 0.85, 0.25 },
        { 0.8, 1.00, 0.55, 0.15 },
        { 1.0, 0.95, 0.22, 0.22 }
    };
    value = juce::jlimit (0.0, 1.0, value);
    for (size_t i = 1; i < std::size (stops); ++i)
        if (value <= stops[i].at)
        {
            const auto& lo = stops[i - 1];
            const auto& hi = stops[i];
            const double t = (value - lo.at) / (hi.at - lo.at);
            return rgb (lo.r + (hi.r - lo.r) * t, lo.g + (hi.g - lo.g) * t, lo.b + (hi.b - lo.b) * t);
        }
    return rgb (stops[3].r, stops[3].g, stops[3].b);
}
} // namespace mydaw
