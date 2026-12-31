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

/** Raw samples of a part of a file (frames [startFrame, endFrame)). */
struct WaveformSampleWindow
{
    juce::int64 startFrame = 0;
    std::vector<std::vector<float>> channels;
    /** The channel average (a mono track's lane). */
    std::vector<float> combined;
    /** The file has no more samples than these. */
    bool reachesFileEnd = false;

    juce::int64 endFrame() const { return startFrame + (juce::int64) combined.size(); }
    const std::vector<float>& samples (int channel) const
    {
        return channel >= 0 && channel < (int) channels.size() ? channels[(size_t) channel] : combined;
    }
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

    /** The raw samples read for the file so far (nullptr when none; they may
        not cover the range). When they do not cover frames [start, end), that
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
        std::shared_ptr<const WaveformSampleWindow> window;
        /** The range being read; on failure it stays, so it is not retried on every paint. */
        juce::int64 pendingStart = 0, pendingEnd = 0;
        bool pending = false;
        int generation = 0;
    };
    std::map<juce::String, SampleEntry> sampleEntries;   // message thread, by full path

    static std::shared_ptr<const WaveformSampleWindow> readSamples (const juce::File& file, juce::int64 start, juce::int64 end);

    static juce::String keyFor (const juce::File& file);
};
} // namespace mydaw
