// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyChannelStrip's editor, 300 × 464 (MyChannelStripEditor.swift,
// ChannelStripControls.swift, ChannelStripGraphs.swift,
// ChannelStripDisplay.swift, ChannelStripAnalyzer.swift): header, channel
// name, IN meter, the EQ and compressor sections in signal order (each with
// its ON switch on top), output gain, OUT meter.
//
// The Mac's keys on the graphs: ⇧ (fine) stays Shift, ⌥ (Q / knee) is Alt,
// ⌘-click (gain to 0 dB) is Ctrl-click.

#include "Editors.h"
#include "MyFXEditor.h"
#include "../MyChannelStrip.h"
#include "../../Views/Theme.h"

#include <juce_dsp/juce_dsp.h>

namespace mydaw::fxui
{
namespace
{
using fx::ChannelStripBandField;
using fx::ChannelStripFilterType;
namespace CSP = fx::ChannelStripParameter;

namespace Colours
{
const juce::Colour curve = rgb (0.35, 0.85, 0.55);
const juce::Colour compCurve = rgb (0.45, 0.75, 0.98);
const juce::Colour selection = rgb (1, 0.8, 0.2);
const juce::Colour reduction = rgb (1, 0.55, 0.15);
const juce::Colour switchOn = rgb (0.3, 0.8, 0.45);
const juce::Colour grid = juce::Colours::white.withAlpha (0.10f);
const juce::Colour gridLabel = juce::Colours::white.withAlpha (0.38f);
const juce::Colour gray { 0xff8e8e93 };   // SwiftUI .gray (dark mode)

juce::Colour band (int index)
{
    switch (index)
    {
        case 0: return rgb (0.75, 0.45, 1);
        case 1: return rgb (0.25, 0.82, 0.95);
        case 2: return rgb (0.45, 0.88, 0.45);
        default: return rgb (1, 0.62, 0.2);
    }
}
} // namespace Colours

/** Knob travel: logarithmic for frequencies, Q, ratio and times; linear for the rest. */
namespace Taper
{
bool isLogarithmic (int address)
{
    if (address < CSP::eqOn)
    {
        const auto field = (ChannelStripBandField) (address % 10);
        return field == ChannelStripBandField::frequency || field == ChannelStripBandField::q;
    }
    return address == CSP::compRatio || address == CSP::compAttack || address == CSP::compRelease;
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
    const double v = isLogarithmic (parameter.address) ? low * std::pow (high / low, f) : low + f * (high - low);
    return parameter.clamp ((float) v);
}
} // namespace Taper

/** Half-octave band levels from 20 Hz to 20 kHz by FFT (Hann window), where a
    full-scale sine reads about 0 dB in its band. */
class Spectrum
{
public:
    static constexpr int order = 12, size = 1 << order, bandCount = 20;
    static constexpr double lowestFrequency = 20;
    static double bandEdge (int index) { return lowestFrequency * std::pow (2.0, index / 2.0); }
    static double bandCentre (int index) { return lowestFrequency * std::pow (2.0, (index + 0.5) / 2.0); }

    Spectrum() : fft (order), window ((size_t) size), data ((size_t) size * 2)
    {
        // vDSP_hann_window with vDSP_HANN_DENORM: 0.5 (1 - cos (2 pi i / N)).
        for (int i = 0; i < size; ++i)
            window[(size_t) i] = 0.5f * (1.0f - std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) size));
    }

    std::array<float, bandCount> bands (const fx::ChannelStripAnalysisRing& ring, double sampleRate)
    {
        std::fill (data.begin(), data.end(), 0.0f);
        ring.copyLatest (data.data(), size);
        for (int i = 0; i < size; ++i)
            data[(size_t) i] *= window[(size_t) i];
        fft.performFrequencyOnlyForwardTransform (data.data(), true);
        // |X|^2: a Hann-windowed sine of amplitude 1 spreads (N/4)^2 x 1.5 over its bins.
        const float scale = 1.0f / ((float) size * (float) size / 16.0f * 1.5f);
        const double binWidth = sampleRate / size;
        std::array<float, bandCount> levels;
        levels.fill (-120.0f);
        for (int band = 0; band < bandCount; ++band)
        {
            int first = (int) std::ceil (bandEdge (band) / binWidth);
            int last = (int) std::ceil (bandEdge (band + 1) / binWidth) - 1;
            if (last < first)
            {
                // Narrower than a bin: the nearest one.
                first = (int) std::round (bandCentre (band) / binWidth);
                last = first;
            }
            first = std::max (first, 1);   // DC and Nyquist are not shown
            last = std::min (last, size / 2 - 1);
            if (first > last)
                continue;
            float sum = 0;
            for (int bin = first; bin <= last; ++bin)
                sum += data[(size_t) bin] * data[(size_t) bin];
            levels[(size_t) band] = 10 * std::log10 (std::max (sum * scale, 1e-12f));
        }
        return levels;
    }

private:
    juce::dsp::FFT fft;
    std::vector<float> window, data;
};

class ChannelStripEditor;

void drawPower (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, float size)
{
    Theme::icon (g, 0xE7E8, r, c, size);   // Segoe MDL2 "PowerButton"
}

/** Name, a small knob and its value (double-click to type). Vertical drag,
    Ctrl for fine steps, Alt-click for the default. */
class Knob : public Control
{
public:
    static constexpr float diameter = 18;

    Knob (Editor& e, std::function<int()> a, juce::Colour t = Colours::compCurve) : editor (e), address (std::move (a)), tint (t)
    {
        valueField.fontSize = 8.5f;
        valueField.onCommit = [this] (const juce::String& text)
        {
            if (auto typed = editor.parameter (address()).valueFromString (text))
                editor.set (address(), *typed);
        };
        addAndMakeVisible (valueField);
        refresh();
    }

    std::function<juce::Colour()> tintFor;

    void resized() override { valueField.setBounds (0, 28, getWidth(), 10); }

    void refresh() override
    {
        valueField.show (editor.parameter (address()).displayString (editor.value (address())));
        repaint();
    }

    juce::String getTooltip() override
    {
        return dialArea().expanded (6).contains (getMouseXYRelative().toFloat())
                   ? juce::String ("Drag; Ctrl-drag for fine steps; Alt-click for the default")
                   : juce::String();
    }

