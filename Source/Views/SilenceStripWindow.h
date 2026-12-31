// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The Strip Silence window (SilenceStripView.swift): four sliders, what they
// will do to the clips, Cancel and OK. It leaves the main window usable, to
// scroll, zoom and play while the sliders are moved; the lanes show the
// result. Open as long as ProjectState::silencePreview is there.

#pragma once

#include "../Models/ProjectState.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class SilenceStripHost : private juce::ChangeListener
{
public:
    SilenceStripHost (ProjectState& state, juce::ApplicationCommandManager& commands, juce::Component& mainView);
    ~SilenceStripHost() override;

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

    JUCE_DECLARE_NON_COPYABLE (SilenceStripHost)
};

class SilenceStripHost::Content : public juce::Component
{
public:
    explicit Content (ProjectState& state);

    void paint (juce::Graphics& g) override;
    void resized() override;

    /** The values of the preview, in the sliders. */
    void load();
    /** What the settings do, and whether OK is possible. */
    void refresh();

    enum Row { threshold, minimumSilence, fade, curve, rowCount };
    juce::Slider sliders[rowCount];
    juce::TextButton okButton, cancelButton;

private:
    ProjectState& projectState;
    juce::String values[rowCount], summary;
    bool isWarning = false;
    FadeCurve shape;
    juce::Rectangle<int> names[rowCount], valueAreas[rowCount], info, summaryArea, curveIcon;

    void sliderMoved();

    JUCE_DECLARE_NON_COPYABLE (Content)
};
} // namespace mydaw
