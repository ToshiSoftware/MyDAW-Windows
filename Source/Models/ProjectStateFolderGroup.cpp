// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Group folders (ProjectState+FolderGroup.swift): turning a group on and off,
// making its clips the same length, and moving tracks in and out. Which rows
// and clips go together is in FolderGroup.h.

#include "ProjectState.h"
#include "ClipEditing.h"
#include "Localization.h"
#include "Takes.h"
#include "../Audio/AudioEngine.h"

namespace mydaw
{
namespace
{
void showGroupMessage (const juce::String& message, const juce::String& detail)
{
    juce::AlertWindow::showAsync (juce::MessageBoxOptions()
                                      .withIconType (juce::MessageBoxIconType::InfoIcon)
                                      .withTitle (message)
                                      .withMessage (detail)
                                      .withButton (tr ("OK")),
                                  nullptr);
}

/** Return and Escape both cancel. */
void askToContinue (const juce::String& message, const juce::String& detail, const juce::String& button, std::function<void()> onContinue)
{
    auto* window = new juce::AlertWindow (message, detail, juce::MessageBoxIconType::WarningIcon);
    window->addButton (button, 1);
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::returnKey), juce::KeyPress (juce::KeyPress::escapeKey));
    window->getButton (0)->setExplicitFocusOrder (2);   // the focus on Cancel: Return presses the button that has it
    window->enterModalState (true, juce::ModalCallbackFunction::create ([onContinue] (int result)
    {
        if (result == 1 && onContinue)
            onContinue();
    }), true);
}

} // namespace

juce::String ProjectState::groupNoReturnDetail()
{
    return tr ("The tracks and their takes stay, but tracks with takes cannot be put in a group again.");
}

const TrackFolderDocument* ProjectState::groupFolderOf (const juce::String& trackID) const
{
    const auto* t = FolderGroup::track (doc, trackID);
    return t != nullptr ? FolderGroup::folderOf (doc, *t) : nullptr;
}

std::vector<juce::String> ProjectState::groupLanes (const juce::String& trackID) const
{
    return FolderGroup::lanes (doc, trackID);
}

std::vector<FolderGroup::ClipRef> ProjectState::groupClips (const juce::String& trackID, const juce::String& clipID) const
{
    return FolderGroup::clips (doc, { trackID, clipID });
}

// Turning a group on and off --------------------------------------------------------

std::vector<juce::String> ProjectState::tracksWithTakes (const juce::String& folderID) const
{
    return FolderGroup::tracksWithTakes (doc, folderID);
}

bool ProjectState::setGroup (const juce::String& folderID, bool isGroup)
{
    auto* f = folder (folderID);
    if (f == nullptr)
        return false;
    if (f->isGroup == isGroup)
        return true;
    if (! canChangeTakes() || (isGroup && ! tracksWithTakes (folderID).empty()))
        return false;
    f->isGroup = isGroup;
    if (isGroup)
    {
        // R and I are the same on all tracks; where they differ, off.
        const auto lanes = FolderGroup::audioTracks (doc, folderID);
        for (const auto button : { &TrackDocument::isRecordArmed, &TrackDocument::isInputMonitoring })
            if (std::any_of (lanes.begin(), lanes.end(), [&] (const juce::String& id) { return track (id)->*button != track (lanes.front())->*button; }))
                for (const auto& id : lanes)
                    track (id)->*button = false;
        syncMixer();
    }
    sendChangeMessage();
    return true;
}

bool ProjectState::areFolderClipsAligned (const juce::String& folderID) const
{
    std::vector<std::vector<ClipDocument>> lanes;
    for (const auto& id : FolderGroup::audioTracks (doc, folderID))
        lanes.push_back (FolderGroup::track (doc, id)->clips);
    return FolderGroup::areAligned (lanes);
}

