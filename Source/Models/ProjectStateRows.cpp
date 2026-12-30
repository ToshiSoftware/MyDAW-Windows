// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Track folders and the order of the track list (ProjectState+Folders.swift,
// and the track operations of ProjectState.swift).
//
// The document keeps the rows as the order of doc.tracks plus each folder's
// position (its index among all rows), as the Mac version saves them. Every
// change builds the row list, changes it and writes it back with applyRows(),
// which also takes out of its folder any track that is not in the folder's
// block (rowsDidChange), so a folder's tracks always stay together.

#include "ProjectState.h"
#include "ClipEditing.h"
#include "Localization.h"
#include "Takes.h"
#include "../Audio/AudioEngine.h"

#include <algorithm>

namespace mydaw
{
namespace
{
bool isMixerOnly (const TrackDocument& t)
{
    return t.kind == "instrumentOutput" || t.kind == "bus";
}
} // namespace

std::vector<ProjectState::Row> ProjectState::rows() const
{
    std::vector<Row> result;
    std::set<juce::String> usedIDs;
    for (const auto& t : doc.tracks)
    {
        result.push_back ({ false, t.id });
        usedIDs.insert (t.id);
    }
    // As the Mac version reads them: in position order, each at its position
    // (clamped); a folder whose ID is already taken is left out.
    std::vector<const TrackFolderDocument*> folders;
    for (const auto& f : doc.folders)
        folders.push_back (&f);
    std::stable_sort (folders.begin(), folders.end(),
                      [] (const TrackFolderDocument* a, const TrackFolderDocument* b) { return a->position < b->position; });
    for (auto* f : folders)
    {
        if (! usedIDs.insert (f->id).second)
            continue;
        const auto index = (size_t) juce::jlimit<juce::int64> (0, (juce::int64) result.size(), f->position);
        result.insert (result.begin() + (std::ptrdiff_t) index, { true, f->id });
    }
    return result;
}

void ProjectState::applyRows (const std::vector<Row>& requestedRows)
{
    // rowsDidChange: instrument outputs and takes follow their tracks, and a
    // track stays in its folder only inside the folder's block.
    const auto newRows = withChildTracksInPlace (requestedRows);
    juce::String currentFolderID;
    for (const auto& row : newRows)
    {
        if (row.isFolder)
        {
            currentFolderID = row.id;
            continue;
        }
        auto* t = track (row.id);
        if (t == nullptr)
            continue;
        if (t->folderID.has_value() && *t->folderID == currentFolderID)
            continue;
        t->folderID.reset();
        currentFolderID = {};
    }

    std::vector<TrackDocument> tracks;
    std::vector<TrackFolderDocument> folders;
    for (size_t i = 0; i < newRows.size(); ++i)
    {
        const auto& row = newRows[i];
        if (row.isFolder)
        {
            if (auto* f = folder (row.id))
            {
                folders.push_back (*f);
                folders.back().position = (juce::int64) i;
            }
        }
        else if (auto* t = track (row.id))
            tracks.push_back (std::move (*t));
    }
    doc.tracks = std::move (tracks);
    doc.folders = std::move (folders);
    Takes::followTracks (doc);
}

std::vector<ProjectState::Row> ProjectState::visibleRows() const
{
    std::set<juce::String> closed;
    for (const auto& f : doc.folders)
        if (! f.isOpen)
            closed.insert (f.id);
    std::vector<Row> result;
    for (const auto& row : rows())
    {
        if (! row.isFolder)
        {
            auto* t = const_cast<ProjectState*> (this)->track (row.id);
            if (t == nullptr || isMixerOnly (*t))
                continue;
            if (Takes::isTake (*t))
                if (const auto* parent = Takes::parentOf (doc, *t); parent == nullptr || ! parent->areTakesShown)
                    continue;
            if (t->folderID.has_value() && closed.count (*t->folderID) > 0)
                continue;
        }
        result.push_back (row);
    }
    return result;
}

std::vector<juce::String> ProjectState::visibleTrackIDs() const
{
    std::vector<juce::String> ids;
    for (const auto& row : visibleRows())
        if (! row.isFolder)
            ids.push_back (row.id);
    return ids;
}

bool ProjectState::isTrackVisible (const TrackDocument& t) const
{
    if (Takes::isTake (t))
        if (const auto* parent = Takes::parentOf (doc, t); parent == nullptr || ! parent->areTakesShown)
            return false;
    if (! t.folderID.has_value())
        return true;
    auto* f = folder (*t.folderID);
    return f == nullptr || f->isOpen;
}

TrackFolderDocument* ProjectState::folder (const juce::String& id)
{
    for (auto& f : doc.folders)
        if (f.id == id)
            return &f;
    return nullptr;
}

const TrackFolderDocument* ProjectState::folder (const juce::String& id) const
{
    return const_cast<ProjectState*> (this)->folder (id);
}

std::vector<juce::String> ProjectState::trackIDsIn (const juce::String& folderID) const
{
    std::vector<juce::String> ids;
    for (const auto& t : doc.tracks)
        if (t.folderID.has_value() && *t.folderID == folderID)
            ids.push_back (t.id);
    return ids;
}

int ProjectState::rowHeight (const Row& row) const
{
    if (row.isFolder)
        return folderRowHeight;
    auto* t = const_cast<ProjectState*> (this)->track (row.id);
    if (t == nullptr)
        return 1;
    // A take (half a track) or a row made low is never drawn below the least
    // height, however small the scale; its own height stays as it is.
    return juce::roundToInt (std::max (minimumRowHeight, t->trackHeight * doc.trackHeightScale));
}

int ProjectState::rowTop (const juce::String& rowID) const
{
    int y = 0;
    for (const auto& row : visibleRows())
    {
        if (row.id == rowID)
            return y;
        y += rowHeight (row) + 1;
    }
    return y;
}

int ProjectState::contentHeight() const
{
    int y = 0;
    for (const auto& row : visibleRows())
        y += rowHeight (row) + 1;
    return std::max (0, y - 1);
}

std::optional<juce::String> ProjectState::trackIDAtY (double y) const
{
    int top = 0;
    for (const auto& row : visibleRows())
    {
        const int h = rowHeight (row);
        if (y >= top && y < top + h)
            return row.isFolder ? std::nullopt : std::optional<juce::String> (row.id);
        top += h + 1;
    }
    return std::nullopt;
}

std::optional<int> ProjectState::trackIndexNearestY (double y) const
{
    std::optional<std::pair<int, double>> best;
    int index = 0, top = 0;
    for (const auto& row : visibleRows())
    {
        const int h = rowHeight (row);
        if (! row.isFolder)
        {
            const double distance = y < top ? top - y : std::max (0.0, y - (top + h));
            if (! best.has_value() || distance < best->second)
                best = std::make_pair (index, distance);
            ++index;
        }
        top += h + 1;
    }
    if (! best.has_value())
        return std::nullopt;
    return best->first;
}

int ProjectState::endOfFolderIndex (const std::vector<Row>& rowList, const juce::String& folderID) const
{
    int index = 0;
    while (index < (int) rowList.size() && rowList[(size_t) index].id != folderID)
        ++index;
    if (index >= (int) rowList.size())
        return (int) rowList.size();
    ++index;
    while (index < (int) rowList.size())
    {
        const auto& row = rowList[(size_t) index];
        auto* t = row.isFolder ? nullptr : const_cast<ProjectState*> (this)->track (row.id);
        if (t == nullptr || ! t->folderID.has_value() || *t->folderID != folderID)
            break;
        ++index;
    }
    return index;
}

void ProjectState::releaseSelectionOfHiddenTracks()
{
    // Edits never reach a hidden row, so it lets go of its selected clips. A
    // hidden take also lets go of its S, which could not be seen.
    bool takeReleased = false;
    for (auto& t : doc.tracks)
        if (! isTrackVisible (t))
        {
            if (Takes::isTake (t) && t.isSoloed)
            {
                t.isSoloed = false;
                takeReleased = true;
            }
            clipSelection.erase (t.id);
            if (timeRange.has_value()
                && std::find (timeRange->trackIDs.begin(), timeRange->trackIDs.end(), t.id) != timeRange->trackIDs.end())
                timeRange.reset();
        }
    if (takeReleased)
        syncEngine();
}

// Adding ---------------------------------------------------------------------------

std::pair<int, juce::String> ProjectState::newTrackPlace() const
{
    const auto list = rows();
    auto* current = doc.selectedTrackId.has_value() ? const_cast<ProjectState*> (this)->track (*doc.selectedTrackId) : nullptr;
    if (current == nullptr)
        return { (int) list.size(), {} };
    int index = 0;
    while (index < (int) list.size() && list[(size_t) index].id != current->id)
        ++index;
    if (index >= (int) list.size())
        return { (int) list.size(), {} };
    auto* f = current->folderID.has_value() ? folder (*current->folderID) : nullptr;
    if (f == nullptr)
        return { index + 1, {} };
    return { f->isOpen ? index + 1 : endOfFolderIndex (list, f->id), f->id };
}

void ProjectState::addAudioTrack()
{
    const auto [index, folderID] = newTrackPlace();
    insertNewTrack (index, folderID);
}

juce::String ProjectState::insertNewTrack (int rowIndex, const juce::String& folderID, const NewTrack& options)
{
    int count = 0;
    for (const auto& t : doc.tracks)
        if (! isMixerOnly (t) && ! Takes::isTake (t))
            ++count;
    const int index = count + 1;

    TrackDocument t;
    t.id = ClipEdit::newID();
    t.kind = options.instrumentTrack ? "instrument" : "audio";
    t.name = options.name.isNotEmpty() ? options.name
           : (options.instrumentTrack ? "Instrument " : "Audio ") + juce::String (index);
    t.channelMode = "Stereo";
    t.isRecordArmed = options.armed;
    t.instrument = options.instrument;
    auto* f = folderID.isNotEmpty() ? folder (folderID) : nullptr;
    t.color = f != nullptr ? f->color : defaultTrackColor (index - 1);
    if (f != nullptr)
    {
        t.folderID = f->id;
        // The new track becomes the current one, so it is shown.
        f->isOpen = true;
    }
    doc.tracks.push_back (t);

    auto list = rows();
    list.pop_back();   // the new track, appended last above
    rowIndex = juce::jlimit (0, (int) list.size(), rowIndex);
    list.insert (list.begin() + rowIndex, { false, t.id });
    applyRows (list);
    doc.selectedTrackId = t.id;
    syncEngine();
    matchToGroup (t.id);
    sendChangeMessage();
    return t.id;
}

void ProjectState::insertNewFolder (int rowIndex)
{
    const int number = (int) doc.folders.size() + 1;
    TrackFolderDocument f;
    f.id = ClipEdit::newID();
    f.name = trFormat ("Folder %lld", { juce::String (number) });
    f.color = defaultTrackColor (number - 1);
    auto list = rows();
    doc.folders.push_back (f);
    rowIndex = juce::jlimit (0, (int) list.size(), rowIndex);
    list.insert (list.begin() + rowIndex, { true, f.id });
    applyRows (list);
    sendChangeMessage();
}

void ProjectState::addFolder()
{
    const auto list = rows();
    int index = (int) list.size();
    if (doc.selectedTrackId.has_value())
        if (auto* current = track (*doc.selectedTrackId))
        {
            // Above the current track, or above its folder (folders do not nest).
            const auto anchor = current->folderID.value_or (Takes::isTake (*current) ? current->parentTrackID.value_or (current->id) : current->id);
            for (int i = 0; i < (int) list.size(); ++i)
                if (list[(size_t) i].id == anchor)
                    index = i;
        }
    insertNewFolder (index);
}

void ProjectState::addFolderAbove (const juce::String& rowID)
{
    const auto list = rows();
    for (int i = 0; i < (int) list.size(); ++i)
    {
        if (list[(size_t) i].id != rowID)
            continue;
        if (! list[(size_t) i].isFolder)
            if (auto* t = track (rowID); t != nullptr && t->folderID.has_value())
                return;   // not inside a folder: folders do not nest
        insertNewFolder (i);
        return;
    }
}

void ProjectState::addTrackAbove (const juce::String& rowID)
{
    const auto list = rows();
    for (int i = 0; i < (int) list.size(); ++i)
    {
        if (list[(size_t) i].id != rowID)
            continue;
        if (list[(size_t) i].isFolder)
            insertNewTrack (i + 1, rowID);
        else if (auto* t = track (rowID))
            insertNewTrack (i, t->folderID.value_or (juce::String()));
        return;
    }
}

// Duplicating ----------------------------------------------------------------------

bool ProjectState::canDuplicateRows() const
{
    return ! audioEngine->isPlaying() && ! isEditLocked();
}

TrackDocument ProjectState::makeTrackCopy (const TrackDocument& source, std::set<juce::String>& takenNames,
                                           const std::optional<juce::String>& folderID, bool withoutTakes) const
{
    TrackDocument copy;
    copy.id = ClipEdit::newID();
    copy.kind = source.kind;
    copy.name = ClipEdit::duplicateName (source.name, takenNames);
    takenNames.insert (copy.name);
    copy.channelMode = source.channelMode;
    copy.inputChannelIndex = source.inputChannelIndex;
    // Without its takes the R of the source, which belongs to one, is off.
    copy.isRecordArmed = source.isRecordArmed && ! withoutTakes;
    copy.isMuted = source.isMuted;
    copy.isSoloed = source.isSoloed;
    copy.isInputMonitoring = source.isInputMonitoring;
    copy.volume = source.volume;
    copy.pan = source.pan;
    copy.trackHeight = source.trackHeight;
    copy.color = source.color;
    copy.folderID = folderID;
    copy.areTakesShown = source.areTakesShown;
    copy.isVolumeAutomationEnabled = source.isVolumeAutomationEnabled;
    for (const auto& p : source.volumeAutomation)
        copy.volumeAutomation.push_back ({ ClipEdit::newID(), p.time, p.level, p.curve });
    for (const auto& c : source.clips)
        copy.clips.push_back (ClipEdit::duplicate (c, c.startTime));
    if (withoutTakes)
        for (auto& c : copy.clips)
            c.sourceTakeNumber.reset();   // the copy has no such take
    for (const auto& m : source.midiClips)
    {
        auto clip = m;
        clip.id = ClipEdit::newID();
        copy.midiClips.push_back (clip);
    }
    for (const auto& s : source.fxSends)
        copy.fxSends.push_back ({ ClipEdit::newID(), s.fxChannelID, s.level, s.enabled });
    // Plug-ins: new instances with the same settings (their saved states are copied).
    auto newInstance = [this] (const TrackPluginDescriptor& p)
    {
        auto instance = p;
        instance.id = ClipEdit::newID();
        for (const auto& state : doc.pluginStates)
            if (state.pluginID == p.id)
            {
                auto stateCopy = state;
                stateCopy.pluginID = instance.id;
                const_cast<ProjectState*> (this)->doc.pluginStates.push_back (stateCopy);
                break;
            }
        return instance;
    };
    for (const auto& p : source.plugins)
        copy.plugins.push_back (newInstance (p));
    if (source.instrument.has_value())
        copy.instrument = newInstance (*source.instrument);
    return copy;
}

std::vector<TrackDocument> ProjectState::makeTakeCopies (const juce::String& trackID, const TrackDocument& trackCopy) const
{
    std::vector<TrackDocument> copies;
    for (const auto index : Takes::indicesOf (doc, trackID))
    {
        const auto& take = doc.tracks[index];
        auto copy = Takes::make (Takes::number (take), trackCopy);
        copy.trackHeight = take.trackHeight;
        copy.isRecordArmed = take.isRecordArmed;   // as the track's own R, copied with it
        for (const auto& c : take.clips)
            copy.clips.push_back (ClipEdit::duplicate (c, c.startTime));
        copies.push_back (std::move (copy));
    }
    return copies;
}

void ProjectState::duplicateTrack (const juce::String& id, bool withoutTakes)
{
    auto* source = track (id);
    if (! canDuplicateRows() || source == nullptr || Takes::isTake (*source))
        return;
    capturePluginStates();   // the copies get the plug-ins' current settings
    std::set<juce::String> taken;
    for (const auto& t : doc.tracks)
        taken.insert (t.name);
    const bool leavesTakes = withoutTakes && hasTakes (id);
    const auto* group = leavesTakes ? groupFolderOf (id) : nullptr;
    const auto copy = makeTrackCopy (*source, taken, group == nullptr ? source->folderID : std::nullopt, leavesTakes);
    const auto takeCopies = leavesTakes ? std::vector<TrackDocument>() : makeTakeCopies (id, copy);
    auto list = rows();
    auto it = std::find_if (list.begin(), list.end(), [&] (const Row& r) { return r.id == id; });
    const auto index = group != nullptr ? (size_t) endOfFolderIndex (list, group->id)
                     : it == list.end() ? list.size() : (size_t) (it - list.begin()) + 1;
    doc.tracks.push_back (copy);
    list.insert (list.begin() + (std::ptrdiff_t) index, { false, copy.id });
    for (const auto& take : takeCopies)
    {
        doc.tracks.push_back (take);
        list.push_back ({ false, take.id });   // applyRows puts it below its track
    }
    applyRows (list);
    doc.selectedTrackId = copy.id;
    syncEngine();
    sendChangeMessage();
}

void ProjectState::duplicateFolder (const juce::String& id, bool withoutTakes)
{
    auto* source = folder (id);
    if (! canDuplicateRows() || source == nullptr)
        return;
    capturePluginStates();   // the copies get the plug-ins' current settings
    std::set<juce::String> folderNames;
    for (const auto& f : doc.folders)
        folderNames.insert (f.name);
    TrackFolderDocument folderCopy = *source;
    folderCopy.id = ClipEdit::newID();
    folderCopy.isGroup = source->isGroup && ! withoutTakes;
    folderCopy.name = ClipEdit::duplicateName (source->name, folderNames);

    std::set<juce::String> taken;
    for (const auto& t : doc.tracks)
        taken.insert (t.name);
    std::vector<TrackDocument> copies;
    for (const auto& trackID : trackIDsIn (id))
        if (auto* t = track (trackID); t != nullptr && ! isMixerOnly (*t) && ! Takes::isTake (*t))
        {
            const bool leavesTakes = withoutTakes && hasTakes (trackID);
            copies.push_back (makeTrackCopy (*t, taken, folderCopy.id, leavesTakes));
            if (leavesTakes)
                continue;
            const auto takeCopies = makeTakeCopies (trackID, copies.back());
            copies.insert (copies.end(), takeCopies.begin(), takeCopies.end());
        }

    auto list = rows();
    const int at = endOfFolderIndex (list, id);
    std::vector<Row> inserted { { true, folderCopy.id } };
    for (const auto& c : copies)
        inserted.push_back ({ false, c.id });
    doc.folders.push_back (folderCopy);
    for (auto& c : copies)
        doc.tracks.push_back (std::move (c));
    list.insert (list.begin() + at, inserted.begin(), inserted.end());
    applyRows (list);
    syncEngine();
    sendChangeMessage();
}

// Removing -------------------------------------------------------------------------

void ProjectState::confirmDeletion (const juce::String& name, const juce::String& detail, std::function<void()> onDelete)
{
    auto* window = new juce::AlertWindow (trFormat ("Delete \xe2\x80\x9c%@\xe2\x80\x9d?", { name }), detail,
                                          juce::MessageBoxIconType::WarningIcon);
    window->addButton (tr ("Delete"), 1);
    // Return and Escape both cancel, so a stray key press never deletes.
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::returnKey), juce::KeyPress (juce::KeyPress::escapeKey));
    window->getButton (0)->setExplicitFocusOrder (2);   // the focus on Cancel: Return presses the button that has it
    window->enterModalState (true, juce::ModalCallbackFunction::create ([onDelete] (int result)
    {
        if (result == 1 && onDelete)
            onDelete();
    }), true);
}

