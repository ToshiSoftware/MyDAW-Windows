// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "TrackRenderer.h"
#include "../Models/Localization.h"
#include "../Models/ProjectState.h"

#include <algorithm>
#include <cmath>

namespace mydaw
{
namespace
{
juce::int64 framesFor (double seconds, double rate)
{
    const auto v = std::round (seconds * rate);
    if (! std::isfinite (v))
        return 0;
    return (juce::int64) juce::jlimit (-1.0e15, 1.0e15, v);
}

/** Odd: a write that an exception cut short. The next one starts after it. */
juce::int64 evenSequence (juce::int64 sequence) { return sequence + (sequence & 1); }

juce::AudioFormatManager& formatManager()
{
    struct Formats : juce::AudioFormatManager
    {
        Formats() { registerBasicFormats(); }
    };
    static Formats manager;
    return manager;
}
} // namespace

// MARK: - Plan

TrackPlaybackPlan TrackPlaybackPlan::make (const TrackDocument& track, const juce::File& projectFolder)
{
    // Files that are missing play nothing, and lower clips are not covered by them.
    std::vector<ClipDocument> loaded;
    std::vector<juce::File> files;
    for (const auto& clip : track.clips)
    {
        const auto file = ProjectState::resolvePath (clip.filePath, projectFolder);
        if (file.existsAsFile())
        {
            loaded.push_back (clip);
            files.push_back (file);
        }
    }
    const auto spans = ClipLayering::spans (loaded);

    TrackPlaybackPlan result;
    for (size_t i = 0; i < loaded.size(); ++i)
    {
        const auto& clip = loaded[i];
        if (clip.isMuted)
            continue;
        Clip c;
        for (const auto& s : ClipLayering::segments (spans, clip.id))
            if (s.kind != ClipLayering::SegmentKind::hidden)
                c.pieces.push_back ({ s.start, s.end, s.kind == ClipLayering::SegmentKind::shaped });
        if (c.pieces.empty())
            continue;
        c.file = files[i];
        c.startTime = clip.startTime;
        c.sourceStartTime = clip.sourceStartTime;
        c.gain = std::pow (10.0, clip.gainDB / 20.0);
        // ClipDocument keeps silence as -144 dB; the clip plays it as -inf.
        if (clip.gainDB <= -144.0)
            c.gain = 0.0;
        c.envelope = ClipLayering::Envelope::make (spans, clip.id);
        result.clips.push_back (std::move (c));
    }
    return result;
}

// MARK: - Clip reader

/** Reads a file as stereo at the output rate, converting the rate when the
    file has another one. Used by one thread at a time. */
class ClipReader
{
public:
    static std::unique_ptr<ClipReader> open (const juce::File& file, double outputRate)
    {
        std::unique_ptr<juce::AudioFormatReader> reader (formatManager().createReaderFor (file));
        if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels == 0)
            return nullptr;
        return std::unique_ptr<ClipReader> (new ClipReader (std::move (reader), outputRate));
    }

    int lastUsed = 0;
    bool isMono() const { return reader->numChannels == 1; }

    /** Fills count frames from output-rate position; returns how many were filled. */
    int read (juce::int64 position, int count, float* left, float* right)
    {
        if (position < 0 || count <= 0)
            return 0;
        if (! converting)
            return readDirect (position, count, left, right);
        return readConverted (position, count, left, right);
    }

private:
    ClipReader (std::unique_ptr<juce::AudioFormatReader> r, double outputRate)
        : reader (std::move (r)),
          ratio (reader->sampleRate / outputRate),
          converting (std::abs (reader->sampleRate - outputRate) > 0.5)
    {
    }

    int readDirect (juce::int64 position, int count, float* left, float* right)
    {
        if (position >= reader->lengthInSamples)
            return 0;
        const auto frames = (int) std::min<juce::int64> (count, reader->lengthInSamples - position);
        buffer.setSize (2, frames, false, false, true);
        if (! reader->read (&buffer, 0, frames, position, true, true))
            return 0;
        copyOut (buffer, frames, left, right);
        return frames;
    }

