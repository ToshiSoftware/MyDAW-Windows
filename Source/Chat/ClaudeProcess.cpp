// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ClaudeProcess.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
#endif

#include <atomic>
#include <deque>
#include <mutex>
#include <thread>

namespace mydaw
{
/** What the process's threads and the message thread share; lives until the last thread ends. */
struct ClaudeProcess::Shared
{
    std::function<void (const std::vector<juce::var>&)> onMessages;
    std::function<void (int, const juce::String&)> onExit;
    std::atomic<bool> owned { true };     // the ClaudeProcess still wants callbacks
    std::atomic<bool> running { false };

    std::mutex lock;
    std::vector<juce::var> pending;
    bool deliveryScheduled = false;
    std::string stderrTail;

    // The writer: lines waiting for stdin, and whether to close it after them.
    std::deque<std::string> outgoing;
    bool closeInput = false;
    juce::WaitableEvent outgoingReady;

#if JUCE_WINDOWS
    HANDLE process = nullptr;
    HANDLE stdinWrite = nullptr, stdoutRead = nullptr, stderrRead = nullptr;

    ~Shared()
    {
        for (auto* handle : { process, stdinWrite, stdoutRead, stderrRead })
            if (handle != nullptr)
                CloseHandle (handle);
    }
#endif

    /** Reader thread: decoded lines, delivered on the message thread in batches. */
    void deliver (std::vector<juce::var> decoded, const std::shared_ptr<Shared>& self)
    {
        if (decoded.empty())
            return;
        bool schedule = false;
        {
            const std::lock_guard<std::mutex> guard (lock);
            for (auto& v : decoded)
                pending.push_back (std::move (v));
            schedule = ! deliveryScheduled;
            deliveryScheduled = true;
        }
        if (schedule)
            juce::MessageManager::callAsync ([self]
            {
                std::vector<juce::var> batch;
                {
                    const std::lock_guard<std::mutex> guard (self->lock);
                    batch.swap (self->pending);
                    self->deliveryScheduled = false;
                }
                if (self->owned.load() && self->onMessages)
                    self->onMessages (batch);
            });
    }
};

juce::StringArray ClaudeProcess::arguments (const Options& options)
{
    juce::StringArray arguments { "-p",
                                  "--input-format", "stream-json",
                                  "--output-format", "stream-json",
                                  "--verbose",
                                  "--include-partial-messages",
                                  "--permission-prompts", "host",
                                  "--permission-prompt-tool", "stdio" };
    if (options.mcpConfigPath.isNotEmpty())
        arguments.addArray ({ "--mcp-config", options.mcpConfigPath });
    if (options.appendSystemPrompt.isNotEmpty())
        arguments.addArray ({ "--append-system-prompt", options.appendSystemPrompt });
    if (options.resumeSessionID.isNotEmpty())
        arguments.addArray ({ "--resume", options.resumeSessionID });
    if (options.permissionMode.isNotEmpty())
        arguments.addArray ({ "--permission-mode", options.permissionMode });
    if (! options.allowedTools.isEmpty())
        arguments.addArray ({ "--allowedTools", options.allowedTools.joinIntoString (",") });
    return arguments;
}

juce::String ClaudeProcess::quoteArgument (const juce::String& argument)
{
    if (argument.isNotEmpty() && ! argument.containsAnyOf (" \t\n\v\""))
        return argument;
    // Backslashes are literal unless they come before a quote (or the closing quote).
    juce::String quoted ("\"");
    int backslashes = 0;
    for (auto c : argument)
    {
        if (c == '\\')
        {
            ++backslashes;
            continue;
        }
        if (c == '"')
        {
            quoted << juce::String::repeatedString ("\\", backslashes * 2 + 1) << "\"";
            backslashes = 0;
            continue;
        }
        quoted << juce::String::repeatedString ("\\", backslashes);
        backslashes = 0;
        quoted << juce::String::charToString (c);
    }
    quoted << juce::String::repeatedString ("\\", backslashes * 2) << "\"";
    return quoted;
}

ClaudeProcess::ClaudeProcess (Options optionsToUse) : options (std::move (optionsToUse)), shared (std::make_shared<Shared>())
{
}

ClaudeProcess::~ClaudeProcess()
{
    shared->owned = false;
    if (isRunning())
        kill();
}

bool ClaudeProcess::isRunning() const
{
    return shared->running.load();
}

#if JUCE_WINDOWS

namespace
{
/** This process's environment plus MYDAW_CHAT=1 (tools and hooks can tell who started them). */
std::vector<wchar_t> environmentBlock()
{
    std::vector<wchar_t> block;
    if (auto* strings = GetEnvironmentStringsW())
    {
        for (auto* p = strings; *p != 0;)
        {
            const auto length = wcslen (p);
            if (_wcsnicmp (p, L"MYDAW_CHAT=", 11) != 0)
                block.insert (block.end(), p, p + length + 1);
            p += length + 1;
        }
        FreeEnvironmentStringsW (strings);
    }
    const wchar_t extra[] = L"MYDAW_CHAT=1";
    block.insert (block.end(), extra, extra + wcslen (extra) + 1);
    block.push_back (0);
    return block;
}

bool makePipe (HANDLE& parentEnd, HANDLE& childEnd, bool childReads)
{
    SECURITY_ATTRIBUTES attributes { sizeof (SECURITY_ATTRIBUTES), nullptr, TRUE };
    HANDLE read = nullptr, write = nullptr;
    if (! CreatePipe (&read, &write, &attributes, 64 * 1024))
        return false;
    parentEnd = childReads ? write : read;
    childEnd = childReads ? read : write;
    SetHandleInformation (parentEnd, HANDLE_FLAG_INHERIT, 0);
    return true;
}
} // namespace

bool ClaudeProcess::start (juce::String& error)
{
    shared->onMessages = onMessages;
    shared->onExit = onExit;

    HANDLE childStdin = nullptr, childStdout = nullptr, childStderr = nullptr;
    if (! makePipe (shared->stdinWrite, childStdin, true) || ! makePipe (shared->stdoutRead, childStdout, false)
        || ! makePipe (shared->stderrRead, childStderr, false))
    {
        error = "Could not make the pipes.";
        for (auto* h : { childStdin, childStdout, childStderr })
            if (h != nullptr)
                CloseHandle (h);
        return false;
    }

    juce::String commandLine = quoteArgument (options.executable.getFullPathName());
    for (const auto& argument : arguments (options))
        commandLine << " " << quoteArgument (argument);

    STARTUPINFOW startup {};
    startup.cb = sizeof (startup);
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = childStdin;
    startup.hStdOutput = childStdout;
    startup.hStdError = childStderr;
    PROCESS_INFORMATION info {};
    auto environment = environmentBlock();
    std::vector<wchar_t> command (commandLine.toWideCharPointer(), commandLine.toWideCharPointer() + commandLine.length() + 1);
    const auto directory = options.workingDirectory.getFullPathName();
    const bool started = CreateProcessW (nullptr, command.data(), nullptr, nullptr, TRUE,
                                         CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT, environment.data(),
                                         directory.toWideCharPointer(), &startup, &info) != FALSE;
    const auto code = GetLastError();
    CloseHandle (childStdin);
    CloseHandle (childStdout);
    CloseHandle (childStderr);
    if (! started)
    {
        error = "CreateProcess failed (" + juce::String ((int) code) + ").";
        return false;
    }
    CloseHandle (info.hThread);
    shared->process = info.hProcess;
    shared->running = true;

    auto self = shared;
    // stdout: one JSON object per line. Unknown or broken lines are skipped:
    // the format may change between Claude Code versions.
    std::thread ([self]
    {
        std::string buffer;
        char chunk[64 * 1024];
        DWORD count = 0;
        while (ReadFile (self->stdoutRead, chunk, sizeof (chunk), &count, nullptr) && count > 0)
        {
            buffer.append (chunk, count);
            std::vector<juce::var> decoded;
            size_t start = 0;
            for (;;)
            {
                const auto newline = buffer.find ('\n', start);
                if (newline == std::string::npos)
                    break;
                const auto line = juce::String::fromUTF8 (buffer.data() + start, (int) (newline - start)).trim();
                start = newline + 1;
                if (line.startsWithChar ('{'))
                {
                    const auto value = juce::JSON::parse (line);
                    if (value.isObject())
                        decoded.push_back (value);
                }
            }
            buffer.erase (0, start);
            self->deliver (std::move (decoded), self);
        }
    }).detach();

    // stderr: the last 8 KB, for the message when the process stops.
    std::thread ([self]
    {
        char chunk[4096];
        DWORD count = 0;
        while (ReadFile (self->stderrRead, chunk, sizeof (chunk), &count, nullptr) && count > 0)
        {
            const std::lock_guard<std::mutex> guard (self->lock);
            self->stderrTail.append (chunk, count);
            if (self->stderrTail.size() > 8192)
                self->stderrTail.erase (0, self->stderrTail.size() - 8192);
        }
    }).detach();

    // stdin: lines in order; closed when stop() asks, after what is queued.
    std::thread ([self]
    {
        for (;;)
        {
            self->outgoingReady.wait (500);
            if (! self->running.load())
                return;
            for (;;)
            {
                std::string line;
                bool close = false;
                {
                    const std::lock_guard<std::mutex> guard (self->lock);
                    if (! self->outgoing.empty())
                    {
                        line = std::move (self->outgoing.front());
                        self->outgoing.pop_front();
                    }
                    else
                        close = self->closeInput;
                }
                if (close)
                {
                    const std::lock_guard<std::mutex> guard (self->lock);
                    if (self->stdinWrite != nullptr)
                    {
                        CloseHandle (self->stdinWrite);
                        self->stdinWrite = nullptr;
                    }
                    return;
                }
                if (line.empty())
                    break;
                DWORD written = 0;
                const char* data = line.data();
                auto remaining = (DWORD) line.size();
                while (remaining > 0 && WriteFile (self->stdinWrite, data, remaining, &written, nullptr) && written > 0)
                {
                    data += written;
                    remaining -= written;
                }
                if (remaining > 0)
                    return;   // the process went away
            }
        }
    }).detach();

    // The end: let the last stdout lines arrive, then report.
    std::thread ([self]
    {
        WaitForSingleObject (self->process, INFINITE);
        DWORD status = 0;
        GetExitCodeProcess (self->process, &status);
        Sleep (200);
        self->running = false;
        self->outgoingReady.signal();
        juce::String tail;
        {
            const std::lock_guard<std::mutex> guard (self->lock);
            tail = juce::String::fromUTF8 (self->stderrTail.data(), (int) self->stderrTail.size());
        }
        juce::MessageManager::callAsync ([self, status, tail]
        {
            if (self->owned.load() && self->onExit)
                self->onExit ((int) status, tail);
        });
    }).detach();
    return true;
}

void ClaudeProcess::send (const juce::var& message)
{
    if (! isRunning())
        return;
    const auto text = juce::JSON::toString (message, true) + "\n";
    {
        const std::lock_guard<std::mutex> guard (shared->lock);
        shared->outgoing.push_back (text.toStdString());
    }
    shared->outgoingReady.signal();
}

void ClaudeProcess::stop()
{
    {
        const std::lock_guard<std::mutex> guard (shared->lock);
        shared->closeInput = true;
    }
    shared->outgoingReady.signal();
    auto self = shared;
    juce::Timer::callAfterDelay (1500, [self]
    {
        if (self->running.load() && self->process != nullptr)
            TerminateProcess (self->process, 1);
    });
}

void ClaudeProcess::kill()
{
    if (shared->running.load() && shared->process != nullptr)
        TerminateProcess (shared->process, 1);
}

#else

// Not Windows (the model checks build on other systems): the chat does not run.
bool ClaudeProcess::start (juce::String& error)
{
    error = "The chat needs Windows.";
    return false;
}

void ClaudeProcess::send (const juce::var&) {}
void ClaudeProcess::stop() {}
void ClaudeProcess::kill() {}

#endif
} // namespace mydaw
