// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Names for files MyDAW writes into Recordings (RecordingFileName in
// AudioDiskWriter.swift): "<name>_<number>.wav", e.g. "Bass_001.wav" for a
// take, "Reverse_Bass_001.wav" for a reversed clip, "Import_001.wav" for an
// import. Channel count, rate and bit depth are in the WAV header.

#pragma once

#include <juce_core/juce_core.h>

namespace mydaw::RecordingFileName
{
constexpr int maximumNameLength = 40;

/** The track name made safe for a file name: whitespace (and "_") becomes a
    single "_", other symbols are dropped, letters of any script are kept, at
    most maximumNameLength characters; "Track" if nothing is left. */
juce::String cleanTrackName (const juce::String& name);

/** The next free "<stem>_NNN.wav" in directory: one past the highest number
    used there or in its Unused folder. */
juce::File nextFile (const juce::File& directory, const juce::String& stem);

inline juce::File nextFileForTrack (const juce::File& directory, const juce::String& trackName)
{
    return nextFile (directory, cleanTrackName (trackName));
}
} // namespace mydaw::RecordingFileName
