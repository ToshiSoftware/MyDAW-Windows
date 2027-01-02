// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "AudioEngine.h"
#include "ARATempoBridge.h"
#include "CheckedWriter.h"
#include "../Models/Audibility.h"
#include "../Models/ProjectState.h"
#include "../Models/RecordingFileName.h"
#include "../Models/Takes.h"
#include "../Models/VolumeAutomation.h"
#include "../Models/Vst3Preset.h"
#include "../Platform/ProcessUtils.h"

namespace mydaw
{
namespace
{
constexpr double clickDuration = 0.045;
constexpr int writerBufferSeconds = 10;
/** How often the length goes into the header of a recording: what a crash leaves can be read up to there. */
constexpr int writerFlushSeconds = 5;

/** What a track's plan depends on: a new plan is made only when this changes. */
juce::String planKey (const TrackDocument& track, const juce::File& folder)
{
    juce::String key = folder.getFullPathName();
    for (const auto& c : track.clips)
    {
        key << '|' << c.id << ',' << c.filePath << ',' << c.startTime << ',' << c.sourceStartTime << ','
            << c.duration << ',' << c.originalDuration << ',' << c.gainDB << ',' << (int) c.isMuted << ','
            << c.fadeInDuration << ',' << c.fadeOutDuration << ',' << (int) c.fadeInCurve.kind << ','
            << c.fadeInCurve.midpoint << ',' << (int) c.fadeOutCurve.kind << ',' << c.fadeOutCurve.midpoint;
    }
    return key;
}

void updatePeak (std::atomic<float>& peak, float value) noexcept
{
    if (value > peak.load (std::memory_order_relaxed))
        peak.store (value, std::memory_order_relaxed);
}

float absolutePeak (const float* data, int frames) noexcept
{
    const auto range = juce::FloatVectorOperations::findMinAndMax (data, frames);
    return std::max (std::abs (range.getStart()), std::abs (range.getEnd()));
}

/** Multiplies by a gain moving linearly from `from` to `to` over the block. */
void applyRamp (float* data, int frames, float from, float to) noexcept
{
    if (from == to)
    {
        juce::FloatVectorOperations::multiply (data, to, frames);
        return;
    }
    const float step = (to - from) / (float) frames;
    for (int i = 0; i < frames; ++i)
        data[i] *= from + step * (float) (i + 1);
}

/** Balance pan of a stereo signal (the far side turns down), times gain. */
std::pair<float, float> balance (float gain, float pan) noexcept
{
    return { gain * (pan > 0.0f ? 1.0f - pan : 1.0f), gain * (pan < 0.0f ? 1.0f + pan : 1.0f) };
}

/** The line the engine applies: none while [A] is off (bypassed, the dots kept). */
std::vector<VolumeAutomationPoint> activeLine (bool enabled, const std::vector<VolumeAutomationPoint>& points)
{
    return enabled ? points : std::vector<VolumeAutomationPoint> {};
}

bool sameLine (const std::vector<VolumeAutomationPoint>& a, const std::vector<VolumeAutomationPoint>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].time != b[i].time || a[i].level != b[i].level || a[i].curve != b[i].curve)
            return false;
    return true;
}
void makeClick (juce::AudioBuffer<float>& buffer, double sampleRate, double frequency, double amplitude)
{
    const int length = std::max (1, (int) std::round (clickDuration * sampleRate));
    buffer.setSize (1, length);
    auto* data = buffer.getWritePointer (0);
    for (int i = 0; i < length; ++i)
    {
        const double t = i / sampleRate;
        const double progress = (double) i / length;
        data[i] = (float) (std::sin (juce::MathConstants<double>::twoPi * frequency * t) * (1.0 - progress) * amplitude);
    }
}
} // namespace

void AudioEngine::Automation::set (std::vector<VolumeAutomationPoint> points)
{
    if (hasPublished && sameLine (points, published))
        return;
    published = points;
    hasPublished = true;
    curve.publish (std::make_unique<AutomationCurve> (AutomationCurve { std::move (points) }));
}

AudioEngine::AudioEngine (AudioDeviceService& d, PluginCatalog& catalog) : devices (d), host (catalog), load (d.manager())
{
    for (auto& p : inputPeaks)
        p.store (0.0f);
    graphSwap.publish (std::make_unique<Graph>());
    tempoSwap.publish (std::make_unique<TempoMap>());
    tempoBridge = std::make_unique<ARATempoBridge> ([this] { return currentTempoMap; }, [this] { return playing || exportRun != nullptr; });
    masterAutomation.set ({});
    writerThread.startThread();
    midiInputService.onMessage = [this] (juce::uint32 packed, double timeMs) { receiveLiveMIDI (packed, timeMs); };
    devices.manager().addAudioCallback (this);
    startTimerHz (30);
}

AudioEngine::~AudioEngine()
{
    stopTimer();
    if (exportRun != nullptr)
        finishExport();
    stop();
    devices.manager().removeAudioCallback (this);
    deviceRunning.store (false);
    collectAbandonedSessions();
    for (auto& [id, channel] : channels)
        if (channel->renderer != nullptr)
            TrackStreamer::instance().remove (channel->renderer.get());
    writerThread.stopThread (2000);
}

// Project ----------------------------------------------------------------------

void AudioEngine::syncTracks (const ProjectDocument& doc, const juce::File& projectFolder)
{
    const double sr = rate.load() > 0.0 ? rate.load() : 48000.0;
    if (rendererRate <= 0.0)
        rendererRate = sr;

    std::map<juce::String, const TrackDocument*> byID;
    for (const auto& track : doc.tracks)
        byID.emplace (track.id, &track);

    std::map<juce::String, std::shared_ptr<Channel>> next;
    for (const auto& track : doc.tracks)
    {
        if (Takes::isTake (track))
            continue;   // no channel: a take only holds clips for its track
        const auto source = track.kind == "audio" ? Source::clips
                          : track.kind == "instrument" ? Source::instrument
                          : track.kind == "instrumentOutput" ? Source::instrumentOutput
                          : track.kind == "bus" ? Source::none : Source::clips;
        if (next.count (track.id) != 0)
            continue;
        std::shared_ptr<Channel> channel;
        if (auto it = channels.find (track.id); it != channels.end() && it->second->source == source)
            channel = it->second;
        else
        {
            channel = std::make_shared<Channel>();
            channel->id = track.id;
            channel->source = source;
            if (source == Source::clips)
            {
                channel->renderer = std::make_shared<TrackRenderer> (rendererRate);
                TrackStreamer::instance().add (channel->renderer);
            }
        }
        channel->kind = track.kind;
        channel->parentID = track.parentTrackID.value_or (juce::String());
        channel->destinationID = resolvedDestination (track, byID);
        channel->outputBus = (int) juce::jlimit<juce::int64> (0, 255, track.outputBus);
        if (channel->renderer != nullptr)
        {
            const auto& played = Takes::playedTrack (doc, track);
            const auto key = planKey (played, projectFolder);
            if (key != channel->planKey)
            {
                channel->plan = TrackPlaybackPlan::make (played, projectFolder);
                channel->planKey = key;
                channel->renderer->setPlan (channel->plan);
            }
        }
        if (source == Source::instrument)
            channel->midiClips = track.midiClips;
        next[track.id] = channel;
    }

    for (auto& [id, channel] : channels)
        if (auto it = next.find (id); (it == next.end() || it->second != channel) && channel->renderer != nullptr)
            TrackStreamer::instance().remove (channel->renderer.get());
    channels = std::move (next);

    // Sources before destinations: by the number of channels to MASTER,
    // farthest first, else in the document's order.
    std::map<juce::String, int> depth;
    std::function<int (const juce::String&)> depthOf = [&] (const juce::String& id) -> int
    {
        if (auto it = depth.find (id); it != depth.end())
            return it->second;
        depth[id] = 0;   // a loop cannot happen (resolvedDestination); this only bounds it
        const auto& destination = channels[id]->destinationID;
        const int d = destination.isEmpty() || channels.count (destination) == 0 ? 0 : 1 + depthOf (destination);
        depth[id] = d;
        return d;
    };
    std::vector<juce::String> order;
    for (const auto& track : doc.tracks)
        if (channels.count (track.id) != 0 && std::find (order.begin(), order.end(), track.id) == order.end())
            order.push_back (track.id);
    for (const auto& id : order)
        depthOf (id);
    std::stable_sort (order.begin(), order.end(), [&] (const auto& a, const auto& b) { return depth[a] > depth[b]; });
    channelOrder = std::move (order);

    // FX channels and the sends to them (a send exists for every entry in a
    // track's fxSends, as the Mac wires a gain node for each).
    std::map<juce::String, std::shared_ptr<FXBus>> nextFX;
    std::vector<juce::String> nextFXOrder;
    for (const auto& fx : doc.fxChannels)
    {
        auto it = fxBuses.find (fx.id);
        auto bus = it != fxBuses.end() ? it->second : std::make_shared<FXBus>();
        bus->id = fx.id;
        nextFX[fx.id] = bus;
        nextFXOrder.push_back (fx.id);
    }
    fxBuses = std::move (nextFX);
    fxOrder = std::move (nextFXOrder);

    std::map<std::pair<juce::String, juce::String>, std::shared_ptr<SendSlot>> nextSlots;
    juce::String key;
    for (const auto& id : channelOrder)
        key << id << ';';
    key << '|';
    for (const auto& id : fxOrder)
        key << id << ';';
    key << '|';
    for (const auto& track : doc.tracks)
    {
        if (channels.count (track.id) == 0)
            continue;
        for (const auto& send : track.fxSends)
        {
            const auto slotKey = std::make_pair (track.id, send.fxChannelID);
            if (fxBuses.count (send.fxChannelID) == 0 || nextSlots.count (slotKey) != 0)
                continue;
            auto it = sendSlots.find (slotKey);
            nextSlots[slotKey] = it != sendSlots.end() ? it->second : std::make_shared<SendSlot>();
            key << track.id << '>' << send.fxChannelID << ';';
        }
    }
    sendSlots = std::move (nextSlots);

    // Plug-in chains: a loaded plug-in is part of the key, so a chain that
    // changes (or is loaded anew) gives a new graph.
    syncPlugins (doc);
    auto addChain = [&key] (const Chain& chain)
    {
        key << '[';
        for (const auto& slot : chain)
            key << juce::String::toHexString ((juce::pointer_sized_int) slot.get()) << ',';
        key << ']';
    };
    for (const auto& id : channelOrder)
    {
        const auto& c = *channels[id];
        addChain (trackChains[id]);
        key << '>' << c.destinationID << ':' << c.kind;
        const auto instrumentOf = c.source == Source::instrumentOutput ? c.parentID : id;
        if (auto it = instrumentSlots.find (instrumentOf); it != instrumentSlots.end()
            && (c.source == Source::instrument || c.source == Source::instrumentOutput))
            key << ':' << juce::String::toHexString ((juce::pointer_sized_int) it->second.get());
    }
    for (const auto& track : doc.tracks)
        if (track.kind == "instrumentOutput")
            key << '#' << track.id << '=' << track.outputBus;
    for (const auto& id : fxOrder)
        addChain (fxChains[id]);
    addChain (masterChain);

    // Each instrument's outputs that an output channel plays are on.
    std::map<juce::String, std::set<int>> wantedBuses;
    for (const auto& track : doc.tracks)
        if (track.kind == "instrumentOutput" && track.parentTrackID.has_value() && track.outputBus > 0)
            wantedBuses[*track.parentTrackID].insert ((int) track.outputBus);
    for (auto& [trackID, slot] : instrumentSlots)
        slot->setEnabledOutputBuses (wantedBuses[trackID]);

    syncInstrumentPlans (doc.tempoMap);
    updateMixerLevels (doc);
    updateVolumeAutomation (doc);
    if (key != graphKey)
    {
        graphKey = key;
        publishGraph();
    }
    updateLatencies();
}

