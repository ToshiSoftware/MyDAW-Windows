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

std::vector<Range> commonRanges (const std::vector<Range>& first, const std::vector<Range>& second)
{
    std::vector<Range> result;
    for (size_t i = 0, j = 0; i < first.size() && j < second.size();)
    {
        const double lower = std::max (first[i].first, second[j].first);
        const double upper = std::min (first[i].second, second[j].second);
        if (upper > lower)
            result.push_back ({ lower, upper });
        if (first[i].second < second[j].second)
            ++i;
        else
            ++j;
    }
    return result;
}

std::vector<Range> commonSilences (const std::vector<std::vector<Range>>& found, const std::vector<double>& clipDurations,
                                   double length, double minimumDuration)
{
    if (found.empty())
        return {};
    std::vector<Range> common;
    for (size_t i = 0; i < found.size(); ++i)
    {
        auto silences = found[i];
        for (auto& range : silences)
            if (range.second >= clipDurations[i] - clipTolerance)
                range.second = std::max (range.first, length);
        common = i == 0 ? silences : commonRanges (common, silences);
    }
    common.erase (std::remove_if (common.begin(), common.end(),
                                  [&] (const Range& r) { return r.second - r.first < minimumDuration - 1e-6; }), common.end());
    return common;
}

void addSeamFades (const std::map<juce::String, std::vector<ClipDocument>>& before, ProjectDocument& doc,
                   const std::vector<std::set<juce::String>>& wanted)
{
    static const std::vector<ClipDocument> none;
    struct Found { ClipRef ref; ClipLayering::Seam seam; };
    std::vector<Found> found;
    for (const auto& t : doc.tracks)
    {
        const auto it = before.find (t.id);
        const auto& old = it != before.end() ? it->second : none;
        if (t.clips.size() < 2 || ClipEdit::sameClips (old, t.clips))
            continue;
        for (const auto& seam : ClipLayering::seamsNeedingFade (old, t.clips, wanted))
            found.push_back ({ { t.id, seam.clipID }, seam });
    }
    for (const auto& f : found)
    {
        // Clips that go together in a group fade alike.
        const auto together = clips (doc, f.ref);
        const bool isLinear = std::all_of (found.begin(), found.end(), [&] (const Found& other)
        {
            return other.seam.isContinuous || other.seam.atStart != f.seam.atStart
                || std::find (together.begin(), together.end(), other.ref) == together.end();
        });
        ClipLayering::applySeamFade (*clip (doc, f.ref), f.seam.atStart, isLinear);
    }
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
HandleEdit::HandleEdit (const ProjectDocument& doc, const std::vector<ClipRef>& clipRefs)
{
    for (const auto& ref : clipRefs)
        if (const auto* c = clip (doc, ref))
            members.push_back ({ ref, c->startTime, c->sourceStartTime, c->duration, c->originalDuration, c->gainDB });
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

void HandleEdit::trimStart (ProjectDocument& doc, double time) const
{
    if (members.empty())
        return;
    double lower = -std::numeric_limits<double>::infinity(), upper = -lower;
    for (const auto& m : members)
    {
        lower = std::max (lower, -m.sourceStart);
        upper = std::min (upper, m.duration - ClipEdit::minimumDuration);
    }
    const double delta = std::min (upper, std::max (lower, time - members.front().start));
    for (const auto& m : members)
        if (auto* c = clip (doc, m.ref))
            ClipEdit::setTrim (*c, m.start + delta, m.sourceStart + delta, m.duration - delta);
}

void HandleEdit::trimEnd (ProjectDocument& doc, double time) const
{
    if (members.empty())
        return;
    double lower = -std::numeric_limits<double>::infinity(), upper = -lower;
    for (const auto& m : members)
    {
        // A missing file's length is not known.
        if (m.originalDuration > 0.0)
            upper = std::min (upper, std::max (ClipEdit::minimumDuration, m.originalDuration - m.sourceStart) - m.duration);
        lower = std::max (lower, ClipEdit::minimumDuration - m.duration);
    }
    const double delta = std::max (lower, std::min (upper, time - members.front().start - members.front().duration));
    for (const auto& m : members)
        if (auto* c = clip (doc, m.ref))
            ClipEdit::setTrim (*c, m.start, m.sourceStart, m.duration + delta);
}
} // namespace FolderGroup
} // namespace mydaw
