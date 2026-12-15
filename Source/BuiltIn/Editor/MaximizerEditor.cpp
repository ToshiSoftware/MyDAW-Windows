// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyMaximizer's editor, 300 × 460 (MyMaximizerEditor.swift, MaximizerGraph.swift,
// MaximizerDisplay.swift): header, channel name, IN/OUT meters with CLIP
// lamps, the history graph and the faders (INPUT, UPWARD, then the limiter's
// THRESH, ATTACK, RELEASE and OUTPUT; in MODERN, CHAR replaces ATTACK and
// RELEASE). The header switches CLASSIC / MODERN.

#include "Editors.h"
#include "MyFXEditor.h"
#include "../MyMaximizer.h"

namespace mydaw::fxui
{
namespace
{
namespace Colours
{
const juce::Colour level = rgb (0.11, 0.55, 0.68);   // output level (teal)
const juce::Colour reduction = rgb (0.95, 0.25, 0.22);
const juce::Colour upward = rgb (0.35, 0.85, 0.4);
const juce::Colour upwardEdge = rgb (0.6, 1, 0.62);
const juce::Colour graphBackground = rgb (0.05, 0.07, 0.09);
} // namespace Colours

/** Fader travel: RELEASE is logarithmic (10 ms to 500 ms), the rest linear in their ranges. */
namespace Taper
{
double fraction (const fx::Parameter& parameter, float raw)
{
    const double low = parameter.minimum, high = parameter.maximum, value = parameter.clamp (raw);
    if (parameter.address == fx::MaximizerParameter::release)
        return std::log (value / low) / std::log (high / low);
    return (value - low) / (high - low);
}

float value (const fx::Parameter& parameter, double f)
{
    f = juce::jlimit (0.0, 1.0, f);
    const double low = parameter.minimum, high = parameter.maximum;
    const double raw = parameter.address == fx::MaximizerParameter::release ? low * std::pow (high / low, f)
                                                                            : low + f * (high - low);
    float v = parameter.clamp ((float) raw);
    // INPUT settles on exactly 0 dB near it: unity gain costs nothing.
    if (parameter.address == fx::MaximizerParameter::inputGain && std::abs (v) < 0.3f)
        v = 0;
    return v;
}
} // namespace Taper

/** A readout that is easy to read: it jumps up to a new peak, holds it for
    1 s, then glides toward the current value with a 0.2 s time constant. */
struct PeakHold
{
    float value = 0;
    double age = 0;

    void update (float current, double interval)
    {
        if (current >= value)
        {
            value = current;
            age = 0;
            return;
        }
        age += interval;
        if (age <= 1.0)
            return;
        value += (current - value) * (float) (1 - std::exp (-interval / 0.2));
        if (std::abs (value - current) < 0.005f)
            value = current;
    }
};

/** 0 dBFS at the top, -24 at the bottom, the same scale for level, reduction and boost. */
namespace GraphScale
{
constexpr float range = 24;
constexpr float grid[] = { -6, -12, -18 };
float depth (float decibels) { return juce::jlimit (0.0f, 1.0f, -decibels / range); }
float height (float decibels) { return juce::jlimit (0.0f, 1.0f, decibels / range); }

/** The last count points of columns, each merging merge columns (peak and
    reduction: the extreme; boost: the mean), oldest first. Groups are fixed
    by the columns' numbers, so a point never changes once drawn. */
std::vector<fx::MaximizerColumn> points (const std::vector<fx::MaximizerColumn>& columns, int firstIndex, int merge,
                                         int count)
{
    merge = std::max (1, merge);
    const int firstGroup = (firstIndex + merge - 1) / merge;
    const int endGroup = (firstIndex + (int) columns.size()) / merge;
    const int startGroup = std::max (firstGroup, endGroup - count);
    std::vector<fx::MaximizerColumn> result;
    for (int group = startGroup; group < endGroup; ++group)
    {
        fx::MaximizerColumn merged;
        int bypassed = 0;
        const int start = group * merge - firstIndex;
        for (int i = start; i < start + merge; ++i)
        {
            const auto& c = columns[(size_t) i];
            merged.peak = std::max (merged.peak, c.peak);
            merged.reduction = std::min (merged.reduction, c.reduction);
            merged.boost += c.boost / (float) merge;
            if (c.isBypassed)
                ++bypassed;
        }
        merged.isBypassed = bypassed * 2 > merge;
        result.push_back (merged);
    }
    return result;
}
} // namespace GraphScale

class MaximizerEditor;

/** The history graph, newest at the right edge: output level (teal, from
    the bottom), limiter reduction (red, from the top), UPWARD boost (green),
    the OUTPUT ceiling and THRESH as dotted lines. Click to change the span. */
class HistoryGraph : public Control
{
public:
    explicit HistoryGraph (MaximizerEditor& e);
    void paint (juce::Graphics& g) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void refresh() override { repaint(); }

private:
    MaximizerEditor& editor;
};

class MaximizerEditor : public Editor
{
public:
    explicit MaximizerEditor (BuiltInProcessor& p)
        : Editor (p, 300, 460), maximizer (static_cast<fx::MaximizerKernel&> (kernel)),
          channelLabel (*this), meters (*this, true), graph (*this)
    {
        for (int index = 0; index < 2; ++index)
        {
            auto& button = modeButtons[index];
            button.title = fx::MaximizerParameter::modeNames[index];
            button.isOn = [this, index] { return isModern() == (index == 1); };
            button.onClick = [this, index] { set (fx::MaximizerParameter::mode, (float) index); };
            addAndMakeVisible (button);
        }
        modeButtons[0].setTooltip ("The original limiter, with ATTACK and RELEASE");
        modeButtons[1].setTooltip ("Louder and cleaner: CHAR goes from loud (0) to smooth (10)");
        showFaders();
        graph.setTooltip ("Level (teal), limiter reduction (red; THRESH dotted), upward boost (green); click for 3 / 6 / 12 s");
        addAndMakeVisible (channelLabel);
        addAndMakeVisible (meters);
        addAndMakeVisible (graph);
        addAndMakeVisible (faders);
        meterViews.push_back (&meters);

        // The past seconds show at once when the editor opens.
        readHistory();
        const auto readings = maximizer.takeReadings();
        reductionHold.update (-readings.reduction, meterInterval);
        boostHold.update (readings.boost, meterInterval);
        resized();
    }

