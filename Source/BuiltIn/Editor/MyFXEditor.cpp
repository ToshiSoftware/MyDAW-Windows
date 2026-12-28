// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyFXEditor.h"
#include "../../Views/Theme.h"

namespace mydaw::fxui
{
juce::Colour rgb (double r, double g, double b, double a)
{
    return juce::Colour::fromFloatRGBA ((float) r, (float) g, (float) b, (float) a);
}

namespace Palette
{
const juce::Colour background = rgb (0.08, 0.09, 0.11);
const juce::Colour panel = rgb (0.13, 0.14, 0.16);
const juce::Colour border = juce::Colours::white.withAlpha (0.18f);
const juce::Colour heading = juce::Colours::white.withAlpha (0.55f);
const juce::Colour value = juce::Colours::white.withAlpha (0.9f);
const juce::Colour well = juce::Colours::black.withAlpha (0.75f);
const juce::Colour faderTint = rgb (0.85, 0.85, 0.85);
const juce::Colour lit = rgb (1.0, 0.62, 0.25);
const juce::Colour green { 0xff30d158 };
const juce::Colour yellow { 0xffffd60a };
const juce::Colour red { 0xffff453a };

juce::Colour level (float linear)
{
    const double db = linear > 0 ? 20 * std::log10 ((double) linear) : -1000.0;
    return db >= -6 ? red : (db >= -12 ? yellow : green);
}
} // namespace Palette

namespace MeterScale
{
static const std::pair<double, double> taper[] = {
    { -96, 0.0 }, { -72, 0.04 }, { -48, 0.126 }, { -36, 0.231 }, { -24, 0.391 },
    { -12, 0.551 }, { -6, 0.68 }, { 0, 0.84 }, { 6, 1.0 }
};

double fraction (double db)
{
    if (! (db > taper[0].first))
        return 0;
    if (db >= std::end (taper)[-1].first)
        return 1;
    for (size_t i = 1; i < std::size (taper); ++i)
        if (db <= taper[i].first)
        {
            const auto& lower = taper[i - 1];
            const auto& upper = taper[i];
            return lower.second + (db - lower.first) / (upper.first - lower.first) * (upper.second - lower.second);
        }
    return 1;
}

double fractionForLevel (float linear)
{
    return linear > 0 ? fraction (20 * std::log10 ((double) linear)) : 0;
}

juce::String label (float linear)
{
    if (! (linear > 0.000016f))
        return juce::String::fromUTF8 ("-\xe2\x88\x9e");   // -∞
    const double db = 20 * std::log10 ((double) linear);
    return fx::format (db >= 0.05 ? "+%.1f" : "%.1f", db);
}
} // namespace MeterScale

juce::Font font (float size, bool bold) { return Theme::font (size, bold); }
juce::Font monoFont (float size, bool bold) { return Theme::monoFont (size, bold); }

void drawStrip (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setColour (Palette::panel);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (Palette::border);
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
}

void fillWell (juce::Graphics& g, juce::Rectangle<float> r, float radius)
{
    g.setColour (Palette::well);
    g.fillRoundedRectangle (r, radius);
}

// MeterState --------------------------------------------------------------------------

void MeterState::update (float peakLeft, float peakRight, double interval)
{
    constexpr float fall = 0.926f;   // about 20 dB per second at 30 updates per second
    constexpr double holdSeconds = 1.5;
    left = std::max (peakLeft, left * fall);
    right = std::max (peakRight, right * fall);
    holdAge += interval;
    if (holdAge > holdSeconds)
    {
        holdLeft = left;
        holdRight = right;
        holdAge = 0;
    }
    else if (peakLeft >= holdLeft || peakRight >= holdRight)
    {
        holdLeft = std::max (holdLeft, peakLeft);
        holdRight = std::max (holdRight, peakRight);
        holdAge = 0;
    }
    maximum = std::max ({ maximum, peakLeft, peakRight });
    if (peakLeft >= 1 || peakRight >= 1)
        clipped = true;
}

// Editor ------------------------------------------------------------------------------

Editor::Editor (BuiltInProcessor& p, int width, int height)
    : juce::AudioProcessorEditor (p), effect (p), kernel (p.kernel())
{
    setOpaque (true);
    readValues();
    setSize (width, height);
    effect.onChannelNameChanged = [this] { refreshControls(); };
    startTimerHz (30);
}

Editor::~Editor()
{
    effect.onChannelNameChanged = nullptr;
    stopTimer();
}

float Editor::value (int address) const
{
    if (auto it = values.find (address); it != values.end())
        return it->second;
    return kernel.targetValue (address);
}

const fx::Parameter& Editor::parameter (int address) const
{
    auto* p = kernel.parameter (address);
    jassert (p != nullptr);
    return p != nullptr ? *p : kernel.parameters().front();
}

void Editor::set (int address, float newValue)
{
    if (kernel.parameter (address) == nullptr)
        return;
    effect.setParameter (address, newValue);
    const float applied = kernel.targetValue (address);
    if (auto it = values.find (address); it != values.end() && it->second == applied)
        return;
    values[address] = applied;
    valuesChanged();
    refreshControls();
}

bool Editor::readValues()
{
    bool changed = false;
    for (const auto& p : kernel.parameters())
    {
        const float v = kernel.targetValue (p.address);
        auto it = values.find (p.address);
        if (it == values.end() || it->second != v)
        {
            values[p.address] = v;
            changed = true;
        }
    }
    return changed;
}

void Editor::refreshControls()
{
    refreshTree (*this);
}

void Editor::refreshTree (juce::Component& component)
{
    for (auto* child : component.getChildren())
    {
        if (auto* control = dynamic_cast<Control*> (child))
            control->refresh();
        refreshTree (*child);
    }
}

void Editor::paint (juce::Graphics& g)
{
    g.fillAll (Palette::background);
}

void Editor::drawTitle (juce::Graphics& g, const juce::String& title, int y, int height) const
{
    g.setColour (juce::Colours::white.withAlpha (0.75f));
    g.setFont (font (11.0f));
    g.drawText (title, 10, y, getWidth() - 20, height, juce::Justification::centredLeft, false);
}

void Editor::timerCallback()
{
    // Meters run only while the editor is on screen (MyFXEditorViewController).
    if (! isShowing())
    {
        hiddenTick();
        return;
    }
    const auto peaks = kernel.takeMeterPeaks();
    const auto oldInput = input, oldOutput = output;
    input.update (peaks.inputLeft, peaks.inputRight, meterInterval);
    output.update (peaks.outputLeft, peaks.outputRight, meterInterval);
    if (input != oldInput || output != oldOutput)
        for (auto* view : meterViews)
            view->repaint();
    if (readValues())
    {
        valuesChanged();
        refreshControls();
    }
    tick();
}

// ChannelLabel ------------------------------------------------------------------------

ChannelLabel::ChannelLabel (Editor& e) : editor (e)
{
    setTooltip ("The channel this effect is on");
}

void ChannelLabel::paint (juce::Graphics& g)
{
    drawStrip (g, getLocalBounds().toFloat());
    const auto name = editor.channelName();
    g.setColour (Palette::value);
    g.setFont (font (11.0f));
    g.drawText (name.isEmpty() ? juce::String ("-") : name, getLocalBounds().reduced (8, 0),
                juce::Justification::centredLeft, true);
}

void Subtitle::paint (juce::Graphics& g)
{
    g.setColour (juce::Colours::white.withAlpha (0.45f));
    g.setFont (font (8.0f));
    g.drawText (text ? text() : juce::String(), getLocalBounds(), juce::Justification::centredRight, false);
}

// Meters ------------------------------------------------------------------------------

void drawHorizontalMeter (juce::Graphics& g, juce::Rectangle<float> r, const MeterState& state)
{
    const float barHeight = (r.getHeight() - 1) / 2;
    const float width = r.getWidth();
    const float yellowX = (float) MeterScale::fraction (-12) * width;
    const float redX = (float) MeterScale::fraction (-6) * width;
    const float zeroX = (float) MeterScale::fraction (0) * width;
    auto bar = [&] (float y, float level, float hold)
    {
        const juce::Rectangle<float> b (r.getX(), y, width, barHeight);
        g.setColour (Palette::well);
        g.fillRect (b);
        const float length = (float) MeterScale::fractionForLevel (level) * width;
        auto part = [&] (float from, float to, juce::Colour c)
        {
            const float end = std::min (length, to);
            if (end > from)
            {
                g.setColour (c);
                g.fillRect (juce::Rectangle<float> (b.getX() + from, y, end - from, barHeight));
            }
        };
        part (0, yellowX, Palette::green);
        part (yellowX, redX, Palette::yellow);
        part (redX, width, Palette::red);
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (b.getX() + zeroX, y, 1, barHeight));
        if (hold > 0.000016f)
        {
            const float x = (float) MeterScale::fractionForLevel (hold) * width;
            g.setColour (juce::Colours::white.withAlpha (0.9f));
            g.fillRect (juce::Rectangle<float> (b.getX() + std::max (0.0f, x - 1), y, 1, barHeight));
        }
    };
    bar (r.getY(), state.left, state.holdLeft);
    bar (r.getY() + barHeight + 1, state.right, state.holdRight);
}

