// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Levels of an audio file for external control (analyze.*; AudioAnalysis.swift):
// the AI cannot listen, so it gets numbers. Loudness follows ITU-R BS.1770-4 /
// EBU R128 (K-weighting, 400 ms blocks with 75 % overlap, -70 LUFS absolute
// and -10 LU relative gates); short-term is 3 s windows every 100 ms.

#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <optional>
#include <vector>

namespace mydaw::control
{
struct AudioAnalysis
{
    double durationSec = 0.0;
    double sampleRate = 0.0;
    int channels = 0;
    double peakDB = 0.0;
    double rmsDB = 0.0;
    double integratedLUFS = 0.0;
    double shortTermMaxLUFS = 0.0;
    std::optional<double> loudnessRangeLU;
    /** Runs of silence (below -60 dBFS) at least 0.5 s long, in seconds of the file. */
    std::vector<std::pair<double, double>> silences;

    juce::var json() const;

    /** Reads file from start for duration seconds (all when nullopt). Error text in error. */
    static std::optional<AudioAnalysis> analyze (const juce::File& file, double start, std::optional<double> duration,
                                                 juce::String& error);
};
} // namespace mydaw::control
