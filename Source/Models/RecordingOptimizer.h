// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// File management of the Recordings folder (phase 8): "Optimize Recordings to
// Minimum Size" and "Move Unused Recordings to Unused Folder" (the parts of
// ProjectState.swift and ClipAudioProcessing.swift that decide and write).
// The dialogs that ask and report are in ProjectStateFiles.cpp.
//
// No tr() here: the tests link this file.

#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <atomic>
#include <optional>
#include <set>

namespace mydaw::RecordingOptimizer
{
/** The stored format of an audio file (ClipAudioProcessing.FileInfo). */
struct FileInfo
{
    int channelCount = 0;
    double sampleRate = 0.0;
    juce::int64 length = 0;
    int bitDepth = 0;
    bool isFloat = false;
};

std::optional<FileInfo> fileInfo (const juce::File& file);

/** What the optimization writes for one clip. */
struct ExtractPlan
{
    juce::int64 start = 0, end = 0;   // frames of the source
    int channelCount = 0;
    double sampleRate = 0.0;
    int bitDepth = 0;
    bool isFloat = false;
    /** Where the clip starts in the new file: the part of a source sample it started inside of. */
    double sourceStartTime = 0.0;
};

enum class Decision
{
    nothing,   // the clip plays no frame of the file
    keep,      // the file is already exactly what the clip needs
    extract
};

struct Options
{
    bool reducesSampleRate = true;
    bool reducesBitDepth = true;
    bool reducesChannels = true;
};

/** ClipAudioProcessing.extractDecision: only the frames the clip plays; one
    channel on a mono track, otherwise the source's (at most two); the source
    rate, lowered to targetSampleRate but never raised; integer sources of up
    to 24 bits keep their bit depth, others become 24-bit. With an option off,
    the source's rate, sample format or channels (at most two) are kept.
    plan is filled for Decision::extract. */
Decision extractDecision (const FileInfo& info, double sourceStartTime, double duration, bool isMonoTrack,
                          double targetSampleRate, const Options& options, ExtractPlan& plan);

/** ClipAudioProcessing.writeExtract: plan's frames of source as a WAV. One
    channel from a stereo source is (L + R) / 2, as a mono track plays it.
    The rate is changed with the master export's windowed-sinc converter.
    Stops (and fails) when cancel becomes true. */
juce::Result writeExtract (const juce::File& source, const ExtractPlan& plan, const juce::File& destination,
                           const std::atomic<bool>* cancel = nullptr);

/** The key two paths to one file share (Windows paths ignore case). */
juce::String fileKey (const juce::File& file);

/** The WAV files directly in recordings whose key is not in used, sorted by name as Finder does. */
juce::Array<juce::File> unusedRecordings (const juce::File& recordings, const std::set<juce::String>& used);

struct MoveResult
{
    juce::StringArray moved;            // names in the Unused folder
    juce::StringArray failed;           // names that stayed
    juce::Array<juce::File> movedSources;
};

/** Moves files into unused, never replacing a file there ("<name>_2.wav", …).
    nullopt when the folder cannot be made. */
std::optional<MoveResult> moveToUnusedFolder (const juce::Array<juce::File>& files, const juce::File& unused);
} // namespace mydaw::RecordingOptimizer
