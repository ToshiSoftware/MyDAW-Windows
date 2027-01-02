// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "AutomaticFades.h"
#include "ClipEditing.h"
#include "ClipLayering.h"
#include "FolderGroup.h"

#include <algorithm>
#include <cmath>

namespace mydaw
{
namespace AutomaticFades
{
namespace
{
using Clips = std::vector<ClipDocument>;
using Lanes = std::map<juce::String, Clips>;
using IDs = std::set<juce::String>;
using Edges = std::set<std::pair<juce::String, bool>>;   // clip ID, at its start

constexpr double tolerance = 1e-6;

double origin (const ClipDocument& c) { return c.startTime - c.sourceStartTime; }
double fadeLength (const ClipDocument& c, bool atStart) { return atStart ? c.fadeInDuration : c.fadeOutDuration; }
double edgeOf (const ClipLayerSpan& s, bool atStart) { return atStart ? s.start : s.end; }

const Clips& lane (const Lanes& lanes, const juce::String& trackID)
{
    static const Clips none;
    const auto it = lanes.find (trackID);
    return it != lanes.end() ? it->second : none;
}

const ClipDocument* find (const Clips& clips, const juce::String& id)
{
    const auto it = std::find_if (clips.begin(), clips.end(), [&] (const ClipDocument& c) { return c.id == id; });
    return it != clips.end() ? &*it : nullptr;
}

/** The lane a clip was on. */
const Clips* laneHolding (const Lanes& lanes, const juce::String& clipID)
{
    for (const auto& [track, clips] : lanes)
        if (find (clips, clipID) != nullptr)
            return &clips;
    return nullptr;
}

/** Gives the edge a fade of the length set for it, as far as there is room. */
bool addFade (ClipDocument& c, bool atStart, const ClipFadeSettings& settings)
{
    const double length = std::min (settings.duration (atStart), c.duration - fadeLength (c, ! atStart));
    if (! (length > 0.0))
        return false;
    if (atStart)
        ClipEdit::setFadeIn (c, length);
    else
        ClipEdit::setFadeOut (c, length);
    return true;
}

/** The clips that play at another place than before the edit. The pieces of a
    split, and a trimmed clip, still play where they did. */
IDs movedClips (const Clips& clips, const juce::String& trackID, const Lanes& before)
{
    IDs moved;
    for (const auto& c : clips)
    {
        const ClipDocument* old = nullptr;
        const juce::String* oldTrack = nullptr;
        bool isPiece = false;
        for (const auto& [track, lane] : before)
            for (const auto& b : lane)
            {
                if (old == nullptr && b.id == c.id)
                {
                    old = &b;
                    oldTrack = &track;
                }
                isPiece = isPiece || (b.filePath == c.filePath && std::abs (origin (b) - origin (c)) < 1e-5);
            }
        if (old != nullptr ? *oldTrack != trackID
                                 || (std::abs (old->startTime - c.startTime) > tolerance && std::abs (origin (*old) - origin (c)) > tolerance)
                           : ! isPiece)
            moved.insert (c.id);
    }
    return moved;
}

/** Nothing sounds next to the edge or across it. */
bool isBare (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, double edge)
{
    return std::none_of (spans.begin(), spans.end(), [&] (const ClipLayerSpan& s)
    {
        return s.id != clipID && ! s.isMuted && s.start <= edge + tolerance && s.end >= edge - tolerance;
    });
}

struct Settler
{
    ProjectDocument& doc;
    const Edit& edit;
    std::vector<TrackDocument*> changed;
    std::map<juce::String, IDs> moved;
    IDs allMoved, deleted;
    Edges added, continuous;

