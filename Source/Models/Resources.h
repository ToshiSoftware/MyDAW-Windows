// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Files embedded in MyDAW.exe (CMake: juce_add_binary_data), looked up by
// their original file name.

#pragma once

#include <juce_graphics/juce_graphics.h>

namespace mydaw::Resources
{
/** The data of an embedded file, or nullptr (size 0) when there is none. */
const char* getData (const char* originalFileName, int& size);

/** An embedded text file as UTF-8 (empty when there is none). */
juce::String getText (const char* originalFileName);

/** An embedded image (invalid when there is none). */
juce::Image getImage (const char* originalFileName);
}
