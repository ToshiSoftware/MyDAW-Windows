// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "PluginHost.h"
#include "ARATempoBridge.h"
#include "InstrumentHost.h"
#include "PluginGuard.h"
#include "../BuiltIn/BuiltInProcessor.h"
#include "../Models/Vst3Preset.h"

namespace mydaw
{
namespace
{
constexpr double crossfadeSeconds = 0.01;

/** The whole .vstpreset the plug-in gives (JUCE's VST3 state access). */
std::optional<juce::MemoryBlock> presetOf (juce::AudioPluginInstance& instance)
{
    struct Visitor : juce::ExtensionsVisitor
    {
        std::optional<juce::MemoryBlock> preset;
        void visitVST3Client (const VST3Client& client) override { preset = client.getPreset(); }
    } visitor;
    instance.getExtensions (visitor);
    return visitor.preset;
}

bool setPresetOf (juce::AudioPluginInstance& instance, const juce::MemoryBlock& preset)
{
    struct Visitor : juce::ExtensionsVisitor
    {
        const juce::MemoryBlock* preset = nullptr;
        bool done = false;
        void visitVST3Client (const VST3Client& client) override { done = client.setPreset (*preset); }
    } visitor;
    visitor.preset = &preset;
    instance.getExtensions (visitor);
    return visitor.done;
}

} // namespace

std::optional<juce::MemoryBlock> Vst3State::capture (juce::AudioPluginInstance& instance)
{
    if (auto preset = presetOf (instance))
        return Vst3Preset::componentState (*preset);
    return std::nullopt;
}

bool Vst3State::restore (juce::AudioPluginInstance& instance, const juce::MemoryBlock& componentState)
{
    const auto own = presetOf (instance);
    if (! own.has_value())
        return false;
    const auto classID = Vst3Preset::classID (*own);
    if (classID.isEmpty())
        return false;
    return setPresetOf (instance, Vst3Preset::make (classID, componentState));
}

namespace
{
/** Main buses stereo, any others off; false when the plug-in cannot run so. */
bool makeStereo (juce::AudioPluginInstance& instance)
{
    auto layout = instance.getBusesLayout();
    if (layout.inputBuses.isEmpty() || layout.outputBuses.isEmpty())
        return false;
    auto stereoMain = [] (juce::Array<juce::AudioChannelSet>& buses, bool othersOff)
    {
        for (int i = 0; i < buses.size(); ++i)
            if (i == 0)
                buses.getReference (i) = juce::AudioChannelSet::stereo();
            else if (othersOff)
                buses.getReference (i) = juce::AudioChannelSet::disabled();
    };
    auto withoutOthers = layout;
    stereoMain (withoutOthers.inputBuses, true);
    stereoMain (withoutOthers.outputBuses, true);
    if (! instance.setBusesLayout (withoutOthers))
    {
        auto mainOnly = layout;
        stereoMain (mainOnly.inputBuses, false);
        stereoMain (mainOnly.outputBuses, false);
        if (! instance.setBusesLayout (mainOnly))
            return false;
    }
    return instance.getTotalNumInputChannels() == 2 && instance.getTotalNumOutputChannels() == 2;
}
} // namespace

// PluginSlot ---------------------------------------------------------------------

PluginSlot::PluginSlot (juce::String pluginID, std::unique_ptr<juce::AudioPluginInstance> plugin)
    : id (std::move (pluginID)), instance (std::move (plugin))
{
    midi.ensureSize (256);
}

PluginSlot::~PluginSlot()
{
    if (rate.load() > 0.0)
        guardedPluginCall ("releaseResources", false, [&] { instance->releaseResources(); return true; });
}

bool PluginSlot::prepare (double sampleRate)
{
    if (sampleRate <= 0.0)
        return true;
    wantedRate = sampleRate;
    const bool wasPrepared = rate.exchange (0.0) > 0.0;
    if (! guardedPluginCall ("prepare", false, [&]
        {
            if (wasPrepared)
                instance->releaseResources();
            instance->setRateAndBufferSizeDetails (sampleRate, maximumBlock);
            instance->prepareToPlay (sampleRate, maximumBlock);
            return true;
        }))
        return false;
    historySize = (int) std::ceil (sampleRate) + maximumBlock;
    history.setSize (2, historySize);
    history.clear();
    writePosition = 0;
    mixStep = (float) (1.0 / (crossfadeSeconds * sampleRate));
    mix = enabled.load() ? 1.0f : 0.0f;
    latencyFrames.store (std::max (0, instance->getLatencySamples()));
    rate.store (sampleRate);
    return true;
}

void PluginSlot::setOffline (bool offline)
{
    // JUCE hands the mode to a VST3 (kOffline / kRealtime) when it is prepared.
    guardedPluginCall ("setNonRealtime", false, [&] { instance->setNonRealtime (offline); return true; });
    prepare (wantedRate);
}

bool PluginSlot::pollLatency()
{
    const int now = std::max (0, instance->getLatencySamples());
    return latencyFrames.exchange (now) != now;
}

void PluginSlot::process (float* left, float* right, int frames, double deviceRate) noexcept
{
    const double prepared = rate.load (std::memory_order_relaxed);
    if (prepared <= 0.0 || std::abs (prepared - deviceRate) > 0.5 || frames > maximumBlock)
        return;

    // Keep the input for the OFF path.
    for (int done = 0; done < frames;)
    {
        const int n = std::min (frames - done, historySize - ((writePosition + done) % historySize));
        const int at = (writePosition + done) % historySize;
        juce::FloatVectorOperations::copy (history.getWritePointer (0, at), left + done, n);
        juce::FloatVectorOperations::copy (history.getWritePointer (1, at), right + done, n);
        done += n;
    }

    float* channels[2] = { left, right };
    juce::AudioBuffer<float> buffer (channels, 2, frames);
    midi.clear();
    instance->processBlock (buffer, midi);

    const float target = enabled.load (std::memory_order_relaxed) ? 1.0f : 0.0f;
    if (mix != target || target == 0.0f)
    {
        const int delay = juce::jlimit (0, historySize - maximumBlock, latencyFrames.load (std::memory_order_relaxed));
        const auto* dryLeft = history.getReadPointer (0);
        const auto* dryRight = history.getReadPointer (1);
        for (int i = 0; i < frames; ++i)
        {
            mix = mix < target ? std::min (target, mix + mixStep) : std::max (target, mix - mixStep);
            const int at = ((writePosition + i - delay) % historySize + historySize) % historySize;
            left[i] = left[i] * mix + dryLeft[at] * (1.0f - mix);
            right[i] = right[i] * mix + dryRight[at] * (1.0f - mix);
        }
    }
    writePosition = (writePosition + frames) % historySize;
}

std::optional<juce::MemoryBlock> PluginSlot::captureState()
{
    using State = std::optional<juce::MemoryBlock>;
    return guardedPluginCall ("captureState", State(), [&]() -> State
    {
        if (auto* builtIn = dynamic_cast<BuiltInProcessor*> (instance.get()))
            return builtIn->captureState();
        return Vst3State::capture (*instance);
    });
}

juce::String PluginSlot::stateFormat() const
{
    return dynamic_cast<const BuiltInProcessor*> (instance.get()) != nullptr ? BuiltIn::stateFormat : Vst3Preset::stateFormat;
}

bool PluginSlot::restoreState (const juce::MemoryBlock& componentState)
{
    return guardedPluginCall ("restoreState", false, [&]
    {
        if (auto* builtIn = dynamic_cast<BuiltInProcessor*> (instance.get()))
            return builtIn->restoreState (componentState);
        return Vst3State::restore (*instance, componentState);
    });
}

// EnginePlayHead -----------------------------------------------------------------

juce::Optional<juce::AudioPlayHead::PositionInfo> EnginePlayHead::getPosition() const
{
    PositionInfo info;
    info.setBpm (position.bpm);
    info.setTimeSignature (TimeSignature { position.meter.beatsPerBar, position.meter.beatUnit });
    const double seconds = sampleRate > 0.0 ? (double) frame / sampleRate : 0.0;
    info.setTimeInSamples (frame);
    info.setTimeInSeconds (seconds);
    // Quarter notes from the song's start (the Mac's beat position).
    info.setPpqPosition (position.beat);
    info.setPpqPositionOfLastBarStart (position.downbeat);
    info.setIsPlaying (playing);
    return info;
}

// PluginHost ---------------------------------------------------------------------

PluginHost::PluginHost (PluginCatalog& c) : pluginCatalog (c)
{
    formats.addFormat (std::make_unique<juce::VST3PluginFormat>());
}

juce::String PluginHost::stateFormat (const TrackPluginDescriptor& d)
{
    return BuiltIn::isBuiltIn (d) ? BuiltIn::stateFormat : Vst3Preset::stateFormat;
}

std::shared_ptr<PluginSlot> PluginHost::create (const TrackPluginDescriptor& d, const juce::MemoryBlock* state,
                                                double sampleRate, juce::String& error)
{
    return guardedPluginCall ("loading", std::shared_ptr<PluginSlot>(), [&] { return makeSlot (d, state, sampleRate, error); }, &error);
}

std::shared_ptr<PluginSlot> PluginHost::makeSlot (const TrackPluginDescriptor& d, const juce::MemoryBlock* state,
                                                  double sampleRate, juce::String& error)
{
    if (const auto* effect = BuiltIn::find (d))
    {
        auto slot = std::make_shared<PluginSlot> (d.id, std::make_unique<BuiltInProcessor> (*effect));
        slot->plugin().setPlayHead (&enginePlayHead);
        slot->setEnabled (d.enabled);
        if (state != nullptr && state->getSize() > 0 && ! slot->restoreState (*state))
            juce::Logger::writeToLog ("Plug-in " + d.name + ": the saved settings could not be restored");
        slot->prepare (sampleRate);
        return slot;
    }
    const auto bundle = pluginCatalog.locate (d);
    if (bundle == juce::File())
    {
        error = d.kind == "VST3" ? "not installed" : "not a VST3";
        return nullptr;
    }
    const auto path = bundle.getFullPathName();
    const juce::PluginDescription* chosen = nullptr;
    for (const auto& t : typesIn (path))
        if (! t.isInstrument && (chosen == nullptr || t.name == d.name))
        {
            chosen = &t;
            if (t.name == d.name)
                break;
        }
    if (chosen == nullptr)
    {
        error = "no effect in " + path;
        return nullptr;
    }

    auto instance = formats.createPluginInstance (*chosen, sampleRate, PluginSlot::maximumBlock, error);
    if (instance == nullptr)
        return nullptr;
    if (! makeStereo (*instance))
    {
        error = "no stereo in / out";
        return nullptr;
    }
    instance->setPlayHead (&enginePlayHead);
    auto slot = std::make_shared<PluginSlot> (d.id, std::move (instance));
    slot->setEnabled (d.enabled);
    if (state != nullptr && state->getSize() > 0 && ! slot->restoreState (*state))
        juce::Logger::writeToLog ("Plug-in " + d.name + ": the saved settings could not be restored");
    if (! slot->prepare (sampleRate))
    {
        error = "could not be prepared";
        return nullptr;
    }
    return slot;
}

const std::vector<juce::PluginDescription>& PluginHost::typesIn (const juce::String& path)
{
    auto known = typesByBundle.find (path);
    if (known == typesByBundle.end())
    {
        juce::OwnedArray<juce::PluginDescription> found;
        for (auto* format : formats.getFormats())
            format->findAllTypesForFile (found, path);
        std::vector<juce::PluginDescription> list;
        for (auto* f : found)
            list.push_back (*f);
        known = typesByBundle.emplace (path, std::move (list)).first;
    }
    return known->second;
}

juce::String PluginHost::instrumentStateFormat (const TrackPluginDescriptor& d)
{
    return d.kind == "AU" ? juce::String ("binary-plist") : Vst3Preset::stateFormat;
}

std::shared_ptr<InstrumentSlot> PluginHost::createInstrument (const TrackPluginDescriptor& d, const juce::MemoryBlock* state,
                                                              double sampleRate, juce::String& error)
{
    return guardedPluginCall ("loading", std::shared_ptr<InstrumentSlot>(),
                              [&] { return makeInstrumentSlot (d, state, sampleRate, error); }, &error);
}

std::shared_ptr<InstrumentSlot> PluginHost::makeInstrumentSlot (const TrackPluginDescriptor& d, const juce::MemoryBlock* state,
                                                                double sampleRate, juce::String& error)
{
    const auto bundle = pluginCatalog.locate (d);
    if (bundle == juce::File())
    {
        error = d.kind == "VST3" || PluginCatalog::ownInstrumentUID (d).has_value() ? "not installed" : "not a VST3";
        return nullptr;
    }
    // The class: the one the catalog found with the descriptor's ID, else by name.
    auto uid = d.kind == "VST3" ? d.pluginUID : PluginCatalog::ownInstrumentUID (d);
    juce::String className = d.name;
    if (uid.has_value())
        for (const auto& p : pluginCatalog.instruments())
            if (p.pluginUID == uid)
                className = p.name;
    const auto path = bundle.getFullPathName();
    const juce::PluginDescription* chosen = nullptr;
    for (const auto& t : typesIn (path))
        if (t.isInstrument && (chosen == nullptr || t.name == className || className.endsWith (": " + t.name)))
        {
            chosen = &t;
            if (t.name == className || className.endsWith (": " + t.name))
                break;
        }
    if (chosen == nullptr)
    {
        error = "no instrument in " + path;
        return nullptr;
    }

    auto instance = formats.createPluginInstance (*chosen, sampleRate, InstrumentSlot::maximumBlock, error);
    if (instance == nullptr)
        return nullptr;
    // No inputs, the main output stereo (else as it is), the others off.
    auto layout = instance->getBusesLayout();
    for (auto& set : layout.inputBuses)
        set = juce::AudioChannelSet::disabled();
    for (int i = 0; i < layout.outputBuses.size(); ++i)
        layout.outputBuses.getReference (i) = i == 0 ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled();
    if (! instance->setBusesLayout (layout))
    {
        auto withMain = instance->getBusesLayout();
        for (int i = 1; i < withMain.outputBuses.size(); ++i)
            withMain.outputBuses.getReference (i) = juce::AudioChannelSet::disabled();
        instance->setBusesLayout (withMain);
    }
    if (instance->getBusCount (false) == 0 || instance->getChannelCountOfBus (false, 0) == 0)
    {
        error = "no output";
        return nullptr;
    }
    instance->setPlayHead (&enginePlayHead);
    auto slot = std::make_shared<InstrumentSlot> (d.id, std::move (instance), instrumentStateFormat (d));
    if ((uid.has_value() && ARATempoPair::ofInstrumentUID (*uid).has_value()) || ARATempoPair::ofInstrument (chosen->name).has_value())
        slot->blankState = slot->captureState();
    if (state != nullptr && state->getSize() > 0 && ! slot->restoreState (*state))
        juce::Logger::writeToLog ("Instrument " + d.name + ": the saved settings could not be restored");
    if (! slot->prepare (sampleRate))
    {
        error = "could not be prepared";
        return nullptr;
    }
    return slot;
}

std::shared_ptr<InstrumentSlot> PluginHost::reuseInstrument (InstrumentSlot& old, const TrackPluginDescriptor& d,
                                                             const juce::MemoryBlock* state, double sampleRate)
{
    auto slot = std::make_shared<InstrumentSlot> (d.id, old.takePlugin(), instrumentStateFormat (d));
    slot->blankState = old.blankState;
    if (state != nullptr && state->getSize() > 0 && ! slot->restoreState (*state))
        juce::Logger::writeToLog ("Instrument " + d.name + ": the saved settings could not be restored");
    slot->prepare (sampleRate);   // one that throws is silent
    return slot;
}
} // namespace mydaw
