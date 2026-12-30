// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Receives every MIDI input on the PC (MyDAW is played from one keyboard)
// and passes its channel messages on (MIDIInputManager in
// InstrumentHost.swift). Inputs plugged in later are opened as they appear.
// The status bar shows each input with a light that goes on while it
// sends (MIDIInputStatus): at least 0.12 s for a message, checked 20 times a
// second.

#pragma once

#include "MIDIMonitorFeed.h"

#include <juce_audio_devices/juce_audio_devices.h>

#include <atomic>
#include <functional>
#include <memory>
#include <vector>

namespace mydaw
{
class MIDIInputService : private juce::Timer
{
public:
    MIDIInputService();
    ~MIDIInputService() override;

    /** Called on the MIDI input thread for each channel message (packed as
        MIDIPlaybackPlan does), with when it came (Time::getMillisecondCounterHiRes). */
    std::function<void (juce::uint32 packed, double timeMs)> onMessage;

    struct Device
    {
        juce::String identifier, name;
        bool receiving = false;
    };
    /** The inputs being received, in the system's order (message thread). */
    const std::vector<Device>& devices() const { return deviceList; }
    /** What the MIDI monitor shows: every message of every input. */
    MIDIMonitorFeed& monitorFeed() { return monitor; }
    /** Called on the message thread when the list or a light changes. */
    std::function<void()> onStatusChanged;

private:
    struct Input;
    MIDIMonitorFeed monitor;   // outlives the inputs
    std::vector<std::unique_ptr<Input>> inputs;
    std::vector<Device> deviceList;
    juce::MidiDeviceListConnection connection;

    void openInputs();
    void timerCallback() override;
    void deliver (const juce::MidiMessage& message, double timeMs);

    JUCE_DECLARE_NON_COPYABLE (MIDIInputService)
};
} // namespace mydaw
