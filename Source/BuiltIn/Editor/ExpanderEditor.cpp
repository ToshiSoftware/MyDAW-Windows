// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyExpander's editor, 300 x 402 (MyExpanderEditor.swift, ExpanderGraph.swift,
// ExpanderDisplay.swift): header, channel name, meters, the curve with the GR
// meter and THRESH / RATIO / RANGE, and the times with LOOK AHEAD.

#include "Editors.h"
#include "Pictures.h"
#include "../MyExpander.h"

namespace mydaw::fxui
{
namespace
{
namespace XP = fx::ExpanderParameter;
using J = juce::Justification;

namespace ExpanderColours
{
const juce::Colour curve = rgb (0.45, 0.75, 0.98), open = rgb (0.35, 0.85, 0.45), between = rgb (0.98, 0.82, 0.2),
                   closed = rgb (0.95, 0.32, 0.3);
}

/** Knob travel: RATIO, ATTACK and RELEASE logarithmic, HOLD square (fine steps
    for short holds), the rest linear. */
double expanderFraction (const fx::Parameter& p, float raw)
{
    const double low = p.minimum, high = p.maximum, value = p.clamp (raw);
    switch (p.address)
    {
        case XP::ratio: case XP::attack: case XP::release: return std::log (value / low) / std::log (high / low);
        case XP::hold: return std::sqrt (value / high);
        default: return (value - low) / (high - low);
    }
}

float expanderValue (const fx::Parameter& p, double f)
{
    const double low = p.minimum, high = p.maximum;
    f = juce::jlimit (0.0, 1.0, f);
    switch (p.address)
    {
        case XP::ratio: case XP::attack: case XP::release: return p.clamp ((float) (low * std::pow (high / low, f)));
        case XP::hold: return p.clamp ((float) (high * f * f));
        default: return p.clamp ((float) (low + f * (high - low)));
    }
}

/** The curve, input across and output up, -96 to 0 dB. The upper corner moves
    THRESH (sideways), the lower one RATIO and RANGE (it follows the pointer).
    The ring is the input level now: green open, yellow between, red closed. */
class ExpanderGraph : public DraggedPicture
{
public:
    explicit ExpanderGraph (Editor& e) : editor (e)
    {
        setTooltip ("Drag the upper corner for THRESH, the lower one for RATIO and RANGE; the ring is the level now");
    }

    double level = -120;   // the input's, dB

    void paint (juce::Graphics& g) override
    {
        const auto c = curve();
        const float w = (float) getWidth(), h = (float) getHeight();
        const auto white = juce::Colours::white;
        Draw::clipToWell (g, getLocalBounds().toFloat());
        for (const double decibels : { -72.0, -48.0, -24.0 })
        {
            const auto p = point (decibels, decibels);
            Draw::line (g, { p.x, 0 }, { p.x, h }, white.withAlpha (0.1f));
            Draw::line (g, { 0, p.y }, { w, p.y }, white.withAlpha (0.1f));
            const juce::String label ((int) decibels);
            Draw::text (g, label, 7, white.withAlpha (0.4f), { 3, p.y - 1 }, J::bottomLeft, false);
            Draw::text (g, label, 7, white.withAlpha (0.4f), { p.x + 2, h - 2 }, J::bottomLeft, false);
        }
        Draw::dashed (g, Draw::lineThrough ({ point (lowest, lowest), point (0, 0) }), white.withAlpha (0.16f), 2, 3);

        // Straight between the corners.
        std::vector<double> levels { lowest, c.threshold, 0 };
        if (const auto floor = c.floorLevel(); floor.has_value() && *floor > lowest)
            levels.insert (levels.begin() + 1, *floor);
        std::vector<juce::Point<float>> points;
        for (const double l : levels)
            points.push_back (point (l, c.output (l)));
        g.setColour (ExpanderColours::curve);
        g.strokePath (Draw::lineThrough (points), juce::PathStrokeType (1.8f));

        const auto floor = floorCorner (c);
        for (const auto p : { point (c.threshold, c.threshold), point (floor.first, floor.second) })
        {
            const auto dot = juce::Rectangle<float> (8, 8).withCentre (p);
            g.setColour (ExpanderColours::curve);
            g.fillEllipse (dot);
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.drawEllipse (dot, 1);
        }

        if (level <= lowest)
            return;
        const double input = std::min (level, 0.0);
        g.setColour (level >= c.threshold ? ExpanderColours::open
                                          : (c.gain (level) <= c.range ? ExpanderColours::closed : ExpanderColours::between));
        g.drawEllipse (juce::Rectangle<float> (10, 10).withCentre (point (input, std::max (c.output (input), lowest + 2))), 2.2f);
    }

private:
    static constexpr double lowest = -96;
    /** The lower corner stays this far inside the graph so it can be grabbed. */
    static constexpr double margin = 3;
    Editor& editor;
    bool movesFloor = false;
    double startLevel = 0, startOutput = 0;