void ProjectState::confirmToggleGroup (const juce::String& folderID)
{
    const auto* f = folder (folderID);
    if (f == nullptr || ! canChangeTakes())
        return;
    const juce::WeakReference<ProjectState> weak (this);
    if (f->isGroup)
    {
        if (tracksWithTakes (folderID).empty())
            setGroup (folderID, false);
        else
            askToContinue (trFormat ("Turn off the group \xe2\x80\x9c%@\xe2\x80\x9d?", { f->name }), groupNoReturnDetail(), tr ("Turn Off"), [weak, folderID]
                           {
                               if (auto* self = weak.get())
                                   self->setGroup (folderID, false);
                           });
        return;
    }
    if (const auto withTakes = tracksWithTakes (folderID); ! withTakes.empty())
    {
        juce::StringArray names;
        for (const auto& id : withTakes)
            names.add (track (id)->name);
        showGroupMessage (trFormat ("\xe2\x80\x9c%@\xe2\x80\x9d cannot become a group.", { f->name }),
                          trFormat ("These tracks have takes:\n%@\n\nA group is made from tracks without takes. “Duplicate Track Without Takes” in a track's right-click menu, or “Duplicate Folder Without Takes” in the folder's, makes such copies.",
                                    { names.joinIntoString ("\n") }));
        return;
    }
    if (areFolderClipsAligned (folderID))
    {
        setGroup (folderID, true);
        return;
    }
    askToContinue (trFormat ("The clips in \xe2\x80\x9c%@\xe2\x80\x9d do not start and end together.", { f->name }),
                   tr ("They are filled with silence up to the length of the longest clip, so that every track has clips of the same length. The new clips are made as new files; the recordings are not changed. Undo brings the original clips back."),
                   tr ("Align and Make Group"), [weak, folderID]
                   {
                       auto* self = weak.get();
                       if (self == nullptr || self->folder (folderID) == nullptr || ! self->canChangeTakes()
                           || ! self->tracksWithTakes (folderID).empty())
                           return;
                       if (const auto result = self->alignClips (folderID); result.failed())
                           showGroupMessage (tr ("The clips could not be aligned, so the group was not made."), result.getErrorMessage());
                       else
                           self->setGroup (folderID, true);
                   });
}

juce::Result ProjectState::alignClips (const juce::String& folderID)
{
    std::vector<juce::String> lanes;
    std::vector<ClipDocument> all;
    for (const auto& id : FolderGroup::audioTracks (doc, folderID))
        if (const auto& clips = track (id)->clips; ! clips.empty())
        {
            lanes.push_back (id);
            all.insert (all.end(), clips.begin(), clips.end());
        }

    struct Change { juce::String trackID; std::set<juce::String> old; ClipDocument clip; };
    std::vector<Change> changes;
    juce::Array<juce::File> madeFiles;
    for (const auto& span : FolderGroup::overlappingSpans (all))
    {
        // Each clip lies in exactly one span: the one its middle is in.
        std::vector<std::vector<ClipDocument>> parts;
        for (const auto& id : lanes)
        {
            parts.emplace_back();
            for (const auto& c : track (id)->clips)
                if (const double middle = c.startTime + c.duration / 2.0; middle >= span.first && middle < span.second)
                    parts.back().push_back (c);
        }
        // Where a track that has clips has none here, the lengths differ too.
        const bool complete = std::none_of (parts.begin(), parts.end(), [] (const auto& p) { return p.empty(); });
        if (complete && FolderGroup::areAligned (parts))
            continue;
        for (size_t i = 0; i < lanes.size(); ++i)
        {
            Change change { lanes[i], {}, {} };
            for (const auto& c : parts[i])
                change.old.insert (c.id);
            juce::File made;
            if (const auto result = filledClip (parts[i], *track (lanes[i]), span.first, span.second, change.clip, made); result.failed())
            {
                for (const auto& file : madeFiles)
                    file.deleteFile();
                return result;
            }
            if (made != juce::File())
                madeFiles.add (made);
            changes.push_back (std::move (change));
        }
    }
    beginClipEdit();
    for (auto& change : changes)
    {
        auto& clips = track (change.trackID)->clips;
        clips.erase (std::remove_if (clips.begin(), clips.end(), [&] (const ClipDocument& c) { return change.old.count (c.id) > 0; }), clips.end());
        clips.push_back (std::move (change.clip));
    }
    endClipEdit();
    return juce::Result::ok();
}