void drawMeterTicks (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.setFont (monoFont (7.0f, false));
    for (double db : MeterScale::ticks)
    {
        const float x = r.getX() + (float) MeterScale::fraction (db) * r.getWidth();
        g.setColour (juce::Colours::white.withAlpha (db == 0 ? 0.85f : 0.5f));
        const auto text = db > 0 ? "+" + juce::String ((int) db) : juce::String ((int) db);
        g.drawText (text, juce::Rectangle<float> (x - 15, r.getY(), 30, r.getHeight()), juce::Justification::centred, false);
    }
}

MeterRow::MeterRow (juce::String l, const MeterState& s, bool clip, std::function<void()> c)
    : label (std::move (l)), state (s), showsClip (clip), clear (std::move (c))
{
}

juce::Rectangle<int> MeterRow::readoutArea() const
{
    return { getWidth() - readoutWidth, 0, readoutWidth, height };
}

juce::Rectangle<int> MeterRow::clipArea() const
{
    return { getWidth() - readoutWidth - 6 - clipWidth, (height - 11) / 2, clipWidth, 11 };
}

juce::Rectangle<int> MeterRow::meterArea() const
{
    const int right = showsClip ? clipArea().getX() - 6 : readoutArea().getX() - 6;
    return { labelWidth + 6, (height - 11) / 2, right - labelWidth - 6, 11 };
}

