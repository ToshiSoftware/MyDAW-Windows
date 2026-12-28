// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The editor look shared by the built-in effects (MyFXEditor.swift,
// MyFXTempoSyncEditor.swift): a header, the channel name, input and output
// meters and a row of faders, drawn like MyDAW's mixer.
//
// An Editor reads the kernel's parameter targets 30 times a second while it
// is on screen, so state restores and other windows move its controls too;
// its meters run on the same timer. Its controls are Controls: whenever a
// value changes, every Control in the editor refreshes from the values.
//
// The Mac's keys: ⌘ (fine steps) is Ctrl here, ⌥ (reset) is Alt.

#pragma once

#include "../BuiltInProcessor.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>

namespace mydaw::fxui
{
juce::Colour rgb (double r, double g, double b, double a = 1.0);

/** MyDAW's mixer colours, so the editors look like part of the same desk. */
namespace Palette
{
extern const juce::Colour background, panel, border, heading, value, well, faderTint, lit;
/** SwiftUI's green, yellow and red (dark mode). */
extern const juce::Colour green, yellow, red;
/** MyDAW's level readout colours. */
juce::Colour level (float linear);
} // namespace Palette

/** MyDAW's mixer meter taper: 0 dB at 84 % of the travel, -96 to +6 dB. */
namespace MeterScale
{
inline constexpr double ticks[] = { -48, -24, -12, -6, 0, 6 };
double fraction (double decibels);
double fractionForLevel (float linear);
/** "-∞" below -96 dB, else "+1.2" / "-3.4". */
juce::String label (float linear);
} // namespace MeterScale

juce::Font font (float size, bool bold = true);
juce::Font monoFont (float size, bool bold = true);
/** A section framed like a MyDAW channel strip. */
void drawStrip (juce::Graphics& g, juce::Rectangle<float> r);
/** A small rounded field (meter readouts, menus). */
void fillWell (juce::Graphics& g, juce::Rectangle<float> r, float radius = 2.0f);

/** One stereo meter: falling level, 1.5 s peak hold, the highest peak since
    the readout was last clicked, and whether a sample reached 0 dBFS. */
struct MeterState
{
    float left = 0, right = 0, holdLeft = 0, holdRight = 0, maximum = 0;
    double holdAge = 0;
    bool clipped = false;

    void update (float peakLeft, float peakRight, double interval);
    void clearPeaks() { maximum = 0; clipped = false; }
    bool operator== (const MeterState& o) const
    {
        return left == o.left && right == o.right && holdLeft == o.holdLeft && holdRight == o.holdRight
            && maximum == o.maximum && holdAge == o.holdAge && clipped == o.clipped;
    }
    bool operator!= (const MeterState& o) const { return ! (*this == o); }
};

/** A part of an editor that shows parameter values; refresh reads them anew. */
class Control : public juce::Component, public juce::SettableTooltipClient
{
public:
    virtual void refresh() {}
};

// Editor -----------------------------------------------------------------------------

class Editor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    static constexpr double meterInterval = 1.0 / 30;

    Editor (BuiltInProcessor& processor, int width, int height);
    ~Editor() override;

    BuiltInProcessor& effect;
    fx::Kernel& kernel;

    float value (int address) const;
    const fx::Parameter& parameter (int address) const;
    /** A change from the editor (clamped to the parameter's range). */
    void set (int address, float value);
    void reset (int address) { set (address, parameter (address).defaultValue); }

    MeterState input, output;
    juce::String channelName() const { return effect.channelName(); }

    /** Every Control in the editor reads the values again. */
    void refreshControls();

    void paint (juce::Graphics& g) override;
    /** The effect's name at the left of its header. */
    void drawTitle (juce::Graphics& g, const juce::String& title, int y, int height) const;

protected:
    /** Before the controls refresh: change what depends on values (a mode's faders). */
    virtual void valuesChanged() {}
    /** 30 times a second while on screen, after the meters moved. */
    virtual void tick() {}
    /** 30 times a second while not on screen. */
    virtual void hiddenTick() {}
    /** The components to repaint when the meters move. */
    std::vector<juce::Component*> meterViews;

private:
    std::map<int, float> values;
    juce::TooltipWindow tooltips { this, 700 };

    void timerCallback() override;
    bool readValues();
    static void refreshTree (juce::Component& component);
};

// Parts ------------------------------------------------------------------------------

/** The channel the effect is on, framed like the sections below it; "-" without one. */
class ChannelLabel : public Control
{
public:
    static constexpr int height = 20;
    explicit ChannelLabel (Editor& e);
    void paint (juce::Graphics& g) override;
    void refresh() override { repaint(); }

private:
    Editor& editor;
};

