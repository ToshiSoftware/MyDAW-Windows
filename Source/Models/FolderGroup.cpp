// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "FolderGroup.h"
#include "ClipEditing.h"
#include "ClipLayering.h"
#include "Takes.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <set>

namespace mydaw
{
namespace FolderGroup
{
namespace
{
double endOf (const ClipDocument& c) { return c.startTime + c.duration; }
} // namespace

const TrackDocument* track (const ProjectDocument& doc, const juce::String& id)
{
    for (const auto& t : doc.tracks)
        if (t.id == id)
            return &t;
    return nullptr;
}

TrackDocument* track (ProjectDocument& doc, const juce::String& id)
{
    return const_cast<TrackDocument*> (track (std::as_const (doc), id));
}

const ClipDocument* clip (const ProjectDocument& doc, const ClipRef& ref)
{
    if (const auto* t = track (doc, ref.trackID))
        for (const auto& c : t->clips)
            if (c.id == ref.clipID)
                return &c;
    return nullptr;
}

ClipDocument* clip (ProjectDocument& doc, const ClipRef& ref)
{
    return const_cast<ClipDocument*> (clip (std::as_const (doc), ref));
}

std::vector<juce::String> audioTracks (const ProjectDocument& doc, const juce::String& folderID)
{
    std::vector<juce::String> ids;
    for (const auto& t : doc.tracks)
        if (t.kind == "audio" && t.folderID == folderID)
            ids.push_back (t.id);
    return ids;
}

const TrackFolderDocument* folderOf (const ProjectDocument& doc, const TrackDocument& t)
{
    if (! Takes::holdsAudioClips (t) || ! t.folderID.has_value())
        return nullptr;
    for (const auto& f : doc.folders)
        if (f.id == *t.folderID)
            return f.isGroup ? &f : nullptr;
    return nullptr;
}

std::vector<int> takeNumbers (const ProjectDocument& doc, const juce::String& trackID)
{
    std::vector<int> numbers;
    for (const auto index : Takes::indicesOf (doc, trackID))
        numbers.push_back (Takes::number (doc.tracks[index]));
    return numbers;
}

std::vector<int> groupTakeNumbers (const ProjectDocument& doc, const juce::String& folderID)
{
    const auto ids = audioTracks (doc, folderID);
    return ids.empty() ? std::vector<int>() : takeNumbers (doc, ids.front());
}

std::vector<juce::String> tracksWithTakes (const ProjectDocument& doc, const juce::String& folderID)
{
    auto ids = audioTracks (doc, folderID);
    ids.erase (std::remove_if (ids.begin(), ids.end(), [&] (const juce::String& id) { return ! Takes::hasTakes (doc, id); }), ids.end());
    return ids;
}

const TrackDocument* take (const ProjectDocument& doc, const juce::String& trackID, int number)
{
    for (const auto index : Takes::indicesOf (doc, trackID))
        if (Takes::number (doc.tracks[index]) == number)
            return &doc.tracks[index];
    return nullptr;
}

std::vector<juce::String> lanes (const ProjectDocument& doc, const juce::String& trackID)
{
    const auto* t = track (doc, trackID);
    const auto* folder = t != nullptr ? folderOf (doc, *t) : nullptr;
    if (folder == nullptr)
        return { trackID };
    if (! Takes::isTake (*t))
        return audioTracks (doc, folder->id);
    std::vector<juce::String> ids;
    for (const auto& other : doc.tracks)
        if (Takes::isTake (other) && other.folderID == folder->id && Takes::number (other) == Takes::number (*t))
            ids.push_back (other.id);
    return ids;
}

std::vector<ClipRef> clips (const ProjectDocument& doc, const ClipRef& ref)
{
    std::vector<ClipRef> result { ref };
    const auto* c = clip (doc, ref);
    const auto rows = lanes (doc, ref.trackID);
    if (c == nullptr || rows.size() < 2)
        return result;
    auto atSamePlace = [&] (const juce::String& laneID)
    {
        std::vector<juce::String> ids;
        for (const auto& other : track (doc, laneID)->clips)
            if (std::abs (other.startTime - c->startTime) <= clipTolerance && std::abs (endOf (other) - endOf (*c)) <= clipTolerance)
                ids.push_back (other.id);
        return ids;
    };
    const auto own = atSamePlace (ref.trackID);
    const auto rank = (size_t) (std::find (own.begin(), own.end(), ref.clipID) - own.begin());
    for (const auto& laneID : rows)
        if (laneID != ref.trackID)
            if (const auto ids = atSamePlace (laneID); rank < ids.size())
                result.push_back ({ laneID, ids[rank] });
    return result;
}

std::vector<std::vector<ClipRef>> clipSets (const ProjectDocument& doc, const std::vector<ClipRef>& targets)
{
    std::set<juce::String> done;
    std::vector<std::vector<ClipRef>> sets;
    for (const auto& target : targets)
    {
        if (done.count (target.clipID) > 0)
            continue;
        sets.push_back (clips (doc, target));
        for (const auto& member : sets.back())
            done.insert (member.clipID);
    }
    return sets;
}

bool areAligned (const std::vector<std::vector<ClipDocument>>& laneClips)
{
    std::vector<std::vector<Range>> layouts;
    for (const auto& lane : laneClips)
    {
        if (lane.empty())
            continue;
        std::vector<Range> layout;
        for (const auto& c : lane)
            layout.push_back ({ c.startTime, endOf (c) });
        std::sort (layout.begin(), layout.end());
        layouts.push_back (std::move (layout));
    }
    return std::all_of (layouts.begin(), layouts.end(), [&] (const std::vector<Range>& layout)
    {
        const auto& first = layouts.front();
        return layout.size() == first.size()
            && std::equal (layout.begin(), layout.end(), first.begin(), [] (const Range& a, const Range& b)
                           { return std::abs (a.first - b.first) <= clipTolerance && std::abs (a.second - b.second) <= clipTolerance; });
    });
}

std::vector<Range> overlappingSpans (std::vector<ClipDocument> clipList)
{
    std::sort (clipList.begin(), clipList.end(), [] (const ClipDocument& a, const ClipDocument& b) { return a.startTime < b.startTime; });
    std::vector<Range> spans;
    for (const auto& c : clipList)
    {
        if (! spans.empty() && c.startTime < spans.back().second - clipTolerance)
            spans.back().second = std::max (spans.back().second, endOf (c));
        else
            spans.push_back ({ c.startTime, endOf (c) });
    }
    return spans;
}

void matchRecordedClips (ProjectDocument& doc, const std::map<juce::String, ClipRef>& recorded)
{
    for (const auto& folder : doc.folders)
    {
        if (! folder.isGroup)
            continue;
        std::vector<ClipDocument*> clipList;
        for (const auto& id : audioTracks (doc, folder.id))
            if (const auto it = recorded.find (id); it != recorded.end())
                if (auto* c = clip (doc, it->second))
                    clipList.push_back (c);
        if (clipList.empty())
            continue;
        double start = clipList.front()->startTime, earliest = start, end = endOf (*clipList.front()), latest = end;
        for (const auto* c : clipList)
        {
            start = std::max (start, c->startTime);
            earliest = std::min (earliest, c->startTime);
            end = std::min (end, endOf (*c));
            latest = std::max (latest, endOf (*c));
        }
        if (! (start - earliest + latest - end > 0.0) || start - earliest >= recordedClipTolerance || latest - end >= recordedClipTolerance
            || end - start < ClipEdit::minimumDuration)
            continue;
        for (auto* c : clipList)
            ClipEdit::setTrim (*c, start, c->sourceStartTime + start - c->startTime, end - start);
    }
}

void validate (ProjectDocument& doc)
{
    for (auto& folder : doc.folders)
    {
        if (! folder.isGroup)
            continue;
        const auto numbers = groupTakeNumbers (doc, folder.id);
        for (const auto& id : audioTracks (doc, folder.id))
            if (takeNumbers (doc, id) != numbers)
                folder.isGroup = false;
    }
}

void normalizeGains (const std::vector<ClipDocument*>& clipList, const std::vector<double>& peaks)
{
    const bool areAllSilenced = std::all_of (clipList.begin(), clipList.end(), [] (const ClipDocument* c) { return ClipEdit::isSilentGain (c->gainDB); });
    struct Member { ClipDocument* clip; double gainDB; };
    std::vector<Member> members;
    double change = std::numeric_limits<double>::infinity(), highest = -change;
    for (size_t i = 0; i < clipList.size(); ++i)
    {
        const bool silent = ClipEdit::isSilentGain (clipList[i]->gainDB);
        if (silent && ! areAllSilenced)
            continue;
        const double gain = silent ? 0.0 : clipList[i]->gainDB;
        members.push_back ({ clipList[i], gain });
        highest = std::max (highest, gain);
        if (peaks[i] > 0.0)
            change = std::min (change, -20.0 * std::log10 (peaks[i]) - gain);
    }
    if (! std::isfinite (change))
        return;   // nothing to hear in any of them
    // The highest gain stops them all, or the balance would change.
    change = std::min (change, ClipDocument::maximumGainDB - highest);
    for (const auto& m : members)
        ClipEdit::setGainDB (*m.clip, m.gainDB + change);
}

std::optional<ClipboardPlace> place (const ProjectDocument& doc, const TrackDocument& t)
{
    const auto* folder = folderOf (doc, t);
    if (folder == nullptr)
        return std::nullopt;
    if (Takes::isTake (t))
        return ClipboardPlace { folder->id, t.parentTrackID.value_or (t.id), Takes::number (t) };
    return ClipboardPlace { folder->id, t.id, std::nullopt };
}

bool isPasteBlocked (const ProjectDocument& doc, const std::optional<ClipboardPlace>& copied, const TrackDocument& base)
{
    if (! copied.has_value()
        || std::none_of (doc.folders.begin(), doc.folders.end(), [&] (const TrackFolderDocument& f) { return f.id == copied->folderID && f.isGroup; }))
        return false;
    const auto* folder = folderOf (doc, base);
    return folder == nullptr || folder->id != copied->folderID;
}

std::map<size_t, juce::String> pasteLanes (const ProjectDocument& doc, const std::vector<std::optional<ClipboardPlace>>& places,
                                           const TrackDocument& base)
{
    const auto* folder = folderOf (doc, base);
    if (folder == nullptr)
        return {};
    const auto groupTracks = audioTracks (doc, folder->id);
    std::vector<std::optional<int>> rows { std::nullopt };
    for (const int number : groupTakeNumbers (doc, folder->id))
        rows.push_back (number);
    auto row = [&] (const std::optional<int>& takeNumber)
    {
        const auto it = std::find (rows.begin(), rows.end(), takeNumber);
        return it == rows.end() ? 0 : (int) (it - rows.begin());
    };
    std::optional<int> topRow;
    for (const auto& p : places)
        if (p.has_value() && p->folderID == folder->id)
            topRow = std::min (topRow.value_or (std::numeric_limits<int>::max()), row (p->takeNumber));
    if (! topRow.has_value())
        return {};
    const int baseRow = row (Takes::isTake (base) ? std::optional<int> (Takes::number (base)) : std::nullopt);
    std::map<size_t, juce::String> result;
    for (size_t i = 0; i < places.size(); ++i)
    {
        const auto& p = places[i];
        if (! p.has_value() || p->folderID != folder->id
            || std::find (groupTracks.begin(), groupTracks.end(), p->trackID) == groupTracks.end())
            continue;
        const auto& number = rows[(size_t) std::min ((int) rows.size() - 1, baseRow + row (p->takeNumber) - *topRow)];
        const auto* lane = number.has_value() ? take (doc, p->trackID, *number) : nullptr;
        result[i] = lane != nullptr ? lane->id : p->trackID;
    }
    return result;
}

//==============================================================================
HandleEdit::HandleEdit (const ProjectDocument& doc, const std::vector<ClipRef>& clipRefs, const std::vector<ClipRef>& neighbourRefs)
{
    for (auto [refs, list] : { std::make_pair (&clipRefs, &members), std::make_pair (&neighbourRefs, &neighbours) })
        for (const auto& ref : *refs)
            if (const auto* c = clip (doc, ref))
                list->push_back ({ ref, c->startTime, c->sourceStartTime, c->duration, c->originalDuration, c->gainDB });
}

std::set<juce::String> HandleEdit::clipIDs() const
{
    std::set<juce::String> ids;
    for (const auto* list : { &members, &neighbours })
        for (const auto& m : *list)
            ids.insert (m.ref.clipID);
    return ids;
}

void HandleEdit::setFade (ProjectDocument& doc, bool atStart, double duration) const
{
    for (const auto& m : members)
        if (auto* c = clip (doc, m.ref))
        {
            if (atStart)
                ClipEdit::setFadeIn (*c, duration);
            else
                ClipEdit::setFadeOut (*c, duration);
        }
}

void HandleEdit::setCurve (ProjectDocument& doc, bool atStart, const FadeCurve& curve) const
{
    for (const auto& m : members)
        if (auto* c = clip (doc, m.ref))
            (atStart ? c->fadeInCurve : c->fadeOutCurve) = curve;
}

void HandleEdit::setGain (ProjectDocument& doc, double gainDB) const
{
    if (members.empty())
        return;
    constexpr double floor = ClipEdit::silenceGainDB;
    const auto& dragged = members.front();
    const bool beganSilent = ClipEdit::isSilentGain (dragged.gainDB);
    if (auto* c = clip (doc, dragged.ref))
        ClipEdit::setGainDB (*c, gainDB);
    const double delta = std::max (floor, std::min (ClipDocument::maximumGainDB, gainDB)) - std::max (floor, dragged.gainDB);
    for (size_t i = 1; i < members.size(); ++i)
        if (! ClipEdit::isSilentGain (members[i].gainDB) || beganSilent)
            if (auto* c = clip (doc, members[i].ref))
                ClipEdit::setGainDB (*c, std::max (floor, members[i].gainDB) + delta);
}

std::pair<double, double> HandleEdit::limits (const std::vector<Member>& clips, bool atStart)
{
    double lower = -std::numeric_limits<double>::infinity(), upper = -lower;
    for (const auto& m : clips)
        if (atStart)
        {
            lower = std::max (lower, -m.sourceStart);
            upper = std::min (upper, m.duration - ClipEdit::minimumDuration);
        }
        else
        {
            lower = std::max (lower, ClipEdit::minimumDuration - m.duration);
            // A missing file's length is not known.
            if (m.originalDuration > 0.0)
                upper = std::min (upper, m.originalDuration - m.sourceStart - m.duration);
        }
    return { std::min (0.0, lower), std::max (0.0, upper) };
}

void HandleEdit::moveEdges (ProjectDocument& doc, const std::vector<Member>& clips, bool atStart, double delta)
{
    for (const auto& m : clips)
        if (auto* c = clip (doc, m.ref))
        {
            if (atStart)
                ClipEdit::setTrim (*c, m.start + delta, m.sourceStart + delta, m.duration - delta);
            else
                ClipEdit::setTrim (*c, m.start, m.sourceStart, m.duration + delta);
        }
}

void HandleEdit::trim (ProjectDocument& doc, bool atStart, double wanted) const
{
    const auto own = limits (members, atStart), others = limits (neighbours, ! atStart);
    const double delta = std::min (std::min (own.second, others.second), std::max (std::max (own.first, others.first), wanted));
    moveEdges (doc, members, atStart, delta);
    moveEdges (doc, neighbours, ! atStart, delta);
}

void HandleEdit::trimStart (ProjectDocument& doc, double time) const
{
    if (! members.empty())
        trim (doc, true, time - members.front().start);
}

void HandleEdit::trimEnd (ProjectDocument& doc, double time) const
{
    if (! members.empty())
        trim (doc, false, time - members.front().start - members.front().duration);
}

std::vector<ClipRef> joinedClips (const ProjectDocument& doc, const ClipRef& ref, bool atStart)
{
    const auto* t = track (doc, ref.trackID);
    const auto* dragged = clip (doc, ref);
    if (t == nullptr || dragged == nullptr)
        return {};
    const auto edge = [] (const ClipDocument& c, bool start) { return start ? c.startTime : c.startTime + c.duration; };
    // The uppermost, should there be several.
    const auto found = std::find_if (t->clips.rbegin(), t->clips.rend(), [&] (const ClipDocument& c)
    {
        return c.id != dragged->id && ClipEdit::playsOn (c, *dragged) && c.gainDB == dragged->gainDB
            && std::abs (edge (c, ! atStart) - edge (*dragged, atStart)) < 1e-5;
    });
    if (found == t->clips.rend())
        return {};
    const auto hasFade = [&doc] (const std::vector<ClipRef>& refs, bool start)
    {
        return std::any_of (refs.begin(), refs.end(), [&] (const ClipRef& r)
        {
            const auto* c = clip (doc, r);
            return c != nullptr && (start ? c->fadeInDuration : c->fadeOutDuration) > 0.0;
        });
    };
    auto neighbours = clips (doc, { ref.trackID, found->id });
    if (hasFade (clips (doc, ref), atStart) || hasFade (neighbours, ! atStart))
        return {};
    return neighbours;
}
} // namespace FolderGroup
} // namespace mydaw
