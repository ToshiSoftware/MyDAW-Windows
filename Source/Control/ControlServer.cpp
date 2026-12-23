// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ControlServer.h"
#include "ControlProtocol.h"

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <sddl.h>
 #if defined (_MSC_VER)
  #pragma comment (lib, "advapi32.lib")
 #endif
#endif

#include <atomic>
#include <list>
#include <mutex>

namespace mydaw::control
{
/** What the pipe threads and the message thread share; outlives the server
    while a line is on its way to the message thread. */
struct ControlServer::Shared
{
    LineHandler onLine;
    std::atomic<bool> running { false };
};

#if JUCE_WINDOWS

namespace
{
/** "D:P(A;;GA;;;<user SID>)": only this user may open the pipe. */
juce::String userOnlySDDL()
{
    HANDLE token = nullptr;
    if (! OpenProcessToken (GetCurrentProcess(), TOKEN_QUERY, &token))
        return {};
    juce::String sddl;
    DWORD size = 0;
    GetTokenInformation (token, TokenUser, nullptr, 0, &size);
    juce::HeapBlock<char> buffer (size);
    if (size > 0 && GetTokenInformation (token, TokenUser, buffer.get(), size, &size))
    {
        LPWSTR sid = nullptr;
        if (ConvertSidToStringSidW (reinterpret_cast<TOKEN_USER*> (buffer.get())->User.Sid, &sid))
        {
            sddl = "D:P(A;;GA;;;" + juce::String (sid) + ")";
            LocalFree (sid);
        }
    }
    CloseHandle (token);
    return sddl;
}

struct SecurityAttributes
{
    SECURITY_ATTRIBUTES attributes {};
    PSECURITY_DESCRIPTOR descriptor = nullptr;

    bool make()
    {
        const auto sddl = userOnlySDDL();
        if (sddl.isEmpty()
            || ! ConvertStringSecurityDescriptorToSecurityDescriptorW (sddl.toWideCharPointer(), SDDL_REVISION_1, &descriptor, nullptr))
            return false;
        attributes.nLength = sizeof (attributes);
        attributes.lpSecurityDescriptor = descriptor;
        attributes.bInheritHandle = FALSE;
        return true;
    }

    ~SecurityAttributes()
    {
        if (descriptor != nullptr)
            LocalFree (descriptor);
    }
};

HANDLE createInstance (SecurityAttributes& security, bool first)
{
    const auto name = juce::String (pipeName);
    return CreateNamedPipeW (name.toWideCharPointer(),
                             PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                             PIPE_UNLIMITED_INSTANCES, 64 * 1024, 64 * 1024, 0, &security.attributes);
}

juce::String lastErrorText (DWORD code)
{
    LPWSTR text = nullptr;
    FormatMessageW (FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                    nullptr, code, 0, (LPWSTR) &text, 0, nullptr);
    juce::String message = text != nullptr ? juce::String (text).trim() : "error " + juce::String ((int) code);
    if (text != nullptr)
        LocalFree (text);
    return message;
}

/** Waits for an overlapped operation or the stop event. False: stopped or failed. */
bool finish (HANDLE pipe, OVERLAPPED& overlapped, HANDLE stopEvent, DWORD& transferred)
{
    HANDLE events[] = { overlapped.hEvent, stopEvent };
    const auto which = WaitForMultipleObjects (2, events, FALSE, INFINITE);
    if (which != WAIT_OBJECT_0)
    {
        CancelIoEx (pipe, &overlapped);
        GetOverlappedResult (pipe, &overlapped, &transferred, TRUE);
        return false;
    }
    return GetOverlappedResult (pipe, &overlapped, &transferred, FALSE) != FALSE;
}

/** One client: reads lines, answers each in turn. */
class Connection : public juce::Thread
{
public:
    Connection (HANDLE pipeToUse, std::shared_ptr<ControlServer::Shared> sharedToUse, HANDLE stopEventToUse)
        : Thread ("MyDAW control connection"), pipe (pipeToUse), shared (std::move (sharedToUse)), stopEvent (stopEventToUse)
    {
        ioEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);
    }

