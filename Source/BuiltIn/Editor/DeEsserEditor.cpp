// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyDeEsser's editor, 300 × 500 (MyDeEsserEditor.swift, DeEsserViews.swift,
// DeEsserDisplay.swift): header, channel name, IN/OUT meters with CLIP
// lamps, the band graph, the consonant section (STEREO LINK, LISTEN, SIB and
// GR meters) and the faders (INPUT, FREQ, THRESH, ATTACK, RELEASE).

#include "Editors.h"
#include "MyFXEditor.h"
#include "../MyDeEsser.h"

namespace mydaw::fxui
{
namespace
{
namespace Colours
{
const juce::Colour reduction = rgb (0.95, 0.32, 0.3);   // THRESH, the SIB marker, GR, the graph's dip
const juce::Colour level = rgb (0.2, 0.72, 0.72);       // SIB level below THRESH
const juce::Colour listen = rgb (0.98, 0.82, 0.2);
const juce::Colour link = rgb (0.38, 0.62, 1.0);
} // namespace Colours

/** Fader travel: FREQ and RELEASE are logarithmic, the rest linear in their ranges. */
namespace Taper
{
bool isLogarithmic (int address)
{
    return address == fx::DeEsserParameter::frequency || address == fx::DeEsserParameter::release;
}

double fraction (const fx::Parameter& parameter, float raw)
{
    const double low = parameter.minimum, high = parameter.maximum, value = parameter.clamp (raw);
    if (isLogarithmic (parameter.address))
        return std::log (value / low) / std::log (high / low);
    return (value - low) / (high - low);
}

float value (const fx::Parameter& parameter, double f)
{
    f = juce::jlimit (0.0, 1.0, f);
    const double low = parameter.minimum, high = parameter.maximum;
    const double raw = isLogarithmic (parameter.address) ? low * std::pow (high / low, f) : low + f * (high - low);
    float v = parameter.clamp ((float) raw);
    // INPUT settles on exactly 0 dB near it: unity gain costs nothing.
    if (parameter.address == fx::DeEsserParameter::inputGain && std::abs (v) < 0.3f)
        v = 0;
    return v;
}
} // namespace Taper

/** -60 to 0 dB, linear in dB, for the SIB meter and its ticks. */
namespace SibilanceScale
{
constexpr double floor = -60;
constexpr double ticks[] = { -60, -48, -36, -24, -12, 0 };
double fraction (double decibels) { return juce::jlimit (0.0, 1.0, (decibels - floor) / -floor); }
double fractionForLevel (float linear) { return linear > 0 ? fraction (20 * std::log10 ((double) linear)) : 0; }
} // namespace SibilanceScale

class DeEsserEditor;

/** 500 Hz to 20 kHz (log) by +3 to -24 dB: the band above FREQ, and the
    response with the dip it makes filled red. Dragging sideways moves FREQ. */
class BandGraph : public Control
{
public:
    static constexpr double lowFrequency = 500, highFrequency = 20000, topDecibels = 3, bottomDecibels = -24;

    explicit BandGraph (DeEsserEditor& e);
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void refresh() override { repaint(); }

private:
    DeEsserEditor& editor;
    std::optional<double> dragStart;
    bool resetting = false;

