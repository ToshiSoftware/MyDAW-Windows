// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the master export's conversion (phase 8): the sample-rate
// converter (length, pass band, stop band, no delay), the WAV files (header,
// 24-bit values, 16-bit dither) and, when MYDAW_LAME_DIR names a folder with
// libmp3lame.dll, an MP3 file. Also the Recordings folder's file management:
// what Optimize Recordings writes for a clip, the files it writes, and the
// unused files moved to Recordings\Unused.

#include "../Source/Audio/CheckedWriter.h"
#include "../Source/Models/ExportEncoder.h"
#include "../Source/Models/ProjectDocument.h"
#include "../Source/Models/RecordingOptimizer.h"
#include "../Source/Models/SafeFile.h"

#include <cmath>
#include <cstring>
#include <iostream>

namespace
{
int failures = 0;

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

/** A disk that is full after `room` bytes. */
class FullDisk final : public juce::OutputStream
{
public:
    explicit FullDisk (juce::int64 bytes) : room (bytes) {}
    void flush() override {}
    bool setPosition (juce::int64 p) override { position = p; return true; }
    juce::int64 getPosition() override { return position; }
    bool write (const void*, size_t bytes) override
    {
        if (position + (juce::int64) bytes > room)
            return false;
        position += (juce::int64) bytes;
        return true;
    }

private:
    juce::int64 room, position = 0;
};

void testFailedWrites()
{
    std::cout << "Failed writes" << std::endl;
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("MyDAW-safe-" + juce::Uuid().toString());
    folder.createDirectory();
    const auto file = folder.getChildFile ("song.mydaw");
    const auto song = juce::String::fromUTF8 ("{ \"name\" : \"\xe6\x9b\xb2\" }");
    check (mydaw::SafeFile::replaceWithText (file, song) && file.loadFileAsString() == song, "a file is written");
    const bool cut = mydaw::SafeFile::replaceWithText (file, song + song, [] (const juce::File& temporary) { temporary.replaceWithText ("{"); });
    check (! cut && file.loadFileAsString() == song, "a cut file does not replace the good one");
    check (folder.getNumberOfChildFiles (juce::File::findFiles) == 1, "no temporary file stays");
    check (mydaw::SafeFile::replaceWithText (file, "new") && file.loadFileAsString() == "new", "a file is replaced");
    check (! mydaw::SafeFile::replaceWithText (folder.getChildFile ("none").getChildFile ("a.mydaw"), "x"), "a missing folder fails");

    // ThreadedWriter drops the result of a write; CheckedWriter keeps it.
    juce::TimeSliceThread thread ("writer");
    thread.startThread();
    for (const bool isFull : { true, false })
    {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<FullDisk> (isFull ? 20000 : 10000000);
        auto wav = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (24));
        auto failed = std::make_shared<std::atomic<bool>> (false);
        juce::AudioBuffer<float> block (2, 480);
        block.clear();
        {
            juce::AudioFormatWriter::ThreadedWriter writer (new mydaw::CheckedWriter (std::move (wav), failed), thread, 48000);
            for (int i = 0; i < 20; ++i)
                writer.write (block.getArrayOfReadPointers(), 480);
        }
        check (failed->load() == isFull, isFull ? "a full disk is noticed" : "a good disk is not a failure");
    }

    // The header of a recording is right while it is still being written, and the samples are.
    const auto take = folder.getChildFile ("take.wav");
    {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (take);
        auto wav = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (48000.0).withNumChannels (1).withBitsPerSample (24));
        auto failed = std::make_shared<std::atomic<bool>> (false);
        juce::AudioFormatWriter::ThreadedWriter writer (new mydaw::CheckedWriter (std::move (wav), failed), thread, 96000);
        writer.setFlushInterval (4800);
        juce::AudioBuffer<float> block (1, 480);
        juce::FloatVectorOperations::fill (block.getWritePointer (0), 0.5f, 480);
        for (int i = 0; i < 101; ++i)
            writer.write (block.getArrayOfReadPointers(), 480);
        juce::Thread::sleep (300);
        const auto copy = folder.getChildFile ("crashed.wav");   // what a crash now would leave
        take.copyFileTo (copy);
        std::unique_ptr<juce::AudioFormatReader> reader (juce::WavAudioFormat().createReaderFor (new juce::FileInputStream (copy), true));
        check (reader != nullptr && reader->lengthInSamples >= 24000, "a recording cut short can be read");
    }
    std::unique_ptr<juce::AudioFormatReader> reader (juce::WavAudioFormat().createReaderFor (new juce::FileInputStream (take), true));
    check (reader != nullptr && reader->lengthInSamples == 48480, "the whole recording is there");
    if (reader != nullptr)
    {
        juce::AudioBuffer<float> all (1, 48480);
        reader->read (&all, 0, 48480, 0, true, false);
        const auto range = all.findMinMax (0, 0, 48480);
        check (std::abs (range.getStart() - 0.5f) < 1e-5f && std::abs (range.getEnd() - 0.5f) < 1e-5f, "its samples are untouched");
    }
    reader.reset();
    folder.deleteRecursively();
}

