// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The editors made of the shared frame and faders: MyReverb
// (MyReverbEditor.swift), MyDelay (MyDelayEditor.swift) and MyChorusPan
// (MyChorusPanEditor.swift).

#include "Editors.h"
#include "MyFXEditor.h"
#include "../MyChorusPan.h"
#include "../MyDelay.h"
#include "../MyReverb.h"

namespace mydaw::fxui
{
namespace
{
// MyReverb ----------------------------------------------------------------------------

/** Fader travel for each parameter, giving the useful part of each range most of the travel. */
namespace ReverbTaper
{
constexpr double highPassThruZone = 0.04;   // HPF: bottom 4 % is Thru, then 20 Hz to 1 kHz (log)
constexpr double lowPassThruZone = 0.03;    // LPF: 200 Hz to 24 kHz (log); the top 3 % is Thru

double fraction (const fx::Parameter& parameter, float raw)
{
    using namespace fx::ReverbParameter;
    const double value = parameter.clamp (raw);
    switch (parameter.address)
    {
        case hpf:
            if (isHighPassThru ((float) value))
                return 0;
            return highPassThruZone + (1 - highPassThruZone) * std::max (0.0, std::log (std::max (value, 20.0) / 20) / std::log (50.0));
        case lpf:
            if (isLowPassThru ((float) value))
                return 1;
            return (1 - lowPassThruZone) * std::log (value / 200) / std::log (120.0);
        case rt: return std::log (value / 0.1) / std::log (600.0);
        case preDelay: return std::sqrt (value);
        default: return value / 100;
    }
}

float value (const fx::Parameter& parameter, double f)
{
    using namespace fx::ReverbParameter;
    f = juce::jlimit (0.0, 1.0, f);
    double v = 0;
    switch (parameter.address)
    {
        case hpf: v = f < highPassThruZone ? 0 : 20 * std::pow (50.0, (f - highPassThruZone) / (1 - highPassThruZone)); break;
        case lpf: v = f >= 1 - lowPassThruZone ? 24000 : 200 * std::pow (120.0, f / (1 - lowPassThruZone)); break;
        case rt: v = 0.1 * std::pow (600.0, f); break;
        case preDelay: v = f * f; break;
        default: v = f * 100; break;
    }
    return parameter.clamp ((float) v);
}
} // namespace ReverbTaper

class ReverbEditor : public StandardEditor
{
public:
    explicit ReverbEditor (BuiltInProcessor& p) : StandardEditor (p, "MyReverb", 300, 424)
    {
        subtitle.setSize (120, 12);
        accessories.push_back (&subtitle);
        addAndMakeVisible (subtitle);
        using namespace fx::ReverbParameter;
        std::vector<FaderSpec> specs;
        for (int address : { hpf, lpf, rt, preDelay, width, mix })
        {
            const auto& parameter = this->parameter (address);
            specs.push_back (parameterFader (*this, address,
                                             [&parameter] (float v) { return ReverbTaper::fraction (parameter, v); },
                                             [&parameter] (double f) { return ReverbTaper::value (parameter, f); }));
        }
        faders.setFaders (std::move (specs));
        addAndMakeVisible (faders);
        resized();
    }

protected:
    void layoutFaderStrip (juce::Rectangle<int> inside) override { faders.setBounds (inside); }

private:
    Subtitle subtitle { [] { return juce::String ("PLATE REVERB"); } };
    FaderRow faders;
};

// MyDelay -----------------------------------------------------------------------------

namespace DelayTaper
{
/** TIME: 1 ms to 10 s, logarithmic; the rest linear in their ranges. */
double fraction (const fx::Parameter& parameter, float raw)
{
    const double value = parameter.clamp (raw);
    switch (parameter.address)
    {
        case fx::DelayParameter::time: return std::log10 (value / 0.001) / 4;
        case fx::DelayParameter::feedback:
        case fx::DelayParameter::width:
        case fx::DelayParameter::mix: return value / 100;
        default: return value / parameter.maximum;
    }
}

float value (const fx::Parameter& parameter, double f)
{
    f = juce::jlimit (0.0, 1.0, f);
    switch (parameter.address)
    {
        case fx::DelayParameter::time: return parameter.clamp ((float) (0.001 * std::pow (10.0, 4 * f)));
        case fx::DelayParameter::feedback:
        case fx::DelayParameter::width:
        case fx::DelayParameter::mix: return parameter.clamp ((float) (f * 100));
        default: return parameter.clamp ((float) f * parameter.maximum);
    }
}
} // namespace DelayTaper

class DelayEditor : public StandardEditor
{
public:
    explicit DelayEditor (BuiltInProcessor& p)
        : StandardEditor (p, "MyDelay", 300, 424),
          syncRow (*this, *kernel.tempo(), fx::DelayParameter::sync, fx::DelayParameter::syncNote, fx::DelayParameter::syncType)
    {
        for (int i = 0; i < 4; ++i)
            menu.options.add (fx::delayModeName ((fx::DelayMode) i));
        menu.selection = [this] { return (int) mode(); };
        menu.onSelect = [this] (int index) { set (fx::DelayParameter::mode, (float) index); };
        menu.setSize (MenuPicker::width, MenuPicker::height);
        accessories.push_back (&menu);
        addAndMakeVisible (menu);
        addAndMakeVisible (syncRow);
        addAndMakeVisible (faders);
        valuesChanged();
        resized();
    }

protected:
    void layoutFaderStrip (juce::Rectangle<int> inside) override
    {
        syncRow.setBounds (inside.removeFromTop (TempoSyncRow::height));
        inside.removeFromTop (12);
        faders.setBounds (inside);
    }