    /** Clip edges that came to lie inside another clip through this edit. */
    void addSeamFades()
    {
        struct Found { FolderGroup::ClipRef ref; ClipLayering::Seam seam; };
        std::vector<Found> found;
        for (const auto* t : changed)
            if (t->clips.size() > 1)
                for (const auto& seam : ClipLayering::seamsNeedingFade (lane (edit.before, t->id), t->clips, edit.wantedSeams, moved[t->id]))
                    if (edit.chosen.count (seam.clipID) == 0)
                        found.push_back ({ { t->id, seam.clipID }, seam });
        for (const auto& f : found)
        {
            if (! addFade (*FolderGroup::clip (doc, f.ref), f.seam.atStart, doc.fadeSettings))
                continue;
            added.insert ({ f.ref.clipID, f.seam.atStart });
            // Clips that go together in a group fade alike.
            const auto together = FolderGroup::clips (doc, f.ref);
            if (std::all_of (found.begin(), found.end(), [&] (const Found& other)
                {
                    return other.seam.isContinuous || other.seam.atStart != f.seam.atStart
                        || std::find (together.begin(), together.end(), other.ref) == together.end();
                }))
                continuous.insert ({ f.ref.clipID, f.seam.atStart });
        }
    }

    /** The other edge of a clip moved onto another one for the first time, where it
        lies over nothing: a piece cut out of a recording and shifted a little would
        break off there. */
    void addFarEdgeFades (TrackDocument& t)
    {
        auto overlapping = [] (const ClipLayerSpan& span, const std::vector<ClipLayerSpan>& spans)
        {
            IDs ids;
            for (const auto& s : spans)
                if (s.id != span.id && ! s.isMuted && s.start < span.end - tolerance && s.end > span.start + tolerance)
                    ids.insert (s.id);
            return ids;
        };
        const auto spans = ClipLayering::spans (t.clips), old = ClipLayering::spans (lane (edit.before, t.id));
        const auto& movedHere = moved[t.id];
        for (size_t i = 0; i < t.clips.size(); ++i)
        {
            auto& c = t.clips[i];
            if (c.isMuted || movedHere.count (c.id) == 0)
                continue;
            IDs known;
            for (const auto& s : old)
                if (s.id == c.id)
                    known = overlapping (s, old);
            const auto now = overlapping (spans[i], spans);
            if (std::includes (known.begin(), known.end(), now.begin(), now.end()))
                continue;
            for (const bool atStart : { true, false })
                // Inside or against another clip: a seam, or the sound goes on.
                if (fadeLength (c, atStart) == 0.0 && isBare (spans, c.id, edgeOf (spans[i], atStart))
                    && addFade (c, atStart, doc.fadeSettings))
                    added.insert ({ c.id, atStart });
        }
    }

    /** Edges with nothing next to them any more, because the clip there was moved
        away or deleted; also the edge of a clip that stayed and was under that one,
        and what is left of a clip after a range was deleted from it. The beginning
        and the end of a recording are no such breaks. */
    void addBaredEdgeFades (TrackDocument& t)
    {
        IDs gone = allMoved;
        gone.insert (deleted.begin(), deleted.end());
        if (gone.empty())
            return;
        const auto spans = ClipLayering::spans (t.clips);
        for (size_t i = 0; i < t.clips.size(); ++i)
        {
            auto& c = t.clips[i];
            const auto& span = spans[i];
            if (c.isMuted || edit.chosen.count (c.id) > 0)
                continue;
            std::vector<ClipLayerSpan> oldLane;
            auto old = span;
            std::optional<ClipLayerSpan> whole;   // the clip this one is a piece of, cut in this edit
            if (const auto* clips = laneHolding (edit.before, c.id))
            {
                oldLane = ClipLayering::spans (*clips);
                old = *std::find_if (oldLane.begin(), oldLane.end(), [&] (const ClipLayerSpan& s) { return s.id == c.id; });
            }
            else
            {
                const auto& clipsBefore = lane (edit.before, t.id);
                oldLane = ClipLayering::spans (clipsBefore);
                for (size_t k = 0; k < clipsBefore.size() && ! whole.has_value(); ++k)
                    if (deleted.count (clipsBefore[k].id) > 0 && clipsBefore[k].filePath == c.filePath
                        && std::abs (origin (clipsBefore[k]) - origin (c)) < 1e-5
                        && oldLane[k].start <= span.start + tolerance && oldLane[k].end >= span.end - tolerance)
                        whole = oldLane[k];
                if (! whole.has_value())
                    continue;
            }
            const bool hasMoved = allMoved.count (c.id) > 0;
            for (const bool atStart : { true, false })
            {
                const bool isCut = atStart ? c.sourceStartTime > 0.001 : c.sourceStartTime + c.duration < c.originalDuration - 0.001;
                if (fadeLength (c, atStart) != 0.0 || ! isCut || ! isBare (spans, c.id, edgeOf (span, atStart)))
                    continue;
                const double oldEdge = edgeOf (old, atStart);
                const bool wasInside = whole.has_value() && whole->start < oldEdge - tolerance && whole->end > oldEdge + tolerance;
                const bool wasJoined = wasInside || std::any_of (oldLane.begin(), oldLane.end(), [&] (const ClipLayerSpan& other)
                {
                    if (other.id == c.id || (whole.has_value() && other.id == whole->id) || other.isMuted
                        || ! (hasMoved || gone.count (other.id) > 0))
                        return false;
                    return std::abs (edgeOf (other, ! atStart) - oldEdge) <= tolerance
                        || (! hasMoved && other.start < oldEdge && other.end > oldEdge);
                });
                if (wasJoined && addFade (c, atStart, doc.fadeSettings))
                    added.insert ({ c.id, atStart });
            }
        }
    }

