// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// One run of the Claude Code CLI in headless stream-json mode
// (ClaudeProcess.swift; docs/AI_CHAT_PLAN §3). Its stdout lines are decoded
// on a reader thread and handed to the message thread in batches; stdin is
// written by a writer thread, so a full pipe never holds the UI up. No console
// window opens for it.

#pragma once

#include <juce_events/juce_events.h>

#include <functional>
#include <memory>
#include <vector>

namespace mydaw
{
class ClaudeProcess
{
public:
    struct Options
    {
        juce::File executable;
        juce::File workingDirectory;
        juce::String mcpConfigPath;        // empty: none
        juce::String appendSystemPrompt;   // empty: none
        juce::String resumeSessionID;      // empty: a new session
        juce::String permissionMode;       // empty: the default
        /** Permission rules allowed without asking (--allowedTools). */
        juce::StringArray allowedTools;
    };

    explicit ClaudeProcess (Options options);
    /** Ends the process if it still runs. */
    ~ClaudeProcess();

    /** Message thread: decoded JSON objects, in order. */
    std::function<void (const std::vector<juce::var>&)> onMessages;
    /** Message thread: the process ended, with its exit status and the end of its stderr. */
    std::function<void (int status, const juce::String& stderrTail)> onExit;

    /** False with error when the CLI could not be started. */
    bool start (juce::String& error);
    bool isRunning() const;

    /** Writes one JSON line to the CLI. */
    void send (const juce::var& message);
    /** Ends the CLI: closes its input (it finishes the turn and exits), then
        terminates it if it is still there 1.5 s later. */
    void stop();
    /** For MyDAW's quit: no waiting. */
    void kill();

    /** The command line's arguments (also used by the tests). */
    static juce::StringArray arguments (const Options& options);
    /** One argument quoted for CreateProcess (CommandLineToArgvW rules). */
    static juce::String quoteArgument (const juce::String& argument);

    struct Shared;

private:
    Options options;
    std::shared_ptr<Shared> shared;

    JUCE_DECLARE_NON_COPYABLE (ClaudeProcess)
};
} // namespace mydaw
