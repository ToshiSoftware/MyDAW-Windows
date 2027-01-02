// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// All external commands and the one-at-a-time execution of requests
// (CommandRegistry.swift). Handlers run on the message thread and are
// synchronous here: starting the transport is synchronous on Windows, and the
// long jobs (export) run in the background and are polled.

#pragma once

#include "ControlProtocol.h"

#include <functional>
#include <map>

namespace mydaw
{
class ProjectState;
}

namespace mydaw::control
{
class CommandRegistry;

/** What a command needs and does (docs/AI_CONTROL_PLAN §5). */
namespace Attribute
{
    constexpr int mutating = 1 << 0;      // changes the project (undoable; refused while the user drags)
    constexpr int destructive = 1 << 1;   // needs confirm: true
    constexpr int stoppedOnly = 1 << 2;   // only while the transport is stopped
    constexpr int longRunning = 1 << 3;   // may take seconds or more
    constexpr int needsProject = 1 << 4;  // needs an open project
    constexpr int core = 1 << 5;          // a tool of its own for AI clients
}

/** What a handler gets. */
struct Context
{
    ProjectState& state;
    Params params;
    CommandRegistry& registry;
};

struct Command
{
    using Handler = std::function<juce::var (Context&)>;
    /** For destructive commands: what would be lost, or nullopt when nothing would. */
    using Confirmation = std::function<std::optional<juce::String> (Context&)>;

    juce::String name, summary;
    juce::var properties;          // JSON Schema properties (an object)
    juce::StringArray required;
    int attributes = 0;
    Confirmation confirmation;
    Handler handler;

    juce::var schema() const;
    juce::var listing() const;
};

/** JSON Schema fragments shared by the commands. */
namespace Schema
{
    juce::var position();
    juce::var track();
    juce::var string (const juce::String& description, const juce::StringArray& values = {});
    juce::var number (const juce::String& description);
    juce::var integer (const juce::String& description);
    juce::var boolean (const juce::String& description);
    /** An object of JSON Schema properties. */
    juce::var properties (std::initializer_list<Entry> entries = {});
    juce::var withDescription (juce::var schema, const juce::String& description);
}

class CommandRegistry
{
public:
    CommandRegistry();

    void add (Command command);
    const Command* find (const juce::String& name) const;
    const std::vector<juce::String>& names() const { return order; }

    /** How a request went, for the log and the activity lamp. */
    using Log = std::function<void (const juce::String& method, bool ok, const juce::String& detail)>;

    /** Answers one request line; nullopt for a notification (no reply). */
    std::optional<juce::String> respond (const juce::String& line, ProjectState& state, const Log& log);

    /** Runs one command after checking its conditions. Also used by batch. */
    juce::var run (const juce::String& method, const juce::var& params, ProjectState& state);

    /** Whether the user is in the middle of a drag (a clip, a marquee, a fader…). */
    static bool isUserDragging (ProjectState& state);

private:
    std::map<juce::String, Command> commands;
    std::vector<juce::String> order;
};

// The command domains (one file each, as in the Mac version's Commands folder).
void registerSystemCommands (CommandRegistry&);
void registerProjectCommands (CommandRegistry&);
void registerTransportCommands (CommandRegistry&);
void registerTrackCommands (CommandRegistry&);
void registerClipCommands (CommandRegistry&);
void registerTakeCommands (CommandRegistry&);
void registerMIDICommands (CommandRegistry&);
void registerPluginCommands (CommandRegistry&);
void registerAutomationCommands (CommandRegistry&);
void registerChordCommands (CommandRegistry&);
void registerSettingsCommands (CommandRegistry&);
void registerExportCommands (CommandRegistry&);
/** As export.cancel, for the user's own Cancel (Views/ExportGuard). */
void cancelExportJob (ProjectState&);
/** What an AI can do when a plug-in hangs in a cancelled export. */
inline constexpr const char* hungExportHint = "MyDAW needs to restart: its window asks the user whether to save the project first. project.save works as well. Should the plug-in respond again, the export ends.";
void registerAnalyzeViewCommands (CommandRegistry&);
void registerBatchCommand (CommandRegistry&);
} // namespace mydaw::control
