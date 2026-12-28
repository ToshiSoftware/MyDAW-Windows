// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// What the channel meter shows (ChannelMeterAnalyzer.swift): peak, VU, RMS and
// loudness of a channel's input and output, and the spectrum of one of the two.
// Everything is measured on a thread of its own, 30 times a second while the
// meter is open; the audio thread only copies the sound (ChannelMeterCapture.h).

#pragma once

#include "../Models/KWeighting.h"
#include "ChannelMeterCapture.h"

#include <juce_dsp/juce_dsp.h>

#include <array>
#include <memory>
#include <vector>

namespace mydaw
{
/** The meter types of the channel meter's IN and OUT. */
enum class ChannelMeterType { peak, vu, rms, loudness };

/** Every meter type measured at once, so switching the type shows the right
    level at once. Levels are in dB; loudness is one value for both sides. */
struct ChannelLevels
{
    static constexpr double floor = -120.0;
    struct Stereo { double left = floor, right = floor; };

    Stereo peak, peakHold;
    double peakMax = floor;
    /** In VU: 0 VU is a sine at -18 dBFS. */
    Stereo vu;
    double vuMax = floor;
    Stereo rms;
    double rmsMax = floor;
    double momentary = floor, shortTerm = floor, integrated = floor, momentaryMax = floor;
};

/** Peak, VU, RMS and loudness of one stereo point. */
class ChannelLevelDetector
{
public:
    static constexpr double vuReference = -18.0;
    /** dB per second the peak bar falls. */
    static constexpr double peakFall = 20.0;
    static constexpr double peakHoldTime = 1.5;

    explicit ChannelLevelDetector (double sampleRate);

    const ChannelLevels& levels() const { return now; }
    /** Forgets the maxima and the integrated loudness. */
    void resetMaxima();
    void process (const std::vector<float>& left, const std::vector<float>& right);

    static double decibels (double amplitude);
    static double decibelsOfPower (double power);

private:
    /** The mean of the last values, zeros before the first. */
    class BlockHistory
    {
    public:
        explicit BlockHistory (size_t count) : values (count, 0.0) {}
        void append (double value);
        double mean() const;

    private:
        std::vector<double> values;
        size_t index = 0;
    };

    /** The VU needle: a damped spring driven by the rectified signal, 99 %
        after 300 ms with about 1 % overshoot. */
    struct Needle { double position = 0.0, velocity = 0.0; };

    static constexpr double histogramFloor = -70.0;

    double sampleRate;
    ChannelLevels now;
    std::array<Needle, 2> needles;
    int blockFrames, blockCount = 0;
    std::array<double, 2> blockSquares { 0.0, 0.0 };
    double blockWeighted = 0.0;
    BlockHistory squaresLeft { 30 }, squaresRight { 30 }, momentaryBlocks { 40 }, shortTermBlocks { 300 };
    std::array<KWeightingBiquad, 2> shelves, passes;
    /** Integrated: 400 ms blocks every 100 ms, counted per 0.1 LU. */
    std::vector<int> histogram;
    int blocksSinceGate = 0, blocksSeen = 0;
    std::array<double, 2> holdAge { 0.0, 0.0 };

    void finishBlock();
    double integratedLoudness() const;
    double gatedMean (int firstBin) const;
    static double loudness (double power);
};

/** The spectrum of one stereo point, as levels at `pointCount` frequencies
    spaced evenly on a logarithmic axis.

    Each point is the power in a band 1/24 octave wide (never narrower than
    three bins), so a sine reads its own peak level anywhere on the axis. Lows
    come from a long FFT (3 Hz steps) and highs from a short one, which follows
    drums and consonants; they cross over between 1.2 and 2.4 kHz. */
class ChannelSpectrum
{
public:
    static constexpr double lowestFrequency = 20.0, highestFrequency = 20000.0;
    /** dB per second the curve falls. */
    static constexpr double fall = 36.0;
    /** Seconds the peak curve stays, and dB per second it falls after that.
        The fall sets in over a second, so points that let go one after the
        other do not tear the curve. */
    static constexpr double holdTime = 3.0, holdFall = 10.0;

    static double frequencyAt (double fraction);

    ChannelSpectrum (double sampleRate, int pointCount);
    ~ChannelSpectrum();

    const std::vector<double>& levels() const { return now; }
    const std::vector<double>& holds() const { return held; }
    /** The peak curve stays until it is reset. */
    bool holdsForever = false;

    void reset();
    void resetHolds() { held = now; }
    void process (const std::vector<float>& left, const std::vector<float>& right, double seconds);

private:
    class Transform;
    std::vector<double> now, held, holdAges, shortShare, low, high;
    std::unique_ptr<Transform> longTransform, shortTransform;
};

/** Which signal the graph shows. */
enum class ChannelMeterSource { output, input };

struct ChannelMeterReading
{
    ChannelLevels input, output;
    std::vector<double> spectrum, holds;
    /** Which restart() it was measured after. */
    int generation = 0;
};

/** Measures the two captured points on its own thread while it is running. */
class ChannelMeterAnalyzer : private juce::Thread
{
public:
    static constexpr int pointCount = 560;

    ChannelMeterAnalyzer (const ChannelMeterCapture& input, const ChannelMeterCapture& output);
    ~ChannelMeterAnalyzer() override;

    /** A new channel or sample rate: everything measured so far belongs to
        another one. Returns the generation its readings will have. */
    int restart (double sampleRate);

    void start();
    void stop();

    void setSource (ChannelMeterSource wanted) { wantedSource.store (wanted); }
    void setHoldsForever (bool holds) { wantedHold.store (holds); }
    void resetInput() { inputReset.store (true); }
    void resetOutput() { outputReset.store (true); }
    void resetHolds() { holdsReset.store (true); }

    /** The newest reading, if there is one since the last call (message thread). */
    bool takeReading (ChannelMeterReading& reading);

    /** One step at `time` (seconds): the thread's work, called directly only by tests. */
    void measure (double time);

private:
    static constexpr double idleTime = 0.1;

    const ChannelMeterCapture& inputCapture;
    const ChannelMeterCapture& outputCapture;

    // Written by the message thread.
    std::atomic<int> wantedGeneration { 0 };
    std::atomic<double> wantedRate { 0.0 };
    std::atomic<ChannelMeterSource> wantedSource { ChannelMeterSource::output };
    std::atomic<bool> wantedHold { false }, inputReset { false }, outputReset { false }, holdsReset { false };

    // The measuring thread's.
    int generation = 0;
    double sampleRate = 0.0;
    std::unique_ptr<ChannelLevelDetector> inputDetector, outputDetector;
    std::unique_ptr<ChannelSpectrum> spectrum;
    ChannelMeterSource source = ChannelMeterSource::output;
    std::int64_t inputPosition = 0, outputPosition = 0;
    double lastUpdate = 0.0, lastAudio = 0.0;
    std::vector<float> left, right, outLeft, outRight;

    juce::CriticalSection readingLock;   // never taken by the audio thread
    ChannelMeterReading latest;
    bool hasReading = false;

    void run() override;
    void begin();
};
} // namespace mydaw
