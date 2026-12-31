// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Waveform peaks of audio files (WaveformCache.swift). A file is read once in
// the background and its peaks are shared by every clip that plays it (the
// pieces of a split clip all point at the same file). Two levels: coarse
// (512 samples per peak) and fine (64), both from the same pass; each coarse
// peak holds the extremes of the fine peaks it covers. Per channel, and the
// channel average (what a mono track plays, drawn in its single lane).
//
// Zoomed in past the fine level, the raw samples of the visible part are read
// on demand (WaveformSampleWindow, the Mac version's SampleWindow).

#pragma once

#include "../Models/WaveformSampleWindows.h"

#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_events/juce_events.h>

#include <map>
#include <memory>

namespace mydaw
{
class WaveformPeaks
{
public:
    static constexpr int samplesPerPeak = 512;
    static constexpr int fineSamplesPerPeak = 64;

    struct Level
    {
        int samplesPerPeak = 0;
        /** min, max pairs scaled to ±32767 (rounded outwards); per channel, then the average. */
        std::vector<std::vector<juce::int16>> channels;
        std::vector<juce::int16> combined;
        int count() const { return (int) (combined.size() / 2); }
        const std::vector<juce::int16>& data (int channel) const
        {
            return channel >= 0 && channel < (int) channels.size() ? channels[(size_t) channel] : combined;
        }
    };

    double sampleRate = 48000.0;
    double duration = 0.0;
    int numChannels = 0;
    Level coarse, fine;

    /** Reads the whole file; nullptr when it cannot be read. */
    static std::shared_ptr<const WaveformPeaks> compute (const juce::File& file);
};

class WaveformCache : public juce::ChangeBroadcaster
{
public:
    static WaveformCache& instance();

    /** The file's peaks, or nullptr while they are read (a change message
        follows) or when the file cannot be read. */
    std::shared_ptr<const WaveformPeaks> peaks (const juce::File& file);

    /** Longest range read for one request (frames: 4 s at 48 kHz), so a
        waveform drawn whole never reads a whole file. */
    static constexpr juce::int64 maximumSampleRequest = 4 * 48000;

    /** The raw samples of the range read so far (nullptr when none; they may
        not cover all of it). When they do not cover frames [start, end), that
        range is read in the background with a margin of its own length on
        each side, unless it is already on its way; a change message follows.
        Cheap to call on every paint (WaveformCache.swift's requestSamples). */
    std::shared_ptr<const WaveformSampleWindow> samples (const juce::File& file, juce::int64 start, juce::int64 end);

    /** Stops the reading threads (at shutdown). */
    void shutdown();

private:
    WaveformCache();
    ~WaveformCache() override;

    struct Entry
    {
        std::shared_ptr<const WaveformPeaks> peaks;
        bool loading = false;
        bool failed = false;
    };

    juce::ThreadPool pool { juce::ThreadPoolOptions().withThreadName ("MyDAW.Waveform").withNumberOfThreads (2) };
    std::map<juce::String, Entry> entries;   // message thread

    struct SampleEntry
    {
        WaveformSampleWindows windows;
        /** The ranges being read; on failure one stays, so it is not retried on every paint. */
        std::vector<juce::Range<juce::int64>> pending;
        /** Counts up when the file is new or changed. */
        int generation = 0;
    };
    std::map<juce::String, SampleEntry> sampleEntries;   // message thread, by full path

    static std::shared_ptr<const WaveformSampleWindow> readSamples (const juce::File& file, juce::int64 start, juce::int64 end);

    static juce::String keyFor (const juce::File& file);
};
} // namespace mydaw