void ProjectState::confirmDeleteTrack (const juce::String& id)
{
    auto* t = track (id);
    if (t == nullptr || (isRecordingLocked() && t->isRecordArmed))
        return;
    confirmDeletion (t->name,
                     hasTakes (id) ? tr ("The track's takes, clips, plug-ins and sends will be removed. This cannot be undone.")
                                   : tr ("The track's clips, plug-ins and sends will be removed. This cannot be undone."),
                     [weak = juce::WeakReference<ProjectState> (this), id]
                     {
                         if (auto* self = weak.get())
                             self->deleteTrack (id);
                     });
}

void ProjectState::deleteTrack (const juce::String& id)
{
    auto* t = track (id);
    // Not a track being recorded: its take is still being written.
    if (t == nullptr || (isRecordingLocked() && t->isRecordArmed))
        return;
    if (Takes::isTake (*t))
    {
        deleteTake (id);
        return;
    }
    // An instrument track's output channels and an audio track's takes go with it.
    std::set<juce::String> removed { id };
    for (const auto& other : doc.tracks)
        if (other.parentTrackID == id)
            removed.insert (other.id);
    auto list = rows();
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const Row& r) { return removed.count (r.id) > 0; }), list.end());
    applyRows (list);
    // Channels whose destination is gone go to MASTER.
    for (auto& other : doc.tracks)
        if (other.outputDestinationID.has_value() && track (*other.outputDestinationID) == nullptr)
            other.outputDestinationID.reset();
    for (const auto& r : removed)
        clipSelection.erase (r);
    if (timeRange.has_value())
        timeRange.reset();
    if (doc.selectedTrackId.has_value() && removed.count (*doc.selectedTrackId) > 0)
    {
        if (doc.tracks.empty())
            doc.selectedTrackId.reset();
        else
            doc.selectedTrackId = doc.tracks.front().id;
    }
    syncEngine();
    sendChangeMessage();
}

