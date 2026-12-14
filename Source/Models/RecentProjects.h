// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The start screen's "Recent Projects" list (RecentProjects.swift): recently
// opened or saved projects, most recent first, at most 50, kept in the
// settings file.

#pragma once

#include <juce_events/juce_events.h>

#include <vector>

namespace mydaw
{
struct RecentProject
{
    juce::String path;       // the .mydaw file
    juce::Time lastSavedAt;

    juce::File file() const { return juce::File (path); }
    juce::String name() const { return file().getFileNameWithoutExtension(); }
    bool exists() const { return file().existsAsFile(); }
};

class RecentProjects : public juce::ChangeBroadcaster
{
public:
    static constexpr int maxCount = 50;

    RecentProjects();

    const std::vector<RecentProject>& entries() const { return list; }

    /** Records a save of the project file now. */
    void noteSaved (const juce::File& projectFile);

    /** Records an open. The date shown stays the project's last save, read
        from the file itself. */
    void noteOpened (const juce::File& projectFile);

    void remove (const juce::String& path);

private:
    std::vector<RecentProject> list;

    void moveToTop (const juce::File& projectFile, juce::Time lastSavedAt);
    void persist();
};
} // namespace mydaw
