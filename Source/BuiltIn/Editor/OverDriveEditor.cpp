// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyOverDrive's editor, 300 x 424 (MyOverDriveEditor.swift, OverDriveGraph.swift,
// OverDriveDisplay.swift): header, channel name, meters, the pictures of the
// distortion, DRIVE, and CRUSH / FILTER / OUTPUT.

#include "Editors.h"
#include "Pictures.h"
#include "../MyOverDrive.h"

namespace mydaw::fxui
{
namespace
{
namespace OP = fx::OverDriveParameter;

namespace OverDriveColours
{
const juce::Colour shaped = rgb (1, 0.62, 0.2), lost = rgb (0.95, 0.32, 0.3), slight = rgb (0.98, 0.82, 0.2),
                   crush = rgb (0.45, 0.75, 0.98), filter = rgb (0.45, 0.88, 0.45);
}

double overDriveFraction (const fx::Parameter& p, float raw)
{
    const double low = p.minimum, high = p.maximum, value = p.clamp (raw);
    return OP::isLogarithmic (p.address) ? std::log (value / low) / std::log (high / low) : (value - low) / (high - low);
}

float overDriveValue (const fx::Parameter& p, double f)
{
    // The ends exactly: they switch the filters off.
    if (f <= 0) return p.minimum;
    if (f >= 1) return p.maximum;
    const double low = p.minimum, high = p.maximum;
    return p.clamp ((float) (OP::isLogarithmic (p.address) ? low * std::pow (high / low, f) : low + f * (high - low)));
}

/** The clip and crush settings as pictures: the curve from input to output, and
    a 250 Hz sine before (dashed) and after. Levels are relative to THRESH, whose
    line stays where it is: more GAIN or less THRESH makes the dashed sine larger,
    and what passes the line is lost. Uses the kernel's own shaper and quantizer.
    Dragging up or down moves GAIN. */
class OverDriveGraph : public DraggedPicture
{
public:
    explicit OverDriveGraph (Editor& e, const fx::OverDriveKernel& k) : editor (e), kernel (k)
    {
        setTooltip ("Dashed: a sine after GAIN, as loud as the sound now. Solid: what comes out of the clipper and CRUSH. "
                    "Drag up or down for GAIN");
    }

