// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// One inserted plug-in (PluginSlot) and the loading of them (PluginHost),
// the hosting part of AudioEngineManager.swift / VST3NativeInstance.swift.
//
// A slot processes in place, two channels in and out (plug-ins that cannot
// run in stereo are not usable, as on the Mac). Its ON / OFF is MyDAW's own
// bypass (PluginSwitchAudioUnit): the plug-in always runs, and while it is OFF
// the slot puts out its input delayed by the plug-in's latency instead, with
// a 10 ms crossfade, so switching never changes the timing or clicks. An OFF
// plug-in therefore still uses the CPU.

#pragma once

#include "PluginCatalog.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <atomic>
#include <map>
#include <memory>

namespace mydaw
{
class InstrumentSlot;

/** A VST3's component state (the Mac's "vst3-state"), through JUCE's .vstpreset access. */
namespace Vst3State
{
std::optional<juce::MemoryBlock> capture (juce::AudioPluginInstance& instance);
bool restore (juce::AudioPluginInstance& instance, const juce::MemoryBlock& componentState);
} // namespace Vst3State

class PluginSlot
{
public:
    /** The largest block process() is called with. */
    static constexpr int maximumBlock = 2048;

    PluginSlot (juce::String pluginID, std::unique_ptr<juce::AudioPluginInstance> instance);
    ~PluginSlot();

    const juce::String id;
    juce::AudioPluginInstance& plugin() { return *instance; }

    /** Message thread, while the audio thread does not use the slot (before
        it is published, or with the device stopped). False when the plug-in
        throws: it then passes the sound through until it is prepared again. */
    bool prepare (double sampleRate);
    double preparedRate() const { return rate.load(); }
    /** Under the same conditions as prepare: tells the plug-in whether it renders
        offline (it may then wait for its data and use a higher quality), and
        prepares it again, which also clears its tails. */
    void setOffline (bool offline);

    void setEnabled (bool on) { enabled.store (on); }
    /** The plug-in's latency in frames, read on the message thread (pollLatency). */
    int latency() const { return latencyFrames.load (std::memory_order_relaxed); }
    /** Message thread: takes up a changed latency; true when it changed. */
    bool pollLatency();

    /** Audio thread: processes left / right in place (frames ≤ maximumBlock).
        Passes the sound through untouched while prepared for another rate. */
    void process (float* left, float* right, int frames, double deviceRate) noexcept;

    /** The settings: a VST3's component state (Mac "vst3-state") or a
        built-in effect's binary property list ("binary-plist"); nullopt when
        the plug-in gives none. */
    std::optional<juce::MemoryBlock> captureState();
    bool restoreState (const juce::MemoryBlock& state);
    /** PluginStateDocument.format of what captureState gives. */
    juce::String stateFormat() const;

private:
    std::unique_ptr<juce::AudioPluginInstance> instance;
    std::atomic<double> rate { 0.0 };
    double wantedRate = 0.0;   // of the last prepare, also when it failed
    std::atomic<bool> enabled { true };
    std::atomic<int> latencyFrames { 0 };

    // Bypass (audio thread, sized in prepare).
    juce::AudioBuffer<float> history;   // the input, a little over a second of it
    int historySize = 0, writePosition = 0;
    float mix = 1.0f;                   // 1 = the plug-in, 0 = the delayed input
    float mixStep = 0.0f;
    juce::MidiBuffer midi;

    JUCE_DECLARE_NON_COPYABLE (PluginSlot)
};

/** The transport as the plug-ins see it: set by the engine on the audio
    thread before each chain runs, read by the plug-ins while it runs. */
class EnginePlayHead : public juce::AudioPlayHead
{
public:
    TempoMap::PlayPosition position;   // tempo, meter, beat and bar at `frame`
    double sampleRate = 48000.0;
    juce::int64 frame = 0;   // the timeline position of the sound entering the chain
    bool playing = false;

    juce::Optional<PositionInfo> getPosition() const override;
};

class PluginHost
{
public:
    explicit PluginHost (PluginCatalog& catalog);

    /** Loads the plug-in of descriptor, restores state (a component state)
        and prepares it for sampleRate. nullptr when it is not installed or
        cannot be used here (error says why, for the log). */
    std::shared_ptr<PluginSlot> create (const TrackPluginDescriptor& descriptor, const juce::MemoryBlock* state,
                                        double sampleRate, juce::String& error);

    /** The same for an instrument: no inputs, the main output stereo, the
        other outputs off until an output channel takes them. */
    std::shared_ptr<InstrumentSlot> createInstrument (const TrackPluginDescriptor& descriptor, const juce::MemoryBlock* state,
                                                      double sampleRate, juce::String& error);
    /** An instrument no track has any more, for another track: as a new one. */
    std::shared_ptr<InstrumentSlot> reuseInstrument (InstrumentSlot& old, const TrackPluginDescriptor& descriptor,
                                                     const juce::MemoryBlock* state, double sampleRate);
    /** PluginStateDocument.format of an instrument's settings: the Mac's
        Audio Unit state for MyDAW's own instruments, a component state otherwise. */
    static juce::String instrumentStateFormat (const TrackPluginDescriptor& descriptor);

    PluginCatalog& catalog() { return pluginCatalog; }
    /** The play head every plug-in gets (audio thread). */
    EnginePlayHead& playHead() { return enginePlayHead; }
    /** PluginStateDocument.format of the settings of descriptor's plug-in. */
    static juce::String stateFormat (const TrackPluginDescriptor& descriptor);

private:
    PluginCatalog& pluginCatalog;
    EnginePlayHead enginePlayHead;
    juce::AudioPluginFormatManager formats;
    std::map<juce::String, std::vector<juce::PluginDescription>> typesByBundle;
    std::shared_ptr<PluginSlot> makeSlot (const TrackPluginDescriptor& descriptor, const juce::MemoryBlock* state,
                                          double sampleRate, juce::String& error);
    std::shared_ptr<InstrumentSlot> makeInstrumentSlot (const TrackPluginDescriptor& descriptor, const juce::MemoryBlock* state,
                                                        double sampleRate, juce::String& error);
    const std::vector<juce::PluginDescription>& typesIn (const juce::String& bundlePath);
};
} // namespace mydaw
