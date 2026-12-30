// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "Takes.h"
#include "ClipEditing.h"
#include "ClipLayering.h"

#include <algorithm>

namespace mydaw
{
namespace Takes
{
namespace
{
int indexOfTrack (const ProjectDocument& doc, const juce::String& id)
{
    for (size_t i = 0; i < doc.tracks.size(); ++i)
        if (doc.tracks[i].id == id)
            return (int) i;
    return -1;
}

bool isTakeOf (const TrackDocument& t, const juce::String& trackID)
{
    return isTake (t) && t.parentTrackID.has_value() && *t.parentTrackID == trackID;
}

template <typename Matches>
const TrackDocument* findTake (const ProjectDocument& doc, const juce::String& trackID, Matches matches)
{
    for (const auto& t : doc.tracks)
        if (isTakeOf (t, trackID) && matches (t))
            return &t;
    return nullptr;
}
} // namespace

juce::String name (int number)
{
    return juce::String (number).paddedLeft ('0', 2);
}

std::vector<size_t> indicesOf (const ProjectDocument& doc, const juce::String& trackID)
{
    std::vector<size_t> result;
    for (size_t i = 0; i < doc.tracks.size(); ++i)
        if (isTakeOf (doc.tracks[i], trackID))
            result.push_back (i);
    std::stable_sort (result.begin(), result.end(),
                      [&] (size_t a, size_t b) { return doc.tracks[a].outputBus < doc.tracks[b].outputBus; });
    return result;
}

bool hasTakes (const ProjectDocument& doc, const juce::String& trackID)
{
    return findTake (doc, trackID, [] (const TrackDocument&) { return true; }) != nullptr;
}

const TrackDocument* parentOf (const ProjectDocument& doc, const TrackDocument& take)
{
    if (! isTake (take) || ! take.parentTrackID.has_value())
        return nullptr;
    const int index = indexOfTrack (doc, *take.parentTrackID);
    return index < 0 ? nullptr : &doc.tracks[(size_t) index];
}

TrackDocument* parentOf (ProjectDocument& doc, const TrackDocument& take)
{
    return const_cast<TrackDocument*> (parentOf (std::as_const (doc), take));
}

const TrackDocument* armedTake (const ProjectDocument& doc, const juce::String& trackID)
{
    return findTake (doc, trackID, [] (const TrackDocument& t) { return t.isRecordArmed; });
}

TrackDocument* armedTake (ProjectDocument& doc, const juce::String& trackID)
{
    return const_cast<TrackDocument*> (armedTake (std::as_const (doc), trackID));
}

const TrackDocument* soloedTake (const ProjectDocument& doc, const juce::String& trackID)
{
    return findTake (doc, trackID, [] (const TrackDocument& t) { return t.isSoloed; });
}

const TrackDocument& playedTrack (const ProjectDocument& doc, const TrackDocument& track)
{
    const auto* take = track.kind == "audio" ? soloedTake (doc, track.id) : nullptr;
    return take != nullptr ? *take : track;
}

void setArmed (ProjectDocument& doc, const juce::String& trackID, const juce::String& takeID)
{
    bool any = false;
    for (auto& t : doc.tracks)
        if (isTakeOf (t, trackID))
        {
            t.isRecordArmed = takeID.isNotEmpty() && t.id == takeID;
            any = any || t.isRecordArmed;
        }
    if (const int index = indexOfTrack (doc, trackID); index >= 0)
        doc.tracks[(size_t) index].isRecordArmed = any;
}

void setSoloed (ProjectDocument& doc, const juce::String& trackID, const juce::String& takeID)
{
    for (auto& t : doc.tracks)
        if (isTakeOf (t, trackID))
            t.isSoloed = takeID.isNotEmpty() && t.id == takeID;
}

TrackDocument make (int number, const TrackDocument& track)
{
    TrackDocument take;
    take.id = ClipEdit::newID();
    take.kind = "take";
    take.name = name (number);
    take.channelMode = track.channelMode;
    take.trackHeight = TrackDocument::defaultTakeHeight;
    take.color = track.color;
    take.folderID = track.folderID;
    take.parentTrackID = track.id;
    take.outputBus = number;
    return take;
}

std::optional<int> nextNumber (const std::set<int>& taken)
{
    const int next = (taken.empty() ? 0 : *taken.rbegin()) + 1;
    if (next <= maximumNumber)
        return next;
    for (int candidate = 1; candidate <= maximumNumber; ++candidate)
        if (taken.count (candidate) == 0)
            return candidate;
    return std::nullopt;
}

void followTracks (ProjectDocument& doc)
{
    for (auto& t : doc.tracks)
        if (const auto* parent = parentOf (std::as_const (doc), t))
        {
            t.color = parent->color;
            t.channelMode = parent->channelMode;
            t.folderID = parent->folderID;
        }
}

juce::String recordingName (const ProjectDocument& doc, const TrackDocument& track)
{
    const auto* parent = parentOf (doc, track);
    return parent != nullptr ? parent->name + " " + track.name : track.name;
}

bool hasSound (const TrackDocument& take, double start, double end)
{
    return std::any_of (take.clips.begin(), take.clips.end(), [&] (const ClipDocument& c)
                        { return ! c.isMuted && c.startTime < end && c.startTime + c.duration > start; });
}

std::vector<ClipDocument> heardPieces (const TrackDocument& take, double start, double end)
{
    std::vector<ClipDocument> pieces;
    const auto spans = ClipLayering::spans (take.clips);
    for (const auto& c : take.clips)
    {
        const auto segments = ClipLayering::segments (spans, c.id);
        if (c.isMuted || std::none_of (segments.begin(), segments.end(), [&] (const ClipLayering::Segment& s)
                                       { return s.kind != ClipLayering::SegmentKind::hidden && s.start < end && s.end > start; }))
            continue;
        if (auto piece = ClipEdit::piece (c, start, end))
            pieces.push_back (std::move (*piece));
    }
    return pieces;
}

void updateSourceTake (ClipDocument& clip, const TrackDocument& source, const TrackDocument& destination)
{
    if (isTake (destination))
        clip.sourceTakeNumber.reset();
    else if (isTake (source))
        clip.sourceTakeNumber = number (source);
}

std::map<size_t, int> numbersIn (const std::vector<TrackDocument>& tracks)
{
    auto countsAsTake = [] (const TrackDocument& t)
    { return isTake (t) || (t.kind == "audio" && t.parentTrackID.has_value()); };

    std::set<juce::String> parents;
    for (const auto& t : tracks)
        if (t.kind == "audio" && ! countsAsTake (t))
            parents.insert (t.id);

    std::map<juce::String, std::set<int>> taken;
    std::map<size_t, int> numbers;
    std::vector<size_t> unnumbered;
    for (size_t i = 0; i < tracks.size(); ++i)
    {
        const auto& t = tracks[i];
        if (! countsAsTake (t) || ! t.parentTrackID.has_value() || parents.count (*t.parentTrackID) == 0)
            continue;
        if (t.outputBus >= 1 && t.outputBus <= maximumNumber && taken[*t.parentTrackID].insert ((int) t.outputBus).second)
            numbers[i] = (int) t.outputBus;
        else
            unnumbered.push_back (i);
    }
    // Missing or repeated numbers (an edited file) get free ones.
    for (const auto i : unnumbered)
    {
        auto& used = taken[*tracks[i].parentTrackID];
        if (const auto free = nextNumber (used))
        {
            used.insert (*free);
            numbers[i] = *free;
        }
    }
    return numbers;
}

void prepareLoaded (ProjectDocument& doc)
{
    const auto numbers = numbersIn (doc.tracks);
    for (size_t i = 0; i < doc.tracks.size(); ++i)
    {
        auto& t = doc.tracks[i];
        const auto it = numbers.find (i);
        if (it == numbers.end())
        {
            // A take whose track is gone is an audio track.
            if (isTake (t))
                t.kind = "audio";
            if (t.kind != "instrumentOutput")
            {
                t.parentTrackID.reset();
                t.outputBus = 0;
            }
            continue;
        }
        // A take has no controls of its own, whatever MyDAW 5.1 or earlier did
        // to it as an audio track.
        t.kind = "take";
        t.name = name (it->second);
        t.outputBus = it->second;
        t.isRecordArmed = t.isMuted = t.isSoloed = t.isInputMonitoring = false;
        t.volume = 1.0f;
        t.pan = 0.0f;
        t.plugins.clear();
        t.fxSends.clear();
        t.outputDestinationID.reset();
        t.isVolumeAutomationEnabled = false;
        t.volumeAutomation.clear();
        t.areTakesShown = false;
        t.armedTakeNumber.reset();
    }
    // The saved take's R goes on. A track whose saved take is not there (or was
    // not saved, by MyDAW 5.1 or earlier) is not armed: recording never goes to
    // a track in take mode itself.
    std::set<juce::String> parents;
    for (const auto& [index, number] : numbers)
        parents.insert (*doc.tracks[index].parentTrackID);
    for (const auto& id : parents)
    {
        const auto saved = doc.tracks[(size_t) indexOfTrack (doc, id)].armedTakeNumber;
        juce::String armed;
        for (const auto index : indicesOf (doc, id))
            if (saved.has_value() && doc.tracks[index].outputBus == *saved)
                armed = doc.tracks[index].id;
        setArmed (doc, id, armed);
    }
    for (auto& t : doc.tracks)
        t.armedTakeNumber.reset();   // from here on the take's isRecordArmed says it
    followTracks (doc);
}

ProjectDocument forSaving (const ProjectDocument& doc)
{
    auto copy = doc;
    for (size_t i = 0; i < copy.tracks.size(); ++i)
    {
        auto& t = copy.tracks[i];
        t.armedTakeNumber.reset();
        if (isTake (t))
        {
            t.name = recordingName (doc, doc.tracks[i]);
            t.isMuted = true;
            t.isRecordArmed = t.isSoloed = false;
        }
        else if (t.kind == "audio")
        {
            if (const auto* armed = armedTake (doc, t.id))
                t.armedTakeNumber = number (*armed);
        }
    }
    return copy;
}
} // namespace Takes
} // namespace mydaw