    fx::MaximizerKernel& maximizer;
    std::vector<fx::MaximizerColumn> columns;
    int firstIndex = 0;
    int spanIndex = 1;   // a view setting, not saved
    double span() const { return fx::MaximizerHistory::spans[spanIndex]; }
    void nextSpan()
    {
        spanIndex = (spanIndex + 1) % (int) std::size (fx::MaximizerHistory::spans);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        Editor::paint (g);
        g.setColour (juce::Colours::white.withAlpha (0.75f));
        g.setFont (font (11.0f));
        g.drawText ("MyMaximizer", header, juce::Justification::centredLeft, false);
        g.setColour (juce::Colours::white.withAlpha (0.45f));
        g.setFont (font (8.0f));
        g.drawText (fx::format ("LIMITER %.0f ms", latencyMilliseconds), header, juce::Justification::centredRight, false);
        drawStrip (g, graphStrip.toFloat());
        drawStrip (g, faderStrip.toFloat());

        // GR / UP readouts and the span.
        auto row = readoutRow;
        auto readout = [&] (const juce::String& name, const juce::String& text, juce::Colour colour)
        {
            g.setColour (Palette::heading);
            g.setFont (font (8.0f));
            const int nameWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font (8.0f), name)) + 1;
            g.drawText (name, row.removeFromLeft (nameWidth), juce::Justification::centredLeft, false);
            row.removeFromLeft (4);
            const auto box = row.removeFromLeft (52).toFloat();
            fillWell (g, box);
            g.setColour (colour);
            g.setFont (monoFont (9.0f));
            g.drawText (text, box, juce::Justification::centred, false);
            row.removeFromLeft (10);
        };
        readout ("GR", fx::format ("%.1f dB", -reductionHold.value), Colours::reduction);
        readout ("UP", fx::format ("%+.1f dB", boostHold.value), Colours::upward);
        g.setColour (Palette::heading);
        g.setFont (font (8.0f));
        g.drawText (fx::format ("%.0f s", span()), readoutRow, juce::Justification::centredRight, false);
    }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedLeft (8).withTrimmedRight (8).withTrimmedTop (4).withTrimmedBottom (8);
        header = area.removeFromTop (20).reduced (2, 0);
        // Between the name and the subtitle, as the Mac's header spaces them.
        constexpr int buttonWidth = 56, buttonGap = 8;
        auto buttons = header.withTrimmedLeft (86).withWidth (buttonWidth * 2 + buttonGap);
        modeButtons[0].setBounds (buttons.removeFromLeft (buttonWidth));
        modeButtons[1].setBounds (buttons.removeFromRight (buttonWidth));
        area.removeFromTop (4);
        channelLabel.setBounds (area.removeFromTop (ChannelLabel::height));
        area.removeFromTop (4);
        meters.setBounds (area.removeFromTop (MeterStrip::height));
        area.removeFromTop (4);
        graphStrip = area.removeFromTop (6 + 120 + 4 + 14 + 6);
        auto inside = graphStrip.reduced (0, 6);
        graph.setBounds (inside.removeFromTop (120).withSizeKeepingCentre ((int) fx::MaximizerHistory::viewWidth, 120));
        inside.removeFromTop (4);
        readoutRow = inside.reduced (6, 0);
        area.removeFromTop (4);
        faderStrip = area;
        faders.setBounds (area.withTrimmedLeft (2).withTrimmedRight (2).withTrimmedTop (8).withTrimmedBottom (10));
    }