void MeterRow::paint (juce::Graphics& g)
{
    g.setColour (Palette::heading);
    g.setFont (font (8.0f));
    g.drawText (label, 0, 0, labelWidth, height, juce::Justification::centredLeft, false);
    auto meter = meterArea().toFloat();
    meter.setY (meter.getY() + 0.5f);
    drawHorizontalMeter (g, meter, state);
    if (showsClip)
    {
        auto lamp = clipArea().toFloat().translated (0, 0.5f);
        if (state.clipped)
        {
            g.setColour (Palette::red.withAlpha (0.35f));
            g.fillRoundedRectangle (lamp.expanded (1.5f), 2.5f);
        }
        g.setColour (state.clipped ? Palette::red : Palette::well);
        g.fillRoundedRectangle (lamp, 1.5f);
        g.setColour (Palette::border);
        g.drawRoundedRectangle (lamp.reduced (0.5f), 1.5f, 1.0f);
    }
    const auto readout = readoutArea().toFloat();
    const bool over = state.maximum >= 1;
    g.setColour (over ? Palette::red.withAlpha (0.85f) : Palette::well);
    g.fillRoundedRectangle (readout, 2.0f);
    g.setColour (over ? juce::Colours::white : Palette::level (state.maximum));
    g.setFont (monoFont (9.0f));
    g.drawText (MeterScale::label (state.maximum), readout, juce::Justification::centred, false);
}

void MeterRow::mouseDown (const juce::MouseEvent& e)
{
    if (readoutArea().contains (e.getPosition()) || (showsClip && clipArea().expanded (2).contains (e.getPosition())))
    {
        if (clear)
            clear();
        repaint();
    }
}

juce::String MeterRow::getTooltip()
{
    const auto p = getMouseXYRelative();
    if (readoutArea().contains (p))
        return "Peak since last click";
    if (showsClip && clipArea().expanded (2).contains (p))
        return "CLIP: a sample reached 0 dBFS (click to clear)";
    return SettableTooltipClient::getTooltip();
}

MeterStrip::MeterStrip (Editor& editor, bool clip)
    : inputRow ("IN", editor.input, clip, [&editor, clip] { clip ? editor.input.clearPeaks() : (void) (editor.input.maximum = 0); }),
      outputRow ("OUT", editor.output, clip, [&editor, clip] { clip ? editor.output.clearPeaks() : (void) (editor.output.maximum = 0); }),
      showsClip (clip)
{
    addAndMakeVisible (inputRow);
    addAndMakeVisible (outputRow);
}

void MeterStrip::resized()
{
    inputRow.setBounds (8, 8, getWidth() - 16, MeterRow::height);
    outputRow.setBounds (8, 8 + MeterRow::height + 6, getWidth() - 16, MeterRow::height);
}

void MeterStrip::paint (juce::Graphics& g)
{
    drawStrip (g, getLocalBounds().toFloat());
    const float left = 8 + MeterRow::labelWidth + 6;
    const float right = (float) getWidth() - 8 - MeterRow::readoutWidth - 6
                      - (showsClip ? (float) MeterRow::clipWidth + 6 : 0.0f);
    drawMeterTicks (g, { left, (float) (8 + 2 * MeterRow::height + 12), right - left, 9 });
}