juce::Result ProjectState::filledClip (const std::vector<ClipDocument>& clips, const TrackDocument& t, double start, double end,
                                       ClipDocument& result, juce::File& madeFile)
{
    // A clip on its own keeps its gain and mute as settings of the new one.
    TrackDocument source;
    source.id = t.id;
    source.name = t.name;
    source.channelMode = t.channelMode;
    source.clips = clips;
    // Muted clips are left out of the sound, unless there are no others.
    const bool isMuted = ! clips.empty() && std::all_of (clips.begin(), clips.end(), [] (const ClipDocument& c) { return c.isMuted; });
    if (isMuted)
        for (auto& c : source.clips)
            c.isMuted = false;
    const bool single = clips.size() == 1;
    if (single)
        ClipEdit::setGainDB (source.clips.front(), 0.0);
    if (const auto made = makeClip (source, start, end, t.name, "Align_", result, madeFile); made.failed())
        return made;
    if (single)
    {
        ClipEdit::setGainDB (result, clips.front().gainDB);
        result.sourceTakeNumber = clips.front().sourceTakeNumber;
    }
    result.isMuted = isMuted;
    return juce::Result::ok();
}

// Moving tracks in and out ----------------------------------------------------------

ProjectState::GroupMoveRefusal ProjectState::groupMoveRefusal (const juce::String& trackID, const juce::String& folderID) const
{
    const auto* t = FolderGroup::track (doc, trackID);
    const auto* f = folder (folderID);
    if (t == nullptr || t->kind != "audio" || t->folderID == folderID || f == nullptr || ! f->isGroup)
        return GroupMoveRefusal::none;
    if (hasTakes (trackID))
        return GroupMoveRefusal::hasTakes;
    if (! FolderGroup::groupTakeNumbers (doc, folderID).empty() && ! canChangeTakes())
        return GroupMoveRefusal::notStopped;
    return GroupMoveRefusal::none;
}

ProjectState::GroupMoveQuestion ProjectState::groupMoveQuestion (const juce::String& trackID, const juce::String& folderID) const
{
    const auto* t = FolderGroup::track (doc, trackID);
    if (t == nullptr || t->kind != "audio" || t->folderID.value_or (juce::String()) == folderID)
        return GroupMoveQuestion::none;
    if (hasTakes (trackID) && groupFolderOf (trackID) != nullptr)
        return GroupMoveQuestion::leavesWithTakes;
    if (const auto* f = folder (folderID); f != nullptr && f->isGroup && ! FolderGroup::groupTakeNumbers (doc, folderID).empty())
        return GroupMoveQuestion::getsTakes;
    return GroupMoveQuestion::none;
}

