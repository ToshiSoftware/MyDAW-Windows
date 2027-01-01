// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The Change Pitch window (ClipPitchView.swift). It leaves the main window
// usable, to play the clips between one try and the next. Letting go of a
// slider applies its value. Open as long as ProjectState::clipPitchEditor is
// there.

#pragma once

#include "../Models/ProjectState.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class ClipPitchHost : private juce::ChangeListener
{
public:
    ClipPitchHost (ProjectState& state, juce::ApplicationCommandManager& commands, juce::Component& mainView);
    ~ClipPitchHost() override;

    class Content;

private:
    class Window;

    ProjectState& projectState;
    juce::ApplicationCommandManager& commands;
    juce::Component& mainView;
    std::unique_ptr<Window> window;
    int shownSerial = 0;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void show();
    void hide();

    JUCE_DECLARE_NON_COPYABLE (ClipPitchHost)
};

class ClipPitchHost::Content : public juce::Component
{
public:
    explicit Content (ProjectState& state);

    void paint (juce::Graphics& g) override;
    void resized() override;

    /** The values of the editor, and whether Apply is possible. */
    void refresh();
    void apply();

    enum Row { semitones, cents, rowCount };
    juce::Slider sliders[rowCount];
    juce::TextEditor fields[rowCount];
    juce::TextButton resetButton, closeButton, applyButton;

    /** A check box that can also show that the clips differ. */
    class FormantBox : public juce::ToggleButton
    {
    public:
        bool isMixed = false;
        void paintButton (juce::Graphics& g, bool isOver, bool isDown) override;
    };
    FormantBox formants;

private:
    ProjectState& projectState;
    juce::String presentPitch, clipCount;
    juce::Rectangle<int> info, names[rowCount], presentArea, countArea;
    juce::TooltipWindow tooltips { this, 600 };

    std::optional<int> value (int row) const;
    void setValue (int row, int value);
    /** Not from within a control's own mouse handling: a long conversion shows a window. */
    void applySoon();

    JUCE_DECLARE_NON_COPYABLE (Content)
};
} // namespace mydaw