// EditableValue -----------------------------------------------------------------------

EditableValue::EditableValue()
{
    setEditable (false, true, false);
    setJustificationType (juce::Justification::centred);
    setMinimumHorizontalScale (0.8f);
    setColour (juce::Label::textColourId, Palette::value);
    setColour (juce::Label::backgroundWhenEditingColourId, juce::Colours::black.withAlpha (0.6f));
    setColour (juce::Label::textWhenEditingColourId, Palette::value);
    setColour (juce::Label::outlineWhenEditingColourId, juce::Colours::transparentBlack);
    setColour (juce::TextEditor::highlightColourId, Palette::lit.withAlpha (0.4f));
    setColour (juce::CaretComponent::caretColourId, Palette::value);
    setFont (monoFont (fontSize));
    setTooltip ("Double-click to type a value");
}

void EditableValue::show (const juce::String& text)
{
    shown = text;
    setFont (monoFont (fontSize));
    if (! isBeingEdited())
        setText (text, juce::dontSendNotification);
}

void EditableValue::paint (juce::Graphics& g)
{
    if (isBeingEdited())
    {
        juce::Label::paint (g);
        return;
    }
    auto f = monoFont (fontSize);
    const float width = juce::GlyphArrangement::getStringWidth (f, getText());
    const float available = (float) getWidth() - 2;
    if (width > available && width > 0)
        f = f.withHeight (f.getHeight() * std::max (0.6f, available / width));
    g.setColour (findColour (juce::Label::textColourId));
    g.setFont (f);
    g.drawText (getText(), getLocalBounds(), juce::Justification::centred, false);
}

void EditableValue::textWasEdited()
{
    const auto typed = getText();
    setText (shown, juce::dontSendNotification);
    if (onCommit)
        onCommit (typed);
}

juce::TextEditor* EditableValue::createEditorComponent()
{
    auto* field = juce::Label::createEditorComponent();
    field->setJustification (juce::Justification::centred);
    field->setIndents (2, 1);
    field->setBorder ({});
    return field;
}

// VerticalFader -----------------------------------------------------------------------

void VerticalFader::paint (juce::Graphics& g)
{
    const float w = (float) getWidth(), h = (float) getHeight();
    const float travel = std::max (1.0f, h - capHeight);
    const float cx = w / 2;

    // Ticks: two columns, 11 marks, majors at the ends and the middle.
    for (int i = 0; i <= 10; ++i)
    {
        const bool major = i % 5 == 0;
        const float y = std::round (capHeight / 2 + (float) i * (travel - 1) / 10);
        const float tw = major ? 7.0f : 4.0f;
        g.setColour (juce::Colours::white.withAlpha (major ? 0.5f : 0.25f));
        g.fillRect (juce::Rectangle<float> (cx - 10.5f - tw / 2, y, tw, 1));
        g.fillRect (juce::Rectangle<float> (cx + 10.5f - tw / 2, y, tw, 1));
    }
    g.setColour (Palette::well);
    g.fillRoundedRectangle ({ cx - 2, capHeight / 2, 4, std::max (0.0f, h - capHeight) }, 2.0f);

    // Cap.
    const double f = juce::jlimit (0.0, 1.0, fraction ? fraction() : 0.0);
    const juce::Rectangle<float> cap (std::round (cx - 11), std::round ((float) (1 - f) * travel), 22, capHeight);
    g.setColour (juce::Colours::black.withAlpha (0.3f));
    g.fillRoundedRectangle (cap.translated (0, 1.5f).expanded (0.5f), 3.5f);
    juce::ColourGradient gradient (Palette::faderTint.withAlpha (0.95f), cap.getX(), cap.getY(),
                                   Palette::faderTint.withAlpha (0.95f), cap.getX(), cap.getBottom(), false);
    gradient.addColour (0.5, Palette::faderTint.withAlpha (0.45f));
    g.setGradientFill (gradient);
    g.fillRoundedRectangle (cap, 3.0f);
    const float linesTop = cap.getY() + (capHeight - 17) / 2;
    for (int i = 0; i < 5; ++i)
    {
        g.setColour (i == 2 ? juce::Colours::white : juce::Colours::black.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (cap.getX() + 3, linesTop + (float) i * 4, cap.getWidth() - 6, 1));
    }
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.drawRoundedRectangle (cap.reduced (0.5f), 3.0f, 1.0f);
}