juce::String AudioEngine::resolvedDestination (const TrackDocument& track, const std::map<juce::String, const TrackDocument*>& byID)
{
    // A bus, or an output channel's own instrument track; never one whose
    // output comes back here (then MASTER, as a missing destination).
    if (! track.outputDestinationID.has_value())
        return {};
    auto it = byID.find (*track.outputDestinationID);
    if (it == byID.end() || it->second->id == track.id)
        return {};
    const auto& destination = *it->second;
    const bool allowed = destination.kind == "bus"
                         || (track.kind == "instrumentOutput" && track.parentTrackID == destination.id && destination.kind == "instrument");
    if (! allowed)
        return {};
    const TrackDocument* current = &destination;
    for (size_t steps = 0; current != nullptr && steps <= byID.size(); ++steps)
    {
        if (current->id == track.id)
            return {};
        if (! current->outputDestinationID.has_value())
            break;
        auto n = byID.find (*current->outputDestinationID);
        current = n != byID.end() ? n->second : nullptr;
    }
    return destination.id;
}

void AudioEngine::syncInstrumentPlans (const TempoMap& tempoMap)
{
    const double sr = rendererRate > 0.0 ? rendererRate : 48000.0;
    planTempoMap = tempoMap;
    for (const auto& [trackID, slot] : instrumentSlots)
    {
        slot->setLoop (transportLoop);   // one loaded while playing
        auto it = channels.find (trackID);
        if (it == channels.end())
            continue;
        auto& c = *it->second;
        // What the plan depends on, hashed: the clips, the tempo, the rate.
        juce::uint64 key = 1469598103934665603ull;
        auto mix = [&key] (juce::int64 value)
        {
            key ^= (juce::uint64) value;
            key *= 1099511628211ull;
        };
        for (const auto& point : tempoMap.tempos())
        {
            mix (point.tick);
            mix ((juce::int64) std::llround (point.bpm * 1.0e6));
            mix (point.isGradual ? 1 : 0);
        }
        mix (-3);
        mix ((juce::int64) std::llround (sr));
        for (const auto& clip : c.midiClips)
        {
            mix (clip.startTick);
            mix (clip.lengthTicks);
            mix (clip.contentOffsetTicks);
            mix (clip.isMuted ? 1 : 0);
            for (const auto& n : clip.notes)
            {
                mix (n.startTick);
                mix (n.lengthTicks);
                mix (n.pitch | n.velocity << 8 | n.channel << 16 | (n.isMuted ? 1 << 24 : 0));
            }
            mix (-1);
            for (const auto& e : clip.events)
            {
                mix (e.tick);
                mix (e.status | e.data1 << 8 | e.data2 << 16);
            }
            mix (-2);
        }
        if (key == c.midiPlanKey && c.midiPlanSlot == slot.get())
            continue;
        if (key != c.midiPlanKey)
        {
            TrackDocument source;
            source.midiClips = c.midiClips;
            c.midiPlan = MIDIPlaybackPlan::make (source, tempoMap, sr);
            c.midiPlanKey = key;
        }
        c.midiPlanSlot = slot.get();
        slot->setPlan (c.midiPlan);
    }
}

bool AudioEngine::updateLatencies()
{
    // Frames, as on the Mac (updateLatencyCompensation), with the same names.
    std::map<juce::String, int> inserts, instrument, chainLatency, trackLatency;
    for (const auto& id : channelOrder)
    {
        inserts[id] = latencyOf (trackChains[id]);
        const auto& c = *channels[id];
        if (c.source == Source::instrument)
            if (auto it = instrumentSlots.find (id); it != instrumentSlots.end())
                instrument[id] = it->second->latency();
        chainLatency[id] = inserts[id] + instrument[id];
    }
    auto downstreamOf = [&] (const juce::String& id)
    {
        int total = 0;
        std::set<juce::String> seen { id };
        auto next = channels[id]->destinationID;
        while (next.isNotEmpty() && channels.count (next) != 0 && seen.insert (next).second)
        {
            total += chainLatency[next] - instrument[next];
            next = channels[next]->destinationID;
        }
        return total;
    };
    for (const auto& id : channelOrder)
        trackLatency[id] = chainLatency[id] + downstreamOf (id);

    // One note stream feeds an instrument's main output and all its output
    // channels: the notes start early by the slowest path, the others wait.
    std::map<juce::String, std::vector<juce::String>> children;
    for (const auto& id : channelOrder)
        if (channels[id]->source == Source::instrumentOutput)
            children[channels[id]->parentID].push_back (id);
    std::map<juce::String, int> alignments, mainAlignments;
    for (const auto& [parent, outputs] : children)
    {
        const int inst = instrument[parent];
        const int mainPath = trackLatency[parent] - inst;
        int slowest = mainPath;
        for (const auto& child : outputs)
            slowest = std::max (slowest, trackLatency[child]);
        mainAlignments[parent] = slowest - mainPath;
        trackLatency[parent] = inst + slowest;
        for (const auto& child : outputs)
        {
            alignments[child] = slowest - trackLatency[child];
            trackLatency[child] = inst + slowest;
        }
    }

    int d = 0;
    for (const auto& [id, chain] : fxChains)
        d = std::max (d, latencyOf (chain));
    bool changed = d != compensation.load();
    compensation.store (d);
    int longest = 0;
    for (const auto& id : channelOrder)
    {
        auto& c = *channels[id];
        const int lat = trackLatency[id];
        longest = std::max (longest, lat);
        const int inst = instrument[c.source == Source::instrumentOutput ? c.parentID : id];
        int wait = 0;
        if (auto a = alignments.find (id); a != alignments.end())
            wait = a->second;
        else if (auto m = mainAlignments.find (id); m != mainAlignments.end())
            wait = m->second;
        const int automationLead = lat + d - inst - wait - inserts[id];
        changed = changed || c.readAhead.load() != lat + d;
        c.readAhead.store (lat + d);
        c.automationLead.store (automationLead);
        c.insertLead.store (automationLead + inserts[id]);
        c.alignDelay.store (wait);
        c.dryDelay.store (c.destinationID.isEmpty() ? d : 0);
    }
    preRoll = d + longest;
    return changed;
}

void AudioEngine::updateVolumeAutomation (const ProjectDocument& doc)
{
    for (const auto& track : doc.tracks)
        if (auto it = channels.find (track.id); it != channels.end())
            it->second->automation.set (activeLine (track.isVolumeAutomationEnabled, track.volumeAutomation));
    masterAutomation.set (activeLine (doc.isMasterVolumeAutomationEnabled, doc.masterVolumeAutomation));
}

void AudioEngine::updateMixerLevels (const ProjectDocument& doc)
{
    const auto audible = Audibility::of (doc);
    std::set<juce::String> armed;
    for (const auto& track : doc.tracks)
    {
        auto it = channels.find (track.id);
        if (it == channels.end())
            continue;
        auto& c = *it->second;
        const bool isMono = track.channelMode == "Mono";
        c.volume.store (track.volume);
        c.pan.store (juce::jlimit (-1.0f, 1.0f, track.pan));
        c.audible.store (audible.tracks.count (track.id) != 0);
        c.dryAudible.store (audible.dryTracks.count (track.id) != 0);
        c.mainSilent.store (audible.silentInstrumentMains.count (track.id) != 0);
        if (track.kind == "instrument" && track.isRecordArmed)
            armed.insert (track.id);
        std::set<juce::String> seen;   // the first send to a channel counts (sendLevel)
        for (const auto& send : track.fxSends)
            if (auto slot = sendSlots.find ({ track.id, send.fxChannelID }); slot != sendSlots.end() && seen.insert (send.fxChannelID).second)
                slot->second->level.store (send.enabled ? std::max (0.0f, send.level) : 0.0f);
        c.mono.store (isMono);
        c.monitor.store (track.isInputMonitoring && track.isRecordArmed && track.kind == "audio");
        c.inputOffset.store ((int) std::max ((juce::int64) 0, track.inputChannelIndex));
        c.inputStereo.store (! isMono);
    }

    for (const auto& fx : doc.fxChannels)
    {
        auto it = fxBuses.find (fx.id);
        if (it == fxBuses.end())
            continue;
        it->second->volume.store (std::max (0.0f, fx.volume));
        it->second->pan.store (juce::jlimit (-1.0f, 1.0f, fx.pan));
        it->second->audible.store (audible.fxChannels.count (fx.id) != 0);
    }
    if (armed != armedInstrumentTracks)
    {
        armedInstrumentTracks = std::move (armed);
        updateLiveMIDITargets();
    }
}

// Plug-ins ---------------------------------------------------------------------

int AudioEngine::latencyOf (const Chain& chain) noexcept
{
    int total = 0;
    for (const auto& slot : chain)
        total += slot->latency();
    return total;
}

void AudioEngine::syncPlugins (const ProjectDocument& doc)
{
    const double sr = rate.load() > 0.0 ? rate.load() : (rendererRate > 0.0 ? rendererRate : 48000.0);
    const int generation = host.catalog().generation();
    std::map<juce::String, std::shared_ptr<PluginSlot>> next;
    std::set<juce::String> unavailable;

    auto build = [&] (const std::vector<TrackPluginDescriptor>& list)
    {
        Chain chain;
        for (const auto& d : list)
        {
            std::shared_ptr<PluginSlot> slot;
            if (auto it = pluginSlots.find (d.id); it != pluginSlots.end())
                slot = it->second;
            else if (auto failed = failedPlugins.find (d.id); failed == failedPlugins.end() || failed->second != generation)
            {
                // Saved settings: the document's (a loaded project, or a copy's).
                std::optional<juce::MemoryBlock> state;
                for (const auto& s : doc.pluginStates)
                    if (s.pluginID == d.id && s.format == PluginHost::stateFormat (d))
                    {
                        juce::MemoryOutputStream decoded;
                        if (juce::Base64::convertFromBase64 (decoded, s.stateData))
                            state = decoded.getMemoryBlock();
                        break;
                    }
                juce::String error;
                slot = host.create (d, state.has_value() ? &*state : nullptr, sr, error);
                if (slot == nullptr)
                {
                    failedPlugins[d.id] = generation;
                    juce::Logger::writeToLog ("Plug-in " + d.name + " unavailable: " + error);
                }
                else
                {
                    failedPlugins.erase (d.id);
                }
            }
            if (slot == nullptr)
            {
                unavailable.insert (d.id);
                continue;
            }
            slot->setEnabled (d.enabled);
            next[d.id] = slot;
            chain.push_back (slot);
        }
        return chain;
    };

    std::map<juce::String, Chain> nextTracks, nextFX;
    for (const auto& track : doc.tracks)
        if (channels.count (track.id) != 0)
            nextTracks[track.id] = build (track.plugins);
    for (const auto& fx : doc.fxChannels)
        nextFX[fx.id] = build (fx.plugins);
    masterChain = build (doc.masterPlugins);

    // Instruments, one per instrument track.
    std::map<juce::String, std::shared_ptr<InstrumentSlot>> nextInstruments;
    for (const auto& track : doc.tracks)
    {
        if (track.kind != "instrument" || ! track.instrument.has_value() || channels.count (track.id) == 0)
            continue;
        const auto& d = *track.instrument;
        std::shared_ptr<InstrumentSlot> slot;
        if (auto it = instrumentSlots.find (track.id); it != instrumentSlots.end() && it->second->id == d.id)
            slot = it->second;
        else if (auto failed = failedPlugins.find (d.id); failed == failedPlugins.end() || failed->second != generation)
        {
            std::optional<juce::MemoryBlock> state;
            for (const auto& s : doc.pluginStates)
                if (s.pluginID == d.id && s.format == PluginHost::instrumentStateFormat (d))
                {
                    juce::MemoryOutputStream decoded;
                    if (juce::Base64::convertFromBase64 (decoded, s.stateData))
                        state = decoded.getMemoryBlock();
                    break;
                }
            juce::String error;
            slot = takeParkedInstrument (d, state.has_value() ? &*state : nullptr, sr);
            if (slot == nullptr)
                slot = host.createInstrument (d, state.has_value() ? &*state : nullptr, sr, error);
            if (slot == nullptr)
            {
                failedPlugins[d.id] = generation;
                juce::Logger::writeToLog ("Instrument " + d.name + " unavailable: " + error);
            }
            else
            {
                failedPlugins.erase (d.id);
            }
        }
        if (slot == nullptr)
        {
            unavailable.insert (d.id);
            continue;
        }
        slot->setTrackName (track.name);   // shown by instruments that ask (VST3 channel context)
        nextInstruments[track.id] = slot;
    }
    for (auto& [trackID, slot] : instrumentSlots)
        if (auto it = nextInstruments.find (trackID); it == nextInstruments.end() || it->second != slot)
        {
            slot->silence();   // the keyboard leaves it
            parkInstrument (slot);
        }

    trackChains = std::move (nextTracks);
    fxChains = std::move (nextFX);
    pluginSlots = std::move (next);   // the dropped ones go when the audio thread lets go of the old graph
    instrumentSlots = std::move (nextInstruments);
    unavailablePlugins = std::move (unavailable);
    masterLatencyFrames.store (latencyOf (masterChain));
    instrumentsChanged();
}

