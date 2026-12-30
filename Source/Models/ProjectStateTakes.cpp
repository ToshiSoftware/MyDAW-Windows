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
    const auto* group = groupFolderOf (trackID);
    auto* window = new juce::AlertWindow (group != nullptr
                                              ? trFormat ("Turn on take mode for the group \xe2\x80\x9c%@\xe2\x80\x9d?", { group->name })
                                              : trFormat ("Turn on take mode for \xe2\x80\x9c%@\xe2\x80\x9d?", { t->name }),
                                          group != nullptr
                                              ? tr ("The clips of every track in the group move to take 01 and the tracks become empty. Take mode cannot be turned off again, and the undo history is cleared.")
                                              : tr ("The track's clips move to take 01 and the track becomes empty. Take mode cannot be turned off again, and the undo history (Ctrl+Z) is cleared."),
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
    // As the other take operations, on every audio track of a group folder.
    for (const auto& id : groupLanes (trackID))
    {
        if (hasTakes (id))
            continue;
        t = track (id);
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
        insertTakes (std::move (takes), id);
    }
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
    const bool isShown = ! t->areTakesShown;
    const auto lanes = groupLanes (trackID);
    for (const auto& id : lanes)
        track (id)->areTakesShown = isShown;
    if (! isShown)
    {
        releaseSelectionOfHiddenTracks();
        if (auto* current = track (doc.selectedTrackId.value_or (juce::String()));
            current != nullptr && Takes::isTake (*current)
            && std::find (lanes.begin(), lanes.end(), current->parentTrackID.value_or (juce::String())) != lanes.end())
            doc.selectedTrackId = current->parentTrackID;
    }
    sendChangeMessage();
}

// R and S --------------------------------------------------------------------------

void ProjectState::toggleTakeRecordArm (const juce::String& takeID)
{
    const auto* take = track (takeID);
    if (isRecordingLocked() || take == nullptr || Takes::parentOf (doc, *take) == nullptr)
        return;
    const bool isArmed = ! take->isRecordArmed;
    for (const auto& id : groupLanes (takeID))
        Takes::setArmed (doc, *track (id)->parentTrackID, isArmed ? id : juce::String());
    syncMixer();
    sendChangeMessage();
}

void ProjectState::toggleTakeSolo (const juce::String& takeID)
{
    const auto* take = track (takeID);
    if (take == nullptr || Takes::parentOf (doc, *take) == nullptr)
        return;
    setTakeSolo (takeID, ! take->isSoloed);
    syncEngine();   // the track's renderer takes the other clips, also while playing
    sendChangeMessage();
}

void ProjectState::setTakeSolo (const juce::String& takeID, bool isSoloed)
{
    for (const auto& id : groupLanes (takeID))
        if (const auto* take = track (id); Takes::parentOf (std::as_const (doc), *take) != nullptr)
            Takes::setSoloed (doc, *take->parentTrackID, isSoloed ? id : juce::String());
}

// Copying to the track ---------------------------------------------------------------

bool ProjectState::canCopyToTrack (const juce::String& takeID) const
{
    const auto* take = const_cast<ProjectState*> (this)->track (takeID);
    if (isEditLocked() || take == nullptr || ! Takes::isTake (*take) || ! timeRange.has_value()
        || timeRange->end - timeRange->start < ClipEdit::minimumDuration)
        return false;
    const auto lanes = groupLanes (takeID);
    return std::set<juce::String> (timeRange->trackIDs.begin(), timeRange->trackIDs.end()) == std::set<juce::String> (lanes.begin(), lanes.end())
        && std::any_of (lanes.begin(), lanes.end(), [&] (const juce::String& id)
                        { return Takes::hasSound (*FolderGroup::track (doc, id), timeRange->start, timeRange->end); });
}

void ProjectState::copySelectedRangeToTrack (const juce::String& takeID)
{
    if (! canCopyToTrack (takeID))
        return;
    std::vector<juce::String> clipIDs;
    const auto result = copyToTrack (takeID, timeRange->start, timeRange->end, clipIDs);
    if (result.failed())
        presentError (tr ("The range could not be copied to the track.") + "\n\n" + result.getErrorMessage());
}