    /** A place where two pieces of a split meet, and what the edit means for it. */
    struct PitchSeam
    {
        enum class Kind { join, butt, part, unfade };
        FolderGroup::ClipRef first, second;
        Kind kind = Kind::join;
        /** The neighbour of the clip that was changed is the one drawn out or
            back, with the clips that go together with it in a group. */
        bool isFirstNeighbour = false, isFirstUpper = false;
        std::vector<FolderGroup::ClipRef> neighbours;
        double length = 0.0;
        /** The neighbour's edge, without the part drawn out. */
        double place = 0.0;
    };

    static bool goesOn (const ClipDocument& a, const ClipDocument& b)
    {
        return ClipEdit::playsOn (a, b) && a.gainDB == b.gainDB;
    }

    /** Whether a clip's sound also goes on into its neighbour on the other
        tracks of a group: a plug-in edits the clip of one track only. */
    bool goesOnEverywhere (const FolderGroup::ClipRef& changedClip, const std::vector<FolderGroup::ClipRef>& neighbours) const
    {
        for (const auto& ref : FolderGroup::clips (doc, changedClip))
            for (const auto& neighbour : neighbours)
                if (neighbour.trackID == ref.trackID && ! goesOn (*FolderGroup::clip (doc, ref), *FolderGroup::clip (doc, neighbour)))
                    return false;
        return true;
    }

