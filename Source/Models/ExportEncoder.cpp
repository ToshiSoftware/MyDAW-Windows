// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ExportEncoder.h"

#include <cmath>
#include <mutex>

namespace mydaw
{
// MARK: - SincResampler

namespace
{
double besselI0 (double x)
{
    double sum = 1.0, term = 1.0;
    for (int k = 1; k < 64; ++k)
    {
        const double half = x / (2.0 * k);
        term *= half * half;
        sum += term;
        if (term < sum * 1e-17)
            break;
    }
    return sum;
}
} // namespace

SincResampler::SincResampler (double inputRate, double outputRate)
    : step (inputRate / outputRate),
      // Down to a lower rate the band stops a little under its Nyquist frequency.
      bandwidth (std::min (1.0, outputRate / inputRate) * 0.96),
      halfWidth (zeroCrossings / bandwidth)
{
    // sinc × Kaiser window (β 9: about 90 dB down outside the band).
    constexpr double beta = 9.0;
    const double norm = besselI0 (beta);
    table.resize ((size_t) (zeroCrossings * tableResolution + 2));
    for (size_t i = 0; i < table.size(); ++i)
    {
        const double t = (double) i / tableResolution;
        const double x = t / zeroCrossings;
        const double window = x < 1.0 ? besselI0 (beta * std::sqrt (1.0 - x * x)) / norm : 0.0;
        const double sinc = t == 0.0 ? 1.0 : std::sin (juce::MathConstants<double>::pi * t) / (juce::MathConstants<double>::pi * t);
        table[i] = (float) (sinc * window);
    }
}

float SincResampler::kernel (double distance) const noexcept
{
    const double t = std::abs (distance) * bandwidth * tableResolution;
    const auto index = (size_t) t;
    if (index + 1 >= table.size())
        return 0.0f;
    const auto fraction = (float) (t - (double) index);
    return (float) bandwidth * (table[index] + (table[index + 1] - table[index]) * fraction);
}

juce::int64 SincResampler::outputFramesFor (juce::int64 frames) const
{
    return (juce::int64) std::llround ((double) frames / step);
}

void SincResampler::push (const float* left, const float* right, int frames)
{
    if (frames <= 0 || finished)
        return;
    buffer[0].insert (buffer[0].end(), left, left + frames);
    buffer[1].insert (buffer[1].end(), right, right + frames);
    inputFrames += frames;
}

void SincResampler::finish()
{
    finished = true;
}

int SincResampler::pull (float* left, float* right, int maxFrames)
{
    const juce::int64 total = finished ? outputFramesFor (inputFrames) : std::numeric_limits<juce::int64>::max();
    int made = 0;
    while (made < maxFrames && outputIndex < total)
    {
        const double position = (double) outputIndex * step;
        const auto first = (juce::int64) std::ceil (position - halfWidth);
        const auto last = (juce::int64) std::floor (position + halfWidth);
        if (! finished && last >= inputFrames)
            break;   // needs input not here yet

        double sumL = 0.0, sumR = 0.0;
        const auto from = std::max (first, std::max<juce::int64> (0, bufferStart));
        const auto to = std::min (last, inputFrames - 1);
        const float* l = buffer[0].data();
        const float* r = buffer[1].data();
        for (auto k = from; k <= to; ++k)
        {
            const float w = kernel (position - (double) k);
            const auto i = (size_t) (k - bufferStart);
            sumL += (double) (w * l[i]);
            sumR += (double) (w * r[i]);
        }
        left[made] = (float) sumL;
        right[made] = (float) sumR;
        ++made;
        ++outputIndex;
    }

    // Drop the input no output needs any more.
    const auto needed = (juce::int64) std::ceil ((double) outputIndex * step - halfWidth);
    const auto drop = needed - bufferStart;
    if (drop > 65536 && drop <= (juce::int64) buffer[0].size())
    {
        for (auto& b : buffer)
            b.erase (b.begin(), b.begin() + (std::ptrdiff_t) drop);
        bufferStart += drop;
    }
    return made;
}

// MARK: - Sinks

class ExportEncoder::Sink
{
public:
    virtual ~Sink() = default;
    virtual bool write (const float* left, const float* right, int frames) = 0;
    virtual bool finish() = 0;
    ExportEncoder::Error error = ExportEncoder::Error::none;
};

namespace
{
/** 16-bit (TPDF dithered) or 24-bit PCM WAV, stereo. */
class WAVSink final : public ExportEncoder::Sink
{
public:
    WAVSink (const juce::File& file, double sampleRate, int bits)
        : bitDepth (bits), rate ((juce::uint32) std::llround (sampleRate))
    {
        file.deleteFile();
        stream = std::make_unique<juce::FileOutputStream> (file);
        if (! stream->openedOk())
        {
            stream.reset();
            error = ExportEncoder::Error::cannotCreateFile;
            return;
        }
        writeHeader (0);
    }

