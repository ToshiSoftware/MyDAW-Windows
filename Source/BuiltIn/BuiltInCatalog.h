// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The effects that ship inside MyDAW (BuiltInPlugins.swift, MyPlugInCatalog.swift).
//
// On the Mac they are Audio Units registered in-process, so projects save
// them as AU inserts: kind "AU", type 'aufx', manufacturer 'MyDA' and one
// subtype each, named "MyDAW: MyReverb". Windows lists and loads them under
// the same codes, so a project opens the same on both. Their settings are the
// Audio Unit's fullState as a binary property list (format "binary-plist").
// MyTuner opens from the transport bar, not as an insert.

#pragma once

#include "MyFX.h"
#include "../Models/ProjectDocument.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace mydaw
{
class BuiltInProcessor;

struct BuiltInEffect
{
    juce::String name;          // without the vendor: "MyReverb"
    juce::uint32 subtype = 0;
    juce::uint32 version = 0x00010000;
    juce::String stateKey;      // key of the parameter values in the saved state; never change it
    int editorWidth = 300, editorHeight = 424;
    bool hiddenFromInserts = false;
    std::function<std::unique_ptr<fx::Kernel>()> makeKernel;
    /** nullptr: no editor. */
    std::function<juce::AudioProcessorEditor* (BuiltInProcessor&)> makeEditor;

    juce::String fullName() const { return "MyDAW: " + name; }
};

namespace BuiltIn
{
constexpr juce::uint32 componentType = fx::fourCC ("aufx");
constexpr juce::uint32 manufacturer = fx::fourCC ("MyDA");
/** What the Mac saves for them (in-process, AUv3). */
constexpr juce::int64 componentFlags = 20;
inline const juce::String stateFormat { "binary-plist" };

/** In the Mac's catalog order. */
const std::vector<BuiltInEffect>& effects();
const BuiltInEffect* find (juce::uint32 subtype);
/** The built-in effect a descriptor names, or nullptr. */
const BuiltInEffect* find (const TrackPluginDescriptor& descriptor);
inline bool isBuiltIn (const TrackPluginDescriptor& descriptor) { return find (descriptor) != nullptr; }
/** The insert-menu entry of an effect (a fresh ID). */
TrackPluginDescriptor descriptor (const BuiltInEffect& effect);
} // namespace BuiltIn
} // namespace mydaw
