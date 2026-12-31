// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "WaveformCache.h"

namespace mydaw
{
namespace
{
juce::int16 lowValue (float v)
{
    return (juce::int16) juce::jlimit (-32767.0f, 32767.0f, std::floor (v * 32767.0f));
}

juce::int16 highValue (float v)
{
    return (juce::int16) juce::jlimit (-32767.0f, 32767.0f, std::ceil (v * 32767.0f));
}

juce::AudioFormatManager& formats()
{
    struct Formats : juce::AudioFormatManager
    {
        Formats() { registerBasicFormats(); }
    };
    static Formats manager;
    return manager;
}
} // namespace

std::shared_ptr<const WaveformPeaks> WaveformPeaks::compute (const juce::File& file)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (file));
    if (reader == nullptr || reader->numChannels == 0 || reader->sampleRate <= 0.0)
        return nullptr;

    auto result = std::make_shared<WaveformPeaks>();
    const int channels = (int) reader->numChannels;
    const auto length = reader->lengthInSamples;
    result->sampleRate = reader->sampleRate;
    result->duration = (double) length / reader->sampleRate;
    result->numChannels = channels;
    result->coarse.samplesPerPeak = samplesPerPeak;
    result->fine.samplesPerPeak = fineSamplesPerPeak;
    result->coarse.channels.resize ((size_t) channels);
    result->fine.channels.resize ((size_t) channels);
    const auto expectedFine = (size_t) (length / fineSamplesPerPeak + 1) * 2;
    for (auto& c : result->fine.channels)
        c.reserve (expectedFine);

    constexpr int finePerCoarse = samplesPerPeak / fineSamplesPerPeak;
    const int bufferFrames = samplesPerPeak * 128;   // whole coarse peaks per read
    juce::AudioBuffer<float> buffer (channels, bufferFrames);

    std::vector<float> coarseMin ((size_t) channels, std::numeric_limits<float>::infinity());
    std::vector<float> coarseMax ((size_t) channels, -std::numeric_limits<float>::infinity());
    float coarseCombinedMin = std::numeric_limits<float>::infinity();
    float coarseCombinedMax = -std::numeric_limits<float>::infinity();
    int finesInCoarse = 0;
    const float channelScale = 1.0f / (float) channels;
    auto& fineCombined = result->fine.combined;

    auto flushCoarse = [&]
    {
        if (finesInCoarse == 0)
            return;
        for (int ch = 0; ch < channels; ++ch)
        {
            auto& c = result->coarse.channels[(size_t) ch];
            c.push_back (lowValue (coarseMin[(size_t) ch]));
            c.push_back (highValue (coarseMax[(size_t) ch]));
            coarseMin[(size_t) ch] = std::numeric_limits<float>::infinity();
            coarseMax[(size_t) ch] = -std::numeric_limits<float>::infinity();
        }
        result->coarse.combined.push_back (lowValue (coarseCombinedMin));
        result->coarse.combined.push_back (highValue (coarseCombinedMax));
        coarseCombinedMin = std::numeric_limits<float>::infinity();
        coarseCombinedMax = -std::numeric_limits<float>::infinity();
        finesInCoarse = 0;
    };

    for (juce::int64 position = 0; position < length;)
    {
        const int frames = (int) std::min<juce::int64> (bufferFrames, length - position);
        if (! reader->read (&buffer, 0, frames, position, true, true))
            break;
        for (int i = 0; i < frames; i += fineSamplesPerPeak)
        {
            const int end = std::min (i + fineSamplesPerPeak, frames);
            for (int ch = 0; ch < channels; ++ch)
            {
                const auto range = juce::FloatVectorOperations::findMinAndMax (buffer.getReadPointer (ch, i), end - i);
                auto& f = result->fine.channels[(size_t) ch];
                f.push_back (lowValue (range.getStart()));
                f.push_back (highValue (range.getEnd()));
                coarseMin[(size_t) ch] = std::min (coarseMin[(size_t) ch], range.getStart());
                coarseMax[(size_t) ch] = std::max (coarseMax[(size_t) ch], range.getEnd());
            }
            float low, high;
            if (channels == 1)
            {
                const auto range = juce::FloatVectorOperations::findMinAndMax (buffer.getReadPointer (0, i), end - i);
                low = range.getStart();
                high = range.getEnd();
            }
            else
            {
                low = std::numeric_limits<float>::infinity();
                high = -std::numeric_limits<float>::infinity();
                for (int s = i; s < end; ++s)
                {
                    float sum = 0.0f;
                    for (int ch = 0; ch < channels; ++ch)
                        sum += buffer.getSample (ch, s);
                    const float v = sum * channelScale;
                    low = std::min (low, v);
                    high = std::max (high, v);
                }
                fineCombined.push_back (lowValue (low));
                fineCombined.push_back (highValue (high));
            }
            coarseCombinedMin = std::min (coarseCombinedMin, low);
            coarseCombinedMax = std::max (coarseCombinedMax, high);
            if (++finesInCoarse == finePerCoarse)
                flushCoarse();
        }
        position += frames;
    }
    flushCoarse();
    if (channels == 1)
        fineCombined = result->fine.channels[0];   // a mono file's average is its only channel
    return result;
}

