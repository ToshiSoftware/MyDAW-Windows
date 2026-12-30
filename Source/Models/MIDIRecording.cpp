// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MIDIRecording.h"
#include "MIDITiming.h"

namespace mydaw
{
namespace
{
/** The clip's length up to the bar line after `tick` (from its start). */
juce::int64 lengthToHold (const TempoMap& map, const MIDIClipDocument& clip, juce::int64 tick)
{
    return map.barAtTick (clip.startTick + std::max<juce::int64> (0, tick)).endTick() - clip.startTick;
}
} // namespace

MIDIRecordingTake::MIDIRecordingTake (juce::String track, juce::String clip, TempoMap map)
    : trackID (std::move (track)), clipID (std::move (clip)), tempoMap (std::move (map))
{
}

juce::int64 MIDIRecordingTake::tickIn (const MIDIClipDocument& clip, double seconds) const
{
    return tempoMap.tick (std::max (0.0, seconds)) - clip.startTick;
}

void MIDIRecordingTake::receive (MIDIClipDocument& clip, juce::uint32 message, double seconds, double rangeStart,
                                 double rangeEnd)
{
    const int status = (int) (message & 0xFF);
    const int data1 = (int) (message >> 8 & 0x7F);
    const int data2 = (int) (message >> 16 & 0x7F);
    const int kind = status & 0xF0;
    const int key = (status & 0x0F) << 7 | data1;
    const auto tick = tickIn (clip, seconds);
    const bool inRange = seconds >= rangeStart && seconds < rangeEnd;
    if (kind == 0x90 && data2 > 0)
    {
        if (! inRange)
            return;
        if (held.count (key) != 0)
            release (clip, key, tick);
        held[key] = clip.notes.size();
        MIDINote note;
        note.startTick = std::max<juce::int64> (0, tick);
        note.lengthTicks = 1;
        note.pitch = data1;
        note.velocity = std::max (1, data2);
        note.channel = status & 0x0F;
        clip.notes.push_back (note);
    }
    else if (kind == 0x80 || kind == 0x90)
    {
        release (clip, key, tick);
    }
    else if (inRange)
    {
        MIDIChannelEvent e;
        e.tick = std::max<juce::int64> (0, tick);
        e.status = status;
        e.data1 = data1;
        e.data2 = data2;
        clip.events.push_back (e);
    }
}

void MIDIRecordingTake::release (MIDIClipDocument& clip, int key, juce::int64 tick)
{
    auto it = held.find (key);
    if (it == held.end())
        return;
    const auto index = it->second;
    held.erase (it);
    if (index < clip.notes.size())
        clip.notes[index].lengthTicks = std::max<juce::int64> (1, tick - clip.notes[index].startTick);
}

void MIDIRecordingTake::grow (MIDIClipDocument& clip, double seconds)
{
    const auto tick = tickIn (clip, seconds);
    for (const auto& [key, index] : held)
        if (index < clip.notes.size())
            clip.notes[index].lengthTicks = std::max<juce::int64> (1, tick - clip.notes[index].startTick);
    const auto length = lengthToHold (tempoMap, clip, tick);
    if (length > clip.lengthTicks)
        clip.lengthTicks = length;
}

void MIDIRecordingTake::closeHeldNotes (MIDIClipDocument& clip, double seconds)
{
    const auto tick = tickIn (clip, seconds);
    while (! held.empty())
        release (clip, held.begin()->first, tick);
}

bool MIDIRecordingTake::finish (TrackDocument& track, const juce::String& clipID, const TempoMap& tempoMap, MIDIRecordMode mode,
                                double from, double to)
{
    auto it = std::find_if (track.midiClips.begin(), track.midiClips.end(), [&] (const auto& c) { return c.id == clipID; });
    if (it == track.midiClips.end())
        return false;
    if (it->notes.empty() && it->events.empty())
    {
        track.midiClips.erase (it);
        return false;
    }
    juce::int64 last = 0;
    for (const auto& n : it->notes)
        last = std::max (last, n.startTick + n.lengthTicks);
    for (const auto& e : it->events)
        last = std::max (last, e.tick);
    it->lengthTicks = lengthToHold (tempoMap, *it, last);
    if (mode == MIDIRecordMode::replace)
    {
        const auto fromTick = tempoMap.tick (from);
        const auto toTick = tempoMap.tick (to);
        for (auto& other : track.midiClips)
        {
            if (other.id == clipID)
                continue;
            auto& notes = other.notes;
            notes.erase (std::remove_if (notes.begin(), notes.end(), [&] (const MIDINote& n)
                                         {
                                             const auto tick = other.startTick + n.startTick - other.contentOffsetTicks;
                                             return tick >= fromTick && tick < toTick;
                                         }),
                         notes.end());
        }
    }
    return true;
}
} // namespace mydaw
