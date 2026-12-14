// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyChannelStrip (ChannelStripKernel.swift, ChannelStripEQ.swift,
// ChannelStripCompressor.swift, ChannelStripAnalyzer.swift, ChannelStripParameter.swift):
//
//     input ─ EQ ⇄ COMP (either order) ─ output gain ─ output
//                └ spectrum tap (EQ output)
//
// Parts that leave the sound unchanged are not computed; with everything flat
// the output is the input, bit for bit.

#pragma once

#include "MyFX.h"

#include <array>

namespace mydaw::fx
{
enum class ChannelStripFilterType { lowCut = 0, lowShelf = 1, bell = 2, highShelf = 3, highCut = 4 };
constexpr int channelStripFilterTypeCount = 5;
juce::String channelStripFilterTypeName (ChannelStripFilterType type);
inline bool isCut (ChannelStripFilterType t) { return t == ChannelStripFilterType::lowCut || t == ChannelStripFilterType::highCut; }

enum class ChannelStripOrder { eqFirst = 0, compFirst = 1 };
juce::String channelStripOrderName (ChannelStripOrder order);

/** A band's settings by offset from its base (10 × band). */
enum class ChannelStripBandField { on = 0, type = 1, frequency = 2, gain = 3, q = 4, slope = 5 };

namespace ChannelStripParameter
{
constexpr int bandCount = 4;
enum : int
{
    eqOn = 90,
    compOn = 100, compThreshold = 101, compRatio = 102, compKnee = 103, compAttack = 104, compRelease = 105,
    compMakeup = 106, compAutoMakeup = 107, compLink = 108, compMix = 109,
    outputGain = 200, order = 201
};
/** The address of field of band index (0-based). */
constexpr int band (int index, ChannelStripBandField field) { return index * 10 + (int) field; }
const ParameterList& list();
bool isStepped (int address);
} // namespace ChannelStripParameter

/** One normalised biquad section (a0 = 1). */
struct ChannelStripBiquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double decibels (double frequency, double sampleRate) const;
};

/** A band's filter: one section, or two for a 24 dB/oct cut. */
struct ChannelStripFilterDesign
{
    ChannelStripBiquad first;
    std::optional<ChannelStripBiquad> second;

    ChannelStripFilterDesign() = default;
    ChannelStripFilterDesign (ChannelStripFilterType type, bool steep, double frequency, double gain, double q,
                              double sampleRate);
    double decibels (double frequency, double sampleRate) const;
};

struct ChannelStripBandShape
{
    bool isOn = false;
    ChannelStripFilterType type = ChannelStripFilterType::bell;
    bool steep = false;

    bool operator== (const ChannelStripBandShape& o) const { return isOn == o.isOn && type == o.type && steep == o.steep; }
    bool operator!= (const ChannelStripBandShape& o) const { return ! (*this == o); }
    bool isAudible (double gain) const { return isOn && (isCut (type) || gain != 0.0); }
};

/** The compressor's static curve (soft knee). */
namespace ChannelStripCompressorCurve
{
inline float output (float x, float threshold, float ratio, float knee) noexcept
{
    const float slope = 1 / ratio - 1;
    const float overshoot = x - threshold;
    if (2 * overshoot < -knee)
        return x;
    if (knee > 0 && 2 * std::abs (overshoot) <= knee)
    {
        const float into = overshoot + knee / 2;
        return x + slope * into * into / (2 * knee);
    }
    return threshold + overshoot / ratio;
}
inline float autoMakeup (float threshold, float ratio) { return -threshold * (1 - 1 / ratio) / 2; }
} // namespace ChannelStripCompressorCurve

/** The EQ output for the spectrum display (the render thread writes, the editor copies). */
class ChannelStripAnalysisRing
{
public:
    static constexpr int capacity = 8192;
    void write (const float* left, const float* right, int count) noexcept;
    void copyLatest (float* destination, int count) const noexcept;

private:
    std::array<float, capacity> samples {};
    std::atomic<int> writePosition { 0 };
};

struct ChannelStripReadings
{
    float reduction = 0.0f;   // deepest gain reduction, dB (≤ 0)
    float detector = 0.0f;    // highest level entering the detector (linear)
    int activeBands = 0;      // bit n: band n+1 is being computed
};

class ChannelStripKernel : public Kernel
{
public:
    ChannelStripKernel();
    ~ChannelStripKernel() override;
    void prepare (double sampleRate, int maximumFrames) override;
    void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                  int frames) noexcept override;
    double tailTime() const override { return 0.0; }

    double currentSampleRate() const { return sampleRate; }
    /** Since the last call. */
    ChannelStripReadings takeReadings() noexcept;
    /** Whether the EQ output is written for the spectrum (only while an editor shows it). */
    std::atomic<bool> isAnalysing { false };
    ChannelStripAnalysisRing analysis;
    void reset();

private:
    struct Band;
    struct Compressor;
    struct BandSettings
    {
        ChannelStripBandShape shape;
        double frequency = 1000.0, gain = 0.0, q = 1.0;
    };
    struct CompressorSettings
    {
        bool isOn = false;
        float threshold = 0, ratio = 1, knee = 0, attackSeconds = 0, releaseSeconds = 0, makeup = 0;
        bool isLinked = true;
        float mix = 1;
    };

    double sampleRate = 48000.0;
    bool isPrepared = false;
    std::atomic<float> readReduction { 0.0f }, readDetector { 0.0f };
    std::atomic<int> readActive { 0 };
    std::vector<std::unique_ptr<Band>> bands;
    std::array<BandSettings, ChannelStripParameter::bandCount> bandSettings {};
    std::unique_ptr<Compressor> compressor;
    ChannelStripOrder order = ChannelStripOrder::eqFirst;
    float gate = 1.0f, gateStep = 0.0f, outputGain = 1.0f, smoothing = 0.0f;

    ChannelStripOrder targetOrder() const;
    BandSettings bandTargets (int index) const;
    CompressorSettings compressorSettings() const;
    void applyOutput (float* left, float* right, int count, float gainTarget, ChannelStripOrder wantedOrder) noexcept;
};
} // namespace mydaw::fx
