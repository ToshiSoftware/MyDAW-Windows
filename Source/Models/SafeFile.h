// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Replacing a file only by a complete new one. juce::File::replaceWithText
// ignores a failed write (a full disk) and then puts the cut file in the place
// of the good one.

#pragma once

#include <juce_core/juce_core.h>

#include <functional>

namespace mydaw::SafeFile
{
/** Writes text (UTF-8, as it is) to a temporary file beside `file`, checks that
    all of it is there and only then swaps it in. False: `file` is unchanged.
    beforeCheck is for the tests: called with the written temporary file. */
bool replaceWithText (const juce::File& file, const juce::String& text,
                      const std::function<void (const juce::File&)>& beforeCheck = {});
} // namespace mydaw::SafeFile