    int readConverted (juce::int64 position, int count, float* left, float* right)
    {
        const auto exact = (double) position * ratio;
        if (exact >= (double) reader->lengthInSamples)
        {
            nextOutputFrame = std::numeric_limits<juce::int64>::min();
            return 0;
        }
        int lead = 0;
        if (position != nextOutputFrame)
        {
            // What the interpolator returns lies latency samples behind its input.
            // Start that much earlier and skip to the exact place, the fraction of
            // a sample included: the sound is on time, and tracks that start
            // reading at different places stay in phase.
            constexpr int latency = (int) juce::WindowedSincInterpolator::getBaseLatency();
            const auto whole = std::floor (exact);
            sourcePosition = (juce::int64) whole - latency;
            lead = 2 * latency;
            buffer.setSize (2, 1, false, false, true);
            reader->read (&buffer, 0, 1, sourcePosition, true, true);
            for (int ch = 0; ch < 2; ++ch)
            {
                float skipped = 0.0f;
                interpolators[ch].reset();
                interpolators[ch].process (lead + exact - whole, buffer.getReadPointer (ch), &skipped, 1, 1, 0);
            }
            ++sourcePosition;
        }
        const auto needed = lead + (int) std::ceil (count * ratio) + 8;
        buffer.setSize (2, needed, false, false, true);
        buffer.clear();
        reader->read (&buffer, 0, needed, sourcePosition, true, true);
        int used = 0;
        for (int ch = 0; ch < 2; ++ch)
            used = interpolators[ch].process (ratio, buffer.getReadPointer (ch), ch == 0 ? left : right, count, needed, 0);
        sourcePosition += used;
        nextOutputFrame = position + count;
        return count;
    }

    void copyOut (const juce::AudioBuffer<float>& b, int frames, float* left, float* right) const
    {
        juce::FloatVectorOperations::copy (left, b.getReadPointer (0), frames);
        juce::FloatVectorOperations::copy (right, b.getReadPointer (reader->numChannels > 1 ? 1 : 0), frames);
    }

    std::unique_ptr<juce::AudioFormatReader> reader;
    const double ratio;
    const bool converting;
    juce::AudioBuffer<float> buffer;
    juce::WindowedSincInterpolator interpolators[2];
    juce::int64 sourcePosition = 0;
    juce::int64 nextOutputFrame = std::numeric_limits<juce::int64>::min();
};

// MARK: - Mixing

void TrackPlaybackPlan::mix (juce::int64 blockStart, int count, double rate, float* left, float* right,
                             float* scratchLeft, float* scratchRight,
                             const std::function<ClipReader* (const juce::File&)>& reader) const
{
    juce::FloatVectorOperations::clear (left, count);
    juce::FloatVectorOperations::clear (right, count);
    const auto blockEnd = blockStart + count;
    for (const auto& clip : clips)
    {
        const auto offset = framesFor (clip.sourceStartTime - clip.startTime, rate);
        for (const auto& piece : clip.pieces)
        {
            const auto start = std::max (framesFor (piece.start, rate), blockStart);
            const auto end = std::min (framesFor (piece.end, rate), blockEnd);
            if (end <= start)
                continue;
            auto* r = reader (clip.file);
            if (r == nullptr)
                continue;
            const auto filled = r->read (start + offset, (int) (end - start), scratchLeft, scratchRight);
            const auto destination = (int) (start - blockStart);
            for (int i = 0; i < filled; ++i)
            {
                auto g = clip.gain;
                if (piece.isShaped && clip.envelope)
                    g *= clip.envelope->gain ((double) (start + i) / rate);
                left[destination + i] += scratchLeft[i] * (float) g;
                right[destination + i] += scratchRight[i] * (float) g;
            }
        }
    }
}

