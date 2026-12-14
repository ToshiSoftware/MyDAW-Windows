// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "RecordingOptimizer.h"
#include "ExportEncoder.h"

#include <algorithm>
#include <cmath>

namespace mydaw::RecordingOptimizer
{
namespace
{
constexpr int chunkFrames = 65536;

std::unique_ptr<juce::AudioFormatReader> openReader (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    return std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
}

juce::int64 saturatingFrames (double value)
{
    if (! std::isfinite (value))
        return value > 0.0 ? std::numeric_limits<juce::int64>::max() : 0;
    return (juce::int64) std::clamp (value, -9.0e18, 9.0e18);
}
} // namespace

std::optional<FileInfo> fileInfo (const juce::File& file)
{
    auto reader = openReader (file);
    if (reader == nullptr)
        return std::nullopt;
    FileInfo info;
    info.channelCount = (int) reader->numChannels;
    info.sampleRate = reader->sampleRate;
    info.length = reader->lengthInSamples;
    info.bitDepth = (int) reader->bitsPerSample;
    info.isFloat = reader->usesFloatingPointData;
    return info;
}

Decision extractDecision (const FileInfo& info, double sourceStartTime, double duration, bool isMonoTrack,
                          double targetSampleRate, const Options& options, ExtractPlan& plan)
{
    const auto start = std::min (info.length, std::max<juce::int64> (0, saturatingFrames (std::floor (sourceStartTime * info.sampleRate))));
    const auto end = std::min (info.length, saturatingFrames (std::ceil ((sourceStartTime + duration) * info.sampleRate)));
    if (end <= start)
        return Decision::nothing;
    const int channelCount = options.reducesChannels && isMonoTrack ? 1 : std::min (2, info.channelCount);
    const double sampleRate = options.reducesSampleRate && info.sampleRate - targetSampleRate > 0.5 ? targetSampleRate
                                                                                                     : info.sampleRate;
    const bool keepsSampleFormat = ! options.reducesBitDepth && info.bitDepth > 0;
    const int bitDepth = keepsSampleFormat ? info.bitDepth
                                           : (! info.isFloat && info.bitDepth > 0 && info.bitDepth <= 24 ? info.bitDepth : 24);
    const bool isFloat = keepsSampleFormat && info.isFloat;
    if (start == 0 && end == info.length && channelCount == info.channelCount && sampleRate == info.sampleRate
        && bitDepth == info.bitDepth && isFloat == info.isFloat)
        return Decision::keep;

    plan.start = start;
    plan.end = end;
    plan.channelCount = channelCount;
    plan.sampleRate = sampleRate;
    plan.bitDepth = bitDepth;
    plan.isFloat = isFloat;
    plan.sourceStartTime = sourceStartTime - (double) start / info.sampleRate;
    return Decision::extract;
}

juce::Result writeExtract (const juce::File& source, const ExtractPlan& plan, const juce::File& destination,
                           const std::atomic<bool>* cancel)
{
    auto reader = openReader (source);
    if (reader == nullptr || reader->numChannels == 0 || reader->sampleRate <= 0.0 || plan.channelCount < 1)
        return juce::Result::fail (source.getFileName());
    const int inputChannels = (int) reader->numChannels;
    const int channels = std::min (2, plan.channelCount);

    // The sample formats a WAV writer offers: float is 32-bit, other integer
    // depths become 24-bit.
    const bool isFloat = plan.isFloat;
    const int bits = isFloat ? 32 : (plan.bitDepth == 8 || plan.bitDepth == 16 || plan.bitDepth == 24 || plan.bitDepth == 32 ? plan.bitDepth : 24);
    destination.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (destination.createOutputStream());
    if (stream == nullptr)
        return juce::Result::fail (destination.getFullPathName());
    juce::WavAudioFormat wav;
    auto options = juce::AudioFormatWriterOptions()
                       .withSampleRate (plan.sampleRate)
                       .withNumChannels (channels)
                       .withBitsPerSample (bits)
                       .withSampleFormat (isFloat ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                  : juce::AudioFormatWriterOptions::SampleFormat::integral);
    auto writer = wav.createWriterFor (stream, options);
    if (writer == nullptr)
        return juce::Result::fail (destination.getFullPathName());

    const auto fail = [&destination] { return juce::Result::fail (destination.getFullPathName()); };
    const auto cancelled = [cancel] { return cancel != nullptr && cancel->load(); };

    juce::AudioBuffer<float> input (inputChannels, chunkFrames);
    juce::AudioBuffer<float> mixed (2, chunkFrames);
    auto position = std::max<juce::int64> (0, plan.start);
    const auto end = std::min (plan.end, reader->lengthInSamples);

    /** The next chunk of the range with the output's channels; 0 at the end. */
    auto readNext = [&]() -> int
    {
        const int frames = (int) std::min<juce::int64> (chunkFrames, end - position);
        if (frames <= 0)
            return 0;
        reader->read (&input, 0, frames, position, true, true);
        position += frames;
        if (channels == 1 && inputChannels > 1)
        {
            auto* out = mixed.getWritePointer (0);
            const auto* l = input.getReadPointer (0);
            const auto* r = input.getReadPointer (1);
            for (int f = 0; f < frames; ++f)
                out[f] = (l[f] + r[f]) * 0.5f;
        }
        else
        {
            for (int c = 0; c < channels; ++c)
                mixed.copyFrom (c, 0, input, std::min (c, inputChannels - 1), 0, frames);
        }
        return frames;
    };

    if (std::abs (reader->sampleRate - plan.sampleRate) <= 0.5)
    {
        while (const int frames = readNext())
        {
            if (cancelled())
                return juce::Result::fail ("cancelled");
            if (! writer->writeFromAudioSampleBuffer (mixed, 0, frames))
                return fail();
        }
        return writer->flush() ? juce::Result::ok() : fail();
    }

    SincResampler resampler (reader->sampleRate, plan.sampleRate);
    juce::AudioBuffer<float> output (2, chunkFrames);
    auto drain = [&]() -> bool
    {
        for (;;)
        {
            const int frames = resampler.pull (output.getWritePointer (0), output.getWritePointer (1), chunkFrames);
            if (frames == 0)
                return true;
            if (! writer->writeFromAudioSampleBuffer (output, 0, frames))
                return false;
        }
    };
    while (const int frames = readNext())
    {
        if (cancelled())
            return juce::Result::fail ("cancelled");
        // A mono extract is converted as both channels; only the first is written.
        resampler.push (mixed.getReadPointer (0), mixed.getReadPointer (channels > 1 ? 1 : 0), frames);
        if (! drain())
            return fail();
    }
    resampler.finish();
    if (! drain())
        return fail();
    return writer->flush() ? juce::Result::ok() : fail();
}

juce::String fileKey (const juce::File& file)
{
    return file.getFullPathName().toLowerCase();
}

juce::Array<juce::File> unusedRecordings (const juce::File& recordings, const std::set<juce::String>& used)
{
    juce::Array<juce::File> result;
    for (const auto& file : recordings.findChildFiles (juce::File::findFiles, false, "*"))
        if (file.hasFileExtension ("wav") && ! file.isHidden() && ! file.isSymbolicLink() && used.count (fileKey (file)) == 0)
            result.add (file);
    std::sort (result.begin(), result.end(), [] (const juce::File& a, const juce::File& b)
    {
        return a.getFileName().compareNatural (b.getFileName()) < 0;
    });
    return result;
}

std::optional<MoveResult> moveToUnusedFolder (const juce::Array<juce::File>& files, const juce::File& unused)
{
    MoveResult result;
    if (files.isEmpty())
        return result;
    if (! unused.createDirectory())
        return std::nullopt;
    for (const auto& file : files)
    {
        auto destination = unused.getChildFile (file.getFileName());
        for (int suffix = 2; destination.exists(); ++suffix)
            destination = unused.getChildFile (file.getFileNameWithoutExtension() + "_" + juce::String (suffix) + file.getFileExtension());
        if (file.moveFileTo (destination))
        {
            result.moved.add (destination.getFileName());
            result.movedSources.add (file);
        }
        else
        {
            result.failed.add (file.getFileName());
        }
    }
    return result;
}
} // namespace mydaw::RecordingOptimizer
