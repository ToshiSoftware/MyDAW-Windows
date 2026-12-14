// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// A Standard MIDI File (format 0 or 1) read into MyDAW's tick resolution
// (StandardMIDIFile.swift). Notes and events keep their absolute positions
// from the file's start.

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
    /** The first tempo in the file (BPM). */
    std::optional<double> tempo;
    std::optional<MusicalMeter> meter;

    /** nullopt with error set (English: the key to translate) when it cannot be read. */
    static std::optional<StandardMIDIFile> read (const juce::MemoryBlock& data, juce::String& error);
};
} // namespace mydaw