protected:
    void valuesChanged() override
    {
        if (isModern() != showsModern)
            showFaders();
    }

    void tick() override
    {
        const auto readings = maximizer.takeReadings();
        const float oldReduction = reductionHold.value, oldBoost = boostHold.value;
        reductionHold.update (-readings.reduction, meterInterval);
        boostHold.update (readings.boost, meterInterval);
        const double rate = maximizer.currentSampleRate();
        const double latency = rate > 0 ? maximizer.latencySamples() / rate * 1000 : 10.0;
        const bool grew = readHistory();
        if (grew)
            graph.repaint();
        if (reductionHold.value != oldReduction || boostHold.value != oldBoost)
            repaint (readoutRow);
        if (std::abs (latency - latencyMilliseconds) > 0.01)
        {
            latencyMilliseconds = latency;
            repaint (header);
        }
    }

private:
    ChannelLabel channelLabel;
    MeterStrip meters;
    HistoryGraph graph;
    FaderRow faders;
    LitButton modeButtons[2];
    bool showsModern = false;
    juce::Rectangle<int> header, graphStrip, readoutRow, faderStrip;
    int readCount = 0;
    PeakHold reductionHold, boostHold;
    double latencyMilliseconds = 10.0;

    bool isModern() const { return value (fx::MaximizerParameter::mode) >= 0.5f; }

    /** The mode's faders. */
    void showFaders()
    {
        using namespace fx::MaximizerParameter;
        showsModern = isModern();
        const std::vector<int> addresses = showsModern
            ? std::vector<int> { inputGain, upward, threshold, character, outputLevel }
            : std::vector<int> { inputGain, upward, threshold, attack, release, outputLevel };
        std::vector<FaderSpec> specs;
        for (int address : addresses)
        {
            const auto& parameter = this->parameter (address);
            specs.push_back (parameterFader (*this, address,
                                             [&parameter] (float v) { return Taper::fraction (parameter, v); },
                                             [&parameter] (double f) { return Taper::value (parameter, f); },
                                             address == upward ? Colours::upward : Palette::heading));
        }
        faders.setFaders (std::move (specs));
    }

    bool readHistory()
    {
        auto [newColumns, count] = maximizer.history.read (readCount);
        readCount = count;
        if (newColumns.empty())
            return false;
        const int newFirst = count - (int) newColumns.size();
        if (newFirst != firstIndex + (int) columns.size())
        {
            // Fell behind the ring (or first read): start over from what it has.
            columns.clear();
            firstIndex = newFirst;
        }
        columns.insert (columns.end(), newColumns.begin(), newColumns.end());
        if ((int) columns.size() > fx::MaximizerHistory::capacity)
        {
            const int dropped = (int) columns.size() - fx::MaximizerHistory::capacity;
            columns.erase (columns.begin(), columns.begin() + dropped);
            firstIndex += dropped;
        }
        return true;
    }
};

HistoryGraph::HistoryGraph (MaximizerEditor& e) : editor (e) {}

void HistoryGraph::mouseUp (const juce::MouseEvent& e)
{
    if (getLocalBounds().contains (e.getPosition()))
        editor.nextSpan();
}

