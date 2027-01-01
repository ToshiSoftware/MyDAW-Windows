// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MIDIPlaybackPlan.h"
#include "MIDITiming.h"

#include <algorithm>
#include <map>
#include <set>

namespace mydaw
{
namespace
{
int lengthOf (int status)
{
    const int kind = status & 0xF0;
    return kind == 0xC0 || kind == 0xD0 ? 2 : 3;
}
} // namespace

// MIDIPlaybackPlan ----------------------------------------------------------------

juce::uint32 MIDIPlaybackPlan::pack (int status, int data1, int data2)
{
    return (juce::uint32) (status & 0xFF) | (juce::uint32) (data1 & 0x7F) << 8 | (juce::uint32) (data2 & 0x7F) << 16
           | (juce::uint32) lengthOf (status) << 24;
}

MIDIPlaybackPlan MIDIPlaybackPlan::make (const TrackDocument& track, const TempoMap& tempoMap, double sampleRate)
{
    struct Item
    {
        juce::int64 frame;
        int order;
        juce::uint32 message;
    };
    std::vector<Item> items;
    auto frameOf = [&] (juce::int64 tick)
    {
        const double f = std::round (tempoMap.seconds (tick) * sampleRate);
        return (juce::int64) juce::jlimit (-9.0e18, 9.0e18, f);
    };
    for (const auto& clip : track.midiClips)
    {
        if (clip.isMuted)
            continue;
        const auto contentEnd = clip.contentOffsetTicks + clip.lengthTicks;
        const auto clipEnd = clip.startTick + clip.lengthTicks;
        auto timelineTick = [&] (juce::int64 tick) { return clip.startTick + tick - clip.contentOffsetTicks; };
        for (const auto& note : clip.notes)
        {
            if (note.isMuted || note.startTick < clip.contentOffsetTicks || note.startTick >= contentEnd)
                continue;
            const auto on = timelineTick (note.startTick);
            const auto off = std::min (timelineTick (note.startTick + note.lengthTicks), clipEnd);
            items.push_back ({ frameOf (on), 2, pack (0x90 | (note.channel & 0x0F), note.pitch, note.velocity) });
            items.push_back ({ frameOf (off), 0, pack (0x80 | (note.channel & 0x0F), note.pitch, 0) });
        }
        for (const auto& event : clip.events)
            if (event.tick >= clip.contentOffsetTicks && event.tick < contentEnd)
                items.push_back ({ frameOf (timelineTick (event.tick)), 1, pack (event.status, event.data1, event.data2) });
    }
    std::stable_sort (items.begin(), items.end(), [] (const Item& a, const Item& b)
                      { return a.frame != b.frame ? a.frame < b.frame : a.order < b.order; });
    MIDIPlaybackPlan plan;
    plan.frames.reserve (items.size());
    plan.messages.reserve (items.size());
    for (const auto& item : items)
    {
        plan.frames.push_back (item.frame);
        plan.messages.push_back (item.message);
    }
    return plan;
}

std::vector<juce::uint32> MIDIPlaybackPlan::chase (juce::int64 frame) const
{
    std::map<int, juce::uint32> programs, controllers, bends, pressures;
    std::set<int> bentChannels;
    for (size_t i = 0; i < messages.size(); ++i)
    {
        const auto message = messages[i];
        const int status = (int) (message & 0xFF);
        const int channel = status & 0x0F;
        const bool before = frames[i] < frame;
        const int data1 = (int) (message >> 8 & 0x7F);
        switch (status & 0xF0)
        {
            case 0xC0:
                if (before)
                    programs[channel] = message;
                break;
            case 0xB0:
                // Channel mode messages (120 and up) are not state to restore.
                if (before && data1 < 120)
                    controllers[channel << 7 | data1] = message;
                break;
            case 0xE0:
                bentChannels.insert (channel);
                if (before)
                    bends[channel] = message;
                break;
            case 0xD0:
                if (before)
                    pressures[channel] = message;
                break;
            default:
                break;
        }
    }
    for (int channel : bentChannels)
        if (bends.find (channel) == bends.end())
            bends[channel] = pack (0xE0 | channel, 0, 0x40);
    std::vector<juce::uint32> result;
    for (const auto* group : { &programs, &controllers, &bends, &pressures })
        for (const auto& [key, message] : *group)
            result.push_back (message);
    return result;
}

std::vector<juce::uint32> MIDIPlaybackPlan::returnMessages (juce::int64 start, juce::int64 end) const
{
    // Controllers with a value they rest at (modulation, expression and the pedals).
    static constexpr std::pair<int, int> restingValues[] = { { 1, 0 }, { 11, 127 }, { 64, 0 }, { 66, 0 }, { 67, 0 } };
    std::set<juce::uint32> moved, known;
    for (size_t i = 0; i < messages.size() && frames[i] < end; ++i)
    {
        const auto message = messages[i];
        const auto kind = message & 0xF0;
        if (kind == 0xB0 || kind == 0xD0)
            (frames[i] < start ? known : moved).insert (kind == 0xB0 ? message & 0x7FFF : message & 0xFF);
    }
    auto needsRest = [&] (juce::uint32 key) { return moved.count (key) != 0 && known.count (key) == 0; };
    std::vector<juce::uint32> result;
    for (int channel = 0; channel < 16; ++channel)
    {
        for (const auto& [controller, value] : restingValues)
            if (const auto message = pack (0xB0 | channel, controller, value); needsRest (message & 0x7FFF))
                result.push_back (message);
        if (needsRest ((juce::uint32) (0xD0 | channel)))
            result.push_back (pack (0xD0 | channel, 0, 0));
    }
    const auto state = chase (start);
    result.insert (result.end(), state.begin(), state.end());
    return result;
}

} // namespace mydaw
