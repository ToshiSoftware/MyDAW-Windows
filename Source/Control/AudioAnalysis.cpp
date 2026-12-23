// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "AudioAnalysis.h"
#include "ControlProtocol.h"

#include <cmath>

namespace mydaw::control
{
namespace
{
/** Two biquads per channel: the K-weighting high shelf and high pass. */
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    double process (double x)
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    static Biquad shelf (double sampleRate)
    {
        const double f0 = 1681.974450955533, gain = 3.999843853973347, q = 0.7071752369554196;
        const double k = std::tan (juce::MathConstants<double>::pi * f0 / sampleRate);
        const double vh = std::pow (10.0, gain / 20.0);
        const double vb = std::pow (vh, 0.4996667741545416);
        const double a0 = 1.0 + k / q + k * k;
        Biquad b;
        b.b0 = (vh + vb * k / q + k * k) / a0;
        b.b1 = 2.0 * (k * k - vh) / a0;
        b.b2 = (vh - vb * k / q + k * k) / a0;
        b.a1 = 2.0 * (k * k - 1.0) / a0;
        b.a2 = (1.0 - k / q + k * k) / a0;
        return b;
    }

    static Biquad highPass (double sampleRate)
    {
        const double f0 = 38.13547087602444, q = 0.5003270373238773;
        const double k = std::tan (juce::MathConstants<double>::pi * f0 / sampleRate);
        const double a0 = 1.0 + k / q + k * k;
        Biquad b;
        b.b0 = 1.0 / a0;
        b.b1 = -2.0 / a0;
        b.b2 = 1.0 / a0;
        b.a1 = 2.0 * (k * k - 1.0) / a0;
        b.a2 = (1.0 - k / q + k * k) / a0;
        return b;
    }
};

double lufs (double power)
{
    return power > 0 ? -0.691 + 10.0 * std::log10 (power) : -std::numeric_limits<double>::infinity();
}

juce::var level (double value)
{
    if (! std::isfinite (value))
        return "-inf";
    return std::round (value * 10.0) / 10.0;
}
} // namespace

juce::var AudioAnalysis::json() const
{
    auto list = arr();
    for (size_t i = 0; i < silences.size() && i < 50; ++i)
        append (list, obj ({ { "startSec", std::round (silences[i].first * 100.0) / 100.0 },
                             { "endSec", std::round (silences[i].second * 100.0) / 100.0 } }));
    auto entry = obj ({
        { "durationSec", std::round (durationSec * 1000.0) / 1000.0 },
        { "sampleRate", sampleRate },
        { "channels", channels },
        { "peakDBFS", level (peakDB) },
        { "rmsDBFS", level (rmsDB) },
        { "integratedLUFS", level (integratedLUFS) },
        { "shortTermMaxLUFS", level (shortTermMaxLUFS) },
        { "silences", list } });
    if (loudnessRangeLU)
        set (entry, "loudnessRangeLU", level (*loudnessRangeLU));
    return entry;
}

