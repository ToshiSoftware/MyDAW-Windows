// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Takes of an audio track (the pure part of ProjectState+Takes.swift; the
// operations are in ProjectStateTakes.cpp).
//
// A take is a track of kind "take" whose parentTrackID is its audio track. It
// holds clips and nothing else: channel mode, colour, fader, plug-ins and the
// rest are its track's, and the engine never sees it as a channel. Its row
// follows the track's directly, in number order, and it is in doc.tracks, so
// undo, saving and the clean-up of unused recordings cover its clips.
//
// In memory a take is named "01"; isRecordArmed marks the take whose R is on
// (its track's own is on along with it) and isSoloed the take that plays
// instead of its track. The file says it differently: see forSaving().

#pragma once

#include "ProjectDocument.h"

#include <map>
#include <optional>
#include <set>
#include <vector>

namespace mydaw
{
namespace Takes
{
    /** Take numbers run from 1 to this. */
    constexpr int maximumNumber = 99;
    /** Takes a track gets when its take mode is turned on. */
    constexpr int initialCount = 2;

    inline bool isTake (const TrackDocument& t) { return t.kind == "take"; }
    /** Whether the track's lane takes audio clips. */
    inline bool holdsAudioClips (const TrackDocument& t) { return t.kind == "audio" || t.kind == "take"; }
    /** Kept in outputBus, which MyDAW 5.1 and earlier save back as it was, so a
        take is still one after a visit there. */
    inline int number (const TrackDocument& take) { return (int) take.outputBus; }
    /** "01" ... "99". */
    juce::String name (int number);

    /** The track's takes in number order (indices into doc.tracks). */
    std::vector<size_t> indicesOf (const ProjectDocument& doc, const juce::String& trackID);
    /** Whether the track is in take mode. */
    bool hasTakes (const ProjectDocument& doc, const juce::String& trackID);
    /** The track a take belongs to; nullptr for any other track. */
    const TrackDocument* parentOf (const ProjectDocument& doc, const TrackDocument& take);
    TrackDocument* parentOf (ProjectDocument& doc, const TrackDocument& take);
    /** The take whose R / S is on, or nullptr. */
    const TrackDocument* armedTake (const ProjectDocument& doc, const juce::String& trackID);
    TrackDocument* armedTake (ProjectDocument& doc, const juce::String& trackID);
    const TrackDocument* soloedTake (const ProjectDocument& doc, const juce::String& trackID);
    /** Whose clips the track plays: its soloed take's, or its own. */
    const TrackDocument& playedTrack (const ProjectDocument& doc, const TrackDocument& track);

    /** Turns on R of takeID alone among the track's takes (empty: of none); the
        track's own R goes with it. */
    void setArmed (ProjectDocument& doc, const juce::String& trackID, const juce::String& takeID);
    /** Turns on S of takeID alone among the track's takes (empty: of none).
        The track's own S has nothing to do with it. */
    void setSoloed (ProjectDocument& doc, const juce::String& trackID, const juce::String& takeID);

    /** An empty take of track. */
    TrackDocument make (int number, const TrackDocument& track);
    /** The number of the next take: after the highest one, or once 99 is taken
        the lowest free one; nullopt when all are taken. */
    std::optional<int> nextNumber (const std::set<int>& taken);
    /** A take's colour, channel mode and folder are its track's. */
    void followTracks (ProjectDocument& doc);

    /** The name for files made from a track's clips: "Vocal", or for a take "Vocal 01". */
    juce::String recordingName (const ProjectDocument& doc, const TrackDocument& track);
    /** Whether the range has an unmuted clip. */
    bool hasSound (const TrackDocument& take, double start, double end);
    /** Copies of the clips heard in the range, cut to it, in layer order. Where
        the range has no clip there is nothing: silence is not a clip. */
    std::vector<ClipDocument> heardPieces (const TrackDocument& take, double start, double end);
    /** A clip that moves from source to destination shows the take it came from
        while it is on a track. */
    void updateSourceTake (ClipDocument& clip, const TrackDocument& source, const TrackDocument& destination);

    /** Which of a file's tracks are takes, by index, with their numbers.

        MyDAW 5.1 and earlier read a take as an audio track and save it as one,
        but keep its parentTrackID and its number (outputBus), which no other
        audio track has. So an audio track with a parent is a take again. One
        whose track is gone stays an audio track (not in the result). */
    std::map<size_t, int> numbersIn (const std::vector<TrackDocument>& tracks);
    /** A document as read from a file made the in-memory form. */
    void prepareLoaded (ProjectDocument& doc);
    /** The document as it goes into the file: MyDAW 5.1 and earlier show a take
        as an audio track, so it is named after its track and muted. Its R is
        saved with its track, its S not at all. */
    ProjectDocument forSaving (const ProjectDocument& doc);
}
} // namespace mydaw