void VerticalFader::mouseDown (const juce::MouseEvent& e)
{
    dragStart.reset();
    resetting = e.mods.isAltDown();
    if (resetting && onReset)
        onReset();
}

void VerticalFader::mouseDrag (const juce::MouseEvent& e)
{
    if (resetting || ! onChange)
        return;
    const int dy = e.getDistanceFromDragStartY();
    if (! dragStart.has_value())
    {
        if (dy == 0)
            return;
        dragStart = fraction ? fraction() : 0.0;
    }
    const float travel = std::max (1.0f, (float) getHeight() - capHeight);
    const double fine = e.mods.isCtrlDown() ? 0.15 : 1.0;
    onChange (juce::jlimit (0.0, 1.0, *dragStart - (double) dy / travel * fine));
}

void VerticalFader::mouseUp (const juce::MouseEvent&)
{
    dragStart.reset();
    resetting = false;
}

void VerticalFader::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mods.isAltDown() && onDoubleClick)
        onDoubleClick();
}

// HorizontalFader ---------------------------------------------------------------------

void HorizontalFader::paint (juce::Graphics& g)
{
    const float w = (float) getWidth(), h = (float) getHeight();
    const float travel = std::max (1.0f, w - capWidth);
    g.setColour (Palette::well);
    g.fillRoundedRectangle ({ capWidth / 2, h / 2 - 2, travel, 4 }, 2.0f);
    g.setColour (juce::Colours::white.withAlpha (0.35f));
    g.fillRect (juce::Rectangle<float> (std::round (capWidth / 2 + travel * (float) mark), h / 2 - 5, 1, 10));

    const double f = juce::jlimit (0.0, 1.0, fraction ? fraction() : 0.0);
    const juce::Rectangle<float> cap (std::round ((float) f * travel), 0, capWidth, h);
    juce::ColourGradient gradient (Palette::faderTint.withAlpha (0.95f), cap.getX(), 0,
                                   Palette::faderTint.withAlpha (0.95f), cap.getRight(), 0, false);
    gradient.addColour (0.5, Palette::faderTint.withAlpha (0.45f));
    g.setGradientFill (gradient);
    g.fillRoundedRectangle (cap, 2.0f);
    g.setColour (juce::Colours::white);
    g.fillRect (juce::Rectangle<float> (cap.getCentreX() - 0.5f, cap.getY(), 1, h));
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.drawRoundedRectangle (cap.reduced (0.5f), 2.0f, 1.0f);
}

void HorizontalFader::mouseDown (const juce::MouseEvent& e)
{
    dragStart.reset();
    resetting = e.mods.isAltDown();
    if (resetting && onReset)
        onReset();
}

void HorizontalFader::mouseDrag (const juce::MouseEvent& e)
{
    if (resetting || ! onChange)
        return;
    const int dx = e.getDistanceFromDragStartX();
    if (! dragStart.has_value())
    {
        if (dx == 0)
            return;
        dragStart = fraction ? fraction() : 0.0;
    }
    const float travel = std::max (1.0f, (float) getWidth() - capWidth);
    const double fine = e.mods.isCtrlDown() ? 0.15 : 1.0;
    double moved = juce::jlimit (0.0, 1.0, *dragStart + (double) dx / travel * fine);
    if (detent.has_value() && std::abs (moved - *detent) < 0.03)
        moved = *detent;
    onChange (moved);
}

void HorizontalFader::mouseUp (const juce::MouseEvent&)
{
    dragStart.reset();
    resetting = false;
}

void HorizontalFader::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! e.mods.isAltDown() && onReset)
        onReset();
}

// Faders ------------------------------------------------------------------------------

FaderSpec parameterFader (Editor& editor, int address, std::function<double (float)> fraction,
                          std::function<float (double)> value, juce::Colour nameColour)
{
    const auto& parameter = editor.parameter (address);
    FaderSpec spec;
    spec.name = parameter.displayName;
    spec.nameColour = nameColour;
    spec.text = [&editor, &parameter, address] { return parameter.displayString (editor.value (address)); };
    spec.fraction = [&editor, address, fraction] { return fraction (editor.value (address)); };
    spec.onType = [&editor, &parameter, address] (const juce::String& text)
    {
        if (auto typed = parameter.valueFromString (text))
            editor.set (address, *typed);
    };
    spec.onChange = [&editor, address, value] (double f) { editor.set (address, value (f)); };
    spec.onReset = [&editor, address] { editor.reset (address); };
    return spec;
}