    void valuesChanged() override
    {
        const auto key = std::make_pair (mode(), isSynced());
        if (shown == key)
            return;
        shown = key;
        using namespace fx::DelayParameter;
        std::vector<int> addresses { time };
        if (fx::delayModeUsesFeedback (key.first))
            addresses.push_back (feedback);
        if (fx::delayModeUsesWidth (key.first))
            addresses.push_back (width);
        addresses.push_back (mix);
        std::vector<FaderSpec> specs;
        for (int address : addresses)
        {
            if (address == time && key.second)
            {
                specs.push_back (syncedFader (*this, parameter (time).displayName, syncNote, syncType));
                continue;
            }
            const auto& parameter = this->parameter (address);
            specs.push_back (parameterFader (*this, address,
                                             [&parameter] (float v) { return DelayTaper::fraction (parameter, v); },
                                             [&parameter] (double f) { return DelayTaper::value (parameter, f); }));
        }
        faders.setFaders (std::move (specs));
    }

private:
    MenuPicker menu;
    TempoSyncRow syncRow;
    FaderRow faders;
    std::optional<std::pair<fx::DelayMode, bool>> shown;

    fx::DelayMode mode() const
    {
        return (fx::DelayMode) juce::jlimit (0, 3, (int) value (fx::DelayParameter::mode));
    }
    bool isSynced() const { return value (fx::DelayParameter::sync) >= 0.5f; }
};

// MyChorusPan -------------------------------------------------------------------------

namespace ChorusPanTaper
{
/** DELAY and SPEED logarithmic; the rest linear (FDBK has 0 in the middle). */
double fraction (const fx::Parameter& parameter, float raw)
{
    const double value = parameter.clamp (raw), lower = parameter.minimum, upper = parameter.maximum;
    if (fx::ChorusPanParameter::isLogarithmic (parameter.address))
        return std::log (value / lower) / std::log (upper / lower);
    return (value - lower) / (upper - lower);
}

float value (const fx::Parameter& parameter, double f)
{
    f = juce::jlimit (0.0, 1.0, f);
    const double lower = parameter.minimum, upper = parameter.maximum;
    if (fx::ChorusPanParameter::isLogarithmic (parameter.address))
        return parameter.clamp ((float) (lower * std::pow (upper / lower, f)));
    return parameter.clamp ((float) (lower + f * (upper - lower)));
}

std::vector<int> faders (fx::ChorusPanMode mode)
{
    using namespace fx::ChorusPanParameter;
    switch (mode)
    {
        case fx::ChorusPanMode::flanger:
            return { flangerDelay, flangerDepth, flangerFeedback, flangerSpeed, flangerLFOWidth, flangerStereoWidth, flangerMix };
        case fx::ChorusPanMode::autoPan: return { panSpeed, panWidth };
        default: return { chorusDelay, chorusDepth, chorusSpeed, chorusLFOWidth, chorusStereoWidth, chorusMix };
    }
}

int buttons (fx::ChorusPanMode mode)
{
    using namespace fx::ChorusPanParameter;
    switch (mode)
    {
        case fx::ChorusPanMode::flanger: return flangerLFOType;
        case fx::ChorusPanMode::autoPan: return panType;
        default: return chorusLFOType;
    }
}
} // namespace ChorusPanTaper

/** One cycle of a waveform in r. */
juce::Path waveIcon (fx::ChorusPanWave wave, juce::Rectangle<float> r)
{
    auto point = [r] (double phase, double v)
    {
        return juce::Point<float> (r.getX() + r.getWidth() * (float) phase, r.getCentreY() - r.getHeight() / 2 * (float) v);
    };
    juce::Path path;
    switch (wave)
    {
        case fx::ChorusPanWave::sine:
            path.startNewSubPath (point (0, 0));
            for (int step = 1; step <= 32; ++step)
            {
                const double phase = step / 32.0;
                path.lineTo (point (phase, std::sin (2 * juce::MathConstants<double>::pi * phase)));
            }
            break;
        case fx::ChorusPanWave::triangle:
            path.startNewSubPath (point (0, 0));
            path.lineTo (point (0.25, 1));
            path.lineTo (point (0.75, -1));
            path.lineTo (point (1, 0));
            break;
        case fx::ChorusPanWave::saw:
            path.startNewSubPath (point (0, -1));
            path.lineTo (point (1, 1));
            path.lineTo (point (1, -1));
            break;
        case fx::ChorusPanWave::square:
            path.startNewSubPath (point (0, 1));
            path.lineTo (point (0.5, 1));
            path.lineTo (point (0.5, -1));
            path.lineTo (point (1, -1));
            break;
    }
    return path;
}

/** The SPEED lamp: follows the current mode's LFO like a pedal's LED (polled 60 times a second). */
class SpeedLamp : public juce::Component, private juce::Timer
{
public:
    explicit SpeedLamp (fx::ChorusPanKernel& k) : kernel (k)
    {
        poll();
        startTimerHz (60);
    }

