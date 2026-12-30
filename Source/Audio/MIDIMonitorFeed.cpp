// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MIDIMonitorFeed.h"

#include <algorithm>

namespace mydaw
{
void MIDIMonitorFeed::setActive (bool shouldBeActive)
{
    const juce::ScopedLock sl (lock);
    active.store (shouldBeActive);
    messages.clear();
}

std::vector<MIDIMonitorMessage> MIDIMonitorFeed::takeMessages()
{
    std::vector<MIDIMonitorMessage> taken;
    const juce::ScopedLock sl (lock);
    std::swap (taken, messages);
    return taken;
}

void MIDIMonitorFeed::receive (const juce::uint8* data, int size, const juce::String& port, double timeMs)
{
    if (! active.load() || data == nullptr || size < 1)
        return;
    if ((data[0] == 0xF8 || data[0] == 0xFE) && ! takesClock.load())
        return;
    MIDIMonitorMessage message;
    message.timeMs = timeMs;
    message.port = port;
    message.byteCount = size;
    message.keptBytes = std::min (size, MIDIMonitorMessage::maximumBytes);
    std::copy (data, data + message.keptBytes, message.bytes.begin());
    const juce::ScopedLock sl (lock);
    if (active.load() && messages.size() < capacity)
        messages.push_back (std::move (message));
}
} // namespace mydaw