FaderSpec syncedFader (Editor& editor, const juce::String& name, int lengthAddress, int typeAddress,
                       juce::Colour nameColour)
{
    constexpr double steps = fx::noteLengthCount - 1;
    FaderSpec spec;
    spec.name = name;
    spec.nameColour = nameColour;
    spec.text = [&editor, lengthAddress, typeAddress]
    {
        return fx::noteValueString (fx::noteLengthFrom (editor.value (lengthAddress)),
                                    fx::noteTypeFrom (editor.value (typeAddress)));
    };
    spec.fraction = [&editor, lengthAddress] { return (double) (int) fx::noteLengthFrom (editor.value (lengthAddress)) / steps; };
    spec.onType = [&editor, lengthAddress, typeAddress] (const juce::String& text)
    {
        if (auto parsed = fx::parseNoteValue (text))
        {
            editor.set (lengthAddress, (float) (int) parsed->first);
            editor.set (typeAddress, (float) (int) parsed->second);
        }
    };
    spec.onChange = [&editor, lengthAddress] (double f)
    {
        const float step = (float) std::round (juce::jlimit (0.0, 1.0, f) * steps);
        if (step != editor.value (lengthAddress))
            editor.set (lengthAddress, step);
    };
    spec.onReset = [&editor, lengthAddress] { editor.set (lengthAddress, (float) (int) fx::NoteLength::quarter); };
    return spec;
}

FaderColumn::FaderColumn (FaderSpec s) : spec (std::move (s))
{
    valueField.onCommit = spec.onType;
    fader.fraction = spec.fraction;
    fader.onChange = spec.onChange;
    fader.onReset = spec.onReset;
    fader.onDoubleClick = spec.onDoubleClick;
    fader.setTooltip (spec.onDoubleClick == nullptr
                          ? "Drag; Ctrl-drag for fine steps; Alt-click for the default"
                          : "Drag; Ctrl-drag for fine steps; Alt-click for the default; double-click for 0 dB");
    addAndMakeVisible (valueField);
    addAndMakeVisible (fader);
    refresh();
}

void FaderColumn::resized()
{
    valueField.setBounds (3, 15, getWidth() - 6, 16);
    fader.setBounds (0, 35, getWidth(), std::max (0, getHeight() - 35));
}

void FaderColumn::paint (juce::Graphics& g)
{
    g.setColour (spec.nameColour);
    g.setFont (font (9.0f));
    g.drawText (spec.name, 0, 0, getWidth(), 11, juce::Justification::centred, false);
}

void FaderColumn::refresh()
{
    valueField.show (spec.text ? spec.text() : juce::String());
    fader.repaint();
}

void FaderRow::setFaders (std::vector<FaderSpec> specs)
{
    columns.clear();
    for (auto& spec : specs)
    {
        columns.push_back (std::make_unique<FaderColumn> (std::move (spec)));
        addAndMakeVisible (*columns.back());
    }
    resized();
}

void FaderRow::resized()
{
    if (columns.empty())
        return;
    const auto inside = getLocalBounds().reduced (sideInset, 0);
    const float width = (float) inside.getWidth() / (float) columns.size();
    for (size_t i = 0; i < columns.size(); ++i)
    {
        const int left = inside.getX() + juce::roundToInt (width * (float) i);
        const int right = inside.getX() + juce::roundToInt (width * (float) (i + 1));
        columns[i]->setBounds (left, 0, right - left, getHeight());
    }
}

// ParameterKnob -----------------------------------------------------------------------

ParameterKnob::ParameterKnob (Editor& e, int address, juce::Colour t, float d, Fraction f, Value v, const juce::String& help)
    : editor (e), parameter (e.parameter (address)), tint (t), diameter (d), fraction (f), value (v)
{
    const juce::String keys ("Drag; Ctrl-drag for fine steps; Alt-click for the default");
    setTooltip (help.isEmpty() ? keys : help + "\n" + keys);
    valueField.onCommit = [this] (const juce::String& text)
    {
        if (const auto typed = parameter.valueFromString (text))
            editor.set (parameter.address, *typed);
    };
    addAndMakeVisible (valueField);
    refresh();
}

juce::Rectangle<float> ParameterKnob::dial() const
{
    return { ((float) getWidth() - diameter) / 2, 11, diameter, diameter };
}

void ParameterKnob::resized()
{
    valueField.setBounds (0, 9 + 2 + (int) diameter + 2, getWidth(), 12);
}

void ParameterKnob::refresh()
{
    valueField.show (parameter.displayString (editor.value (parameter.address)));
    repaint();
}

