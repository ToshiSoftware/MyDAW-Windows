// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyChorusPan (ChorusPanKernel.swift, ChorusPanLFO.swift, ChorusPanParameter.swift).
// Chorus and Flanger share the modulated delay lines:
//
//     Chorus / Flanger: in L ─ line L ─┐ (LFO; the right one L.WID behind)
//                       in R ─ line R ─┴─ ST.WID ─ MIX with the input ─ out
//     Auto Pan:         in ─ equal-power gains from the pan LFO ─ out

#pragma once

#include "MyFX.h"

namespace mydaw::fx
{
/** Saved values; 1 belonged to a removed mode and opens as Chorus. */
enum class ChorusPanMode { chorus = 0, flanger = 2, autoPan = 3 };
juce::String chorusPanModeName (ChorusPanMode mode);
/** The MODE parameter's value names by raw value (1 shows as Chorus Pedal). */
juce::StringArray chorusPanModeValueNames();

enum class ChorusPanWave { sine = 0, triangle = 1, saw = 2, square = 3 };
constexpr int chorusPanWaveCount = 4;
juce::String chorusPanWaveName (ChorusPanWave wave);

namespace ChorusPanParameter
{
enum : int
{
    mode = 0,
    chorusDelay = 10, chorusDepth = 11, chorusLFOType = 12, chorusSpeed = 13, chorusLFOWidth = 14,
    chorusStereoWidth = 15, chorusMix = 16,
    flangerDelay = 30, flangerDepth = 31, flangerFeedback = 32, flangerLFOType = 33, flangerSpeed = 34,
    flangerLFOWidth = 35, flangerStereoWidth = 36, flangerMix = 37,
    panType = 40, panSpeed = 41, panWidth = 42, panSync = 43, panSyncNote = 44, panSyncType = 45
};
const ParameterList& list();
/** The mode a parameter belongs to (nullopt: MODE itself). */
std::optional<ChorusPanMode> modeOf (int address);
bool isLogarithmic (int address);
} // namespace ChorusPanParameter

struct ChorusPanLFO
{
    double phase = 0.0, speed = 1.0, speedCoefficient = 0.0, sampleRate = 48000.0;

    ChorusPanLFO() = default;
    ChorusPanLFO (double rate, double startSpeed, double smoothingSeconds);
    void reset (double newSpeed) { phase = 0.0; speed = newSpeed; }
    void jump (double newSpeed) { speed = newSpeed; }
    void lock (double newPhase, double newSpeed) { phase = newPhase; speed = newSpeed; }
    void advance (double targetSpeed) noexcept
    {
        speed += (targetSpeed - speed) * speedCoefficient;
        phase += speed / sampleRate;
        if (phase >= 1.0)
            phase -= 1.0;
    }
    static float value (ChorusPanWave wave, double phase) noexcept;
};

struct ChorusPanCornerSmoother
{
    static constexpr double squareSeconds = 0.010;
    float first = 0.0f, second = 0.0f, coefficient = 1.0f, squareCoefficient = 1.0f;

    ChorusPanCornerSmoother() = default;
    ChorusPanCornerSmoother (double sampleRate, double seconds);
    void reset (float value) { first = second = value; }
    float process (float value, ChorusPanWave wave) noexcept
    {
        const float c = wave == ChorusPanWave::square ? squareCoefficient : coefficient;
        first += (value - first) * c;
        second += (first - second) * c;
        return second;
    }
};

class ChorusPanKernel : public Kernel
{
public:
    static constexpr double maximumDelaySeconds = 0.060;

    ChorusPanKernel();
    void prepare (double sampleRate, int maximumFrames) override;
    void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                  int frames) noexcept override;
    double tailTime() const override;
    Tempo* tempo() override { return &hostTempo; }

    /** The SPEED lamp's LFO: its phase (0 ..< 1) and waveform. */
    std::pair<double, ChorusPanWave> lamp() const;
    /** Auto Pan's SPEED in Hz: the fader, or with SYNC one cycle per note length. */
    double panSpeed() const;
    ChorusPanMode targetMode() const;
    void reset();

private:
    struct Settings
    {
        float delaySamples = 0.0f, depth = 0.0f, feedback = 0.0f;
        ChorusPanWave wave = ChorusPanWave::triangle;
        double speed = 1.0;
        float lfoWidth = 0.0f, stereoWidth = 0.0f, mix = 0.0f, panWidth = 0.0f;
    };

    bool isPrepared = false;
    double sampleRate = 48000.0;
    Tempo hostTempo;
    int lockedRenderCount = -1;
    std::atomic<float> lampPhase { 0.0f }, lampWave { 0.0f };

    std::vector<float> left { 0.0f }, right { 0.0f };
    int size = 1, mask = 0, writeIndex = 0;

    ChorusPanMode mode = ChorusPanMode::chorus;
    float gate = 1.0f, gateStep = 1.0f, smoothing = 0.0f;
    ChorusPanLFO modulationLFO, panLFO;
    ChorusPanCornerSmoother cornerLeft, cornerRight, panCorner;
    float delayGlide = 0.0f, delaySamples = 0.0f, depth = 0.0f, feedback = 0.0f, lfoWidth = 0.0f,
          stereoWidth = 0.0f, mix = 0.0f, panWidth = 0.0f;

    void enter (const Settings& settings);
    void lockPanLFOToSong();
    ChorusPanWave wave (int address) const;
    float samples (float milliseconds) const { return (float) ((double) milliseconds / 1000 * sampleRate); }
    Settings settings (ChorusPanMode m) const;
};
} // namespace mydaw::fx
