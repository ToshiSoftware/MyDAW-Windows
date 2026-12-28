// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ChannelMeterAnalyzer.h"

#include <cmath>

namespace mydaw
{
namespace
{
constexpr double pi = juce::MathConstants<double>::pi;
}

// MARK: - Levels

ChannelLevelDetector::ChannelLevelDetector (double rate)
    : sampleRate (rate), blockFrames (std::max (1, (int) std::lround (rate / 100.0))), histogram (900, 0)
{
    for (size_t side = 0; side < 2; ++side)
    {
        shelves[side] = KWeightingBiquad::shelf (rate);
        passes[side] = KWeightingBiquad::highPass (rate);
    }
}

void ChannelLevelDetector::BlockHistory::append (double value)
{
    values[index] = value;
    index = (index + 1) % values.size();
}

double ChannelLevelDetector::BlockHistory::mean() const
{
    double sum = 0.0;
    for (const double v : values)
        sum += v;
    return sum / (double) values.size();
}

double ChannelLevelDetector::decibels (double amplitude)
{
    return amplitude > 1e-6 ? 20.0 * std::log10 (amplitude) : ChannelLevels::floor;
}

double ChannelLevelDetector::decibelsOfPower (double power)
{
    return power > 1e-12 ? 10.0 * std::log10 (power) : ChannelLevels::floor;
}

double ChannelLevelDetector::loudness (double power)
{
    return power > 1e-12 ? 10.0 * std::log10 (power) - 0.691 : ChannelLevels::floor;
}

void ChannelLevelDetector::resetMaxima()
{
    now.peakMax = now.vuMax = now.rmsMax = now.momentaryMax = now.integrated = ChannelLevels::floor;
    now.peakHold = now.peak;
    std::fill (histogram.begin(), histogram.end(), 0);
    blocksSinceGate = 0;
    blocksSeen = 0;
}

void ChannelLevelDetector::process (const std::vector<float>& left, const std::vector<float>& right)
{
    const auto frames = std::min (left.size(), right.size());
    if (frames == 0)
        return;
    constexpr double damping = 0.81, frequency = 13.4;
    constexpr double spring = frequency * frequency, friction = 2.0 * damping * frequency;
    const double dt = 1.0 / sampleRate;
    const std::vector<float>* sides[] { &left, &right };
    std::array<double, 2> peak { 0.0, 0.0 };
    for (size_t frame = 0; frame < frames; ++frame)
    {
        for (size_t side = 0; side < 2; ++side)
        {
            const float sample = (*sides[side])[frame];
            const double x = std::isfinite (sample) ? (double) sample : 0.0;
            const double size = std::abs (x);
            peak[side] = std::max (peak[side], size);
            auto& needle = needles[side];
            needle.velocity += (spring * (size - needle.position) - friction * needle.velocity) * dt;
            needle.position += needle.velocity * dt;
            blockSquares[side] += x * x;
            const double weighted = passes[side].process (shelves[side].process (x));
            blockWeighted += weighted * weighted;
        }
        if (++blockCount == blockFrames)
            finishBlock();
    }

    const double seconds = (double) frames * dt;
    double* bars[] { &now.peak.left, &now.peak.right };
    double* holds[] { &now.peakHold.left, &now.peakHold.right };
    double* vus[] { &now.vu.left, &now.vu.right };
    for (size_t side = 0; side < 2; ++side)
    {
        const double level = decibels (peak[side]);
        *bars[side] = std::max ({ level, *bars[side] - peakFall * seconds, ChannelLevels::floor });
        now.peakMax = std::max (now.peakMax, level);
        holdAge[side] += seconds;
        if (level >= *holds[side])
        {
            *holds[side] = level;
            holdAge[side] = 0.0;
        }
        else if (holdAge[side] > peakHoldTime)
            *holds[side] = *bars[side];
        // The mean of a rectified sine is 2/π of its peak.
        *vus[side] = decibels (std::max (0.0, needles[side].position) * pi / 2.0) - vuReference;
        now.vuMax = std::max (now.vuMax, *vus[side]);
    }
}

void ChannelLevelDetector::finishBlock()
{
    const double scale = 1.0 / (double) blockFrames;
    squaresLeft.append (blockSquares[0] * scale);
    squaresRight.append (blockSquares[1] * scale);
    momentaryBlocks.append (blockWeighted * scale);
    shortTermBlocks.append (blockWeighted * scale);
    blockCount = 0;
    blockSquares = { 0.0, 0.0 };
    blockWeighted = 0.0;

    now.rms = { decibelsOfPower (squaresLeft.mean()), decibelsOfPower (squaresRight.mean()) };
    now.rmsMax = std::max ({ now.rmsMax, now.rms.left, now.rms.right });
    now.momentary = loudness (momentaryBlocks.mean());
    now.momentaryMax = std::max (now.momentaryMax, now.momentary);
    now.shortTerm = loudness (shortTermBlocks.mean());

    ++blocksSeen;
    ++blocksSinceGate;
    // The first gating block needs its whole 400 ms.
    if (blocksSinceGate >= 10 && blocksSeen >= 40)
    {
        blocksSinceGate = 0;
        if (now.momentary > histogramFloor)
        {
            const int bin = (int) ((now.momentary - histogramFloor) * 10.0);
            ++histogram[(size_t) juce::jlimit (0, (int) histogram.size() - 1, bin)];
            now.integrated = integratedLoudness();
        }
    }
}

double ChannelLevelDetector::gatedMean (int firstBin) const
{
    double power = 0.0, count = 0.0;
    for (size_t bin = (size_t) std::max (0, firstBin); bin < histogram.size(); ++bin)
        if (histogram[bin] > 0)
        {
            power += histogram[bin] * std::pow (10.0, (histogramFloor + ((double) bin + 0.5) / 10.0 + 0.691) / 10.0);
            count += histogram[bin];
        }
    return count > 0.0 ? loudness (power / count) : ChannelLevels::floor;
}

/** BS.1770 gating over the histogram: -70 LUFS absolute (its floor) and 10 LU
    below the mean of what is left. */
double ChannelLevelDetector::integratedLoudness() const
{
    const double gate = gatedMean (0) - 10.0;
    return gatedMean ((int) std::ceil ((gate - histogramFloor) * 10.0));
}

// MARK: - Spectrum

/** One FFT size: the latest frames, windowed, and the weights that gather its
    bins into the bands. */
class ChannelSpectrum::Transform
{
public:
    Transform (int order, double sampleRate, const std::vector<double>& frequencies)
        : size ((size_t) 1 << order), fft (order), window (size), left (size, 0.0f), right (size, 0.0f), work (size * 2), power (size / 2)
    {
        double windowPower = 0.0;
        for (size_t i = 0; i < size; ++i)
        {
            window[i] = (float) (0.5 - 0.5 * std::cos (2.0 * pi * (double) i / (double) size));
            windowPower += (double) window[i] * (double) window[i];
        }
        // Summed over its bins, a sine of peak A gives A².
        scale = 4.0 / ((double) size * windowPower);
        const double binWidth = sampleRate / (double) size;
        const int last = (int) size / 2 - 1;
        for (const double frequency : frequencies)
        {
            // A raised cosine: `width` wide at half its height.
            Band band;
            const double width = std::max (frequency * (std::pow (2.0, 1.0 / 24.0) - 1.0), 3.0 * binWidth);
            const int from = std::max (1, (int) std::ceil ((frequency - width) / binWidth));
            const int to = std::min (last, (int) ((frequency + width) / binWidth));
            if (frequency < sampleRate / 2.0 && from <= to)
            {
                band.first = (size_t) from;
                double seen = 0.0;
                for (int bin = from; bin <= to; ++bin)
                {
                    const double weight = 0.5 + 0.5 * std::cos (pi * (bin * binWidth - frequency) / width);
                    band.weights.push_back (weight);
                    seen += weight * hannPower (bin - frequency / binWidth);
                }
                // What a sine at this frequency loses to the band's slopes is
                // given back, so it reads its own level.
                for (auto& weight : band.weights)
                    weight /= std::max (0.5, seen);
            }
            bands.push_back (std::move (band));
        }
    }