const TrackPlaybackPlan::Clip* TrackPlaybackPlan::untouchedClip (double start, double end, double tolerance) const
{
    const Clip* found = nullptr;
    for (const auto& clip : clips)
        for (const auto& piece : clip.pieces)
        {
            if (! (piece.end > start + tolerance && piece.start < end - tolerance))
                continue;
            if (found != nullptr || piece.isShaped || clip.gain != 1.0
                || piece.start > start + tolerance || piece.end < end - tolerance)
                return nullptr;
            found = &clip;
        }
    return found;
}

bool TrackPlaybackPlan::fitsOneFile (juce::int64 frames, int channels)
{
    // 32-bit samples; the rest of the 4 GB is for the header.
    constexpr juce::int64 maximumBytes = 0xffffffffLL - 65536;
    return frames <= maximumBytes / ((juce::int64) channels * 4);
}

juce::Result TrackPlaybackPlan::write (double start, double end, double rate, const juce::File& destination) const
{
    // Opened beforehand: playback skips a file it cannot read, but here that
    // would leave silence in the new file unnoticed.
    std::map<juce::String, std::unique_ptr<ClipReader>> readers;
    bool isMono = true;
    for (const auto& clip : clips)
    {
        const auto key = clip.file.getFullPathName();
        if (readers.count (key) != 0
            || std::none_of (clip.pieces.begin(), clip.pieces.end(), [&] (const Piece& p) { return p.end > start && p.start < end; }))
            continue;
        auto reader = ClipReader::open (clip.file, rate);
        if (reader == nullptr)
            return juce::Result::fail (key);
        isMono = isMono && reader->isMono();
        readers[key] = std::move (reader);
    }

    const int channels = isMono ? 1 : 2;
    auto position = framesFor (start, rate);
    // One frame more than the range, so that rounding never leaves the file
    // shorter than the clip that uses it.
    const auto last = framesFor (end, rate) + 1;
    if (! fitsOneFile (last - position, channels))
        return juce::Result::fail (tr ("The range is too long for one audio file (4 GB)."));

    destination.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (destination.createOutputStream());
    if (stream == nullptr)
        return juce::Result::fail (destination.getFullPathName());
    auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                                      .withSampleRate (rate)
                                                                      .withNumChannels (channels)
                                                                      .withBitsPerSample (32)
                                                                      .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    if (writer == nullptr)
        return juce::Result::fail (destination.getFullPathName());

    constexpr int blockFrames = TrackRenderer::blockFrames;
    juce::AudioBuffer<float> mixed (2, blockFrames), scratch (2, blockFrames);
    while (position < last)
    {
        const auto count = (int) std::min<juce::int64> (blockFrames, last - position);
        mix (position, count, rate, mixed.getWritePointer (0), mixed.getWritePointer (1),
             scratch.getWritePointer (0), scratch.getWritePointer (1), [&] (const juce::File& file) -> ClipReader*
             {
                 const auto it = readers.find (file.getFullPathName());
                 return it == readers.end() ? nullptr : it->second.get();
             });
        juce::AudioBuffer<float> out (mixed.getArrayOfWritePointers(), channels, count);
        if (! writer->writeFromAudioSampleBuffer (out, 0, count))
            return juce::Result::fail (destination.getFullPathName());
        position += count;
    }
    return writer->flush() ? juce::Result::ok() : juce::Result::fail (destination.getFullPathName());
}

// MARK: - Renderer

TrackRenderer::TrackRenderer (double sampleRate)
    : rate (sampleRate),
      leftData ((size_t) slotCount * blockFrames, true),
      rightData ((size_t) slotCount * blockFrames, true),
      scratchLeft ((size_t) blockFrames, true),
      scratchRight ((size_t) blockFrames, true),
      seamLeft ((size_t) blockFrames, true),
      seamRight ((size_t) blockFrames, true)
{
    for (auto& s : sequences)
        s.store (0);
    for (auto& b : blockIDs)
        b.store (-1);
    slotPlanGenerations.fill (-1);
    plan = std::make_shared<TrackPlaybackPlan>();
}

