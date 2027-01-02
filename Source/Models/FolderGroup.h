// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Group folders (the pure part of ProjectState+FolderGroup.swift; the
// operations are in ProjectStateFolderGroup.cpp).
//
// A group folder's audio tracks (the microphones of a drum kit, say) are
// edited, recorded and comped as one. They always have the same set of takes,
// so a take has a counterpart with its number on each of them. Clips carry no
// mark: counterparts are found by their place. Instrument tracks may be in the
// folder but are not part of the group.

#pragma once

#include "ProjectDocument.h"

#include <map>
#include <optional>
#include <set>
#include <vector>

namespace mydaw
{
namespace FolderGroup
{
    /** Clips whose edges are at most this far apart (seconds) go together. */
    constexpr double clipTolerance = 0.001;
    /** How far clips recorded together may differ (seconds) and still be cut to the same length. */
    constexpr double recordedClipTolerance = 0.5;

    /** A clip and the track or take it is on. */
    struct ClipRef
    {
        juce::String trackID, clipID;
        bool operator== (const ClipRef& other) const { return trackID == other.trackID && clipID == other.clipID; }
    };
    using Range = std::pair<double, double>;

    TrackDocument* track (ProjectDocument& doc, const juce::String& id);
    const TrackDocument* track (const ProjectDocument& doc, const juce::String& id);
    ClipDocument* clip (ProjectDocument& doc, const ClipRef& ref);
    const ClipDocument* clip (const ProjectDocument& doc, const ClipRef& ref);

    /** The audio tracks of a folder, without their takes, in row order. */
    std::vector<juce::String> audioTracks (const ProjectDocument& doc, const juce::String& folderID);
    /** The group folder an audio track or a take is in, or nullptr. */
    const TrackFolderDocument* folderOf (const ProjectDocument& doc, const TrackDocument& track);
    /** The numbers of a track's takes. */
    std::vector<int> takeNumbers (const ProjectDocument& doc, const juce::String& trackID);
    /** The take numbers every audio track of the group has. */
    std::vector<int> groupTakeNumbers (const ProjectDocument& doc, const juce::String& folderID);
    /** The tracks that keep the folder from becoming a group. */
    std::vector<juce::String> tracksWithTakes (const ProjectDocument& doc, const juce::String& folderID);
    /** A track's take with this number, or nullptr. */
    const TrackDocument* take (const ProjectDocument& doc, const juce::String& trackID, int number);

    /** The rows operated together with the track: the same row (the track
        itself, or the take with the same number) of every audio track in its
        group, in row order. Only the track itself outside a group. */
    std::vector<juce::String> lanes (const ProjectDocument& doc, const juce::String& trackID);

    /** The clips edited together with a clip, itself first: those at the same
        place on the group's other rows. Of several at one place, the ones
        equally high in the layer order. */
    std::vector<ClipRef> clips (const ProjectDocument& doc, const ClipRef& ref);
    /** targets in sets of clips that go together (sets of one outside a group). */
    std::vector<std::vector<ClipRef>> clipSets (const ProjectDocument& doc, const std::vector<ClipRef>& targets);

    /** Whether the clips of the lanes that have any lie at the same places. */
    bool areAligned (const std::vector<std::vector<ClipDocument>>& lanes);
    /** The stretches of time covered by clips that overlap one another. Clips
        that only touch (after a split) are in separate ones. */
    std::vector<Range> overlappingSpans (std::vector<ClipDocument> clips);

    /** Clips recorded together on a group's tracks (track ID -> clip) end
        together even if their files differ by a few samples: all are cut to what
        they share. One that differs by more (its file could not be written) is left. */
    void matchRecordedClips (ProjectDocument& doc, const std::map<juce::String, ClipRef>& recorded);

    /** A group whose tracks do not have the same takes (an edited file) becomes
        an ordinary folder. */
    void validate (ProjectDocument& doc);

    /** Gains that bring the clips to full scale together: all change by the same
        number of dB, the loudest reaching 0 dBFS. One at -inf stays there,
        unless they all are: then they count as 0 dB, as a clip alone does. */
    void normalizeGains (const std::vector<ClipDocument*>& clips, const std::vector<double>& peaks);

    /** Where a copied clip was in a group folder. */
    struct ClipboardPlace
    {
        juce::String folderID;
        /** The audio track (for a clip in a take, the take's). */
        juce::String trackID;
        /** nullopt: on the track itself. */
        std::optional<int> takeNumber;
    };
    std::optional<ClipboardPlace> place (const ProjectDocument& doc, const TrackDocument& track);
    /** Whether a copied clip belongs to a group (still on) other than the one
        base is in: clips of a group are pasted inside it only. */
    bool isPasteBlocked (const ProjectDocument& doc, const std::optional<ClipboardPlace>& place, const TrackDocument& base);
    /** Where the clips copied from a group land when pasted on a row of the same
        group, by their index on the clipboard: on their own tracks, from that row
        down (the track itself, then its takes). Clips not listed go where they
        would outside a group. */
    std::map<size_t, juce::String> pasteLanes (const ProjectDocument& doc, const std::vector<std::optional<ClipboardPlace>>& places,
                                               const TrackDocument& base);

    /** A drag of one of a clip's handles, applied to every clip that goes with
        it. Each step starts from the values at the beginning, so clips stopped
        at a limit on the way keep their differences. */
    class HandleEdit
    {
    public:
        /** The dragged clip first. The neighbours are the clips joined to the
            dragged edge (joinedClips): their adjoining edge goes along. */
        HandleEdit (const ProjectDocument& doc, const std::vector<ClipRef>& clips, const std::vector<ClipRef>& neighbours = {});

        void setFade (ProjectDocument& doc, bool atStart, double duration) const;
        void setCurve (ProjectDocument& doc, bool atStart, const FadeCurve& curve) const;
        /** The dragged clip's gain; the others change by the same number of dB.
            One at -inf stays there unless the dragged clip began at -inf too. */
        void setGain (ProjectDocument& doc, double gainDB) const;
        /** Moves the start edges to time: no further than the first sample any of
            the files has, nor closer than the shortest clip to an end. */
        void trimStart (ProjectDocument& doc, double time) const;
        /** Moves the end edges to time: no further than the last sample any of
            the files has, nor closer than the shortest clip to a start. */
        void trimEnd (ProjectDocument& doc, double time) const;

        /** The clips edited, the neighbours included. */
        std::set<juce::String> clipIDs() const;
        bool hasNeighbours() const { return ! neighbours.empty(); }

    private:
        struct Member
        {
            ClipRef ref;
            double start = 0.0, sourceStart = 0.0, duration = 0.0, originalDuration = 0.0, gainDB = 0.0;
        };
        std::vector<Member> members, neighbours;

        /** How far the edges of all the clips can move, always including 0. */
        static std::pair<double, double> limits (const std::vector<Member>& clips, bool atStart);
        static void moveEdges (ProjectDocument& doc, const std::vector<Member>& clips, bool atStart, double delta);
        void trim (ProjectDocument& doc, bool atStart, double delta) const;
    };

    /** The piece of the same recording that goes on where a clip starts or ends
        (a split), with the clips that go with it in a group. None when its gain
        is another, or there is a fade at the cut on any of the tracks. */
    std::vector<ClipRef> joinedClips (const ProjectDocument& doc, const ClipRef& clip, bool atStart);
}
} // namespace mydaw