    void findPitchSeams (const TrackDocument& t, std::vector<PitchSeam>& found) const
    {
        const auto& before = lane (edit.before, t.id);
        IDs altered;
        for (const auto& c : t.clips)
            if (const auto* old = find (before, c.id);
                old != nullptr && (old->pitch() != c.pitch() || old->araEdit() != c.araEdit() || old->gainDB != c.gainDB))
                altered.insert (c.id);
        if (altered.empty())
            return;
        for (const auto& second : t.clips)
            for (const auto& first : t.clips)
            {
                const bool isFirstChanged = altered.count (first.id) > 0, isSecondChanged = altered.count (second.id) > 0;
                if (&first == &second || first.isMuted || second.isMuted || ! (isFirstChanged || isSecondChanged))
                    continue;
                if (! (first.startTime < second.startTime && first.startTime + first.duration < second.startTime + second.duration))
                    continue;
                const auto* oldFirst = find (before, first.id);
                const auto* oldSecond = find (before, second.id);
                if (oldFirst == nullptr || oldSecond == nullptr)
                    continue;
                const bool wentOn = goesOn (*oldFirst, *oldSecond), goesOnNow = goesOn (first, second);
                if (wentOn == goesOnNow)
                    continue;
                PitchSeam seam;
                seam.first = { t.id, first.id };
                seam.second = { t.id, second.id };
                seam.isFirstUpper = &first > &second;
                seam.isFirstNeighbour = isFirstChanged != isSecondChanged ? isSecondChanged : ! seam.isFirstUpper;
                const auto& changedClip = seam.isFirstNeighbour ? second : first;
                seam.neighbours = FolderGroup::clips (doc, seam.isFirstNeighbour ? seam.first : seam.second);
                const double firstEnd = first.startTime + first.duration, overlap = firstEnd - second.startTime;
                const double wanted = doc.fadeSettings.duration (! seam.isFirstUpper);
                if (std::abs (overlap) < 1e-6)
                {
                    seam.place = second.startTime;
                    if (goesOnNow)
                    {
                        if (std::abs (first.fadeOutDuration - doc.fadeSettings.duration (false)) >= 1e-6
                            || std::abs (second.fadeInDuration - doc.fadeSettings.duration (true)) >= 1e-6)
                            continue;
                        seam.kind = PitchSeam::Kind::unfade;
                    }
                    else
                    {
                        // Across a changed clip shorter than two fades, half of it each.
                        const double otherFade = fadeLength (changedClip, ! seam.isFirstNeighbour);
                        seam.length = std::min ({ wanted, changedClip.duration / 2.0, changedClip.duration - otherFade });
                        for (const auto& ref : seam.neighbours)
                        {
                            const auto& n = *FolderGroup::clip (doc, ref);
                            if (! seam.isFirstNeighbour)
                                seam.length = std::min (seam.length, n.sourceStartTime);
                            else if (n.originalDuration > 0.0)
                                seam.length = std::min (seam.length, n.originalDuration - n.sourceStartTime - n.duration);
                        }
                        // A fade set by hand stays as it is.
                        if (first.fadeOutDuration != 0.0 || second.fadeInDuration != 0.0 || seam.length < 1e-5)
                            seam.kind = PitchSeam::Kind::butt;
                    }
                }
                else
                {
                    // Only a crossfade as made here, not one laid out by hand.
                    const double upperFade = seam.isFirstUpper ? first.fadeOutDuration : second.fadeInDuration;
                    const double lowerFade = seam.isFirstUpper ? second.fadeInDuration : first.fadeOutDuration;
                    if (! goesOnNow && overlap > 0.0 && upperFade == 0.0 && lowerFade == 0.0)
                    {
                        // Drawn out already, with its group: only the fade is missing.
                        seam.neighbours.clear();
                        seam.length = std::min (overlap, wanted);
                        found.push_back (std::move (seam));
                        continue;
                    }
                    if (! goesOnNow || overlap < 0.0 || std::abs (overlap - upperFade) >= 1e-6 || lowerFade != 0.0 || overlap > wanted + 1e-6)
                        continue;
                    seam.kind = PitchSeam::Kind::part;
                    seam.length = overlap;
                    seam.place = seam.isFirstNeighbour ? second.startTime : firstEnd;
                    if (! goesOnEverywhere (seam.isFirstNeighbour ? seam.second : seam.first, seam.neighbours))
                        seam.neighbours.clear();   // still crossed on another track
                }
                found.push_back (std::move (seam));
            }
    }

    /** Where two pieces of a split meet, the sound goes on. Once the pitch or
        the gain of one is changed it no longer does. The other piece is then drawn out under or
        over the changed one by the length of a fade, and the upper one of the two
        gets that fade: a crossfade. (Fades on both sides of the seam would leave
        a gap.) When the sound goes on again, all that is taken back, or the
        level would change there for nothing. Where only the gain differs the two
        play the same sound: a linear crossfade, as equal power would add a bump. */
    void settlePitchSeams()
    {
        // All are found first: the clips of a group are drawn out together, once.
        std::vector<PitchSeam> seams;
        for (const auto* t : changed)
            findPitchSeams (*t, seams);
        const auto setNeighbours = [this] (const PitchSeam& seam, double edge)
        {
            for (const auto& ref : seam.neighbours)
            {
                auto& n = *FolderGroup::clip (doc, ref);
                const double end = n.startTime + n.duration;
                if (seam.isFirstNeighbour)
                    ClipEdit::setTrim (n, n.startTime, n.sourceStartTime, edge - n.startTime);
                else
                    ClipEdit::setTrim (n, edge, n.sourceStartTime + (edge - n.startTime), end - edge);
            }
        };
        for (const auto& seam : seams)
        {
            auto& first = *FolderGroup::clip (doc, seam.first);
            auto& second = *FolderGroup::clip (doc, seam.second);
            auto& upper = seam.isFirstUpper ? first : second;
            const bool atStart = ! seam.isFirstUpper;
            switch (seam.kind)
            {
                case PitchSeam::Kind::join:
                    setNeighbours (seam, seam.place + (seam.isFirstNeighbour ? seam.length : -seam.length));
                    if (atStart)
                        ClipEdit::setFadeIn (upper, seam.length);
                    else
                        ClipEdit::setFadeOut (upper, seam.length);
                    added.insert ({ upper.id, atStart });
                    if (ClipEdit::playsOn (first, second))
                        continuous.insert ({ upper.id, atStart });
                    break;
                case PitchSeam::Kind::butt:
                    if (first.fadeOutDuration == 0.0 && addFade (first, false, doc.fadeSettings))
                        added.insert ({ first.id, false });
                    if (second.fadeInDuration == 0.0 && addFade (second, true, doc.fadeSettings))
                        added.insert ({ second.id, true });
                    break;
                case PitchSeam::Kind::part:
                    setNeighbours (seam, seam.place);
                    takeFadeAway (upper, atStart);
                    break;
                case PitchSeam::Kind::unfade:
                    takeFadeAway (first, false);
                    takeFadeAway (second, true);
                    break;
            }
        }
    }