    void clear()
    {
        std::fill (left.begin(), left.end(), 0.0f);
        std::fill (right.begin(), right.end(), 0.0f);
    }

    void append (const std::vector<float>& newLeft, const std::vector<float>& newRight)
    {
        push (newLeft, left);
        push (newRight, right);
    }

    /** Mean power of the two sides: a mono sound reads its own level, and
        sides in opposite phase do not cancel. */
    void bandPowers (std::vector<double>& result)
    {
        std::fill (power.begin(), power.end(), 0.0);
        addPower (left);
        addPower (right);
        for (size_t i = 0; i < bands.size(); ++i)
        {
            double sum = 0.0;
            for (size_t k = 0; k < bands[i].weights.size(); ++k)
                sum += bands[i].weights[k] * power[bands[i].first + k];
            result[i] = sum * scale / 2.0;
        }
    }

private:
    struct Band
    {
        size_t first = 1;
        std::vector<double> weights;
    };

    size_t size;
    juce::dsp::FFT fft;
    std::vector<float> window, left, right, work;
    std::vector<double> power;
    std::vector<Band> bands;
    double scale = 1.0;

    /** The share of a sine's power in a bin `offset` bins away from it. */
    static double hannPower (double offset)
    {
        if (std::abs (offset) < 1e-6)
            return 1.0 / 1.5;
        if (std::abs (std::abs (offset) - 1.0) < 1e-6)
            return 0.25 / 1.5;
        const double lobe = std::sin (pi * offset) / (pi * offset * (1.0 - offset * offset));
        return lobe * lobe / 1.5;
    }