void ProjectState::confirmDeleteFolder (const juce::String& id)
{
    auto* f = folder (id);
    if (f == nullptr)
        return;
    confirmDeletion (f->name, f->isGroup && ! tracksWithTakes (id).empty()
                                  ? groupNoReturnDetail()
                                  : tr ("The tracks in the folder are not deleted. They stay where they are, out of the folder."),
                     [weak = juce::WeakReference<ProjectState> (this), id]
                     {
                         if (auto* self = weak.get())
                             self->deleteFolder (id);
                     });
}

void ProjectState::deleteFolder (const juce::String& id)
{
    if (folder (id) == nullptr)
        return;
    for (auto& t : doc.tracks)
        if (t.folderID.has_value() && *t.folderID == id)
            t.folderID.reset();
    auto list = rows();
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const Row& r) { return r.id == id; }), list.end());
    applyRows (list);
    releaseSelectionOfHiddenTracks();
    syncMixer();
    sendChangeMessage();
}

// Folder buttons -------------------------------------------------------------------

void ProjectState::toggleFolderOpen (const juce::String& id)
{
    auto* f = folder (id);
    if (f == nullptr)
        return;
    f->isOpen = ! f->isOpen;
    if (! f->isOpen)
        releaseSelectionOfHiddenTracks();
    sendChangeMessage();
}

