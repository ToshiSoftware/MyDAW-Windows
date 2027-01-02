// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The piano roll in the bottom panel, switched with the mixer
// (PianoRollView.swift): an inspector on the left, a toolbar, and the canvas
// with the keyboard (or a drum map's rows), the ruler, the notes and the lane
// below them (velocity, pitch bend, aftertouch or a control change, by the tabs
// over it; the three-line tab chooses which have one; its height is dragged by
// the empty part of the tab row), and scroll bars for time and rows. Over the
// ruler lies the chord track, when the project has one (ChordLane).
//
// The canvas takes the keyboard when clicked: Delete, ↑↓ (transpose, or the
// next way of striking on a drum map), ←→ (move in time, with a selection), Q
// (quantize), and through MainDAWView
// the edit keys (cut, copy, paste, select all, Esc, Ctrl+M). A click anywhere
// else in the window gives the keys back to the arranger.

#pragma once

#include "ChordLane.h"
#include "../Models/PianoRollController.h"
#include "../Models/ProjectState.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class PianoRollView : public juce::Component,
                      private juce::ChangeListener,
                      private juce::ScrollBar::Listener
{
public:
    explicit PianoRollView (ProjectState& state);
    ~PianoRollView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class Inspector;
    class Toolbar;
    class Canvas;

    ProjectState& projectState;
    PianoRollController& controller;
    std::unique_ptr<juce::Viewport> inspectorViewport;
    std::unique_ptr<Inspector> inspector;
    std::unique_ptr<Toolbar> toolbar;
    std::unique_ptr<Canvas> canvas;
    /** The chord track over the ruler, on the canvas's time scale. */
    std::unique_ptr<ChordLane> chordLane;
    bool showsChordLane() const;
    juce::ScrollBar scrollBar { false }, rowsScrollBar { true };
    bool hadClip = false;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
    void refresh();
    void layoutScrollBars();

    JUCE_DECLARE_NON_COPYABLE (PianoRollView)
};
} // namespace mydaw
