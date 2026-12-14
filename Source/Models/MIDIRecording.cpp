// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MIDIRecording.h"
#include "MIDITiming.h"

namespace mydaw
{
MIDIRecordingTake::MIDIRecordingTake (juce::String track, juce::String clip, juce::int64 bar)
    : trackID (std::move (track)), clipID (std::move (clip)), ticksPerBar (std::max<juce::int64> (1, bar))
{
}

void MIDIRecordingTake::receive (MIDIClipDocument& clip, juce::uint32 message, double seconds, double rangeStart,
                                 double rangeEnd, double bpm)
{
    const int status = (int) (message & 0xFF);
    const int data1 = (int) (message >> 8 & 0x7F);
    const int data2 = (int) (message >> 16 & 0x7F);
    const int kind = status & 0xF0;
    const int key = (status & 0x0F) << 7 | data1;
    const auto tick = MIDITiming::ticks (std::max (0.0, seconds), bpm) - clip.startTick;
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

void MIDIRecordingTake::grow (MIDIClipDocument& clip, double seconds, double bpm)
{
    const auto tick = MIDITiming::ticks (std::max (0.0, seconds), bpm) - clip.startTick;
    for (const auto& [key, index] : held)
        if (index < clip.notes.size())
            clip.notes[index].lengthTicks = std::max<juce::int64> (1, tick - clip.notes[index].startTick);
    const auto length = std::max (ticksPerBar, (tick + ticksPerBar) / ticksPerBar * ticksPerBar);
    if (length > clip.lengthTicks)
        clip.lengthTicks = length;
}

void MIDIRecordingTake::closeHeldNotes (MIDIClipDocument& clip, double seconds, double bpm)
{
    const auto tick = MIDITiming::ticks (std::max (0.0, seconds), bpm) - clip.startTick;
    while (! held.empty())
        release (clip, held.begin()->first, tick);
}

bool MIDIRecordingTake::finish (TrackDocument& track, const juce::String& clipID, juce::int64 bar, MIDIRecordMode mode,
                                double from, double to, double bpm)
{
    bar = std::max<juce::int64> (1, bar);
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
    it->lengthTicks = std::max (bar, (last + bar) / bar * bar);
    if (mode == MIDIRecordMode::replace)
    {
        const auto fromTick = MIDITiming::ticks (from, bpm);
        const auto toTick = MIDITiming::ticks (to, bpm);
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
