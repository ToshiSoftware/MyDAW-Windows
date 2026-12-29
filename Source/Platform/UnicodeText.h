// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Unicode normalization. The Mac can hand over file names decomposed ("か" and
// a separate "゛"), which are other names to a plain comparison. JUCE has a
// function for this on the Mac only.

#pragma once

#include <juce_core/juce_core.h>

namespace mydaw::UnicodeText
{
/** text with its characters composed (NFC); as it is when it is not valid Unicode. */
juce::String precomposed (const juce::String& text);
} // namespace mydaw::UnicodeText