    void paint (juce::Graphics& g) override
    {
        const auto& parameter = editor.parameter (address());
        g.setColour (Palette::heading);
        g.setFont (font (7.5f));
        g.drawText (parameter.displayName, 0, 0, getWidth(), 8, juce::Justification::centred, false);

        const auto dial = dialArea();
        const auto centre = dial.getCentre();
        const float f = (float) juce::jlimit (0.0, 1.0, Taper::fraction (parameter, editor.value (address())));
        juce::ColourGradient body (rgb (0.24, 0.24, 0.24), 0, dial.getY() + 3, rgb (0.1, 0.1, 0.1), 0, dial.getBottom() - 3, false);
        g.setGradientFill (body);
        g.fillEllipse (dial.reduced (3));
        const float start = juce::MathConstants<float>::pi * 1.25f;   // 225°: bottom left
        const float sweep = juce::MathConstants<float>::pi * 1.5f;
        juce::Path track, lit;
        track.addCentredArc (centre.x, centre.y, diameter / 2, diameter / 2, 0, start, start + sweep, true);
        g.setColour (Palette::well);
        g.strokePath (track, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (f > 0)
        {
            lit.addCentredArc (centre.x, centre.y, diameter / 2, diameter / 2, 0, start, start + sweep * f, true);
            g.setColour (tintFor ? tintFor() : tint);
            g.strokePath (lit, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        juce::Path pointer;
        pointer.addRoundedRectangle (-0.75f, -diameter * 0.35f, 1.5f, diameter * 0.3f, 0.75f);
        g.setColour (juce::Colours::white.withAlpha (0.9f));
        g.fillPath (pointer, juce::AffineTransform::rotation (juce::degreesToRadians (-135.0f + 270.0f * f)).translated (centre));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragStart.reset();
        active = dialArea().expanded (6).contains (e.position);
        resetting = active && e.mods.isAltDown();
        if (resetting)
            editor.reset (address());
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! active || resetting)
            return;
        const int dy = e.getDistanceFromDragStartY();
        const auto& parameter = editor.parameter (address());
        if (! dragStart.has_value())
        {
            if (dy == 0)
                return;
            dragStart = Taper::fraction (parameter, editor.value (address()));
        }
        const double fine = e.mods.isCtrlDown() ? 0.15 : 1.0;
        editor.set (address(), Taper::value (parameter, juce::jlimit (0.0, 1.0, *dragStart - dy / 140.0 * fine)));
    }

private:
    Editor& editor;
    std::function<int()> address;
    juce::Colour tint;
    EditableValue valueField;
    std::optional<double> dragStart;
    bool active = false, resetting = false;

    juce::Rectangle<float> dialArea() const { return { (float) getWidth() / 2 - diameter / 2, 9, diameter, diameter }; }
};

/** A small lit push button (8 pt bold), green when on. */
void styleButton (LitButton& b, juce::Colour tint = Colours::switchOn)
{
    b.fontSize = 8.0f;
    b.litColour = tint;
}

/** Frequency and level axes of the EQ graph. */
struct EQScale
{
    static constexpr double lowest = 20, highest = 20000, range = 18;
    float width, height;
    static constexpr float inset = 6;

    float x (double frequency) const { return width * (float) (std::log (frequency / lowest) / std::log (highest / lowest)); }
    double frequency (float xx) const { return lowest * std::pow (highest / lowest, (double) xx / std::max (width, 1.0f)); }
    float y (double decibels) const
    {
        const double clamped = juce::jlimit (-range - 2, range + 2, decibels);
        return height / 2 - (float) (clamped / range) * (height / 2 - inset);
    }
    double decibelsPerPoint() const { return range / (double) (height / 2 - inset); }
};

/** One band's settings as the graph reads them. */
struct BandView
{
    int index = 0;
    fx::ChannelStripBandShape shape;
    bool bandOn = false;
    double frequency = 1000, gain = 0, q = 1;

    BandView (int i, const Editor& editor) : index (i)
    {
        auto value = [&] (ChannelStripBandField field) { return editor.value (CSP::band (i, field)); };
        bandOn = value (ChannelStripBandField::on) >= 0.5f;
        shape.isOn = bandOn && editor.value (CSP::eqOn) >= 0.5f;
        shape.type = (ChannelStripFilterType) juce::jlimit (0, fx::channelStripFilterTypeCount - 1,
                                                            (int) std::lround (value (ChannelStripBandField::type)));
        shape.steep = value (ChannelStripBandField::slope) >= 0.5f;
        frequency = value (ChannelStripBandField::frequency);
        gain = value (ChannelStripBandField::gain);
        q = value (ChannelStripBandField::q);
    }

    fx::ChannelStripFilterDesign design (double sampleRate) const
    {
        return { shape.type, shape.steep, frequency, gain, q, sampleRate };
    }
};

/** EQ graph: spectrum, the summed curve, and a node per band. Drag a node:
    across for frequency, up and down for gain (Q on cuts); Alt-drag or the
    wheel for Q; Shift for fine steps; double-click turns the band on or off;
    Ctrl-click sets its gain to 0 dB. */
class EQGraph : public Control
{
public:
    explicit EQGraph (ChannelStripEditor& e) : editor (e) {}
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent&) override { dragBand.reset(); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void refresh() override { repaint(); }

private:
    static constexpr float nodeRadius = 7;
    ChannelStripEditor& editor;
    std::optional<int> dragBand;
    juce::Point<float> dragStart;
    double startFrequency = 1000, startGain = 0, startQ = 1;

    EQScale scale() const { return { (float) getWidth(), (float) getHeight() }; }
    std::vector<BandView> bands() const;
    juce::Point<float> nodePosition (const BandView& band, const EQScale& s) const;
    std::optional<int> nearest (juce::Point<float> point) const;
};

/** Transfer curve, -60 to +6 dB both ways, with the threshold and ratio
    handles and a ring riding the curve at the compressor's input level. */
class CompCurve : public Control
{
public:
    static constexpr float lowest = -60, highest = 6;
    explicit CompCurve (ChannelStripEditor& e) : editor (e) {}
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent&) override { active = false; }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void refresh() override { repaint(); }

private:
    struct Settings
    {
        float threshold, ratio, knee, makeup;
        bool isOn;

        /** Off: the signal passes unchanged, so a straight 1:1 line. */
        float output (float x) const
        {
            if (! isOn)
                return x;
            return fx::ChannelStripCompressorCurve::output (x, threshold, ratio, knee) + makeup;
        }
        /** Input level of the ratio point: 0 dB, or 6 dB above a threshold near 0. */
        float ratioInput() const { return std::min (highest - 1, std::max (0.0f, threshold + 6)); }
        /** The ratio that puts the curve's output at ratioInput on target (dB, makeup included). */
        float ratioReaching (float target) const
        {
            const float x = ratioInput();
            float low = 1, high = 20;
            for (int i = 0; i < 30; ++i)
            {
                const float middle = (low + high) / 2;
                const float level = fx::ChannelStripCompressorCurve::output (x, threshold, middle, knee) + makeup;
                if (level > target)
                    low = middle;
                else
                    high = middle;
            }
            return (low + high) / 2;
        }
    };

    ChannelStripEditor& editor;
    bool active = false, isRatioPoint = false;
    juce::Point<float> start;
    double ratioOutput = 0, startThreshold = 0, startRatioFraction = 0, startKnee = 0;

    Settings settings() const;
    juce::Point<float> point (float input, float output, float side) const
    {
        const float span = highest - lowest;
        return { (input - lowest) / span * side, side - (output - lowest) / span * side };
    }
};

/** Gain reduction, 0 to -24 dB, growing down from the top. */
class ReductionMeter : public Control
{
public:
    explicit ReductionMeter (ChannelStripEditor& e) : editor (e) { setTooltip ("Gain reduction, 0 to -24 dB"); }
    void paint (juce::Graphics& g) override;

private:
    ChannelStripEditor& editor;
};

/** A section's ON switch and name above its body (dimmed while off). */
class Section : public Control
{
public:
    Section (Editor& e, int onAddress, const juce::String& title, const juce::String& subtitleText)
        : editor (e), address (onAddress), subtitle ([subtitleText] { return subtitleText; })
    {
        styleButton (onButton);
        onButton.isOn = [this] { return editor.value (address) >= 0.5f; };
        onButton.onClick = [this] { editor.set (address, editor.value (address) >= 0.5f ? 0.0f : 1.0f); };
        onButton.drawLabel = [title] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
        {
            g.setFont (font (8.0f));
            const float textWidth = juce::GlyphArrangement::getStringWidth (font (8.0f), title);
            const float total = 8 + 3 + textWidth;
            auto inner = r.withSizeKeepingCentre (total, r.getHeight());
            drawPower (g, inner.removeFromLeft (8), c, 7.0f);
            inner.removeFromLeft (3);
            g.setColour (c);
            g.drawText (title, inner, juce::Justification::centredLeft, false);
        };
        onButton.setTooltip (title + " on/off");
        addAndMakeVisible (onButton);
        addAndMakeVisible (subtitle);
        addAndMakeVisible (body);
    }

