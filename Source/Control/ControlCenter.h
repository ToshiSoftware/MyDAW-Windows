// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// External command control as a whole (ControlCenter.swift;
// docs/AI_CONTROL_PLAN §6.1): the on/off setting, the server, the commands,
// and what the transport bar's "AI" lamp shows. Made by the application
// after the project state and gone before it.

#pragma once

#include "CommandRegistry.h"
#include "ControlServer.h"

#include <juce_events/juce_events.h>

#include <deque>

namespace mydaw
{
class ProjectState;
}

namespace mydaw::control
{
/** The lamp's state and the recent commands; sends a change message when either changes. */
class ControlActivity : public juce::ChangeBroadcaster, private juce::Timer
{
public:
    struct Entry
    {
        juce::Time date;
        juce::String method;
        bool ok = true;
        juce::String detail;
    };

    /** Lit for a moment after each command. */
    bool isLit() const { return lit; }
    const std::deque<Entry>& entries() const { return recent; }

    void record (Entry entry);

private:
    bool lit = false;
    std::deque<Entry> recent;
    void timerCallback() override;
};

class ControlCenter : public juce::ChangeBroadcaster
{
public:
    explicit ControlCenter (ProjectState& state);
    ~ControlCenter() override;

    /** The one made by the application, or nullptr. */
    static ControlCenter* instance();

    /** Off by default; MyDAW listens only while this is on. */
    bool isEnabled() const { return enabled; }
    void setEnabled (bool shouldBeEnabled);
    /** Why the server could not start, shown in the settings. */
    juce::String serverError() const { return error; }

    ControlActivity& activity() { return lampAndLog; }
    CommandRegistry& registry() { return commands; }

    /** Closes the pipe (at quit). */
    void shutdown();

    /** The relay next to MyDAW.exe. */
    static juce::File relayFile();
    /** Registers the relay with Claude Code (for every project of the user),
        for PowerShell; claude by its full path when found. */
    static juce::String claudeCodeRegistrationCommand();

private:
    ProjectState& state;
    CommandRegistry commands;
    ControlActivity lampAndLog;
    std::unique_ptr<ControlServer> server;
    bool enabled = false;
    juce::String error;
    int startRetryCount = 0;
    static constexpr int startRetryLimit = 30;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);

    void startServer();
    void stopServer();
    void record (const juce::String& method, bool ok, const juce::String& detail);

    JUCE_DECLARE_NON_COPYABLE (ControlCenter)
};

/** %LOCALAPPDATA%\MyDAW\Logs\Control.log: time, command, result. Past 1 MB the older half is dropped. */
namespace ControlLog
{
    juce::File file();
    void write (const juce::String& message);
}
} // namespace mydaw::control
