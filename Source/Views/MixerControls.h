// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The mixer's controls (MixerControls.swift): the vertical dB fader, its scale,
// the horizontal pan and send bars, the stereo meter with peak hold, and text
// that turns into a field on double-click (Return commits, Escape cancels).
//
// Dragging is relative (a click does not jump); Ctrl-drag is fine (⌘ on the
// Mac); Alt-click resets the fader and the send to 0 dB and centres the pan.
// Every control takes its click, so it never reaches the strip behind.

#pragma once

#include "../Audio/AudioEngine.h"
#include "Theme.h"

#include <functional>

namespace mydaw
{
/** Vertical volume fader on the dB taper. */
class VolumeFader : public juce::Component
{
public:
    static constexpr float capHeight = 30.0f;

    std::function<float()> getGain;
    std::function<void (float)> onChange;
    /** After a drag or an Alt-click. */
    std::function<void()> onEnd;
    juce::Colour tint = Theme::cyan;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    std::optional<double> dragStartFraction;
};

/** dB labels aligned with the fader / meter taper. */
class FaderScale : public juce::Component
{
public:
    FaderScale() { setInterceptsMouseClicks (false, false); }
    void paint (juce::Graphics&) override;
};

/** Horizontal pan bar: fill grows from the centre. */
class PanControl : public juce::Component
{
public:
    std::function<float()> getPan;
    std::function<void (float)> onChange;
    std::function<void()> onEnd;
    juce::Colour tint = Theme::cyan;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    std::optional<float> dragStartPan;
};

/** Horizontal send level on the faders' dB taper, with a mark at 0 dB. */
class SendLevelBar : public juce::Component
{
public:
    std::function<float()> getGain;
    std::function<void (float)> onSet;
    std::function<void()> onEnd;
    juce::Colour tint = juce::Colours::purple;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    std::optional<double> dragStartFraction;
};

/** A strip's L/R meter: two bars on the fader taper with a peak-hold line (1.5 s). */
class StereoMeter : public juce::Component
{
public:
    StereoMeter() { setInterceptsMouseClicks (false, false); }
    /** Takes a new reading (30 Hz). */
    void update (StereoPeak peak);
    void paint (juce::Graphics&) override;

private:
    StereoPeak shown, hold;
    juce::uint32 holdSince = 0;
};

/** Text that turns into a field on double-click; Return or leaving commits, Escape cancels. */
class EditableValueText : public juce::Component, public juce::SettableTooltipClient
{
public:
    EditableValueText();

    std::function<juce::String()> getText;
    std::function<void (const juce::String&)> onCommit;
    juce::Font textFont = Theme::monoFont (10.0f, true);
    juce::Colour textColour = Theme::white (0.9);
    juce::Justification justification = juce::Justification::centred;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override {}
    void mouseDoubleClick (const juce::MouseEvent&) override;
    bool isEditing() const { return editor.isVisible(); }

private:
    juce::TextEditor editor;
    void finish (bool commit);
};
} // namespace mydaw