    bool write (const float* left, const float* right, int frames) override
    {
        if (stream == nullptr || frames <= 0)
            return stream != nullptr;
        const int bytes = bitDepth / 8;
        bytesOut.resize ((size_t) frames * 2 * (size_t) bytes);
        if (bitDepth == 16)
        {
            // As the Mac version: channel by channel, ±1 LSB TPDF dither, then round and clip.
            samples16.resize ((size_t) frames * 2);
            for (int channel = 0; channel < 2; ++channel)
            {
                const float* input = channel == 0 ? left : right;
                for (int frame = 0; frame < frames; ++frame)
                {
                    const float dither = noise.next() - noise.next();
                    const float value = std::round (input[frame] * 32768.0f + dither);
                    samples16[(size_t) frame * 2 + (size_t) channel] = (juce::int16) juce::jlimit (-32768.0f, 32767.0f, value);
                }
            }
            for (size_t i = 0; i < samples16.size(); ++i)
            {
                const auto v = (juce::uint16) samples16[i];
                bytesOut[i * 2] = (char) (v & 0xff);
                bytesOut[i * 2 + 1] = (char) (v >> 8);
            }
        }
        else
        {
            size_t o = 0;
            for (int frame = 0; frame < frames; ++frame)
                for (const float* input : { left, right })
                {
                    const double value = std::round ((double) input[frame] * 8388608.0);
                    const auto v = (juce::int32) juce::jlimit (-8388608.0, 8388607.0, value);
                    bytesOut[o++] = (char) (v & 0xff);
                    bytesOut[o++] = (char) ((v >> 8) & 0xff);
                    bytesOut[o++] = (char) ((v >> 16) & 0xff);
                }
        }
        if (! stream->write (bytesOut.data(), bytesOut.size()))
        {
            error = ExportEncoder::Error::writeFailed;
            return false;
        }
        dataBytes += bytesOut.size();
        return true;
    }

    bool finish() override
    {
        if (stream == nullptr)
            return false;
        if (! stream->setPosition (0))
        {
            error = ExportEncoder::Error::writeFailed;
            return false;
        }
        writeHeader (dataBytes);
        stream->flush();
        const bool ok = stream->getStatus().wasOk();
        stream.reset();
        if (! ok)
            error = ExportEncoder::Error::writeFailed;
        return ok;
    }

private:
    int bitDepth;
    juce::uint32 rate;
    std::unique_ptr<juce::FileOutputStream> stream;
    juce::uint64 dataBytes = 0;
    DitherNoise noise;
    std::vector<juce::int16> samples16;
    std::vector<char> bytesOut;

    void writeHeader (juce::uint64 data)
    {
        const auto dataSize = (juce::uint32) std::min<juce::uint64> (data, 0xffffffffu - 36u);
        const juce::uint16 channels = 2, blockAlign = (juce::uint16) (channels * bitDepth / 8);
        stream->write ("RIFF", 4);
        stream->writeInt ((int) (36u + dataSize));
        stream->write ("WAVEfmt ", 8);
        stream->writeInt (16);
        stream->writeShort (1);   // PCM
        stream->writeShort ((short) channels);
        stream->writeInt ((int) rate);
        stream->writeInt ((int) (rate * blockAlign));
        stream->writeShort ((short) blockAlign);
        stream->writeShort ((short) bitDepth);
        stream->write ("data", 4);
        stream->writeInt ((int) dataSize);
    }
};

// MARK: LAME

juce::File& lameFolder()
{
    static juce::File folder = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
    return folder;
}

/** libmp3lame, loaded once (LAMELibrary in the Mac version). */
struct LameLibrary
{
    using Init = void* (*)();
    using SetInt = int (*) (void*, int);
    using Flags = int (*) (void*);
    using EncodeFloat = int (*) (void*, const float*, const float*, int, unsigned char*, int);
    using Flush = int (*) (void*, unsigned char*, int);
    using Lametag = size_t (*) (void*, unsigned char*, size_t);