/** Small grey caption for the header's right side. */
class Subtitle : public Control
{
public:
    explicit Subtitle (std::function<juce::String()> text) : text (std::move (text)) {}
    void paint (juce::Graphics& g) override;
    void refresh() override { repaint(); }

private:
    std::function<juce::String()> text;
};

/** "IN"/"OUT", a horizontal L/R meter, optionally a CLIP lamp, and the
    maximum peak; clicking the readout or the lamp clears them. */
class MeterRow : public Control
{
public:
    static constexpr int labelWidth = 26, readoutWidth = 38, clipWidth = 8, height = 14;
    MeterRow (juce::String label, const MeterState& state, bool showsClip, std::function<void()> clear);
    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    juce::String getTooltip() override;

private:
    juce::String label;
    const MeterState& state;
    bool showsClip;
    std::function<void()> clear;
    juce::Rectangle<int> meterArea() const;
    juce::Rectangle<int> clipArea() const;
    juce::Rectangle<int> readoutArea() const;
};

/** MyDAW's meter bars turned sideways (green, yellow from -12 dB, red from -6 dB) with the hold line. */
void drawHorizontalMeter (juce::Graphics& g, juce::Rectangle<float> r, const MeterState& state);
/** The dB scale under the meters, across r. */
void drawMeterTicks (juce::Graphics& g, juce::Rectangle<float> r);

/** IN and OUT with their scale, in a strip (8 px inside). */
class MeterStrip : public Control
{
public:
    static constexpr int height = 8 + MeterRow::height * 2 + 6 + 6 + 9 + 8;
    MeterStrip (Editor& editor, bool showsClip);
    void paint (juce::Graphics& g) override;
    void resized() override;
    MeterRow inputRow, outputRow;

private:
    bool showsClip;
};

/** Text that turns into a field on double-click; Return commits, Esc cancels. */
class EditableValue : public juce::Label
{
public:
    std::function<void (const juce::String&)> onCommit;
    float fontSize = 10.0f;

    EditableValue();
    void show (const juce::String& text);
    /** Shrinks the text to fit, as SwiftUI's minimumScaleFactor. */
    void paint (juce::Graphics& g) override;

protected:
    void textWasEdited() override;
    juce::TextEditor* createEditorComponent() override;

private:
    juce::String shown;
};

/** MyDAW's volume fader: relative drag (a click does not jump), Ctrl for
    fine steps, Alt-click resets. Silver cap, as on MyDAW's track faders. */
class VerticalFader : public Control
{
public:
    static constexpr float capHeight = 30;
    std::function<double()> fraction;
    std::function<void (double)> onChange;
    std::function<void()> onReset, onDoubleClick;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void refresh() override { repaint(); }

private:
    std::optional<double> dragStart;
    bool resetting = false;
};

/** A horizontal fader: relative drag, Ctrl for fine steps, Alt-click or
    double-click for the default. A tick marks mark; with a detent the cap
    settles on it when dragged within 3 % of it. */
class HorizontalFader : public Control
{
public:
    static constexpr float capWidth = 12;
    std::function<double()> fraction;
    std::function<void (double)> onChange;
    std::function<void()> onReset;
    double mark = 0.5;
    std::optional<double> detent;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void mouseDoubleClick (const juce::MouseEvent& e) override;
    void refresh() override { repaint(); }

private:
    std::optional<double> dragStart;
    bool resetting = false;
};

/** What a fader column shows and does. fraction is the fader position (0
    bottom, 1 top); each effect keeps its own taper. */
struct FaderSpec
{
    juce::String name;
    juce::Colour nameColour = Palette::heading;
    std::function<juce::String()> text;
    std::function<double()> fraction;
    std::function<void (const juce::String&)> onType;
    std::function<void (double)> onChange;
    std::function<void()> onReset;
    std::function<void()> onDoubleClick;   // optional
};

/** The fader for a parameter through the editor. */
FaderSpec parameterFader (Editor& editor, int address, std::function<double (float)> fraction,
                          std::function<float (double)> value, juce::Colour nameColour = Palette::heading);
/** A fader that steps through the note lengths (shortest at the bottom),
    showing the length with the note type ("1/8T"); typing "1/8D" sets both. */
FaderSpec syncedFader (Editor& editor, const juce::String& name, int lengthAddress, int typeAddress,
                       juce::Colour nameColour = Palette::heading);

