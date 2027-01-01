// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Hands an object from the message thread to the audio thread without locks
// or frees on the audio thread. The message thread publishes a new value; the
// audio thread picks it up at its next callback and puts the one it replaces
// on a retired list, which the message thread deletes later (collect()).

#pragma once

#include <atomic>
#include <memory>

namespace mydaw
{
template <typename T>
class RealtimeSwap
{
public:
    RealtimeSwap() = default;

    ~RealtimeSwap()
    {
        delete pending.exchange (nullptr);
        delete current;
        collect();
    }

    /** Message thread: the value the audio thread uses from its next call on. */
    void publish (std::unique_ptr<T> value)
    {
        auto* node = new Node { std::move (*value), nullptr };
        delete pending.exchange (node);   // one the audio thread never saw
        collect();
    }

    /** Message thread: whether the audio thread has not taken the last value yet. */
    bool isPending() const { return pending.load() != nullptr; }

    /** Audio thread: the current value (nullptr before the first publish). */
    T* acquire() noexcept
    {
        if (auto* next = pending.exchange (nullptr, std::memory_order_acq_rel))
        {
            if (auto* old = current)
            {
                old->next = retired.load (std::memory_order_relaxed);
                while (! retired.compare_exchange_weak (old->next, old, std::memory_order_release, std::memory_order_relaxed))
                {
                }
            }
            current = next;
        }
        return current != nullptr ? &current->value : nullptr;
    }

    /** Message thread: frees the values the audio thread has replaced. */
    void collect()
    {
        auto* node = retired.exchange (nullptr, std::memory_order_acquire);
        while (node != nullptr)
        {
            auto* next = node->next;
            delete node;
            node = next;
        }
    }

private:
    struct Node
    {
        T value;
        Node* next;
    };

    std::atomic<Node*> pending { nullptr };
    std::atomic<Node*> retired { nullptr };
    Node* current = nullptr;   // audio thread

    RealtimeSwap (const RealtimeSwap&) = delete;
    RealtimeSwap& operator= (const RealtimeSwap&) = delete;
};
} // namespace mydaw