void ProjectState::confirmMove (const juce::String& trackID, const juce::String& folderID, std::function<void()> move)
{
    const auto* t = track (trackID);
    if (t == nullptr)
        return;
    switch (groupMoveRefusal (trackID, folderID))
    {
        case GroupMoveRefusal::hasTakes:
            showGroupMessage (trFormat ("\xe2\x80\x9c%@\xe2\x80\x9d cannot be put in the group.", { t->name }),
                              tr ("The track has takes. “Duplicate Track Without Takes” in its right-click menu makes a copy that can be put in."));
            return;
        case GroupMoveRefusal::notStopped:
            showGroupMessage (trFormat ("\xe2\x80\x9c%@\xe2\x80\x9d cannot be put in the group.", { t->name }), tr ("Stop playback or recording first."));
            return;
        case GroupMoveRefusal::none:
            break;
    }
    switch (groupMoveQuestion (trackID, folderID))
    {
        case GroupMoveQuestion::leavesWithTakes:
            askToContinue (trFormat ("Take \xe2\x80\x9c%@\xe2\x80\x9d out of the group?", { t->name }), groupNoReturnDetail(), tr ("Take Out"), std::move (move));
            return;
        case GroupMoveQuestion::getsTakes:
            askToContinue (trFormat ("Put \xe2\x80\x9c%@\xe2\x80\x9d in the group \xe2\x80\x9c%@\xe2\x80\x9d?", { t->name, folder (folderID)->name }),
                           tr ("The track gets the same takes as the group's other tracks, empty. Its clips stay on the track. Take mode cannot be turned off again."),
                           tr ("Put In"), std::move (move));
            return;
        case GroupMoveQuestion::none:
            move();
            return;
    }
}

void ProjectState::matchToGroup (const juce::String& trackID)
{
    auto* t = track (trackID);
    const auto* f = groupFolderOf (trackID);
    if (t == nullptr || f == nullptr || t->kind != "audio" || hasTakes (trackID))
        return;
    const auto ids = FolderGroup::audioTracks (doc, f->id);
    const auto otherID = std::find_if (ids.begin(), ids.end(), [&] (const juce::String& id) { return id != trackID; });
    if (otherID == ids.end())
        return;
    const auto* other = track (*otherID);
    // What is recorded is fixed while recording.
    const bool isLocked = isRecordingLocked();
    t->isInputMonitoring = other->isInputMonitoring;
    if (hasTakes (*otherID))
    {
        t->areTakesShown = other->areTakesShown;
        const auto* armed = isLocked ? nullptr : Takes::armedTake (std::as_const (doc), *otherID);
        const auto armedNumber = armed != nullptr ? std::optional<int> (Takes::number (*armed)) : std::nullopt;
        std::vector<TrackDocument> takes;
        juce::String armedID;
        for (const int number : FolderGroup::takeNumbers (doc, *otherID))
        {
            takes.push_back (Takes::make (number, *t));
            if (armedNumber == number)
                armedID = takes.back().id;
        }
        insertTakes (std::move (takes), trackID);
        // Recording goes to a take from now on.
        Takes::setArmed (doc, trackID, armedID);
    }
    else if (! isLocked)
        t->isRecordArmed = other->isRecordArmed;
    syncEngine();
    sendChangeMessage();
}

// Dragging a clip's handles ----------------------------------------------------------

void ProjectState::beginClipHandleEdit (const juce::String& trackID, const juce::String& clipID)
{
    beginClipEdit();
    clipHandleEdit.emplace (doc, groupClips (trackID, clipID));
    selectClip (trackID, clipID);
}

void ProjectState::beginClipTrim (const juce::String& trackID, const juce::String& clipID, bool atStart)
{
    beginClipHandleEdit (trackID, clipID);
    clipHandleEdit.emplace (doc, groupClips (trackID, clipID), FolderGroup::joinedClips (doc, { trackID, clipID }, atStart));
    trimmedClips = clipHandleEdit->clipIDs();
}

void ProjectState::editClipHandle (const std::function<void (const FolderGroup::HandleEdit&, ProjectDocument&)>& edit)
{
    if (! clipHandleEdit.has_value())
        return;
    edit (*clipHandleEdit, doc);
    sendChangeMessage();
}

void ProjectState::endClipHandleEdit()
{
    // A cut moved with both its pieces stays without a fade.
    std::set<juce::String> joined;
    if (clipHandleEdit.has_value() && clipHandleEdit->hasNeighbours())
        joined = clipHandleEdit->clipIDs();
    clipHandleEdit.reset();
    trimmedClips.clear();
    endClipEdit (true, {}, joined);
}
} // namespace mydaw
