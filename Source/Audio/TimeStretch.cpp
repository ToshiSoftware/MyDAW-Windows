// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "TimeStretch.h"
#include "BasePitch.h"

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
#include <memory>

namespace mydaw
{
namespace
{
/** Reads a source faster or slower by ratio, which raises or lowers its pitch
    exactly (windowed sinc). Frames must be asked for in order. */
class PitchReader
{
public:
    PitchReader (int channelCount, double r) : ratio (r), history ((size_t) channelCount), pointers ((size_t) channelCount)
    {
        // Above the new Nyquist frequency nothing may stay.
        const double cutoff = 0.96 * std::min (1.0, 1.0 / ratio);
        halfWidth = (int) std::ceil (zeroCrossings / cutoff);
        taps = (2 * halfWidth + 7) / 8 * 8;
        table.resize ((size_t) (phases + 1) * (size_t) taps);
        const double scale = bessel (beta);
        for (int phase = 0; phase <= phases; ++phase)
        {
            float* row = &table[(size_t) phase * (size_t) taps];
            double sum = 0.0;
            for (int tap = 0; tap < 2 * halfWidth; ++tap)
            {
                const double x = tap - (halfWidth - 1) - (double) phase / phases;
                const double u = x / halfWidth, angle = juce::MathConstants<double>::pi * x * cutoff;
                const double window = std::abs (u) < 1.0 ? bessel (beta * std::sqrt (1.0 - u * u)) / scale : 0.0;
                row[tap] = (float) ((angle == 0.0 ? 1.0 : std::sin (angle) / angle) * window);
                sum += row[tap];
            }
            for (int tap = 0; tap < taps; ++tap)
                row[tap] = (float) (row[tap] / sum);
        }
    }

    /** read (start, frames, channels) gives source frames; false: stop. */
    template <class Read>
    bool operator() (juce::int64 start, int frames, std::vector<float*>& outputs, Read&& read)
    {
        const auto from = (juce::int64) std::floor ((double) start * ratio) - (halfWidth - 1);
        const auto to = (juce::int64) std::floor ((double) (start + frames - 1) * ratio) - (halfWidth - 1) + taps;
        if (! hold (from, to, read))
            return false;
        for (int frame = 0; frame < frames; ++frame)
        {
            const double position = (double) (start + frame) * ratio;
            const double whole = std::floor (position);
            const double phase = (position - whole) * phases;
            const int row = std::min ((int) phase, phases - 1);
            const float mix = (float) (phase - row);
            const float* a = &table[(size_t) row * (size_t) taps];
            const float* b = a + taps;
            const auto offset = (size_t) ((juce::int64) whole - (halfWidth - 1) - first);
            for (size_t c = 0; c < history.size(); ++c)
            {
                const float* x = history[c].data() + offset;
                float sums[8] = {};
                for (int tap = 0; tap < taps; tap += 8)
                    for (int lane = 0; lane < 8; ++lane)
                        sums[lane] += x[tap + lane] * (a[tap + lane] + (b[tap + lane] - a[tap + lane]) * mix);
                float sum = 0.0f;
                for (float value : sums)
                    sum += value;
                outputs[c][frame] = sum;
            }
        }
        return true;
    }

private:
    static constexpr double beta = 9.0;
    static constexpr int zeroCrossings = 48, phases = 1024;
    const double ratio;
    int halfWidth = 0, taps = 0;
    std::vector<float> table;
    /** Source frames from `first` on. */
    std::vector<std::vector<float>> history;
    std::vector<float*> pointers;
    juce::int64 first = 0;

    static double bessel (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 40; ++k)
        {
            term *= x * x / 4.0 / k / k;
            sum += term;
        }
        return sum;
    }

    template <class Read>
    bool hold (juce::int64 from, juce::int64 to, Read&& read)
    {
        const auto held = first + (juce::int64) history[0].size();
        const bool continues = ! history[0].empty() && from >= first;
        const auto dropped = continues ? std::min (from, held) - first : 0;
        for (auto& channel : history)
        {
            if (continues)
                channel.erase (channel.begin(), channel.begin() + (std::ptrdiff_t) dropped);
            else
                channel.clear();
        }
        first = continues ? first + dropped : from;
        // A gap is read along with the rest.
        const auto next = first + (juce::int64) history[0].size();
        if (next >= to)
            return true;
        for (size_t c = 0; c < history.size(); ++c)
        {
            const auto size = history[c].size();
            history[c].resize (size + (size_t) (to - next));
            pointers[c] = history[c].data() + size;
        }
        return read (next, (int) (to - next), pointers);
    }
};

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
    const auto unreadable = juce::Result::fail (job.originals.front().getFullPathName());

    // A fixed seed: the same clip always gives the same file.
    signalsmith::stretch::SignalsmithStretch<float> stretch (1);
    stretch.presetDefault (channelCount, (float) rate);
    // Resampling changes the pitch, stretching brings back the length. The
    // library's own transposing leaves low notes up to 20 cents off.
    const double ratio = job.pitch ? std::pow (2.0, job.pitch->cents / 1200.0) : 1.0;
    std::unique_ptr<PitchReader> resample;
    if (job.pitch)
    {
        resample = std::make_unique<PitchReader> (channelCount, ratio);
        if (job.pitch->keepsFormants)
        {
            std::vector<juce::AudioFormatReader*> readers;
            for (const auto& reader : files.readers)
                readers.push_back (reader.get());
            std::optional<double> base;
            if (! BasePitch::find (readers, job.start, job.duration, base))
                return unreadable;
            stretch.setFormantFactor ((float) (1.0 / ratio));
            // Its own search for the base breaks up steady tones.
            stretch.setFormantBase ((float) (base.value_or (BasePitch::fallback) * ratio / rate));
        }
    }
    auto position = [&] (double frame) { return job.warp.recordingTime (frame / rate) * rate / ratio; };
    const auto firstFrame = (juce::int64) std::llround (job.start * rate);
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
        if (frames == 0)
            return true;
        auto source = [&] (juce::int64 from, int count, std::vector<float*>& channels)
        {
            return readAll (files, firstFrame + from, count, channels);
        };
        return resample != nullptr ? (*resample) (start, frames, inputs, source) : source (start, frames, inputs);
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
        return juce::Result::fail ("Nothing to convert.");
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
