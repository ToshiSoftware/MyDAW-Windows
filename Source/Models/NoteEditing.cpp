// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "NoteEditing.h"
#include "MIDITiming.h"

#include <algorithm>
#include <cmath>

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

juce::int64 nearestStep (juce::int64 tick, juce::int64 step)
{
    step = std::max<juce::int64> (1, step);
    return std::max<juce::int64> (0, (juce::int64) std::llround ((double) tick / (double) step) * step);
}

juce::int64 stepAtOrBefore (juce::int64 tick, juce::int64 step)
{
    step = std::max<juce::int64> (1, step);
    return std::max<juce::int64> (0, (juce::int64) std::floor ((double) tick / (double) step) * step);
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

void quantize (MIDIClipDocument& clip, const std::vector<size_t>& indices, juce::int64 step,
               bool starts, bool ends, bool keepLength)
{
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
            newStart = nearestStep (start, step);
            newEnd = newStart + note.lengthTicks;
        }
        else
        {
            if (starts)
                newStart = nearestStep (start, step);
            if (ends)
                newEnd = nearestStep (end, step);
            if (newEnd <= newStart)
                newEnd = newStart + step;
        }
        note.startTick += newStart - start;
        note.lengthTicks = newEnd - newStart;
    }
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

void fitClip (MIDIClipDocument& clip, const std::vector<MIDINote>& notes, juce::int64 ticksPerBar)
{
    if (notes.empty())
        return;
    ticksPerBar = std::max<juce::int64> (1, ticksPerBar);
    auto first = timelineTick (clip, notes.front().startTick);
    auto last = timelineTick (clip, notes.front().startTick + notes.front().lengthTicks);
    for (const auto& n : notes)
    {
        first = std::min (first, timelineTick (clip, n.startTick));
        last = std::max (last, timelineTick (clip, n.startTick + n.lengthTicks));
    }
    if (first < clip.startTick)
    {
        const auto start = std::max<juce::int64> (0, first / ticksPerBar * ticksPerBar);
        const auto delta = clip.startTick - start;
        clip.startTick = start;
        clip.contentOffsetTicks -= delta;
        clip.lengthTicks += delta;
    }
    if (last > endTick (clip))
        clip.lengthTicks = (last + ticksPerBar - 1) / ticksPerBar * ticksPerBar - clip.startTick;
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
        case Lane::modulation: return kind == 0xB0 && event.data1 == 1;
        case Lane::aftertouch: return kind == 0xD0;
    }
    return false;
}

int laneValue (Lane lane, const MIDIChannelEvent& event)
{
    switch (lane)
    {
        case Lane::velocity:   return 0;
        case Lane::pitchBend:  return (event.data2 << 7) | event.data1;
        case Lane::modulation: return event.data2;
        case Lane::aftertouch: return event.data1;
    }
    return 0;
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
        case Lane::modulation:
            e.status = 0xB0 | channel;
            e.data1 = 1;
            e.data2 = value;
            return e;
        case Lane::aftertouch:
            e.status = 0xD0 | channel;
            e.data1 = value;
            e.data2 = 0;
            return e;
    }
    return std::nullopt;
}
} // namespace mydaw::NoteEditing
