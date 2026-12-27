// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Take mode of audio tracks (ProjectState+Takes.swift): turning it on, showing
// and hiding, R and S of a take, copying a range to the track, adding and
// deleting. What a take is, is in Takes.h.

#include "ProjectState.h"
#include "ClipEditing.h"
#include "ClipLayering.h"
#include "Localization.h"
#include "RecordingFileName.h"
#include "Takes.h"
#include "../Audio/AudioDeviceService.h"
#include "../Audio/AudioEngine.h"
#include "../Audio/TrackRenderer.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace mydaw
{
bool ProjectState::hasTakes (const juce::String& trackID) const
{
    return Takes::hasTakes (doc, trackID);
}

bool ProjectState::canChangeTakes() const
{
    // Take rows come and go only while stopped, as tracks are duplicated.
    return ! audioEngine->isPlaying() && ! isRecordingLocked();
}

void ProjectState::insertTakes (std::vector<TrackDocument> takes, const juce::String& trackID)
{
    auto list = rows();
    const auto it = std::find_if (list.begin(), list.end(), [&] (const Row& r) { return ! r.isFolder && r.id == trackID; });
    if (it == list.end())
        return;
    // applyRows puts them in number order and in the track's folder.
    std::vector<Row> inserted;
    for (const auto& take : takes)
        inserted.push_back ({ false, take.id });
    list.insert (it + 1, inserted.begin(), inserted.end());
    for (auto& take : takes)
        doc.tracks.push_back (std::move (take));
    applyRows (list);
}

// Take mode ------------------------------------------------------------------------

void ProjectState::confirmTurnOnTakeMode (const juce::String& trackID)
{
    auto* t = track (trackID);
    if (! canChangeTakes() || t == nullptr || t->kind != "audio" || hasTakes (trackID))
        return;
    auto* window = new juce::AlertWindow (trFormat ("Turn on take mode for \xe2\x80\x9c%@\xe2\x80\x9d?", { t->name }),
                                          tr ("The track's clips move to take 01 and the track becomes empty. Take mode cannot be turned off again, and the undo history (Ctrl+Z) is cleared."),
                                          juce::MessageBoxIconType::QuestionIcon);
    window->addButton (tr ("Turn On"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create (
        [weak = juce::WeakReference<ProjectState> (this), trackID] (int result)
        {
            if (auto* self = weak.get(); self != nullptr && result == 1)
                self->turnOnTakeMode (trackID);
        }), true);
}

void ProjectState::turnOnTakeMode (const juce::String& trackID)
{
    auto* t = track (trackID);
    if (! canChangeTakes() || t == nullptr || t->kind != "audio" || hasTakes (trackID))
        return;
    timeRange.reset();
    clipSelection.clear();
    std::vector<TrackDocument> takes;
    for (int number = 1; number <= Takes::initialCount; ++number)
        takes.push_back (Takes::make (number, *t));
    takes.front().clips = std::move (t->clips);
    for (auto& c : takes.front().clips)
        c.sourceTakeNumber.reset();
    t->clips.clear();
    // Recording goes to a take from now on.
    t->isRecordArmed = false;
    t->areTakesShown = true;
    insertTakes (std::move (takes), trackID);
    doc.selectedTrackId = trackID;
    // Undoing an earlier edit would bring the clips back on the track while
    // the take keeps them.
    resetHistory();
    syncEngine();
    sendChangeMessage();
}

void ProjectState::toggleTakesShown (const juce::String& trackID)
{
    auto* t = track (trackID);
    if (t == nullptr || ! hasTakes (trackID))
        return;
    // Hidden takes keep their clips and R but let go of their selection and S.
    t->areTakesShown = ! t->areTakesShown;
    if (! t->areTakesShown)
    {
        releaseSelectionOfHiddenTracks();
        if (auto* current = track (doc.selectedTrackId.value_or (juce::String()));
            current != nullptr && Takes::isTake (*current) && current->parentTrackID == trackID)
            doc.selectedTrackId = trackID;
    }
    sendChangeMessage();
}

// R and S --------------------------------------------------------------------------

void ProjectState::toggleTakeRecordArm (const juce::String& takeID)
{
    const auto* take = track (takeID);
    if (isRecordingLocked() || take == nullptr || Takes::parentOf (doc, *take) == nullptr)
        return;
    const auto parentID = *take->parentTrackID;
    Takes::setArmed (doc, parentID, take->isRecordArmed ? juce::String() : takeID);
    syncMixer();
    sendChangeMessage();
}

void ProjectState::toggleTakeSolo (const juce::String& takeID)
{
    const auto* take = track (takeID);
    if (take == nullptr || Takes::parentOf (doc, *take) == nullptr)
        return;
    const auto parentID = *take->parentTrackID;
    Takes::setSoloed (doc, parentID, take->isSoloed ? juce::String() : takeID);
    syncEngine();   // the track's renderer takes the other clips, also while playing
    sendChangeMessage();
}

// Copying to the track ---------------------------------------------------------------

bool ProjectState::canCopyToTrack (const juce::String& takeID) const
{
    const auto* take = const_cast<ProjectState*> (this)->track (takeID);
    return ! isEditLocked() && take != nullptr && Takes::isTake (*take)
        && timeRange.has_value() && timeRange->trackIDs.size() == 1 && timeRange->trackIDs.front() == takeID
        && timeRange->end - timeRange->start >= ClipEdit::minimumDuration
        && Takes::hasSound (*take, timeRange->start, timeRange->end);
}

void ProjectState::copySelectedRangeToTrack (const juce::String& takeID)
{
    if (! canCopyToTrack (takeID))
        return;
    juce::String clipID;
    const auto result = copyToTrack (takeID, timeRange->start, timeRange->end, clipID);
    if (result.failed())
        presentError (tr ("The range could not be copied to the track.") + "\n\n" + result.getErrorMessage());
}

juce::Result ProjectState::copyToTrack (const juce::String& takeID, double start, double end, juce::String& clipID)
{
    const auto* take = track (takeID);
    auto* parent = take != nullptr ? Takes::parentOf (doc, *take) : nullptr;
    if (parent == nullptr)
        return juce::Result::fail ("The take has no track.");
    const auto folder = projectOpen ? projectFolder() : juce::File();

    // Playback leaves missing files out; a copy without them would not be what
    // the take holds.
    const auto spans = ClipLayering::spans (take->clips);
    for (const auto& c : take->clips)
    {
        const auto file = resolvePath (c.filePath, folder);
        if (c.isMuted || file.existsAsFile())
            continue;
        for (const auto& s : ClipLayering::segments (spans, c.id))
            if (s.kind != ClipLayering::SegmentKind::hidden && s.start < end && s.end > start)
                return juce::Result::fail (file.getFullPathName());
    }

    // An unedited part of one clip plays from the same file; anything else
    // (gain, fades, overlaps, gaps) is written to a new file.
    const double deviceRate = audio.currentSampleRate();
    const double rate = deviceRate > 0.0 ? deviceRate : 48000.0;
    const auto plan = TrackPlaybackPlan::make (*take, folder);
    juce::File file;
    double sourceStart = 0.0;
    if (const auto* source = plan.untouchedClip (start, end, 0.5 / rate))
    {
        file = source->file;
        sourceStart = source->sourceStartTime + (start - source->startTime);
    }
    else
    {
        const auto recordings = takesFolder();
        if (! recordings.createDirectory())
            return juce::Result::fail (recordings.getFullPathName());
        file = RecordingFileName::nextFile (recordings, "Copy_" + RecordingFileName::cleanTrackName (Takes::recordingName (doc, *take)));
        if (const auto result = plan.write (start, end, rate, file); result.failed())
        {
            file.deleteFile();
            return result;
        }
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0.0)
        return juce::Result::fail (file.getFullPathName());
    ClipDocument c;
    c.id = ClipEdit::newID();
    c.filePath = relativePath (file, folder);
    c.originalDuration = (double) reader->lengthInSamples / reader->sampleRate;
    ClipEdit::setTrim (c, start, sourceStart, end - start);
    c.sourceTakeNumber = Takes::number (*take);
    clipID = c.id;
    beginClipEdit();
    parent->clips.push_back (std::move (c));   // on top of the track's other clips
    endClipEdit();
    return juce::Result::ok();
}

// Adding and deleting ------------------------------------------------------------------

bool ProjectState::canAddTake (const juce::String& trackID) const
{
    const auto count = Takes::indicesOf (doc, trackID).size();
    return canChangeTakes() && count > 0 && count < (size_t) Takes::maximumNumber;
}

void ProjectState::addTake (const juce::String& trackID)
{
    auto* t = track (trackID);
    if (t == nullptr || ! canAddTake (trackID))
        return;
    std::set<int> taken;
    for (const auto index : Takes::indicesOf (doc, trackID))
        taken.insert (Takes::number (doc.tracks[index]));
    const auto number = Takes::nextNumber (taken);
    if (! number.has_value())
        return;
    t->areTakesShown = true;
    insertTakes ({ Takes::make (*number, *t) }, trackID);
    syncEngine();
    sendChangeMessage();
}

bool ProjectState::canDeleteTake (const juce::String& takeID) const
{
    // The last take stays: a track in take mode always has one.
    const auto* take = const_cast<ProjectState*> (this)->track (takeID);
    return canChangeTakes() && take != nullptr && Takes::parentOf (doc, *take) != nullptr
        && Takes::indicesOf (doc, *take->parentTrackID).size() > 1;
}

void ProjectState::confirmDeleteTake (const juce::String& takeID)
{
    if (! canDeleteTake (takeID))
        return;
    confirmDeletion (Takes::recordingName (doc, *track (takeID)),
                     tr ("The take and its clips will be removed. This cannot be undone."),
                     [weak = juce::WeakReference<ProjectState> (this), takeID]
                     {
                         if (auto* self = weak.get())
                             self->deleteTake (takeID);
                     });
}

void ProjectState::deleteTake (const juce::String& takeID)
{
    if (! canDeleteTake (takeID))
        return;
    // The other takes keep their numbers.
    const auto* take = track (takeID);
    const auto parentID = *take->parentTrackID;
    if (take->isRecordArmed)
        Takes::setArmed (doc, parentID, {});
    auto list = rows();
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const Row& r) { return ! r.isFolder && r.id == takeID; }), list.end());
    applyRows (list);
    clipSelection.erase (takeID);
    if (timeRange.has_value() && std::find (timeRange->trackIDs.begin(), timeRange->trackIDs.end(), takeID) != timeRange->trackIDs.end())
        timeRange.reset();
    if (doc.selectedTrackId == takeID)
        doc.selectedTrackId = parentID;
    syncEngine();
    sendChangeMessage();
}
} // namespace mydaw
