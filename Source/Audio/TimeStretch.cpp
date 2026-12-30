// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "TimeStretch.h"

#include <juce_audio_formats/juce_audio_formats.h>

#if defined (_MSC_VER)
 #pragma warning (push, 0)
#elif defined (__clang__)
 #pragma clang diagnostic push
 #pragma clang diagnostic ignored "-Weverything"
#endif
#include "signalsmith-stretch/signalsmith-stretch.h"
#if defined (_MSC_VER)
 #pragma warning (pop)
#elif defined (__clang__)
 #pragma clang diagnostic pop
#endif

#include <algorithm>
#include <cmath>

namespace mydaw
{
namespace
{
/** A file just written can be held for a moment by a virus scanner or by
    Google Drive. */
bool moveIntoPlace (const juce::File& part, const juce::File& destination)
{
    for (int attempt = 0; attempt < 20; ++attempt)
    {
        // Made together with one that was missing: the name says it holds the
        // same, and it may be playing, when Windows does not let it be replaced.
        if (destination.existsAsFile())
            return true;
        if (part.moveFileTo (destination))
            return true;
        juce::Thread::sleep (50);
    }
    return false;
}

/** Whether the finished file holds that many frames: the header says so, and
    the samples are there. */
bool hasLength (const juce::File& file, juce::int64 frames)
{
    juce::WavAudioFormat wav;
    auto stream = file.createInputStream();
    if (stream == nullptr)
        return false;
    const std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (stream.release(), true));
    return reader != nullptr && reader->lengthInSamples == frames
        && file.getSize() >= frames * reader->numChannels * (juce::int64) sizeof (float);
}

struct Files
{
    std::vector<std::unique_ptr<juce::AudioFormatReader>> readers;
    std::vector<std::unique_ptr<juce::AudioFormatWriter>> writers;
};

/** Reads frames from start of every file, silence outside of them. */
bool readAll (Files& files, juce::int64 start, int frames, std::vector<float*>& channels)
{
    size_t first = 0;
    for (auto& reader : files.readers)
    {
        if (! reader->read (channels.data() + first, (int) reader->numChannels, start, frames))
            return false;
        first += reader->numChannels;
    }
    return true;
}

/** Length of the copies. */
juce::int64 frameCount (const StretchJob& job, double rate)
{
    const double frames = std::ceil (job.warp.heardTime (job.duration) * rate);
    return (juce::int64) juce::jlimit (1.0, 1.0e15, std::isfinite (frames) ? frames : 1.0e15);
}

juce::Result render (const StretchJob& job, Files& files, const std::function<bool (double)>& advance)
{
    const double rate = files.readers.front()->sampleRate;
    int channelCount = 0;
    for (const auto& reader : files.readers)
        channelCount += (int) reader->numChannels;
    const auto outputFrames = frameCount (job, rate);
    // A WAV file holds 4 GB (as on the Mac: a longer one is not read everywhere).
    for (const auto& reader : files.readers)
        if ((double) outputFrames * reader->numChannels * (double) sizeof (float) >= 4294967295.0 - 65536.0)
            return juce::Result::fail ("A recording is too long for one audio file (4 GB) at this tempo.");
    // Rather than filling the disk first (0: the drive does not say).
    const auto freeBytes = job.destinations.front().getParentDirectory().getBytesFreeOnVolume();
    if (freeBytes > 0 && (double) outputFrames * channelCount * (double) sizeof (float) > (double) freeBytes)
        return juce::Result::fail (job.destinations.front().getFullPathName());
    auto position = [&] (double frame) { return job.warp.recordingTime (frame / rate) * rate; };
    const auto unreadable = juce::Result::fail (job.originals.front().getFullPathName());

    // A fixed seed: the same clip always gives the same file.
    signalsmith::stretch::SignalsmithStretch<float> stretch (1);
    stretch.presetDefault (channelCount, (float) rate);
    const int inputLatency = stretch.inputLatency();
    const int outputLatency = stretch.outputLatency();

    constexpr int block = 256;
    juce::AudioBuffer<float> output (channelCount, block);
    std::vector<std::vector<float>> input ((size_t) channelCount);
    std::vector<float*> inputs ((size_t) channelCount), outputs ((size_t) channelCount);
    for (int c = 0; c < channelCount; ++c)
        outputs[(size_t) c] = output.getWritePointer (c);
    auto readInput = [&] (juce::int64 start, int frames)
    {
        for (size_t c = 0; c < input.size(); ++c)
        {
            if ((int) input[c].size() < frames)
                input[c].resize ((size_t) frames);
            inputs[c] = input[c].data();
        }
        return frames == 0 || readAll (files, start, frames, inputs);
    };

    const double first = position (0.0);
    const double speed = (position (1000.0) - first) / 1000.0;
    auto in = (juce::int64) std::llround (first);
    const int seek = stretch.outputSeekLength ((float) speed);
    if (! readInput (in, seek))
        return unreadable;
    stretch.outputSeek (inputs, seek);
    in += seek;

    double reported = 0.0;
    for (juce::int64 done = 0; done < outputFrames; done += block)
    {
        const int frames = (int) std::min<juce::int64> (block, outputFrames - done);
        const auto to = std::max (in, (juce::int64) std::llround (position ((double) (done + frames + outputLatency))) + inputLatency);
        if (! readInput (in, (int) (to - in)))
            return unreadable;
        stretch.process (inputs, (int) (to - in), outputs, frames);
        in = to;
        size_t firstChannel = 0;
        for (size_t i = 0; i < files.writers.size(); ++i)
        {
            if (! files.writers[i]->writeFromFloatArrays (outputs.data() + firstChannel, files.writers[i]->getNumChannels(), frames))
                return juce::Result::fail (job.destinations[i].getFullPathName());
            firstChannel += (size_t) files.writers[i]->getNumChannels();
        }
        const double share = std::min (1.0, (double) (done + frames) / (double) outputFrames) * job.duration;
        if (share - reported > 0.5 || done + frames >= outputFrames)
        {
            if (! advance (share - reported))
                return juce::Result::fail ("Cancelled.");
            reported = share;
        }
    }
    // A full disk shows here at the latest.
    for (size_t i = 0; i < files.writers.size(); ++i)
        if (! files.writers[i]->flush())
            return juce::Result::fail (job.destinations[i].getFullPathName());
    return juce::Result::ok();
}
} // namespace

