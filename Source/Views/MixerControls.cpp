// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MixerControls.h"
#include "../Models/MixerScale.h"

namespace mydaw
{
using namespace Theme;

namespace
{
/** Ctrl-drag is fine (⌘ on the Mac). */
double fineFactor (const juce::ModifierKeys& mods) { return mods.isCtrlDown() ? 0.15 : 1.0; }
} // namespace

// VolumeFader -------------------------------------------------------------------------

void VolumeFader::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const float travel = std::max (1.0f, b.getHeight() - capHeight);
    const double fraction = MixerScale::fractionForGain (getGain ? getGain() : 1.0f);

    // Slot.
    g.setColour (black (0.75));
    g.fillRoundedRectangle (juce::Rectangle<float> (b.getCentreX() - 2.0f, capHeight / 2.0f, 4.0f, travel), 2.0f);

    // Cap: 22 wide, a gradient of the tint, five grip lines (the middle one white).
    const auto cap = juce::Rectangle<float> (b.getCentreX() - 11.0f, (float) (1.0 - fraction) * travel, 22.0f, capHeight);
    g.setColour (black (0.3));
    g.fillRoundedRectangle (cap.translated (0.0f, 1.0f).expanded (0.5f), 3.0f);
    juce::ColourGradient gradient (tint.withAlpha (0.95f), cap.getX(), cap.getY(), tint.withAlpha (0.95f), cap.getX(), cap.getBottom(), false);
    gradient.addColour (0.5, tint.withAlpha (0.45f));
    g.setGradientFill (gradient);
    g.fillRoundedRectangle (cap, 3.0f);
    const float lineSpacing = 4.0f;   // 1 px lines, 3 px apart
    const float firstLine = cap.getCentreY() - 2.0f * lineSpacing - 0.5f;
    for (int i = 0; i < 5; ++i)
    {
        g.setColour (i == 2 ? juce::Colours::white : black (0.35));
        g.fillRect (cap.getX() + 3.0f, firstLine + (float) i * lineSpacing, cap.getWidth() - 6.0f, 1.0f);
    }
    g.setColour (black (0.6));
    g.drawRoundedRectangle (cap.reduced (0.5f), 3.0f, 1.0f);
}

void VolumeFader::mouseDown (const juce::MouseEvent& e)
{
    dragStartFraction.reset();
    if (e.mods.isAltDown() && onChange)
    {
        // Alt-click: back to 0 dB.
        onChange (MixerGain::unity);
        if (onEnd)
            onEnd();
        repaint();
    }
}

void VolumeFader::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isAltDown() || ! onChange)
        return;
    if (! dragStartFraction.has_value())
    {
        if (e.getDistanceFromDragStartY() == 0)
            return;
        dragStartFraction = MixerScale::fractionForGain (getGain ? getGain() : 1.0f);
    }
    const double travel = std::max (1.0, (double) getHeight() - capHeight);
    const double next = juce::jlimit (0.0, 1.0, *dragStartFraction - e.getDistanceFromDragStartY() / travel * fineFactor (e.mods));
    onChange (MixerScale::gainForFraction (next));
    repaint();
}

void VolumeFader::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isAltDown())
        return;
    dragStartFraction.reset();
    if (onEnd)
        onEnd();
}

// FaderScale --------------------------------------------------------------------------

void FaderScale::paint (juce::Graphics& g)
{
    const float travel = std::max (1.0f, (float) getHeight() - VolumeFader::capHeight);
    g.setFont (monoFont (7.0f));
    // A short fader leaves out the labels that would overlap an earlier one.
    constexpr float minimumDistance = 6.5f;
    std::vector<float> drawn;
    for (double db : MixerScale::ticks)
    {
        const float y = VolumeFader::capHeight / 2.0f + (float) (1.0 - MixerScale::fraction (db)) * travel;
        if (std::any_of (drawn.begin(), drawn.end(), [y] (float other) { return std::abs (other - y) < minimumDistance; }))
            continue;
        drawn.push_back (y);
        g.setColour (white (db == 0.0 ? 0.85 : 0.5));
        g.drawText (db > 0 ? "+" + juce::String ((int) db) : juce::String ((int) db),
                    juce::Rectangle<float> (0.0f, y - 5.0f, (float) getWidth(), 10.0f), juce::Justification::centredRight, false);
    }
}

// PanControl --------------------------------------------------------------------------

void PanControl::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const float pan = getPan ? getPan() : 0.0f;
    const float centre = b.getWidth() / 2.0f;
    const float x = centre + pan * centre;
    g.setColour (black (0.75));
    g.fillRoundedRectangle (b, 2.0f);
    g.setColour (tint.withAlpha (0.85f));
    g.fillRect (std::min (x, centre), 0.0f, std::max (1.0f, std::abs (x - centre)), b.getHeight());
    g.setColour (white (0.9));
    g.fillRect (x - 1.0f, 0.0f, 2.0f, b.getHeight());
}

void PanControl::mouseDown (const juce::MouseEvent& e)
{
    dragStartPan.reset();
    if (e.mods.isAltDown() && onChange)
    {
        onChange (0.0f);   // Alt-click centres
        if (onEnd)
            onEnd();
        repaint();
    }
}

void PanControl::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isAltDown() || ! onChange)
        return;
    if (! dragStartPan.has_value())
    {
        if (e.getDistanceFromDragStartX() == 0)
            return;
        dragStartPan = getPan ? getPan() : 0.0f;
    }
    const float centre = std::max (1.0f, (float) getWidth() / 2.0f);
    onChange (juce::jlimit (-1.0f, 1.0f, *dragStartPan + (float) e.getDistanceFromDragStartX() / centre * (float) fineFactor (e.mods)));
    repaint();
}