void ProjectState::toggleFolderMute (const juce::String& id)
{
    auto* f = folder (id);
    // Does nothing on an empty folder.
    if (f == nullptr || trackIDsIn (id).empty())
        return;
    f->isMuted = ! f->isMuted;
    syncMixer();
    sendChangeMessage();
}

void ProjectState::toggleFolderSolo (const juce::String& id)
{
    auto* f = folder (id);
    if (f == nullptr || trackIDsIn (id).empty())
        return;
    f->isSoloed = ! f->isSoloed;
    syncMixer();
    sendChangeMessage();
}

void ProjectState::renameFolder (const juce::String& id, const juce::String& name)
{
    if (auto* f = folder (id); f != nullptr && f->name != name)
    {
        f->name = name;
        sendChangeMessage();
    }
}

void ProjectState::setFolderColor (const juce::String& id, ColorDocument color)
{
    if (auto* f = folder (id))
    {
        f->color = color;
        sendChangeMessage();
    }
}

// Reordering -----------------------------------------------------------------------

void ProjectState::moveTrack (const juce::String& id, const juce::String& beforeRowID, const juce::String& folderID)
{
    auto* t = track (id);
    // A take stays with its track.
    if (t == nullptr || Takes::isTake (*t) || beforeRowID == id || groupMoveRefusal (id, folderID) != GroupMoveRefusal::none)
        return;
    const auto old = rows();
    auto list = old;
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const Row& r) { return r.id == id; }), list.end());
    auto at = list.end();
    if (beforeRowID.isNotEmpty())
        at = std::find_if (list.begin(), list.end(), [&] (const Row& r) { return r.id == beforeRowID; });
    list.insert (at, { false, id });

    auto* destination = folderID.isNotEmpty() ? folder (folderID) : nullptr;
    const auto newFolder = destination != nullptr ? std::optional<juce::String> (destination->id) : std::nullopt;
    auto sameOrder = [] (const std::vector<Row>& a, const std::vector<Row>& b)
    {
        return a.size() == b.size() && std::equal (a.begin(), a.end(), b.begin(), [] (const Row& x, const Row& y) { return x.id == y.id; });
    };
    if (sameOrder (list, old) && t->folderID == newFolder)
        return;
    t->folderID = newFolder;
    applyRows (list);
    // A time selection spans adjacent tracks, which these may no longer be.
    timeRange.reset();
    matchToGroup (id);
    releaseSelectionOfHiddenTracks();
    syncMixer();
    sendChangeMessage();
}