TrackRenderer::~TrackRenderer() = default;

void TrackRenderer::setPlan (TrackPlaybackPlan newPlan)
{
    auto shared = std::make_shared<const TrackPlaybackPlan> (std::move (newPlan));
    {
        const juce::ScopedLock sl (lock);
        plan = std::move (shared);
        ++planGeneration;
    }
    TrackStreamer::instance().wake();
}

void TrackRenderer::setLoop (const TransportLoop& newLoop)
{
    {
        const juce::ScopedLock sl (lock);
        if (loop == newLoop)
            return;
        loop = newLoop;
        ++planGeneration;
    }
    TrackStreamer::instance().wake();
}

void TrackRenderer::prepare (juce::int64 requestedFrame)
{
    const auto frame = std::max<juce::int64> (0, requestedFrame);
    running.store (false);
    renderFrom.store (frame);
    lastRendered.store (-1);
    {
        const juce::ScopedLock sl (lock);
        isActive = true;
        ++resetRequest;
        resetFrom = frame;
    }
    TrackStreamer::instance().wake();
}

bool TrackRenderer::isReadyToStart (int blocks) const
{
    juce::int64 request, from;
    {
        const juce::ScopedLock sl (lock);
        request = resetRequest;
        from = resetFrom;
    }
    if (resetDone.load() != request)
        return false;
    const auto first = from >> blockShift;
    for (juce::int64 b = first; b < first + blocks; ++b)
        if (blockIDs[(size_t) slot (b)].load() != b)
            return false;
    return true;
}

void TrackRenderer::start()
{
    running.store (true);
}

juce::int64 TrackRenderer::stop()
{
    running.store (false);
    {
        const juce::ScopedLock sl (lock);
        isActive = false;
    }
    TrackStreamer::instance().wake();
    return underruns.exchange (0);
}

/** Waits until the block with frame is there to be read; false when it will not be. */
bool TrackRenderer::waitForBlock (juce::int64 frame, BlockWait& wait) noexcept
{
    // The streamer reads ahead from the frame rendered last.
    lastRendered.store (frame);
    const auto block = frame >> blockShift;
    const auto s = (size_t) slot (block);
    const auto began = juce::Time::getMillisecondCounter();
    while (running.load() && ! wait.cancelled.load() && ! wait.timedOut.load())
    {
        if ((sequences[s].load (std::memory_order_acquire) & 1) == 0 && blockIDs[s].load (std::memory_order_acquire) == block)
            return true;
        if (juce::Time::getMillisecondCounter() - began > BlockWait::timeoutMs)
        {
            wait.timedOut.store (true);
            break;
        }
        TrackStreamer::instance().wake();
        juce::Thread::sleep (1);
    }
    return false;
}

void TrackRenderer::render (juce::int64 firstFrame, float* left, float* right, int frames, BlockWait* wait) noexcept
{
    if (! running.load (std::memory_order_acquire))
    {
        juce::FloatVectorOperations::clear (left, frames);
        juce::FloatVectorOperations::clear (right, frames);
        renderGain = mutedFlag.load() ? 0.0f : 1.0f;
        return;
    }

    const auto from = renderFrom.load();
    int index = 0;
    bool missing = false;
    while (index < frames)
    {
        const auto frame = firstFrame + index;
        if (frame < from)
        {
            const auto count = (int) std::min<juce::int64> (frames - index, from - frame);
            juce::FloatVectorOperations::clear (left + index, count);
            juce::FloatVectorOperations::clear (right + index, count);
            index += count;
            continue;
        }
        const auto block = frame >> blockShift;
        const auto offset = (int) (frame & (blockFrames - 1));
        const auto count = std::min (frames - index, blockFrames - offset);
        const auto s = (size_t) slot (block);
        const auto before = sequences[s].load (std::memory_order_acquire);
        bool copied = false;
        if ((before & 1) == 0 && blockIDs[s].load (std::memory_order_acquire) == block)
        {
            const auto base = s * blockFrames + (size_t) offset;
            juce::FloatVectorOperations::copy (left + index, leftData + base, count);
            juce::FloatVectorOperations::copy (right + index, rightData + base, count);
            std::atomic_thread_fence (std::memory_order_acquire);
            copied = sequences[s].load (std::memory_order_relaxed) == before;
        }
        if (! copied && wait != nullptr && waitForBlock (frame, *wait))
            continue;
        if (! copied)
        {
            juce::FloatVectorOperations::clear (left + index, count);
            juce::FloatVectorOperations::clear (right + index, count);
            missing = true;
        }
        index += count;
    }
    if (missing)
        underruns.fetch_add (1);
    lastRendered.store (firstFrame + frames);

    // The recording mute, ramped over about 5 ms so it never clicks.
    const auto target = mutedFlag.load() ? 0.0f : 1.0f;
    if (renderGain != target || target == 0.0f)
    {
        constexpr float step = 1.0f / 256.0f;
        for (int i = 0; i < frames; ++i)
        {
            renderGain = renderGain < target ? std::min (target, renderGain + step) : std::max (target, renderGain - step);
            left[i] *= renderGain;
            right[i] *= renderGain;
        }
    }
}

