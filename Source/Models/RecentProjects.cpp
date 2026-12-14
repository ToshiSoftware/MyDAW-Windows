// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "RecentProjects.h"
#include "AppSettings.h"

namespace mydaw
{
namespace
{
/** Paths compare case-insensitively on Windows. */
bool samePath (const juce::String& a, const juce::String& b)
{
    return juce::File (a) == juce::File (b);
}
} // namespace

RecentProjects::RecentProjects()
{
    const auto parsed = juce::JSON::parse (AppSettings::get().properties().getValue (AppSettings::recentProjectsKey));
    if (auto* items = parsed.getArray())
        for (const auto& item : *items)
        {
            const auto path = item.getProperty ("path", {}).toString();
            if (path.isEmpty())
                continue;
            RecentProject entry;
            entry.path = path;
            entry.lastSavedAt = juce::Time ((juce::int64) item.getProperty ("lastSavedAt", 0));
            list.push_back (entry);
        }
}

void RecentProjects::noteSaved (const juce::File& projectFile)
{
    moveToTop (projectFile, juce::Time::getCurrentTime());
}

void RecentProjects::noteOpened (const juce::File& projectFile)
{
    auto lastSaved = projectFile.getLastModificationTime();
    if (lastSaved.toMilliseconds() == 0)
    {
        lastSaved = juce::Time::getCurrentTime();
        for (const auto& e : list)
            if (samePath (e.path, projectFile.getFullPathName()))
                lastSaved = e.lastSavedAt;
    }
    moveToTop (projectFile, lastSaved);
}

void RecentProjects::remove (const juce::String& path)
{
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const auto& e) { return samePath (e.path, path); }),
                list.end());
    persist();
}

void RecentProjects::moveToTop (const juce::File& projectFile, juce::Time lastSavedAt)
{
    const auto path = projectFile.getFullPathName();
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const auto& e) { return samePath (e.path, path); }),
                list.end());
    list.insert (list.begin(), RecentProject { path, lastSavedAt });
    if ((int) list.size() > maxCount)
        list.resize ((size_t) maxCount);
    persist();
}

void RecentProjects::persist()
{
    juce::Array<juce::var> items;
    for (const auto& e : list)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("path", e.path);
        o->setProperty ("lastSavedAt", e.lastSavedAt.toMilliseconds());
        items.add (juce::var (o));
    }
    AppSettings::get().properties().setValue (AppSettings::recentProjectsKey, juce::JSON::toString (items, true));
    AppSettings::get().saveNow();
    sendChangeMessage();
}
} // namespace mydaw
