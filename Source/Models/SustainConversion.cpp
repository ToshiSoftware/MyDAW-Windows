// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "SustainConversion.h"
#include "NoteEditing.h"

#include <algorithm>
#include <limits>

namespace mydaw
{
namespace
{
using NoteEditing::endTick;
using NoteEditing::eventChannel;
using NoteEditing::timelineTick;

bool isSustain (const MIDIChannelEvent& e) { return (e.status & 0xF0) == 0xB0 && e.data1 == 64; }

/** One time the pedal is down on a channel, in timeline ticks. */
struct PedalPress
{
    int channel = 0;
    juce::int64 startTick = 0;
    std::optional<juce::int64> endTick;
    /** A clip that is not converted also has the pedal down in it. */
    bool isHeldElsewhere = false;
    /** The event that ends it: its clip and index. */
    juce::String releaseClipID;
    int releaseIndex = -1;
};

/** The pedal presses clips play together. */
std::vector<PedalPress> pedalPresses (const std::vector<const MIDIClipDocument*>& clips, const std::set<juce::String>& targets)
{
    struct PedalEvent
    {
        juce::int64 tick;
        int channel;
        bool isDown;
        const MIDIClipDocument* clip;
        int index;
    };
    std::vector<PedalEvent> events;
    for (const auto* clip : clips)
        for (int i = 0; i < (int) clip->events.size(); ++i)
        {
            const auto& e = clip->events[(size_t) i];
            if (isSustain (e) && e.tick >= clip->contentOffsetTicks && e.tick < clip->contentOffsetTicks + clip->lengthTicks)
                events.push_back ({ timelineTick (*clip, e.tick), eventChannel (e), e.data2 >= 64, clip, i });
        }
    std::stable_sort (events.begin(), events.end(), [] (const auto& a, const auto& b) { return a.tick < b.tick; });

    std::vector<PedalPress> presses;
    std::map<int, PedalPress> open;
    for (const auto& event : events)
    {
        auto it = open.find (event.channel);
        if (event.isDown)
        {
            const bool isElsewhere = targets.count (event.clip->id) == 0;
            if (it == open.end())
            {
                PedalPress press;
                press.channel = event.channel;
                press.startTick = event.tick;
                press.isHeldElsewhere = isElsewhere;
                open.emplace (event.channel, press);
            }
            else if (isElsewhere)
                it->second.isHeldElsewhere = true;
        }
        else if (it != open.end())
        {
            it->second.endTick = event.tick;
            it->second.releaseClipID = event.clip->id;
            it->second.releaseIndex = event.index;
            presses.push_back (it->second);
            open.erase (it);
        }
    }
    for (const auto& [channel, press] : open)
        presses.push_back (press);
    return presses;
}

int keyOf (const MIDINote& note) { return note.channel << 7 | note.pitch; }
} // namespace

std::optional<SustainConversion> SustainConversion::make (const std::vector<TrackDocument>& tracks,
                                                          const std::map<juce::String, std::set<juce::String>>& selection,
                                                          const TempoMap& tempoMap)
{
    SustainConversion result;
    bool hasPedal = false;
    for (const auto& track : tracks)
    {
        const auto selected = selection.find (track.id);
        if (selected == selection.end() || selected->second.empty())
            continue;
        const auto& targets = selected->second;
        std::vector<const MIDIClipDocument*> playing;
        for (const auto& clip : track.midiClips)
            if (! clip.isMuted)
                playing.push_back (&clip);
        for (const auto& clip : track.midiClips)
        {
            if (targets.count (clip.id) == 0)
                continue;
            // A muted clip is not heard with the others.
            const auto sources = clip.isMuted ? std::vector<const MIDIClipDocument*> { &clip } : playing;
            auto presses = pedalPresses (sources, targets);
            std::map<int, std::vector<juce::int64>> strikes;
            for (const auto* source : sources)
                for (const auto& note : source->notes)
                    if (! note.isMuted && NoteEditing::isAudible (*source, note))
                        strikes[keyOf (note)].push_back (timelineTick (*source, note.startTick));
            for (auto& [key, ticks] : strikes)
                std::sort (ticks.begin(), ticks.end());

            const auto clipEnd = endTick (clip);
            const auto twoBars = 2 * MIDITiming::ticksPerBar (tempoMap.meterAtTick (clipEnd));
            const auto visibleStart = clip.contentOffsetTicks, visibleEnd = clip.contentOffsetTicks + clip.lengthTicks;
            auto isVisible = [&] (juce::int64 tick) { return tick >= visibleStart && tick < visibleEnd; };
            // A press the track does not end soon after the clip: a release
            // hidden behind the clip's end (a trim or split) ends it.
            for (auto& press : presses)
            {
                if (press.startTick >= clipEnd || (press.endTick.has_value() && *press.endTick - clipEnd <= twoBars))
                    continue;
                std::optional<juce::int64> hidden;
                for (const auto& e : clip.events)
                    if (isSustain (e) && eventChannel (e) == press.channel && e.data2 < 64 && e.tick >= visibleEnd)
                        hidden = std::min (hidden.value_or (e.tick), e.tick);
                if (! hidden.has_value())
                    continue;
                const auto release = timelineTick (clip, *hidden);
                if (! press.endTick.has_value() || release - clipEnd <= twoBars)
                    press.endTick = release;
            }

            std::map<int, juce::int64> ends;
            std::set<int> held;
            std::map<int, LongPress> longPresses;
            auto lastEnd = std::numeric_limits<juce::int64>::min();
            for (int i = 0; i < (int) clip.notes.size(); ++i)
            {
                const auto& note = clip.notes[(size_t) i];
                if (! isVisible (note.startTick))
                    continue;
                const auto on = timelineTick (clip, note.startTick);
                // A note is heard to its clip's end at most.
                const auto off = std::min (timelineTick (clip, note.startTick + note.lengthTicks), clipEnd);
                ends[i] = off;
                const auto found = std::find_if (presses.begin(), presses.end(), [&] (const PedalPress& p)
                {
                    return p.channel == note.channel && p.startTick < off && (! p.endTick.has_value() || off <= *p.endTick);
                });
                if (found == presses.end())
                    continue;
                auto end = found->endTick.value_or (clipEnd);
                if (const auto key = strikes.find (keyOf (note)); key != strikes.end())
                    if (const auto next = std::upper_bound (key->second.begin(), key->second.end(), on); next != key->second.end())
                        end = std::min (end, *next);
                if (end == off)
                    continue;
                ends[i] = end;
                held.insert (i);
                lastEnd = std::max (lastEnd, end);
                if (! found->endTick.has_value() || *found->endTick - clipEnd > twoBars)
                    longPresses[(int) (found - presses.begin())] = { track.name, found->startTick, clipEnd, found->endTick };
            }
            std::vector<LongPress> shown;
            for (const auto& [index, press] : longPresses)
                shown.push_back (press);
            std::stable_sort (shown.begin(), shown.end(), [] (const auto& a, const auto& b) { return a.startTick < b.startTick; });
            result.longPresses.insert (result.longPresses.end(), shown.begin(), shown.end());

            // The clip grows to where its last note ends, not to the bar
            // line, so as to cover no more of the next clip than needed.
            const bool grows = lastEnd > clipEnd;
            const auto length = std::max (lastEnd, clipEnd) - clip.startTick;
            // What a trim or split hid stays unheard where the clip grows.
            auto isRevealed = [&] (juce::int64 tick) { return tick >= visibleEnd && tick < visibleStart + length; };
            ClipChange change { track.id, clip.id, {}, {}, length };
            for (int i = 0; i < (int) clip.notes.size(); ++i)
            {
                auto note = clip.notes[(size_t) i];
                if (isRevealed (note.startTick))
                    continue;
                if (const auto end = ends.find (i); end != ends.end() && (grows || held.count (i) > 0))
                    note.lengthTicks = std::max<juce::int64> (1, end->second - timelineTick (clip, note.startTick));
                change.notes.push_back (note);
            }
            // A release that also ends a press in a clip not converted stays,
            // or the pedal would hang there.
            std::set<int> needed;
            for (const auto& press : presses)
                if (press.isHeldElsewhere && press.releaseIndex >= 0 && press.releaseClipID == clip.id)
                    needed.insert (press.releaseIndex);
            bool hasSustain = false;
            for (int i = 0; i < (int) clip.events.size(); ++i)
            {
                const auto& e = clip.events[(size_t) i];
                const bool isPedal = isSustain (e) && isVisible (e.tick);
                hasSustain = hasSustain || isPedal;
                if (! isRevealed (e.tick) && (! isPedal || needed.count (i) > 0))
                    change.events.push_back (e);
            }
            hasPedal = hasPedal || ! held.empty() || hasSustain;

            const bool sameNotes = change.notes.size() == clip.notes.size()
                && std::equal (change.notes.begin(), change.notes.end(), clip.notes.begin(), NoteEditing::sameNote);
            if (sameNotes && NoteEditing::sameEvents (change.events, clip.events))
                continue;
            result.changes.push_back (std::move (change));
            result.noteCount += (int) held.size();
            if (grows)
                ++result.grownClipCount;
        }
    }
    if (! hasPedal || result.changes.empty())
        return std::nullopt;
    return result;
}
} // namespace mydaw