    juce::Component body;

    void paint (juce::Graphics& g) override { drawStrip (g, getLocalBounds().toFloat()); }
    void resized() override
    {
        auto area = getLocalBounds().reduced (4);
        auto header = area.removeFromTop (16).reduced (2, 0);
        onButton.setBounds (header.removeFromLeft (58));
        subtitle.setBounds (header.removeFromRight (120));
        area.removeFromTop (3);
        body.setBounds (area);
    }
    void refresh() override { body.setAlpha (editor.value (address) >= 0.5f ? 1.0f : 0.55f); }

private:
    Editor& editor;
    int address;
    LitButton onButton;
    Subtitle subtitle;
};

class ChannelStripEditor : public Editor
{
public:
    explicit ChannelStripEditor (BuiltInProcessor& p)
        : Editor (p, 300, 494), strip (static_cast<fx::ChannelStripKernel&> (kernel)), channelLabel (*this),
          inputRow ("IN", input, false, [this] { input.maximum = 0; }),
          outputRow ("OUT", output, false, [this] { output.maximum = 0; }),
          eqSection (*this, CSP::eqOn, "EQ", "4-BAND EQ"), compSection (*this, CSP::compOn, "COMP", "COMPRESSOR"),
          eqGraph (*this), compCurve (*this), reductionMeter (*this)
    {
        spectrum.fill (floor);
        sampleRate = strip.currentSampleRate();

        styleButton (orderButton);
        orderButton.offTextColour = Palette::value;
        orderButton.onClick = [this]
        {
            set (CSP::order, (float) (isEQFirst() ? fx::ChannelStripOrder::compFirst : fx::ChannelStripOrder::eqFirst));
        };
        orderButton.setTooltip ("Processing order");
        addAndMakeVisible (orderButton);
        addAndMakeVisible (channelLabel);
        addAndMakeVisible (inputRow);
        addAndMakeVisible (outputRow);
        meterViews = { &inputRow, &outputRow };

        // EQ.
        addAndMakeVisible (eqSection);
        eqSection.body.addAndMakeVisible (eqGraph);
        eqSection.body.addAndMakeVisible (bandRow);
        auto bandAddress = [this] (ChannelStripBandField field) { return [this, field] { return CSP::band (selectedBand, field); }; };
        auto bandTint = [this] { return Colours::band (selectedBand); };
        styleButton (bandOn);
        bandOn.isOn = [this] { return value (CSP::band (selectedBand, ChannelStripBandField::on)) >= 0.5f; };
        bandOn.onClick = [this]
        {
            const int a = CSP::band (selectedBand, ChannelStripBandField::on);
            set (a, value (a) >= 0.5f ? 0.0f : 1.0f);
        };
        bandOn.drawLabel = [] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c) { drawPower (g, r, c, 8.0f); };
        bandOn.setTooltip ("Band on/off");
        styleButton (bandNumber);
        bandNumber.onClick = [this] { selectBand ((selectedBand + 1) % CSP::bandCount); };
        bandNumber.drawLabel = [this] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour)
        {
            g.setColour (Colours::band (selectedBand));
            g.setFont (font (9.0f));
            g.drawText (juce::String (selectedBand + 1), r, juce::Justification::centred, false);
        };
        bandNumber.setTooltip ("Next band");
        bandGain = std::make_unique<Knob> (*this, bandAddress (ChannelStripBandField::gain));
        bandFrequency = std::make_unique<Knob> (*this, bandAddress (ChannelStripBandField::frequency));
        bandQ = std::make_unique<Knob> (*this, bandAddress (ChannelStripBandField::q));
        for (auto* k : { bandGain.get(), bandFrequency.get(), bandQ.get() })
        {
            k->tintFor = bandTint;
            bandRow.addAndMakeVisible (*k);
        }
        for (int i = 0; i < 2; ++i)
        {
            auto& b = slopeButtons[i];
            styleButton (b);
            b.title = i == 0 ? "12" : "24";
            b.litColour = Colours::band (0);
            b.isOn = [this, i] { return (value (CSP::band (selectedBand, ChannelStripBandField::slope)) >= 0.5f) == (i == 1); };
            b.onClick = [this, i] { set (CSP::band (selectedBand, ChannelStripBandField::slope), (float) i); };
            b.setTooltip ("Cut slope");
            slope.addAndMakeVisible (b);
        }
        bandRow.addChildComponent (slope);
        for (int i = 0; i < fx::channelStripFilterTypeCount; ++i)
        {
            auto& b = typeButtons[i];
            const auto type = (ChannelStripFilterType) i;
            b.isOn = [this, i] { return (int) std::lround (value (CSP::band (selectedBand, ChannelStripBandField::type))) == i; };
            b.offTextColour = Palette::value;
            b.onClick = [this, i] { set (CSP::band (selectedBand, ChannelStripBandField::type), (float) i); };
            b.drawLabel = [type] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
            {
                g.setColour (c);
                g.strokePath (typeIcon (type, r.withSizeKeepingCentre (12, 8)), juce::PathStrokeType (1.3f));
            };
            b.setTooltip (fx::channelStripFilterTypeName (type));
            bandRow.addAndMakeVisible (b);
        }
        bandRow.addAndMakeVisible (bandOn);
        bandRow.addAndMakeVisible (bandNumber);

