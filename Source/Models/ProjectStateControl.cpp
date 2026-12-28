// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// External control (ProjectState+Control.swift of the Mac version): the UI's
// operations with the target given, no dialogs, no window opened, and the
// user's current track and selection left as they were.

#include "ProjectState.h"
#include "Takes.h"

#include "../Audio/AudioEngine.h"
#include "../Audio/PluginCatalog.h"

namespace mydaw
{
juce::String ProjectState::controlAddTrack (bool instrumentTrack, const juce::String& name, bool stereo,
                                            const std::optional<TrackPluginDescriptor>& instrument,
                                            const juce::String& beforeTrackID, const juce::String& folderID)
{
    const auto list = rows();
    int index = (int) list.size();
    juce::String inFolder;
    bool placed = false;
    if (beforeTrackID.isNotEmpty())
        for (int i = 0; i < (int) list.size(); ++i)
            if (! list[(size_t) i].isFolder && list[(size_t) i].id == beforeTrackID)
            {
                index = i;
                if (auto* t = track (beforeTrackID))
                    inFolder = t->folderID.value_or (juce::String());
                placed = true;
                break;
            }
    if (! placed && folderID.isNotEmpty() && folder (folderID) != nullptr)
    {
        int header = 0;
        while (header < (int) list.size() && list[(size_t) header].id != folderID)
            ++header;
        index = std::max (endOfFolderIndex (list, folderID), header + 1);
        inFolder = folderID;
    }

    const auto previousCurrent = doc.selectedTrackId;
    const auto previousOpen = [this, &inFolder]
    {
        auto* f = inFolder.isNotEmpty() ? folder (inFolder) : nullptr;
        return f != nullptr ? f->isOpen : true;
    }();
    NewTrack options;
    options.instrumentTrack = instrumentTrack;
    std::optional<TrackPluginDescriptor> plugin;
    if (instrument.has_value())
        plugin = PluginCatalog::newInstance (*instrument);
    options.name = name.isNotEmpty() ? name : (plugin.has_value() ? trackName (*plugin) : juce::String());
    // Armed so a MIDI keyboard plays a new instrument right away, as in the
    // UI; audio tracks start unarmed.
    options.armed = instrumentTrack;
    options.instrument = plugin;
    const auto id = insertNewTrack (index, inFolder, options);
    if (auto* t = track (id); t != nullptr && ! stereo && ! instrumentTrack)
    {
        t->channelMode = "Mono";
        Takes::followTracks (doc);   // in a group folder it may have takes
    }
    // insertNewTrack makes the track current and opens its folder: undo both.
    if (previousCurrent.has_value() && track (*previousCurrent) != nullptr)
        doc.selectedTrackId = previousCurrent;
    if (auto* f = inFolder.isNotEmpty() ? folder (inFolder) : nullptr)
        f->isOpen = previousOpen;
    syncEngine();
    sendChangeMessage();
    return id;
}

juce::String ProjectState::controlAddFolder (const juce::String& name, const juce::String& beforeRowID)
{
    const auto list = rows();
    int index = (int) list.size();
    if (beforeRowID.isNotEmpty())
    {
        index = -1;
        for (int i = 0; i < (int) list.size(); ++i)
            if (list[(size_t) i].id == beforeRowID)
                index = i;
        if (index < 0)
            return {};
        if (auto* t = track (beforeRowID); t != nullptr && t->folderID.has_value())
            return {};
    }
    std::set<juce::String> before;
    for (const auto& f : doc.folders)
        before.insert (f.id);
    insertNewFolder (index);
    for (auto& f : doc.folders)
        if (before.count (f.id) == 0)
        {
            if (name.trim().isNotEmpty())
                f.name = name.trim();
            sendChangeMessage();
            return f.id;
        }
    return {};
}

juce::String ProjectState::controlDuplicateRow (const juce::String& id, bool withoutTakes)
{
    const auto previousCurrent = doc.selectedTrackId;
    std::set<juce::String> before;
    for (const auto& row : rows())
        before.insert (row.id);
    if (folder (id) != nullptr)
        duplicateFolder (id, withoutTakes);
    else
        duplicateTrack (id, withoutTakes);
    doc.selectedTrackId = previousCurrent;
    sendChangeMessage();
    // The track or folder comes before its takes or tracks.
    for (const auto& row : rows())
        if (before.count (row.id) == 0)
            return row.id;
    return {};
}

juce::String ProjectState::rowAfterFolder (const juce::String& folderID, const juce::String& exceptTrackID) const
{
    const auto list = rows();
    for (auto i = (size_t) endOfFolderIndex (list, folderID); i < list.size(); ++i)
    {
        const auto& id = list[i].id;
        const auto* t = FolderGroup::track (doc, id);
        if (exceptTrackID.isEmpty() || (id != exceptTrackID && (t == nullptr || t->parentTrackID != exceptTrackID)))
            return id;
    }
    return {};
}

void ProjectState::controlSetVolume (const juce::String& trackID, float volume)
{
    if (auto* t = track (trackID))
    {
        t->volume = volume;
        syncMixer();
        sendChangeMessage();
    }
}

void ProjectState::controlSetPan (const juce::String& trackID, float pan)
{
    if (auto* t = track (trackID))
    {
        t->pan = juce::jlimit (-1.0f, 1.0f, pan);
        syncMixer();
        sendChangeMessage();
    }
}
} // namespace mydaw
