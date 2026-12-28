// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The built-in effects' editors (MyReverbEditor.swift and the others), for
// BuiltInCatalog.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace mydaw
{
class BuiltInProcessor;
}

namespace mydaw::fxui
{
juce::AudioProcessorEditor* makeReverbEditor (BuiltInProcessor& processor);
juce::AudioProcessorEditor* makeDelayEditor (BuiltInProcessor& processor);
juce::AudioProcessorEditor* makeChorusPanEditor (BuiltInProcessor& processor);
juce::AudioProcessorEditor* makeChannelStripEditor (BuiltInProcessor& processor);
juce::AudioProcessorEditor* makeMaximizerEditor (BuiltInProcessor& processor);
juce::AudioProcessorEditor* makeDeEsserEditor (BuiltInProcessor& processor);
juce::AudioProcessorEditor* makeExpanderEditor (BuiltInProcessor& processor);
juce::AudioProcessorEditor* makeOverDriveEditor (BuiltInProcessor& processor);
juce::AudioProcessorEditor* makeAmbientEditor (BuiltInProcessor& processor);
} // namespace mydaw::fxui