    static float x (double frequency, float width)
    {
        return width * (float) (std::log (frequency / lowFrequency) / std::log (highFrequency / lowFrequency));
    }
    static float y (double decibels, float height)
    {
        const double clamped = juce::jlimit (bottomDecibels, topDecibels, decibels);
        return height * (float) ((topDecibels - clamped) / (topDecibels - bottomDecibels));
    }
};

/** The high band's level, L over R, teal up to THRESH and red above it, with
    THRESH as a red marker. Dragging sideways moves THRESH. */
class SibilanceMeter : public Control
{
public:
    explicit SibilanceMeter (DeEsserEditor& e);
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void refresh() override { repaint(); }

private:
    DeEsserEditor& editor;
    std::optional<double> dragStart;
    bool resetting = false;
};

class DeEsserEditor : public Editor, public juce::TooltipClient
{
public:
    explicit DeEsserEditor (BuiltInProcessor& p)
        : Editor (p, 300, 500), deEsser (static_cast<fx::DeEsserKernel&> (kernel)),
          channelLabel (*this), meters (*this, true), graph (*this), sibilanceMeter (*this)
    {
        using namespace fx::DeEsserParameter;
        std::vector<FaderSpec> specs;
        for (int address : { inputGain, frequency, threshold, attack, release })
        {
            const auto& parameter = this->parameter (address);
            specs.push_back (parameterFader (*this, address,
                                             [&parameter] (float v) { return Taper::fraction (parameter, v); },
                                             [&parameter] (double f) { return Taper::value (parameter, f); },
                                             address == threshold ? Colours::reduction : Palette::heading));
        }
        faders.setFaders (std::move (specs));
        meters.inputRow.setTooltip ("Input after INPUT gain");
        graph.setTooltip ("Drag sideways to move FREQ; red is the consonant band and how far it is turned down now");
        sibilanceMeter.setTooltip ("Consonant band level; the red marker is THRESH (drag it)");

        auto toggle = [this] (LitButton& b, int address, juce::Colour tint, const char* tip)
        {
            b.title = parameter (address).displayName;
            b.fontSize = 8.0f;
            b.litColour = tint;
            b.isOn = [this, address] { return value (address) >= 0.5f; };
            b.onClick = [this, address] { set (address, value (address) >= 0.5f ? 0.0f : 1.0f); };
            b.setTooltip (tip);
            addAndMakeVisible (b);
        };
        toggle (linkButton, stereoLink, Colours::link, "On: both channels turned down together, from the louder. Off: each on its own");
        toggle (listenButton, listen, Colours::listen, "Hear only the consonant band (to set FREQ); turn off when done");

        addAndMakeVisible (channelLabel);
        addAndMakeVisible (meters);
        addAndMakeVisible (graph);
        addAndMakeVisible (sibilanceMeter);
        addAndMakeVisible (faders);
        meterViews.push_back (&meters);
        sampleRate = deEsser.currentSampleRate();
        deEsser.takeReadings();
        resized();
    }

    fx::DeEsserKernel& deEsser;
    MeterState sibilance;
    float reductionLeft = 0, reductionRight = 0;   // dB (≤ 0), falling like the level meters
    float maximumReduction = 0;
    double sampleRate = 48000;

    /** The deeper of the two reductions as a gain, for the band graph. */
    double graphGain() const { return std::pow (10.0, (double) std::min (reductionLeft, reductionRight) / 20); }