void PanControl::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isAltDown())
        return;
    dragStartPan.reset();
    if (onEnd)
        onEnd();
}

// SendLevelBar ------------------------------------------------------------------------

void SendLevelBar::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const double fraction = MixerScale::fractionForGain (getGain ? getGain() : 0.0f);
    g.setColour (black (0.75));
    g.fillRoundedRectangle (b, 2.0f);
    g.setColour (tint.withAlpha (0.9f));
    g.fillRoundedRectangle (b.withWidth ((float) fraction * b.getWidth()), 2.0f);
    g.setColour (white (0.35));
    g.fillRect ((float) MixerScale::fraction (0.0) * b.getWidth(), 0.0f, 1.0f, b.getHeight());
}

void SendLevelBar::mouseDown (const juce::MouseEvent& e)
{
    dragStartFraction.reset();
    if (e.mods.isAltDown() && onSet)
    {
        onSet (MixerGain::unity);
        if (onEnd)
            onEnd();
        repaint();
    }
}

void SendLevelBar::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isAltDown() || ! onSet)
        return;
    if (! dragStartFraction.has_value())
    {
        if (e.getDistanceFromDragStartX() == 0)
            return;
        dragStartFraction = MixerScale::fractionForGain (getGain ? getGain() : 0.0f);
    }
    const double width = std::max (1, getWidth());
    const double next = juce::jlimit (0.0, 1.0, *dragStartFraction + e.getDistanceFromDragStartX() / width * fineFactor (e.mods));
    onSet (MixerScale::gainForFraction (next));
    repaint();
}

void SendLevelBar::mouseUp (const juce::MouseEvent& e)
{
    if (e.mods.isAltDown())
        return;
    dragStartFraction.reset();
    if (onEnd)
        onEnd();
}

// StereoMeter -------------------------------------------------------------------------

void StereoMeter::update (StereoPeak reading)
{
    // Fast attack, falling back by 0.82 a reading (StereoPeak.falling).
    auto fall = [] (float now, float before)
    {
        const float v = std::max (now, before * 0.82f);
        return v < 1e-5f ? 0.0f : v;
    };
    const StereoPeak peak { fall (reading.left, shown.left), fall (reading.right, shown.right) };
    if (peak.left == shown.left && peak.right == shown.right)
        return;
    shown = peak;
    const auto now = juce::Time::getMillisecondCounter();
    const bool expired = now - holdSince > 1500;
    if (peak.left >= hold.left || peak.right >= hold.right || expired)
    {
        hold = expired ? peak : StereoPeak { std::max (hold.left, peak.left), std::max (hold.right, peak.right) };
        holdSince = now;
    }
    repaint();
}

void StereoMeter::paint (juce::Graphics& g)
{
    const float travel = std::max (1.0f, (float) getHeight() - VolumeFader::capHeight);
    const float bottom = (float) getHeight() - VolumeFader::capHeight / 2.0f;   // the fader's 0 fraction
    const float barWidth = 5.0f;
    const float left = ((float) getWidth() - (barWidth * 2.0f + 1.0f)) / 2.0f;
    auto bar = [&] (float x, float level, float holdLevel)
    {
        g.setColour (black (0.75));
        g.fillRect (x, bottom - travel, barWidth, travel);
        const float height = (float) MixerScale::fractionForGain (level) * travel;
        const float yellowStart = (float) MixerScale::fraction (-12.0) * travel;
        const float redStart = (float) MixerScale::fraction (-6.0) * travel;
        const struct { float from, to; juce::Colour c; } bands[] = {
            { 0.0f, yellowStart, green }, { yellowStart, redStart, Theme::yellow }, { redStart, travel, red }
        };
        for (const auto& band : bands)
            if (height > band.from)
            {
                g.setColour (band.c);
                const float top = std::min (height, band.to);
                g.fillRect (x, bottom - top, barWidth, top - band.from);
            }
        if (holdLevel > 0.0001f)
        {
            g.setColour (white (0.85));
            const float y = std::min ((float) MixerScale::fractionForGain (holdLevel) * travel, travel);
            g.fillRect (x, bottom - y, barWidth, 1.0f);
        }
    };
    bar (left, shown.left, hold.left);
    bar (left + barWidth + 1.0f, shown.right, hold.right);
}

// EditableValueText -------------------------------------------------------------------

EditableValueText::EditableValueText()
{
    editor.setJustification (juce::Justification::centred);
    editor.setColour (juce::TextEditor::backgroundColourId, black (0.6));
    editor.setColour (juce::TextEditor::textColourId, white (0.9));
    editor.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    editor.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
    editor.setIndents (1, 0);
    editor.onReturnKey = [this] { finish (true); };
    editor.onEscapeKey = [this] { finish (false); };
    editor.onFocusLost = [this] { finish (true); };
    addChildComponent (editor);
}

void EditableValueText::paint (juce::Graphics& g)
{
    if (editor.isVisible() || ! getText)
        return;
    g.setColour (textColour);
    g.setFont (textFont);
    g.drawText (getText(), getLocalBounds().toFloat(), justification, true);
}

void EditableValueText::resized()
{
    editor.setBounds (getLocalBounds());
}

void EditableValueText::mouseDoubleClick (const juce::MouseEvent&)
{
    if (! getText)
        return;
    editor.setFont (textFont);
    editor.setText (getText(), juce::dontSendNotification);
    editor.setVisible (true);
    editor.grabKeyboardFocus();
    editor.selectAll();
    repaint();
}

void EditableValueText::finish (bool commit)
{
    if (! editor.isVisible())
        return;
    editor.setVisible (false);
    const auto text = editor.getText();
    repaint();
    if (commit && onCommit)
        onCommit (text);
}
} // namespace mydaw