void AudioEngine::instrumentsChanged()
{
    updateLiveMIDITargets();
    std::vector<juce::AudioPluginInstance*> loaded;
    for (const auto& [trackID, slot] : instrumentSlots)
        loaded.push_back (&slot->plugin());
    tempoBridge->setInstruments (loaded);
}

void AudioEngine::updateLiveMIDITargets()
{
    // The keyboard plays the instruments of the armed instrument tracks; one
    // it stops playing is silenced.
    std::vector<std::shared_ptr<InstrumentSlot>> targets;
    for (const auto& id : armedInstrumentTracks)
        if (auto it = instrumentSlots.find (id); it != instrumentSlots.end())
            targets.push_back (it->second);
    {
        const juce::SpinLock::ScopedLockType lock (midiTargetsLock);
        std::swap (targets, midiTargets);
    }
    for (auto& old : targets)   // now the previous ones, released outside the lock
        if (std::find (midiTargets.begin(), midiTargets.end(), old) == midiTargets.end())
            old->silence();
}

void AudioEngine::releasePlugins()
{
    pluginSlots.clear();
    for (auto& [trackID, slot] : instrumentSlots)
        parkInstrument (slot);
    instrumentSlots.clear();
    trackChains.clear();
    fxChains.clear();
    masterChain.clear();
    instrumentsChanged();
    failedPlugins.clear();
    if (onPluginsReleased)
        onPluginsReleased();
    // The effects are gone before the next ones are there, and the old
    // instruments no longer render.
    emptyGraph();
}

/** The audio thread is out of every plug-in when this returns, and stays out
    until publishGraph(). */
void AudioEngine::emptyGraph()
{
    graphKey.clear();   // the next sync publishes one, also when nothing else has changed
    graphSwap.publish (std::make_unique<Graph>());
    const auto deadline = juce::Time::getMillisecondCounter() + 500;
    while (graphSwap.isPending() && deviceRunning.load() && juce::Time::getMillisecondCounter() < deadline)
        juce::Thread::sleep (1);
    if (! deviceRunning.load())
        graphSwap.acquire();   // no audio thread takes it
    graphSwap.collect();
}

std::shared_ptr<InstrumentSlot> AudioEngine::instrumentSlot (const juce::String& trackID) const
{
    auto it = instrumentSlots.find (trackID);
    return it != instrumentSlots.end() ? it->second : nullptr;
}

std::shared_ptr<InstrumentSlot> AudioEngine::instrumentSlotForPlugin (const juce::String& pluginID) const
{
    for (const auto& [trackID, slot] : instrumentSlots)
        if (slot->id == pluginID)
            return slot;
    return nullptr;
}

juce::AudioPluginInstance* AudioEngine::pluginInstance (const juce::String& pluginID) const
{
    if (auto slot = pluginSlot (pluginID))
        return &slot->plugin();
    if (auto slot = instrumentSlotForPlugin (pluginID))
        return &slot->plugin();
    return nullptr;
}

void AudioEngine::sendMIDI (const juce::String& trackID, juce::uint32 packed)
{
    if (auto slot = instrumentSlot (trackID); slot != nullptr && ! renderingOffline.load())
        slot->enqueue (packed);
}

void AudioEngine::receiveLiveMIDI (juce::uint32 packed, double timeMs)
{
    const juce::SpinLock::ScopedLockType lock (midiTargetsLock);
    if (capturingMIDI && capturedMIDI.size() < 100000)
        capturedMIDI.emplace_back (timeMs, packed);
    if (renderingOffline.load())
        return;   // keys nobody hears must not get into the file
    for (auto& slot : midiTargets)
        slot->enqueue (packed);
}

double AudioEngine::heardTimeAt (double timeMs) const
{
    const double sr = rate.load();
    if (sr <= 0.0)
        return startTime;
    double t0 = 0.0;
    juce::int64 frame = 0;
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        const auto before = clockSequence.load (std::memory_order_acquire);
        t0 = clockTimeMs.load (std::memory_order_relaxed);
        frame = clockFrame.load (std::memory_order_relaxed);
        if ((before & 1) == 0 && clockSequence.load (std::memory_order_acquire) == before)
            break;
    }
    const double position = (double) frame + (timeMs - t0) * 0.001 * sr;
    // Keys played before the transport moved count as played at its start.
    return std::max (startTime, (position - outputLatency.load() - masterLatencyFrames.load()) / sr);
}

std::vector<AudioEngine::CapturedMIDI> AudioEngine::drainCapturedMIDI()
{
    std::vector<std::pair<double, juce::uint32>> taken;
    {
        const juce::SpinLock::ScopedLockType lock (midiTargetsLock);
        std::swap (taken, capturedMIDI);
    }
    std::vector<CapturedMIDI> result;
    result.reserve (taken.size());
    for (const auto& [timeMs, message] : taken)
        result.push_back ({ heardTimeAt (timeMs), message });
    return result;
}

void AudioEngine::setPluginEnabled (const juce::String& pluginID, bool enabled)
{
    if (auto slot = pluginSlot (pluginID))
        slot->setEnabled (enabled);
}

std::shared_ptr<PluginSlot> AudioEngine::pluginSlot (const juce::String& pluginID) const
{
    auto it = pluginSlots.find (pluginID);
    return it != pluginSlots.end() ? it->second : nullptr;
}

std::optional<PluginStateDocument> AudioEngine::capturePluginState (const juce::String& pluginID) const
{
    std::optional<juce::MemoryBlock> state;
    juce::String format;
    if (auto slot = pluginSlot (pluginID))
    {
        state = slot->captureState();
        format = slot->stateFormat();
    }
    else if (auto instrument = instrumentSlotForPlugin (pluginID))
    {
        state = instrument->captureState();
        format = instrument->stateFormat();
    }
    if (! state.has_value())
        return std::nullopt;
    PluginStateDocument d;
    d.pluginID = pluginID;
    d.stateData = juce::Base64::toBase64 (state->getData(), state->getSize());
    d.format = format;
    return d;
}

double AudioEngine::masterPluginLatency() const
{
    const double sr = rate.load();
    return sr > 0.0 ? masterLatencyFrames.load() / sr : 0.0;
}

void AudioEngine::Delay::allocate (double sampleRate)
{
    size = (int) std::ceil (sampleRate) + maxChunkFrames;
    buffer.setSize (2, size);
    buffer.clear();
    position = 0;
}

void AudioEngine::Delay::process (float* left, float* right, int frames, int delay) noexcept
{
    if (size <= 0)
        return;
    delay = juce::jlimit (0, size - 1, delay);
    auto* bl = buffer.getWritePointer (0);
    auto* br = buffer.getWritePointer (1);
    for (int i = 0; i < frames; ++i)
    {
        bl[position] = left[i];
        br[position] = right[i];
        int read = position - delay;
        if (read < 0)
            read += size;
        left[i] = bl[read];
        right[i] = br[read];
        if (++position == size)
            position = 0;
    }
}

void AudioEngine::setTempoMap (const TempoMap& tempoMap)
{
    if (tempoMap == currentTempoMap)
        return;
    currentTempoMap = tempoMap;
    tempoSwap.publish (std::make_unique<TempoMap> (tempoMap));
    tempoBridge->songChanged();
    // The repeated range stays at its beats.
    updateTransportLoop (false);
}

// Repeating a range --------------------------------------------------------------

std::optional<std::pair<double, double>> AudioEngine::repeatSeconds() const
{
    if (! repeatBeats.has_value())
        return std::nullopt;
    const double start = currentTempoMap.secondsAtBeat (repeatBeats->first);
    const double end = currentTempoMap.secondsAtBeat (repeatBeats->second);
    if (! (end - start >= TransportLoop::minimumSeconds && end < 1.0e9))   // nor what is no number
        return std::nullopt;
    return std::make_pair (start, end);
}

TransportLoop AudioEngine::loopOver (const std::optional<std::pair<double, double>>& range, juce::int64 offset) const
{
    TransportLoop loop;
    loop.offset = offset;
    if (range.has_value())
    {
        const double sr = rate.load();
        loop.start = (juce::int64) std::llround (range->first * sr);
        loop.end = (juce::int64) std::llround (range->second * sr);
    }
    return loop;
}

void AudioEngine::setRepeatRange (const std::optional<std::pair<double, double>>& beats, bool entering)
{
    repeatBeats = beats;
    updateTransportLoop (entering);
}

/** Brings a changed range into the running playback. What the tracks have read
    ahead and the plug-ins are already playing is not touched: when the change
    concerns it, playback starts anew instead, from where it is (or the range's
    start, see start()). */
void AudioEngine::updateTransportLoop (bool entering)
{
    const double sr = rate.load();
    if (! playing || ! isRepeatablePass || sr <= 0.0)
        return;
    const auto clock = (juce::int64) std::llround (heardClock() * sr);
    const auto position = transportLoop.position (clock);
    const auto next = loopOver (repeatSeconds(), clock - position);
    if (next.start == transportLoop.start && next.end == transportLoop.end)
        return;

    // The audio thread is ahead of what is heard, the tracks and the plug-ins of it.
    const auto ahead = position + std::max<juce::int64> (0, renderedFrame.load() - clock) + preRollFrames()
                     + (juce::int64) (0.1 * sr) + 3 * TrackRenderer::blockFrames;
    const auto behind = position - (juce::int64) (0.05 * sr);
    const bool isSettled = next.offset == transportLoop.offset || behind >= transportLoop.start;
    if (ahead >= transportLoop.end || ahead >= next.end || ! isSettled || (entering && position < next.start))
    {
        if (onRestartPlayback)
            onRestartPlayback ((double) position / sr);
        return;
    }
    if (! next.isRepeating() && songEnd.has_value() && (double) position / sr >= *songEnd)
        reachedSongEnd = true;
    applyTransportLoop (next);
}

void AudioEngine::applyTransportLoop (const TransportLoop& loop)
{
    transportLoop = loop;
    lastTimerTime = currentTime();
    for (const auto& id : channelOrder)
        if (auto& r = channels[id]->renderer)
            r->setLoop (loop);
    for (const auto& [trackID, slot] : instrumentSlots)
        slot->setLoop (loop);
    loopSwap.publish (std::make_unique<TransportLoop> (loop));
}

