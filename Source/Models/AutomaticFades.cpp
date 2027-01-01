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

    /** Where two pieces of a split meet, the sound goes on. Once the pitch of one is
        changed it no longer does: both get a fade there, unless they have one. When
        it goes on again, fades of just that length are taken away, or the level
        would dip for nothing. */
    void settlePitchSeams (TrackDocument& t)
    {
        const auto& before = lane (edit.before, t.id);
        IDs repitched;
        for (const auto& c : t.clips)
            if (const auto* old = find (before, c.id); old != nullptr && old->pitch() != c.pitch())
                repitched.insert (c.id);
        if (repitched.empty())
            return;
        auto goesOn = [] (const ClipDocument& a, const ClipDocument& b)
        {
            return a.filePath == b.filePath && std::abs (origin (a) - origin (b)) < 1e-5;
        };
        const double out = doc.fadeSettings.duration (false), into = doc.fadeSettings.duration (true);
        for (auto& second : t.clips)
            for (auto& first : t.clips)
            {
                if (&first == &second || first.isMuted || second.isMuted
                    || std::abs (first.startTime + first.duration - second.startTime) >= 1e-6
                    || repitched.count (first.id) + repitched.count (second.id) == 0)
                    continue;
                const auto* oldFirst = find (before, first.id);
                const auto* oldSecond = find (before, second.id);
                if (oldFirst == nullptr || oldSecond == nullptr)
                    continue;
                const bool wentOn = goesOn (*oldFirst, *oldSecond), goesOnNow = goesOn (first, second);
                if (wentOn && ! goesOnNow)
                {
                    if (first.fadeOutDuration == 0.0 && addFade (first, false, doc.fadeSettings))
                        added.insert ({ first.id, false });
                    if (second.fadeInDuration == 0.0 && addFade (second, true, doc.fadeSettings))
                        added.insert ({ second.id, true });
                }
                else if (! wentOn && goesOnNow && std::abs (first.fadeOutDuration - out) < 1e-6
                         && std::abs (second.fadeInDuration - into) < 1e-6)
                {
                    ClipEdit::setFadeOut (first, 0.0);
                    first.fadeOutCurve = {};
                    ClipEdit::setFadeIn (second, 0.0);
                    second.fadeInCurve = {};
                }
            }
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
        s.settlePitchSeams (*t);
    }
    for (auto* t : s.changed)
        s.fixShapes (*t);
}
} // namespace AutomaticFades
} // namespace mydaw