    static constexpr double restingLevel = -12;
    /** The level the sine is drawn at: the sound going into GAIN, and -12 dBFS
        when nothing has played for a second. */
    void update (float peak, double interval)
    {
        constexpr double silence = -60, fallPerSecond = 20, returnPerSecond = 60;
        const double current = peak > 1e-6f ? 20 * std::log10 ((double) peak) : -120.0;
        silentSeconds = current > silence ? 0 : std::min (silentSeconds + interval, 1.0);
        double next;
        if (silentSeconds < 1)
            next = std::max ({ current, level - fallPerSecond * interval, silence });
        else if (level < restingLevel)
            next = std::min (restingLevel, level + returnPerSecond * interval);
        else
            next = std::max (restingLevel, level - returnPerSecond * interval);
        const double rate = kernel.currentSampleRate();
        if (next == level && rate == sampleRate)
            return;
        level = next;
        sampleRate = rate;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto whole = getLocalBounds().toFloat();
        juce::Path rounded;
        rounded.addRoundedRectangle (whole, 2.0f);
        g.reduceClipRegion (rounded);
        const auto curveArea = whole.withWidth (std::round (whole.getWidth() * 0.36f));
        const auto waveArea = whole.withLeft (curveArea.getRight() + 3);

        const float softness = editor.value (OP::softness) / 100, asymmetry = editor.value (OP::asymmetry) / 100;
        const fx::OverDriveShaper shaper (1, softness, asymmetry);
        const bool crushes = editor.value (OP::crushOn) >= 0.5f;
        const fx::OverDriveQuantizer quantizer ((int) editor.value (OP::crushBits));
        const double rate = (double) editor.value (OP::crushRate);
        const bool holds = crushes && rate < sampleRate;
        // Peak of the sine after GAIN, in ceilings.
        const double drive = std::pow (10.0, (level + (double) (editor.value (OP::gain) - editor.value (OP::threshold))) / 20);
        auto shaped = [&] (double x)
        {
            const float clipped = shaper ((float) x);
            return (double) (crushes ? quantizer (clipped, 1) : clipped);
        };
        auto sine = [&] (double time) { return drive * std::sin (2 * juce::MathConstants<double>::pi * 250 * time); };
        // RATE holds the last sample taken.
        auto output = [&] (double time) { return shaped (sine (holds ? std::floor (time * rate + 1e-9) / rate : time)); };
        auto y = [&] (double v) { return whole.getCentreY() - (float) (v * 0.75) * whole.getHeight() / 2; };

        for (const auto area : { curveArea, waveArea })
        {
            g.setColour (Palette::well);
            g.fillRect (area);
            Draw::line (g, { area.getX(), y (0) }, { area.getRight(), y (0) }, juce::Colours::white.withAlpha (0.15f));
            for (const double ceiling : { 1.0, -1.0 + (double) (fx::OverDriveShaper::deepestAsymmetry * asymmetry) })
                Draw::dashed (g, Draw::lineThrough ({ { area.getX(), y (ceiling) }, { area.getRight(), y (ceiling) } }),
                              OverDriveColours::lost.withAlpha (0.6f), 3, 3);
        }
        {
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (curveArea.toNearestInt());
            constexpr double range = 2;   // of the input, in ceilings
            Draw::line (g, { curveArea.getCentreX(), 0 }, { curveArea.getCentreX(), whole.getBottom() }, juce::Colours::white.withAlpha (0.15f));
            auto x = [&] (double v) { return curveArea.getCentreX() + (float) (v / range) * curveArea.getWidth() / 2; };
            std::vector<juce::Point<float>> points;
            const int count = (int) (curveArea.getWidth() * 2);
            for (int i = 0; i <= count; ++i)
            {
                const double input = ((double) i / count * 2 - 1) * range;
                points.push_back ({ x (input), y (shaped (input)) });
            }
            g.setColour (OverDriveColours::shaped);
            g.strokePath (Draw::lineThrough (points), juce::PathStrokeType (1.6f));
            // The peak now; at the edge when it is beyond the curve.
            const double out = shaped (drive);
            const double lost = drive > 0 && out > 0 ? 20 * std::log10 (drive / out) : 0;
            g.setColour (lost < 0.5 ? juce::Colours::white : (lost < 3 ? OverDriveColours::slight : OverDriveColours::shaped));
            g.drawEllipse (juce::Rectangle<float> (8, 8).withCentre ({ std::min (x (std::min (drive, 100.0)), curveArea.getRight() - 5), y (out) }), 2);
        }
        {
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (waveArea.toNearestInt());
            constexpr double seconds = 2.0 / 250;
            const int count = (int) (waveArea.getWidth() * 3);
            std::vector<juce::Point<float>> before, after;
            for (int i = 0; i <= count; ++i)
            {
                const double position = (double) i / count;
                const float x = waveArea.getX() + (float) position * waveArea.getWidth();
                // Far outside the picture is as good as just outside.
                before.push_back ({ x, y (juce::jlimit (-3.0, 3.0, sine (position * seconds))) });
                after.push_back ({ x, y (output (position * seconds)) });
            }
            auto lost = before;
            lost.insert (lost.end(), after.rbegin(), after.rend());
            g.setColour (OverDriveColours::lost.withAlpha (0.22f));
            g.fillPath (Draw::lineThrough (lost, true));
            Draw::dashed (g, Draw::lineThrough (before), juce::Colours::white.withAlpha (0.55f), 2, 2);
            g.setColour (OverDriveColours::shaped);
            g.strokePath (Draw::lineThrough (after), juce::PathStrokeType (1.8f));
        }
    }

private:
    Editor& editor;
    const fx::OverDriveKernel& kernel;
    double level = restingLevel, silentSeconds = 1, sampleRate = 48000, start = 0;

    void dragBegan (juce::Point<float>) override { start = (double) editor.value (OP::gain); }
    void dragged (juce::Point<float> distance) override { editor.set (OP::gain, (float) (start - (double) distance.y * 0.25)); }
    void resetAt (juce::Point<float>) override { editor.reset (OP::gain); }
};

class OverDriveEditor : public Editor
{
public:
    explicit OverDriveEditor (BuiltInProcessor& p)
        : Editor (p, 300, 424), overDrive (static_cast<fx::OverDriveKernel&> (kernel)), channelLabel (*this), meters (*this, true),
          graph (*this, overDrive)
    {
        overDrive.takeDriveLevel();
        meterViews.push_back (&meters);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &subtitle, &channelLabel, &meters, &graph, &crushButton })
            addAndMakeVisible (c);
        auto add = [this] (int address, juce::Colour tint, float diameter, const char* help)
        {
            knobs.push_back (std::make_unique<ParameterKnob> (*this, address, tint, diameter, overDriveFraction, overDriveValue, help));
            addAndMakeVisible (*knobs.back());
        };
        add (OP::gain, OverDriveColours::shaped, 34, "How hard the sound is driven into the clipper");
        add (OP::threshold, OverDriveColours::lost, 34, "The level it is clipped at");
        add (OP::softness, OverDriveColours::shaped, 34, "Clip type: HARD to SOFT");
        add (OP::asymmetry, OverDriveColours::shaped, 34, "Clips the lower half earlier: even harmonics, like a tube");
        add (OP::crushBits, OverDriveColours::crush, 28, "Bit depth: fewer bits, higher steps");
        add (OP::crushRate, OverDriveColours::crush, 28, "Sample rate: lower, longer steps");
        add (OP::lowCut, OverDriveColours::filter, 28, "Takes lows away before the clipper");
        add (OP::tone, OverDriveColours::filter, 28, "Takes highs away after it");
        add (OP::level, Palette::faderTint, 28, "Level of the distorted sound, before MIX");
        add (OP::mix, Palette::faderTint, 28, "0 % the dry sound, 100 % the distorted one");
        crushButton.title = "CRUSH";
        crushButton.isOn = [this] { return isCrushing(); };
        crushButton.onClick = [this] { set (OP::crushOn, isCrushing() ? 0.0f : 1.0f); };
        crushButton.setTooltip ("Bit crusher on/off");
        valuesChanged();
        resized();
    }