    static constexpr int vbrOff = 0, vbrDefault = 4 /* vbr_mtrh */, jointStereo = 1;

    juce::DynamicLibrary library;
    Init initialize = nullptr;
    SetInt setNumChannels = nullptr, setInSampleRate = nullptr, setOutSampleRate = nullptr, setMode = nullptr,
           setQuality = nullptr, setVBR = nullptr, setVBRQuality = nullptr, setBitrate = nullptr;
    Flags initParams = nullptr, close = nullptr;
    EncodeFloat encodeFloat = nullptr;
    Flush flush = nullptr;
    Lametag lametagFrame = nullptr;

    bool load (const juce::File& file)
    {
        if (! file.existsAsFile() || ! library.open (file.getFullPathName()))
            return false;
        auto symbol = [this] (const char* name) { return library.getFunction (name); };
        initialize = (Init) symbol ("lame_init");
        setNumChannels = (SetInt) symbol ("lame_set_num_channels");
        setInSampleRate = (SetInt) symbol ("lame_set_in_samplerate");
        setOutSampleRate = (SetInt) symbol ("lame_set_out_samplerate");
        setMode = (SetInt) symbol ("lame_set_mode");
        setQuality = (SetInt) symbol ("lame_set_quality");
        setVBR = (SetInt) symbol ("lame_set_VBR");
        setVBRQuality = (SetInt) symbol ("lame_set_VBR_q");
        setBitrate = (SetInt) symbol ("lame_set_brate");
        initParams = (Flags) symbol ("lame_init_params");
        encodeFloat = (EncodeFloat) symbol ("lame_encode_buffer_ieee_float");
        flush = (Flush) symbol ("lame_encode_flush");
        lametagFrame = (Lametag) symbol ("lame_get_lametag_frame");
        close = (Flags) symbol ("lame_close");
        const bool complete = initialize && setNumChannels && setInSampleRate && setOutSampleRate && setMode && setQuality
                           && setVBR && setVBRQuality && setBitrate && initParams && encodeFloat && flush && lametagFrame && close;
        if (! complete)
            library.close();
        return complete;
    }

    /** The loaded library, or nullptr when it is missing or incomplete (tried again each time until found). */
    static LameLibrary* shared()
    {
        static std::mutex lock;
        static std::unique_ptr<LameLibrary> loaded;
        const std::lock_guard<std::mutex> guard (lock);
        if (loaded == nullptr)
        {
            auto library = std::make_unique<LameLibrary>();
            if (library->load (lameFolder().getChildFile (ExportEncoder::lameFileName)))
                loaded = std::move (library);
        }
        return loaded.get();
    }
};

class MP3Sink final : public ExportEncoder::Sink
{
public:
    MP3Sink (const juce::File& file, const ExportSettings& settings)
    {
        lame = LameLibrary::shared();
        if (lame == nullptr)
        {
            error = ExportEncoder::Error::mp3Unavailable;
            return;
        }
        flags = lame->initialize();
        if (flags == nullptr)
        {
            error = ExportEncoder::Error::mp3StartFailed;
            return;
        }
        const auto rate = (int) std::llround (settings.sampleRate);
        lame->setNumChannels (flags, 2);
        lame->setInSampleRate (flags, rate);
        lame->setOutSampleRate (flags, rate);
        lame->setMode (flags, LameLibrary::jointStereo);
        lame->setQuality (flags, 2);
        if (settings.mp3Mode == "variable")
        {
            lame->setVBR (flags, LameLibrary::vbrDefault);
            lame->setVBRQuality (flags, (int) settings.mp3VBRQuality);
        }
        else
        {
            lame->setVBR (flags, LameLibrary::vbrOff);
            lame->setBitrate (flags, (int) settings.mp3Bitrate);
        }
        if (lame->initParams (flags) < 0)
        {
            error = ExportEncoder::Error::mp3StartFailed;
            return;
        }
        file.deleteFile();
        stream = std::make_unique<juce::FileOutputStream> (file);
        if (! stream->openedOk())
        {
            stream.reset();
            error = ExportEncoder::Error::cannotCreateFile;
            return;
        }
        output.resize (7200);
    }