juce::Result renderStretched (const StretchJob& job, const std::function<bool (double)>& advance)
{
    if (job.originals.empty() || job.originals.size() != job.destinations.size())
        return juce::Result::fail ("Nothing to stretch.");
    juce::Array<juce::File> parts;
    juce::int64 expectedFrames = 0;
    auto deleteParts = [&] { for (const auto& part : parts) part.deleteFile(); };
    auto result = juce::Result::ok();
    try
    {
        Files files;
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        for (const auto& original : job.originals)
        {
            files.readers.emplace_back (formats.createReaderFor (original));
            const auto& reader = files.readers.back();
            // (The stretching has no block to work with at a rate of a few hertz.)
            if (reader == nullptr || ! (reader->sampleRate >= 1000.0) || reader->numChannels < 1
                || reader->sampleRate != files.readers.front()->sampleRate)
                return juce::Result::fail (original.getFullPathName());
        }
        juce::WavAudioFormat wav;
        for (size_t i = 0; i < job.destinations.size(); ++i)
        {
            const auto& destination = job.destinations[i];
            const auto part = destination.getSiblingFile (destination.getFileNameWithoutExtension() + ".part.wav");
            destination.getParentDirectory().createDirectory();
            part.deleteFile();
            parts.add (part);
            std::unique_ptr<juce::OutputStream> stream = part.createOutputStream();
            if (stream != nullptr)
                files.writers.push_back (wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                    .withSampleRate (files.readers[i]->sampleRate)
                    .withNumChannels ((int) files.readers[i]->numChannels)
                    .withBitsPerSample (32)
                    .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint)));
            if (stream != nullptr || files.writers.size() != i + 1 || files.writers.back() == nullptr)
            {
                result = juce::Result::fail (destination.getFullPathName());
                break;
            }
        }
        if (result.wasOk())
        {
            expectedFrames = frameCount (job, files.readers.front()->sampleRate);
            result = render (job, files, advance);
        }
    }
    catch (const std::exception& e)
    {
        result = juce::Result::fail (e.what());
    }
    // What a full disk refused at closing shows only in the length.
    if (result.wasOk())
        for (const auto& part : parts)
            if (! hasLength (part, expectedFrames))
                result = juce::Result::fail (part.getFullPathName());
    if (result.wasOk())
        for (int i = 0; i < parts.size() && result.wasOk(); ++i)
            if (! moveIntoPlace (parts[i], job.destinations[(size_t) i]))
                result = juce::Result::fail (job.destinations[(size_t) i].getFullPathName());
    deleteParts();
    return result;
}
} // namespace mydaw