//==============================================================================
WaveformCache& WaveformCache::instance()
{
    static WaveformCache cache;
    return cache;
}

WaveformCache::WaveformCache() = default;

WaveformCache::~WaveformCache()
{
    shutdown();
}

void WaveformCache::shutdown()
{
    pool.removeAllJobs (true, 5000);
}

juce::String WaveformCache::keyFor (const juce::File& file)
{
    // A changed file gets a new key.
    return file.getFullPathName() + "|" + juce::String (file.getSize()) + "|"
         + juce::String (file.getLastModificationTime().toMilliseconds());
}

std::shared_ptr<const WaveformPeaks> WaveformCache::peaks (const juce::File& file)
{
    if (! file.existsAsFile())
        return nullptr;
    const auto key = keyFor (file);
    auto& entry = entries[key];
    if (entry.peaks != nullptr || entry.loading || entry.failed)
        return entry.peaks;

    entry.loading = true;
    // A new or changed file: samples read before are not its own.
    auto& sampleEntry = sampleEntries[file.getFullPathName()];
    sampleEntry.windows.clear();
    sampleEntry.pending.clear();
    ++sampleEntry.generation;

    pool.addJob ([this, file, key]
    {
        std::shared_ptr<const WaveformPeaks> computed;
        try
        {
            computed = WaveformPeaks::compute (file);
        }
        catch (...)   // out of memory: no waveform, and the pool goes on
        {
        }
        juce::MessageManager::callAsync ([this, key, computed]
        {
            auto& e = entries[key];
            e.loading = false;
            e.peaks = computed;
            e.failed = computed == nullptr;
            sendChangeMessage();
        });
    });
    return nullptr;
}

std::shared_ptr<const WaveformSampleWindow> WaveformCache::samples (const juce::File& file, juce::int64 start, juce::int64 end)
{
    auto& entry = sampleEntries[file.getFullPathName()];
    const auto count = end - start;
    const auto window = entry.windows.find (start, end, juce::Time::currentTimeMillis());
    if (count <= 0 || count > maximumSampleRequest || WaveformSampleWindows::covers (window, start, end))
        return window;
    if (std::any_of (entry.pending.begin(), entry.pending.end(), [&] (const auto& range) { return range.contains (juce::Range<juce::int64> (start, end)); }))
        return window;

    // A margin on each side for scrolling.
    const auto loadStart = std::max<juce::int64> (0, start - count);
    const auto loadEnd = end + count;
    entry.pending.push_back ({ loadStart, loadEnd });
    const int generation = entry.generation;
    const auto path = file.getFullPathName();
    pool.addJob ([this, file, path, loadStart, loadEnd, generation]
    {
        std::shared_ptr<const WaveformSampleWindow> loaded;
        try
        {
            loaded = readSamples (file, loadStart, loadEnd);
        }
        catch (...)
        {
        }
        juce::MessageManager::callAsync ([this, path, loadStart, loadEnd, generation, loaded]
        {
            // Of the file before it changed.
            auto& e = sampleEntries[path];
            if (e.generation != generation || loaded == nullptr)
                return;
            e.windows.add (loaded, juce::Time::currentTimeMillis());
            e.pending.erase (std::remove (e.pending.begin(), e.pending.end(), juce::Range<juce::int64> (loadStart, loadEnd)), e.pending.end());
            sendChangeMessage();
        });
    });
    return window;
}

std::shared_ptr<const WaveformSampleWindow> WaveformCache::readSamples (const juce::File& file, juce::int64 start, juce::int64 end)
{
    std::unique_ptr<juce::AudioFormatReader> reader (formats().createReaderFor (file));
    if (reader == nullptr || reader->numChannels == 0 || start >= reader->lengthInSamples)
        return nullptr;
    const int frames = (int) std::min (end - start, reader->lengthInSamples - start);
    if (frames <= 0)
        return nullptr;
    const int channels = (int) reader->numChannels;
    juce::AudioBuffer<float> buffer (channels, frames);
    if (! reader->read (&buffer, 0, frames, start, true, true))
        return nullptr;

    auto window = std::make_shared<WaveformSampleWindow>();
    window->startFrame = start;
    window->reachesFileEnd = start + frames >= reader->lengthInSamples;
    window->channels.resize ((size_t) channels);
    for (int ch = 0; ch < channels; ++ch)
        window->channels[(size_t) ch].assign (buffer.getReadPointer (ch), buffer.getReadPointer (ch) + frames);
    window->combined = window->channels[0];
    if (channels > 1)
    {
        const float scale = 1.0f / (float) channels;
        for (int i = 0; i < frames; ++i)
        {
            float sum = 0.0f;
            for (int ch = 0; ch < channels; ++ch)
                sum += buffer.getSample (ch, i);
            window->combined[(size_t) i] = sum * scale;
        }
    }
    return window;
}
} // namespace mydaw
