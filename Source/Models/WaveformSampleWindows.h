// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The raw samples read so far for one audio file, for the waveforms zoomed in
// past the fine peaks. Several clips on screen can play different places of the
// same file (a clip cut in pieces, a crossfade between two of them): each place
// keeps its own window. With a single one, they would push each other out and
// be read again on every paint, without end.

#pragma once

#include <juce_core/juce_core.h>

#include <algorithm>
#include <memory>
#include <vector>

namespace mydaw
{
/** Raw samples of a part of a file (frames [startFrame, endFrame)). */
struct WaveformSampleWindow
{
    juce::int64 startFrame = 0;
    std::vector<std::vector<float>> channels;
    /** The channel average (a mono track's lane). */
    std::vector<float> combined;
    /** The file has no more samples than these. */
    bool reachesFileEnd = false;

    juce::int64 endFrame() const { return startFrame + (juce::int64) combined.size(); }
    const std::vector<float>& samples (int channel) const
    {
        return channel >= 0 && channel < (int) channels.size() ? channels[(size_t) channel] : combined;
    }
};

class WaveformSampleWindows
{
public:
    using Window = std::shared_ptr<const WaveformSampleWindow>;

    /** Beyond this many frames in all, windows no longer drawn are let go. */
    static constexpr juce::int64 maximumFrames = 40 * 48000;
    /** Drawn within this time counts as still on screen (ms). */
    static constexpr juce::int64 inUseTime = 2000;

    /** The window that holds frames [start, end), or the one with the most of them; nullptr when none has any. */
    Window find (juce::int64 start, juce::int64 end, juce::int64 now)
    {
        Item* best = nullptr;
        juce::int64 most = 0;
        for (auto& item : items)
        {
            const auto shared = std::min (end, item.window->endFrame()) - std::max (start, item.window->startFrame);
            if (shared > most)
            {
                most = shared;
                best = &item;
            }
        }
        if (best == nullptr)
            return nullptr;
        best->lastUsed = now;
        return best->window;
    }

    static bool covers (const Window& window, juce::int64 start, juce::int64 end)
    {
        return window != nullptr && window->startFrame <= start && (window->endFrame() >= end || window->reachesFileEnd);
    }

    void add (Window window, juce::int64 now)
    {
        // One inside the new one is of no more use.
        items.erase (std::remove_if (items.begin(), items.end(), [&] (const Item& i)
                                     { return i.window->startFrame >= window->startFrame && i.window->endFrame() <= window->endFrame(); }),
                     items.end());
        items.push_back ({ std::move (window), now });

        auto total = frames();
        while (total > maximumFrames)
        {
            const auto oldest = std::min_element (items.begin(), items.end(), [] (const Item& a, const Item& b) { return a.lastUsed < b.lastUsed; });
            if (now - oldest->lastUsed <= inUseTime)
                break;
            total -= (juce::int64) oldest->window->combined.size();
            items.erase (oldest);
        }
    }

    juce::int64 frames() const
    {
        juce::int64 total = 0;
        for (const auto& i : items)
            total += (juce::int64) i.window->combined.size();
        return total;
    }

    size_t size() const { return items.size(); }
    void clear() { items.clear(); }

private:
    struct Item
    {
        Window window;
        juce::int64 lastUsed = 0;
    };
    std::vector<Item> items;
};
} // namespace mydaw
