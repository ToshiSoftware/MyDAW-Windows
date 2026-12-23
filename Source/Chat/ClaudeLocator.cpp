// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ClaudeLocator.h"

namespace mydaw::ClaudeLocator
{
namespace
{
juce::Array<int> versionOf (const juce::String& folderName)
{
    // anthropic.claude-code-2.1.352-win32-x64 → [2, 1, 352]
    const auto text = folderName.fromFirstOccurrenceOf ("anthropic.claude-code-", false, true).upToFirstOccurrenceOf ("-", false, false);
    juce::StringArray parts;
    parts.addTokens (text, ".", {});
    juce::Array<int> version;
    for (const auto& part : parts)
        version.add (part.getIntValue());
    return version;
}

bool isNewer (const juce::Array<int>& a, const juce::Array<int>& b)
{
    for (int i = 0; i < std::max (a.size(), b.size()); ++i)
    {
        const int x = a[i], y = b[i];
        if (x != y)
            return x > y;
    }
    return false;
}
} // namespace

juce::File executable()
{
    const auto home = juce::File::getSpecialLocation (juce::File::userHomeDirectory);
    juce::Array<juce::File> fixed { home.getChildFile (".local\\bin\\claude.exe"),
                                    home.getChildFile (".claude\\local\\claude.exe") };
    juce::StringArray path;
    path.addTokens (juce::SystemStats::getEnvironmentVariable ("PATH", {}), ";", "\"");
    for (const auto& folder : path)
        if (folder.trim().isNotEmpty() && juce::File::isAbsolutePath (folder.trim()))
            fixed.add (juce::File (folder.trim()).getChildFile ("claude.exe"));
    const auto appData = juce::SystemStats::getEnvironmentVariable ("APPDATA", {});
    if (appData.isNotEmpty())
        fixed.add (juce::File (appData).getChildFile ("npm\\node_modules\\@anthropic-ai\\claude-code\\bin\\claude.exe"));
    for (const auto& file : fixed)
        if (file.existsAsFile())
            return file;

    juce::File newest;
    juce::Array<int> newestVersion;
    for (const auto* folderName : { ".vscode\\extensions", ".vscode-insiders\\extensions", ".cursor\\extensions" })
    {
        const auto folder = home.getChildFile (folderName);
        if (! folder.isDirectory())
            continue;
        for (const auto& entry : folder.findChildFiles (juce::File::findDirectories, false, "anthropic.claude-code-*"))
        {
            const auto file = entry.getChildFile ("resources\\native-binary\\claude.exe");
            if (! file.existsAsFile())
                continue;
            const auto version = versionOf (entry.getFileName());
            if (newest == juce::File() || isNewer (version, newestVersion))
            {
                newest = file;
                newestVersion = version;
            }
        }
    }
    return newest;
}

juce::String quoted (const juce::String& text)
{
    if (text.isNotEmpty() && ! text.containsAnyOf (" \t'\"&()[]{};,`$"))
        return text;
    return "'" + text.replace ("'", "''") + "'";
}
} // namespace mydaw::ClaudeLocator
