// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// GUI language. As in the Mac version (AppLanguage.swift), the keys are the
// English strings and the Japanese table is the Mac version's
// Resources/ja.lproj/Localizable.strings, used as is, plus Windows.strings
// for strings only the Windows version has. Until the user picks a language
// in Settings, the system's language decides; a change takes effect after
// MyDAW restarts.

#pragma once

#include <juce_core/juce_core.h>

#include <initializer_list>

namespace mydaw
{
enum class AppLanguage { english, japanese };

namespace Localization
{
    /** Loads the strings for the selected (or system) language. Call once at startup. */
    void initialise();

    /** The language the running app's strings were loaded in. */
    AppLanguage current();

    /** Makes language the GUI language from the next launch on. */
    void select (AppLanguage language);

    /** Shown in its own language so it can be found whichever one is active. */
    juce::String displayName (AppLanguage language);

    /** Parses the text of a .strings file into key / value pairs. */
    juce::StringPairArray parseStringsFile (const juce::String& text);
}

/** The translation of an English GUI string (the string itself when there is none). */
juce::String tr (const juce::String& key);

/** tr() with printf-style placeholders (%@, %lld, %d, %1$@ ...) replaced in order. */
juce::String trFormat (const juce::String& key, std::initializer_list<juce::String> arguments);

/** For string literals: the source files are UTF-8 (keys such as "Settings…"),
    while juce::String (const char*) expects ASCII. */
inline juce::String tr (const char* key) { return tr (juce::String::fromUTF8 (key)); }
inline juce::String trFormat (const char* key, std::initializer_list<juce::String> arguments)
{
    return trFormat (juce::String::fromUTF8 (key), arguments);
}

} // namespace mydaw