void AudioEngine::setMetronome (bool enabled, double timingOffsetMs, double volume)
{
    metronomeOn.store (enabled);
    metronomeOffsetMs.store (juce::jlimit (-500.0, 500.0, timingOffsetMs));
    metronomeVolume.store (juce::jlimit (0.0, 1.0, volume));
}

void AudioEngine::setMasterVolume (float volume)
{
    masterVolume.store (std::max (0.0f, volume));
}

void AudioEngine::setManualRecordingCompensationMs (double ms)
{
    manualCompensationMs = ms;
}

double AudioEngine::recordingPlacementCompensation() const
{
    const double sr = rate.load();
    // What is heard comes out later by the master plug-ins' latency too.
    const double device = sr > 0.0 ? (inputLatency.load() + outputLatency.load() + masterLatencyFrames.load()) / sr : 0.0;
    return juce::jlimit (-5.0, 5.0, device + manualCompensationMs / 1000.0);
}

// Transport --------------------------------------------------------------------

void AudioEngine::start (const ProjectDocument& doc, const StartOptions& options)
{
    recordingStartResult = RecordingStart::ok;
    if (playing)
        return;
    const double sr = rate.load();
    if (sr <= 0.0 || ! deviceRunning.load())
        return;
    if (std::abs (rendererRate - sr) > 0.5)
        rebuildForSampleRate();

    std::vector<const TrackDocument*> armed;
    if (options.recordArmedTracks)
        for (const auto& t : doc.tracks)
            if (t.kind == "audio" && t.isRecordArmed && channels.count (t.id) != 0)
                armed.push_back (&t);

    const bool midiRecording = options.recordArmedTracks && ! options.midiRecordTracks.empty();
    std::unique_ptr<RecordSession> newSession;
    if (! armed.empty() || midiRecording)
    {
        newSession = createSession (doc, armed, options.recordingsFolder);
        if (newSession == nullptr)
            return;   // better than a recording that leaves nothing
    }
    double from = std::max (0.0, storedTime);
    punchIn = options.punchIn;
    punchOut = options.punchOut;
    rollbackPass = false;
    if (armed.empty() && ! midiRecording)
    {
        punchIn.reset();
        punchOut.reset();
    }
    else if (! punchIn.has_value() && options.rollbackDuration > 0.0)
    {
        // Rollback: play from earlier, record from the playhead on.
        punchIn = from;
        punchOut = std::numeric_limits<double>::infinity();
        from = std::max (0.0, from - options.rollbackDuration);
        rollbackPass = true;
    }
    if (punchIn.has_value() && ! punchOut.has_value())
        punchOut = std::numeric_limits<double>::infinity();

    // While a range is repeated, plain playback stays in it.
    isRepeatablePass = armed.empty() && ! midiRecording && exportRun == nullptr;
    const auto repeated = isRepeatablePass ? repeatSeconds() : std::nullopt;
    if (repeated.has_value() && (from < repeated->first || from >= repeated->second - 0.001))
    {
        from = repeated->first;
        setStoredTime (from);
        if (onReturnToRepeatStart)
            onReturnToRepeatStart (from);
    }

    songEnd = options.songEndTime;
    reachedSongEnd = false;
    startTime = from;
    const auto startFrame = (juce::int64) std::llround (from * sr);

    // Read the first blocks of every track before the transport moves.
    updateLatencies();
    applyTransportLoop (loopOver (repeated, 0));
    for (const auto& id : channelOrder)
        if (auto& r = channels[id]->renderer)
            r->prepare (startFrame);
    const auto deadline = juce::Time::getMillisecondCounter() + 1500;
    for (;;)
    {
        bool ready = true;
        for (const auto& id : channelOrder)
            if (auto& r = channels[id]->renderer)
                ready = ready && r->isReadyToStart();
        if (ready || juce::Time::getMillisecondCounter() > deadline)
            break;
        juce::Thread::sleep (2);
    }
    for (const auto& id : channelOrder)
        if (auto& r = channels[id]->renderer)
            r->start();
    // Each instrument starts in the state its track's events leave it in.
    for (const auto& [trackID, slot] : instrumentSlots)
        if (auto it = channels.find (trackID); it != channels.end())
            slot->queueChase (it->second->midiPlan.chase (startFrame));

    recordPass = ! armed.empty() || midiRecording;
    midiRecordPass = midiRecording;
    if (midiRecording)
    {
        // Never upside down: a file can hold a punch-out before the punch-in.
        const double rangeStart = punchIn.value_or (from);
        midiRange = { rangeStart, std::max (rangeStart, punchOut.value_or (std::numeric_limits<double>::infinity())) };
        const juce::SpinLock::ScopedLockType lock (midiTargetsLock);
        capturedMIDI.clear();
        capturingMIDI = true;
    }
    liveTakes.clear();
    takePunch.reset();
    punchArmedTracks.clear();
    punchState = -1;
    if (recordPass)
    {
        session = std::move (newSession);
        recordingStartTime = from;
        recordingCompensation = recordingPlacementCompensation();
        for (auto* t : armed)
            punchArmedTracks.insert (t->id);
        if (punchIn.has_value())
            takePunch = std::make_pair (*punchIn, *punchOut);
        else
            setRecordingMuted (punchArmedTracks);   // the whole pass
    }

    // The pre-roll: the transport starts early by the plug-in latency so the
    // start position is heard from its first sample.
    const auto firstFrame = startFrame - preRollFrames() - options.leadInFrames;
    renderedFrame.store (firstFrame);
    // Until the first block, keys count from the start (the audio thread
    // writes the clock only while the transport runs).
    clockSequence.fetch_add (1);
    clockTimeMs.store (juce::Time::getMillisecondCounterHiRes());
    clockFrame.store (firstFrame);
    clockSequence.fetch_add (1);
    postCommand (Command::start, firstFrame, session.get(), startFrame);
    playing = true;
    recording = recordPass && ! punchIn.has_value();
    punchRecording = recordPass && punchIn.has_value();
    updatePunchState();
    notify();
}

void AudioEngine::stop (bool atSongEnd)
{
    if (! playing)
        return;
    const double now = currentTime();
    // A device that gives no callbacks never took the recording up.
    const bool neverTaken = session != nullptr && commandSession.exchange (nullptr) == session.get();
    postCommand (Command::stop, 0, nullptr);
    const bool acknowledged = waitForAudioThread();

    for (const auto& id : channelOrder)
    {
        auto& c = *channels[id];
        if (c.renderer == nullptr)
            continue;
        if (const auto underruns = c.renderer->stop(); underruns > 0)
            juce::Logger::writeToLog ("Track " + id + ": " + juce::String (underruns) + " render cycles without data");
        c.renderer->setMuted (false);
    }

    std::vector<RecordedTake> takes;
    bool isIncomplete = false;
    if (session != nullptr)
    {
        auto finished = std::move (session);
        if (! neverTaken && ! acknowledged && deviceRunning.load())
        {
            // The audio thread may still be writing: never free what it uses.
            isIncomplete = ! finished->takes.empty();
            abandonedSessions.push_back (std::move (finished));
        }
        else
        {
            for (auto& take : finished->takes)
            {
                const bool hasFile = closeTake (*take);
                isIncomplete = isIncomplete || take->hasLostFrames();
                if (! hasFile)
                    continue;
                RecordedTake t;
                t.trackID = take->trackID;
                t.file = take->file;
                t.fileTimelineStart = recordingStartTime - recordingCompensation;
                t.punch = takePunch;
                if (atSongEnd && songEnd.has_value())
                    t.songEndCut = songEnd;
                takes.push_back (std::move (t));
            }
        }
    }

    liveTakes.clear();
    const bool endedMIDIRecording = midiRecordPass;
    if (midiRecordPass)
    {
        const juce::SpinLock::ScopedLockType lock (midiTargetsLock);
        capturingMIDI = false;   // what was captured stays for the last drain
    }
    midiRecordPass = false;
    setStoredTime (atSongEnd && songEnd.has_value() ? *songEnd : now);
    playing = recording = punchRecording = recordPass = rollbackPass = false;
    isRepeatablePass = false;
    applyTransportLoop ({});
    punchIn.reset();
    punchOut.reset();
    takePunch.reset();
    punchArmedTracks.clear();
    punchState = -1;
    notify();
    if (endedMIDIRecording && onMIDIRecordingStopped)
        onMIDIRecordingStopped (atSongEnd && songEnd.has_value() ? std::min (now, *songEnd) : now);
    if (! takes.empty() && onTakesRecorded)
        onTakesRecorded (std::move (takes));
    if (isIncomplete && onRecordingWriteFailed)
        onRecordingWriteFailed();
}

/** Flushes the rest and closes the file; false when there is no recording: a
    file without a single frame is deleted. */
bool AudioEngine::closeTake (RecordSession::Take& take)
{
    take.writer.reset();
    if (take.dropped.load() > 0)
        juce::Logger::writeToLog ("Recording " + take.file.getFileName() + ": " + juce::String (take.dropped.load()) + " frames dropped");
    if (take.written.load() == 0)
        take.file.deleteFile();
    else if (take.file.getSize() < take.written.load() * take.numChannels * recordingBits / 8)
        take.writeFailed->store (true);   // the last of it, written as the file was closed
    return take.file.existsAsFile();
}

/** Closes the files of abandoned sessions once the audio thread is done with them. */
void AudioEngine::collectAbandonedSessions()
{
    if (abandonedSessions.empty()
        || (deviceRunning.load() && handledGeneration.load (std::memory_order_acquire) != commandGeneration.load()))
        return;
    for (auto& abandoned : abandonedSessions)
        for (auto& take : abandoned->takes)
            closeTake (*take);
    abandonedSessions.clear();
}

double AudioEngine::currentTime() const
{
    if (! playing)
        return storedTime;
    const double sr = rate.load();
    return sr > 0.0 ? transportLoop.position (heardClock(), sr) : startTime;
}

double AudioEngine::heardClock() const
{
    const auto heard = renderedFrame.load() - outputLatency.load() - masterLatencyFrames.load();
    return std::max (startTime, (double) heard / rate.load());
}

void AudioEngine::setCurrentTime (double seconds)
{
    if (! playing)
        setStoredTime (ProjectFileLimits::seconds (seconds));
}

void AudioEngine::setStoredTime (double t)
{
    storedTime = t;
    idleTime.store (t);
}

std::optional<double> AudioEngine::recordingTakeStart() const
{
    if (! recordPass)
        return std::nullopt;
    return recordingStartTime - recordingCompensation;
}

// Master export ----------------------------------------------------------------

/** Takes the device's place: calls the audio callback without pause until the
    range is in the file. */
class AudioEngine::OfflineRender final : public juce::Thread
{
public:
    // Plug-ins may count on as much stack as the audio threads of a DAW have.
    OfflineRender (AudioEngine& e, ExportRun& r) : juce::Thread ("MyDAW.OfflineRender", 8 << 20), engine (e), run_ (r) {}
    ~OfflineRender() override { finish(); }

    /** On return the thread no longer touches the engine. */
    void finish()
    {
        while (! finish (60.0)) {}
    }

    /** The same, but false when it still runs after the given seconds. */
    bool finish (double seconds)
    {
        run_.wait.cancelled.store (true);
        signalThreadShouldExit();
        const auto end = juce::Time::getMillisecondCounterHiRes() + seconds * 1000.0;
        // Never killed: it may be inside a plug-in, which may itself wait there
        // for the message thread (a singing instrument, until its voice is made).
        while (! waitForThreadToExit (10))
        {
            if (juce::Time::getMillisecondCounterHiRes() >= end)
                return false;
            ProcessUtils::dispatchPluginMessages();
        }
        return true;
    }