        // Compressor.
        addAndMakeVisible (compSection);
        compSection.body.addAndMakeVisible (compCurve);
        compSection.body.addAndMakeVisible (reductionMeter);
        for (int address : { CSP::compThreshold, CSP::compRatio, CSP::compKnee, CSP::compAttack, CSP::compRelease,
                             CSP::compMakeup, CSP::compMix })
        {
            compKnobs.push_back (std::make_unique<Knob> (*this, [address] { return address; }));
            compSection.body.addAndMakeVisible (*compKnobs.back());
        }
        auto toggle = [this] (LitButton& b, int address, const char* tip)
        {
            styleButton (b, Colours::compCurve);
            b.title = parameter (address).displayName;
            b.isOn = [this, address] { return value (address) >= 0.5f; };
            b.onClick = [this, address] { set (address, value (address) >= 0.5f ? 0.0f : 1.0f); };
            b.setTooltip (tip);
            compSection.body.addAndMakeVisible (b);
        };
        toggle (autoMakeup, CSP::compAutoMakeup, "Adds the makeup gain the threshold and ratio take away");
        toggle (link, CSP::compLink, "One gain reduction for both channels, from the louder");

        // Stereo.
        auto stereoToggle = [this] (LitButton& b, int address, juce::Colour tint, const juce::String& tip)
        {
            styleButton (b, tint);
            b.title = parameter (address).displayName;
            b.isOn = [this, address] { return value (address) >= 0.5f; };
            b.onClick = [this, address] { set (address, value (address) >= 0.5f ? 0.0f : 1.0f); };
            b.setTooltip (tip);
            addAndMakeVisible (b);
        };
        const auto swapName = parameter (CSP::swap).displayName;
        stereoToggle (phaseLeft, CSP::phaseLeft, Colours::reduction, "Invert the left channel's phase (before " + swapName + ")");
        stereoToggle (phaseRight, CSP::phaseRight, Colours::reduction, "Invert the right channel's phase (before " + swapName + ")");
        stereoToggle (swapSides, CSP::swap, Colours::compCurve, "Swap left and right");
        widthFader.fraction = [this] { return Taper::fraction (parameter (CSP::width), value (CSP::width)); };
        widthFader.onChange = [this] (double f) { set (CSP::width, Taper::value (parameter (CSP::width), f)); };
        widthFader.onReset = [this] { reset (CSP::width); };
        widthFader.detent = 0.5;
        widthFader.setTooltip ("0 % mono, 100 % as recorded, 200 % wider; Alt-click or double-click for 100 %");
        widthValue.onCommit = [this] (const juce::String& text)
        {
            if (auto typed = parameter (CSP::width).valueFromString (text))
                set (CSP::width, *typed);
        };
        addAndMakeVisible (widthFader);
        addAndMakeVisible (widthValue);

        // Output.
        gainFader.fraction = [this] { return Taper::fraction (parameter (CSP::outputGain), value (CSP::outputGain)); };
        gainFader.onChange = [this] (double f)
        {
            float gain = Taper::value (parameter (CSP::outputGain), f);
            // Settle on exactly 0 dB near it: unity gain costs nothing.
            if (std::abs (gain) < 0.3f)
                gain = 0;
            set (CSP::outputGain, gain);
        };
        gainFader.onReset = [this] { reset (CSP::outputGain); };
        gainFader.setTooltip ("Output gain, +/-24 dB; Alt-click or double-click for 0 dB");
        gainValue.onCommit = [this] (const juce::String& text)
        {
            if (auto typed = parameter (CSP::outputGain).valueFromString (text))
                set (CSP::outputGain, *typed);
        };
        addAndMakeVisible (gainFader);
        addAndMakeVisible (gainValue);

