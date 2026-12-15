// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "BuiltInProcessor.h"
#include "../Models/BinaryPlist.h"

namespace mydaw
{
BuiltInProcessor::BuiltInProcessor (const BuiltInEffect& e)
    : juce::AudioPluginInstance (BusesProperties()
                                     .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                     .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      effect (e),
      dsp (e.makeKernel())
{
    auto* base = new juce::DynamicObject();
    base->setProperty ("type", (juce::int64) BuiltIn::componentType);
    base->setProperty ("subtype", (juce::int64) effect.subtype);
    base->setProperty ("manufacturer", (juce::int64) BuiltIn::manufacturer);
    base->setProperty ("version", (juce::int64) effect.version);
    base->setProperty ("data", juce::var (juce::MemoryBlock()));
    baseState = juce::var (base);
}

BuiltInProcessor::~BuiltInProcessor() = default;

juce::MemoryBlock BuiltInProcessor::captureState() const
{
    auto* state = new juce::DynamicObject();
    juce::var result (state);
    if (auto* base = baseState.getDynamicObject())
        for (const auto& p : base->getProperties())
            if (p.name.toString() != effect.stateKey)
                state->setProperty (p.name, p.value);
    auto* values = new juce::DynamicObject();
    for (const auto& parameter : dsp->parameters())
        values->setProperty (parameter.identifier, (double) dsp->targetValue (parameter.address));
    state->setProperty (effect.stateKey, juce::var (values));
    return BinaryPlist::write (result);
}

bool BuiltInProcessor::restoreState (const juce::MemoryBlock& block)
{
    const auto parsed = BinaryPlist::read (block);
    if (! parsed.has_value() || parsed->getDynamicObject() == nullptr)
        return false;
    baseState = *parsed;
    const auto values = (*parsed)[juce::Identifier (effect.stateKey)];
    if (auto* object = values.getDynamicObject())
        for (const auto& parameter : dsp->parameters())
        {
            const auto v = object->getProperty (parameter.identifier);
            if (v.isDouble() || v.isInt() || v.isInt64() || v.isBool())
                dsp->applyParameter (parameter.address, (float) (double) v);
            else if (v.isVoid() && parameter.valueWhenMissing.has_value())
                dsp->applyParameter (parameter.address, *parameter.valueWhenMissing);
        }
    return true;
}

void BuiltInProcessor::setParameter (int address, float value)
{
    dsp->applyParameter (address, value);
}

juce::String BuiltInProcessor::channelName() const
{
    return channel;
}

void BuiltInProcessor::setChannelName (const juce::String& name)
{
    if (name == channel)
        return;
    channel = name;
    if (onChannelNameChanged)
        onChannelNameChanged();
}

void BuiltInProcessor::prepareToPlay (double sampleRate, int maximumBlock)
{
    preparedBlock = std::max (1, maximumBlock);
    dsp->prepare (sampleRate, preparedBlock);
    setLatencySamples (dsp->latencySamples());
}

bool BuiltInProcessor::isBusesLayoutSupported (const BusesLayout& layout) const
{
    const auto in = layout.getMainInputChannelSet(), out = layout.getMainOutputChannelSet();
    return in == out && (in == juce::AudioChannelSet::mono() || in == juce::AudioChannelSet::stereo());
}

void BuiltInProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    const int channels = std::min (buffer.getNumChannels(), 2);
    const int frames = buffer.getNumSamples();
    if (channels == 0 || frames == 0 || preparedBlock == 0)
        return;

    // The host's tempo and song position (MyFXRenderer).
    if (auto* tempo = dsp->tempo())
    {
        std::optional<double> position;
        if (auto* head = getPlayHead())
            if (auto info = head->getPosition())
            {
                const auto signature = info->getTimeSignature();
                tempo->update (info->getBpm().orFallback (0.0),
                               signature.hasValue() ? (double) signature->numerator : 0.0,
                               signature.hasValue() ? signature->denominator : 0);
                if (info->getIsPlaying() || info->getIsRecording())
                    if (auto ppq = info->getPpqPosition())
                        position = *ppq;
            }
        tempo->updatePosition (position);
    }

    auto* left = buffer.getWritePointer (0);
    auto* right = channels > 1 ? buffer.getWritePointer (1) : nullptr;
    for (int done = 0; done < frames;)
    {
        const int n = std::min (preparedBlock, frames - done);
        dsp->process (left + done, (right != nullptr ? right : left) + done, left + done,
                      right != nullptr ? right + done : nullptr, n);
        done += n;
    }
    for (int ch = 2; ch < buffer.getNumChannels(); ++ch)
        buffer.clear (ch, 0, frames);
}

juce::AudioProcessorEditor* BuiltInProcessor::createEditor()
{
    return effect.makeEditor != nullptr ? effect.makeEditor (*this) : nullptr;
}

void BuiltInProcessor::setStateInformation (const void* data, int size)
{
    if (data != nullptr && size > 0)
        restoreState (juce::MemoryBlock (data, (size_t) size));
}

void BuiltInProcessor::fillInPluginDescription (juce::PluginDescription& d) const
{
    d.name = effect.fullName();
    d.descriptiveName = d.name;
    d.pluginFormatName = "MyDAW";
    d.category = "Effect";
    d.manufacturerName = "MyDAW";
    d.version = juce::String ((effect.version >> 16) & 0xffff) + "." + juce::String ((effect.version >> 8) & 0xff)
              + "." + juce::String (effect.version & 0xff);
    d.fileOrIdentifier = "MyDAW:" + effect.name;
    d.uniqueId = d.deprecatedUid = (int) effect.subtype;
    d.isInstrument = false;
    d.numInputChannels = d.numOutputChannels = 2;
}
} // namespace mydaw