void ProjectState::moveFolder (const juce::String& id, const juce::String& beforeRowID)
{
    const auto old = rows();
    int start = 0;
    while (start < (int) old.size() && old[(size_t) start].id != id)
        ++start;
    if (start >= (int) old.size() || ! old[(size_t) start].isFolder)
        return;
    const int end = endOfFolderIndex (old, id);
    const std::vector<Row> block (old.begin() + start, old.begin() + end);
    if (std::any_of (block.begin(), block.end(), [&] (const Row& r) { return r.id == beforeRowID; }))
        return;
    auto list = old;
    list.erase (list.begin() + start, list.begin() + end);
    auto at = list.end();
    if (beforeRowID.isNotEmpty())
        at = std::find_if (list.begin(), list.end(), [&] (const Row& r) { return r.id == beforeRowID; });
    // Folders do not nest: not in front of a track inside another folder.
    if (at != list.end() && ! at->isFolder)
        if (auto* t = track (at->id); t != nullptr && t->folderID.has_value())
            return;
    list.insert (at, block.begin(), block.end());
    if (std::equal (list.begin(), list.end(), old.begin(), [] (const Row& x, const Row& y) { return x.id == y.id; }))
        return;
    applyRows (list);
    timeRange.reset();
    sendChangeMessage();
}
} // namespace mydaw
