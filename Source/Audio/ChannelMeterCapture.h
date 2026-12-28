// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Hands the audio of the metered channel from the audio thread to the channel
// meter (ChannelMeterCapture.swift): one writer, one reader, no locks. Only
// one channel is metered at a time, so the engine has two of these: what comes
// into that channel, and what it sends on.

#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mydaw
{
class ChannelMeterCapture
{
public:
    static constexpr std::size_t capacity = 1u << 17;

    ChannelMeterCapture() : ring (capacity) {}

    /** Audio thread. */
    void write (const float* left, const float* right, int frames) noexcept
    {
        const auto position = written.load (std::memory_order_relaxed);
        auto index = (std::size_t) position & mask;
        for (int i = 0; i < frames; ++i)
        {
            // Relaxed atomics: a reader that is overtaken reads newer audio, no more.
            ring[index].left.store (left[i], std::memory_order_relaxed);
            ring[index].right.store (right[i], std::memory_order_relaxed);
            index = (index + 1) & mask;
        }
        written.store (position + frames, std::memory_order_release);
    }

    std::int64_t writtenFrames() const noexcept { return written.load (std::memory_order_acquire); }

    /** The frames written since `position`, which moves on to the newest. A
        reader that fell far behind (or an offline export running faster than
        it reads) continues from the newest half of the ring. */
    void read (std::int64_t& position, std::vector<float>& left, std::vector<float>& right) const
    {
        const auto end = writtenFrames();
        position = std::min (position, end);
        const auto count = (std::size_t) std::min<std::int64_t> (end - position, (std::int64_t) capacity / 2);
        left.resize (count);
        right.resize (count);
        auto index = (std::size_t) (end - (std::int64_t) count) & mask;
        for (std::size_t i = 0; i < count; ++i)
        {
            left[i] = ring[index].left.load (std::memory_order_relaxed);
            right[i] = ring[index].right.load (std::memory_order_relaxed);
            index = (index + 1) & mask;
        }
        position = end;
    }

private:
    static constexpr std::size_t mask = capacity - 1;
    struct Frame { std::atomic<float> left { 0.0f }, right { 0.0f }; };
    std::vector<Frame> ring;
    std::atomic<std::int64_t> written { 0 };
};
} // namespace mydaw