namespace
{
/** Whether the clips are at full level all through the range, so nothing
    below them is heard. */
bool fillRange (std::vector<ClipDocument> clips, double start, double end)
{
    constexpr double tolerance = 0.0001;
    std::stable_sort (clips.begin(), clips.end(), [] (const ClipDocument& a, const ClipDocument& b)
                      { return a.startTime + a.fadeInDuration < b.startTime + b.fadeInDuration; });
    double reached = start;
    for (const auto& c : clips)
    {
        if (c.startTime + c.fadeInDuration > reached + tolerance)
            return false;
        reached = std::max (reached, c.startTime + c.duration - c.fadeOutDuration);
    }
    return reached >= end - tolerance;
}

juce::Result writeSilence (double seconds, double rate, const juce::File& file)
{
    auto stream = std::make_unique<juce::FileOutputStream> (file);
    if (! stream->openedOk())
        return juce::Result::fail (file.getFullPathName());
    juce::WavAudioFormat wav;
    auto* output = stream.get();
    std::unique_ptr<juce::OutputStream> owned (std::move (stream));
    auto writer = wav.createWriterFor (owned, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (16));
    if (writer == nullptr)
        return juce::Result::fail (file.getFullPathName());
    juce::AudioBuffer<float> buffer (1, 65536);
    buffer.clear();
    // One frame more, so rounding never leaves the file too short.
    for (auto left = (juce::int64) std::ceil (seconds * rate) + 1; left > 0;)
    {
        const int count = (int) std::min<juce::int64> (left, buffer.getNumSamples());
        if (! writer->writeFromAudioSampleBuffer (buffer, 0, count))
            return juce::Result::fail (file.getFullPathName());
        left -= count;
    }
    if (! writer->flush() || output->getStatus().failed())
        return juce::Result::fail (file.getFullPathName());
    return juce::Result::ok();
}
} // namespace

juce::Result ProjectState::heardPieces (const TrackDocument& take, double start, double end, std::vector<ClipDocument>& pieces) const
{
    const auto folder = projectOpen ? projectFolder() : juce::File();
    const auto spans = ClipLayering::spans (take.clips);
    for (const auto& c : take.clips)
    {
        const auto segments = ClipLayering::segments (spans, c.id);
        if (c.isMuted || std::none_of (segments.begin(), segments.end(), [&] (const ClipLayering::Segment& s)
                                       { return s.kind != ClipLayering::SegmentKind::hidden && s.start < end && s.end > start; }))
            continue;
        // Playback leaves missing files out; a copy without them would not be
        // what the take holds.
        if (const auto file = resolvePath (c.filePath, folder); ! file.existsAsFile())
            return juce::Result::fail (file.getFullPathName());
        if (auto piece = ClipEdit::piece (c, start, end))
            pieces.push_back (std::move (*piece));
    }
    return juce::Result::ok();
}

juce::Result ProjectState::copyToTrack (const juce::String& takeID, double start, double end, std::vector<juce::String>& clipIDs)
{
    struct Copy { juce::String takeID, parentID; int takeNumber = 0; std::vector<ClipDocument> pieces; };
    std::vector<Copy> copies;
    clipIDs.clear();
    for (const auto& id : groupLanes (takeID))
    {
        const auto* take = track (id);
        const auto* parent = take != nullptr ? Takes::parentOf (std::as_const (doc), *take) : nullptr;
        if (parent == nullptr)
            continue;
        Copy copy { id, parent->id, Takes::number (*take), {} };
        if (const auto result = heardPieces (*take, start, end, copy.pieces); result.failed())
            return result;
        copies.push_back (std::move (copy));
    }
    if (std::none_of (copies.begin(), copies.end(), [&] (const Copy& c) { return c.takeID == takeID; }))
        return juce::Result::fail ("The take has no track.");

    // The same on every track of a group, so that the clips go together.
    const bool needsSilence = std::any_of (copies.begin(), copies.end(), [&] (const Copy& c)
    {
        return c.pieces.empty() || (Takes::hasSound (*track (c.parentID), start, end) && ! fillRange (c.pieces, start, end));
    });
    if (needsSilence)
    {
        const auto recordings = takesFolder();
        if (! recordings.createDirectory())
            return juce::Result::fail (recordings.getFullPathName());
        const auto file = RecordingFileName::nextFile (recordings, "Silence");
        const double deviceRate = audio.currentSampleRate();
        const double rate = deviceRate > 0.0 ? deviceRate : 48000.0;
        if (const auto result = writeSilence (end - start, rate, file); result.failed())
        {
            file.deleteFile();
            return result;
        }
        for (auto& copy : copies)
        {
            // Above silence a fade would now count as a crossfade.
            const auto spans = ClipLayering::spans (copy.pieces);
            for (auto& piece : copy.pieces)
            {
                const auto fadeIn = ClipLayering::resolvedCurve (spans, piece.id, true), fadeOut = ClipLayering::resolvedCurve (spans, piece.id, false);
                if (piece.fadeInDuration > 0.0)
                    piece.fadeInCurve = fadeIn;
                if (piece.fadeOutDuration > 0.0)
                    piece.fadeOutCurve = fadeOut;
            }
            ClipDocument silence;
            silence.id = ClipEdit::newID();
            silence.filePath = relativePath (file, projectOpen ? projectFolder() : juce::File());
            silence.startTime = start;
            silence.duration = end - start;
            silence.originalDuration = (std::ceil ((end - start) * rate) + 1.0) / rate;
            copy.pieces.insert (copy.pieces.begin(), std::move (silence));
        }
    }

    beginClipEdit();
    std::vector<std::set<juce::String>> wantedSeams;
    for (auto& copy : copies)
    {
        std::set<juce::String> ids;
        for (auto& piece : copy.pieces)
        {
            piece.sourceTakeNumber = copy.takeNumber;
            ids.insert (piece.id);
            if (copy.takeID == takeID)
                clipIDs.push_back (piece.id);
            track (copy.parentID)->clips.push_back (std::move (piece));   // on top of the track's other clips
        }
        wantedSeams.push_back (std::move (ids));
    }
    // The take's own hard cuts are copied as they are.
    endClipEdit (true, wantedSeams);
    return juce::Result::ok();
}