    void run() override
    {
        juce::AudioBuffer<float> buffer (2, offlineBlockFrames);
        float* const outputs[] = { buffer.getWritePointer (0), buffer.getWritePointer (1) };
        const auto total = run_.endFrame - run_.startFrame;
        while (! threadShouldExit() && run_.written.load() < total)
        {
            run_.blockStart.store (juce::Time::getMillisecondCounterHiRes());
            try
            {
                engine.audioDeviceIOCallbackWithContext (nullptr, 0, outputs, 2, offlineBlockFrames, {});
            }
            catch (...)
            {
                break;   // ended without the whole range
            }
            if (run_.wait.timedOut.load())
                run_.problem.store (ExportProblem::readTimeout);
            else if (run_.dropped.load() > 0)
                run_.problem.store (ExportProblem::writeFailed);
            // Failed, or the transport was stopped under the render.
            if (run_.problem.load() != ExportProblem::none || ! engine.audioPlaying)
                break;
        }
        run_.blockStart.store (0.0);
        run_.ended.store (true);
    }

private:
    AudioEngine& engine;
    ExportRun& run_;
};

AudioEngine::ExportRun::ExportRun() = default;
AudioEngine::ExportRun::~ExportRun() = default;

AudioEngine::ExportStart AudioEngine::startExport (const ProjectDocument& doc, double rangeStart, double rangeEnd, const juce::File& file,
                                                   bool inRealTime)
{
    if (playing || exportRun != nullptr)
        return ExportStart::playing;
    const double sr = rate.load();
    if (sr <= 0.0 || ! deviceRunning.load())
        return ExportStart::noDevice;
    if (std::abs (rendererRate - sr) > 0.5)
        rebuildForSampleRate();

    file.deleteFile();
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (file);
    if (! static_cast<juce::FileOutputStream*> (stream.get())->openedOk())
        return ExportStart::cannotCreateFile;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                   .withSampleRate (sr)
                                                   .withNumChannels (2)
                                                   .withBitsPerSample (32)
                                                   .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    if (writer == nullptr)
        return ExportStart::cannotCreateFile;

    const double from = std::max (0.0, rangeStart);
    const double to = std::max (from + 0.01, rangeEnd);
    auto run = std::make_unique<ExportRun>();
    run->file = file;
    if (inRealTime)
        run->writer = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (
            new CheckedWriter (std::move (writer), run->writeFailed), writerThread, (int) sr * 8);
    else
        run->fileWriter = std::move (writer);
    run->startFrame = (juce::int64) std::llround (from * sr);
    run->endFrame = run->startFrame + (juce::int64) std::llround ((to - from) * sr);
    run->latency = masterLatencyFrames.load();
    exportRate = sr;
    exportPreviousTime = storedTime;

    if (! inRealTime)
    {
        run->offline = true;
        run->startSeconds = from;
        // A plug-in may report another latency for offline work, and do so a
        // little later: the timer starts the render.
        run->renderFrom = juce::Time::getMillisecondCounter() + 50;
        exportRun = std::move (run);
        enterOfflineRendering();
        setStoredTime (from);
        return ExportStart::started;
    }

    // The audio thread sees the run before the start command.
    audioExport.store (run.get(), std::memory_order_release);
    exportRun = std::move (run);
    setStoredTime (from);
    StartOptions options;
    options.recordArmedTracks = false;
    start (doc, options);
    if (! playing)
    {
        audioExport.store (nullptr);
        exportRun.reset();
        setStoredTime (exportPreviousTime);
        return ExportStart::noDevice;
    }
    return ExportStart::started;
}

/** Off the device, the plug-ins set to offline work; no audio thread runs then. */
void AudioEngine::enterOfflineRendering()
{
    load.setSuspended (true);
    devices.manager().removeAudioCallback (this);   // returns after a callback under way
    deviceRunning.store (false);
    renderingOffline.store (true);
    outputLatency.store (0);   // nothing is heard; the device sets it again
    for (auto& [id, slot] : pluginSlots)
        slot->setOffline (true);
    for (auto& [id, slot] : instrumentSlots)
        slot->setOffline (true);
    publishGraph();            // the compensation's delays start empty
    masterLatencyFrames.store (latencyOf (masterChain));
    updateLatencies();
}

void AudioEngine::beginOfflineRender()
{
    auto& run = *exportRun;
    run.latency = masterLatencyFrames.load();
    blockWait = &run.wait;
    audioExport.store (&run, std::memory_order_release);
    deviceRunning.store (true);   // the render thread serves the callback now
    setStoredTime (run.startSeconds);
    StartOptions options;
    options.recordArmedTracks = false;
    // Whole blocks: a plug-in that works in fixed chunks from its first block
    // (Dexed: 64 frames) then starts notes where it does when playing live.
    const auto lead = (juce::int64) std::llround (offlineLeadSeconds * rate.load());
    options.leadInFrames = (lead + offlineBlockFrames - 1) / offlineBlockFrames * offlineBlockFrames;
    start (ProjectDocument(), options);   // the document is only read for recording
    run.render = std::make_unique<OfflineRender> (*this, run);
    if (! playing || ! run.render->startThread())
        run.ended.store (true);
}

/** Back on the device. The render thread has ended. */
void AudioEngine::leaveOfflineRendering()
{
    // No audio thread runs: its state is set here, so that a start right
    // after this finds the transport and the instruments stopped.
    audioPlaying = false;
    audioSession = nullptr;
    handledGeneration.store (commandGeneration.load());
    blockWait = nullptr;
    for (auto& [id, slot] : instrumentSlots)
    {
        slot->stopPlayback();
        slot->setOffline (false);
    }
    for (auto& [id, slot] : pluginSlots)
        slot->setOffline (false);
    publishGraph();
    masterLatencyFrames.store (latencyOf (masterChain));
    updateLatencies();
    renderingOffline.store (false);
    load.setSuspended (false);
    devices.manager().addAudioCallback (this);
}

bool AudioEngine::isExportRunning() const
{
    if (exportRun == nullptr)
        return false;
    return exportRun->offline ? ! exportRun->ended.load() : playing && ! exportRun->writeFailed->load();
}

AudioEngine::ExportProblem AudioEngine::exportProblem() const
{
    if (exportRun == nullptr)
        return ExportProblem::none;
    return exportRun->writeFailed->load() ? ExportProblem::writeFailed : exportRun->problem.load();
}

bool AudioEngine::areInstrumentSoundsLoading() const
{
    return std::any_of (instrumentSlots.begin(), instrumentSlots.end(), [] (const auto& entry) { return entry.second->isLoadingSounds(); });
}

double AudioEngine::exportFraction() const
{
    if (exportRun == nullptr)
        return 0.0;
    const auto total = exportRun->endFrame - exportRun->startFrame;
    return total > 0 ? std::min (1.0, (double) exportRun->written.load() / (double) total) : 1.0;
}

bool AudioEngine::isExportComplete() const
{
    return exportRun != nullptr && exportRun->written.load() >= exportRun->endFrame - exportRun->startFrame;
}

bool AudioEngine::stopExportRender (double seconds)
{
    return exportRun == nullptr || exportRun->render == nullptr || exportRun->render->finish (seconds);
}