    ~Connection() override
    {
        stopThread (4000);
        DisconnectNamedPipe (pipe);
        CloseHandle (pipe);
        CloseHandle (ioEvent);
    }

    bool isDone() const { return done.load(); }

    void run() override
    {
        std::string buffer;
        size_t scanned = 0;
        char chunk[64 * 1024];
        while (! threadShouldExit() && shared->running.load())
        {
            OVERLAPPED overlapped {};
            overlapped.hEvent = ioEvent;
            ResetEvent (ioEvent);
            DWORD count = 0;
            if (! ReadFile (pipe, chunk, sizeof (chunk), &count, &overlapped))
            {
                if (GetLastError() != ERROR_IO_PENDING)
                    break;
                if (! finish (pipe, overlapped, stopEvent, count))
                    break;
            }
            if (count == 0)
                continue;
            buffer.append (chunk, count);
            for (;;)
            {
                const auto newline = buffer.find ('\n', scanned);
                if (newline == std::string::npos)
                {
                    scanned = buffer.size();
                    break;
                }
                auto line = buffer.substr (0, newline);
                buffer.erase (0, newline + 1);
                scanned = 0;
                if (! line.empty() && line.back() == '\r')
                    line.pop_back();
                if (line.find_first_not_of (" \t") == std::string::npos)
                    continue;
                if (! answer (juce::String::fromUTF8 (line.data(), (int) line.size())))
                {
                    done = true;
                    return;
                }
            }
            if (buffer.size() > ControlServer::maximumLineLength)
            {
                const auto error = ControlError (ControlError::Reason::invalidParams, "The request line is too long.");
                write (Json::encode (obj ({ { "jsonrpc", "2.0" }, { "id", juce::var() }, { "error", error.toVar() } })));
                break;
            }
        }
        done = true;
    }

private:
    HANDLE pipe;
    HANDLE ioEvent = nullptr;
    std::shared_ptr<ControlServer::Shared> shared;
    HANDLE stopEvent;
    std::atomic<bool> done { false };

    /** Runs the line on the message thread and writes the reply. False: the connection ends. */
    bool answer (const juce::String& line)
    {
        struct Pending
        {
            juce::WaitableEvent finished;
            std::optional<juce::String> reply;
        };
        auto pending = std::make_shared<Pending>();
        auto state = shared;
        juce::MessageManager::callAsync ([state, pending, line]
                                         {
                                             if (state->running.load() && state->onLine)
                                                 pending->reply = state->onLine (line);
                                             pending->finished.signal();
                                         });
        while (! pending->finished.wait (200))
            if (threadShouldExit() || ! shared->running.load())
                return false;
        return ! pending->reply.has_value() || write (*pending->reply);
    }

    bool write (const juce::String& reply)
    {
        const auto text = reply + "\n";
        const auto* data = text.toRawUTF8();
        auto remaining = (DWORD) text.getNumBytesAsUTF8();
        while (remaining > 0)
        {
            OVERLAPPED overlapped {};
            overlapped.hEvent = ioEvent;
            ResetEvent (ioEvent);
            DWORD written = 0;
            if (! WriteFile (pipe, data, remaining, &written, &overlapped))
            {
                if (GetLastError() != ERROR_IO_PENDING)
                    return false;
                if (! finish (pipe, overlapped, stopEvent, written))
                    return false;
            }
            if (written == 0)
                return false;
            data += written;
            remaining -= written;
        }
        return true;
    }
};
} // namespace

