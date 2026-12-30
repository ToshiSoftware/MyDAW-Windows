// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// A Standard MIDI File (format 0 or 1) read into MyDAW's tick resolution, and
// one track written to a file (StandardMIDIFile.swift). Notes and events keep
// their absolute positions from the file's start.

#pragma once

#include "ProjectDocument.h"

#include <optional>

namespace mydaw
{
struct StandardMIDIFile
{
    struct Track
    {
        std::optional<juce::String> name;
        std::vector<MIDINote> notes;
        std::vector<MIDIChannelEvent> events;

        bool isEmpty() const { return notes.empty() && events.empty(); }
        std::optional<juce::int64> firstTick() const;
        std::optional<juce::int64> lastTick() const;
    };

    int format = 0;
    /** Tracks that hold notes or channel events (a format-1 tempo track is
        left out). A format-0 file using several channels is split into one
        track per channel. */
    std::vector<Track> tracks;
    /** Every tempo in the file, in order, one per tick. */
    std::vector<TempoPoint> tempos;
    /** Every time signature in the file, each at the nearest bar line. */
    std::vector<MeterChange> meters;
    /** The first tempo in the file (BPM), if any. */
    std::optional<double> tempo() const { return tempos.empty() ? std::nullopt : std::optional<double> (tempos.front().bpm); }
    std::optional<MusicalMeter> meter() const { return meters.empty() ? std::nullopt : std::optional<MusicalMeter> (meters.front().meter); }
    /** The time signatures for a project: up to the first that MyDAW cannot
        select, as the bars after it would be wrong. */
    std::vector<MeterChange> selectableMeters() const;

    /** nullopt with error set (English: the key to translate) when it cannot be read. */
    static std::optional<StandardMIDIFile> read (const juce::MemoryBlock& data, juce::String& error);

    // Writing ----------------------------------------------------------------------
    /** One track to write: messages at file ticks (MyDAW's own resolution). */
    struct OutputTrack
    {
        struct Message
        {
            juce::int64 tick;
            /** At one tick note-offs go first (0), then controllers (1), then
                note-ons (2), as in playback (MIDIPlaybackPlan). */
            int order;
            std::vector<juce::uint8> bytes;
        };
        juce::String name;
        std::vector<Message> messages;
        int noteCount = 0;
        /** Where the track ends: the end of its last clip. */
        juce::int64 endTick = 0;

        /** Adds what the clip plays: its unmuted notes, cut at the clip's end,
            and its events. Timeline tick origin is the file's start. */
        void add (const MIDIClipDocument& clip, juce::int64 origin);
    };

    /** A file of the one track, with the tempos and time signatures up to its
        end in it. The file starts at the song's tick `origin`. Format 1 keeps
        a track using several channels in one piece when read again. */
    static juce::MemoryBlock write (const OutputTrack& track, int format, const TempoMap& tempoMap, juce::int64 origin = 0);

    /** "3_Drums_Kick.mid": the track's number, its folder's name (NoFolder
        outside any folder) and its own name. */
    static juce::String fileName (int number, const std::optional<juce::String>& folder, const juce::String& track);
};
} // namespace mydaw
