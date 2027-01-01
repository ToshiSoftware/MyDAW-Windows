// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// An instrument track's plug-in and the MIDI it plays (InstrumentHost.swift).
//
// MIDIPlaybackPlan is what the track's MIDI clips play, as channel messages at
// timeline frames. InstrumentSlot owns the instrument and renders it on the
// audio thread: the messages from the keyboard (and the piano roll's
// auditioning) as they come, and the plan at its sample positions while the
// transport runs. The plug-in only ever sees MIDI from the thread that
// renders it.
//
// Output buses: bus 0 is the track's own sound; the others (a drum kit's
// microphones) are off until an instrument output channel takes them
// (paraout). Turning a bus on or off changes the plug-in's layout, which the
// slot does on the message thread while the audio thread leaves it alone.

#pragma once

#include "PluginHost.h"
#include "../Models/MIDIPlaybackPlan.h"
#include "RealtimeSwap.h"
#include "TransportLoop.h"

#include <array>
#include <optional>
#include <set>

namespace mydaw
{
/** One of an instrument's output buses beyond the main one. */
struct InstrumentOutputBus
{
    int index = 1;
    juce::String name;
    float defaultPan = 0.0f;
};

class InstrumentSlot
{
public:
    static constexpr int maximumBlock = 2048;

    InstrumentSlot (juce::String pluginID, std::unique_ptr<juce::AudioPluginInstance> instance, juce::String stateFormat);
    ~InstrumentSlot();

    const juce::String id;
    juce::AudioPluginInstance& plugin() { return *instance; }
    /** The plug-in for another slot; this one is only to be deleted then.
        While nobody else has the slot. */
    std::unique_ptr<juce::AudioPluginInstance> takePlugin();
    /** The settings the plug-in had when it was new, for one that is used again. */
    std::optional<juce::MemoryBlock> blankState;

    // Message thread ------------------------------------------------------------

    /** While the audio thread does not use the slot (or it is suspended).
        False when the plug-in throws: silent until it is prepared again. */
    bool prepare (double sampleRate);
    double preparedRate() const { return rate.load(); }
    /** As PluginSlot::setOffline. */
    void setOffline (bool offline);
    /** True while one of MyDAW's own instruments reads its sounds (they are
        installed apart from MyDAW). No other plug-in is asked: false. */
    bool isLoadingSounds() const;
    int latency() const { return latencyFrames.load (std::memory_order_relaxed); }
    bool pollLatency();

    /** The buses beyond the main one, with their names (empty when the plug-in gives none). */
    std::vector<InstrumentOutputBus> extraOutputBuses() const;
    /** Turns the extra buses in the set on and the others off. */
    void setEnabledOutputBuses (const std::set<int>& buses);
    bool isOutputBusEnabled (int bus) const;

    void setPlan (MIDIPlaybackPlan plan);
    /** The range playback repeats, and the messages its return sends. */
    void setLoop (const TransportLoop& loop);
    /** Before the transport starts: the chase messages go out first. */
    void queueChase (const std::vector<juce::uint32>& messages);

    /** Any thread but the audio thread: one channel message, sent at the next
        cycle (a full queue drops it). */
    void enqueue (juce::uint32 packed);
    /** All Notes Off and sustain off on every channel. */
    void silence();

    std::optional<juce::MemoryBlock> captureState();
    /** Tells the plug-in the name of its track when it changed. Message thread. */
    void setTrackName (const juce::String& name);
    bool restoreState (const juce::MemoryBlock& state);
    /** PluginStateDocument.format of what captureState gives. */
    juce::String stateFormat() const { return format; }

    // Audio thread ---------------------------------------------------------------

    /** The transport started: the plan plays from clock frame renderFrom on
        (clock and song position: see TransportLoop). */
    void startPlayback (juce::int64 renderFrom) noexcept;
    /** The transport stopped: the plan's notes and the sustain pedal are released. */
    void stopPlayback() noexcept;
    bool isPlaying() const noexcept { return playing; }
    /** Renders frames: the plan's messages in the clock frames [firstClock,
        firstClock + frames) while playing, and the queued ones. */
    void render (juce::int64 firstClock, int frames, double deviceRate) noexcept;
    /** After render: a bus's sound (a mono bus gives the same channel twice);
        silence for a bus that is off. */
    const float* busChannel (int bus, int side) const noexcept;

private:
    std::unique_ptr<juce::AudioPluginInstance> instance;
    const juce::String format;
    std::optional<juce::String> trackName;
    std::atomic<double> rate { 0.0 };
    double wantedRate = 0.0;   // of the last prepare, also when it failed
    std::atomic<int> latencyFrames { 0 };

    // The audio thread stays away while the message thread changes the layout.
    std::atomic<bool> suspended { false }, rendering { false };
    void suspend();
    void resume();

    RealtimeSwap<MIDIPlaybackPlan> planSwap;
    struct Turns
    {
        TransportLoop loop;
        std::vector<juce::uint32> messages;   // sent at each return
    };
    RealtimeSwap<Turns> turnsSwap;
    // Message thread: what the messages are made from.
    MIDIPlaybackPlan currentPlan;
    TransportLoop currentLoop;
    void publishTurns();
    juce::AbstractFifo queue { 2048 };
    std::vector<juce::uint32> queueData = std::vector<juce::uint32> (2048);
    juce::SpinLock producerLock;   // the MIDI input threads and the message thread
    void push (juce::uint32 packed);

    // Audio thread.
    juce::AudioBuffer<float> outputs;
    std::vector<int> busOffsets, busWidths;   // channel of each bus in outputs (-1: off)
    std::vector<const float*> channelPointers;   // left / right of each bus after render
    juce::HeapBlock<float> zeros;
    juce::MidiBuffer midi;
    const MIDIPlaybackPlan* renderPlan = nullptr;
    bool playing = false, stopRequested = false, needsSeek = true, needsReconcile = false, isNewStart = false;
    juce::int64 renderOffset = 0;   // clock less song position: it grows when the range turns back
    juce::int64 renderFrom = 0;
    size_t cursor = 0;
    std::array<juce::uint8, 16 * 128> activeNotes {};
    void send (juce::uint32 packed, int offset, bool tracksNote) noexcept;
    void addSilence() noexcept;
    void releaseActiveNotes (int offset) noexcept;
    void playPlan (juce::int64 firstClock, int frames) noexcept;
    void reconcileActiveNotes() noexcept;
    size_t lowerBound (juce::int64 frame) const noexcept;
    void updateBusMap();

    JUCE_DECLARE_NON_COPYABLE (InstrumentSlot)
};
} // namespace mydaw