bool TrackRenderer::service()
{
    std::shared_ptr<const TrackPlaybackPlan> currentPlan;
    int generation;
    bool active;
    juce::int64 request, from;
    TransportLoop currentLoop;
    {
        const juce::ScopedLock sl (lock);
        currentPlan = plan;
        currentLoop = loop;
        generation = planGeneration;
        active = isActive;
        request = resetRequest;
        from = resetFrom;
    }
    if (! active)
    {
        readers.clear();
        return false;
    }
    if (request != handledReset)
    {
        for (size_t s = 0; s < (size_t) slotCount; ++s)
        {
            const auto sequence = evenSequence (sequences[s].load());
            sequences[s].store (sequence + 1);
            blockIDs[s].store (-1);
            sequences[s].store (sequence + 2);
            slotPlanGenerations[s] = -1;
        }
        handledReset = request;
        writeFrom = from;
        resetDone.store (request);
    }

    const auto isRunning = running.load();
    const auto rendered = lastRendered.load();
    const auto playFrame = isRunning && rendered > writeFrom ? rendered : writeFrom;
    const auto firstBlock = playFrame >> blockShift;
    int written = 0;
    for (auto block = firstBlock; block < firstBlock + slotCount - 1; ++block)
    {
        const auto s = slot (block);
        const auto present = blockIDs[(size_t) s].load() == block;
        if (present && slotPlanGenerations[(size_t) s] == generation)
            continue;
        // A block about to be played is not rewritten for an edit: the audio
        // thread could meet it half written and play silence.
        if (present && isRunning && block < firstBlock + 2)
            continue;
        writeBlock (block, s, *currentPlan, currentLoop);
        slotPlanGenerations[(size_t) s] = generation;
        if (++written >= 4)
            break;
    }
    if (written > 0)
    {
        // Files not needed within the look-ahead are closed again.
        for (auto it = readers.begin(); it != readers.end();)
            it = blockCounter - it->second->lastUsed > slotCount ? readers.erase (it) : std::next (it);
    }
    return written > 0;
}

void TrackRenderer::writeBlock (juce::int64 block, int slotIndex, const TrackPlaybackPlan& p, const TransportLoop& turns)
{
    ++blockCounter;
    const auto s = (size_t) slotIndex;
    const auto sequence = evenSequence (sequences[s].load());
    sequences[s].store (sequence + 1, std::memory_order_release);
    std::atomic_thread_fence (std::memory_order_seq_cst);

    // One stretch, or more when a repeated range turns back in this block.
    for (int done = 0; done < blockFrames;)
    {
        const auto position = turns.position ((block << blockShift) + done);
        const auto count = (int) std::min<juce::int64> (blockFrames - done, turns.framesLeft (position));
        auto* l = leftData + s * blockFrames + done;
        auto* r = rightData + s * blockFrames + done;
        mix (p, position, count, l, r);
        if (turns.isRepeating())
            fadeToStart (turns, p, position, count, l, r);
        done += count;
    }

    std::atomic_thread_fence (std::memory_order_seq_cst);
    blockIDs[s].store (block, std::memory_order_release);
    sequences[s].store (sequence + 2, std::memory_order_release);
}