constexpr double twoPi = 6.283185307179586;

/** Resamples a whole signal, feeding it in uneven chunks. */
std::vector<float> resample (const std::vector<float>& input, double from, double to)
{
    mydaw::SincResampler r (from, to);
    std::vector<float> output, scratch (4096), scratch2 (4096);
    size_t position = 0;
    int chunk = 1000;
    auto take = [&]
    {
        for (;;)
        {
            const int made = r.pull (scratch.data(), scratch2.data(), (int) scratch.size());
            if (made <= 0)
                break;
            output.insert (output.end(), scratch.begin(), scratch.begin() + made);
        }
    };
    while (position < input.size())
    {
        const auto n = std::min ((size_t) chunk, input.size() - position);
        r.push (input.data() + position, input.data() + position, (int) n);
        position += n;
        chunk = chunk == 1000 ? 3333 : 1000;
        take();
    }
    r.finish();
    take();
    return output;
}

std::vector<float> sine (double frequency, double rate, int frames, double amplitude = 0.5)
{
    std::vector<float> s ((size_t) frames);
    for (int i = 0; i < frames; ++i)
        s[(size_t) i] = (float) (amplitude * std::sin (twoPi * frequency * i / rate));
    return s;
}

double rms (const std::vector<float>& s, size_t from, size_t to)
{
    double sum = 0.0;
    for (size_t i = from; i < to; ++i)
        sum += (double) s[i] * s[i];
    return std::sqrt (sum / (double) std::max<size_t> (1, to - from));
}

void resampler()
{
    std::cout << "SincResampler" << std::endl;
    for (const auto& [from, to] : std::vector<std::pair<double, double>> { { 48000, 44100 }, { 44100, 48000 }, { 48000, 96000 }, { 96000, 44100 } })
    {
        const auto out = resample (sine (1000.0, from, (int) from), from, to);
        check ((juce::int64) out.size() == (juce::int64) to, "one second stays one second: " + juce::String (from) + " -> " + juce::String (to)
                                                                   + " gave " + juce::String ((int) out.size()));
        // The middle matches the ideal sine at the new rate: same level and phase (no delay).
        double worst = 0.0;
        for (size_t i = (size_t) (to * 0.1); i < (size_t) (to * 0.9) && i < out.size(); ++i)
            worst = std::max (worst, std::abs ((double) out[i] - 0.5 * std::sin (twoPi * 1000.0 * (double) i / to)));
        check (worst < 2.0e-4, "1 kHz passes unchanged: " + juce::String (from) + " -> " + juce::String (to) + ", error " + juce::String (worst));
    }
    // Above the new Nyquist frequency: removed, not folded down.
    const auto high = resample (sine (23000.0, 48000.0, 48000), 48000.0, 44100.0);
    const auto level = rms (high, 4410, 39690);
    check (level < 0.5 / std::sqrt (2.0) * 1.0e-3, "23 kHz is removed going to 44.1 kHz (rms " + juce::String (level) + ")");
    // Same rate: the encoder does not resample at all (checked through the WAV below).
}

juce::MemoryBlock readAll (const juce::File& f)
{
    juce::MemoryBlock block;
    f.loadFileAsData (block);
    return block;
}

int le16 (const juce::MemoryBlock& b, size_t at) { return (int) (juce::int16) ((juce::uint8) b[at] | (juce::uint8) b[at + 1] << 8); }
juce::uint32 le32 (const juce::MemoryBlock& b, size_t at)
{
    return (juce::uint32) (juce::uint8) b[at] | (juce::uint32) (juce::uint8) b[at + 1] << 8
         | (juce::uint32) (juce::uint8) b[at + 2] << 16 | (juce::uint32) (juce::uint8) b[at + 3] << 24;
}
int le24 (const juce::MemoryBlock& b, size_t at)
{
    auto v = (int) ((juce::uint32) (juce::uint8) b[at] | (juce::uint32) (juce::uint8) b[at + 1] << 8 | (juce::uint32) (juce::uint8) b[at + 2] << 16);
    return v >= 0x800000 ? v - 0x1000000 : v;
}

