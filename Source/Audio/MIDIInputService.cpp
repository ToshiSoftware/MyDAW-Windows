// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MIDIInputService.h"

namespace mydaw
{
namespace
{
constexpr double holdSeconds = 0.12;
constexpr int pollMs = 50;
} // namespace

struct MIDIInputService::Input : juce::MidiInputCallback
{
    explicit Input (MIDIInputService& o) : owner (o) {}

    MIDIInputService& owner;
    juce::MidiDeviceInfo info;
    std::unique_ptr<juce::MidiInput> device;
    std::atomic<juce::uint64> count { 0 };
    juce::uint64 lastCount = 0;   // message thread
    double lastMessage = -1.0;    // message thread, seconds

    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& message) override
    {
        const auto* data = message.getRawData();
        // JUCE stamps input in seconds of the high-resolution millisecond counter.
        const double stamp = message.getTimeStamp();
        const double timeMs = stamp > 0.0 ? stamp * 1000.0 : juce::Time::getMillisecondCounterHiRes();
        owner.monitor.receive (data, message.getRawDataSize(), info.name, timeMs);
        if (message.getRawDataSize() < 1 || data[0] < 0x80 || data[0] >= 0xF0)
            return;   // channel messages only
        count.fetch_add (1, std::memory_order_relaxed);
        owner.deliver (message, timeMs);
    }
};

MIDIInputService::MIDIInputService()
    : connection (juce::MidiDeviceListConnection::make ([this] { openInputs(); }))
{
    openInputs();
    startTimer (pollMs);
}

MIDIInputService::~MIDIInputService()
{
    stopTimer();
    for (auto& input : inputs)
        if (input->device != nullptr)
            input->device->stop();
    inputs.clear();
}

void MIDIInputService::deliver (const juce::MidiMessage& message, double timeMs)
{
    if (! onMessage)
        return;
    const auto* data = message.getRawData();
    const int size = message.getRawDataSize();
    const int kind = data[0] & 0xF0;
    const juce::uint32 length = kind == 0xC0 || kind == 0xD0 ? 2u : 3u;
    const juce::uint32 data1 = size > 1 ? (juce::uint32) (data[1] & 0x7F) : 0u;
    const juce::uint32 data2 = size > 2 && length == 3 ? (juce::uint32) (data[2] & 0x7F) : 0u;
    onMessage ((juce::uint32) data[0] | data1 << 8 | data2 << 16 | length << 24, timeMs);
}

void MIDIInputService::openInputs()
{
    const auto available = juce::MidiInput::getAvailableDevices();
    // Inputs that went away are closed; new ones opened.
    for (auto it = inputs.begin(); it != inputs.end();)
    {
        const bool present = std::any_of (available.begin(), available.end(),
                                          [&] (const auto& d) { return d.identifier == (*it)->info.identifier; });
        if (present)
        {
            ++it;
            continue;
        }
        if ((*it)->device != nullptr)
            (*it)->device->stop();
        juce::Logger::writeToLog ("MIDI input gone: " + (*it)->info.name);
        it = inputs.erase (it);
    }
    for (const auto& d : available)
    {
        if (std::any_of (inputs.begin(), inputs.end(), [&] (const auto& i) { return i->info.identifier == d.identifier; }))
            continue;
        auto input = std::make_unique<Input> (*this);
        input->info = d;
        input->device = juce::MidiInput::openDevice (d.identifier, input.get());
        if (input->device == nullptr)
        {
            juce::Logger::writeToLog ("MIDI input could not be opened: " + d.name);
            continue;
        }
        input->device->start();
        juce::Logger::writeToLog ("MIDI input: " + d.name);
        inputs.push_back (std::move (input));
    }
    // In the system's order.
    std::vector<Device> list;
    for (const auto& d : available)
        for (const auto& i : inputs)
            if (i->info.identifier == d.identifier)
                list.push_back ({ d.identifier, d.name, false });
    deviceList = std::move (list);
    timerCallback();
    if (onStatusChanged)
        onStatusChanged();
}

void MIDIInputService::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    bool changed = false;
    for (auto& i : inputs)
    {
        const auto count = i->count.load (std::memory_order_relaxed);
        if (count != i->lastCount)
        {
            i->lastCount = count;
            i->lastMessage = now;
        }
        const bool receiving = i->lastMessage >= 0.0 && now - i->lastMessage < holdSeconds;
        for (auto& d : deviceList)
            if (d.identifier == i->info.identifier && d.receiving != receiving)
            {
                d.receiving = receiving;
                changed = true;
            }
    }
    if (changed && onStatusChanged)
        onStatusChanged();
}
} // namespace mydaw
