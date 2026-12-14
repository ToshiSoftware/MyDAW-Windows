// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyTuner (TunerKernel.swift, TunerPitchDetector.swift, TunerDisplay.swift,
// TunerParameter.swift). The kernel passes the sound through and, while an
// editor asks for it, low-passes the mono sum, decimates it to about 12 kHz
// and keeps it in a ring; the pitch detection (YIN) runs on the message
// thread. MyDAW feeds it from a hardware input (the tuner window), not as an insert.

#pragma once

#include "MyFX.h"

#include <array>

namespace mydaw::fx
{
enum class TunerMode { chromatic = 0, guitar = 1 };
juce::String tunerModeName (TunerMode mode);

namespace TunerParameter
{
enum : int { calibration = 0, mode = 1, strobe = 2 };
const ParameterList& list();
} // namespace TunerParameter

/** A detected pitch as a note. */
struct TunerNote
{
    static constexpr int guitarStrings[6] = { 40, 45, 50, 55, 59, 64 };
    static constexpr double centsLow = -50.0, centsHigh = 50.0;

    int midiNote = 69;
    double cents = 0.0;
    std::optional<int> guitarString;   // 6 (low E) to 1 in Guitar mode

    /** "C", "C♯", … */
    juce::String name() const;
    int octave() const { return (int) std::floor ((double) midiNote / 12) - 1; }
    static std::optional<TunerNote> nearest (double frequency, double calibration, TunerMode mode);
};

/** 4th-order Butterworth low-pass ahead of the decimation. */
struct TunerLowPass
{
    struct Section
    {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
        Section() = default;
        Section (double cutoff, double sampleRate, double q);
        float process (float x) noexcept
        {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };
    Section first, second;
    TunerLowPass() = default;
    TunerLowPass (double cutoff, double sampleRate);
    void clear() { first.z1 = first.z2 = second.z1 = second.z2 = 0; }
    float process (float x) noexcept
    {
        const float y = second.process (first.process (x));
        return std::isfinite (y) ? y : 0.0f;
    }
};

class TunerKernel : public Kernel
{
public:
    static constexpr int ringCapacity = 8192;

    TunerKernel();
    void prepare (double sampleRate, int maximumFrames) override;
    void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                  int frames) noexcept override;
    double tailTime() const override { return 0.0; }

    /** Render thread: what process does, without the pass-through. */
    void analyze (const float* left, const float* right, int frames) noexcept;

    /** The editor sets this while it is on screen. */
    std::atomic<bool> isAnalyzing { false };
    double decimatedSampleRate() const noexcept { return rate.load(); }
    int writtenCount() const noexcept { return written.load (std::memory_order_acquire); }
    /** The newest count samples, oldest first; the write count they end at,
        or nullopt when not that many are there yet or the writer overran. */
    std::optional<int> copyLatest (int count, float* destination) const noexcept;
    void reset();

private:
    bool isPrepared = false;
    std::array<float, ringCapacity> ring {};
    std::atomic<int> written { 0 };
    std::atomic<double> rate { 0.0 };
    int factor = 4, phase = 0;
    TunerLowPass filter;
};

/** YIN pitch detection (not thread-safe: one per reader). */
class TunerPitchDetector
{
public:
    static constexpr double lowestFrequency = 30.0, highestFrequency = 1500.0;
    static constexpr float threshold = 0.12f, gate = 0.001f;

    explicit TunerPitchDetector (double sampleRate);
    const double sampleRate;
    const int windowSize, maximumLag;
    int inputSize() const { return windowSize + maximumLag + 1; }

    struct Result { double frequency = 0.0, confidence = 0.0; };
    std::optional<Result> detect (const float* samples, int count);

private:
    const int minimumLag;
    std::vector<float> difference, normalized;
    std::optional<int> localMinimum (int center) const;
    double interpolatedMinimum (int lag) const;
};

/** Reads the kernel's ring and detects whenever enough new samples arrived. */
class TunerAnalyzer
{
public:
    static constexpr double hopSeconds = 0.021;
    struct Update
    {
        enum class Kind { none, silence, pitch } kind = Kind::none;
        double frequency = 0.0;
    };

    explicit TunerAnalyzer (TunerKernel& k) : kernel (k) {}
    Update update();

private:
    TunerKernel& kernel;
    std::unique_ptr<TunerPitchDetector> detector;
    std::vector<float> buffer;
    int lastEnd = 0;
    std::optional<double> lastPitch, pendingOctave;
    double acceptingOctaveJumps (double frequency);
};

/** What the editor shows, advanced once per display frame. */
struct TunerDisplayState
{
    static constexpr double holdSeconds = 0.5, fadeSeconds = 0.5, needleTimeConstant = 0.08;
    static constexpr double inTuneCents = 2.0, strobeStripesPerCent = 0.1;

    std::optional<double> frequency;
    double needleCents = 0.0, brightness = 0.0, strobePhase = 0.0;
    bool isSounding = false;
    double silentSeconds = 0.0;
    std::optional<int> midiNote;

    std::optional<TunerNote> note (double calibration, TunerMode mode) const;
    bool isInTune() const { return frequency.has_value() && std::abs (needleCents) <= inTuneCents; }
    void advance (const TunerAnalyzer::Update& update, double calibration, TunerMode mode, double interval);
};
} // namespace mydaw::fx