void wavFiles (const juce::File& folder)
{
    using namespace mydaw;
    std::cout << "ExportEncoder WAV" << std::endl;
    ExportSettings settings;
    settings.format = "wav";
    settings.sampleRate = 48000.0;

    // 24 bit: exact values, left and right apart.
    settings.wavBitDepth = 24;
    const auto f24 = folder.getChildFile ("export24.wav");
    {
        ExportEncoder encoder (settings, 48000.0, f24);
        std::vector<float> left { 0.5f, -1.0f, 1.5f, 0.0f }, right { -0.25f, 1.0f, -1.5f, 1.0e-7f };
        check (encoder.error() == ExportEncoder::Error::none, "24-bit file opens");
        check (encoder.write (left.data(), right.data(), 4), "24-bit write");
        check (encoder.finish(), "24-bit finish");
    }
    const auto b = readAll (f24);
    check (b.getSize() == 44 + 4 * 6, "24-bit size: header and 4 stereo frames");
    if (b.getSize() == 44 + 4 * 6)
    {
        check (juce::String (static_cast<const char*> (b.getData()), 4) == "RIFF" && le32 (b, 4) == 36 + 24, "RIFF size");
        check (le16 (b, 20) == 1 && le16 (b, 22) == 2 && le32 (b, 24) == 48000 && le16 (b, 34) == 24, "fmt: PCM, stereo, 48 kHz, 24 bit");
        check (le32 (b, 40) == 24, "data size");
        check (le24 (b, 44) == 4194304 && le24 (b, 47) == -2097152, "0.5 and -0.25");
        check (le24 (b, 50) == -8388608 && le24 (b, 53) == 8388607, "full scale, clipped to the top value");
        check (le24 (b, 56) == 8388607 && le24 (b, 59) == -8388608, "over full scale is clipped");
        check (le24 (b, 62) == 0 && le24 (b, 65) == 1, "small values round");
    }

    // 16 bit: silence dithers to -1, 0 or +1 LSB, centred.
    settings.wavBitDepth = 16;
    const auto f16 = folder.getChildFile ("export16.wav");
    {
        ExportEncoder encoder (settings, 48000.0, f16);
        std::vector<float> zeros (48000, 0.0f);
        encoder.write (zeros.data(), zeros.data(), (int) zeros.size());
        check (encoder.finish(), "16-bit finish");
    }
    const auto c = readAll (f16);
    check (c.getSize() == 44 + 48000 * 4, "16-bit size");
    if (c.getSize() == 44 + 48000 * 4)
    {
        check (le16 (c, 34) == 16 && le16 (c, 32) == 4, "fmt: 16 bit, 4-byte frames");
        int outside = 0;
        double sum = 0.0;
        for (size_t i = 44; i < c.getSize(); i += 2)
        {
            const auto v = le16 (c, i);
            outside += std::abs (v) > 1 ? 1 : 0;
            sum += v;
        }
        check (outside == 0, "the dither stays within one LSB");
        check (std::abs (sum / 96000.0) < 0.02, "the dither has no DC");
    }

    // A rate change: the file holds the converted length.
    settings.wavBitDepth = 24;
    settings.sampleRate = 44100.0;
    const auto fr = folder.getChildFile ("export441.wav");
    {
        ExportEncoder encoder (settings, 48000.0, fr);
        const auto s = sine (1000.0, 48000.0, 96000);
        for (int at = 0; at < 96000; at += ExportEncoder::chunkFrames)
            encoder.write (s.data() + at, s.data() + at, std::min (ExportEncoder::chunkFrames, 96000 - at));
        check (encoder.finish(), "44.1 kHz finish");
    }
    check (readAll (fr).getSize() == 44 + 88200 * 6, "two seconds at 44.1 kHz");

    // A file that cannot be created.
    ExportEncoder bad (settings, 48000.0, folder.getChildFile ("no such folder").getChildFile ("x.wav"));
    check (bad.error() == ExportEncoder::Error::cannotCreateFile, "a missing folder is an error");
}

