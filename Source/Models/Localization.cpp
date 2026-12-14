// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "Localization.h"
#include "AppSettings.h"
#include "Resources.h"

#include <unordered_map>
#include <vector>

namespace mydaw
{
namespace
{
AppLanguage currentLanguage = AppLanguage::english;
std::unordered_map<juce::String, juce::String> table;

juce::String languageCode (AppLanguage language)
{
    return language == AppLanguage::japanese ? "ja" : "en";
}

AppLanguage systemLanguage()
{
    const auto language = juce::SystemStats::getUserLanguage().toLowerCase();
    const auto display = juce::SystemStats::getDisplayLanguage().toLowerCase();
    return (language.startsWith ("ja") || display.startsWith ("ja")) ? AppLanguage::japanese : AppLanguage::english;
}

/** Reads one "..." literal starting at p (which points at the opening quote). */
juce::String readQuoted (juce::String::CharPointerType& p)
{
    juce::String result;
    ++p;   // opening quote
    while (! p.isEmpty())
    {
        auto c = p.getAndAdvance();
        if (c == '"')
            break;
        if (c == '\\' && ! p.isEmpty())
        {
            const auto e = p.getAndAdvance();
            switch (e)
            {
                case 'n': result += '\n'; break;
                case 't': result += '\t'; break;
                case 'r': result += '\r'; break;
                case 'U':
                case 'u':
                {
                    juce::String hex;
                    for (int i = 0; i < 4 && ! p.isEmpty(); ++i)
                        hex += p.getAndAdvance();
                    result += juce::String::charToString ((juce::juce_wchar) hex.getHexValue32());
                    break;
                }
                default: result += juce::String::charToString (e); break;   // \" \\ \'
            }
            continue;
        }
        result += juce::String::charToString (c);
    }
    return result;
}

void skipWhitespaceAndComments (juce::String::CharPointerType& p)
{
    for (;;)
    {
        while (! p.isEmpty() && p.isWhitespace())
            ++p;
        if (p.compareUpTo (juce::CharPointer_ASCII ("/*"), 2) == 0)
        {
            p += 2;
            while (! p.isEmpty() && p.compareUpTo (juce::CharPointer_ASCII ("*/"), 2) != 0)
                ++p;
            if (! p.isEmpty())
                p += 2;
            continue;
        }
        if (p.compareUpTo (juce::CharPointer_ASCII ("//"), 2) == 0)
        {
            while (! p.isEmpty() && *p != '\n')
                ++p;
            continue;
        }
        break;
    }
}

void addTable (const char* resourceName)
{
    const auto text = Resources::getText (resourceName);
    const auto pairs = Localization::parseStringsFile (text);
    for (int i = 0; i < pairs.size(); ++i)
        table[pairs.getAllKeys()[i]] = pairs.getAllValues()[i];
}
} // namespace

juce::StringPairArray Localization::parseStringsFile (const juce::String& text)
{
    // Case matters: "FORMAT" and "Format" are different keys.
    juce::StringPairArray pairs (false);
    auto p = text.getCharPointer();
    for (;;)
    {
        skipWhitespaceAndComments (p);
        if (p.isEmpty() || *p != '"')
        {
            // Skip a stray character (or stop at the end).
            if (p.isEmpty())
                break;
            ++p;
            continue;
        }
        const auto key = readQuoted (p);
        skipWhitespaceAndComments (p);
        if (p.isEmpty() || *p != '=')
            continue;
        ++p;
        skipWhitespaceAndComments (p);
        if (p.isEmpty() || *p != '"')
            continue;
        const auto value = readQuoted (p);
        pairs.set (key, value);
        skipWhitespaceAndComments (p);
        if (! p.isEmpty() && *p == ';')
            ++p;
    }
    return pairs;
}

void Localization::initialise()
{
    const auto saved = AppSettings::get().properties().getValue (AppSettings::languageKey);
    currentLanguage = saved == "ja" ? AppLanguage::japanese
                    : saved == "en" ? AppLanguage::english
                                    : systemLanguage();
    table.clear();
    if (currentLanguage == AppLanguage::japanese)
    {
        addTable ("Localizable.strings");   // the Mac version's Japanese strings
        addTable ("Windows.strings");       // strings only the Windows version has
    }
}

AppLanguage Localization::current()
{
    return currentLanguage;
}

void Localization::select (AppLanguage language)
{
    AppSettings::get().properties().setValue (AppSettings::languageKey, languageCode (language));
    AppSettings::get().saveNow();
}

juce::String Localization::displayName (AppLanguage language)
{
    return language == AppLanguage::japanese ? juce::String (juce::CharPointer_UTF8 ("\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e"))   // 日本語
                                             : juce::String ("English");
}

juce::String tr (const juce::String& key)
{
    const auto it = table.find (key);
    return it != table.end() ? it->second : key;
}

juce::String trFormat (const juce::String& key, std::initializer_list<juce::String> arguments)
{
    const std::vector<juce::String> args (arguments);
    const auto format = tr (key);
    juce::String result;
    size_t next = 0;
    auto p = format.getCharPointer();
    while (! p.isEmpty())
    {
        const auto c = p.getAndAdvance();
        if (c != '%')
        {
            result += juce::String::charToString (c);
            continue;
        }
        if (*p == '%')
        {
            result += "%";
            ++p;
            continue;
        }
        // Optional positional index: %1$@
        auto q = p;
        int position = 0;
        while (q.isDigit())
            position = position * 10 + (int) (q.getAndAdvance() - '0');
        if (position > 0 && *q == '$')
        {
            ++q;
            p = q;
        }
        else
        {
            position = 0;
        }
        // Flags, width, precision and length modifiers, then the conversion.
        while (! p.isEmpty() && juce::String ("-+ #0123456789.hlqLzjt").containsChar (*p))
            ++p;
        if (p.isEmpty())
            break;
        ++p;   // conversion character (@, d, i, u, f, s, ...)
        const auto index = position > 0 ? (size_t) (position - 1) : next++;
        if (index < args.size())
            result += args[index];
    }
    return result;
}

} // namespace mydaw