    void paint (juce::Graphics& g) override
    {
        Editor::paint (g);
        drawTitle (g, "MyOverDrive", 4, 20);
        for (const auto& strip : { graph.getBounds().expanded (3), driveStrip, sections[0], sections[1], sections[2] })
            drawStrip (g, strip.toFloat());
        g.setColour (Palette::heading);
        g.setFont (font (8));
        g.drawText ("FILTER", sections[1].withTrimmedTop (3).withHeight (20), juce::Justification::centred, false);
        g.drawText ("OUTPUT", sections[2].withTrimmedTop (3).withHeight (20), juce::Justification::centred, false);
    }

    void resized() override
    {
        if (knobs.size() < 10)
            return;
        auto area = getLocalBounds().withTrimmedLeft (8).withTrimmedRight (8).withTrimmedTop (4).withTrimmedBottom (8);
        subtitle.setBounds (area.removeFromTop (20).withTrimmedRight (2).withTrimmedLeft (120));
        area.removeFromTop (4);
        channelLabel.setBounds (area.removeFromTop (ChannelLabel::height));
        area.removeFromTop (4);
        meters.setBounds (area.removeFromTop (MeterStrip::height));
        area.removeFromTop (4);
        graph.setBounds (area.removeFromTop (116 + 6).reduced (3));
        area.removeFromTop (4);
        driveStrip = area.removeFromTop (14 + ParameterKnob::heightFor (34));
        auto row = driveStrip.reduced (0, 7);
        for (size_t i = 0; i < 4; ++i)
            knobs[i]->setBounds (row.removeFromLeft (row.getWidth() / (int) (4 - i)));
        area.removeFromTop (4);
        auto bottom = area.removeFromTop (3 + 20 + 3 + ParameterKnob::heightFor (28) + 6);
        for (int i = 0; i < 3; ++i)
        {
            sections[i] = bottom.removeFromLeft ((bottom.getWidth() - 4 * (2 - i)) / (3 - i));
            bottom.removeFromLeft (4);
            auto pair = sections[i].withTrimmedTop (26).withTrimmedBottom (6);
            knobs[(size_t) (4 + 2 * i)]->setBounds (pair.removeFromLeft (pair.getWidth() / 2));
            knobs[(size_t) (5 + 2 * i)]->setBounds (pair);
        }
        crushButton.setBounds (sections[0].withTrimmedTop (3).withHeight (20).withSizeKeepingCentre (46, 20));
    }

protected:
    void valuesChanged() override
    {
        if (knobs.size() >= 6)
            for (const size_t i : { (size_t) 4, (size_t) 5 })
                knobs[i]->setAlpha (isCrushing() ? 1.0f : 0.5f);
    }
    void tick() override { graph.update (overDrive.takeDriveLevel(), meterInterval); }

private:
    fx::OverDriveKernel& overDrive;
    Subtitle subtitle { [this]
    {
        const float softness = value (OP::softness);
        return softness < 0.5f ? juce::String ("HARD CLIP") : (softness > 99.5f ? juce::String ("SOFT CLIP") : fx::format ("CLIP: SOFT %.0f%%", softness));
    } };
    ChannelLabel channelLabel;
    MeterStrip meters;
    OverDriveGraph graph;
    LitButton crushButton;
    std::vector<std::unique_ptr<ParameterKnob>> knobs;
    juce::Rectangle<int> driveStrip, sections[3];

    bool isCrushing() const { return value (OP::crushOn) >= 0.5f; }
};
} // namespace

juce::AudioProcessorEditor* makeOverDriveEditor (BuiltInProcessor& p) { return new OverDriveEditor (p); }
} // namespace mydaw::fxui
