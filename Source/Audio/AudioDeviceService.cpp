// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "AudioDeviceService.h"
#include "../Models/AppSettings.h"

namespace mydaw
{
const juce::Array<double> AudioDeviceService::sampleRates { 44100.0, 48000.0, 88200.0, 96000.0 };
const juce::Array<int> AudioDeviceService::bufferSizes { 128, 256, 512, 1024, 2048, 4096 };

namespace
{
// A DAW records from any input and plays to any output, so every channel of
// the device is opened (JUCE clamps this to what the device has).
constexpr int maximumChannels = 256;
} // namespace

AudioDeviceService::AudioDeviceService()
{
    auto savedState = juce::parseXML (AppSettings::get().properties().getValue (AppSettings::audioDeviceStateKey));
    initError = deviceManager.initialise (maximumChannels, maximumChannels, savedState.get(), true);
    if (initError.isNotEmpty() && savedState != nullptr)
    {
        // The saved device is gone or refuses its settings: fall back to the default.
        initError = deviceManager.initialise (maximumChannels, maximumChannels, nullptr, true);
    }
    deviceManager.addChangeListener (this);
}

AudioDeviceService::~AudioDeviceService()
{
    deviceManager.removeChangeListener (this);
    saveState();
    deviceManager.closeAudioDevice();
}

double AudioDeviceService::currentSampleRate() const
{
    if (auto* device = deviceManager.getCurrentAudioDevice())
        return device->getCurrentSampleRate();
    return 0.0;
}

bool AudioDeviceService::supportsSampleRate (double rate) const
{
    if (auto* device = deviceManager.getCurrentAudioDevice())
        for (auto r : device->getAvailableSampleRates())
            if (std::abs (r - rate) <= 0.5)
                return true;
    return false;
}

bool AudioDeviceService::setSampleRate (double rate)
{
    if (std::abs (currentSampleRate() - rate) <= 0.5)
        return true;
    if (! supportsSampleRate (rate))
        return false;
    auto setup = deviceManager.getAudioDeviceSetup();
    setup.sampleRate = rate;
    const auto error = deviceManager.setAudioDeviceSetup (setup, true);
    return error.isEmpty() && std::abs (currentSampleRate() - rate) <= 0.5;
}

void AudioDeviceService::saveState()
{
    if (auto xml = deviceManager.createStateXml())
    {
        AppSettings::get().properties().setValue (AppSettings::audioDeviceStateKey, xml->toString());
        AppSettings::get().saveNow();
    }
}

void AudioDeviceService::changeListenerCallback (juce::ChangeBroadcaster*)
{
    saveState();
}
} // namespace mydaw