    fx::ExpanderCurve curve() const
    {
        return { (double) editor.value (XP::threshold), (double) editor.value (XP::ratio), (double) editor.value (XP::range) };
    }
    juce::Point<float> point (double input, double output) const
    {
        return { (float) getWidth() * (float) (1 - input / lowest), (float) getHeight() * (float) (output / lowest) };
    }
    /** Where the lower corner is drawn: on the curve, moved inside when it lies beyond the graph. */
    static std::pair<double, double> floorCorner (const fx::ExpanderCurve& c)
    {
        constexpr double bottom = lowest + margin;
        const auto floor = c.floorLevel();
        if (! floor.has_value())
        {
            const double l = std::max (c.threshold - 24, bottom);
            return { l, c.output (l) };
        }
        double l = std::max (*floor, bottom);
        if (c.output (l) < bottom)   // on the steep part, where it leaves the graph
            l = std::min (c.threshold, c.threshold + (bottom - c.threshold) / c.ratio);
        return { l, std::max (c.output (l), bottom) };
    }
    bool isFloorAt (juce::Point<float> p) const
    {
        const auto c = curve();
        const auto floor = floorCorner (c);
        return p.getDistanceFrom (point (floor.first, floor.second)) < p.getDistanceFrom (point (c.threshold, c.threshold));
    }