    void paint (juce::Graphics& g) override
    {
        Editor::paint (g);
        g.setColour (juce::Colours::white.withAlpha (0.75f));
        g.setFont (font (11.0f));
        g.drawText ("MyDeEsser", header, juce::Justification::centredLeft, false);
        g.setColour (juce::Colours::white.withAlpha (0.45f));
        g.setFont (font (8.0f));
        g.drawText (fx::format ("SPLIT %.1f kHz", value (fx::DeEsserParameter::frequency) / 1000), header,
                    juce::Justification::centredRight, false);
        drawStrip (g, graphStrip.toFloat());
        drawStrip (g, consonantStrip.toFloat());
        drawStrip (g, faderStrip.toFloat());

        g.setColour (Palette::heading);
        g.setFont (font (8.0f));
        g.drawText ("SIBILANCE", consonantHeader, juce::Justification::centredLeft, false);
        g.drawText ("SIB", sibRow.withWidth (MeterRow::labelWidth), juce::Justification::centredLeft, false);
        g.drawText ("GR", grRow.withWidth (MeterRow::labelWidth), juce::Justification::centredLeft, false);

        // GR meter: red growing leftward from 0 dB at the right end to -24 dB at the left.
        const auto gr = grMeter.toFloat();
        const float barHeight = (gr.getHeight() - 1) / 2;
        auto bar = [&] (float y, float reduction)
        {
            const juce::Rectangle<float> b (gr.getX(), y, gr.getWidth(), barHeight);
            g.setColour (Palette::well);
            g.fillRect (b);
            const float length = juce::jlimit (0.0f, 1.0f, -reduction / 24) * b.getWidth();
            g.setColour (Colours::reduction);
            g.fillRect (b.withLeft (b.getRight() - length));
        };
        bar (gr.getY(), reductionLeft);
        bar (gr.getY() + barHeight + 1, reductionRight);
        g.setColour (juce::Colours::white.withAlpha (0.4f));
        g.setFont (monoFont (7.0f, false));
        g.drawText ("-24", gr.withTrimmedLeft (2), juce::Justification::centredLeft, false);

        auto readout = [&] (juce::Rectangle<int> r, const juce::String& text, juce::Colour colour)
        {
            fillWell (g, r.toFloat());
            g.setColour (colour);
            g.setFont (monoFont (9.0f));
            g.drawText (text, r, juce::Justification::centred, false);
        };
        readout (sibReadout, MeterScale::label (sibilance.maximum), Palette::value);
        readout (grReadout, fx::format ("%.1f", maximumReduction), Colours::reduction);

        // SIB scale.
        g.setFont (monoFont (7.0f, false));
        for (double db : SibilanceScale::ticks)
        {
            const float x = (float) ticks.getX() + (float) SibilanceScale::fraction (db) * (float) ticks.getWidth();
            g.setColour (juce::Colours::white.withAlpha (db == 0 ? 0.85f : 0.5f));
            g.drawText (juce::String ((int) db), juce::Rectangle<float> (x - 15, (float) ticks.getY(), 30, (float) ticks.getHeight()),
                        juce::Justification::centred, false);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedLeft (8).withTrimmedRight (8).withTrimmedTop (4).withTrimmedBottom (8);
        header = area.removeFromTop (20).reduced (2, 0);
        area.removeFromTop (4);
        channelLabel.setBounds (area.removeFromTop (ChannelLabel::height));
        area.removeFromTop (4);
        meters.setBounds (area.removeFromTop (MeterStrip::height));
        area.removeFromTop (4);
        graphStrip = area.removeFromTop (96);
        graph.setBounds (graphStrip.reduced (3));
        area.removeFromTop (4);
        consonantStrip = area.removeFromTop (8 + 16 + 6 + 14 + 6 + 14 + 6 + 9 + 8);
        auto inside = consonantStrip.reduced (8);
        consonantHeader = inside.removeFromTop (16);
        {
            auto row = consonantHeader;
            listenButton.setBounds (row.removeFromRight (52));
            row.removeFromRight (6);
            linkButton.setBounds (row.removeFromRight (76));
        }
        inside.removeFromTop (6);
        auto meterRow = [&] (juce::Rectangle<int> row, juce::Rectangle<int>& readout)
        {
            readout = row.removeFromRight (MeterRow::readoutWidth);
            row.removeFromRight (6);
            row.removeFromLeft (MeterRow::labelWidth + 6);
            return row.withSizeKeepingCentre (row.getWidth(), 11);
        };
        sibRow = inside.removeFromTop (MeterRow::height);
        sibilanceMeter.setBounds (meterRow (sibRow, sibReadout));
        inside.removeFromTop (6);
        grRow = inside.removeFromTop (MeterRow::height);
        grMeter = meterRow (grRow, grReadout);
        inside.removeFromTop (6);
        ticks = inside.removeFromTop (9).withTrimmedLeft (MeterRow::labelWidth + 6).withTrimmedRight (MeterRow::readoutWidth + 6);
        area.removeFromTop (4);
        faderStrip = area;
        faders.setBounds (area.withTrimmedLeft (2).withTrimmedRight (2).withTrimmedTop (8).withTrimmedBottom (10));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (sibReadout.contains (e.getPosition()))
            sibilance.clearPeaks();
        else if (grReadout.contains (e.getPosition()))
            maximumReduction = 0;
        else
            return;
        repaint (consonantStrip);
    }

    juce::String getTooltip() override
    {
        const auto p = getMouseXYRelative();
        if (sibReadout.contains (p) || grReadout.contains (p))
            return "Peak since last click";
        if (grMeter.contains (p))
            return "How far the consonant band is turned down (0 to -24 dB)";
        if (header.contains (p) && p.x > header.getCentreX())
            return "Only the band above this frequency is limited";
        return {};
    }

protected:
    void tick() override
    {
        constexpr float fall = 20.0f * (float) meterInterval;   // 20 dB per second
        const auto readings = deEsser.takeReadings();
        const auto oldSibilance = sibilance;
        const float oldLeft = reductionLeft, oldRight = reductionRight, oldMaximum = maximumReduction;
        sibilance.update (readings.sibilanceLeft, readings.sibilanceRight, meterInterval);
        reductionLeft = -std::max (-readings.reductionLeft, -reductionLeft - fall);
        reductionRight = -std::max (-readings.reductionRight, -reductionRight - fall);
        maximumReduction = std::min ({ maximumReduction, readings.reductionLeft, readings.reductionRight });
        if (sibilance != oldSibilance || reductionLeft != oldLeft || reductionRight != oldRight
            || maximumReduction != oldMaximum)
        {
            repaint (consonantStrip);
            sibilanceMeter.repaint();
        }
        if (reductionLeft != oldLeft || reductionRight != oldRight)
            graph.repaint();
        if (deEsser.currentSampleRate() != sampleRate)
        {
            sampleRate = deEsser.currentSampleRate();
            graph.repaint();
        }
    }

    void valuesChanged() override { repaint (header); }

private:
    ChannelLabel channelLabel;
    MeterStrip meters;
    BandGraph graph;
    SibilanceMeter sibilanceMeter;
    LitButton linkButton, listenButton;
    FaderRow faders;
    juce::Rectangle<int> header, graphStrip, consonantStrip, consonantHeader, sibRow, grRow, grMeter, sibReadout,
        grReadout, ticks, faderStrip;
};

// BandGraph ---------------------------------------------------------------------------

BandGraph::BandGraph (DeEsserEditor& e) : editor (e) {}

void BandGraph::paint (juce::Graphics& g)
{
    const float width = (float) getWidth(), height = (float) getHeight();
    juce::Path clip;
    clip.addRoundedRectangle (getLocalBounds().toFloat(), 2.0f);
    g.reduceClipRegion (clip);
    g.setColour (Palette::well);
    g.fillAll();

    // Grid.
    g.setFont (monoFont (7.0f, false));
    for (double db : { 0.0, -6.0, -12.0, -18.0 })
    {
        const float yy = y (db, height);
        g.setColour (juce::Colours::white.withAlpha (db == 0 ? 0.3f : 0.12f));
        g.fillRect (juce::Rectangle<float> (0, yy, width, 0.5f));
        if (db < 0)
        {
            g.setColour (juce::Colours::white.withAlpha (0.4f));
            g.drawText (fx::format ("%.0f", db), juce::Rectangle<float> (3, yy - 10, 30, 9), juce::Justification::bottomLeft, false);
        }
    }
    for (auto [frequency, name] : { std::pair<double, const char*> { 1000, "1k" }, { 2000, "2k" }, { 5000, "5k" }, { 10000, "10k" } })
    {
        const float xx = x (frequency, width);
        g.setColour (juce::Colours::white.withAlpha (0.12f));
        g.fillRect (juce::Rectangle<float> (xx, 0, 0.5f, height));
        g.setColour (juce::Colours::white.withAlpha (0.4f));
        g.drawText (name, juce::Rectangle<float> (xx + 2, height - 11, 30, 9), juce::Justification::bottomLeft, false);
    }

    // The consonant band and FREQ.
    const double frequency = editor.value (fx::DeEsserParameter::frequency);
    const float split = x (frequency, width);
    g.setColour (Colours::reduction.withAlpha (0.1f));
    g.fillRect (juce::Rectangle<float> (split, 0, width - split, height));
    g.setColour (Colours::reduction.withAlpha (0.9f));
    for (float yy = 0; yy < height; yy += 5)
        g.fillRect (juce::Rectangle<float> (split - 0.5f, yy, 1, std::min (3.0f, height - yy)));

    // Response with the current reduction.
    constexpr int points = 160;
    const double gain = editor.graphGain();
    juce::Path curve, fill;
    const float zero = y (0, height);
    fill.startNewSubPath (0, zero);
    for (int i = 0; i <= points; ++i)
    {
        const float xx = width * (float) i / points;
        const double f = lowFrequency * std::pow (highFrequency / lowFrequency, (double) i / points);
        const double response = fx::DeEsserCrossover::response (f, frequency, gain, editor.sampleRate);
        const juce::Point<float> point (xx, y (20 * std::log10 (std::max (response, 1e-6)), height));
        if (i == 0)
            curve.startNewSubPath (point);
        else
            curve.lineTo (point);
        fill.lineTo (point);
    }
    fill.lineTo (width, zero);
    fill.closeSubPath();
    if (gain < 1)
    {
        g.setColour (Colours::reduction.withAlpha (0.55f));
        g.fillPath (fill);
    }
    g.setColour (juce::Colours::white.withAlpha (0.9f));
    g.strokePath (curve, juce::PathStrokeType (1.5f));

    // Captions.
    g.setFont (font (8.0f));
    g.setColour (Colours::reduction);
    g.drawText (fx::format ("%.2f kHz", frequency / 1000), juce::Rectangle<float> (std::min (split + 3, width - 46), 3, 60, 10),
                juce::Justification::topLeft, false);
    if (editor.value (fx::DeEsserParameter::listen) >= 0.5f)
    {
        g.setColour (Colours::listen);
        g.drawText ("LISTEN", juce::Rectangle<float> (width - 64, height - 13, 60, 10), juce::Justification::bottomRight, false);
    }
}

void BandGraph::mouseDown (const juce::MouseEvent& e)
{
    dragStart.reset();
    resetting = e.mods.isAltDown();
    if (resetting)
        editor.reset (fx::DeEsserParameter::frequency);
}

void BandGraph::mouseDrag (const juce::MouseEvent& e)
{
    if (resetting)
        return;
    const int dx = e.getDistanceFromDragStartX();
    if (! dragStart.has_value())
    {
        if (dx == 0)
            return;
        dragStart = editor.value (fx::DeEsserParameter::frequency);
    }
    const double fine = e.mods.isCtrlDown() ? 0.15 : 1.0;
    const double octaves = (double) dx / std::max (1, getWidth()) * std::log2 (highFrequency / lowFrequency) * fine;
    editor.set (fx::DeEsserParameter::frequency, (float) (*dragStart * std::pow (2.0, octaves)));
}

// SibilanceMeter ----------------------------------------------------------------------

SibilanceMeter::SibilanceMeter (DeEsserEditor& e) : editor (e) {}

void SibilanceMeter::paint (juce::Graphics& g)
{
    const float width = (float) getWidth();
    const float barHeight = ((float) getHeight() - 1) / 2;
    const float mark = (float) SibilanceScale::fraction (editor.value (fx::DeEsserParameter::threshold)) * width;
    auto bar = [&] (float y, float level, float hold)
    {
        const juce::Rectangle<float> b (0, y, width, barHeight);
        g.setColour (Palette::well);
        g.fillRect (b);
        const float length = (float) SibilanceScale::fractionForLevel (level) * width;
        g.setColour (Colours::level);
        g.fillRect (b.withWidth (std::min (length, mark)));
        if (length > mark)
        {
            g.setColour (Colours::reduction);
            g.fillRect (juce::Rectangle<float> (mark, y, length - mark, barHeight));
        }
        const float holdPosition = (float) SibilanceScale::fractionForLevel (hold) * width;
        if (holdPosition > 0)
        {
            g.setColour (juce::Colours::white.withAlpha (0.9f));
            g.fillRect (juce::Rectangle<float> (std::max (0.0f, holdPosition - 1), y, 1, barHeight));
        }
    };
    bar (0, editor.sibilance.left, editor.sibilance.holdLeft);
    bar (barHeight + 1, editor.sibilance.right, editor.sibilance.holdRight);
    g.setColour (Colours::reduction);
    g.fillRect (juce::Rectangle<float> (juce::jlimit (0.0f, width - 2, mark - 1), 0, 2, (float) getHeight()));
}

void SibilanceMeter::mouseDown (const juce::MouseEvent& e)
{
    dragStart.reset();
    resetting = e.mods.isAltDown();
    if (resetting)
        editor.reset (fx::DeEsserParameter::threshold);
}

void SibilanceMeter::mouseDrag (const juce::MouseEvent& e)
{
    if (resetting)
        return;
    const int dx = e.getDistanceFromDragStartX();
    if (! dragStart.has_value())
    {
        if (dx == 0)
            return;
        dragStart = editor.value (fx::DeEsserParameter::threshold);
    }
    const double fine = e.mods.isCtrlDown() ? 0.15 : 1.0;
    const double db = (double) dx / std::max (1, getWidth()) * -SibilanceScale::floor * fine;
    editor.set (fx::DeEsserParameter::threshold, (float) (*dragStart + db));
}
} // namespace

juce::AudioProcessorEditor* makeDeEsserEditor (BuiltInProcessor& p) { return new DeEsserEditor (p); }
} // namespace mydaw::fxui
