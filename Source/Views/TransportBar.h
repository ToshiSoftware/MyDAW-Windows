// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The bar at the top of the main window (TransportBarView.swift): settings,
// undo / redo, rewind, play, record, punch, rollback, click, save, open,
// snap, auto-scroll; the time / tempo / meter / format display (a click on
// the time switches between beats and time, the ruler too); zoom, track height
// and waveform scale.
//
// The tuning fork shows and hides the tuner window (TunerWindow.h). The
// keyboard button switches MIDI recording between overdub and replace.
//
// While external control is on, the "AI" lamp lights for a moment at each
// command and lists the recent ones when clicked; the speech bubbles show and
// hide the chat (Ctrl+Shift+C), with a dot while Claude replies.
//
// In a narrow window the sliders get shorter, then parts of the bar go away one
// by one (resized()), so that the chat button always stays.

#pragma once

#include "../Audio/AudioEngine.h"
#include "../Models/SnapIndicator.h"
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
    /** The chat button: shows or hides the chat; isChatShown lights it, isChatResponding adds a dot. */
    std::function<void()> onToggleChat;
    std::function<bool()> isChatShown, isChatResponding;
    void refreshChatButton() { chatButton.repaint(); }

    void paint (juce::Graphics&) override;
    void resized() override;

    static constexpr int preferredHeight = 54;

private:
    ProjectState& projectState;
    AudioDeviceService& audio;

    Theme::FlatButton settingsButton, undoButton, redoButton, rewindButton, repeatButton, playButton, recordButton,
        punchButton, rollbackButton, midiModeButton, metronomeButton, tunerButton, saveButton, openButton, snapButton, autoScrollButton,
        beatsUnitButton, beatUnitButton, zoomOutButton, zoomInButton, timeButton, aiLampButton, chatButton;
    SnapBlink snapBlink { snapButton, [this] { return projectState.snapToGrid(); } };
    juce::TextEditor bpmEditor;
    /** Its double-click also counts when it leaves the value as it is. */
    struct HeightSlider : juce::Slider
    {
        std::function<void()> onDoubleClick;
        void mouseDoubleClick (const juce::MouseEvent& e) override
        {
            juce::Slider::mouseDoubleClick (e);
            if (onDoubleClick)
                onDoubleClick();
        }
    };
    juce::Slider zoomSlider, waveformSlider;
    HeightSlider heightSlider;
    juce::Rectangle<int> lcdBounds, timeBounds, zoomValueBounds, heightValueBounds, waveformValueBounds,
        heightIconBounds, waveformIconBounds, zoomIconBounds;
    /** External control is on: the AI lamp shows, if there is room. */
    bool wantsAILamp = false;
    /** The format is in the display (there is room). */
    bool showsFormatText = true;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void showRecentCommands();
    void transportStateChanged() override { refresh(); }
    void timerCallback() override;
    void refresh();
    void commitBPMText();
    /** The tempo and the time signature at the playhead. */
    juce::String shownBPMText() const;
    MusicalMeter playheadMeter() const;
    MusicalMeter shownMeter;   // as last drawn
    void showClickVolume();
    void showMeterMenu (bool beatsPerBar);
    juce::String timeText() const;
    static bool blinkLit();

    JUCE_DECLARE_NON_COPYABLE (TransportBar)
};
} // namespace mydaw
