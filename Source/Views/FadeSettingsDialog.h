// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Fade Shape Settings (LaneMenu.askForFades in WaveformLaneView.swift): length
// and shape of the fades that are added automatically. A clip's own fades are
// set with its handles.

#pragma once

#include "../Models/ProjectState.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class FadeSettingsDialog : public juce::Component
{
public:
    static void show (juce::Component* parent, ProjectState& state);

    explicit FadeSettingsDialog (ProjectState& state);

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    struct Row
    {
        juce::Rectangle<int> name, unit;
        juce::TextEditor length;
        juce::ComboBox shape;
        double duration = 0.0;
        /** The text for duration: left as it is, the length is not rounded to what the field shows. */
        juce::String text;
    };

    juce::WeakReference<ProjectState> state;
    Row in, out;
    juce::TextButton okButton, cancelButton;
    juce::Rectangle<int> info;

    static std::optional<double> lengthOf (const Row& row);
    void confirm();
    void close();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (FadeSettingsDialog)
};
} // namespace mydaw
