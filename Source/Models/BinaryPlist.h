// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Apple's binary property list ("bplist00"), read and written. The Mac
// version saves the settings of its built-in effects (an Audio Unit's
// fullState) as one: PluginStateDocument.format "binary-plist".
//
// Values are juce::var: a dictionary is a DynamicObject (keys in order), an
// array an Array, a string a String, an integer int / int64, a real double,
// data a MemoryBlock, a boolean bool. Dates and UIDs are read as doubles and
// integers; null is a void var.

#pragma once

#include <juce_core/juce_core.h>

#include <optional>

namespace mydaw::BinaryPlist
{
/** The top object, or nullopt when data is not a binary property list. */
std::optional<juce::var> read (const void* data, size_t size);
inline std::optional<juce::var> read (const juce::MemoryBlock& block) { return read (block.getData(), block.getSize()); }

/** value as a binary property list. */
juce::MemoryBlock write (const juce::var& value);
} // namespace mydaw::BinaryPlist
