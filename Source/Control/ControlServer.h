// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Listens on the control pipe (ControlProtocol.h pipeName; ControlServer.swift
// listens on a Unix socket) and hands each line to onLine on the message
// thread, in arrival order. Replies go back on the connection they came from.
//
// A named pipe that only this user can open (its DACL names the user's SID)
// and that refuses remote clients: nothing reaches the network. Each
// connection has its own thread with overlapped reads, so stop() ends them
// at once.

#pragma once

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <optional>

namespace mydaw::control
{
class ControlServer
{
public:
    /** Message thread: a request line; returns the reply line (nullopt: none). */
    using LineHandler = std::function<std::optional<juce::String> (const juce::String& line)>;

    enum class StartResult { started, alreadyRunning, failed };

    explicit ControlServer (LineHandler onLine);
    ~ControlServer();

    /** Opens the pipe; error says why when it fails. */
    StartResult start (juce::String& error);
    void stop();

    /** Longest accepted line: notes for a whole song fit, a runaway client does not fill memory. */
    static constexpr size_t maximumLineLength = 32 * 1024 * 1024;

    struct Shared;

private:
    std::shared_ptr<Shared> shared;
    class Listener;
    std::unique_ptr<Listener> listener;

    JUCE_DECLARE_NON_COPYABLE (ControlServer)
};
} // namespace mydaw::control
