// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "RecordingFileName.h"

#include <cwctype>

namespace mydaw::RecordingFileName
{
namespace
{
bool isWhitespace (juce::juce_wchar c)
{
    return juce::CharacterFunctions::isWhitespace (c) || c == 0x3000;   // full-width space too
}

bool isLetterOrNumber (juce::juce_wchar c)
{
    if (c < 0x80)
        return juce::CharacterFunctions::isLetterOrDigit (c);
    // Outside ASCII: letters and digits of any script (as Swift's isLetter /
    // isNumber), symbols and emoji dropped.
    if (c > 0xffff)
        return false;
    return std::iswalnum ((wint_t) c) != 0;
}
} // namespace

juce::String cleanTrackName (const juce::String& name)
{
    juce::String result;
    int length = 0;
    bool pendingSeparator = false;
    for (auto p = name.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance();
        if (isWhitespace (c) || c == '_')
        {
            pendingSeparator = result.isNotEmpty();
            continue;
        }
        if (! (isLetterOrNumber (c) || c == '-'))
            continue;
        if (pendingSeparator)
        {
            result << '_';
            ++length;
            pendingSeparator = false;
        }
        result << juce::String::charToString (c);
        if (++length >= maximumNameLength)
            break;
    }
    return result.isEmpty() ? juce::String ("Track") : result;
}

juce::File nextFile (const juce::File& directory, const juce::String& stem)
{
    const auto prefix = stem + "_";
    int highest = 0;
    for (const auto& folder : { directory, directory.getChildFile ("Unused") })
    {
        for (const auto& file : folder.findChildFiles (juce::File::findFiles, false, "*"))
        {
            if (! file.hasFileExtension ("wav"))
                continue;
            const auto name = file.getFileNameWithoutExtension();
            if (! name.startsWith (prefix))
                continue;
            const auto number = name.substring (prefix.length());
            if (number.length() < 3 || ! number.containsOnly ("0123456789"))
                continue;
            highest = std::max (highest, (int) std::min<juce::int64> (number.getLargeIntValue(), 999999));
        }
    }
    auto take = std::min (highest, 999999) + 1;
    juce::File file;
    do
    {
        file = directory.getChildFile (stem + "_" + juce::String (take).paddedLeft ('0', 3) + ".wav");
        ++take;
    } while (file.exists());
    return file;
}
} // namespace mydaw::RecordingFileName
