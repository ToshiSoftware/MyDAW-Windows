// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// One track's MIDI clip being recorded (MIDIRecordingTake in
// InstrumentHost.swift). Notes are added as their keys go down and drawn
// growing until they are released; at the stop the clip ends on the bar
// after its last note, an empty take is dropped and, in replace mode, the
// older notes in the recorded range are removed (finishMIDICapture).

#pragma once

#include "ProjectDocument.h"
#include "TempoMap.h"

#include <map>

namespace mydaw
{
/** What a MIDI recording does to the notes already in the recorded range. */
enum class MIDIRecordMode { overdub, replace };

class MIDIRecordingTake
{
public:
    /** clip: the new clip, already in the track (a bar long at the start's bar). */
    MIDIRecordingTake (juce::String trackID, juce::String clipID, TempoMap tempoMap);

    const juce::String trackID, clipID;

    /** Adds a keyboard message played at timeline seconds. Notes start and
        other messages count only inside [rangeStart, rangeEnd); a held
        note's release is always taken. */
    void receive (MIDIClipDocument& clip, juce::uint32 message, double seconds, double rangeStart, double rangeEnd);
    /** Draws held notes up to seconds and keeps the clip a bar past them. */
    void grow (MIDIClipDocument& clip, double seconds);
    void closeHeldNotes (MIDIClipDocument& clip, double seconds);

    /** Ends the take: false when it holds nothing (the clip is to be removed);
        otherwise the clip ends on the bar after its last note and, with
        replace, the track's other clips lose their notes in [from, to) seconds. */
    static bool finish (TrackDocument& track, const juce::String& clipID, const TempoMap& tempoMap, MIDIRecordMode mode,
                        double from, double to);

private:
    const TempoMap tempoMap;
    juce::int64 tickIn (const MIDIClipDocument& clip, double seconds) const;
    std::map<int, size_t> held;   // channel << 7 | pitch → index in the clip's notes
    void release (MIDIClipDocument& clip, int key, juce::int64 tick);
};
} // namespace mydaw