double AudioEngine::exportBlockAge() const
{
    const double start = exportRun != nullptr ? exportRun->blockStart.load() : 0.0;
    return start > 0.0 ? std::max (0.0, (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0) : 0.0;
}

bool AudioEngine::finishExport()
{
    if (exportRun == nullptr)
        return false;
    const bool offline = exportRun->offline;
    if (offline)
    {
        exportRun->render.reset();     // waits for the thread
        deviceRunning.store (false);   // no callback comes any more: stop() waits for none
    }
    // stop() waits for a callback after this: from then on none writes to the run.
    audioExport.store (nullptr, std::memory_order_release);
    const bool wasPlaying = playing;
    stop();
    bool complete = isExportComplete() && exportRun->dropped.load() == 0;
    if (offline)
        complete = exportRun->fileWriter->flush() && complete;
    if (wasPlaying && deviceRunning.load() && handledGeneration.load() != commandGeneration.load())
    {
        // The audio thread did not answer: never free what it may still use.
        juce::ignoreUnused (exportRun.release());
    }
    else
    {
        exportRun->writer.reset();   // flushes the rest and closes the file
        exportRun->fileWriter.reset();
        const auto bytes = (exportRun->endFrame - exportRun->startFrame) * 2 * (juce::int64) sizeof (float);
        complete = complete && ! exportRun->writeFailed->load() && exportRun->file.getSize() >= bytes;
        exportRun.reset();
    }
    if (offline)
        leaveOfflineRendering();
    setStoredTime (exportPreviousTime);
    notify();
    return complete;
}

void AudioEngine::writeExport (ExportRun& run, const float* left, const float* right, int frames) noexcept
{
    // The master plug-ins put out what entered them their latency earlier.
    const auto heard = transportFrame - run.latency;
    const auto from = std::max (heard, run.startFrame);
    const auto to = std::min (heard + frames, run.endFrame);
    if (to <= from)
        return;
    const auto offset = (int) (from - heard);
    const auto count = (int) (to - from);
    const float* data[] = { left + offset, right + offset };
    if (! (run.offline ? run.fileWriter->writeFromFloatArrays (data, 2, count) : run.writer->write (data, count)))
        run.dropped.fetch_add (count, std::memory_order_relaxed);
    run.written.store (to - run.startFrame, std::memory_order_relaxed);
}

// Meters -----------------------------------------------------------------------

void AudioEngine::readMeters()
{
    auto take = [] (std::atomic<float>& l, std::atomic<float>& r) { return StereoPeak { l.exchange (0.0f), r.exchange (0.0f) }; };
    meterReadings.tracks.clear();
    for (auto& [id, c] : channels)
        meterReadings.tracks[id] = take (c->peakLeft, c->peakRight);
    meterReadings.fx.clear();
    for (auto& [id, fx] : fxBuses)
        meterReadings.fx[id] = take (fx->peakLeft, fx->peakRight);
    meterReadings.master = take (masterPeakLeft, masterPeakRight);
    const int inputs = std::min (inputChannels.load(), (int) inputPeaks.size());
    meterReadings.inputs.assign ((size_t) std::max (0, inputs), 0.0f);
    for (int i = 0; i < inputs; ++i)
        meterReadings.inputs[(size_t) i] = inputPeaks[(size_t) i].exchange (0.0f);
    listeners.call ([] (Listener& l) { l.metersChanged(); });
}
// Message thread helpers -------------------------------------------------------

void AudioEngine::postCommand (Command c, juce::int64 frame, RecordSession* s, juce::int64 startFrame)
{
    command.store (c);
    commandFrame.store (frame);
    commandStartFrame.store (startFrame);
    commandSession.store (s);
    commandGeneration.fetch_add (1, std::memory_order_release);
}

bool AudioEngine::waitForAudioThread()
{
    const auto deadline = juce::Time::getMillisecondCounter() + 500;
    while (handledGeneration.load (std::memory_order_acquire) != commandGeneration.load())
    {
        if (! deviceRunning.load() || juce::Time::getMillisecondCounter() > deadline)
            return false;
        juce::Thread::sleep (1);
    }
    return true;
}

void AudioEngine::publishGraph()
{
    auto graph = std::make_unique<Graph>();
    const double sr = rate.load() > 0.0 ? rate.load() : (rendererRate > 0.0 ? rendererRate : 48000.0);
    std::map<juce::String, int> fxIndex;
    for (const auto& id : fxOrder)
    {
        fxIndex[id] = (int) graph->fx.size();
        graph->fx.push_back (fxBuses[id]);
        graph->fxChains.push_back (fxChains[id]);
        graph->fxDelays.emplace_back();
        graph->fxDelays.back().allocate (sr);
    }
    graph->master = masterChain;
    std::map<juce::String, int> trackIndex;
    for (const auto& id : channelOrder)
        trackIndex[id] = (int) trackIndex.size();
    for (const auto& id : channelOrder)
    {
        Graph::Track entry;
        entry.channel = channels[id];
        entry.chain = trackChains[id];
        entry.dryDelay.allocate (sr);
        const auto& c = *entry.channel;
        if (c.source == Source::instrument || c.source == Source::instrumentOutput)
        {
            if (auto it = instrumentSlots.find (c.source == Source::instrument ? id : c.parentID); it != instrumentSlots.end())
                entry.instrument = it->second;
            entry.outputBus = c.source == Source::instrument ? 0 : c.outputBus;
            entry.alignDelay.allocate (sr);
        }
        if (auto it = trackIndex.find (c.destinationID); c.destinationID.isNotEmpty() && it != trackIndex.end())
            entry.destination = it->second;
        for (const auto& [key, slot] : sendSlots)
            if (key.first == id)
                entry.sends.push_back ({ fxIndex[key.second], slot });
        if (c.source == Source::instrument && entry.instrument != nullptr)
            graph->instruments.emplace_back (entry.instrument, entry.channel);
        graph->tracks.push_back (std::move (entry));
    }
    for (auto& entry : graph->tracks)
        if (entry.destination >= 0)
            graph->tracks[(size_t) entry.destination].hasInput = true;
    graph->fxBuffers.setSize (std::max (1, (int) graph->fx.size() * 2), maxChunkFrames);
    graph->fxBuffers.clear();
    graph->inputBuffers.setSize (std::max (1, (int) graph->tracks.size() * 2), maxChunkFrames);
    graph->inputBuffers.clear();
    graphSwap.publish (std::move (graph));
}

void AudioEngine::rebuildForSampleRate()
{
    const double sr = rate.load();
    if (sr <= 0.0 || playing)
        return;
    rendererRate = sr;
    std::map<juce::String, std::shared_ptr<Channel>> next;
    for (const auto& id : channelOrder)
    {
        auto& old = *channels[id];
        auto c = std::make_shared<Channel>();
        c->id = id;
        c->source = old.source;
        c->volume.store (old.volume.load());
        c->pan.store (old.pan.load());
        c->audible.store (old.audible.load());
        c->dryAudible.store (old.dryAudible.load());
        c->mainSilent.store (old.mainSilent.load());
        c->mono.store (old.mono.load());
        c->monitor.store (old.monitor.load());
        c->inputStereo.store (old.inputStereo.load());
        c->inputOffset.store (old.inputOffset.load());
        c->automation.set (old.automation.published);
        c->plan = old.plan;
        c->planKey = old.planKey;
        c->kind = old.kind;
        c->parentID = old.parentID;
        c->destinationID = old.destinationID;
        c->midiClips = old.midiClips;   // the MIDI plan is made anew for the rate
        if (old.renderer != nullptr)
        {
            c->renderer = std::make_shared<TrackRenderer> (sr);
            c->renderer->setPlan (c->plan);
            TrackStreamer::instance().remove (old.renderer.get());
            TrackStreamer::instance().add (c->renderer);
        }
        next[id] = c;
    }
    channels = std::move (next);
    syncInstrumentPlans (TempoMap (planTempoMap));
    publishGraph();
    updateLatencies();
}

void AudioEngine::updatePunchState()
{
    if (! playing || ! recordPass || ! punchIn.has_value())
        return;
    const double t = currentTime();
    const int state = t < *punchIn ? 0 : (t < *punchOut ? 1 : 2);
    if (state == punchState)
        return;
    punchState = state;
    setRecordingMuted (state == 1 ? punchArmedTracks : std::set<juce::String>());
    recording = state == 1;
    notify();
}

void AudioEngine::setRecordingMuted (const std::set<juce::String>& trackIDs)
{
    for (const auto& id : channelOrder)
        if (auto& r = channels[id]->renderer)
            r->setMuted (trackIDs.count (id) != 0);
}

std::unique_ptr<AudioEngine::RecordSession> AudioEngine::createSession (const ProjectDocument& doc,
                                                                        const std::vector<const TrackDocument*>& armed,
                                                                        const juce::File& folder)
{
    auto s = std::make_unique<RecordSession>();
    if (armed.empty())
        return s;   // the keyboard only
    const double sr = rate.load();
    const int inputs = inputChannels.load();
    auto fail = [&] (RecordingStart why)
    {
        recordingStartResult = why;
        for (auto& take : s->takes)
        {
            take->writer.reset();
            take->file.deleteFile();
        }
        return std::unique_ptr<RecordSession>();
    };
    if (inputs <= 0)
        return fail (RecordingStart::noInput);
    // A project made with a larger interface keeps its inputs. Recording
    // another input in their place would go unnoticed.
    if (std::any_of (armed.begin(), armed.end(), [inputs] (const TrackDocument* t) { return ! t->hasInput (inputs); }))
        return fail (RecordingStart::missingInputs);
    if (! folder.createDirectory())
        return fail (RecordingStart::cannotCreateFile);

    juce::WavAudioFormat wav;
    for (const auto* track : armed)
    {
        auto take = std::make_unique<RecordSession::Take>();
        take->trackID = track->id;
        // The armed take of a track in take mode, else the track itself.
        const auto* armedTake = Takes::armedTake (doc, track->id);
        take->file = RecordingFileName::nextFileForTrack (folder, Takes::recordingName (doc, armedTake != nullptr ? *armedTake : *track));
        const int first = (int) track->inputChannelIndex;
        take->firstChannel = first;
        take->secondChannel = first + 1 < inputs ? first + 1 : first;
        take->numChannels = track->channelMode == "Mono" ? 1 : 2;

        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::FileOutputStream> (take->file);
        if (! static_cast<juce::FileOutputStream*> (stream.get())->openedOk())
        {
            juce::Logger::writeToLog ("Cannot create " + take->file.getFullPathName());
            return fail (RecordingStart::cannotCreateFile);
        }
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions()
                                                       .withSampleRate (sr)
                                                       .withNumChannels (take->numChannels)
                                                       .withBitsPerSample (recordingBits));
        if (writer == nullptr)
        {
            stream.reset();
            take->file.deleteFile();
            return fail (RecordingStart::cannotCreateFile);
        }
        take->writer = std::make_unique<juce::AudioFormatWriter::ThreadedWriter> (
            new CheckedWriter (std::move (writer), take->writeFailed), writerThread, (int) sr * writerBufferSeconds);
        take->writer->setFlushInterval ((int) sr * writerFlushSeconds);
        s->takes.push_back (std::move (take));
    }
    return s;
}

void AudioEngine::notify()
{
    listeners.call ([] (Listener& l) { l.transportStateChanged(); });
}

/** An instrument of ARATempoPair. (Its name is not known until the plug-ins are found.) */
static bool isTempoInstrument (InstrumentSlot& slot)
{
    return slot.blankState.has_value() || ARATempoPair::ofInstrument (slot.plugin().getPluginDescription().name).has_value();
}

/** Keeps an instrument of ARATempoPair that is out of the engine; others are
    just let go. When one of these singing instruments is deleted, another that
    stays may still refer to it and crash. So the next track takes the parked
    one over, and they are deleted only when none is in use (before the bridge
    closes, which waits a little longer). parkInstrument in
    AudioEngineManager.swift. */
void AudioEngine::parkInstrument (const std::shared_ptr<InstrumentSlot>& slot)
{
    if (! isTempoInstrument (*slot))
        return;
    if (slot->blankState.has_value())
        slot->restoreState (*slot->blankState);
    parkedInstruments.push_back (slot);
    lastParked = juce::Time::getMillisecondCounterHiRes();
}

std::shared_ptr<InstrumentSlot> AudioEngine::takeParkedInstrument (const TrackPluginDescriptor& d, const juce::MemoryBlock* state, double sampleRate)
{
    const auto uid = d.pluginUID;
    for (auto it = parkedInstruments.begin(); it != parkedInstruments.end(); ++it)
    {
        const auto pair = ARATempoPair::ofInstrument ((*it)->plugin().getPluginDescription().name);
        if (! pair.has_value() || ! (uid.has_value() ? uid->equalsIgnoreCase (ARATempoPair::all()[*pair].instrument)
                                                     : ARATempoPair::ofInstrument (d.name) == pair))
            continue;
        if (! (*it)->blankState.has_value())
            continue;       // it would bring the song of its old track along
        graphSwap.collect();
        if (it->use_count() > 1)
            emptyGraph();   // the audio thread may still have it; publishGraph() follows
        if (it->use_count() > 1)
            continue;       // its window is not closed yet
        const auto old = *it;
        parkedInstruments.erase (it);
        return host.reuseInstrument (*old, d, state, sampleRate);
    }
    return nullptr;
}

void AudioEngine::disposeOfParkedInstruments()
{
    if (parkedInstruments.empty() || playing || exportRun != nullptr
        || juce::Time::getMillisecondCounterHiRes() - lastParked <= 3000.0
        || std::any_of (instrumentSlots.begin(), instrumentSlots.end(), [] (const auto& entry) { return isTempoInstrument (*entry.second); }))
        return;
    // Taken out first: a plug-in may let messages run while it ends, this timer's too.
    const auto ending = std::exchange (parkedInstruments, {});
}

void AudioEngine::timerCallback()
{
    collectAbandonedSessions();
    graphSwap.collect();
    disposeOfParkedInstruments();
    for (auto& [id, channel] : channels)
        channel->automation.curve.collect();
    masterAutomation.curve.collect();
    // Plug-in latencies (the audio thread reads them for the compensation).
    for (auto& [id, slot] : pluginSlots)
        slot->pollLatency();
    for (auto& [id, slot] : instrumentSlots)
        slot->pollLatency();
    masterLatencyFrames.store (latencyOf (masterChain));
    updateLatencies();
    if (exportRun != nullptr && exportRun->offline && exportRun->render == nullptr && ! exportRun->ended.load()
        && (juce::int32) (juce::Time::getMillisecondCounter() - exportRun->renderFrom) >= 0)
        beginOfflineRender();
    readMeters();
    const double sr = rate.load();
    if (playing)
    {
        if (! deviceRunning.load() || std::abs (sr - rendererRate) > 0.5)
        {
            stop();
            return;
        }
        if (session != nullptr
            && std::any_of (session->takes.begin(), session->takes.end(), [] (const auto& take) { return take->hasLostFrames(); }))
        {
            stop();   // the disk is full: going on would only seem to record
            return;
        }
        updatePunchState();
        drainLivePeaks();
        const double now = currentTime();
        if (transportLoop.isRepeating())
        {
            // The song end flag stops nothing while a range is repeated.
            if (std::exchange (lastTimerTime, now) > now && onReturnToRepeatStart)
                onReturnToRepeatStart ((double) transportLoop.start / sr);
        }
        else if (songEnd.has_value() && ! reachedSongEnd && startTime < *songEnd && now >= *songEnd)
        {
            stop (true);
            if (onReachSongEnd)
                onReachSongEnd();
        }
    }
    else if (sr > 0.0 && std::abs (sr - rendererRate) > 0.5 && ! channels.empty())
    {
        rebuildForSampleRate();
    }
}

// Audio thread -----------------------------------------------------------------