/** Name, value (double-click to type) and fader for one parameter. */
class FaderColumn : public Control
{
public:
    explicit FaderColumn (FaderSpec spec);
    void resized() override;
    void paint (juce::Graphics& g) override;
    void refresh() override;

private:
    FaderSpec spec;
    EditableValue valueField;
    VerticalFader fader;
};

/** Name, a knob and its value (double-click to type) (MyFXKnob.swift): vertical
    drag, Ctrl for fine steps, Alt-click for the default. */
class ParameterKnob : public Control
{
public:
    using Fraction = double (*) (const fx::Parameter&, float);
    using Value = float (*) (const fx::Parameter&, double);
    static constexpr int heightFor (int diameter) { return 9 + 2 + diameter + 2 + 12; }

    ParameterKnob (Editor& editor, int address, juce::Colour tint, float diameter, Fraction fraction, Value value,
                   const juce::String& help = {});
    void paint (juce::Graphics& g) override;
    void resized() override;
    void refresh() override;
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;

private:
    Editor& editor;
    const fx::Parameter& parameter;
    juce::Colour tint;
    float diameter;
    Fraction fraction;
    Value value;
    EditableValue valueField;
    std::optional<double> dragStart;
    bool isHeld = false;
    juce::Rectangle<float> dial() const;
};

/** Fader columns side by side; set anew when a mode changes them. */
class FaderRow : public Control
{
public:
    /** Space left empty at each side (two faders stay fader-wide). */
    int sideInset = 0;
    void setFaders (std::vector<FaderSpec> specs);
    void resized() override;

private:
    std::vector<std::unique_ptr<FaderColumn>> columns;
};

/** A small switch-like button, lit when on. Draws its title, or what drawLabel draws. */
class LitButton : public Control
{
public:
    juce::String title;
    float fontSize = 9.0f;
    juce::Colour litColour = Palette::lit;
    juce::Colour offTextColour = Palette::heading;
    std::function<bool()> isOn = [] { return false; };
    std::function<bool()> isEnabledNow = [] { return true; };
    std::function<void()> onClick;
    std::function<void (juce::Graphics&, juce::Rectangle<float>, juce::Colour)> drawLabel;

    void paint (juce::Graphics& g) override;
    void mouseUp (const juce::MouseEvent& e) override;
    void refresh() override { repaint(); }
};

/** Pull-down for a mode: a dark field that opens a standard menu. */
class MenuPicker : public Control
{
public:
    static constexpr int width = 118, height = 20;
    juce::StringArray options;
    std::function<int()> selection;
    std::function<void (int)> onSelect;

    void paint (juce::Graphics& g) override;
    void mouseDown (const juce::MouseEvent& e) override;
    void refresh() override { repaint(); }
};

/** SYNC, the note type (normal, triplet, dotted) and, while synced, the
    host's tempo with the time it gives. */
class TempoSyncRow : public Control, private juce::Timer
{
public:
    static constexpr int height = 20;
    TempoSyncRow (Editor& editor, fx::Tempo& tempo, int syncAddress, int lengthAddress, int typeAddress,
                  std::function<juce::String (double)> readout = milliseconds);
    static juce::String milliseconds (double seconds);
    void resized() override;
    void paint (juce::Graphics& g) override;
    void refresh() override { repaint(); }

private:
    Editor& editor;
    fx::Tempo& tempo;
    int syncAddress, lengthAddress, typeAddress;
    std::function<juce::String (double)> readout;
    LitButton sync, types[fx::noteTypeCount];
    bool isSynced() const { return editor.value (syncAddress) >= 0.5f; }
    /** The tempo arrives with the audio, so the readout is polled. */
    void timerCallback() override;
};

/** Header, channel name, IN/OUT meters and the fader strip (MyFXEditorView),
    300 × 424 or larger, with an optional picture between the meters and the
    faders. Subclasses put their parts in the header's right (accessories,
    right to left) and the fader strip. */
class StandardEditor : public Editor
{
public:
    StandardEditor (BuiltInProcessor& processor, const juce::String& title, int width, int height);
    void paint (juce::Graphics& g) override;
    void resized() override;

protected:
    juce::String title;
    ChannelLabel channelLabel;
    MeterStrip meters;
    /** Right-aligned in the header, with their own widths. */
    std::vector<juce::Component*> accessories;
    /** Between the meters and the faders, that high; none when null. */
    juce::Component* picture = nullptr;
    int pictureHeight = 0;
    /** Lays out the inside of the fader strip. */
    virtual void layoutFaderStrip (juce::Rectangle<int> inside) = 0;
    juce::Rectangle<int> faderStripBounds;
};
} // namespace mydaw::fxui
