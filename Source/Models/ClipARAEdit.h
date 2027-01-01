// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// What was changed in a clip's sound with an ARA plug-in such as Melodyne
// (ClipARAEdit.swift): the plug-in's own data, which only it can read. Kept
// also when the plug-in is not there.

#pragma once

#include <juce_core/juce_core.h>

#include <memory>
#include <optional>

namespace mydaw
{
class ClipARAEdit
{
public:
    /** plugin: see ARAPlugin, not the ARA factory ID (Melodyne's changes with
        every version). archiveID: the plug-in's name for the format of archive.
        objectID: the name the edits are stored under in archive. */
    ClipARAEdit (const juce::String& plugin, const juce::String& archiveID, const juce::String& objectID, juce::MemoryBlock archive);

    const juce::String& plugin() const { return content->plugin; }
    const juce::String& archiveID() const { return content->archiveID; }
    const juce::String& objectID() const { return content->objectID; }
    const juce::MemoryBlock& archive() const { return content->archive; }
    /** The same for the same content. */
    const juce::String& id() const { return content->id; }

    bool operator== (const ClipARAEdit& other) const { return content == other.content || content->id == other.content->id; }

    /** The file with the edited sound of that part of the recording (the same name on the Mac). */
    juce::String fileName (const juce::String& original, double start, double duration) const;

    /** In the project file, once for all clips that have it; the archive is compressed. */
    juce::var toVar() const;
    /** Nothing when the entry is damaged. */
    static std::optional<ClipARAEdit> fromVar (const juce::var& value);

private:
    struct Content
    {
        juce::String plugin, archiveID, objectID;
        juce::MemoryBlock archive;
        juce::String id;
    };
    std::shared_ptr<const Content> content;   // never null, never changed: copies of a clip share it
};
} // namespace mydaw