void mp3File (const juce::File& folder)
{
    using namespace mydaw;
    const auto lameDir = juce::SystemStats::getEnvironmentVariable ("MYDAW_LAME_DIR", {});
    if (lameDir.isEmpty())
    {
        std::cout << "ExportEncoder MP3: skipped (set MYDAW_LAME_DIR to a folder with libmp3lame.dll)" << std::endl;
        return;
    }
    std::cout << "ExportEncoder MP3" << std::endl;
    ExportEncoder::setLameFolder (juce::File (lameDir));
    check (ExportEncoder::isMP3Available(), "libmp3lame.dll loads");
    for (const auto& mode : juce::StringArray { "constant", "variable" })
    {
        ExportSettings settings;
        settings.format = "mp3";
        settings.sampleRate = 44100.0;
        settings.mp3Mode = mode;
        const auto file = folder.getChildFile ("export-" + mode + ".mp3");
        {
            ExportEncoder encoder (settings, 48000.0, file);
            check (encoder.error() == ExportEncoder::Error::none, "MP3 starts (" + mode + ")");
            const auto s = sine (1000.0, 48000.0, 96000);
            for (int at = 0; at < 96000; at += ExportEncoder::chunkFrames)
                encoder.write (s.data() + at, s.data() + at, std::min (ExportEncoder::chunkFrames, 96000 - at));
            check (encoder.finish(), "MP3 finish (" + mode + ")");
        }
        const auto b = readAll (file);
        // A frame sync first, and the Xing / Info tag frame (written last over the placeholder).
        const bool sync = b.getSize() > 4 && (juce::uint8) b[0] == 0xFF && ((juce::uint8) b[1] & 0xE0) == 0xE0;
        auto hasTag = [&b] (const char* tag)
        {
            const auto* data = static_cast<const char*> (b.getData());
            for (size_t i = 0; i + 4 <= std::min<size_t> (b.getSize(), 200); ++i)
                if (std::memcmp (data + i, tag, 4) == 0)
                    return true;
            return false;
        };
        check (sync, "MP3 starts with a frame (" + mode + ")");
        check (hasTag ("Xing") || hasTag ("Info"), "MP3 has its Xing / Info frame (" + mode + ")");
        if (mode == "constant")
            check (b.getSize() > 300000 / 8 * 2 * 0.9 && b.getSize() < 320000 / 8 * 2 * 1.2, "320 kbps for two seconds: about 80 KB, was " + juce::String ((int) b.getSize()));
    }
}

//==============================================================================
// Recording files (Optimize Recordings, Move Unused Recordings)

void optimizeDecisions()
{
    using namespace mydaw::RecordingOptimizer;
    std::cout << "RecordingOptimizer decisions" << std::endl;
    const FileInfo stereo24 { 2, 48000.0, 480000, 24, false };
    const Options all;
    ExtractPlan p;

    check (extractDecision (stereo24, 0.0, 10.0, false, 48000.0, all, p) == Decision::keep, "the whole file as it is: kept");
    check (extractDecision (stereo24, 1.0, 2.0, false, 48000.0, all, p) == Decision::extract
               && p.start == 48000 && p.end == 144000 && p.channelCount == 2 && p.sampleRate == 48000.0 && p.bitDepth == 24
               && ! p.isFloat && p.sourceStartTime == 0.0,
           "a trimmed clip: only its frames");
    check (extractDecision (stereo24, 0.0, 10.0, true, 48000.0, all, p) == Decision::extract && p.channelCount == 1,
           "a stereo file on a mono track: mono");
    Options keepChannels;
    keepChannels.reducesChannels = false;
    check (extractDecision (stereo24, 0.0, 10.0, true, 48000.0, keepChannels, p) == Decision::keep, "channels kept when not reduced");
    check (extractDecision (stereo24, 12.0, 1.0, false, 48000.0, all, p) == Decision::nothing, "past the file's end: nothing");

    // Inside a sample: the start goes down, the clip starts that far into the new file.
    check (extractDecision (stereo24, 1.0 + 0.25 / 48000.0, 1.0, false, 48000.0, all, p) == Decision::extract
               && p.start == 48000 && p.end == 96001 && std::abs (p.sourceStartTime - 0.25 / 48000.0) < 1.0e-12,
           "a start inside a sample");

    const FileInfo hiRes { 2, 96000.0, 960000, 32, true };
    check (extractDecision (hiRes, 0.0, 10.0, false, 48000.0, all, p) == Decision::extract && p.sampleRate == 48000.0
               && p.bitDepth == 24 && ! p.isFloat && p.end == 960000,
           "96 kHz float: 48 kHz 24-bit");
    Options keepRate;
    keepRate.reducesSampleRate = false;
    check (extractDecision (hiRes, 0.0, 10.0, false, 48000.0, keepRate, p) == Decision::extract && p.sampleRate == 96000.0
               && p.bitDepth == 24,
           "the rate kept when not reduced");
    Options keepFormat;
    keepFormat.reducesBitDepth = false;
    check (extractDecision (hiRes, 0.0, 10.0, false, 48000.0, keepFormat, p) == Decision::extract && p.bitDepth == 32 && p.isFloat,
           "float kept when the bit depth is not reduced");

    const FileInfo cd { 2, 44100.0, 441000, 16, false };
    check (extractDecision (cd, 0.0, 10.0, false, 48000.0, all, p) == Decision::keep, "44.1 kHz 16-bit: never converted up");
    check (extractDecision (cd, 0.0, 5.0, false, 48000.0, all, p) == Decision::extract && p.sampleRate == 44100.0 && p.bitDepth == 16,
           "44.1 kHz 16-bit trimmed: rate and bits kept");
}

