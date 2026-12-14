// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The master export's last step (ExportEncoder.swift): the real-time capture
// (32-bit float, the device's rate) becomes the exported file. Sample-rate
// conversion when needed, then a 16-bit (TPDF dithered) or 24-bit WAV, or an
// MP3 through LAME (libmp3lame.dll next to MyDAW.exe, loaded at run time: it is
// LGPL, so it stays a separate, replaceable library).
//
// Only juce_core: the tests link it. No tr() here: errors are codes, worded by
// the caller.

#pragma once

#include "ProjectDocument.h"

#include <juce_core/juce_core.h>

#include <memory>
#include <vector>

namespace mydaw
{
/** Windowed-sinc sample-rate converter for two channels, run over a whole
    stream: feed input with push(), take the output it can make with pull(),
    then finish() for the rest. The output has round(input frames × ratio)
    frames, aligned with the input (no delay); a lower rate is low-passed first. */
class SincResampler
{
public:
    SincResampler (double inputRate, double outputRate);

    void push (const float* left, const float* right, int frames);
    /** No more input: what is left can be pulled. */
    void finish();
    /** Up to maxFrames frames of output; returns how many were written. */
    int pull (float* left, float* right, int maxFrames);

    juce::int64 outputFramesFor (juce::int64 inputFrames) const;

private:
    static constexpr int zeroCrossings = 64;   // transition band about 2 kHz at 48 kHz
    static constexpr int tableResolution = 512;   // kernel samples per zero crossing

    double step;        // input frames per output frame
    double bandwidth;   // cut-off, 1 = the input's Nyquist frequency
    double halfWidth;   // kernel half width in input frames
    std::vector<float> table;

    std::vector<float> buffer[2];
    juce::int64 bufferStart = 0;    // input frame of buffer[x][0]
    juce::int64 inputFrames = 0;
    juce::int64 outputIndex = 0;
    bool finished = false;

    float kernel (double distance) const noexcept;
};

/** Uniform noise in 0..<1 for the dither: the Mac version's xorshift32. */
struct DitherNoise
{
    juce::uint32 state = 0x9E3779B9u;
    float next() noexcept
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state >> 8) * (1.0f / 16777216.0f);
    }
};

class ExportEncoder
{
public:
    enum class Error
    {
        none,
        cannotCreateFile,     // "Could not create the export file."
        mp3Unavailable,       // "The MP3 encoder (libmp3lame) was not found in the app."
        mp3StartFailed,       // "Could not start the MP3 encoder."
        mp3EncoderFailed,     // "The MP3 encoder reported an error."
        writeFailed
    };

    /** The library's file name, looked for next to MyDAW.exe. */
    static constexpr const char* lameFileName = "libmp3lame.dll";
    /** True when the MP3 encoder can be loaded (the dialog offers MP3 then). */
    static bool isMP3Available();
    /** Where the library is looked for (tests point it elsewhere). */
    static void setLameFolder (const juce::File& folder);

    /** Opens destination for settings (normalized) and audio at sourceRate. */
    ExportEncoder (const ExportSettings& settings, double sourceRate, const juce::File& destination);
    ~ExportEncoder();

    Error error() const { return failure; }

    /** Stereo float at the source rate (the Mac version reads 32768 frames at a time). */
    bool write (const float* left, const float* right, int frames);
    /** The rest of the conversion, the encoder's last frames and the headers. */
    bool finish();

    static constexpr int chunkFrames = 32768;

    class Sink;

private:
    std::unique_ptr<SincResampler> resampler;
    std::unique_ptr<Sink> sink;
    std::vector<float> outLeft, outRight;
    Error failure = Error::none;

    bool drain();
};
} // namespace mydaw