    ~MP3Sink() override
    {
        if (flags != nullptr)
            lame->close (flags);
    }

    bool write (const float* left, const float* right, int frames) override
    {
        if (stream == nullptr)
            return false;
        if (frames <= 0)
            return true;
        // Worst case from lame.h: 1.25 × samples + 7200 bytes.
        const size_t needed = (size_t) frames + (size_t) frames / 4 + 7200;
        if (output.size() < needed)
            output.resize (needed);
        return append (lame->encodeFloat (flags, left, right, frames, output.data(), (int) output.size()));
    }

    bool finish() override
    {
        if (stream == nullptr)
            return false;
        if (! append (lame->flush (flags, output.data(), (int) output.size())))
            return false;
        // The Xing / LAME header frame (length and seek table) goes over the
        // placeholder LAME wrote first.
        std::vector<unsigned char> tag (2880);
        const auto tagSize = lame->lametagFrame (flags, tag.data(), tag.size());
        if (tagSize > 0 && tagSize <= tag.size())
        {
            if (! stream->setPosition (0) || ! stream->write (tag.data(), tagSize))
            {
                error = ExportEncoder::Error::writeFailed;
                return false;
            }
        }
        stream->flush();
        const bool ok = stream->getStatus().wasOk();
        stream.reset();
        if (! ok)
            error = ExportEncoder::Error::writeFailed;
        return ok;
    }

private:
    LameLibrary* lame = nullptr;
    void* flags = nullptr;
    std::unique_ptr<juce::FileOutputStream> stream;
    std::vector<unsigned char> output;

    bool append (int count)
    {
        if (count < 0)
        {
            error = ExportEncoder::Error::mp3EncoderFailed;
            return false;
        }
        if (count > 0 && ! stream->write (output.data(), (size_t) count))
        {
            error = ExportEncoder::Error::writeFailed;
            return false;
        }
        return true;
    }
};
} // namespace

// MARK: - ExportEncoder

bool ExportEncoder::isMP3Available()
{
    return LameLibrary::shared() != nullptr;
}

void ExportEncoder::setLameFolder (const juce::File& folder)
{
    lameFolder() = folder;
}

ExportEncoder::ExportEncoder (const ExportSettings& requested, double sourceRate, const juce::File& destination)
{
    auto settings = requested;
    settings.normalize();
    if (settings.format == "mp3")
        sink = std::make_unique<MP3Sink> (destination, settings);
    else
        sink = std::make_unique<WAVSink> (destination, settings.sampleRate, (int) settings.wavBitDepth);
    failure = sink->error;
    if (std::abs (sourceRate - settings.sampleRate) > 0.5)
    {
        resampler = std::make_unique<SincResampler> (sourceRate, settings.sampleRate);
        outLeft.resize ((size_t) chunkFrames);
        outRight.resize ((size_t) chunkFrames);
    }
}

ExportEncoder::~ExportEncoder() = default;

bool ExportEncoder::drain()
{
    for (;;)
    {
        const int made = resampler->pull (outLeft.data(), outRight.data(), chunkFrames);
        if (made <= 0)
            return true;
        if (! sink->write (outLeft.data(), outRight.data(), made))
        {
            failure = sink->error != Error::none ? sink->error : Error::writeFailed;
            return false;
        }
    }
}

bool ExportEncoder::write (const float* left, const float* right, int frames)
{
    if (failure != Error::none)
        return false;
    if (resampler != nullptr)
    {
        resampler->push (left, right, frames);
        return drain();
    }
    if (! sink->write (left, right, frames))
    {
        failure = sink->error != Error::none ? sink->error : Error::writeFailed;
        return false;
    }
    return true;
}

bool ExportEncoder::finish()
{
    if (failure != Error::none)
        return false;
    if (resampler != nullptr)
    {
        resampler->finish();
        if (! drain())
            return false;
    }
    if (! sink->finish())
    {
        failure = sink->error != Error::none ? sink->error : Error::writeFailed;
        return false;
    }
    return true;
}
} // namespace mydaw
