// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// A built-in effect as a plug-in instance (MyFXAudioUnit.swift): a kernel
// behind JUCE's AudioPluginInstance, so it is inserted, bypassed, saved and
// shown like a VST3.
//
// Its settings are the Mac Audio Unit's fullState: a dictionary with the
// parameter values by identifier under the effect's state key, beside the
// Audio Unit's own keys (type, subtype, manufacturer, version, data). Settings
// from the Mac keep those keys as they were; new ones get an empty "data",
// which the Mac replaces with its own when it loads them.
//
// The tempo and the song position come from the play head (the engine's).

#pragma once

#include "BuiltInCatalog.h"

namespace mydaw
{
class BuiltInProcessor : public juce::AudioPluginInstance
{
public:
    explicit BuiltInProcessor (const BuiltInEffect& effect);
    ~BuiltInProcessor() override;

    const BuiltInEffect& effect;
    fx::Kernel& kernel() { return *dsp; }

    /** The settings as a binary property list (Mac format). */
    juce::MemoryBlock captureState() const;
    /** False when state is not one this effect can read. */
    bool restoreState (const juce::MemoryBlock& state);

    /** Message thread: a parameter change from the editor (clamped). */
    void setParameter (int address, float value);
    float parameterValue (int address) const { return dsp->targetValue (address); }

    /** The name of the channel the effect is on (the editor shows it). */
    juce::String channelName() const;
    void setChannelName (const juce::String& name);
    std::function<void()> onChannelNameChanged;   // message thread

    // AudioProcessor
    const juce::String getName() const override { return effect.fullName(); }
    void prepareToPlay (double sampleRate, int maximumBlock) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioPluginInstance::processBlock;
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    double getTailLengthSeconds() const override { return dsp->tailTime(); }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return effect.makeEditor != nullptr; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& destination) override { destination = captureState(); }
    void setStateInformation (const void* data, int size) override;
    void fillInPluginDescription (juce::PluginDescription&) const override;

private:
    std::unique_ptr<fx::Kernel> dsp;
    int preparedBlock = 0;
    /** The Audio Unit keys of the settings (all but the values). */
    juce::var baseState;
    juce::String channel;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (BuiltInProcessor)
};
} // namespace mydaw