    void dragBegan (juce::Point<float> p) override
    {
        const auto c = curve();
        movesFloor = isFloorAt (p);
        std::tie (startLevel, startOutput) = movesFloor ? floorCorner (c) : std::pair { c.threshold, c.threshold };
    }
    void dragged (juce::Point<float> distance) override
    {
        double l = startLevel - (double) (distance.x / (float) getWidth()) * lowest;
        if (! movesFloor)
        {
            editor.set (XP::threshold, (float) l);
            return;
        }
        const double output = startOutput + (double) (distance.y / (float) getHeight()) * lowest;
        const double threshold = (double) editor.value (XP::threshold);
        l = std::min (std::max (l, lowest), threshold - 0.5);
        // At the bottom edge: all the way down.
        const auto [ratio, range] = fx::ExpanderCurve::settings (l, output <= lowest + margin ? l - 80 : output, threshold);
        editor.set (XP::ratio, (float) ratio);
        editor.set (XP::range, (float) range);
    }
    void resetAt (juce::Point<float> p) override
    {
        if (isFloorAt (p))
        {
            editor.reset (XP::ratio);
            editor.reset (XP::range);
        }
        else
        {
            editor.reset (XP::threshold);
        }
    }
};

/** How far the sound is turned down now: 0 at the top to -80 dB. */
class ExpanderReduction : public Control
{
public:
    double reduction = 0;
    ExpanderReduction() { setTooltip ("How far the sound is turned down now (0 to -80 dB)"); }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat();
        Draw::text (g, "GR", 7.5f, Palette::heading, { area.getCentreX(), area.getBottom() }, J::centredBottom);
        area.removeFromBottom (11);
        g.setColour (ExpanderColours::closed);
        g.setFont (monoFont (8));
        g.drawText (fx::format ("%.0f", reduction), area.removeFromBottom (11).expanded (3, 0), J::centred, false);
        area.removeFromBottom (1);
        auto meter = area.withSizeKeepingCentre (8, area.getHeight());
        fillWell (g, meter, 1.5f);
        g.setColour (ExpanderColours::closed);
        g.fillRoundedRectangle (meter.withHeight (meter.getHeight() * (float) juce::jlimit (0.0, 1.0, -reduction / 80)), 1.5f);
    }
};

class ExpanderEditor : public Editor
{
public:
    explicit ExpanderEditor (BuiltInProcessor& p)
        : Editor (p, 300, 402), expander (static_cast<fx::ExpanderKernel&> (kernel)), channelLabel (*this), meters (*this, true), graph (*this)
    {
        expander.takeReadings();
        meterViews.push_back (&meters);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &subtitle, &channelLabel, &meters, &graph, &reduction, &lookAhead })
            addAndMakeVisible (c);
        for (const int address : { XP::threshold, XP::ratio, XP::range, XP::attack, XP::hold, XP::release })
        {
            knobs.push_back (std::make_unique<ParameterKnob> (*this, address, ExpanderColours::curve, 32, expanderFraction, expanderValue));
            addAndMakeVisible (*knobs.back());
        }
        lookAhead.title = parameter (XP::lookAhead).displayName;
        lookAhead.isOn = [this] { return value (XP::lookAhead) >= 0.5f; };
        lookAhead.onClick = [this] { set (XP::lookAhead, value (XP::lookAhead) >= 0.5f ? 0.0f : 1.0f); };
        lookAhead.setTooltip ("Opens just before a note arrives, so its start is not cut");
        resized();
    }

    void paint (juce::Graphics& g) override
    {
        Editor::paint (g);
        drawTitle (g, "MyExpander", 4, 20);
        drawStrip (g, curveStrip.toFloat());
        drawStrip (g, timeStrip.toFloat());
    }

    void resized() override
    {
        if (knobs.empty())
            return;
        auto area = getLocalBounds().withTrimmedLeft (8).withTrimmedRight (8).withTrimmedTop (4).withTrimmedBottom (8);
        subtitle.setBounds (area.removeFromTop (20).withTrimmedRight (2).withTrimmedLeft (120));
        area.removeFromTop (4);
        channelLabel.setBounds (area.removeFromTop (ChannelLabel::height));
        area.removeFromTop (4);
        meters.setBounds (area.removeFromTop (MeterStrip::height));
        area.removeFromTop (4);
        curveStrip = area.removeFromTop (196);
        area.removeFromTop (4);
        timeStrip = area.removeFromTop (8 + ParameterKnob::heightFor (32) + 8);

        auto inside = curveStrip.reduced (5);
        auto column = inside.removeFromRight (56);
        const int knobHeight = ParameterKnob::heightFor (32);
        column = column.withSizeKeepingCentre (56, 3 * knobHeight + 12);
        for (size_t i = 0; i < 3; ++i)
        {
            knobs[i]->setBounds (column.removeFromTop (knobHeight));
            column.removeFromTop (6);
        }
        inside.removeFromRight (6);
        reduction.setBounds (inside.removeFromRight (18));
        inside.removeFromRight (6);
        graph.setBounds (inside);

        auto times = timeStrip.reduced (4, 8);
        lookAhead.setBounds (times.removeFromRight (80).withSizeKeepingCentre (72, 20));
        for (size_t i = 3; i < 6; ++i)
            knobs[i]->setBounds (times.removeFromLeft (times.getWidth() / (int) (6 - i)));
    }

protected:
    void tick() override
    {
        constexpr double fall = 40 * meterInterval;
        const auto readings = expander.takeReadings();
        const double now = readings.level > 1e-6f ? 20 * std::log10 ((double) readings.level) : -120.0;
        const double level = std::max (now, std::max (graph.level - fall, -120.0));
        if (level != graph.level)
        {
            graph.level = level;
            graph.repaint();
        }
        // As it is: opening and closing must be seen.
        if ((double) readings.reduction != reduction.reduction)
        {
            reduction.reduction = readings.reduction;
            reduction.repaint();
        }
    }

private:
    fx::ExpanderKernel& expander;
    Subtitle subtitle { [] { return juce::String ("EXPANDER / GATE"); } };
    ChannelLabel channelLabel;
    MeterStrip meters;
    ExpanderGraph graph;
    ExpanderReduction reduction;
    LitButton lookAhead;
    std::vector<std::unique_ptr<ParameterKnob>> knobs;
    juce::Rectangle<int> curveStrip, timeStrip;
};
} // namespace

juce::AudioProcessorEditor* makeExpanderEditor (BuiltInProcessor& p) { return new ExpanderEditor (p); }
} // namespace mydaw::fxui