void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    const double sr = device->getCurrentSampleRate();
    chunkFrames = maxChunkFrames;
    mixBuffer.setSize (2, chunkFrames);
    trackBuffer.setSize (2, chunkFrames);
    silence.calloc ((size_t) chunkFrames);
    makeClick (clickNormal, sr, 1200.0, 0.22);
    makeClick (clickAccent, sr, 1800.0, 0.42);
    for (auto& v : clickVoices)
        v = {};
    inputLatency.store (device->getInputLatencyInSamples());
    outputLatency.store (device->getOutputLatencyInSamples());
    inputChannels.store (device->getActiveInputChannels().countNumberOfSetBits());

    // No callback runs now: the plug-ins can follow a new sample rate
    // (JUCE opens the device on the message thread, where they live).
    if (juce::MessageManager::existsAndIsCurrentThread())
    {
        for (auto& [id, slot] : pluginSlots)
            if (std::abs (slot->preparedRate() - sr) > 0.5)
                slot->prepare (sr);
        for (auto& [id, slot] : instrumentSlots)
            if (std::abs (slot->preparedRate() - sr) > 0.5)
                slot->prepare (sr);
    }
    // The tuner listens at the device's rate (its feed is mono).
    tunerReady.store (false);
    tuner.prepare (sr, chunkFrames);
    tunerReady.store (true);
    rate.store (sr);
    load.deviceStarted();
    deviceRunning.store (true);
}

void AudioEngine::audioDeviceStopped()
{
    deviceRunning.store (false);
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const* inputs, int numInputs,
                                                    float* const* outputs, int numOutputs, int numSamples,
                                                    const juce::AudioIODeviceCallbackContext&)
{
    const bool offline = renderingOffline.load (std::memory_order_relaxed);   // called by OfflineRender
    if (! offline)
        load.cycleBegin();
    auto* graph = graphSwap.acquire();
    audioTempoMap = tempoSwap.acquire();

    // Transport commands from the message thread.
    const auto generation = commandGeneration.load (std::memory_order_acquire);
    if (generation != handledGeneration.load (std::memory_order_relaxed))
    {
        if (command.load() == Command::start)
        {
            transportFrame = commandFrame.load();
            audioStartFrame = commandStartFrame.load();
            audioSession = commandSession.exchange (nullptr);
            audioPlaying = true;
            for (auto& v : clickVoices)
                v = {};
        }
        else
        {
            audioPlaying = false;
            audioSession = nullptr;
        }
        handledGeneration.store (generation, std::memory_order_release);
    }
    // After the command: a start finds the range it was given.
    if (const auto* loop = loopSwap.acquire())
        audioLoop = *loop;

    // Where the transport is now, for placing the keyboard's messages.
    if (audioPlaying)
    {
        clockSequence.fetch_add (1, std::memory_order_acq_rel);
        clockTimeMs.store (juce::Time::getMillisecondCounterHiRes(), std::memory_order_relaxed);
        clockFrame.store (transportFrame, std::memory_order_relaxed);
        clockSequence.fetch_add (1, std::memory_order_release);
    }

    for (int ch = 0; ch < std::min (numInputs, (int) inputPeaks.size()); ++ch)
        if (inputs[ch] != nullptr)
            updatePeak (inputPeaks[(size_t) ch], absolutePeak (inputs[ch], numSamples));

    // The tuner's input (TunerFeed.process).
    if (tunerActive.load (std::memory_order_relaxed) && tunerReady.load (std::memory_order_acquire) && numInputs > 0)
        if (const float* source = inputs[std::min (tunerChannel.load (std::memory_order_relaxed), numInputs - 1)])
            tuner.analyze (source, source, numSamples);

    const double sr = rate.load (std::memory_order_relaxed);
    for (int done = 0; done < numSamples;)
    {
        const int frames = std::min (chunkFrames, numSamples - done);
        auto* left = mixBuffer.getWritePointer (0);
        auto* right = mixBuffer.getWritePointer (1);
        juce::FloatVectorOperations::clear (left, frames);
        juce::FloatVectorOperations::clear (right, frames);

        renderChunk (inputs, numInputs, done, left, right, frames, graph);
        // An export plays without the click, as on the Mac.
        auto* exporting = audioExport.load (std::memory_order_acquire);
        if (audioPlaying && metronomeOn.load() && exporting == nullptr)
            addClicks (left, right, frames);

        const bool isMetered = metered.load (std::memory_order_relaxed) == this;
        if (isMetered)
            meterInput.write (left, right, frames);

        // Master fader → master plug-ins → master automation → meter.
        const float target = masterVolume.load();
        applyRamp (left, frames, masterGain, target);
        applyRamp (right, frames, masterGain, target);
        masterGain = target;
        if (graph != nullptr && ! graph->master.empty())
        {
            setPlayHead (transportFrame);
            for (auto& slot : graph->master)
                slot->process (left, right, frames, sr);
        }
        applyAutomation (masterAutomation, left, right, frames, transportFrame);
        updatePeak (masterPeakLeft, absolutePeak (left, frames));
        updatePeak (masterPeakRight, absolutePeak (right, frames));
        if (isMetered)
            meterOutput.write (left, right, frames);
        if (audioPlaying && exporting != nullptr)
            writeExport (*exporting, left, right, frames);

        for (int ch = 0; ch < numOutputs; ++ch)
        {
            if (outputs[ch] == nullptr)
                continue;
            if (ch == 0)
                juce::FloatVectorOperations::copy (outputs[ch] + done, left, frames);
            else if (ch == 1)
                juce::FloatVectorOperations::copy (outputs[ch] + done, right, frames);
            else
                juce::FloatVectorOperations::clear (outputs[ch] + done, frames);
        }

        if (audioPlaying)
        {
            // Takes start at the start position, not in the pre-roll.
            const auto skip = (int) juce::jlimit<juce::int64> (0, frames, audioStartFrame - transportFrame);
            if (audioSession != nullptr && skip < frames)
                writeTakes (inputs, numInputs, done + skip, frames - skip);
            transportFrame += frames;
            renderedFrame.store (transportFrame, std::memory_order_release);
        }
        done += frames;
    }
    if (! offline)
        load.cycleEnd (numSamples, sr);
}

void AudioEngine::setMeteredChannel (const std::optional<ChannelMeterTarget>& target)
{
    const void* object = nullptr;
    if (target.has_value())
    {
        if (target->kind == ChannelMeterTarget::Kind::master)
            object = this;
        else if (target->kind == ChannelMeterTarget::Kind::track)
        {
            if (auto it = channels.find (target->id); it != channels.end())
                object = it->second.get();
        }
        else if (auto it = fxBuses.find (target->id); it != fxBuses.end())
            object = it->second.get();
    }
    metered.store (object, std::memory_order_relaxed);
}

void AudioEngine::setARAPreview (ara::Editor* editor, const juce::String& trackID)
{
    for (auto& [id, channel] : channels)
        channel->preview.store (id == trackID ? editor : nullptr, std::memory_order_release);
}

void AudioEngine::setPlayHead (juce::int64 clock) noexcept
{
    // Stopped, the plug-ins see the playhead standing (the Mac: not moving).
    auto& head = host.playHead();
    const double sr = rate.load (std::memory_order_relaxed);
    head.sampleRate = sr;
    head.playing = audioPlaying;
    head.frame = audioPlaying ? audioLoop.position (clock) : (juce::int64) std::llround (idleTime.load (std::memory_order_relaxed) * sr);
    if (audioTempoMap != nullptr)
        head.position = audioTempoMap->playPosition (sr > 0.0 ? (double) head.frame / sr : 0.0);
}

void AudioEngine::applyAutomation (Automation& automation, float* l, float* r, int frames, juce::int64 clock) noexcept
{
    auto* curve = automation.curve.acquire();
    const double sr = rate.load (std::memory_order_relaxed);
    if (curve == nullptr || curve->points.empty() || sr <= 0.0)
    {
        // Bypassed: back to unity without a click.
        if (automation.gain != 1.0f)
        {
            applyRamp (l, frames, automation.gain, 1.0f);
            applyRamp (r, frames, automation.gain, 1.0f);
            automation.gain = 1.0f;
        }
        return;
    }
    const double heldTime = idleTime.load (std::memory_order_relaxed);
    for (int i = 0; i < frames; i += automationStepFrames)
    {
        const int n = std::min (automationStepFrames, frames - i);
        const double at = audioPlaying ? (double) audioLoop.position (clock + i) / sr : heldTime;
        const auto target = (float) VolumeAutomationScale::gain (
            VolumeAutomationScale::levelAt (at, curve->points.data(), curve->points.size()));
        applyRamp (l + i, n, automation.gain, target);
        applyRamp (r + i, n, automation.gain, target);
        automation.gain = target;
    }
}