    void paint (juce::Graphics& g) override
    {
        const auto colour = rgb (1.0, 0.42, 0.12);
        const auto r = getLocalBounds().toFloat().withSizeKeepingCentre (10, 10);
        if (level > 0.05)
        {
            g.setColour (colour.withAlpha ((float) (0.35 * level)));
            g.fillEllipse (r.expanded ((float) (3 * level)));
        }
        g.setColour (colour.withAlpha ((float) (0.12 + 0.88 * level)));
        g.fillEllipse (r);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.drawEllipse (r.reduced (0.5f), 1.0f);
    }

private:
    fx::ChorusPanKernel& kernel;
    double level = 0;

    void timerCallback() override
    {
        if (isShowing())
            poll();
    }

    void poll()
    {
        const auto [phase, wave] = kernel.lamp();
        const double next = ((double) fx::ChorusPanLFO::value (wave, phase) + 1) / 2;
        if (std::abs (next - level) > 0.004)
        {
            level = next;
            repaint();
        }
    }
};

class ChorusPanEditor : public StandardEditor
{
public:
    explicit ChorusPanEditor (BuiltInProcessor& p)
        : StandardEditor (p, "MyChorusPan", 300, 460),
          chorusPan (static_cast<fx::ChorusPanKernel&> (kernel)),
          syncRow (*this, *kernel.tempo(), fx::ChorusPanParameter::panSync, fx::ChorusPanParameter::panSyncNote,
                   fx::ChorusPanParameter::panSyncType,
                   [] (double seconds) { return fx::format (seconds > 1 ? "%.2f Hz" : "%.1f Hz", 1 / seconds); }),
          lamp (chorusPan)
    {
        for (auto mode : modes)
            menu.options.add (fx::chorusPanModeName (mode));
        menu.selection = [this] { return (int) (std::find (std::begin (modes), std::end (modes), mode()) - std::begin (modes)); };
        menu.onSelect = [this] (int index) { set (fx::ChorusPanParameter::mode, (float) (int) modes[index]); };
        menu.setSize (MenuPicker::width, MenuPicker::height);
        initButton.title = "INIT";
        initButton.offTextColour = Palette::value;
        initButton.onClick = [this] { initialise(); };
        initButton.setTooltip ("Recommended settings for this mode");
        initButton.setSize (36, 20);
        accessories.push_back (&menu);
        accessories.push_back (&initButton);
        addAndMakeVisible (menu);
        addAndMakeVisible (initButton);

        for (int i = 0; i < fx::chorusPanWaveCount; ++i)
        {
            auto& b = waveButtons[i];
            const auto wave = (fx::ChorusPanWave) i;
            b.isOn = [this, i] { return (int) value (ChorusPanTaper::buttons (mode())) == i; };
            b.onClick = [this, i] { set (ChorusPanTaper::buttons (mode()), (float) i); };
            b.drawLabel = [wave] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
            {
                g.setColour (c);
                g.strokePath (waveIcon (wave, r.withSizeKeepingCentre (18, 9)),
                              juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            };
            b.setTooltip (fx::chorusPanWaveName (wave));
            addAndMakeVisible (b);
        }
        addAndMakeVisible (lamp);
        addChildComponent (syncRow);
        addAndMakeVisible (faders);
        valuesChanged();
        resized();
    }

    void paint (juce::Graphics& g) override
    {
        StandardEditor::paint (g);
        g.setColour (Palette::heading);
        g.setFont (font (9.0f));
        g.drawText (mode() == fx::ChorusPanMode::autoPan ? "PAN" : "LFO", buttonRow.withWidth (30),
                    juce::Justification::centredLeft, false);
        g.drawText ("SPEED", buttonRow.withLeft (waveButtons[fx::chorusPanWaveCount - 1].getRight() + 4).withTrimmedRight (16),
                    juce::Justification::centredRight, false);
    }

protected:
    void layoutFaderStrip (juce::Rectangle<int> inside) override
    {
        buttonRow = inside.removeFromTop (20).reduced (6, 0);
        int x = buttonRow.getX() + 36;
        for (auto& b : waveButtons)
        {
            b.setBounds (x, buttonRow.getY(), 30, 20);
            x += 36;
        }
        lamp.setBounds (buttonRow.getRight() - 12, buttonRow.getY(), 12, 20);
        inside.removeFromTop (12);
        if (mode() == fx::ChorusPanMode::autoPan)
        {
            syncRow.setBounds (inside.removeFromTop (TempoSyncRow::height));
            inside.removeFromTop (12);
        }
        faders.setBounds (inside);
        repaint();
    }

    void valuesChanged() override
    {
        const auto key = std::make_pair (mode(), value (fx::ChorusPanParameter::panSync) >= 0.5f);
        if (shown == key)
            return;
        const bool modeChanged = ! shown.has_value() || shown->first != key.first;
        shown = key;
        using namespace fx::ChorusPanParameter;
        std::vector<FaderSpec> specs;
        for (int address : ChorusPanTaper::faders (key.first))
        {
            if (address == panSpeed && key.second)
            {
                specs.push_back (syncedFader (*this, parameter (panSpeed).displayName, panSyncNote, panSyncType));
                continue;
            }
            const auto& parameter = this->parameter (address);
            specs.push_back (parameterFader (*this, address,
                                             [&parameter] (float v) { return ChorusPanTaper::fraction (parameter, v); },
                                             [&parameter] (double f) { return ChorusPanTaper::value (parameter, f); }));
        }
        // Two faders would stretch across the strip; keep them fader-wide.
        faders.sideInset = specs.size() == 2 ? 64 : 0;
        faders.setFaders (std::move (specs));
        syncRow.setVisible (key.first == fx::ChorusPanMode::autoPan);
        if (modeChanged)
            resized();
    }

private:
    static constexpr fx::ChorusPanMode modes[] = { fx::ChorusPanMode::chorus, fx::ChorusPanMode::flanger,
                                                   fx::ChorusPanMode::autoPan };
    fx::ChorusPanKernel& chorusPan;
    MenuPicker menu;
    LitButton initButton;
    LitButton waveButtons[fx::chorusPanWaveCount];
    TempoSyncRow syncRow;
    SpeedLamp lamp;
    FaderRow faders;
    juce::Rectangle<int> buttonRow;
    std::optional<std::pair<fx::ChorusPanMode, bool>> shown;

    fx::ChorusPanMode mode() const { return chorusPan.targetMode(); }

    /** INIT: the current mode's parameters back to their recommended values. */
    void initialise()
    {
        const auto current = mode();
        for (const auto& p : kernel.parameters())
            if (fx::ChorusPanParameter::modeOf (p.address) == current)
                set (p.address, p.defaultValue);
    }
};
} // namespace

juce::AudioProcessorEditor* makeReverbEditor (BuiltInProcessor& p) { return new ReverbEditor (p); }
juce::AudioProcessorEditor* makeDelayEditor (BuiltInProcessor& p) { return new DelayEditor (p); }
juce::AudioProcessorEditor* makeChorusPanEditor (BuiltInProcessor& p) { return new ChorusPanEditor (p); }
} // namespace mydaw::fxui