juce::Result ProjectState::makeClip (const TrackDocument& source, double start, double end, const juce::String& name, const juce::String& prefix,
                                     ClipDocument& c, juce::File& madeFile)
{
    const auto folder = projectOpen ? projectFolder() : juce::File();

    // Playback leaves missing files out; a copy without them would not be what
    // the take holds.
    const auto spans = ClipLayering::spans (source.clips);
    for (const auto& played : source.clips)
    {
        const auto file = resolvePath (played.filePath, folder);
        if (played.isMuted || file.existsAsFile())
            continue;
        for (const auto& s : ClipLayering::segments (spans, played.id))
            if (s.kind != ClipLayering::SegmentKind::hidden && s.start < end && s.end > start)
                return juce::Result::fail (file.getFullPathName());
    }

    // An unedited part of one clip plays from the same file; anything else
    // (gain, fades, overlaps, gaps) is written to a new file.
    const double deviceRate = audio.currentSampleRate();
    const double rate = deviceRate > 0.0 ? deviceRate : 48000.0;
    const auto plan = TrackPlaybackPlan::make (source, folder);
    juce::File file;
    double sourceStart = 0.0;
    std::optional<ClipTempo> tempo;
    if (const auto* untouched = plan.untouchedClip (start, end, 0.5 / rate))
    {
        file = untouched->file;
        sourceStart = untouched->sourceStartTime + (start - untouched->startTime);
        for (const auto& played : source.clips)
            if (! played.isMuted && juce::exactlyEqual (played.startTime, untouched->startTime) && resolvePath (played.filePath, folder) == file)
                tempo = played.tempo;
    }
    else
    {
        const auto recordings = takesFolder();
        if (! recordings.createDirectory())
            return juce::Result::fail (recordings.getFullPathName());
        file = RecordingFileName::nextFile (recordings, prefix + RecordingFileName::cleanTrackName (name));
        if (const auto result = plan.write (start, end, rate, file); result.failed())
        {
            file.deleteFile();
            return result;
        }
        madeFile = file;
    }

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0.0)
    {
        if (madeFile != juce::File())
            madeFile.deleteFile();
        return juce::Result::fail (file.getFullPathName());
    }
    c = ClipDocument();
    c.id = ClipEdit::newID();
    c.filePath = relativePath (file, folder);
    c.originalDuration = (double) reader->lengthInSamples / reader->sampleRate;
    ClipEdit::setTrim (c, start, sourceStart, end - start);
    c.tempo = tempo;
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
    for (const auto& id : groupLanes (trackID))
    {
        t = track (id);
        t->areTakesShown = true;
        insertTakes ({ Takes::make (*number, *t) }, id);
    }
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
    const auto* group = groupFolderOf (takeID);
    confirmDeletion (group != nullptr ? group->name + " " + track (takeID)->name : Takes::recordingName (doc, *track (takeID)),
                     group != nullptr ? tr ("The take with this number and its clips will be removed from every track in the group. This cannot be undone.")
                                      : tr ("The take and its clips will be removed. This cannot be undone."),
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
    const auto lanes = groupLanes (takeID);
    const std::set<juce::String> deleted (lanes.begin(), lanes.end());
    for (const auto& id : deleted)
    {
        const auto* take = track (id);
        if (! take->parentTrackID.has_value())
            continue;
        if (doc.selectedTrackId == id)
            doc.selectedTrackId = take->parentTrackID;
        if (take->isRecordArmed)
            Takes::setArmed (doc, *take->parentTrackID, {});
        clipSelection.erase (id);
    }
    if (timeRange.has_value() && std::any_of (timeRange->trackIDs.begin(), timeRange->trackIDs.end(), [&] (const juce::String& id) { return deleted.count (id) > 0; }))
        timeRange.reset();
    auto list = rows();
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const Row& r) { return ! r.isFolder && deleted.count (r.id) > 0; }), list.end());
    applyRows (list);
    syncEngine();
    sendChangeMessage();
}
} // namespace mydaw
