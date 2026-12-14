// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "Resources.h"

#include <BinaryData.h>

namespace mydaw::Resources
{
const char* getData (const char* originalFileName, int& size)
{
    size = 0;
    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
    {
        const auto* name = BinaryData::namedResourceList[i];
        if (juce::String (BinaryData::getNamedResourceOriginalFilename (name)) == originalFileName)
            return BinaryData::getNamedResource (name, size);
    }
    return nullptr;
}

juce::String getText (const char* originalFileName)
{
    int size = 0;
    if (const auto* data = getData (originalFileName, size))
    {
        // Skip a UTF-8 byte order mark.
        if (size >= 3 && (unsigned char) data[0] == 0xef && (unsigned char) data[1] == 0xbb && (unsigned char) data[2] == 0xbf)
        {
            data += 3;
            size -= 3;
        }
        return juce::String::fromUTF8 (data, size);
    }
    return {};
}

juce::Image getImage (const char* originalFileName)
{
    int size = 0;
    if (const auto* data = getData (originalFileName, size))
        return juce::ImageCache::getFromMemory (data, size);
    return {};
}
} // namespace mydaw::Resources
