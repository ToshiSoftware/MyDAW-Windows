// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// A VST3 plug-in's saved settings, as the project keeps them.
//
// The Mac version stores the bytes of IComponent::getState as a
// PluginStateDocument with the format "vst3-state". JUCE hands the state out
// only as a .vstpreset file (a header with the class ID, the chunks, then a
// list of them), so the plug-in host takes the 'Comp' chunk out of one to save
// and wraps the saved bytes in one to restore. Little-endian throughout:
//
//   "VST3"  int32 version  char[32] class ID  int64 list offset   (48 bytes)
//   chunk data …
//   "List"  int32 count  { char[4] id  int64 offset  int64 size } × count

#pragma once

#include <juce_core/juce_core.h>

#include <optional>

namespace mydaw::Vst3Preset
{
/** PluginStateDocument.format of a VST3 component state. */
inline const juce::String stateFormat { "vst3-state" };

/** The class ID in the header (32 hex digits), empty when preset is not a .vstpreset. */
juce::String classID (const juce::MemoryBlock& preset);

/** The 'Comp' chunk (the component state); nullopt when there is none. */
std::optional<juce::MemoryBlock> componentState (const juce::MemoryBlock& preset);

/** A .vstpreset holding just a component state, for the plug-in of classID. */
juce::MemoryBlock make (const juce::String& classID, const juce::MemoryBlock& componentState);

/** A VST3 class ID (TUID bytes as Windows stores them, in COM order) as the
    Mac version writes pluginUID: 32 uppercase hex digits, the GUID fields in
    order. */
juce::String uidString (const unsigned char (&tuid)[16]);
} // namespace mydaw::Vst3Preset
