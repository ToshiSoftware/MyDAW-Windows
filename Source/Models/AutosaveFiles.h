// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The files in a project folder's "autosave" folder, named
// "autosave_<project name>_<YYYY_MM_DD_HH_MM_SS>.mydaw" (AutosaveFiles in the
// Mac version's Autosave.swift; the names are the same on both).

#pragma once

#include <juce_core/juce_core.h>

#include <optional>

namespace mydaw::AutosaveFiles
{
juce::File folder (const juce::File& projectFolder);
juce::String fileName (const juce::String& projectName, juce::Time date);

/** The project's autosaves, oldest first. Only names of exactly this form
    count: projects sharing the folder ("Song", "Song_2") and any other file
    there are left alone. */
juce::Array<juce::File> files (const juce::String& projectName, const juce::File& projectFolder);

/** Writes a new autosave, then deletes the oldest past `keeping`. False when
    it could not be written, also when the project's folder is gone: that one
    is not made anew. */
bool write (const juce::String& text, const juce::String& projectName, const juce::File& projectFolder,
            juce::Time date, int keeping);

/** When an autosave was made, from its name; nullopt for any other name. */
std::optional<juce::Time> dateOf (const juce::File& file);

struct Source
{
    juce::File projectFile;
    juce::Time date;
};
/** The project an autosave was made from, and when; nullopt for any other
    file, also one that only has such a name. */
std::optional<Source> sourceOf (const juce::File& file);
} // namespace mydaw::AutosaveFiles
