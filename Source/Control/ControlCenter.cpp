// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ControlCenter.h"
#include "../Chat/ClaudeLocator.h"
#include "../Models/AppSettings.h"
#include "../Models/ProjectState.h"

#include <mutex>

namespace mydaw::control
{
// ControlActivity ------------------------------------------------------------------

void ControlActivity::record (Entry entry)
{
    recent.push_back (std::move (entry));
    while (recent.size() > 100)
        recent.pop_front();
    lit = true;
    startTimer (600);
    sendChangeMessage();
}

void ControlActivity::timerCallback()
{
    stopTimer();
    lit = false;
    sendChangeMessage();
}

// ControlCenter --------------------------------------------------------------------

namespace
{
ControlCenter* current = nullptr;
}

ControlCenter::ControlCenter (ProjectState& s) : state (s)
{
    current = this;
    enabled = AppSettings::get().properties().getBoolValue (AppSettings::externalControlEnabledKey, false);
    if (enabled)
        startServer();
}

ControlCenter::~ControlCenter()
{
    *alive = false;
    stopServer();
    if (current == this)
        current = nullptr;
}

ControlCenter* ControlCenter::instance()
{
    return current;
}

juce::File ControlCenter::relayFile()
{
    return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("mydaw-mcp.exe");
}

juce::String ControlCenter::claudeCodeRegistrationCommand()
{
    const auto claude = ClaudeLocator::executable();
    juce::String command;
    if (claude == juce::File())
        command = "claude";
    else
    {
        command = ClaudeLocator::quoted (claude.getFullPathName());
        if (command.startsWithChar ('\''))
            command = "& " + command;   // PowerShell runs a quoted path with &
    }
    return command + " mcp add --scope user mydaw -- " + ClaudeLocator::quoted (relayFile().getFullPathName());
}

void ControlCenter::setEnabled (bool shouldBeEnabled)
{
    if (shouldBeEnabled == enabled)
        return;
    enabled = shouldBeEnabled;
    AppSettings::get().properties().setValue (AppSettings::externalControlEnabledKey, enabled);
    AppSettings::get().saveNow();
    if (enabled)
        startServer();
    else
        stopServer();
    ControlLog::write (enabled ? "external control turned on" : "external control turned off");
    sendChangeMessage();
}

void ControlCenter::shutdown()
{
    stopServer();
}

void ControlCenter::startServer()
{
    if (server != nullptr || ! enabled)
        return;
    auto newServer = std::make_unique<ControlServer> ([this] (const juce::String& line)
    {
        return commands.respond (line, state, [this] (const juce::String& method, bool ok, const juce::String& detail)
                                 { record (method, ok, detail); });
    });
    juce::String message;
    switch (newServer->start (message))
    {
        case ControlServer::StartResult::started:
            server = std::move (newServer);
            error.clear();
            startRetryCount = 0;
            ControlLog::write ("listening on " + juce::String (pipeName));
            break;
        case ControlServer::StartResult::alreadyRunning:
            // A MyDAW that restarts itself (another sample rate) hands the pipe over as it quits.
            if (startRetryCount < startRetryLimit)
            {
                if (++startRetryCount == 1)
                    ControlLog::write ("pipe in use; waiting for the other MyDAW to let it go");
                juce::Timer::callAfterDelay (1000, [this, token = std::weak_ptr<bool> (alive)]
                                             {
                                                 if (token.lock() != nullptr)
                                                     startServer();
                                             });
                break;
            }
            [[fallthrough]];
        case ControlServer::StartResult::failed:
            startRetryCount = 0;
            error = message;
            ControlLog::write ("could not start: " + message);
            sendChangeMessage();
            break;
    }
}

void ControlCenter::stopServer()
{
    if (server != nullptr)
        server->stop();
    server.reset();
    error.clear();
}

void ControlCenter::record (const juce::String& method, bool ok, const juce::String& detail)
{
    lampAndLog.record ({ juce::Time::getCurrentTime(), method, ok, detail });
    ControlLog::write ((ok ? "ok   " : "FAIL ") + method + " " + detail);
}

// ControlLog -----------------------------------------------------------------------

namespace ControlLog
{
juce::File file()
{
    auto local = juce::SystemStats::getEnvironmentVariable ("LOCALAPPDATA", {});
    const auto base = local.isNotEmpty() ? juce::File (local)
                                         : juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
    return base.getChildFile ("MyDAW").getChildFile ("Logs").getChildFile ("Control.log");
}

void write (const juce::String& message)
{
    static std::mutex lock;
    constexpr juce::int64 maximumSize = 1000000;
    const auto line = juce::Time::getCurrentTime().toISO8601 (true) + " " + message + "\n";
    const std::lock_guard<std::mutex> guard (lock);
    const auto log = file();
    log.getParentDirectory().createDirectory();
    if (log.getSize() > maximumSize)
    {
        juce::MemoryBlock data;
        if (log.loadFileAsData (data))
        {
            const auto* bytes = static_cast<const char*> (data.getData());
            auto start = data.getSize() / 2;
            while (start < data.getSize() && bytes[start] != '\n')
                ++start;
            if (start < data.getSize())
                ++start;
            log.replaceWithData (bytes + start, data.getSize() - start);
        }
    }
    log.appendText (line, false, false, "\n");
}
} // namespace ControlLog
} // namespace mydaw::control
