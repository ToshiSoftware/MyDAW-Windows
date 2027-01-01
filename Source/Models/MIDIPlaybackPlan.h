// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// What an instrument track's MIDI clips play (MIDIPlaybackPlan in
// InstrumentHost.swift): channel messages at timeline frames, made on the
// message thread and played by the track's InstrumentSlot.

#pragma once

#include "ProjectDocument.h"

#include <vector>

namespace mydaw
{
/** What one instrument track plays: channel messages at timeline frames, in
    the order they are sent. Packed as status | data1 << 8 | data2 << 16 | length << 24. */
struct MIDIPlaybackPlan
{
    std::vector<juce::int64> frames;
    std::vector<juce::uint32> messages;

    static juce::uint32 pack (int status, int data1, int data2);

    /** The unmuted notes and events of the unmuted clips. A note is cut at its
        clip's end; at one frame note-offs go first and note-ons last, so a
        repeated note is released before it sounds again. */
    static MIDIPlaybackPlan make (const TrackDocument& track, const TempoMap& tempoMap, double sampleRate);

    /** The state the events before frame leave each channel in (program,
        controllers, pitch bend, pressure), to send before playing from there.
        A channel whose bend changes later starts centred. */
    std::vector<juce::uint32> chase (juce::int64 frame) const;

    /** What to send when a repeated range turns back from end to start: the
        state before start, and the resting value of what only the range itself
        moves (a pedal still down at its end, say). */
    std::vector<juce::uint32> returnMessages (juce::int64 start, juce::int64 end) const;
};

} // namespace mydaw