        valuesChanged();
        refreshControls();
    }

    ~ChannelStripEditor() override { strip.isAnalysing = false; }

    fx::ChannelStripKernel& strip;
    int selectedBand = 0;
    static constexpr float floor = -120;
    std::array<float, Spectrum::bandCount> spectrum;
    float reduction = 0, detector = floor;
    int activeBands = 0;
    double sampleRate = 48000;

    void selectBand (int band)
    {
        selectedBand = band;
        refreshControls();
    }

    static juce::Path typeIcon (ChannelStripFilterType type, juce::Rectangle<float> r)
    {
        const float w = r.getWidth(), h = r.getHeight(), x = r.getX(), y = r.getY();
        juce::Path p;
        switch (type)
        {
            case ChannelStripFilterType::lowCut:
                p.startNewSubPath (x, y + h);
                p.quadraticTo (x + w * 0.3f, y + h * 0.3f, x + w * 0.45f, y + h * 0.3f);
                p.lineTo (x + w, y + h * 0.3f);
                break;
            case ChannelStripFilterType::highCut:
                p.startNewSubPath (x, y + h * 0.3f);
                p.lineTo (x + w * 0.55f, y + h * 0.3f);
                p.quadraticTo (x + w * 0.7f, y + h * 0.3f, x + w, y + h);
                break;
            case ChannelStripFilterType::lowShelf:
                p.startNewSubPath (x, y + h * 0.15f);
                p.lineTo (x + w * 0.3f, y + h * 0.15f);
                p.lineTo (x + w * 0.65f, y + h * 0.75f);
                p.lineTo (x + w, y + h * 0.75f);
                break;
            case ChannelStripFilterType::highShelf:
                p.startNewSubPath (x, y + h * 0.75f);
                p.lineTo (x + w * 0.35f, y + h * 0.75f);
                p.lineTo (x + w * 0.7f, y + h * 0.15f);
                p.lineTo (x + w, y + h * 0.15f);
                break;
            case ChannelStripFilterType::bell:
                p.startNewSubPath (x, y + h * 0.8f);
                p.lineTo (x + w * 0.2f, y + h * 0.8f);
                p.quadraticTo (x + w * 0.38f, y + h * 0.1f, x + w * 0.5f, y + h * 0.1f);
                p.quadraticTo (x + w * 0.62f, y + h * 0.1f, x + w * 0.8f, y + h * 0.8f);
                p.lineTo (x + w, y + h * 0.8f);
                break;
        }
        return p;
    }

    void paint (juce::Graphics& g) override
    {
        Editor::paint (g);
        g.setColour (juce::Colours::white.withAlpha (0.75f));
        g.setFont (font (11.0f));
        g.drawText ("MyChannelStrip", header, juce::Justification::centredLeft, false);
        g.setColour (Palette::heading);
        g.setFont (font (8.0f));
        drawStrip (g, stereoRow.toFloat());
        g.setColour (Palette::heading);
        g.drawText ("WIDTH", stereoRow.withTrimmedLeft (108).withWidth (34), juce::Justification::centredLeft, false);
        fillWell (g, widthValue.getBounds().toFloat());
        g.setColour (Palette::heading);
        g.drawText ("GAIN", outputRow_.withWidth (MeterRow::labelWidth), juce::Justification::centredLeft, false);
        fillWell (g, gainValue.getBounds().toFloat());
    }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedLeft (8).withTrimmedRight (8).withTrimmedTop (4).withTrimmedBottom (8);
        header = area.removeFromTop (20).reduced (2, 0);
        orderButton.setBounds (header.withLeft (header.getRight() - 64).withSizeKeepingCentre (64, 16));
        area.removeFromTop (4);
        channelLabel.setBounds (area.removeFromTop (ChannelLabel::height));
        area.removeFromTop (4);
        inputRow.setBounds (area.removeFromTop (MeterRow::height));
        area.removeFromTop (4);
        auto eqArea = [&] { eqSection.setBounds (area.removeFromTop (4 + 16 + 3 + 122 + 3 + 40 + 4)); };
        auto compArea = [&] { compSection.setBounds (area.removeFromTop (4 + 16 + 3 + 116 + 4)); };
        if (isEQFirst())
        {
            eqArea();
            area.removeFromTop (4);
            compArea();
        }
        else
        {
            compArea();
            area.removeFromTop (4);
            eqArea();
        }
        area.removeFromTop (4);
        stereoRow = area.removeFromTop (26);
        {
            auto row = stereoRow.reduced (4, 5);
            phaseLeft.setBounds (row.removeFromLeft (28));
            row.removeFromLeft (4);
            phaseRight.setBounds (row.removeFromLeft (28));
            row.removeFromLeft (4);
            swapSides.setBounds (row.removeFromLeft (32));
            row.removeFromLeft (8 + 28 + 4);
            widthValue.setBounds (row.removeFromRight (40).withSizeKeepingCentre (40, 14));
            row.removeFromRight (4);
            widthFader.setBounds (row);
        }
        area.removeFromTop (4);
        outputRow_ = area.removeFromTop (18);
        {
            auto row = outputRow_;
            row.removeFromLeft (MeterRow::labelWidth + 6);
            gainValue.setBounds (row.removeFromRight (MeterRow::readoutWidth + 8).withSizeKeepingCentre (MeterRow::readoutWidth + 8, 14));
            row.removeFromRight (6);
            gainFader.setBounds (row.withSizeKeepingCentre (row.getWidth(), 16));
        }
        area.removeFromTop (4);
        outputRow.setBounds (area.removeFromTop (MeterRow::height));
        layoutEQ();
        layoutComp();
    }

protected:
    void valuesChanged() override
    {
        orderButton.title = juce::String::fromUTF8 (isEQFirst() ? "EQ \xe2\x96\xb8 COMP" : "COMP \xe2\x96\xb8 EQ");
        refreshGain();
        if (shownEQFirst != isEQFirst())
        {
            shownEQFirst = isEQFirst();
            resized();
        }
    }

    void tick() override
    {
        strip.isAnalysing = true;
        constexpr float fall = 20.0f * (float) meterInterval;
        const auto readings = strip.takeReadings();
        const float newReduction = std::min (readings.reduction, std::min (0.0f, reduction + fall));
        const float level = readings.detector > 0 ? 20 * std::log10 (readings.detector) : floor;
        const float newDetector = std::max (level, std::max (floor, detector - fall));
        const double rate = strip.currentSampleRate();
        const auto measured = analyser.bands (strip.analysis, rate);
        auto newSpectrum = spectrum;
        for (int band = 0; band < Spectrum::bandCount; ++band)
        {
            const float tilt = (float) (3 * std::log2 (Spectrum::bandCentre (band) / 1000));
            newSpectrum[(size_t) band] = std::max (measured[(size_t) band] + tilt, newSpectrum[(size_t) band] - fall);
        }
        const bool graphChanged = newSpectrum != spectrum || readings.activeBands != activeBands || rate != sampleRate;
        const bool compChanged = newReduction != reduction || newDetector != detector;
        spectrum = newSpectrum;
        activeBands = readings.activeBands;
        sampleRate = rate;
        reduction = newReduction;
        detector = newDetector;
        if (graphChanged)
            eqGraph.repaint();
        if (compChanged)
        {
            compCurve.repaint();
            reductionMeter.repaint();
        }
    }

    void hiddenTick() override { strip.isAnalysing = false; }

public:
    void refreshBandRow()
    {
        const auto type = (ChannelStripFilterType) juce::jlimit (
            0, fx::channelStripFilterTypeCount - 1, (int) std::lround (value (CSP::band (selectedBand, ChannelStripBandField::type))));
        const auto tint = Colours::band (selectedBand);
        bandOn.litColour = tint;
        for (auto& b : slopeButtons)
            b.litColour = tint;
        for (auto& b : typeButtons)
            b.litColour = tint;
        slope.setVisible (fx::isCut (type));
        bandGain->setVisible (! fx::isCut (type));
        bandRow.setAlpha (value (CSP::band (selectedBand, ChannelStripBandField::on)) >= 0.5f ? 1.0f : 0.6f);
    }

