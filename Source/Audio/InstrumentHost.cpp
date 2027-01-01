// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "InstrumentHost.h"
#include "PluginGuard.h"
#include "../Platform/ProcessUtils.h"
#include "SoundLoading.h"
#include "../Models/Vst3Preset.h"

#include <algorithm>
#include <map>
#include <thread>

namespace mydaw
{
namespace
{
constexpr int maximumChannels = 64;
constexpr size_t juceMagicLength = 15;   // "JUCEPrivateData"

/** A JUCE plug-in's VST3 component state is its own state followed by
    JUCE's private data; the Mac's Audio Unit state is the plug-in's state alone. */
juce::MemoryBlock withoutJuceTrailer (const juce::MemoryBlock& state)
{
    const auto size = state.getSize();
    const auto* bytes = static_cast<const char*> (state.getData());
    if (size < juceMagicLength + 16 || std::memcmp (bytes + size - juceMagicLength, "JUCEPrivateData", juceMagicLength) != 0)
        return state;
    juce::uint64 privateSize = 0;
    std::memcpy (&privateSize, bytes + size - juceMagicLength - sizeof (juce::uint64), sizeof (juce::uint64));
    privateSize = juce::ByteOrder::swapIfBigEndian (privateSize);
    const juce::uint64 trailer = privateSize + juceMagicLength + 2 * sizeof (juce::uint64);
    if (trailer > size)
        return state;
    return juce::MemoryBlock (bytes, (size_t) (size - trailer));
}

} // namespace

// InstrumentSlot ------------------------------------------------------------------

InstrumentSlot::InstrumentSlot (juce::String pluginID, std::unique_ptr<juce::AudioPluginInstance> plugin, juce::String stateFormat)
    : id (std::move (pluginID)), instance (std::move (plugin)), format (std::move (stateFormat))
{
    // Room for every bus at its widest, so the buffer never moves once the
    // audio thread has it.
    const int busCount = std::max (1, instance->getBusCount (false));
    int channels = 0;
    for (int i = 0; i < busCount; ++i)
        if (auto* bus = instance->getBus (false, i))
            channels += std::max ({ 2, bus->getNumberOfChannels(), bus->getDefaultLayout().size() });
    channels = juce::jlimit (2, maximumChannels, std::max (channels, instance->getTotalNumOutputChannels()));
    outputs.setSize (channels, maximumBlock);
    outputs.clear();
    zeros.calloc (maximumBlock);
    busOffsets.assign ((size_t) busCount, -1);
    busWidths.assign ((size_t) busCount, 0);
    channelPointers.assign ((size_t) busCount * 2, zeros.get());
    midi.ensureSize (32768);
    updateBusMap();
}

InstrumentSlot::~InstrumentSlot()
{
    takePlugin();
}

std::unique_ptr<juce::AudioPluginInstance> InstrumentSlot::takePlugin()
{
    if (instance != nullptr && rate.exchange (0.0) > 0.0)
        guardedPluginCall ("releaseResources", false, [&] { instance->releaseResources(); return true; });
    return std::move (instance);
}

bool InstrumentSlot::prepare (double sampleRate)
{
    if (sampleRate <= 0.0)
        return true;
    wantedRate = sampleRate;
    suspend();
    const bool wasPrepared = rate.exchange (0.0) > 0.0;
    const bool done = guardedPluginCall ("prepare", false, [&]
    {
        if (wasPrepared)
            instance->releaseResources();
        instance->setRateAndBufferSizeDetails (sampleRate, maximumBlock);
        instance->prepareToPlay (sampleRate, maximumBlock);
        updateBusMap();
        latencyFrames.store (std::max (0, instance->getLatencySamples()));
        return true;
    });
    if (done)
        rate.store (sampleRate);
    resume();
    return done;
}

void InstrumentSlot::setOffline (bool offline)
{
    guardedPluginCall ("setNonRealtime", false, [&] { instance->setNonRealtime (offline); return true; });
    prepare (wantedRate);
}

bool InstrumentSlot::isLoadingSounds() const
{
    if (format != "binary-plist")   // PluginHost::instrumentStateFormat: not one of MyDAW's own
        return false;
    struct Visitor : juce::ExtensionsVisitor
    {
        bool loading = false;
        void visitVST3Client (const VST3Client& client) override
        {
            loading = SoundLoading::ask (client.getIComponentPtr());
        }
    } visitor;
    instance->getExtensions (visitor);
    return visitor.loading;
}

bool InstrumentSlot::pollLatency()
{
    const int now = std::max (0, instance->getLatencySamples());
    return latencyFrames.exchange (now) != now;
}

void InstrumentSlot::suspend()
{
    suspended.store (true);
    // A block takes a moment, unless the plug-in waits there for this thread.
    const auto start = juce::Time::getMillisecondCounter();
    while (rendering.load())
    {
        if (juce::Time::getMillisecondCounter() - start < 50)
        {
            std::this_thread::yield();
            continue;
        }
        ProcessUtils::dispatchPluginMessages();
        juce::Thread::sleep (1);
    }
}

void InstrumentSlot::resume()
{
    suspended.store (false);
}

std::vector<InstrumentOutputBus> InstrumentSlot::extraOutputBuses() const
{
    std::vector<InstrumentOutputBus> buses;
    const int count = std::min (instance->getBusCount (false), (int) busOffsets.size());
    for (int i = 1; i < count; ++i)
    {
        InstrumentOutputBus bus;
        bus.index = i;
        if (auto* b = instance->getBus (false, i))
            bus.name = b->getName();
        buses.push_back (bus);
    }
    return buses;
}

bool InstrumentSlot::isOutputBusEnabled (int bus) const
{
    if (bus == 0)
        return true;
    auto* b = instance->getBus (false, bus);
    return b != nullptr && b->isEnabled();
}

void InstrumentSlot::setEnabledOutputBuses (const std::set<int>& wanted)
{
    const int count = std::min (instance->getBusCount (false), (int) busOffsets.size());
    bool same = true;
    for (int i = 1; i < count; ++i)
        same = same && isOutputBusEnabled (i) == (wanted.count (i) > 0);
    if (same)
        return;

    auto layout = instance->getBusesLayout();
    auto proposed = layout;
    for (int i = 1; i < count && i < proposed.outputBuses.size(); ++i)
    {
        auto set = juce::AudioChannelSet::disabled();
        if (wanted.count (i) > 0)
        {
            auto* bus = instance->getBus (false, i);
            set = bus != nullptr && ! bus->getDefaultLayout().isDisabled() ? bus->getDefaultLayout() : juce::AudioChannelSet::stereo();
        }
        proposed.outputBuses.getReference (i) = set;
    }
    int channels = 0;
    for (const auto& set : proposed.outputBuses)
        channels += set.size();
    if (channels > outputs.getNumChannels())
        return;

    suspend();
    const double prepared = rate.exchange (0.0);
    if (guardedPluginCall ("setBusesLayout", false, [&]
        {
            if (prepared > 0.0)
                instance->releaseResources();
            if (! instance->setBusesLayout (proposed))
                instance->setBusesLayout (layout);
            if (prepared > 0.0)
            {
                instance->setRateAndBufferSizeDetails (prepared, maximumBlock);
                instance->prepareToPlay (prepared, maximumBlock);
            }
            updateBusMap();
            return true;
        }))
        rate.store (prepared);
    resume();
}

void InstrumentSlot::updateBusMap()
{
    // The message thread, while the audio thread stays away.
    std::fill (busOffsets.begin(), busOffsets.end(), -1);
    std::fill (busWidths.begin(), busWidths.end(), 0);
    const int count = std::min (instance->getBusCount (false), (int) busOffsets.size());
    for (int i = 0; i < count; ++i)
    {
        auto* bus = instance->getBus (false, i);
        if (bus == nullptr || ! bus->isEnabled() || bus->getNumberOfChannels() == 0)
            continue;
        const int first = instance->getChannelIndexInProcessBlockBuffer (false, i, 0);
        if (first < 0 || first + bus->getNumberOfChannels() > outputs.getNumChannels())
            continue;
        busOffsets[(size_t) i] = first;
        busWidths[(size_t) i] = bus->getNumberOfChannels();
    }
}

void InstrumentSlot::setPlan (MIDIPlaybackPlan plan)
{
    currentPlan = plan;
    planSwap.publish (std::make_unique<MIDIPlaybackPlan> (std::move (plan)));
    if (currentLoop.isRepeating())
        publishTurns();
}

void InstrumentSlot::setLoop (const TransportLoop& loop)
{
    if (loop == currentLoop)
        return;
    currentLoop = loop;
    publishTurns();
}

void InstrumentSlot::publishTurns()
{
    auto turns = std::make_unique<Turns>();
    turns->loop = currentLoop;
    if (currentLoop.isRepeating())
        turns->messages = currentPlan.returnMessages (currentLoop.start, currentLoop.end);
    turnsSwap.publish (std::move (turns));
}

void InstrumentSlot::queueChase (const std::vector<juce::uint32>& messages)
{
    for (auto message : messages)
        push (message);
}

void InstrumentSlot::enqueue (juce::uint32 packed)
{
    push (packed);
}

void InstrumentSlot::push (juce::uint32 packed)
{
    const juce::SpinLock::ScopedLockType lock (producerLock);
    const auto scope = queue.write (1);
    if (scope.blockSize1 > 0)
        queueData[(size_t) scope.startIndex1] = packed;
    else if (scope.blockSize2 > 0)
        queueData[(size_t) scope.startIndex2] = packed;
}

void InstrumentSlot::silence()
{
    for (juce::uint32 channel = 0; channel < 16; ++channel)
    {
        push (0xB0 | channel | 64u << 8 | 3u << 24);
        push (0xB0 | channel | 123u << 8 | 3u << 24);
    }
}

std::optional<juce::MemoryBlock> InstrumentSlot::captureState()
{
    using State = std::optional<juce::MemoryBlock>;
    auto state = guardedPluginCall ("captureState", State(), [&] { return Vst3State::capture (*instance); });
    if (state.has_value() && format == "binary-plist")
        return withoutJuceTrailer (*state);
    return state;
}

void InstrumentSlot::setTrackName (const juce::String& name)
{
    if (trackName == name)
        return;
    trackName = name;
    juce::AudioProcessor::TrackProperties properties;
    properties.name = name;
    guardedPluginCall ("updateTrackProperties", false, [&] { instance->updateTrackProperties (properties); return true; });
}

bool InstrumentSlot::restoreState (const juce::MemoryBlock& state)
{
    // A JUCE plug-in takes its own state without the trailer as well.
    suspend();
    const bool done = guardedPluginCall ("restoreState", false, [&] { return Vst3State::restore (*instance, state); });
    resume();
    return done;
}

// Audio thread ----------------------------------------------------------------------

void InstrumentSlot::startPlayback (juce::int64 from) noexcept
{
    playing = true;
    stopRequested = false;
    renderFrom = std::max<juce::int64> (0, from);
    needsSeek = true;
    isNewStart = true;
}

void InstrumentSlot::stopPlayback() noexcept
{
    if (playing)
        stopRequested = true;
    playing = false;
}

void InstrumentSlot::send (juce::uint32 packed, int offset, bool tracksNote) noexcept
{
    const juce::uint8 bytes[3] = { (juce::uint8) (packed & 0xFF), (juce::uint8) (packed >> 8 & 0x7F), (juce::uint8) (packed >> 16 & 0x7F) };
    const int length = juce::jlimit (1, 3, (int) (packed >> 24));
    if (tracksNote)
    {
        const int kind = bytes[0] & 0xF0;
        const int key = (bytes[0] & 0x0F) << 7 | bytes[1];
        if (kind == 0x90 && bytes[2] > 0)
        {
            if (activeNotes[(size_t) key] < 255)
                ++activeNotes[(size_t) key];
        }
        else if ((kind == 0x80 || kind == 0x90) && activeNotes[(size_t) key] > 0)
        {
            --activeNotes[(size_t) key];
        }
    }
    midi.addEvent (bytes, length, offset);
}

void InstrumentSlot::addSilence() noexcept
{
    for (juce::uint32 channel = 0; channel < 16; ++channel)
    {
        send (0xB0 | channel | 64u << 8 | 3u << 24, 0, false);
        send (0xB0 | channel | 123u << 8 | 3u << 24, 0, false);
    }
}

void InstrumentSlot::releaseActiveNotes (int offset) noexcept
{
    for (int key = 0; key < 16 * 128; ++key)
        if (activeNotes[(size_t) key] > 0)
        {
            activeNotes[(size_t) key] = 0;
            send (0x80u | (juce::uint32) (key >> 7) | (juce::uint32) (key & 0x7F) << 8 | 3u << 24, offset, false);
        }
}

void InstrumentSlot::reconcileActiveNotes() noexcept
{
    // A sounding note the new plan still releases before it sounds again
    // plays on; any other (deleted, moved away) is released now.
    for (int key = 0; key < 16 * 128; ++key)
    {
        if (activeNotes[(size_t) key] == 0)
            continue;
        bool releasedLater = false;
        if (renderPlan != nullptr)
            for (size_t i = cursor; i < renderPlan->messages.size(); ++i)
            {
                const auto message = renderPlan->messages[i];
                const int status = (int) (message & 0xFF);
                const int kind = status & 0xF0;
                if ((kind == 0x80 || kind == 0x90) && ((status & 0x0F) << 7 | (int) (message >> 8 & 0x7F)) == key)
                {
                    releasedLater = kind == 0x80 || (message >> 16 & 0x7F) == 0;
                    break;
                }
            }
        if (releasedLater)
            continue;
        activeNotes[(size_t) key] = 0;
        send (0x80u | (juce::uint32) (key >> 7) | (juce::uint32) (key & 0x7F) << 8 | 3u << 24, 0, false);
    }
}

size_t InstrumentSlot::lowerBound (juce::int64 frame) const noexcept
{
    if (renderPlan == nullptr)
        return 0;
    return (size_t) (std::lower_bound (renderPlan->frames.begin(), renderPlan->frames.end(), frame) - renderPlan->frames.begin());
}

/** The plan's messages in the clock frames [firstClock, firstClock + frames). */
void InstrumentSlot::playPlan (juce::int64 firstClock, int frames) noexcept
{
    const auto* turns = turnsSwap.acquire();
    const auto loop = turns != nullptr ? turns->loop : TransportLoop();
    const auto& planFrames = renderPlan->frames;
    // One stretch, or more when a repeated range turns back in this cycle.
    for (int done = 0; done < frames;)
    {
        const auto clock = firstClock + done;
        const auto position = loop.position (clock);
        const auto count = (int) std::min<juce::int64> (frames - done, loop.framesLeft (position));
        if (isNewStart)
        {
            isNewStart = false;
            renderOffset = clock - position;
        }
        else if (clock - position != renderOffset)
        {
            renderOffset = clock - position;
            if (loop.isRepeating())
            {
                releaseActiveNotes (done);
                for (auto message : turns->messages)
                    send (message, done, false);
                // Not position: a cycle without the plug-in may have missed the turn.
                cursor = lowerBound (loop.start);
            }
            else
                needsSeek = true;
        }
        if (needsSeek)
        {
            needsSeek = false;
            cursor = lowerBound (position + std::max<juce::int64> (0, renderFrom - clock));
        }
        if (needsReconcile)
        {
            needsReconcile = false;
            reconcileActiveNotes();
        }
        for (; cursor < planFrames.size() && planFrames[cursor] < position + count; ++cursor)
        {
            const auto frame = planFrames[cursor];
            if (frame + renderOffset >= renderFrom)
                // A message a late cycle missed goes out at the start of this one.
                send (renderPlan->messages[cursor], done + (int) std::max<juce::int64> (0, frame - position), true);
        }
        done += count;
    }
}

void InstrumentSlot::render (juce::int64 firstClock, int frames, double deviceRate) noexcept
{
    std::fill (channelPointers.begin(), channelPointers.end(), zeros.get());
    rendering.store (true);
    const double prepared = rate.load (std::memory_order_relaxed);
    if (suspended.load() || prepared <= 0.0 || std::abs (prepared - deviceRate) > 0.5 || frames <= 0 || frames > maximumBlock)
    {
        rendering.store (false);
        return;
    }

    midi.clear();
    if (auto* plan = planSwap.acquire(); plan != renderPlan)
    {
        renderPlan = plan;
        needsSeek = true;
        needsReconcile = playing;
    }
    if (stopRequested)
    {
        stopRequested = false;
        releaseActiveNotes (0);
        addSilence();
    }
    {
        const int ready = queue.getNumReady();
        const auto scope = queue.read (ready);
        for (int i = 0; i < scope.blockSize1; ++i)
            send (queueData[(size_t) (scope.startIndex1 + i)], 0, false);
        for (int i = 0; i < scope.blockSize2; ++i)
            send (queueData[(size_t) (scope.startIndex2 + i)], 0, false);
    }
    if (playing && renderPlan != nullptr)
        playPlan (firstClock, frames);

    const int channels = std::min (outputs.getNumChannels(), std::max (instance->getTotalNumOutputChannels(), instance->getTotalNumInputChannels()));
    float* pointers[maximumChannels];
    for (int c = 0; c < channels; ++c)
    {
        pointers[c] = outputs.getWritePointer (c);
        juce::FloatVectorOperations::clear (pointers[c], frames);
    }
    juce::AudioBuffer<float> buffer (pointers, channels, frames);
    instance->processBlock (buffer, midi);

    for (size_t bus = 0; bus < busOffsets.size(); ++bus)
    {
        const int first = busOffsets[bus];
        if (first < 0 || first >= channels)
            continue;
        const int width = busWidths[bus];
        channelPointers[bus * 2] = outputs.getReadPointer (first);
        channelPointers[bus * 2 + 1] = outputs.getReadPointer (width > 1 && first + 1 < channels ? first + 1 : first);
    }
    rendering.store (false);
}

const float* InstrumentSlot::busChannel (int bus, int side) const noexcept
{
    const auto index = (size_t) bus * 2 + (size_t) (side != 0 ? 1 : 0);
    return bus >= 0 && index < channelPointers.size() ? channelPointers[index] : zeros.get();
}
} // namespace mydaw