std::optional<AudioAnalysis> AudioAnalysis::analyze (const juce::File& file, double start, std::optional<double> duration,
                                                     juce::String& error)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
    {
        error = "Could not read " + file.getFileName() + ".";
        return std::nullopt;
    }
    const double sampleRate = reader->sampleRate;
    const int channels = (int) reader->numChannels;
    if (sampleRate <= 0 || channels <= 0)
    {
        error = "Could not read " + file.getFileName() + ".";
        return std::nullopt;
    }
    const auto startFrame = (juce::int64) (std::max (0.0, start) * sampleRate);
    if (startFrame >= reader->lengthInSamples)
    {
        error = "The range starts after the end of the file.";
        return std::nullopt;
    }
    const auto available = reader->lengthInSamples - startFrame;
    const auto total = duration ? std::min (available, (juce::int64) (std::max (0.0, *duration) * sampleRate)) : available;

    std::vector<Biquad> shelves, passes;
    for (int c = 0; c < channels; ++c)
    {
        shelves.push_back (Biquad::shelf (sampleRate));
        passes.push_back (Biquad::highPass (sampleRate));
    }
    // Mean square of the K-weighted signal per 100 ms step (channels summed with weight 1).
    const int stepFrames = std::max (1, (int) (sampleRate / 10));
    std::vector<double> stepPowers;
    double stepSum = 0.0;
    int stepCount = 0;
    double peak = 0.0, squareSum = 0.0;
    // Silence: windows of 50 ms below -60 dBFS.
    const int silenceWindow = std::max (1, (int) (sampleRate / 20));
    double windowPeak = 0.0;
    int windowCount = 0;
    std::vector<bool> silentWindows;

    constexpr int capacity = 65536;
    juce::AudioBuffer<float> buffer (channels, capacity);
    juce::int64 position = startFrame, remaining = total;
    while (remaining > 0)
    {
        const int frames = (int) std::min ((juce::int64) capacity, remaining);
        if (! reader->read (&buffer, 0, frames, position, true, true))
        {
            error = "Could not read " + file.getFileName() + ".";
            return std::nullopt;
        }
        for (int frame = 0; frame < frames; ++frame)
        {
            double weighted = 0.0, framePeak = 0.0;
            for (int c = 0; c < channels; ++c)
            {
                const double x = buffer.getSample (c, frame);
                framePeak = std::max (framePeak, std::abs (x));
                squareSum += x * x;
                const double y = passes[(size_t) c].process (shelves[(size_t) c].process (x));
                weighted += y * y;
            }
            peak = std::max (peak, framePeak);
            stepSum += weighted;
            if (++stepCount == stepFrames)
            {
                stepPowers.push_back (stepSum / stepFrames);
                stepSum = 0.0;
                stepCount = 0;
            }
            windowPeak = std::max (windowPeak, framePeak);
            if (++windowCount == silenceWindow)
            {
                silentWindows.push_back (windowPeak < 0.001);
                windowPeak = 0.0;
                windowCount = 0;
            }
        }
        position += frames;
        remaining -= frames;
    }

    auto blocks = [&] (size_t steps)
    {
        std::vector<double> result;
        if (stepPowers.size() < steps)
            return result;
        for (size_t i = 0; i + steps <= stepPowers.size(); ++i)
        {
            double sum = 0.0;
            for (size_t j = i; j < i + steps; ++j)
                sum += stepPowers[j];
            result.push_back (sum / (double) steps);
        }
        return result;
    };
    auto mean = [] (const std::vector<double>& values)
    {
        double sum = 0.0;
        for (auto v : values)
            sum += v;
        return values.empty() ? 0.0 : sum / (double) values.size();
    };
    const double minusInfinity = -std::numeric_limits<double>::infinity();

    // Integrated: 400 ms blocks every 100 ms, gated.
    std::vector<double> absolute;
    for (auto power : blocks (4))
        if (lufs (power) > -70.0)
            absolute.push_back (power);
    double integrated = minusInfinity;
    if (! absolute.empty())
    {
        const double relativeGate = lufs (mean (absolute)) - 10.0;
        std::vector<double> gated;
        for (auto power : absolute)
            if (lufs (power) > relativeGate)
                gated.push_back (power);
        if (! gated.empty())
            integrated = lufs (mean (gated));
    }
    // Short-term: 3 s windows.
    const auto shortTerm = blocks (30);
    double shortTermMax = shortTerm.empty() ? integrated : minusInfinity;
    for (auto power : shortTerm)
        shortTermMax = std::max (shortTermMax, lufs (power));
    // Loudness range (EBU Tech 3342): short-term values gated at -70 and -20 LU, 10th to 95th percentile.
    std::optional<double> range;
    std::vector<double> shortAbsolute;
    for (auto power : shortTerm)
        if (lufs (power) > -70.0)
            shortAbsolute.push_back (power);
    if (shortAbsolute.size() >= 2)
    {
        const double gate = lufs (mean (shortAbsolute)) - 20.0;
        std::vector<double> values;
        for (auto power : shortAbsolute)
            if (lufs (power) > gate)
                values.push_back (lufs (power));
        std::sort (values.begin(), values.end());
        if (values.size() >= 2)
        {
            const auto last = (double) (values.size() - 1);
            range = values[(size_t) (last * 0.95)] - values[(size_t) (last * 0.10)];
        }
    }
    // Silences of at least 0.5 s.
    AudioAnalysis result;
    const double windowSec = silenceWindow / sampleRate;
    std::optional<size_t> runStart;
    silentWindows.push_back (false);
    for (size_t i = 0; i < silentWindows.size(); ++i)
    {
        if (silentWindows[i] && ! runStart)
            runStart = i;
        if (! silentWindows[i] && runStart)
        {
            if ((double) (i - *runStart) * windowSec >= 0.5)
                result.silences.emplace_back (start + (double) *runStart * windowSec, start + (double) i * windowSec);
            runStart.reset();
        }
    }
    const double frameTotal = (double) total;
    const double rms = frameTotal > 0 ? std::sqrt (squareSum / (frameTotal * channels)) : 0.0;
    result.durationSec = frameTotal / sampleRate;
    result.sampleRate = sampleRate;
    result.channels = channels;
    result.peakDB = peak > 0 ? 20.0 * std::log10 (peak) : minusInfinity;
    result.rmsDB = rms > 0 ? 20.0 * std::log10 (rms) : minusInfinity;
    result.integratedLUFS = integrated;
    result.shortTermMaxLUFS = shortTermMax;
    result.loudnessRangeLU = range;
    return result;
}
} // namespace mydaw::control