void TrackRenderer::mix (const TrackPlaybackPlan& p, juce::int64 position, int count, float* left, float* right)
{
    p.mix (position, count, rate, left, right, scratchLeft, scratchRight, [this] (const juce::File& file)
           {
               auto* r = reader (file);
               if (r != nullptr)
                   r->lastUsed = blockCounter;
               return r;
           });
}

/** Before a repeated range turns back, crosses over to what comes before its
    start, so the turn does not click and the start itself, often a drum on the
    beat, plays untouched. */
void TrackRenderer::fadeToStart (const TransportLoop& turns, const TrackPlaybackPlan& p, juce::int64 position, int count, float* left,
                                 float* right)
{
    const auto seam = std::min<juce::int64> (std::llround (rate * 0.005), turns.length() / 2);
    const auto first = std::max (position, turns.end - seam);
    const auto frames = (int) std::max<juce::int64> (0, position + count - first);
    if (frames == 0)
        return;
    mix (p, first - turns.length(), frames, seamLeft, seamRight);
    left += first - position;
    right += first - position;
    for (int i = 0; i < frames; ++i)
    {
        const auto gain = (float) (first + i + 1 - (turns.end - seam)) / (float) (seam + 1);
        left[i] += (seamLeft[i] - left[i]) * gain;
        right[i] += (seamRight[i] - right[i]) * gain;
    }
}

ClipReader* TrackRenderer::reader (const juce::File& file)
{
    const auto key = file.getFullPathName();
    if (auto it = readers.find (key); it != readers.end())
        return it->second.get();
    auto r = ClipReader::open (file, rate);
    if (r == nullptr)
        return nullptr;
    return (readers[key] = std::move (r)).get();
}

// MARK: - Streamer

TrackStreamer& TrackStreamer::instance()
{
    static TrackStreamer streamer;
    return streamer;
}

TrackStreamer::TrackStreamer() : juce::Thread ("MyDAW.TrackStreamer")
{
    startThread (juce::Thread::Priority::high);
}

TrackStreamer::~TrackStreamer()
{
    shutdown();
}

void TrackStreamer::shutdown()
{
    signalThreadShouldExit();
    signal.signal();
    stopThread (2000);
}

void TrackStreamer::add (std::shared_ptr<TrackRenderer> renderer)
{
    const juce::ScopedLock sl (lock);
    renderers.push_back (renderer);
}

void TrackStreamer::remove (TrackRenderer* renderer)
{
    const juce::ScopedLock sl (lock);
    renderers.erase (std::remove_if (renderers.begin(), renderers.end(), [renderer] (const auto& w)
                                     {
                                         auto r = w.lock();
                                         return r == nullptr || r.get() == renderer;
                                     }),
                     renderers.end());
}

void TrackStreamer::run()
{
    while (! threadShouldExit())
    {
        std::vector<std::shared_ptr<TrackRenderer>> current;
        {
            const juce::ScopedLock sl (lock);
            for (const auto& w : renderers)
                if (auto r = w.lock())
                    current.push_back (std::move (r));
        }
        bool didWork = false;
        for (auto& r : current)
        {
            // One track that cannot be read (out of memory) must not silence
            // all of them: an exception would end this thread.
            try
            {
                if (r->service())
                    didWork = true;
            }
            catch (...)
            {
                juce::Logger::writeToLog ("The track streamer could not read a track");
            }
        }
        current.clear();   // a renderer removed meanwhile is freed here, off the audio thread
        if (! didWork)
            signal.wait (10);
    }
}
} // namespace mydaw