juce::File writeTestWav (const juce::File& file, double rate, const std::vector<std::vector<float>>& channels, int bits, bool isFloat)
{
    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                   .withSampleRate (rate)
                                                   .withNumChannels ((int) channels.size())
                                                   .withBitsPerSample (bits)
                                                   .withSampleFormat (isFloat ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                                              : juce::AudioFormatWriterOptions::SampleFormat::integral));
    std::vector<const float*> pointers;
    for (const auto& c : channels)
        pointers.push_back (c.data());
    writer->writeFromFloatArrays (pointers.data(), (int) pointers.size(), (int) channels[0].size());
    return file;
}

std::unique_ptr<juce::AudioFormatReader> readWav (const juce::File& file)
{
    juce::WavAudioFormat wav;
    return std::unique_ptr<juce::AudioFormatReader> (wav.createReaderFor (file.createInputStream().release(), true));
}

void optimizeExtracts (const juce::File& folder)
{
    using namespace mydaw::RecordingOptimizer;
    std::cout << "RecordingOptimizer files" << std::endl;

    // Stereo float, each sample a distinct value: L = i / 2^16, R = -0.25.
    const int length = 20000;
    std::vector<float> left ((size_t) length), right ((size_t) length, -0.25f);
    for (int i = 0; i < length; ++i)
        left[(size_t) i] = (float) (i % 30000) / 65536.0f;
    const auto source = writeTestWav (folder.getChildFile ("Source.wav"), 48000.0, { left, right }, 32, true);
    const auto info = fileInfo (source);
    check (info.has_value() && info->channelCount == 2 && info->bitDepth == 32 && info->isFloat && info->length == length,
           "fileInfo of a 32-bit float stereo WAV");

    ExtractPlan plan;
    plan.start = 1000;
    plan.end = 5000;
    plan.channelCount = 1;
    plan.sampleRate = 48000.0;
    plan.bitDepth = 24;
    const auto mono = folder.getChildFile ("Mono.wav");
    check (writeExtract (source, plan, mono).wasOk(), "a mono extract is written");
    if (auto r = readWav (mono))
    {
        check (r->numChannels == 1 && r->bitsPerSample == 24 && ! r->usesFloatingPointData && r->lengthInSamples == 4000,
               "mono 24-bit, 4000 frames");
        juce::AudioBuffer<float> b (1, 4000);
        r->read (&b, 0, 4000, 0, true, false);
        float worst = 0.0f;
        for (int i = 0; i < 4000; ++i)
            worst = std::max (worst, std::abs (b.getSample (0, i) - (left[(size_t) (1000 + i)] + right[(size_t) (1000 + i)]) * 0.5f));
        check (worst < 2.0f / 8388608.0f, "mono is (L + R) / 2 of the right frames, error " + juce::String (worst));
    }
    else
        check (false, "the mono extract can be read");

    // 96 kHz to 48 kHz: half as long, a 1 kHz tone keeps its level.
    const auto tone = sine (1000.0, 96000.0, 96000);
    const auto hi = writeTestWav (folder.getChildFile ("Hi.wav"), 96000.0, { tone, tone }, 24, false);
    plan = {};
    plan.start = 0;
    plan.end = 96000;
    plan.channelCount = 2;
    plan.sampleRate = 48000.0;
    plan.bitDepth = 24;
    const auto lowered = folder.getChildFile ("Lowered.wav");
    check (writeExtract (hi, plan, lowered).wasOk(), "a converted extract is written");
    if (auto r = readWav (lowered))
    {
        check (r->sampleRate == 48000.0 && r->numChannels == 2 && r->lengthInSamples == 48000, "48 kHz, 48000 frames");
        juce::AudioBuffer<float> b (2, 48000);
        r->read (&b, 0, 48000, 0, true, true);
        std::vector<float> out (b.getReadPointer (1), b.getReadPointer (1) + 48000);
        const auto expected = sine (1000.0, 48000.0, 48000);
        double worst = 0.0;
        for (size_t i = 2000; i < 46000; ++i)
            worst = std::max (worst, (double) std::abs (out[i] - expected[i]));
        check (worst < 2.0e-4, "the tone after conversion, error " + juce::String (worst));
    }
    else
        check (false, "the converted extract can be read");

    std::atomic<bool> cancel { true };
    check (writeExtract (hi, plan, folder.getChildFile ("Cancelled.wav"), &cancel).failed(), "a cancelled extract fails");
}

