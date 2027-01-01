// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The Settings dialog (BufferSettingsView in TransportBarView.swift): language,
// audio devices, sample rate, buffer size, recording / click compensation,
// click volume and rollback bars.
//
// Windows additions: the audio driver (ASIO or Windows Audio) and the ASIO
// control panel button. The ASIO Compatible logo is shown in this dialog,
// as the Steinberg ASIO Usage Guidelines ask for any dialog that enables ASIO.

#pragma once

#include "../Audio/AudioDeviceService.h"
#include "../Models/ProjectState.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace mydaw
{
class SettingsDialog : public juce::Component
{
public:
    /** onApplied is called after Apply, with true when a restart is needed (language). */
    SettingsDialog (AudioDeviceService& audio, ProjectState& state, std::function<void (bool needsRestart)> onApplied);

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Opens the dialog over parent. */
    static void show (juce::Component* parent, AudioDeviceService& audio, ProjectState& state,
                      std::function<void (bool needsRestart)> onApplied);

private:
    AudioDeviceService& audio;
    ProjectState& projectState;
    std::function<void (bool)> applied;

    juce::ComboBox languageBox, driverBox, inputBox, outputBox, sampleRateBox, bufferBox;
    juce::Label recordingsPath;
    juce::TextButton asioPanelButton;
    juce::Image asioLogo;
    juce::TextEditor latencyEditor, clickTimingEditor, rollbackEditor, autosaveIntervalEditor, autosaveFilesEditor;
    juce::Slider clickVolume;
    juce::Label clickVolumeValue;
    juce::TextButton cancelButton, applyButton;
    // External control (AI) and the chat's permissions
    juce::ToggleButton araToggle, externalControlToggle, chatAllowMyDAWToggle, chatAllowAllToggle;
    juce::TextButton copyCommandButton;
    juce::Label copiedLabel, serverErrorLabel;

    juce::StringArray inputNames, outputNames;
    bool separateInputs = true;
    bool asioAvailable = false;

    // Row layout, filled by resized() and used by paint() for the captions.
    struct Caption { juce::String text; juce::Rectangle<int> bounds; bool header = false; bool note = false; };
    std::vector<Caption> captions;
    juce::Rectangle<int> logoBounds;

    juce::AudioIODeviceType* selectedType() const;
    void refreshDevices (bool selectCurrent);
    void refreshRatesAndBuffers();
    bool isCurrentDeviceSelected() const;
    void apply();
    void close();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsDialog)
};
} // namespace mydaw