void ParameterKnob::paint (juce::Graphics& g)
{
    g.setColour (Palette::heading);
    g.setFont (font (8.0f));
    g.drawText (parameter.displayName, juce::Rectangle<int> (-4, 0, getWidth() + 8, 10), juce::Justification::centred, false);

    constexpr float first = -0.75f * juce::MathConstants<float>::pi, sweep = 1.5f * juce::MathConstants<float>::pi;
    const float f = (float) juce::jlimit (0.0, 1.0, fraction (parameter, editor.value (parameter.address)));
    const auto ring = dial().reduced (1.5f), body = dial().reduced (5.5f);
    g.setGradientFill (juce::ColourGradient (juce::Colour::greyLevel (0.26f), body.getX(), body.getY(),
                                             juce::Colour::greyLevel (0.1f), body.getX(), body.getBottom(), false));
    g.fillEllipse (body);
    auto arc = [&] (float to, juce::Colour colour)
    {
        juce::Path path;
        path.addCentredArc (ring.getCentreX(), ring.getCentreY(), ring.getWidth() / 2, ring.getHeight() / 2, 0, first, first + sweep * to, true);
        g.setColour (colour);
        g.strokePath (path, juce::PathStrokeType (3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };
    arc (1, Palette::well);
    if (f > 0)
        arc (f, tint);
    const float length = diameter * 0.28f;
    juce::Path pointer;
    pointer.addRoundedRectangle (-1.0f, -diameter * 0.2f - length / 2, 2.0f, length, 1.0f);
    g.setColour (juce::Colours::white.withAlpha (0.9f));
    g.fillPath (pointer, juce::AffineTransform::rotation (first + sweep * f).translated (ring.getCentre()));
}

void ParameterKnob::mouseDown (const juce::MouseEvent& e)
{
    dragStart.reset();
    isHeld = dial().expanded (4).contains (e.position) && ! e.mods.isAltDown();
    if (dial().expanded (4).contains (e.position) && e.mods.isAltDown())
        editor.reset (parameter.address);
}

void ParameterKnob::mouseDrag (const juce::MouseEvent& e)
{
    const int dy = e.getDistanceFromDragStartY();
    if (! isHeld || (! dragStart.has_value() && dy == 0))
        return;
    if (! dragStart.has_value())
        dragStart = fraction (parameter, editor.value (parameter.address));
    editor.set (parameter.address, value (parameter, juce::jlimit (0.0, 1.0, *dragStart - (double) dy / 140 * (e.mods.isCtrlDown() ? 0.15 : 1.0))));
}

void ParameterKnob::mouseUp (const juce::MouseEvent&)
{
    dragStart.reset();
    isHeld = false;
}

// Buttons and menus -------------------------------------------------------------------

void LitButton::paint (juce::Graphics& g)
{
    const bool on = isOn();
    const float alpha = isEnabledNow() ? 1.0f : 0.4f;
    const auto r = getLocalBounds().toFloat();
    g.setColour ((on ? litColour : Palette::well).withMultipliedAlpha (alpha));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (Palette::border.withMultipliedAlpha (alpha));
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
    const auto textColour = (on ? juce::Colours::black.withAlpha (0.85f) : offTextColour).withMultipliedAlpha (alpha);
    if (drawLabel)
    {
        drawLabel (g, r, textColour);
        return;
    }
    g.setColour (textColour);
    g.setFont (font (fontSize));
    g.drawText (title, r, juce::Justification::centred, false);
}

void LitButton::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || ! getLocalBounds().contains (e.getPosition()) || ! isEnabledNow())
        return;
    if (onClick)
        onClick();
}

void MenuPicker::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    fillWell (g, r, 3.0f);
    g.setColour (Palette::border);
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
    const int index = selection ? selection() : -1;
    g.setColour (Palette::value);
    g.setFont (font (10.0f));
    g.drawText (juce::isPositiveAndBelow (index, options.size()) ? options[index] : juce::String(),
                r.withTrimmedLeft (8).withTrimmedRight (20), juce::Justification::centredLeft, true);
    // Chevron.
    juce::Path chevron;
    const float cx = r.getRight() - 12, cy = r.getCentreY();
    chevron.startNewSubPath (cx - 3, cy - 1.5f);
    chevron.lineTo (cx, cy + 1.5f);
    chevron.lineTo (cx + 3, cy - 1.5f);
    g.setColour (Palette::heading);
    g.strokePath (chevron, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void MenuPicker::mouseDown (const juce::MouseEvent&)
{
    juce::PopupMenu menu;
    const int current = selection ? selection() : -1;
    for (int i = 0; i < options.size(); ++i)
        menu.addItem (i + 1, options[i], true, i == current);
    juce::Component::SafePointer<MenuPicker> self (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this),
                        [self] (int result)
                        {
                            if (self != nullptr && result > 0 && self->onSelect)
                                self->onSelect (result - 1);
                        });
}