/** Waits for clients, one pipe instance at a time, and starts a connection for each. */
class ControlServer::Listener : public juce::Thread
{
public:
    Listener (std::shared_ptr<Shared> sharedToUse, HANDLE firstInstance, std::unique_ptr<SecurityAttributes> securityToUse)
        : Thread ("MyDAW control server"), shared (std::move (sharedToUse)), waiting (firstInstance), security (std::move (securityToUse))
    {
        stopEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);
        connectEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);
    }

    ~Listener() override
    {
        SetEvent (stopEvent);
        stopThread (4000);
        connections.clear();
        if (waiting != INVALID_HANDLE_VALUE)
            CloseHandle (waiting);
        CloseHandle (connectEvent);
        CloseHandle (stopEvent);
    }

    void run() override
    {
        while (! threadShouldExit())
        {
            if (waiting == INVALID_HANDLE_VALUE)
            {
                waiting = createInstance (*security, false);
                if (waiting == INVALID_HANDLE_VALUE)
                {
                    if (WaitForSingleObject (stopEvent, 1000) == WAIT_OBJECT_0)
                        return;
                    continue;
                }
            }
            OVERLAPPED overlapped {};
            overlapped.hEvent = connectEvent;
            ResetEvent (connectEvent);
            bool connected = ConnectNamedPipe (waiting, &overlapped) != FALSE;
            if (! connected)
            {
                const auto error = GetLastError();
                if (error == ERROR_PIPE_CONNECTED)
                    connected = true;
                else if (error == ERROR_IO_PENDING)
                {
                    DWORD unused = 0;
                    connected = finish (waiting, overlapped, stopEvent, unused);
                    if (! connected && WaitForSingleObject (stopEvent, 0) == WAIT_OBJECT_0)
                        return;
                }
            }
            removeFinished();
            if (! connected)
            {
                CloseHandle (waiting);
                waiting = INVALID_HANDLE_VALUE;
                continue;
            }
            auto connection = std::make_unique<Connection> (waiting, shared, stopEvent);
            waiting = INVALID_HANDLE_VALUE;
            connection->startThread();
            connections.push_back (std::move (connection));
        }
    }

    void signalStop() { SetEvent (stopEvent); }

private:
    std::shared_ptr<Shared> shared;
    HANDLE waiting;
    std::unique_ptr<SecurityAttributes> security;
    HANDLE stopEvent = nullptr, connectEvent = nullptr;
    std::list<std::unique_ptr<Connection>> connections;

    void removeFinished()
    {
        connections.remove_if ([] (const auto& c) { return c->isDone(); });
    }
};

ControlServer::StartResult ControlServer::start (juce::String& error)
{
    if (listener != nullptr)
        return StartResult::started;
    auto security = std::make_unique<SecurityAttributes>();
    if (! security->make())
    {
        error = "Could not make the pipe's access rules: " + lastErrorText (GetLastError());
        return StartResult::failed;
    }
    auto first = createInstance (*security, true);
    if (first == INVALID_HANDLE_VALUE)
    {
        const auto code = GetLastError();
        if (code == ERROR_ACCESS_DENIED || code == ERROR_PIPE_BUSY)
        {
            error = "Another MyDAW is already accepting external commands.";
            return StartResult::alreadyRunning;
        }
        error = "Could not open " + juce::String (pipeName) + ": " + lastErrorText (code);
        return StartResult::failed;
    }
    shared->running = true;
    listener = std::make_unique<Listener> (shared, first, std::move (security));
    listener->startThread();
    return StartResult::started;
}

void ControlServer::stop()
{
    shared->running = false;
    if (listener != nullptr)
        listener->signalStop();
    listener.reset();
}

#else

// Not Windows (the model checks build on other systems): no server.
class ControlServer::Listener
{
};

ControlServer::StartResult ControlServer::start (juce::String& error)
{
    error = "External control needs Windows.";
    return StartResult::failed;
}

void ControlServer::stop()
{
    shared->running = false;
    listener.reset();
}

#endif

ControlServer::ControlServer (LineHandler onLine) : shared (std::make_shared<Shared>())
{
    shared->onLine = std::move (onLine);
}

ControlServer::~ControlServer()
{
    stop();
}
} // namespace mydaw::control
