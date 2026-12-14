// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The audio device (AudioDeviceManager.swift in the Mac version). Wraps
// juce::AudioDeviceManager: the driver (ASIO or Windows Audio), the input and
// output devices, the sample rate and the buffer size are remembered in the
// settings and used again at the next launch.
//
// Differences from the Mac version, by design:
//  - The Mac version makes the chosen devices the macOS defaults while it
//    runs; on Windows MyDAW opens the devices itself and leaves the system's
//    defaults alone.
//  - Changing the device, sample rate or buffer size takes effect at once;
//    the Mac version has to restart for it.

#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

namespace mydaw
{
class AudioDeviceService : private juce::ChangeListener
{
public:
    /** Sample rates and buffer sizes offered in Settings (as on the Mac). */
    static const juce::Array<double> sampleRates;
    static const juce::Array<int> bufferSizes;

    AudioDeviceService();
    ~AudioDeviceService() override;

    juce::AudioDeviceManager& manager() { return deviceManager; }

    /** Error text from opening the device at launch (empty when it opened). */
    const juce::String& startupError() const { return initError; }

    double currentSampleRate() const;
    bool supportsSampleRate (double rate) const;

    /** Sets the device to rate; true when it now runs at it. */
    bool setSampleRate (double rate);

    void saveState();

private:
    juce::AudioDeviceManager deviceManager;
    juce::String initError;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    JUCE_DECLARE_NON_COPYABLE (AudioDeviceService)
};
} // namespace mydaw
