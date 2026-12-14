// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The bar at the top of the main window (TransportBarView.swift): settings,
// undo / redo, rewind, play, record, punch, rollback, click, save, open,
// snap, auto-scroll; the time / tempo / meter / format display; zoom, track
// height, waveform scale and the ruler's beats / time switch.
//
// The tuning fork shows and hides the tuner window (TunerWindow.h). The
// keyboard button switches MIDI recording between overdub and replace.

#pragma once

#include "../Audio/AudioEngine.h"
#include "../Models/ProjectState.h"
#include "Theme.h"

namespace mydaw
{
class TransportBar : public juce::Component,
                     private juce::ChangeListener,
                     private AudioEngine::Listener,
                     private juce::Timer
{
public:
    TransportBar (ProjectState& state, AudioDeviceService& audio);
    ~TransportBar() override;

    std::function<void()> onShowSettings;
    /** The tuning fork: shows or hides the tuner; isTunerShown lights it. */
    std::function<void()> onToggleTuner;
    std::function<bool()> isTunerShown;
    void refreshTunerButton() { tunerButton.repaint(); }

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int preferredHeight = 54;

private:
    ProjectState& projectState;
    AudioDeviceService& audio;

    Theme::FlatButton settingsButton, undoButton, redoButton, rewindButton, playButton, recordButton,
        punchButton, rollbackButton, midiModeButton, metronomeButton, tunerButton, saveButton, openButton, snapButton, autoScrollButton,
        beatsUnitButton, beatUnitButton, zoomOutButton, zoomInButton, showsBeatsButton;
    juce::TextEditor bpmEditor;
    juce::Slider zoomSlider, heightSlider, waveformSlider;
    juce::Rectangle<int> lcdBounds, timeBounds, zoomValueBounds, heightValueBounds, waveformValueBounds,
        heightIconBounds, waveformIconBounds, zoomIconBounds;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void transportStateChanged() override { refresh(); }
    void timerCallback() override;
    void refresh();
    void commitBPMText();
    void showClickVolume();
    void showMeterMenu (bool beatsPerBar);
    juce::String timeText() const;
    static bool blinkLit();

    JUCE_DECLARE_NON_COPYABLE (TransportBar)
};
} // namespace mydaw
