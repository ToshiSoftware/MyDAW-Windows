// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Plays one track's clips (TrackRenderer.swift).
//
// The audio thread only copies samples out of blocks that the streamer thread
// has read from disk and mixed ahead of the playhead (about four seconds), so
// it never waits on a file or a lock. Timeline frames count output-rate
// frames from the timeline's zero; block k holds frames
// [k * blockFrames, (k + 1) * blockFrames) in slot k % slotCount. A slot is
// guarded by a sequence number (odd while written): the audio thread never
// plays a torn block (it plays silence and counts an underrun instead).
//
// On the Mac the renderer finds its position from host times; here the audio
// callback passes the frame it renders, which is simpler and exact. Frames count
// the transport clock: the song position until a repeated range turns back (only
// the mixing of the blocks knows about that, see TransportLoop).

#pragma once

#include "../Models/ClipLayering.h"
#include "TransportLoop.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <memory>

namespace mydaw
{
class ClipReader;

/** What one track plays, copied from its clips on the message thread so the
    streamer never touches the document. */
struct TrackPlaybackPlan
{
    struct Piece
    {
        double start = 0.0, end = 0.0;
        bool isShaped = false;   // needs the per-sample envelope
    };

    struct Clip
    {
        juce::File file;
        double startTime = 0.0;
        double sourceStartTime = 0.0;
        double gain = 1.0;
        std::optional<ClipLayering::Envelope> envelope;
        std::vector<Piece> pieces;   // audible parts, in timeline seconds
    };

    std::vector<Clip> clips;

    /** The unmuted clips of track (its soloed take, when it has one: Takes::playedTrack)
        whose files exist, with parts covered by upper clips left out. */
    static TrackPlaybackPlan make (const TrackDocument& track, const juce::File& projectFolder);

    /** Mixes the clips' audio from output-rate frame blockStart on into left and
        right, which are cleared first. Playback and the audio copied from a take
        are both made here, so they sound the same. */
    void mix (juce::int64 blockStart, int count, double rate, float* left, float* right,
              float* scratchLeft, float* scratchRight, const std::function<ClipReader* (const juce::File&)>& reader) const;

    /** The clip that alone fills the range and plays untouched there (no fade,
        gain or overlap), or nullptr; its file can be used as it is. */
    const Clip* untouchedClip (double start, double end, double tolerance) const;

    /** Whether a 32-bit WAV of that many frames stays under 4 GB. */
    static bool fitsOneFile (juce::int64 frames, int channels);

    /** Writes what the range sounds like to a new 32-bit float WAV at rate,
        silence included; mono when every file heard in it is mono. A range
        that does not fit in one file (fitsOneFile) fails before anything is written. */
    juce::Result write (double start, double end, double rate, const juce::File& destination) const;
};

/** Lets TrackRenderer::render wait for the disk (an offline export, which can
    outrun it; when playing, a late block is silence). */
struct BlockWait
{
    /** How long the disk may take to deliver one block. */
    static constexpr juce::uint32 timeoutMs = 30000;
    std::atomic<bool> cancelled { false };   // set to give up waiting
    std::atomic<bool> timedOut { false };    // a block did not come in time
};

class TrackRenderer
{
public:
    static constexpr int blockShift = 12;
    static constexpr int blockFrames = 1 << blockShift;
    static constexpr int slotCount = 48;

    explicit TrackRenderer (double sampleRate);
    ~TrackRenderer();

    double sampleRate() const { return rate; }

    // Message thread ----------------------------------------------------------

    /** Takes a new plan; while playing, the blocks ahead are read again. */
    void setPlan (TrackPlaybackPlan plan);

    /** While playing, the caller sees to it that nothing about to be heard
        changes; the blocks ahead are read again. */
    void setLoop (const TransportLoop& loop);

    /** Stops output and starts reading from frame for the next start. */
    void prepare (juce::int64 frame);

    /** True once the blocks at the prepared position are ready. */
    bool isReadyToStart (int blocks = 2) const;

    /** Starts output (render() plays from the prepared frame on). */
    void start();

    /** Stops output; returns how many render cycles found no block ready. */
    juce::int64 stop();

    /** Silences the track (an armed track while it records), ramped over about 5 ms. */
    void setMuted (bool muted) { mutedFlag.store (muted); }

    // Audio thread ------------------------------------------------------------

    /** Writes frames [firstFrame, firstFrame + count) of the clock into left / right.
        With wait (never on a device's audio thread), waits for blocks not read yet. */
    void render (juce::int64 firstFrame, float* left, float* right, int count, BlockWait* wait = nullptr) noexcept;

    // Streamer thread ---------------------------------------------------------

    /** Reads and mixes up to a few blocks ahead; true when it wrote any. */
    bool service();

private:
    const double rate;

    // Shared with the audio thread.
    std::atomic<bool> running { false };
    std::atomic<bool> mutedFlag { false };
    std::atomic<juce::int64> renderFrom { 0 };
    std::atomic<juce::int64> lastRendered { -1 };
    std::atomic<juce::int64> underruns { 0 };
    std::atomic<juce::int64> resetDone { 0 };
    std::array<std::atomic<juce::int64>, slotCount> sequences;
    std::array<std::atomic<juce::int64>, slotCount> blockIDs;
    juce::HeapBlock<float> leftData, rightData;
    float renderGain = 1.0f;   // audio thread only

    // Written by the message thread, read by the streamer, under lock.
    mutable juce::CriticalSection lock;
    std::shared_ptr<const TrackPlaybackPlan> plan;
    int planGeneration = 0;
    TransportLoop loop;
    bool isActive = false;
    juce::int64 resetRequest = 0;
    juce::int64 resetFrom = 0;

    // Streamer thread only.
    std::array<int, slotCount> slotPlanGenerations;
    juce::int64 handledReset = 0;
    juce::int64 writeFrom = 0;
    std::map<juce::String, std::unique_ptr<ClipReader>> readers;
    int blockCounter = 0;
    juce::HeapBlock<float> scratchLeft, scratchRight, seamLeft, seamRight;

    static int slot (juce::int64 block) { return (int) (block % slotCount); }
    bool waitForBlock (juce::int64 frame, BlockWait& wait) noexcept;
    void writeBlock (juce::int64 block, int slotIndex, const TrackPlaybackPlan& plan, const TransportLoop& loop);
    void mix (const TrackPlaybackPlan& plan, juce::int64 position, int count, float* left, float* right);
    void fadeToStart (const TransportLoop& loop, const TrackPlaybackPlan& plan, juce::int64 position, int count, float* left, float* right);
    ClipReader* reader (const juce::File& file);

    JUCE_DECLARE_NON_COPYABLE (TrackRenderer)
};

/** The background thread that keeps every TrackRenderer read ahead. */
class TrackStreamer : private juce::Thread
{
public:
    static TrackStreamer& instance();

    void add (std::shared_ptr<TrackRenderer> renderer);
    void remove (TrackRenderer* renderer);
    void wake() { signal.signal(); }
    void shutdown();

private:
    TrackStreamer();
    ~TrackStreamer() override;
    void run() override;

    juce::CriticalSection lock;
    std::vector<std::weak_ptr<TrackRenderer>> renderers;
    juce::WaitableEvent signal;
};
} // namespace mydaw