// TempoSyncRow ------------------------------------------------------------------------

TempoSyncRow::TempoSyncRow (Editor& e, fx::Tempo& t, int syncA, int lengthA, int typeA,
                            std::function<juce::String (double)> r)
    : editor (e), tempo (t), syncAddress (syncA), lengthAddress (lengthA), typeAddress (typeA), readout (std::move (r))
{
    sync.title = "SYNC";
    sync.isOn = [this] { return isSynced(); };
    sync.onClick = [this] { editor.set (syncAddress, isSynced() ? 0.0f : 1.0f); };
    sync.setTooltip ("Follow the host's tempo");
    addAndMakeVisible (sync);
    for (int i = 0; i < fx::noteTypeCount; ++i)
    {
        auto& b = types[i];
        const auto type = (fx::NoteType) i;
        b.title = type == fx::NoteType::normal ? juce::String ("N") : fx::noteTypeSuffix (type);
        b.isOn = [this, type] { return isSynced() && fx::noteTypeFrom (editor.value (typeAddress)) == type; };
        b.isEnabledNow = [this] { return isSynced(); };
        b.onClick = [this, i] { editor.set (typeAddress, (float) i); };
        b.setTooltip (fx::noteTypeName (type));
        addAndMakeVisible (b);
    }
    startTimer (250);
}

void TempoSyncRow::timerCallback()
{
    if (isSynced() && isShowing())
        repaint();
}

juce::String TempoSyncRow::milliseconds (double seconds)
{
    return seconds < 10 ? fx::format ("%.0f ms", seconds * 1000) : fx::format ("%.1f s", seconds);
}

void TempoSyncRow::resized()
{
    int x = 6;
    sync.setBounds (x, 0, 40, height);
    x += 46;
    for (auto& b : types)
    {
        b.setBounds (x, 0, 22, height);
        x += 28;
    }
}

void TempoSyncRow::paint (juce::Graphics& g)
{
    if (! isSynced())
        return;
    const double seconds = tempo.seconds (fx::noteLengthFrom (editor.value (lengthAddress)),
                                          fx::noteTypeFrom (editor.value (typeAddress)));
    const int left = types[fx::noteTypeCount - 1].getRight() + 4;
    g.setColour (Palette::heading);
    g.setFont (font (9.0f));
    g.drawText (fx::format ("%.0f BPM  ", tempo.beatsPerMinute()) + readout (seconds),
                juce::Rectangle<int> (left, 0, getWidth() - 6 - left, height), juce::Justification::centredRight, true);
}

// StandardEditor ----------------------------------------------------------------------

StandardEditor::StandardEditor (BuiltInProcessor& p, const juce::String& t, int width, int height)
    : Editor (p, width, height), title (t), channelLabel (*this), meters (*this, false)
{
    addAndMakeVisible (channelLabel);
    addAndMakeVisible (meters);
    meterViews.push_back (&meters);
}

void StandardEditor::paint (juce::Graphics& g)
{
    Editor::paint (g);
    g.setColour (juce::Colours::white.withAlpha (0.75f));
    g.setFont (font (11.0f));
    g.drawText (title, 12, 0, getWidth() - 24, 24, juce::Justification::centredLeft, false);
    if (! faderStripBounds.isEmpty())
        drawStrip (g, faderStripBounds.toFloat());
}

void StandardEditor::resized()
{
    auto area = getLocalBounds().withTrimmedLeft (8).withTrimmedRight (8).withTrimmedBottom (8);
    auto header = area.removeFromTop (24).reduced (4, 0);
    for (auto* accessory : accessories)
    {
        const int w = accessory->getWidth(), h = accessory->getHeight();
        accessory->setBounds (header.getRight() - w, header.getCentreY() - h / 2, w, h);
        header.removeFromRight (w + 6);
    }
    area.removeFromTop (6);
    channelLabel.setBounds (area.removeFromTop (ChannelLabel::height));
    area.removeFromTop (6);
    meters.setBounds (area.removeFromTop (MeterStrip::height));
    area.removeFromTop (6);
    if (picture != nullptr)
    {
        picture->setBounds (area.removeFromTop (pictureHeight));
        area.removeFromTop (6);
    }
    faderStripBounds = area;
    layoutFaderStrip (area.withTrimmedLeft (2).withTrimmedRight (2).withTrimmedTop (8).withTrimmedBottom (10));
}
} // namespace mydaw::fxui
