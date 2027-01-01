// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "BasePitch.h"
#include "../BuiltIn/MyTuner.h"

#include <algorithm>
#include <cmath>

namespace mydaw::BasePitch
{
namespace
{
constexpr double longestSpacing = 0.25;
constexpr int mostSections = 100;
/** Quieter than the loudest section by this (-40 dB) counts as silence. */
constexpr float quiet = 0.01f;

struct Section
{
    float level = 0.0f;
    std::optional<double> frequency;
};

/** In order; none when fewer than half of the sections with sound have one. */
std::vector<double> pitchesOf (const std::vector<Section>& sections)
{
    float loudest = 0.0f;
    for (const auto& s : sections)
        loudest = std::max (loudest, s.level);
    if (! (loudest > 0.0f))
        return {};
    std::vector<double> pitches;
    size_t heard = 0;
    for (const auto& s : sections)
    {
        if (s.level < std::max (fx::TunerPitchDetector::gate, loudest * quiet))
            continue;
        ++heard;
        if (s.frequency)
            pitches.push_back (*s.frequency);
    }
    if (pitches.size() * 2 < heard)
        return {};
    std::sort (pitches.begin(), pitches.end());
    return pitches;
}

/** A windowed sinc that lets through up to about 4 kHz. */
std::vector<float> lowPass (int factor)
{
    if (factor <= 1)
        return { 1.0f };
    const int count = 16 * factor + 1;
    std::vector<double> taps ((size_t) count);
    double sum = 0.0;
    for (int i = 0; i < count; ++i)
    {
        constexpr double pi = juce::MathConstants<double>::pi;
        const double x = (double) (i - count / 2) * 0.7 / (double) factor;
        const double sinc = x == 0.0 ? 1.0 : std::sin (pi * x) / (pi * x);
        taps[(size_t) i] = sinc * (0.5 - 0.5 * std::cos (2.0 * pi * (double) i / (double) (count - 1)));
        sum += taps[(size_t) i];
    }
    std::vector<float> result;
    for (const double tap : taps)
        result.push_back ((float) (tap / sum));
    return result;
}

bool addSections (juce::AudioFormatReader& file, double start, double duration, double spacing, std::vector<Section>& sections)
{
    const double rate = file.sampleRate;
    // The detector works at about 12 kHz.
    const int factor = std::max (1, (int) std::lround (rate / 12000.0));
    fx::TunerPitchDetector detector (rate / (double) factor);
    const auto filter = lowPass (factor);
    const int frames = detector.inputSize() * factor + (int) filter.size();
    auto frameAt = [&] (double seconds) { return (juce::int64) std::llround (juce::jlimit (0.0, 1.0e15, seconds * rate)); };
    const auto first = frameAt (start);
    const auto last = std::min (file.lengthInSamples, frameAt (start + duration)) - frames;
    if (first > last)
        return true;
    const double step = std::max (spacing * rate, (double) (last - first) / (double) mostSections);

    juce::AudioBuffer<float> buffer ((int) file.numChannels, frames);
    std::vector<float> mono ((size_t) frames), reduced ((size_t) detector.inputSize());
    const int steps = (int) std::floor ((double) (last - first) / step + 1e-9);
    for (int index = 0; index <= steps; ++index)
    {
        const auto position = std::min (last, (juce::int64) ((double) first + (double) index * step));
        if (! file.read (buffer.getArrayOfWritePointers(), buffer.getNumChannels(), position, frames))
            return false;
        std::fill (mono.begin(), mono.end(), 0.0f);
        for (int c = 0; c < buffer.getNumChannels(); ++c)
            juce::FloatVectorOperations::add (mono.data(), buffer.getReadPointer (c), frames);
        double power = 0.0;
        for (size_t i = 0; i < reduced.size(); ++i)
        {
            const float* x = mono.data() + i * (size_t) factor;
            float sum = 0.0f;
            for (size_t tap = 0; tap < filter.size(); ++tap)
                sum += x[tap] * filter[tap];
            reduced[i] = sum;
            power += (double) sum * sum;
        }
        Section section;
        section.level = (float) std::sqrt (power / (double) reduced.size());
        if (const auto found = detector.detect (reduced.data(), (int) reduced.size()))
            section.frequency = found->frequency;
        sections.push_back (section);
    }
    return true;
}
} // namespace

bool find (const std::vector<juce::AudioFormatReader*>& files, double start, double duration, std::optional<double>& frequency)
{
    std::vector<Section> sections;
    for (auto* file : files)
        if (! addSections (*file, start, duration, longestSpacing, sections))
            return false;
    const auto pitches = pitchesOf (sections);
    frequency = pitches.empty() ? std::nullopt : std::optional<double> (pitches[pitches.size() / 2]);
    return true;
}

std::optional<double> steadyPitch (const juce::File& file, double start, double duration)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    std::vector<Section> sections;
    if (reader == nullptr || ! (reader->sampleRate >= 1000.0 && reader->sampleRate <= 1.0e6) || reader->numChannels < 1
        || ! addSections (*reader, start, duration, 0.04, sections))
        return std::nullopt;
    const auto pitches = pitchesOf (sections);
    if (pitches.empty() || ! (pitches[pitches.size() * 3 / 4] / pitches[pitches.size() / 4] < std::pow (2.0, 1.5 / 12.0)))
        return std::nullopt;
    return pitches[pitches.size() / 2];
}
} // namespace mydaw::BasePitch
