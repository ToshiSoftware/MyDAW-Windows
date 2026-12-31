// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// A track's header in the arranger (TrackHeaderView.swift): colour bar (click
// for the palette), name (double-click to rename), R / M / S / I and delete in
// the top row, always shown; then the takes, Mono / Stereo, A (volume
// automation), the automation gain at the playhead and the input; the level
// meter ("OUT", or "REC IN" while armed) and the resize handle. Dragging it reorders the tracks and right-click opens the header
// menu (both handled by the arranger).
//
// Later phases add: the instrument selector (7).

#pragma once

#include "../Models/ProjectState.h"
#include "FolderHeader.h"
#include "Theme.h"

namespace mydaw
{
class TrackHeader : public juce::Component, public juce::SettableTooltipClient
{
public:
    TrackHeader (ProjectState& state, const juce::String& trackID);

    const juce::String& trackID() const { return id; }
    RowHeaderHooks hooks;

    /** Reads the track again (name, buttons, input). */
    void refresh();
    /** Takes the meter level (30 Hz). */
    void updateMeter (float level);
    /** Repaints what blinks (R while armed and standing by). */
    void blink();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    /** Face of R: blinking red while armed and standing by, lit red while recording. */
    static void paintRecordFace (juce::Graphics&, juce::Rectangle<float>, bool isArmed, bool isRecording);
    /** Face of M, S and the like: lit in its colour when on, grey while the folder holds it on. */
    static void paintToggleFace (juce::Graphics&, juce::Rectangle<float>, const juce::String& title, bool isOn, bool heldByFolder, juce::Colour);

private:
    ProjectState& projectState;
    const juce::String id;
    // inputButton: the input channel, or on an instrument track the instrument (click: its window).
    Theme::FlatButton modeButton, deleteButton, armButton, muteButton, soloButton, monitorButton, automationButton, inputButton,
                      instrumentMenuButton;
    // Take mode of an audio track: TAKE turns it on (for good); then the
    // triangle shows or hides the takes and + adds one (TakeModeControls).
    Theme::FlatButton takesShownButton, takeModeButton, addTakeButton;
    juce::TextEditor nameEditor;
    float meterLevel = 0.0f;
    std::optional<double> resizeStartHeight;
    bool reordering = false;
    juce::Rectangle<int> groupMarkBounds, nameBounds, meterBounds, readoutBounds;
    juce::String readoutText;

    juce::Rectangle<int> colourBarArea() const { return { 0, 0, 12, getHeight() - 4 }; }

    const TrackDocument* track() const;
    /** Under the face of a button that keeps its colour on an armed track,
        whose header is red (red on the input button means a missing input). */
    void paintUntintedBase (juce::Graphics& g, juce::Rectangle<float> r) const;
    bool showsControls() const;
    bool isResizeHandle (juce::Point<int> p) const { return p.y >= getHeight() - 4; }
    void showModeMenu();
    void showInputMenu();
    void showInstrumentMenu();
    juce::String instrumentLabel() const;
    void finishRename (bool commit);
    juce::String currentReadout() const;

    JUCE_DECLARE_NON_COPYABLE (TrackHeader)
};
} // namespace mydaw
