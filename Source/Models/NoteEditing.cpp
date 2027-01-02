// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "NoteEditing.h"
#include "ClipEditing.h"
#include "ClipLayering.h"
#include "MIDITiming.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace mydaw::NoteEditing
{
bool isAudible (const MIDIClipDocument& clip, const MIDINote& note)
{
    return note.startTick >= clip.contentOffsetTicks && note.startTick < clip.contentOffsetTicks + clip.lengthTicks;
}

bool sameNote (const MIDINote& a, const MIDINote& b)
{
    return a.startTick == b.startTick && a.lengthTicks == b.lengthTicks && a.pitch == b.pitch
        && a.velocity == b.velocity && a.channel == b.channel && a.isMuted == b.isMuted;
}

juce::int64 gridTicks (int division, bool triplet)
{
    const juce::int64 straight = MIDITiming::ticksPerBeat * 4 / std::max (1, division);
    return triplet ? straight * 2 / 3 : straight;
}

OverlapFixes overlapFixes (const std::vector<MIDINote>& notes)
{
    OverlapFixes fixes;
    std::map<int, std::vector<size_t>> byKey;
    for (size_t i = 0; i < notes.size(); ++i)
        byKey[notes[i].channel << 7 | notes[i].pitch].push_back (i);
    for (auto& [key, indices] : byKey)
    {
        // Earlier first; of two starting together, the longer first.
        std::sort (indices.begin(), indices.end(), [&] (size_t a, size_t b)
        {
            if (notes[a].startTick != notes[b].startTick)
                return notes[a].startTick < notes[b].startTick;
            if (notes[a].lengthTicks != notes[b].lengthTicks)
                return notes[a].lengthTicks > notes[b].lengthTicks;
            return a < b;
        });
        std::optional<size_t> kept;
        for (auto index : indices)
        {
            if (! kept.has_value())
            {
                kept = index;
                continue;
            }
            const auto previous = *kept;
            if (notes[index].startTick == notes[previous].startTick)
            {
                fixes.removed.insert (index);
                continue;
            }
            const auto it = fixes.lengths.find (previous);
            const auto previousEnd = notes[previous].startTick + (it != fixes.lengths.end() ? it->second : notes[previous].lengthTicks);
            if (previousEnd > notes[index].startTick)
                fixes.lengths[previous] = notes[index].startTick - notes[previous].startTick;
            kept = index;
        }
    }
    return fixes;
}

void quantize (MIDIClipDocument& clip, const std::vector<size_t>& indices, juce::int64 step, const TempoMap& tempoMap,
               bool starts, bool ends, bool keepLength, int strength, int swing)
{
    const double share = juce::jlimit (1, 100, strength) / 100.0;
    auto nearest = [&tempoMap, step, share, swing] (juce::int64 tick)
    {
        return tick + (juce::int64) std::llround ((double) (tempoMap.nearestGridLine (tick, step, swing) - tick) * share);
    };
    for (auto index : indices)
    {
        if (index >= clip.notes.size())
            continue;
        auto& note = clip.notes[index];
        const auto start = timelineTick (clip, note.startTick);
        const auto end = start + note.lengthTicks;
        auto newStart = start;
        auto newEnd = end;
        if (keepLength)
        {
            newStart = nearest (start);
            newEnd = newStart + note.lengthTicks;
        }
        else
        {
            if (starts)
                newStart = nearest (start);
            if (ends)
                newEnd = nearest (end);
            if (newEnd <= newStart)
                newEnd = newStart + step;
        }
        note.startTick += newStart - start;
        note.lengthTicks = newEnd - newStart;
    }
}

void legato (MIDIClipDocument& clip, const std::vector<int>& indices)
{
    std::vector<juce::int64> starts;
    for (const int i : indices)
        starts.push_back (clip.notes[(size_t) i].startTick);
    if (starts.empty())
        return;
    std::sort (starts.begin(), starts.end());
    if (starts.back() - starts.front() < chordSpreadTicks)
    {
        starts.clear();
        for (const auto& note : clip.notes)
            if (isAudible (clip, note) && ! note.isMuted)
                starts.push_back (note.startTick);
        std::sort (starts.begin(), starts.end());
    }
    for (const int i : indices)
    {
        auto& note = clip.notes[(size_t) i];
        const auto next = std::lower_bound (starts.begin(), starts.end(), note.startTick + chordSpreadTicks);
        if (next != starts.end())
            note.lengthTicks = *next - note.startTick;
    }
}

juce::int64 duplicateOffset (juce::int64 first, juce::int64 last, const TempoMap& tempoMap, juce::int64 gridTicks)
{
    const auto meter = tempoMap.meterAtTick (first);
    const auto ticksPerBar = MIDITiming::ticksPerBar (meter), ticksPerBeat = MIDITiming::ticksPerMeterBeat (meter);
    // A played note may start or end a little past its line.
    const juce::int64 slack = 60;
    const auto span = last - first - slack;
    const auto unit = std::max<juce::int64> (1, span > ticksPerBar ? ticksPerBar : span > ticksPerBeat ? ticksPerBeat : gridTicks);
    const auto play = std::min (slack, unit / 4);
    // Counted from where the time signature begins.
    const auto origin = tempoMap.bar (tempoMap.meterChange (first + play).bar).startTick;
    const auto blockStart = (first + play - origin) / unit * unit;
    const auto blockEnd = (last - play - origin + unit - 1) / unit * unit;
    return std::max (unit, blockEnd - blockStart);
}

std::map<int, int> scaledVelocities (const std::map<int, int>& originals, int anchor, int change)
{
    const auto found = originals.find (anchor);
    if (found == originals.end())
        return originals;
    const int start = std::max (1, found->second);
    const double ratio = (double) juce::jlimit (1, 127, found->second + change) / (double) start;
    std::map<int, int> result;
    for (const auto& [index, velocity] : originals)
        result[index] = juce::jlimit (1, 127, (int) std::lround (velocity * ratio));
    return result;
}

std::vector<MIDINote> changedNotes (const std::vector<MIDINote>& before, const std::vector<MIDINote>& after)
{
    std::vector<bool> used (before.size(), false);
    std::vector<MIDINote> result;
    for (const auto& note : after)
    {
        bool found = false;
        for (size_t i = 0; i < before.size(); ++i)
            if (! used[i] && sameNote (before[i], note))
            {
                used[i] = true;
                found = true;
                break;
            }
        if (! found)
            result.push_back (note);
    }
    return result;
}

std::optional<TickRange> partOf (const MIDIClipDocument& clip, TickRange range)
{
    constexpr juce::int64 shortest = 10;
    const auto clipStart = clip.startTick, clipEnd = endTick (clip);
    if (range.first >= clipEnd || range.second <= clipStart)
        return std::nullopt;
    auto start = std::max (range.first, clipStart), end = std::min (range.second, clipEnd);
    if (start - clipStart < shortest)
        start = clipStart;
    if (clipEnd - end < shortest)
        end = clipEnd;
    if (end - start < shortest && ! (start == clipStart && end == clipEnd))
        return std::nullopt;
    return TickRange { start, end };
}

void keepRange (MIDIClipDocument& clip, TickRange range)
{
    clip.contentOffsetTicks += range.first - clip.startTick;
    clip.startTick = range.first;
    clip.lengthTicks = range.second - range.first;
}

namespace
{
MIDIClipDocument pieceOf (const MIDIClipDocument& clip, TickRange range)
{
    auto piece = clip;
    piece.id = ClipEdit::newID();
    keepRange (piece, range);
    return piece;
}
} // namespace

std::vector<MIDIClipDocument> piecesIn (const std::vector<MIDIClipDocument>& clips, TickRange range)
{
    std::vector<MIDIClipDocument> pieces;
    for (const auto& clip : clips)
        if (const auto part = partOf (clip, range))
            pieces.push_back (pieceOf (clip, *part));
    return pieces;
}

void splitAtRange (std::vector<MIDIClipDocument>& clips, TickRange range)
{
    std::vector<MIDIClipDocument> result;
    std::set<juce::String> cut;
    for (auto& clip : clips)
    {
        const auto part = partOf (clip, range);
        const auto clipStart = clip.startTick, clipEnd = endTick (clip);
        if (! part.has_value() || (part->first == clipStart && part->second == clipEnd))
        {
            result.push_back (std::move (clip));
            continue;
        }
        // The first piece keeps the clip's ID.
        auto inside = part->first > clipStart ? pieceOf (clip, *part) : clip;
        keepRange (inside, *part);
        cut.insert (inside.id);
        std::optional<MIDIClipDocument> right;
        if (part->second < clipEnd)
            right = pieceOf (clip, { part->second, clipEnd });
        if (part->first > clipStart)
        {
            keepRange (clip, { clipStart, part->first });
            result.push_back (std::move (clip));
        }
        result.push_back (std::move (inside));
        if (right.has_value())
            result.push_back (std::move (*right));
    }
    clips = std::move (result);
    if (! cut.empty())
        ClipLayering::raiseClips (clips, cut, {});
}

void removeRange (std::vector<MIDIClipDocument>& clips, TickRange range)
{
    std::vector<MIDIClipDocument> result;
    for (auto& clip : clips)
    {
        const auto part = partOf (clip, range);
        const auto clipStart = clip.startTick, clipEnd = endTick (clip);
        if (! part.has_value())
        {
            result.push_back (std::move (clip));
            continue;
        }
        const bool hasLeft = part->first > clipStart, hasRight = part->second < clipEnd;
        // What is left first keeps the clip's ID.
        std::optional<MIDIClipDocument> right;
        if (hasRight)
        {
            right = hasLeft ? pieceOf (clip, { part->second, clipEnd }) : clip;
            keepRange (*right, { part->second, clipEnd });
        }
        if (hasLeft)
        {
            keepRange (clip, { clipStart, part->first });
            result.push_back (std::move (clip));
        }
        if (right.has_value())
            result.push_back (std::move (*right));
    }
    clips = std::move (result);
}

void cropToRange (std::vector<MIDIClipDocument>& clips, TickRange range)
{
    std::vector<MIDIClipDocument> result;
    for (auto& clip : clips)
        if (const auto part = partOf (clip, range))
        {
            keepRange (clip, *part);
            result.push_back (std::move (clip));
        }
    clips = std::move (result);
}

void fitClip (MIDIClipDocument& clip, const std::vector<MIDINote>& notes, const TempoMap& tempoMap)
{
    if (notes.empty())
        return;
    auto first = timelineTick (clip, notes.front().startTick);
    auto last = timelineTick (clip, notes.front().startTick + notes.front().lengthTicks);
    for (const auto& n : notes)
    {
        first = std::min (first, timelineTick (clip, n.startTick));
        last = std::max (last, timelineTick (clip, n.startTick + n.lengthTicks));
    }
    if (first < clip.startTick)
    {
        const auto start = tempoMap.barStart (first);
        const auto delta = clip.startTick - start;
        clip.startTick = start;
        clip.contentOffsetTicks -= delta;
        clip.lengthTicks += delta;
    }
    if (last > endTick (clip))
        clip.lengthTicks = tempoMap.barEnd (last) - clip.startTick;
}

std::optional<int> controlNumber (Lane lane)
{
    const int number = static_cast<int> (lane);
    return number >= 0 ? std::optional<int> (number) : std::nullopt;
}

juce::String controlNumberText (Lane lane)
{
    const auto number = controlNumber (lane);
    return number.has_value() ? "CC " + juce::String (*number).paddedLeft ('0', 3) : juce::String();
}

bool laneIsSwitch (Lane lane)
{
    const auto number = controlNumber (lane);
    return number.has_value() && *number >= 64 && *number <= 69;
}

juce::String laneID (Lane lane)
{
    switch (lane)
    {
        case Lane::velocity:   return "velocity";
        case Lane::pitchBend:  return "pitchBend";
        case Lane::aftertouch: return "aftertouch";
    }
    return "cc" + juce::String (static_cast<int> (lane));
}

const std::vector<Lane>& allLanes()
{
    static const std::vector<Lane> lanes = []
    {
        std::vector<Lane> result { Lane::velocity, Lane::pitchBend, controlLane (1), Lane::aftertouch, controlLane (64) };
        for (const int number : { 2, 4, 5, 6, 7, 8, 10, 11, 12, 13, 33, 34, 36, 37, 38, 39, 40, 42, 43, 44, 45, 65, 66, 67, 68, 69, 84 })
            result.push_back (controlLane (number));
        return result;
    }();
    return lanes;
}

const std::set<Lane>& defaultLanes()
{
    static const std::set<Lane> lanes { Lane::velocity, Lane::pitchBend, controlLane (1), Lane::aftertouch, controlLane (64) };
    return lanes;
}

std::set<Lane> usedLanes (const std::vector<MIDIClipDocument>& clips)
{
    std::set<Lane> lanes;
    for (const auto& clip : clips)
        for (const auto& event : clip.events)
        {
            if (event.tick < clip.contentOffsetTicks || event.tick >= clip.contentOffsetTicks + clip.lengthTicks)
                continue;
            const int kind = event.status & 0xF0;
            if (kind == 0xE0)
                lanes.insert (Lane::pitchBend);
            else if (kind == 0xD0)
                lanes.insert (Lane::aftertouch);
            // 120 and up are channel mode messages, not controls.
            else if (kind == 0xB0 && event.data1 >= 0 && event.data1 < 120)
                lanes.insert (controlLane (event.data1));
        }
    return lanes;
}

std::vector<Lane> laneTabs (const std::set<Lane>& lanes)
{
    std::vector<Lane> result;
    for (const auto lane : allLanes())
        if (lanes.count (lane) > 0)
            result.push_back (lane);
    for (const auto lane : lanes)   // a set: by number
        if (std::find (allLanes().begin(), allLanes().end(), lane) == allLanes().end())
            result.push_back (lane);
    return result;
}

int laneMaximum (Lane lane) { return lane == Lane::pitchBend ? 16383 : 127; }

int laneRestingValue (Lane lane) { return lane == Lane::pitchBend ? 8192 : 0; }

bool laneShows (Lane lane, const MIDIChannelEvent& event)
{
    const int kind = event.status & 0xF0;
    switch (lane)
    {
        case Lane::velocity:   return false;
        case Lane::pitchBend:  return kind == 0xE0;
        case Lane::aftertouch: return kind == 0xD0;
    }
    return kind == 0xB0 && event.data1 == static_cast<int> (lane);
}

int laneValue (Lane lane, const MIDIChannelEvent& event)
{
    switch (lane)
    {
        case Lane::velocity:   return 0;
        case Lane::pitchBend:  return (event.data2 << 7) | event.data1;
        case Lane::aftertouch: return event.data1;
    }
    return event.data2;
}

int convertedLaneValue (int value, Lane from, Lane to)
{
    if (laneMaximum (to) == laneMaximum (from))
        return value;
    if (laneMaximum (to) < laneMaximum (from))
        return value >> 7;
    return value <= 64 ? value << 7 : 8192 + (value - 64) * 8191 / 63;
}

std::optional<MIDIChannelEvent> laneEvent (Lane lane, juce::int64 tick, int value, int channel)
{
    value = juce::jlimit (0, laneMaximum (lane), value);
    channel &= 0x0F;
    MIDIChannelEvent e;
    e.tick = tick;
    switch (lane)
    {
        case Lane::velocity:
            return std::nullopt;
        case Lane::pitchBend:
            e.status = 0xE0 | channel;
            e.data1 = value & 0x7F;
            e.data2 = value >> 7;
            return e;
        case Lane::aftertouch:
            e.status = 0xD0 | channel;
            e.data1 = value;
            e.data2 = 0;
            return e;
    }
    e.status = 0xB0 | channel;
    e.data1 = static_cast<int> (lane);
    e.data2 = value;
    return e;
}

bool sameEvent (const MIDIChannelEvent& a, const MIDIChannelEvent& b)
{
    return a.tick == b.tick && a.status == b.status && a.data1 == b.data1 && a.data2 == b.data2;
}

bool sameEvents (const std::vector<MIDIChannelEvent>& a, const std::vector<MIDIChannelEvent>& b)
{
    return a.size() == b.size() && std::equal (a.begin(), a.end(), b.begin(), sameEvent);
}

namespace
{
LaneEvents laneEventsBetween (Lane lane, const MIDIClipDocument& clip, juce::int64 start, juce::int64 end)
{
    LaneEvents result;
    for (int i = 0; i < (int) clip.events.size(); ++i)
    {
        const auto& e = clip.events[(size_t) i];
        if (e.tick >= start && e.tick < end && laneShows (lane, e))
            result.push_back ({ i, e });
    }
    std::stable_sort (result.begin(), result.end(), [] (const auto& a, const auto& b) { return a.second.tick < b.second.tick; });
    return result;
}
} // namespace

LaneEvents laneEvents (Lane lane, const MIDIClipDocument& clip)
{
    return laneEventsBetween (lane, clip, clip.contentOffsetTicks, clip.contentOffsetTicks + clip.lengthTicks);
}

std::pair<LaneEvents, LaneEvents> hiddenLaneEvents (Lane lane, const MIDIClipDocument& clip)
{
    return { laneEventsBetween (lane, clip, std::numeric_limits<juce::int64>::min(), clip.contentOffsetTicks),
             laneEventsBetween (lane, clip, clip.contentOffsetTicks + clip.lengthTicks, std::numeric_limits<juce::int64>::max()) };
}

std::vector<MIDIChannelEvent> lineInLane (Lane lane, const std::vector<MIDIChannelEvent>& events, int channel,
                                          std::pair<juce::int64, int> from, std::pair<juce::int64, int> to,
                                          juce::int64 step, bool allowsHalfPedal)
{
    const auto low = std::min (from.first, to.first);
    const auto high = std::max (from.first, to.first);
    const bool isOnOff = laneIsSwitch (lane) && ! allowsHalfPedal;
    step = std::max<juce::int64> (1, step);
    std::vector<MIDIChannelEvent> result;
    // The value a switch has where the line comes to.
    std::optional<int> switchValue;
    std::optional<juce::int64> switchTick;
    for (const auto& e : events)
    {
        const bool isInLane = laneShows (lane, e) && eventChannel (e) == channel;
        if (isInLane && e.tick >= low && e.tick <= high)
            continue;
        result.push_back (e);
        if (isInLane && low != high && e.tick < low && (! switchTick.has_value() || e.tick >= *switchTick))
        {
            switchTick = e.tick;
            switchValue = laneValue (lane, e);
        }
    }
    for (auto tick = low;; tick = std::min (high, tick + step))
    {
        const double amount = to.first == from.first ? 1.0 : (double) (tick - from.first) / (double) (to.first - from.first);
        int value = (int) std::lround (from.second + (to.second - from.second) * juce::jlimit (0.0, 1.0, amount));
        bool isChange = true;
        if (isOnOff)
        {
            value = value >= 64 ? 127 : 0;
            isChange = switchValue != value;
            switchValue = value;
        }
        if (isChange)
            if (auto e = laneEvent (lane, tick, value, channel))
                result.push_back (*e);
        if (tick >= high)
            break;
    }
    // Stable, so events at the same tick keep their order.
    std::stable_sort (result.begin(), result.end(), [] (const auto& a, const auto& b) { return a.tick < b.tick; });
    return result;
}

std::set<int> moveLanePoints (MIDIClipDocument& clip, Lane lane, const std::vector<MIDIChannelEvent>& events,
                              const std::set<int>& targets, juce::int64 ticks)
{
    if (targets.empty())
        return {};
    auto tickOf = [&events] (int index) { return events[(size_t) index].tick; };
    auto first = tickOf (*targets.begin()), last = first;
    for (const int i : targets)
    {
        first = std::min (first, tickOf (i));
        last = std::max (last, tickOf (i));
    }
    const auto start = clip.contentOffsetTicks;
    const auto shift = std::max (start - first, std::min (start + clip.lengthTicks - 1 - last, ticks));
    std::set<int> replaced;
    if (shift != 0)
    {
        std::map<int, std::vector<int>> byChannel;
        for (int i = 0; i < (int) events.size(); ++i)
            if (laneShows (lane, events[(size_t) i]) && tickOf (i) >= start && tickOf (i) < start + clip.lengthTicks)
                byChannel[eventChannel (events[(size_t) i])].push_back (i);
        for (auto& [channel, order] : byChannel)
        {
            std::stable_sort (order.begin(), order.end(), [&] (int a, int b) { return tickOf (a) < tickOf (b); });
            for (size_t i = 0; i < order.size();)
            {
                if (targets.count (order[i]) == 0)
                {
                    ++i;
                    continue;
                }
                const auto from = tickOf (order[i]) + shift;
                while (i + 1 < order.size() && targets.count (order[i + 1]) > 0)
                    ++i;
                const auto to = tickOf (order[i]) + shift;
                ++i;
                for (const int other : order)
                    if (targets.count (other) == 0 && tickOf (other) >= from && tickOf (other) <= to)
                        replaced.insert (other);
            }
        }
    }
    // In time order again; events at the same tick keep their order.
    LaneEvents moved;
    for (int i = 0; i < (int) events.size(); ++i)
        if (replaced.count (i) == 0)
        {
            auto e = events[(size_t) i];
            if (targets.count (i) > 0)
                e.tick += shift;
            moved.push_back ({ i, e });
        }
    std::stable_sort (moved.begin(), moved.end(), [] (const auto& a, const auto& b) { return a.second.tick < b.second.tick; });
    std::set<int> selected;
    clip.events.clear();
    for (const auto& [index, event] : moved)
    {
        if (targets.count (index) > 0)
            selected.insert ((int) clip.events.size());
        clip.events.push_back (event);
    }
    return selected;
}

void changeLanePoints (MIDIClipDocument& clip, Lane lane, const std::vector<MIDIChannelEvent>& events,
                       const std::set<int>& targets, int change)
{
    clip.events = events;
    for (const int i : targets)
    {
        const auto& e = events[(size_t) i];
        if (auto changed = laneEvent (lane, e.tick, laneValue (lane, e) + change, eventChannel (e)))
            clip.events[(size_t) i] = *changed;
    }
}

std::set<int> pasteLanePoints (MIDIClipDocument& clip, Lane from, Lane to, const std::vector<MIDIChannelEvent>& copied,
                               juce::int64 origin)
{
    const auto first = clip.contentOffsetTicks, last = first + clip.lengthTicks - 1;
    std::vector<std::pair<MIDIChannelEvent, bool>> merged;   // true: pasted
    std::set<int> channels;
    for (const auto& e : copied)
    {
        const auto tick = origin + e.tick;
        if (tick < first || tick > last)
            continue;
        if (const auto point = laneEvent (to, tick, convertedLaneValue (laneValue (from, e), from, to), eventChannel (e)))
        {
            merged.push_back ({ *point, true });
            channels.insert (eventChannel (e));
        }
    }
    if (merged.empty())
        return {};
    const auto low = std::max (origin, first), high = std::min (origin + copied.back().tick, last);
    std::vector<std::pair<MIDIChannelEvent, bool>> kept;
    for (const auto& e : clip.events)
        if (! (laneShows (to, e) && e.tick >= low && e.tick <= high && channels.count (eventChannel (e)) > 0))
            kept.push_back ({ e, false });
    // In time order; at the same tick the pasted ones come last.
    merged.insert (merged.begin(), kept.begin(), kept.end());
    std::stable_sort (merged.begin(), merged.end(), [] (const auto& a, const auto& b) { return a.first.tick < b.first.tick; });
    std::set<int> pasted;
    clip.events.clear();
    for (const auto& [event, isPasted] : merged)
    {
        if (isPasted)
            pasted.insert ((int) clip.events.size());
        clip.events.push_back (event);
    }
    return pasted;
}
} // namespace mydaw::NoteEditing
