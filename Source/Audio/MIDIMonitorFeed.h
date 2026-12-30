// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Takes the incoming messages for the MIDI monitor, only while it is open
// (MIDIMonitorFeed in MIDIMonitor.swift). Written on the MIDI input threads,
// emptied on the message thread.

#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <atomic>
#include <vector>

namespace mydaw
{
/** A message as it came in. */
struct MIDIMonitorMessage
{
    /** Bytes kept of a long System Exclusive message. */
    static constexpr int maximumBytes = 64;

    double timeMs = 0.0;   // Time::getMillisecondCounterHiRes
    juce::String port;
    std::array<juce::uint8, maximumBytes> bytes {};
    int keptBytes = 0;
    int byteCount = 0;

    int byte (int index) const { return index < keptBytes ? bytes[(size_t) index] : 0; }
};

class MIDIMonitorFeed
{
public:
    MIDIMonitorFeed() = default;

    // Message thread
    void setActive (bool shouldBeActive);
    /** Clock and active sensing come many times a second, so they are taken only when shown. */
    void setTakesClock (bool takes) { takesClock.store (takes); }
    std::vector<MIDIMonitorMessage> takeMessages();

    // MIDI input threads
    void receive (const juce::uint8* data, int size, const juce::String& port, double timeMs);

    /** Messages kept between two looks, against a flood. */
    static constexpr size_t capacity = 4000;

private:
    juce::CriticalSection lock;
    std::atomic<bool> active { false }, takesClock { false };
    std::vector<MIDIMonitorMessage> messages;

    JUCE_DECLARE_NON_COPYABLE (MIDIMonitorFeed)
};
} // namespace mydaw