    static void takeFadeAway (ClipDocument& c, bool atStart)
    {
        if (atStart)
            ClipEdit::setFadeIn (c, 0.0);
        else
            ClipEdit::setFadeOut (c, 0.0);
        (atStart ? c.fadeInCurve : c.fadeOutCurve) = {};
    }

    /** Replaces the .auto shape of fades by a fixed one. A fade that was there keeps
        the shape it had before the edit; one just added gets the shape in the
        settings, or else the one that fits its place. */
    void fixShapes (TrackDocument& t)
    {
        constexpr auto automatic = FadeCurve::Kind::automatic;
        const auto spans = ClipLayering::spans (t.clips);
        for (auto& c : t.clips)
            for (const bool atStart : { true, false })
            {
                auto& shape = atStart ? c.fadeInCurve : c.fadeOutCurve;
                if (! (fadeLength (c, atStart) > 0.0) || shape.kind != automatic)
                    continue;
                const auto* oldLane = laneHolding (edit.before, c.id);
                const auto* old = oldLane != nullptr ? find (*oldLane, c.id) : nullptr;
                const auto& wanted = doc.fadeSettings.curve (atStart);
                if (old != nullptr && fadeLength (*old, atStart) > 0.0 && (atStart ? old->fadeInCurve : old->fadeOutCurve).kind == automatic)
                    shape = ClipLayering::resolvedCurve (ClipLayering::spans (*oldLane), c.id, atStart);
                else if (added.count ({ c.id, atStart }) > 0 && wanted.kind != automatic)
                    shape = wanted;
                else if (continuous.count ({ c.id, atStart }) > 0)
                    shape = Fade::linear();
                else
                    shape = ClipLayering::resolvedCurve (spans, c.id, atStart);
            }
    }
};
} // namespace

void settle (ProjectDocument& doc, const Edit& edit)
{
    Settler s { doc, edit, {}, {}, {}, {}, {}, {} };
    for (auto& t : doc.tracks)
        if (! ClipEdit::sameClips (lane (edit.before, t.id), t.clips))
            s.changed.push_back (&t);
    if (s.changed.empty())
        return;
    if (! edit.isTempoChange)
    {
        for (const auto& [track, clips] : edit.before)
            for (const auto& c : clips)
                s.deleted.insert (c.id);
        for (const auto& t : doc.tracks)
            for (const auto& c : t.clips)
                s.deleted.erase (c.id);
        for (const auto* t : s.changed)
        {
            s.moved[t->id] = movedClips (t->clips, t->id, edit.before);
            s.allMoved.insert (s.moved[t->id].begin(), s.moved[t->id].end());
        }
    }
    s.addSeamFades();
    for (auto* t : s.changed)
    {
        s.addFarEdgeFades (*t);
        s.addBaredEdgeFades (*t);
    }
    s.settlePitchSeams();
    for (auto* t : s.changed)
        s.fixShapes (*t);
}
} // namespace AutomaticFades
} // namespace mydaw