void unusedFiles (const juce::File& folder)
{
    using namespace mydaw::RecordingOptimizer;
    std::cout << "Unused recordings" << std::endl;
    const auto recordings = folder.getChildFile ("Recordings");
    recordings.createDirectory();
    for (const auto* name : { "a.wav", "b.WAV", "notes.txt", "Take_10.wav", "Take_9.wav" })
        recordings.getChildFile (name).replaceWithText ("x");
    recordings.getChildFile ("Sub").createDirectory();
    const auto unused = recordings.getChildFile ("Unused");
    unused.createDirectory();
    unused.getChildFile ("b.WAV").replaceWithText ("older");

    // Paths differing only in case are one file on Windows.
    const std::set<juce::String> used { fileKey (juce::File (recordings.getFullPathName().toUpperCase()).getChildFile ("A.WAV")) };
    const auto candidates = unusedRecordings (recordings, used);
    juce::StringArray names;
    for (const auto& f : candidates)
        names.add (f.getFileName());
    check (names.joinIntoString (",") == "b.WAV,Take_9.wav,Take_10.wav", "unused WAV files in name order, was " + names.joinIntoString (","));

    const auto result = moveToUnusedFolder (candidates, unused);
    check (result.has_value() && result->moved.joinIntoString (",") == "b_2.WAV,Take_9.wav,Take_10.wav" && result->failed.isEmpty(),
           "moved without replacing a file in Unused");
    check (recordings.getChildFile ("a.wav").existsAsFile() && ! recordings.getChildFile ("b.WAV").exists()
               && unused.getChildFile ("b.WAV").loadFileAsString() == "older" && unused.getChildFile ("b_2.WAV").existsAsFile(),
           "the used file stays, the older Unused file is kept");
    check (unusedRecordings (recordings, used).isEmpty(), "nothing unused afterwards");
}

/** How the master is rendered, saved with the project under the Mac's key. */
void renderingSetting()
{
    juce::StringArray errors;
    auto doc = mydaw::ProjectDocument::makeDefault();
    doc.masterExportSettings = mydaw::ExportSettings();
    check (! doc.toJSON().contains ("rendersInRealTime"), "offline (the default) is not written");
    auto offline = mydaw::ProjectDocument::fromJSON (doc.toJSON(), errors);
    check (offline && offline->masterExportSettings && ! offline->masterExportSettings->rendersInRealTime, "without the key: offline");
    doc.masterExportSettings->rendersInRealTime = true;
    auto realTime = mydaw::ProjectDocument::fromJSON (doc.toJSON(), errors);
    check (realTime && realTime->masterExportSettings && realTime->masterExportSettings->rendersInRealTime, "real time is kept");
}
} // namespace

int runExportTests()
{
    failures = 0;
    testFailedWrites();
    renderingSetting();
    const auto folder = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("MyDAWTests-export-" + juce::Uuid().toString());
    folder.createDirectory();
    resampler();
    wavFiles (folder);
    mp3File (folder);
    optimizeDecisions();
    optimizeExtracts (folder);
    unusedFiles (folder);
    folder.deleteRecursively();
    std::cout << "  Export: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