    void push (const std::vector<float>& added, std::vector<float>& buffer) const
    {
        const auto count = std::min (added.size(), size);
        std::move (buffer.begin() + (std::ptrdiff_t) count, buffer.end(), buffer.begin());
        std::copy (added.end() - (std::ptrdiff_t) count, added.end(), buffer.end() - (std::ptrdiff_t) count);
    }

    void addPower (const std::vector<float>& signal)
    {
        for (size_t i = 0; i < size; ++i)
            work[i] = signal[i] * window[i];
        std::fill (work.begin() + (std::ptrdiff_t) size, work.end(), 0.0f);
        fft.performRealOnlyForwardTransform (work.data(), true);
        for (size_t bin = 1; bin < size / 2; ++bin)
        {
            const double re = work[bin * 2], im = work[bin * 2 + 1];
            const double value = re * re + im * im;
            if (std::isfinite (value))
                power[bin] += value;
        }
    }
};

double ChannelSpectrum::frequencyAt (double fraction)
{
    return lowestFrequency * std::pow (highestFrequency / lowestFrequency, fraction);
}

ChannelSpectrum::ChannelSpectrum (double sampleRate, int pointCount)
    : now ((size_t) pointCount, ChannelLevels::floor), held (now), holdAges ((size_t) pointCount, 0.0),
      low ((size_t) pointCount, 0.0), high ((size_t) pointCount, 0.0)
{
    std::vector<double> frequencies;
    for (int i = 0; i < pointCount; ++i)
    {
        frequencies.push_back (frequencyAt ((double) i / (double) std::max (1, pointCount - 1)));
        shortShare.push_back (juce::jlimit (0.0, 1.0, std::log2 (frequencies.back() / 1200.0)));
    }
    // The same time and bin width at every sample rate.
    const int extra = std::max (0, (int) std::lround (std::log2 (sampleRate / 48000.0)));
    longTransform = std::make_unique<Transform> (14 + extra, sampleRate, frequencies);
    shortTransform = std::make_unique<Transform> (12 + extra, sampleRate, frequencies);
}

ChannelSpectrum::~ChannelSpectrum() = default;

void ChannelSpectrum::reset()
{
    std::fill (now.begin(), now.end(), ChannelLevels::floor);
    held = now;
    longTransform->clear();
    shortTransform->clear();
}

void ChannelSpectrum::process (const std::vector<float>& left, const std::vector<float>& right, double seconds)
{
    longTransform->append (left, right);
    shortTransform->append (left, right);
    longTransform->bandPowers (low);
    shortTransform->bandPowers (high);
    for (size_t i = 0; i < now.size(); ++i)
    {
        const double share = shortShare[i];
        const double level = ChannelLevelDetector::decibelsOfPower (low[i] * (1.0 - share) + high[i] * share);
        now[i] = std::max ({ level, now[i] - fall * seconds, ChannelLevels::floor });
        holdAges[i] += seconds;
        if (now[i] >= held[i])
        {
            held[i] = now[i];
            holdAges[i] = 0.0;
        }
        else if (! holdsForever && holdAges[i] > holdTime)
        {
            const double speed = holdFall * std::min (1.0, holdAges[i] - holdTime);
            held[i] = std::max (now[i], held[i] - speed * seconds);
        }
    }
}

// MARK: - Analyzer

ChannelMeterAnalyzer::ChannelMeterAnalyzer (const ChannelMeterCapture& input, const ChannelMeterCapture& output)
    : juce::Thread ("MyDAW Channel Meter"), inputCapture (input), outputCapture (output)
{
}

ChannelMeterAnalyzer::~ChannelMeterAnalyzer()
{
    stop();
}

int ChannelMeterAnalyzer::restart (double rate)
{
    wantedRate.store (rate > 0.0 ? rate : 48000.0);
    return wantedGeneration.fetch_add (1) + 1;
}

void ChannelMeterAnalyzer::start()
{
    if (! isThreadRunning())
        startThread (juce::Thread::Priority::normal);
}

void ChannelMeterAnalyzer::stop()
{
    stopThread (2000);
}

void ChannelMeterAnalyzer::run()
{
    while (! threadShouldExit())
    {
        measure (juce::Time::getMillisecondCounterHiRes() / 1000.0);
        wait (33);
    }
}

void ChannelMeterAnalyzer::begin()
{
    sampleRate = wantedRate.load();
    inputDetector = std::make_unique<ChannelLevelDetector> (sampleRate);
    outputDetector = std::make_unique<ChannelLevelDetector> (sampleRate);
    spectrum = std::make_unique<ChannelSpectrum> (sampleRate, pointCount);
    inputPosition = inputCapture.writtenFrames();
    outputPosition = outputCapture.writtenFrames();
    lastUpdate = 0.0;
    lastAudio = 0.0;
}

void ChannelMeterAnalyzer::measure (double time)
{
    const int wanted = wantedGeneration.load();
    if (wanted == 0)
        return;
    if (generation != wanted)
    {
        generation = wanted;
        begin();
    }
    if (const auto s = wantedSource.load(); s != source)
    {
        source = s;
        spectrum->reset();
    }
    spectrum->holdsForever = wantedHold.load();
    if (inputReset.exchange (false))
        inputDetector->resetMaxima();
    if (outputReset.exchange (false))
        outputDetector->resetMaxima();
    if (holdsReset.exchange (false))
        spectrum->resetHolds();

    const double elapsed = lastUpdate > 0.0 ? juce::jlimit (0.0, 0.5, time - lastUpdate) : 0.0;
    lastUpdate = time;
    inputCapture.read (inputPosition, left, right);
    outputCapture.read (outputPosition, outLeft, outRight);
    if (! left.empty() || ! outLeft.empty())
        lastAudio = time;
    else if (time - lastAudio > idleTime)
    {
        // The device is stopped: the meters fall instead of standing.
        left.assign ((size_t) (elapsed * sampleRate), 0.0f);
        right = outLeft = outRight = left;
    }
    inputDetector->process (left, right);
    outputDetector->process (outLeft, outRight);
    if (source == ChannelMeterSource::input)
        spectrum->process (left, right, elapsed);
    else
        spectrum->process (outLeft, outRight, elapsed);

    const juce::ScopedLock lock (readingLock);
    latest.input = inputDetector->levels();
    latest.output = outputDetector->levels();
    latest.spectrum = spectrum->levels();
    latest.holds = spectrum->holds();
    latest.generation = generation;
    hasReading = true;
}

bool ChannelMeterAnalyzer::takeReading (ChannelMeterReading& reading)
{
    const juce::ScopedLock lock (readingLock);
    if (! hasReading)
        return false;
    hasReading = false;
    std::swap (reading, latest);
    return true;
}
} // namespace mydaw
