// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "AutosaveFiles.h"
#include "Json.h"
#include "SafeFile.h"
#include "../Platform/UnicodeText.h"

namespace mydaw::AutosaveFiles
{
namespace
{
const juce::String folderName = "autosave";
const juce::String prefix = "autosave_";
const juce::String suffix = ".mydaw";
constexpr int timestampLength = 19;       // YYYY_MM_DD_HH_MM_SS
/** A file name holds up to 255 bytes on the Mac; this leaves room for the rest. */
constexpr size_t maximumNameBytes = 200;

juce::String stem (const juce::String& projectName)
{
    auto name = UnicodeText::precomposed (projectName);
    while (name.getNumBytesAsUTF8() > maximumNameBytes)
        name = name.dropLastCharacters (1);
    return prefix + name + "_";
}

juce::String timestamp (juce::Time date)
{
    return date.formatted ("%Y_%m_%d_%H_%M_%S");
}

/** nullopt when text is not a date of exactly this form. */
std::optional<juce::Time> dateFrom (const juce::String& text)
{
    if (text.length() != timestampLength)
        return std::nullopt;
    for (int i = 0; i < timestampLength; ++i)
    {
        const bool isSeparator = i == 4 || i == 7 || i == 10 || i == 13 || i == 16;
        const auto c = text[i];
        if (isSeparator ? c != '_' : (c < '0' || c > '9'))
            return std::nullopt;
    }
    auto number = [&text] (int start, int length) { return text.substring (start, start + length).getIntValue(); };
    const int month = number (5, 2);
    const int day = number (8, 2);
    if (number (0, 4) < 1970 || month < 1 || month > 12 || day < 1 || day > 31
        || number (11, 2) > 23 || number (14, 2) > 59 || number (17, 2) > 59)
        return std::nullopt;
    return juce::Time (number (0, 4), month - 1, day, number (11, 2), number (14, 2), number (17, 2), 0, true);
}

/** The timestamp in an autosave's name when it belongs to a project whose
    names start with projectStem. */
juce::String timestampIn (const juce::File& file, const juce::String& projectStem)
{
    const auto name = UnicodeText::precomposed (file.getFileName());
    if (! name.startsWithIgnoreCase (projectStem) || ! name.endsWithIgnoreCase (suffix)
        || name.length() != projectStem.length() + timestampLength + suffix.length())
        return {};
    const auto text = name.substring (projectStem.length(), projectStem.length() + timestampLength);
    return dateFrom (text).has_value() ? text : juce::String();
}
} // namespace

juce::File folder (const juce::File& projectFolder)
{
    return projectFolder.getChildFile (folderName);
}

juce::String fileName (const juce::String& projectName, juce::Time date)
{
    return stem (projectName) + timestamp (date) + suffix;
}

juce::Array<juce::File> files (const juce::String& projectName, const juce::File& projectFolder)
{
    const auto projectStem = stem (projectName);
    std::vector<std::pair<juce::String, juce::File>> found;
    const auto directory = folder (projectFolder);
    if (directory.isDirectory())
        for (const auto& file : directory.findChildFiles (juce::File::findFiles, false, "*"))
            if (const auto text = timestampIn (file, projectStem); text.isNotEmpty())
                found.emplace_back (text, file);
    std::sort (found.begin(), found.end(), [] (const auto& a, const auto& b) { return a.first.compare (b.first) < 0; });
    juce::Array<juce::File> result;
    for (const auto& entry : found)
        result.add (entry.second);
    return result;
}

bool write (const juce::String& text, const juce::String& projectName, const juce::File& projectFolder,
            juce::Time date, int keeping)
{
    const auto directory = folder (projectFolder);
    // createDirectory makes missing parents too: when the project's folder or
    // disk is gone, it must not be made anew.
    if (! projectFolder.isDirectory() || ! directory.createDirectory())
        return false;
    const auto file = directory.getChildFile (fileName (projectName, date));
    if (! SafeFile::replaceWithText (file, text))
        return false;
    // The new file is safe: failing to tidy up is no failed save.
    const auto existing = files (projectName, projectFolder);
    for (int i = 0; i < existing.size() - keeping; ++i)
        if (existing[i] != file)
            existing[i].deleteFile();
    return true;
}

std::optional<juce::Time> dateOf (const juce::File& file)
{
    const auto name = file.getFileNameWithoutExtension();
    if (file.getParentDirectory().getFileName().compareIgnoreCase (folderName) != 0
        || ! file.hasFileExtension (suffix) || ! name.startsWithIgnoreCase (prefix)
        || name.length() < prefix.length() + 2 + timestampLength   // a name of at least one character and "_"
        || name[name.length() - timestampLength - 1] != '_')
        return std::nullopt;
    return dateFrom (name.getLastCharacters (timestampLength));
}

std::optional<Source> sourceOf (const juce::File& file)
{
    const auto date = dateOf (file);
    if (! date.has_value())
        return std::nullopt;
    const auto name = file.getFileNameWithoutExtension();
    auto projectFileName = name.substring (prefix.length(), name.length() - timestampLength - 1) + suffix;
    // The file knows the full name; the name in its own is cut when long.
    const auto text = file.loadFileAsString();
    juce::var root;
    if (! json::isNestedTooDeeply (text) && juce::JSON::parse (text, root).wasOk())
    {
        const auto original = root.getProperty ("autosaveOf", {}).toString();
        if (original.endsWithIgnoreCase (suffix) && original.length() > suffix.length()
            && ! original.containsAnyOf ("/\\:"))
            projectFileName = original;
    }
    return Source { file.getParentDirectory().getParentDirectory().getChildFile (projectFileName), *date };
}
} // namespace mydaw::AutosaveFiles