private:
    Spectrum analyser;
    LitButton orderButton;
    ChannelLabel channelLabel;
    MeterRow inputRow, outputRow;
    Section eqSection, compSection;
    EQGraph eqGraph;
    CompCurve compCurve;
    ReductionMeter reductionMeter;

    /** Refreshes the band row's own state with the other controls. */
    class BandRow : public Control
    {
    public:
        explicit BandRow (ChannelStripEditor& e) : editor (e) {}
        void refresh() override { editor.refreshBandRow(); }
        void paint (juce::Graphics& g) override
        {
            // The slope switch's captions.
            if (! editor.slope.isVisible())
                return;
            const auto r = editor.slope.getBounds();
            g.setColour (Palette::heading);
            g.setFont (font (7.5f));
            g.drawText ("SLOPE", r.getX(), r.getY(), r.getWidth(), 9, juce::Justification::centred, false);
            g.setFont (font (7.0f, false));
            g.drawText ("dB/oct", r.getX(), r.getBottom() - 9, r.getWidth(), 9, juce::Justification::centred, false);
        }

    private:
        ChannelStripEditor& editor;
    };

    BandRow bandRow { *this };
    LitButton bandOn, bandNumber;
    std::unique_ptr<Knob> bandGain, bandFrequency, bandQ;
    juce::Component slope;
    LitButton slopeButtons[2];
    LitButton typeButtons[fx::channelStripFilterTypeCount];
    std::vector<std::unique_ptr<Knob>> compKnobs;
    LitButton autoMakeup, link;
    HorizontalFader gainFader;
    EditableValue gainValue;
    LitButton phaseLeft, phaseRight, swapSides;
    HorizontalFader widthFader;
    EditableValue widthValue;
    juce::Rectangle<int> header, stereoRow, outputRow_;
    std::optional<bool> shownEQFirst;

    bool isEQFirst() const { return value (CSP::order) < 0.5f; }

    void refreshGain()
    {
        gainValue.show (parameter (CSP::outputGain).displayString (value (CSP::outputGain)) + " dB");
        widthValue.show (parameter (CSP::width).displayString (value (CSP::width)));
    }

    void layoutEQ()
    {
        auto body = eqSection.body.getLocalBounds();
        eqGraph.setBounds (body.removeFromTop (122));
        body.removeFromTop (3);
        bandRow.setBounds (body.removeFromTop (40));
        auto row = bandRow.getLocalBounds();
        auto column = row.removeFromLeft (20).reduced (0, 1);
        bandOn.setBounds (column.removeFromTop ((column.getHeight() - 4) / 2));
        column.removeFromTop (4);
        bandNumber.setBounds (column);
        row.removeFromLeft (4);
        const auto gainSlot = row.removeFromLeft (44);
        bandGain->setBounds (gainSlot);
        slope.setBounds (gainSlot);
        slopeButtons[0].setBounds (0, 11, 21, 15);
        slopeButtons[1].setBounds (23, 11, 21, 15);
        row.removeFromLeft (4);
        bandFrequency->setBounds (row.removeFromLeft (44));
        row.removeFromLeft (4);
        bandQ->setBounds (row.removeFromLeft (44));
        row.removeFromLeft (4);
        for (auto& b : typeButtons)
        {
            b.setBounds (row.removeFromLeft (20).withSizeKeepingCentre (20, 24));
            row.removeFromLeft (2);
        }
    }

    void layoutComp()
    {
        auto body = compSection.body.getLocalBounds();
        compCurve.setBounds (body.removeFromLeft (116).withHeight (116));
        body.removeFromLeft (5);
        reductionMeter.setBounds (body.removeFromLeft (7).withHeight (116));
        body.removeFromLeft (5);
        const int knobWidth = body.getWidth() / 3;
        for (int i = 0; i < 6; ++i)
            compKnobs[(size_t) i]->setBounds (body.getX() + (i % 3) * knobWidth, body.getY() + (i / 3) * 38, knobWidth, 38);
        auto last = juce::Rectangle<int> (body.getX(), body.getY() + 76, body.getWidth(), 38);
        compKnobs[6]->setBounds (last.removeFromRight (44));
        last.removeFromRight (6);
        last.removeFromLeft (4);
        auto buttons = last.withSizeKeepingCentre (last.getWidth(), 34);
        autoMakeup.setBounds (buttons.removeFromTop (15));
        buttons.removeFromTop (4);
        link.setBounds (buttons.removeFromTop (15));
    }

};

// EQGraph -----------------------------------------------------------------------------

std::vector<BandView> EQGraph::bands() const
{
    std::vector<BandView> list;
    for (int i = 0; i < CSP::bandCount; ++i)
        list.emplace_back (i, editor);
    return list;
}

juce::Point<float> EQGraph::nodePosition (const BandView& band, const EQScale& s) const
{
    const double level = fx::isCut (band.shape.type) ? band.design (editor.sampleRate).decibels (band.frequency, editor.sampleRate)
                                                     : band.gain;
    return { s.x (band.frequency), s.y (level) };
}

std::optional<int> EQGraph::nearest (juce::Point<float> point) const
{
    const auto s = scale();
    std::optional<int> best;
    float bestDistance = nodeRadius + 5;
    for (const auto& band : bands())
    {
        const float d = nodePosition (band, s).getDistanceFrom (point);
        if (d <= bestDistance && (! best.has_value() || d < bestDistance))
        {
            best = band.index;
            bestDistance = d;
        }
    }
    return best;
}