void HistoryGraph::paint (juce::Graphics& g)
{
    const float width = (float) getWidth(), height = (float) getHeight();
    const float scale = std::max (1.0f, juce::Component::getApproximateScaleFactorForComponent (this));
    const float pixel = 1 / scale, half = pixel / 2;
    juce::Path clip;
    clip.addRoundedRectangle (getLocalBounds().toFloat(), 2.0f);
    g.reduceClipRegion (clip);
    g.fillAll (Colours::graphBackground);

    const int pairs = scale < 2 ? 2 : 1;
    const int count = fx::MaximizerHistory::viewColumns / pairs;
    const float step = width / (float) count;
    const int merge = (int) (editor.span() / fx::MaximizerHistory::spans[0]);
    const auto points = GraphScale::points (editor.columns, editor.firstIndex, merge * pairs, count);
    const float left = width - (float) points.size() * step;
    auto edgeX = [&] (int index) { return std::round ((left + (float) index * step) * scale) / scale; };
    auto snapped = [&] (float fraction) { return std::round (fraction * height * scale) / scale; };

    for (float db : GraphScale::grid)
    {
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.fillRect (juce::Rectangle<float> (0, snapped (GraphScale::depth (db)), width, pixel));
    }

    if (! points.empty())
    {
        juce::Path level, reduction, boost, boostEdge, bypassed;
        bool boostRun = false;
        const float start = edgeX (0), end = edgeX ((int) points.size());
        level.startNewSubPath (start, height);
        reduction.startNewSubPath (start, 0);
        boost.startNewSubPath (start, height);
        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto& point = points[i];
            const float x0 = edgeX ((int) i), x1 = edgeX ((int) i + 1);
            const float db = point.peak > 1e-6f ? 20 * std::log10 (point.peak) : -120.0f;
            float top = snapped (GraphScale::depth (db));
            float drop = snapped (GraphScale::height (-point.reduction));
            float lift = snapped (GraphScale::height (point.boost));
            if (point.isBypassed)
            {
                bypassed.addRectangle (x0, top, x1 - x0, height - top);
                top = height;
                drop = 0;
                lift = 0;
            }
            level.lineTo (x0, top);
            level.lineTo (x1, top);
            reduction.lineTo (x0, drop);
            reduction.lineTo (x1, drop);
            boost.lineTo (x0, height - lift);
            boost.lineTo (x1, height - lift);
            // The boost's outline along the top pixel row of its fill, only where there is a boost.
            if (lift > 0)
            {
                const juce::Point<float> from (x0 + half, boostRun ? height - lift + half : height);
                if (boostRun)
                    boostEdge.lineTo (from);
                else
                    boostEdge.startNewSubPath (from);
                boostEdge.lineTo (x0 + half, height - lift + half);
                boostEdge.lineTo (x1 + half, height - lift + half);
                boostRun = true;
            }
            else if (boostRun)
            {
                boostEdge.lineTo (x0 + half, height);
                boostRun = false;
            }
        }
        level.lineTo (end, height);
        level.closeSubPath();
        reduction.lineTo (end, 0);
        reduction.closeSubPath();
        boost.lineTo (end, height);
        boost.closeSubPath();

        g.setColour (Colours::level.withAlpha (0.5f));
        g.fillPath (level);
        g.setColour (juce::Colours::white.withAlpha (0.18f));
        g.fillPath (bypassed);
        g.setColour (Colours::upward.withAlpha (0.55f));
        g.fillPath (boost);
        g.setColour (Colours::upwardEdge);
        g.strokePath (boostEdge, juce::PathStrokeType (pixel));
        g.setColour (Colours::reduction.withAlpha (0.75f));
        g.fillPath (reduction);
    }

    // OUTPUT ceiling and, when below it, the limiter's THRESH.
    auto dotted = [&] (float y, juce::Colour colour)
    {
        g.setColour (colour);
        for (float x = 0; x < width; x += 4)
            g.fillRect (juce::Rectangle<float> (x, y - half, std::min (2.0f, width - x), pixel));
    };
    const float ceiling = editor.value (fx::MaximizerParameter::outputLevel);
    const float threshold = editor.value (fx::MaximizerParameter::threshold);
    dotted (std::min (snapped (GraphScale::depth (ceiling)), height - pixel) + half, juce::Colours::white.withAlpha (0.6f));
    if (threshold < ceiling - 0.05f)
        dotted (std::min (snapped (GraphScale::depth (threshold)), height - pixel) + half, Colours::reduction.withAlpha (0.85f));

    // Scale.
    g.setFont (monoFont (7.0f, false));
    g.setColour (juce::Colours::white.withAlpha (0.45f));
    for (float db : { 0.0f, -6.0f, -12.0f, -18.0f, -24.0f })
    {
        const float y = juce::jlimit (5.0f, height - 5.0f, GraphScale::depth (db) * height);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (2, y - 5, 30, 10), juce::Justification::centredLeft, false);
    }
}
} // namespace

juce::AudioProcessorEditor* makeMaximizerEditor (BuiltInProcessor& p) { return new MaximizerEditor (p); }
} // namespace mydaw::fxui