void AudioEngine::renderChunk (const float* const* inputs, int numInputs, int inputOffset, float* left,
                               float* right, int frames, Graph* graph) noexcept
{
    if (graph == nullptr)
        return;
    const double sr = rate.load (std::memory_order_relaxed);
    auto* tl = trackBuffer.getWritePointer (0);
    auto* tr = trackBuffer.getWritePointer (1);
    auto& fxBuffers = graph->fxBuffers;
    const int fxCount = (int) graph->fx.size();
    for (int ch = 0; ch < fxCount * 2; ++ch)
        juce::FloatVectorOperations::clear (fxBuffers.getWritePointer (ch), frames);
    auto& inputBuffers = graph->inputBuffers;
    for (size_t index = 0; index < graph->tracks.size(); ++index)
        if (graph->tracks[index].hasInput)
            for (int side = 0; side < 2; ++side)
                juce::FloatVectorOperations::clear (inputBuffers.getWritePointer ((int) index * 2 + side), frames);

    // The latency compensation D: the slowest FX channel's inserts.
    const int compensationFrames = compensation.load (std::memory_order_relaxed);

    // Instruments first, each at the timeline position its sound is due at
    // (its read-ahead): the MIDI of the plan there, and the keyboard's.
    for (auto& [slot, channel] : graph->instruments)
    {
        if (audioPlaying != slot->isPlaying())
        {
            if (audioPlaying)
                slot->startPlayback (audioStartFrame);
            else
                slot->stopPlayback();
        }
        const auto firstFrame = transportFrame + channel->readAhead.load (std::memory_order_relaxed);
        setPlayHead (firstFrame);
        slot->render (firstFrame, frames, sr);
    }

    for (size_t index = 0; index < graph->tracks.size(); ++index)
    {
        auto& entry = graph->tracks[index];
        auto& c = *entry.channel;
        const int readAhead = c.readAhead.load (std::memory_order_relaxed);
        switch (c.source)
        {
            case Source::clips:
                if (audioPlaying && c.renderer != nullptr && std::abs (c.renderer->sampleRate() - sr) <= 0.5)
                    c.renderer->render (transportFrame + readAhead, tl, tr, frames, blockWait);
                else
                {
                    juce::FloatVectorOperations::clear (tl, frames);
                    juce::FloatVectorOperations::clear (tr, frames);
                }
                if (auto* editor = c.preview.load (std::memory_order_acquire))
                    ara::renderEditor (editor, frames, audioPlaying, audioPlaying ? std::max<juce::int64> (0, audioLoop.position (transportFrame + readAhead)) : 0, tl, tr);
                break;
            case Source::instrument:
            case Source::instrumentOutput:
                if (entry.instrument != nullptr)
                {
                    const int bus = c.source == Source::instrument ? 0 : entry.outputBus;
                    juce::FloatVectorOperations::copy (tl, entry.instrument->busChannel (bus, 0), frames);
                    juce::FloatVectorOperations::copy (tr, entry.instrument->busChannel (bus, 1), frames);
                    entry.alignDelay.process (tl, tr, frames, c.alignDelay.load (std::memory_order_relaxed));
                }
                else
                {
                    juce::FloatVectorOperations::clear (tl, frames);
                    juce::FloatVectorOperations::clear (tr, frames);
                }
                if (c.source == Source::instrument)
                {
                    // Off while a solo needs this channel only for an output channel routed to it.
                    const float main = c.mainSilent.load (std::memory_order_relaxed) ? 0.0f : 1.0f;
                    if (main != 1.0f || c.mainGain != 1.0f)
                    {
                        applyRamp (tl, frames, c.mainGain, main);
                        applyRamp (tr, frames, c.mainGain, main);
                        c.mainGain = main;
                    }
                }
                break;
            case Source::none:
                juce::FloatVectorOperations::clear (tl, frames);
                juce::FloatVectorOperations::clear (tr, frames);
                break;
        }
        if (entry.hasInput)
        {
            juce::FloatVectorOperations::add (tl, inputBuffers.getReadPointer ((int) index * 2), frames);
            juce::FloatVectorOperations::add (tr, inputBuffers.getReadPointer ((int) index * 2 + 1), frames);
        }

        // Input monitoring enters before the fader; a mono input feeds both
        // sides. An input the device does not have is silent.
        if (const int a = c.inputOffset.load (std::memory_order_relaxed);
            c.monitor.load (std::memory_order_relaxed) && a < numInputs)
        {
            const int b = c.inputStereo.load (std::memory_order_relaxed) && a + 1 < numInputs ? a + 1 : a;
            if (inputs[a] != nullptr)
                juce::FloatVectorOperations::add (tl, inputs[a] + inputOffset, frames);
            if (inputs[b] != nullptr)
                juce::FloatVectorOperations::add (tr, inputs[b] + inputOffset, frames);
        }

        const bool isMetered = metered.load (std::memory_order_relaxed) == entry.channel.get();
        if (isMetered)
            meterInput.write (tl, tr, frames);

        // Fader and mute / solo.
        const float volume = c.audible.load (std::memory_order_relaxed) ? c.volume.load (std::memory_order_relaxed) : 0.0f;
        applyRamp (tl, frames, c.faderGain, volume);
        applyRamp (tr, frames, c.faderGain, volume);
        c.faderGain = volume;

        if (c.mono.load (std::memory_order_relaxed))
        {
            for (int i = 0; i < frames; ++i)
            {
                const float m = (tl[i] + tr[i]) * 0.5f;
                tl[i] = m;
                tr[i] = m;
            }
        }

        // Inserts, volume automation (read where the sound is now), then pan.
        if (! entry.chain.empty())
        {
            setPlayHead (transportFrame + c.insertLead.load (std::memory_order_relaxed));
            for (auto& slot : entry.chain)
                slot->process (tl, tr, frames, sr);
        }
        applyAutomation (c.automation, tl, tr, frames, transportFrame + c.automationLead.load (std::memory_order_relaxed));
        const auto [targetLeft, targetRight] = balance (1.0f, c.pan.load (std::memory_order_relaxed));
        applyRamp (tl, frames, c.gainLeft, targetLeft);
        applyRamp (tr, frames, c.gainRight, targetRight);
        c.gainLeft = targetLeft;
        c.gainRight = targetRight;

        // Metered here: after fader and pan, what the track sends on.
        updatePeak (c.peakLeft, absolutePeak (tl, frames));
        updatePeak (c.peakRight, absolutePeak (tr, frames));
        if (isMetered)
            meterOutput.write (tl, tr, frames);

        // Sends (post-pan).
        for (auto& route : entry.sends)
        {
            auto& slot = *route.slot;
            const float level = slot.level.load (std::memory_order_relaxed);
            if (level == 0.0f && slot.gain == 0.0f)
                continue;
            const float step = (level - slot.gain) / (float) frames;
            auto* fl = fxBuffers.getWritePointer (route.fx * 2);
            auto* fr = fxBuffers.getWritePointer (route.fx * 2 + 1);
            for (int i = 0; i < frames; ++i)
            {
                const float g = slot.gain + step * (float) (i + 1);
                fl[i] += tl[i] * g;
                fr[i] += tr[i] * g;
            }
            slot.gain = level;
        }

        // Dry path to the destination: off while only a soloed FX channel needs
        // the track. Into MASTER delayed by D, as the FX returns are, so the two
        // meet in time.
        const float dry = c.dryAudible.load (std::memory_order_relaxed) ? 1.0f : 0.0f;
        if (entry.destination < 0)
            entry.dryDelay.process (tl, tr, frames, c.dryDelay.load (std::memory_order_relaxed));
        if (dry == 0.0f && c.dryGain == 0.0f)
            continue;
        applyRamp (tl, frames, c.dryGain, dry);
        applyRamp (tr, frames, c.dryGain, dry);
        c.dryGain = dry;
        float* outLeft = left;
        float* outRight = right;
        if (entry.destination >= 0)
        {
            outLeft = inputBuffers.getWritePointer (entry.destination * 2);
            outRight = inputBuffers.getWritePointer (entry.destination * 2 + 1);
        }
        juce::FloatVectorOperations::add (outLeft, tl, frames);
        juce::FloatVectorOperations::add (outRight, tr, frames);
    }

    // FX channels: fader (before the inserts) → inserts → pan → mute / solo
    // → meter → delay (D less their own latency).
    for (int index = 0; index < fxCount; ++index)
    {
        auto& fx = *graph->fx[(size_t) index];
        auto& chain = graph->fxChains[(size_t) index];
        auto* fl = fxBuffers.getWritePointer (index * 2);
        auto* fr = fxBuffers.getWritePointer (index * 2 + 1);
        const bool isMetered = metered.load (std::memory_order_relaxed) == &fx;
        if (isMetered)
            meterInput.write (fl, fr, frames);
        const float volume = fx.volume.load (std::memory_order_relaxed);
        applyRamp (fl, frames, fx.inputGain, volume);
        applyRamp (fr, frames, fx.inputGain, volume);
        fx.inputGain = volume;
        if (! chain.empty())
        {
            setPlayHead (transportFrame + compensationFrames);
            for (auto& slot : chain)
                slot->process (fl, fr, frames, sr);
        }
        const float out = fx.audible.load (std::memory_order_relaxed) ? 1.0f : 0.0f;
        const auto [targetLeft, targetRight] = balance (out, fx.pan.load (std::memory_order_relaxed));
        applyRamp (fl, frames, fx.gainLeft, targetLeft);
        applyRamp (fr, frames, fx.gainRight, targetRight);
        fx.gainLeft = targetLeft;
        fx.gainRight = targetRight;
        updatePeak (fx.peakLeft, absolutePeak (fl, frames));
        updatePeak (fx.peakRight, absolutePeak (fr, frames));
        if (isMetered)
            meterOutput.write (fl, fr, frames);
        graph->fxDelays[(size_t) index].process (fl, fr, frames, compensationFrames - latencyOf (chain));
        juce::FloatVectorOperations::add (left, fl, frames);
        juce::FloatVectorOperations::add (right, fr, frames);
    }
}
void AudioEngine::addClicks (float* left, float* right, int frames) noexcept
{
    const double sr = rate.load (std::memory_order_relaxed);
    if (sr <= 0.0 || clickNormal.getNumSamples() == 0 || audioTempoMap == nullptr)
        return;
    const auto shift = (juce::int64) std::llround (metronomeOffsetMs.load() * 0.001 * sr);
    const auto& map = *audioTempoMap;
    const float gain = (float) metronomeVolume.load();

    // One stretch, or more when a repeated range turns back in this cycle.
    for (int done = 0; done < frames;)
    {
        const auto clock = transportFrame - shift + done;
        const auto position = audioLoop.position (clock);
        const auto count = (int) std::min<juce::int64> (frames - done, audioLoop.framesLeft (position));
        // None in the pre-roll. Half a millisecond beside the repeated range's
        // ends still counts as on them: its beats come from rounded positions.
        const bool hasReturned = audioLoop.hasReturned (clock);
        const auto begin = hasReturned ? audioLoop.start : audioStartFrame - shift - audioLoop.offset;
        const auto tolerance = hasReturned ? (juce::int64) (0.0005 * sr) : 1;
        // From a beat early: rounding must not lose the first one.
        const auto searchFrom = map.tick ((double) position / sr) - MIDITiming::ticksPerBeat;
        for (auto beat = map.beatAtOrAfter (std::max<juce::int64> (0, searchFrom));; beat = map.beatAfter (beat))
        {
            auto beatFrame = (juce::int64) std::llround (map.seconds (beat.tick) * sr);
            if (beatFrame >= position + count || (audioLoop.isRepeating() && beatFrame >= audioLoop.end - (juce::int64) (0.0005 * sr)))
                break;
            if (beatFrame < begin && beatFrame >= begin - tolerance)
                beatFrame = begin;
            if (beatFrame < position || beatFrame < begin)
                continue;
            const auto& buffer = beat.isBarStart() ? clickAccent : clickNormal;
            for (auto& v : clickVoices)
                if (v.data == nullptr)
                {
                    v = { buffer.getReadPointer (0), buffer.getNumSamples(), -(int) (done + beatFrame - position), gain };
                    break;
                }
        }
        done += count;
    }

    for (auto& v : clickVoices)
    {
        if (v.data == nullptr)
            continue;
        const int from = std::max (0, -v.position);
        const int to = std::min (frames, v.length - v.position);
        for (int i = from; i < to; ++i)
        {
            const float s = v.data[v.position + i] * v.gain;
            left[i] += s;
            right[i] += s;
        }
        v.position += frames;
        if (v.position >= v.length)
            v = {};
    }
}

void AudioEngine::writeTakes (const float* const* inputs, int numInputs, int inputOffset, int frames) noexcept
{
    auto source = [&] (int ch) -> const float*
    {
        if (ch < numInputs && inputs[ch] != nullptr)
            return inputs[ch] + inputOffset;
        return silence.get();
    };
    for (auto& take : audioSession->takes)
    {
        if (take->writer == nullptr)
            continue;
        const float* data[2] = { source (take->firstChannel), source (take->secondChannel) };
        if (take->writer->write (data, frames))
            take->written.fetch_add (frames, std::memory_order_relaxed);
        else
            take->dropped.fetch_add (frames, std::memory_order_relaxed);

        // Live waveform peaks.
        auto& t = *take;
        for (int i = 0; i < frames;)
        {
            const int n = std::min (frames - i, livePeakFrames - t.accumulatedFrames);
            for (int ch = 0; ch < 2; ++ch)
            {
                const auto range = juce::FloatVectorOperations::findMinAndMax (data[ch] + i, n);
                if (t.accumulatedFrames == 0)
                {
                    t.accumulatedMin[ch] = range.getStart();
                    t.accumulatedMax[ch] = range.getEnd();
                }
                else
                {
                    t.accumulatedMin[ch] = std::min (t.accumulatedMin[ch], range.getStart());
                    t.accumulatedMax[ch] = std::max (t.accumulatedMax[ch], range.getEnd());
                }
            }
            t.accumulatedFrames += n;
            i += n;
            if (t.accumulatedFrames == livePeakFrames)
            {
                t.accumulatedFrames = 0;
                const auto scope = t.fifo.write (1);
                if (scope.blockSize1 > 0)
                {
                    auto* p = t.fifoData.data() + scope.startIndex1 * 4;
                    p[0] = t.accumulatedMin[0];
                    p[1] = t.accumulatedMax[0];
                    p[2] = t.accumulatedMin[1];
                    p[3] = t.accumulatedMax[1];
                }
            }
        }
    }
}

void AudioEngine::drainLivePeaks()
{
    if (session == nullptr)
        return;
    for (auto& take : session->takes)
    {
        auto& live = liveTakes[take->trackID];
        live.numChannels = take->numChannels;
        const auto scope = take->fifo.read (take->fifo.getNumReady());
        auto append = [&] (int start, int count)
        {
            const auto* p = take->fifoData.data() + start * 4;
            live.peaks.insert (live.peaks.end(), p, p + count * 4);
        };
        if (scope.blockSize1 > 0)
            append (scope.startIndex1, scope.blockSize1);
        if (scope.blockSize2 > 0)
            append (scope.startIndex2, scope.blockSize2);
    }
}

const AudioEngine::LiveTake* AudioEngine::liveTake (const juce::String& trackID) const
{
    auto it = liveTakes.find (trackID);
    return it != liveTakes.end() ? &it->second : nullptr;
}
} // namespace mydaw