void EQGraph::paint (juce::Graphics& g)
{
    const auto s = scale();
    juce::Path clip;
    clip.addRoundedRectangle (getLocalBounds().toFloat(), 3.0f);
    g.reduceClipRegion (clip);
    g.setColour (Palette::well);
    g.fillAll();

    // Grid.
    g.setFont (font (7.0f, false));
    for (auto [frequency, label] : { std::pair<double, const char*> { 63, "63" }, { 250, "250" }, { 1000, "1K" }, { 4000, "4K" }, { 16000, "16K" } })
    {
        const float x = s.x (frequency);
        g.setColour (Colours::grid);
        g.fillRect (juce::Rectangle<float> (x - 0.5f, 10, 1, s.height - 10));
        g.setColour (Colours::gridLabel);
        g.drawText (label, juce::Rectangle<float> (x - 15, 0, 30, 10), juce::Justification::centred, false);
    }
    for (double db : { -9.0, 0.0, 9.0 })
    {
        const float y = s.y (db);
        g.setColour (db == 0 ? juce::Colours::white.withAlpha (0.22f) : Colours::grid);
        g.fillRect (juce::Rectangle<float> (0, y - 0.5f, s.width, 1));
        g.setColour (Colours::gridLabel);
        g.drawText (db > 0 ? "+9" : (db < 0 ? "-9" : "0"), juce::Rectangle<float> (3, y - 10, 20, 10),
                    juce::Justification::centredLeft, false);
    }

    // Spectrum: bars from the bottom, -72 dB at the bottom, 0 dB at the top.
    g.setColour (juce::Colours::white.withAlpha (0.09f));
    for (int band = 0; band < Spectrum::bandCount; ++band)
    {
        const float fraction = juce::jlimit (0.0f, 1.0f, (editor.spectrum[(size_t) band] + 72) / 72);
        if (fraction <= 0)
            continue;
        const float left = s.x (Spectrum::bandEdge (band)) + 1, right = s.x (Spectrum::bandEdge (band + 1)) - 1;
        g.fillRect (juce::Rectangle<float> (left, s.height * (1 - fraction), std::max (1.0f, right - left), s.height * fraction));
    }

    // Curves.
    const auto list = bands();
    const double rate = editor.sampleRate;
    std::vector<std::optional<fx::ChannelStripFilterDesign>> designs;
    for (const auto& band : list)
        designs.push_back (band.shape.isOn ? std::optional<fx::ChannelStripFilterDesign> (band.design (rate)) : std::nullopt);
    constexpr float step = 2;
    juce::Path line;
    for (float x = 0; x <= s.width + step; x += step)
    {
        const float cx = std::min (x, s.width);
        const double frequency = s.frequency (cx);
        double total = 0;
        for (const auto& d : designs)
            if (d.has_value())
                total += d->decibels (frequency, rate);
        if (x == 0)
            line.startNewSubPath (cx, s.y (total));
        else
            line.lineTo (cx, s.y (total));
    }
    if (const auto& d = designs[(size_t) editor.selectedBand]; d.has_value())
    {
        juce::Path single;
        for (float x = 0; x <= s.width; x += step)
        {
            const float y = s.y (d->decibels (s.frequency (x), rate));
            if (x == 0)
                single.startNewSubPath (x, y);
            else
                single.lineTo (x, y);
        }
        g.setColour (Colours::band (editor.selectedBand).withAlpha (0.45f));
        g.strokePath (single, juce::PathStrokeType (1.0f));
    }
    juce::Path fill (line);
    fill.lineTo (s.width, s.y (0));
    fill.lineTo (0, s.y (0));
    fill.closeSubPath();
    g.setColour (Colours::curve.withAlpha (0.16f));
    g.fillPath (fill);
    g.setColour (Colours::curve);
    g.strokePath (line, juce::PathStrokeType (1.6f));

    // Nodes: filled while the band computes, a ring when flat, grey when off,
    // yellow brackets when selected.
    for (const auto& band : list)
    {
        const auto c = nodePosition (band, s);
        const auto colour = band.shape.isOn ? Colours::band (band.index) : Colours::gray;
        const bool computing = (editor.activeBands & (1 << band.index)) != 0;
        const auto r = juce::Rectangle<float> (2 * nodeRadius, 2 * nodeRadius).withCentre (c);
        g.setColour (computing ? colour.withAlpha (0.35f) : juce::Colours::black.withAlpha (0.35f));
        g.fillEllipse (r);
        g.setColour (colour);
        g.drawEllipse (r.reduced (0.75f), 1.5f);
        g.setColour (band.shape.isOn ? juce::Colours::white : Colours::gray);
        g.setFont (font (8.0f));
        g.drawText (juce::String (band.index + 1), r, juce::Justification::centred, false);
        if (band.index == editor.selectedBand)
        {
            const float radius = nodeRadius + 3.5f - 0.75f;
            const float a = juce::degreesToRadians (43.2f);
            juce::Path brackets;
            brackets.addCentredArc (c.x, c.y, radius, radius, 0, juce::MathConstants<float>::halfPi - a,
                                    juce::MathConstants<float>::halfPi + a, true);
            brackets.addCentredArc (c.x, c.y, radius, radius, 0, juce::MathConstants<float>::pi * 1.5f - a,
                                    juce::MathConstants<float>::pi * 1.5f + a, true);
            g.setColour (Colours::selection);
            g.strokePath (brackets, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }
}

void EQGraph::mouseDown (const juce::MouseEvent& e)
{
    dragBand.reset();
    const auto band = nearest (e.position);
    if (! band.has_value())
        return;
    editor.selectBand (*band);
    auto address = [&] (ChannelStripBandField field) { return CSP::band (*band, field); };
    if (e.getNumberOfClicks() == 2)
    {
        const int on = address (ChannelStripBandField::on);
        editor.set (on, editor.value (on) >= 0.5f ? 0.0f : 1.0f);
        return;
    }
    if (e.mods.isCtrlDown())
    {
        editor.set (address (ChannelStripBandField::gain), 0);
        return;
    }
    dragBand = band;
    dragStart = e.position;
    startFrequency = editor.value (address (ChannelStripBandField::frequency));
    startGain = editor.value (address (ChannelStripBandField::gain));
    startQ = editor.value (address (ChannelStripBandField::q));
}

void EQGraph::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragBand.has_value())
        return;
    const int band = *dragBand;
    auto address = [band] (ChannelStripBandField field) { return CSP::band (band, field); };
    const double fine = e.mods.isShiftDown() ? 0.1 : 1.0;
    const double dx = (double) (e.position.x - dragStart.x) * fine;
    const double dy = (double) (e.position.y - dragStart.y) * fine;
    const bool cut = fx::isCut ((ChannelStripFilterType) juce::jlimit (0, 4, (int) std::lround (editor.value (address (ChannelStripBandField::type)))));
    const auto s = scale();
    if (e.mods.isAltDown() || cut)
        editor.set (address (ChannelStripBandField::q), (float) (startQ * std::exp (-dy * 0.02)));   // up raises Q
    if (! e.mods.isAltDown())
    {
        const double octaves = std::log2 (EQScale::highest / EQScale::lowest);
        editor.set (address (ChannelStripBandField::frequency),
                    (float) (startFrequency * std::pow (2.0, dx / std::max (1.0, (double) s.width) * octaves)));
        if (! cut)
        {
            double gain = startGain - dy * s.decibelsPerPoint();
            // Settle on exactly 0 dB near it: a flat band costs nothing.
            if (std::abs (gain) < 0.3)
                gain = 0;
            editor.set (address (ChannelStripBandField::gain), (float) gain);
        }
    }
}

void EQGraph::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // One wheel notch is about 1 (the Mac's line delta).
    const double delta = wheel.deltaY * 256.0 / 60.0;
    if (delta == 0)
        return;
    const int band = nearest (e.position).value_or (editor.selectedBand);
    const int q = CSP::band (band, ChannelStripBandField::q);
    editor.set (q, editor.value (q) * (float) std::exp (delta * 0.03));
}

// CompCurve ---------------------------------------------------------------------------

CompCurve::Settings CompCurve::settings() const
{
    const float threshold = editor.value (CSP::compThreshold), ratio = editor.value (CSP::compRatio);
    const float autoGain = editor.value (CSP::compAutoMakeup) >= 0.5f
                               ? fx::ChannelStripCompressorCurve::autoMakeup (threshold, ratio) : 0.0f;
    return { threshold, ratio, editor.value (CSP::compKnee), editor.value (CSP::compMakeup) + autoGain,
             editor.value (CSP::compOn) >= 0.5f };
}

void CompCurve::paint (juce::Graphics& g)
{
    const float side = (float) getWidth();
    const auto set = settings();
    juce::Path clip;
    clip.addRoundedRectangle (getLocalBounds().toFloat(), 3.0f);
    g.reduceClipRegion (clip);
    g.setColour (Palette::well);
    g.fillAll();

    g.setFont (font (6.5f, false));
    for (float level = -48; level <= 0; level += 12)
    {
        const auto p = point (level, level, side);
        g.setColour (level == 0 ? juce::Colours::white.withAlpha (0.2f) : Colours::grid);
        g.fillRect (juce::Rectangle<float> (p.x - 0.5f, 0, 1, side));
        g.fillRect (juce::Rectangle<float> (0, p.y - 0.5f, side, 1));
        g.setColour (Colours::gridLabel);
        g.drawText (juce::String ((int) level), juce::Rectangle<float> (p.x - 32, side - 10, 30, 10),
                    juce::Justification::centredRight, false);
    }
    // 1:1 for reference.
    {
        juce::Path diagonal;
        diagonal.startNewSubPath (point (lowest, lowest, side));
        diagonal.lineTo (point (highest, highest, side));
        juce::Path dashed;
        const float dashes[] = { 2, 2 };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, diagonal, dashes, 2);
        g.setColour (juce::Colours::white.withAlpha (0.08f));
        g.fillPath (dashed);
    }

    juce::Path curve;
    float x = lowest;
    curve.startNewSubPath (point (x, set.output (x), side));
    while (x < highest)
    {
        x = std::min (highest, x + 0.5f);
        curve.lineTo (point (x, set.output (x), side));
    }
    const auto tint = set.isOn ? Colours::compCurve : Colours::gray;
    g.setColour (tint);
    g.strokePath (curve, juce::PathStrokeType (1.6f));

    // Handles at the threshold and the ratio point (faint while off).
    g.setColour (tint.withAlpha (set.isOn ? 1.0f : 0.5f));
    for (float input : { set.threshold, set.ratioInput() })
    {
        const auto handle = point (input, set.output (input), side);
        g.fillEllipse (juce::Rectangle<float> (8, 8).withCentre (handle));
    }

    // The level ring: white below the knee, yellow in it, orange while compressing.
    const float level = editor.detector;
    const float input = std::max (level, lowest);
    juce::Colour ring;
    if (! set.isOn || input < set.threshold - set.knee / 2)
        ring = juce::Colours::white;
    else if (input <= set.threshold + set.knee / 2)
        ring = Palette::yellow;
    else
        ring = Colours::reduction;
    g.setColour (ring.withAlpha (level < lowest ? 0.35f : 1.0f));
    g.drawEllipse (juce::Rectangle<float> (7, 7).withCentre (point (input, set.output (input), side)), 1.5f);
}

void CompCurve::mouseDown (const juce::MouseEvent& e)
{
    active = false;
    if (e.getNumberOfClicks() == 2)
    {
        for (int a : { CSP::compThreshold, CSP::compRatio, CSP::compKnee })
            editor.reset (a);
        return;
    }
    active = true;
    start = e.position;
    const auto set = settings();
    const float side = (float) getWidth();
    const auto ratioPoint = point (set.ratioInput(), set.output (set.ratioInput()), side);
    isRatioPoint = set.isOn && ! e.mods.isAltDown() && e.position.getDistanceFrom (ratioPoint) <= 8;
    ratioOutput = set.output (set.ratioInput());
    startThreshold = editor.value (CSP::compThreshold);
    startRatioFraction = Taper::fraction (editor.parameter (CSP::compRatio), editor.value (CSP::compRatio));
    startKnee = editor.value (CSP::compKnee);
}

void CompCurve::mouseDrag (const juce::MouseEvent& e)
{
    if (! active)
        return;
    const double side = std::max (1, getWidth());
    const double decibelsPerPoint = (highest - lowest) / side;
    const double fine = e.mods.isShiftDown() ? 0.1 : 1.0;
    const double dx = (double) (e.position.x - start.x) * fine;
    const double dy = (double) (e.position.y - start.y) * fine;
    if (isRatioPoint)
    {
        // The point follows the mouse up and down.
        editor.set (CSP::compRatio, settings().ratioReaching ((float) (ratioOutput - dy * decibelsPerPoint)));
    }
    else if (e.mods.isAltDown())
    {
        editor.set (CSP::compKnee, (float) (startKnee - dy * 24 / side));
    }
    else
    {
        editor.set (CSP::compThreshold, (float) (startThreshold + dx * decibelsPerPoint));
        // Up toward 1:1.
        editor.set (CSP::compRatio, Taper::value (editor.parameter (CSP::compRatio), startRatioFraction + dy / side));
    }
}

void CompCurve::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    const double delta = wheel.deltaY * 256.0 / 60.0;
    if (delta != 0)
        editor.set (CSP::compKnee, editor.value (CSP::compKnee) + (float) delta * 0.5f);
}

void ReductionMeter::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    juce::Path clip;
    clip.addRoundedRectangle (r, 2.0f);
    g.reduceClipRegion (clip);
    g.setColour (Palette::well);
    g.fillAll();
    g.setColour (Colours::reduction);
    g.fillRect (r.withHeight (r.getHeight() * juce::jlimit (0.0f, 1.0f, -editor.reduction / 24)));
    g.setColour (juce::Colours::white.withAlpha (0.25f));
    for (int db : { 6, 12, 18 })
        g.fillRect (juce::Rectangle<float> (0, r.getHeight() * (float) db / 24, r.getWidth(), 1));
}
} // namespace

juce::AudioProcessorEditor* makeChannelStripEditor (BuiltInProcessor& p) { return new ChannelStripEditor (p); }
} // namespace mydaw::fxui
