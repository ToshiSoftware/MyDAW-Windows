// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// mydaw-mcp.exe: the relay between AI clients and MyDAW (Tools/mydaw-mcp of
// the Mac version; docs/AI_CONTROL_PLAN §2). It sits next to MyDAW.exe.
//
// Without arguments it is an MCP server on stdin/stdout (newline-delimited
// JSON-RPC), as AI clients start it:
//   claude mcp add --scope user mydaw -- "C:\Program Files\MyDAW\mydaw-mcp.exe"
//
// With arguments it is the CLI:
//   mydaw-mcp ping
//   mydaw-mcp list [domain]
//   mydaw-mcp call <method> [json]
//   mydaw-mcp state [full]
//
// It talks JSON-RPC 2.0 to MyDAW over the pipe \\.\pipe\MyDAW-control, one
// line per message. Tools: MyDAW's "core" commands each as a tool of their
// own (fetched from MyDAW, so the relay knows nothing about the DAW), plus
// generic tools that reach every command. MyDAW is started only when a tool
// is called, never when the client starts the server.

#include <juce_core/juce_core.h>

#if JUCE_WINDOWS
 #ifndef NOMINMAX
  #define NOMINMAX
 #endif
 #ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
 #endif
 #include <windows.h>
 #include <shellapi.h>
 #include <tlhelp32.h>
 #if defined (_MSC_VER)
  #pragma comment (lib, "shell32.lib")
 #endif
#endif

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
const juce::String notAccepting = "MyDAW is not accepting commands. Start MyDAW and turn on Settings > External Control (AI).";
const juce::String disabledMessage = "DISABLED: MyDAW is running but does not accept commands. Ask the user to turn on "
                                     "Settings > External Control (AI) in MyDAW and press Apply.";

struct RelayError : std::runtime_error
{
    using std::runtime_error::runtime_error;
    explicit RelayError (const juce::String& message) : std::runtime_error (message.toStdString()) {}
    juce::String text() const { return juce::String::fromUTF8 (what()); }
};

juce::var object (std::initializer_list<std::pair<const char*, juce::var>> entries)
{
    auto* o = new juce::DynamicObject();
    for (const auto& [key, value] : entries)
        o->setProperty (key, value);
    return juce::var (o);
}

juce::String oneLine (const juce::var& value)
{
    return juce::JSON::toString (value, true);
}

// Standard input and output, as UTF-8 bytes ---------------------------------------

#if JUCE_WINDOWS
void writeOut (HANDLE handle, const juce::String& text)
{
    const auto* data = text.toRawUTF8();
    auto remaining = (DWORD) text.getNumBytesAsUTF8();
    while (remaining > 0)
    {
        DWORD written = 0;
        if (! WriteFile (handle, data, remaining, &written, nullptr) || written == 0)
            return;
        data += written;
        remaining -= written;
    }
}

void printLine (const juce::String& text) { writeOut (GetStdHandle (STD_OUTPUT_HANDLE), text + "\r\n"); }
void printError (const juce::String& text) { writeOut (GetStdHandle (STD_ERROR_HANDLE), text + "\r\n"); }
#else
void printLine (const juce::String& text) { std::fputs ((text + "\n").toRawUTF8(), stdout); std::fflush (stdout); }
void printError (const juce::String& text) { std::fputs ((text + "\n").toRawUTF8(), stderr); }
#endif

// One connection to MyDAW -------------------------------------------------------------

class Connection
{
public:
    Connection()
    {
#if JUCE_WINDOWS
        const auto name = juce::String ("\\\\.\\pipe\\MyDAW-control");
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            pipe = CreateFileW (name.toWideCharPointer(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
            if (pipe != INVALID_HANDLE_VALUE)
                return;
            // Every instance busy for a moment: wait for the next one.
            if (GetLastError() != ERROR_PIPE_BUSY || ! WaitNamedPipeW (name.toWideCharPointer(), 2000))
                break;
        }
        throw RelayError (notAccepting);
#else
        throw RelayError (notAccepting);
#endif
    }

    ~Connection()
    {
#if JUCE_WINDOWS
        if (pipe != INVALID_HANDLE_VALUE)
            CloseHandle (pipe);
#endif
    }

    /** Sends one request and returns the whole response object. */
    juce::var request (const juce::String& method, const juce::var& params)
    {
        const int id = nextID++;
        const auto message = object ({ { "jsonrpc", "2.0" }, { "id", id }, { "method", method }, { "params", params } });
        write (oneLine (message) + "\n");
        for (;;)
        {
            const auto response = juce::JSON::parse (readLine());
            if (response.isObject() && response.hasProperty ("id") && (int) response["id"] == id)
                return response;
        }
    }

private:
#if JUCE_WINDOWS
    HANDLE pipe = INVALID_HANDLE_VALUE;
#endif
    std::string buffer;
    int nextID = 1;

    void write (const juce::String& text)
    {
#if JUCE_WINDOWS
        const auto* data = text.toRawUTF8();
        auto remaining = (DWORD) text.getNumBytesAsUTF8();
        while (remaining > 0)
        {
            DWORD written = 0;
            if (! WriteFile (pipe, data, remaining, &written, nullptr) || written == 0)
                throw RelayError ("Could not send to MyDAW.");
            data += written;
            remaining -= written;
        }
#else
        juce::ignoreUnused (text);
#endif
    }

    juce::String readLine()
    {
        for (;;)
        {
            const auto newline = buffer.find ('\n');
            if (newline != std::string::npos)
            {
                auto line = juce::String::fromUTF8 (buffer.data(), (int) newline);
                buffer.erase (0, newline + 1);
                return line;
            }
#if JUCE_WINDOWS
            char chunk[64 * 1024];
            DWORD count = 0;
            if (! ReadFile (pipe, chunk, sizeof (chunk), &count, nullptr) || count == 0)
                throw RelayError ("MyDAW closed the connection.");
            buffer.append (chunk, count);
#else
            throw RelayError ("MyDAW closed the connection.");
#endif
        }
    }
};

// Starting MyDAW ---------------------------------------------------------------------

namespace Launcher
{
    juce::File myDAW()
    {
        return juce::File::getSpecialLocation (juce::File::currentExecutableFile).getSiblingFile ("MyDAW.exe");
    }

    bool isMyDAWRunning()
    {
#if JUCE_WINDOWS
        bool found = false;
        auto snapshot = CreateToolhelp32Snapshot (TH32CS_SNAPPROCESS, 0);
        if (snapshot == INVALID_HANDLE_VALUE)
            return false;
        PROCESSENTRY32W entry {};
        entry.dwSize = sizeof (entry);
        for (bool more = Process32FirstW (snapshot, &entry); more && ! found; more = Process32NextW (snapshot, &entry))
            found = _wcsicmp (entry.szExeFile, L"MyDAW.exe") == 0;
        CloseHandle (snapshot);
        return found;
#else
        return false;
#endif
    }

    void launchMyDAW()
    {
        const auto exe = myDAW();
        if (! exe.existsAsFile())
            throw RelayError ("Could not start MyDAW: " + exe.getFullPathName() + " is not there.");
#if JUCE_WINDOWS
        // Its own process, not tied to this one's input and output.
        auto commandLine = "\"" + exe.getFullPathName() + "\"";
        std::vector<wchar_t> command (commandLine.toWideCharPointer(), commandLine.toWideCharPointer() + commandLine.length() + 1);
        STARTUPINFOW startup {};
        startup.cb = sizeof (startup);
        PROCESS_INFORMATION info {};
        const auto folder = exe.getParentDirectory().getFullPathName();
        if (! CreateProcessW (exe.getFullPathName().toWideCharPointer(), command.data(), nullptr, nullptr, FALSE,
                              DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP, nullptr, folder.toWideCharPointer(), &startup, &info))
            throw RelayError ("Could not start MyDAW.");
        CloseHandle (info.hThread);
        CloseHandle (info.hProcess);
#endif
    }
}

// The MCP server ---------------------------------------------------------------------

class MCPServer
{
public:
    int run()
    {
#if JUCE_WINDOWS
        auto input = GetStdHandle (STD_INPUT_HANDLE);
        std::string buffer;
        char chunk[64 * 1024];
        for (;;)
        {
            DWORD count = 0;
            if (! ReadFile (input, chunk, sizeof (chunk), &count, nullptr) || count == 0)
                return 0;
            buffer.append (chunk, count);
            for (;;)
            {
                const auto newline = buffer.find ('\n');
                if (newline == std::string::npos)
                    break;
                const auto line = juce::String::fromUTF8 (buffer.data(), (int) newline).trim();
                buffer.erase (0, newline + 1);
                if (line.isNotEmpty())
                    handle (line);
            }
        }
#else
        return 0;
#endif
    }

private:
    std::unique_ptr<Connection> connection;
    juce::Array<juce::var> coreCommands;   // as last fetched from MyDAW (empty until it answered)
    bool listedWithCoreTools = false;

    static juce::StringArray supportedVersions() { return { "2025-06-18", "2025-03-26", "2024-11-05" }; }

    static juce::String instructions()
    {
        return "MyDAW is a digital audio workstation on this PC. Call mydaw_describe once "
               "before the first command: it explains track references, positions "
               "(\"bar:beat:tick\", e.g. \"9:1:0\"), dB levels and the confirmation rule. "
               "Read the project with project_get_state before changing it. Commands that "
               "answer NEEDS_CONFIRMATION must be confirmed by the user before you send "
               "them again with \"confirm\": true. mydaw_list_commands lists every command; "
               "mydaw_run_command runs any of them.";
    }

    void send (const juce::var& message) { printLine (oneLine (message)); }

    void reply (const juce::var& id, const juce::var& result)
    {
        send (object ({ { "jsonrpc", "2.0" }, { "id", id }, { "result", result } }));
    }

    void handle (const juce::String& line)
    {
        const auto message = juce::JSON::parse (line);
        if (! message.isObject())
        {
            send (object ({ { "jsonrpc", "2.0" }, { "id", juce::var() },
                            { "error", object ({ { "code", -32700 }, { "message", "Parse error" } }) } }));
            return;
        }
        if (! message["method"].isString())
            return;   // a response to us: none expected
        const auto method = message["method"].toString();
        const auto params = message["params"].isObject() ? message["params"] : juce::var (new juce::DynamicObject());
        // Notifications get no answer.
        if (! message.hasProperty ("id") || message["id"].isVoid())
            return;
        const auto id = message["id"];

        if (method == "initialize")
        {
            const auto requested = params["protocolVersion"].toString();
            const auto version = supportedVersions().contains (requested) ? requested : supportedVersions()[0];
            reply (id, object ({ { "protocolVersion", version },
                                 { "capabilities", object ({ { "tools", object ({ { "listChanged", true } }) } }) },
                                 { "serverInfo", object ({ { "name", "mydaw" }, { "title", "MyDAW" }, { "version", "1" } }) },
                                 { "instructions", instructions() } }));
        }
        else if (method == "ping")
            reply (id, juce::var (new juce::DynamicObject()));
        else if (method == "tools/list")
            reply (id, object ({ { "tools", toolList() } }));
        else if (method == "tools/call")
        {
            const auto arguments = params["arguments"].isObject() ? params["arguments"] : juce::var (new juce::DynamicObject());
            reply (id, callTool (params["name"].toString(), arguments));
            notifyIfToolsChanged();
        }
        else
            send (object ({ { "jsonrpc", "2.0" }, { "id", id },
                            { "error", object ({ { "code", -32601 }, { "message", "Method not found: " + method } }) } }));
    }

    // Tools ------------------------------------------------------------------------------

    static juce::String toolName (const juce::String& command) { return command.replaceCharacter ('.', '_'); }

    static juce::Array<juce::var> genericTools()
    {
        auto emptyObject = [] { return object ({ { "type", "object" }, { "properties", juce::var (new juce::DynamicObject()) } }); };
        return {
            object ({ { "name", "mydaw_describe" },
                      { "description", "How to use MyDAW's commands: references, positions, units and the confirmation rule. Read once before the first command." },
                      { "inputSchema", emptyObject() },
                      { "annotations", object ({ { "readOnlyHint", true } }) } }),
            object ({ { "name", "mydaw_list_commands" },
                      { "description", "Lists every MyDAW command with its parameters (JSON Schema) and attributes. 'domain' limits it to one area, e.g. \"track\", \"clip\", \"midi\", \"plugin\"." },
                      { "inputSchema", object ({ { "type", "object" },
                                                 { "properties", object ({ { "domain", object ({ { "type", "string" },
                                                                                                  { "description", "Only this domain (the part before the dot)." } }) } }) } }) },
                      { "annotations", object ({ { "readOnlyHint", true } }) } }),
            object ({ { "name", "mydaw_run_command" },
                      { "description", "Runs any MyDAW command by name (see mydaw_list_commands) with its parameters." },
                      { "inputSchema", object ({ { "type", "object" },
                                                 { "properties", object ({ { "command", object ({ { "type", "string" }, { "description", "Command name, e.g. \"transport.play\"." } }) },
                                                                           { "params", object ({ { "type", "object" }, { "description", "The command's parameters." } }) } }) },
                                                 { "required", juce::Array<juce::var> { "command" } } }) } }) };
    }

    static juce::StringArray attributesOf (const juce::var& command)
    {
        juce::StringArray attributes;
        if (auto* list = command["attributes"].getArray())
            for (const auto& a : *list)
                attributes.add (a.toString());
        return attributes;
    }

    juce::Array<juce::var> toolList()
    {
        // Ask MyDAW only if it already runs and listens; never start it here.
        if (coreCommands.isEmpty())
            if (auto commands = fetchCoreCommands (false))
                coreCommands = *commands;
        listedWithCoreTools = ! coreCommands.isEmpty();
        auto tools = genericTools();
        for (const auto& command : coreCommands)
        {
            const auto name = command["name"].toString();
            if (name.isEmpty())
                continue;
            const auto attributes = attributesOf (command);
            auto description = command["summary"].toString();
            if (attributes.contains ("destructive"))
                description << " Destructive: ask the user, then send \"confirm\": true.";
            if (attributes.contains ("stoppedOnly"))
                description << " Only while stopped.";
            auto tool = object ({ { "name", toolName (name) }, { "description", description },
                                  { "inputSchema", command["params"].isObject() ? command["params"] : object ({ { "type", "object" } }) } });
            const bool readsOnly = name.endsWith (".get") || name.contains (".get_") || name.contains (".list");
            if (readsOnly && ! attributes.contains ("mutating"))
                tool.getDynamicObject()->setProperty ("annotations", object ({ { "readOnlyHint", true } }));
            else if (attributes.contains ("destructive"))
                tool.getDynamicObject()->setProperty ("annotations", object ({ { "destructiveHint", true } }));
            tools.add (tool);
        }
        return tools;
    }

    /** After the first successful call, tell a client that listed tools while
        MyDAW was not running that the core tools are now there. */
    void notifyIfToolsChanged()
    {
        if (listedWithCoreTools || connection == nullptr)
            return;
        if (auto commands = fetchCoreCommands (false); commands && ! commands->isEmpty())
        {
            coreCommands = *commands;
            listedWithCoreTools = true;
            send (object ({ { "jsonrpc", "2.0" }, { "method", "notifications/tools/list_changed" } }));
        }
    }

    static juce::var toolResult (const juce::String& text, bool isError)
    {
        return object ({ { "content", juce::Array<juce::var> { object ({ { "type", "text" }, { "text", text } }) } },
                         { "isError", isError } });
    }

    juce::var callTool (const juce::String& name, const juce::var& arguments)
    {
        juce::String method;
        juce::var params = arguments;
        if (name == "mydaw_describe")
        {
            method = "system.describe";
            params = juce::var (new juce::DynamicObject());
        }
        else if (name == "mydaw_list_commands")
            method = "system.list_commands";
        else if (name == "mydaw_run_command")
        {
            method = arguments["command"].toString();
            if (method.isEmpty())
                return toolResult ("mydaw_run_command needs \"command\" (a command name such as \"transport.play\").", true);
            params = arguments["params"].isObject() ? arguments["params"] : juce::var (new juce::DynamicObject());
        }
        else
        {
            for (const auto& command : coreCommands)
                if (toolName (command["name"].toString()) == name)
                    method = command["name"].toString();
            if (method.isEmpty())
            {
                // A core tool of an older listing: its name maps back.
                if (! name.containsChar ('_'))
                    return toolResult ("Unknown tool " + name + ".", true);
                method = name.upToFirstOccurrenceOf ("_", false, false) + "." + name.fromFirstOccurrenceOf ("_", false, false);
            }
        }

        try
        {
            const auto response = request (method, params, true);
            if (response["error"].isObject())
                return toolResult (describe (response["error"]), true);
            const auto result = response["result"];
            if (method == "system.describe" && result["text"].isString())
                return toolResult (result["text"].toString(), false);
            return toolResult (oneLine (result), false);
        }
        catch (const RelayError& error)
        {
            return toolResult (error.text(), true);
        }
    }

    /** The error for the AI to read: reason, message and hint. */
    static juce::String describe (const juce::var& error)
    {
        const auto data = error["data"];
        auto text = (data["reason"].isString() ? data["reason"].toString() : juce::String ("ERROR")) + ": " + error["message"].toString();
        if (data["hint"].isString())
            text << "\nHint: " << data["hint"].toString();
        if (auto* d = data.getDynamicObject())
        {
            auto* extra = new juce::DynamicObject();
            for (const auto& property : d->getProperties())
                if (property.name.toString() != "reason" && property.name.toString() != "hint")
                    extra->setProperty (property.name, property.value);
            juce::var extraVar (extra);
            if (! extra->getProperties().isEmpty())
                text << "\n" << oneLine (extraVar);
        }
        return text;
    }

    // MyDAW ------------------------------------------------------------------------------

    std::optional<juce::Array<juce::var>> fetchCoreCommands (bool launching)
    {
        try
        {
            const auto response = request ("system.list_commands", juce::var (new juce::DynamicObject()), launching);
            juce::Array<juce::var> core;
            if (auto* commands = response["result"]["commands"].getArray())
                for (const auto& command : *commands)
                    if (attributesOf (command).contains ("core"))
                        core.add (command);
            return core;
        }
        catch (const RelayError&)
        {
            return std::nullopt;
        }
    }

    /** Sends a command, reconnecting once if MyDAW was restarted, and starting MyDAW if it does not run. */
    juce::var request (const juce::String& method, const juce::var& params, bool launching)
    {
        if (connection != nullptr)
        {
            try
            {
                return connection->request (method, params);
            }
            catch (const RelayError&)
            {
                connection.reset();
            }
        }
        connection = connect (launching);
        return connection->request (method, params);
    }

    static std::unique_ptr<Connection> connect (bool launching)
    {
        try
        {
            return std::make_unique<Connection>();
        }
        catch (const RelayError&)
        {
            if (! launching)
                throw RelayError ("MyDAW is not running.");
        }
        const bool wasRunning = Launcher::isMyDAWRunning();
        if (! wasRunning)
            Launcher::launchMyDAW();
        // MyDAW opens its pipe once its window is up.
        const auto deadline = juce::Time::getMillisecondCounterHiRes() + (wasRunning ? 2000.0 : 30000.0);
        while (juce::Time::getMillisecondCounterHiRes() < deadline)
        {
            try
            {
                return std::make_unique<Connection>();
            }
            catch (const RelayError&)
            {
                juce::Thread::sleep (250);
            }
        }
        throw RelayError (disabledMessage);
    }
};

// The CLI ---------------------------------------------------------------------------

const char* const usage =
    "usage: mydaw-mcp <command>      (no command: MCP server on stdin/stdout)\n"
    "  mcp                        MCP server (same as no command)\n"
    "  ping                       check that MyDAW answers\n"
    "  list [domain]              list commands (optionally one domain, e.g. transport)\n"
    "  call <method> [json]       run a command, e.g. call transport.play \"{\\\"from\\\":\\\"9:1:0\\\"}\"\n"
    "  state [full]               project.get_state";

/** Prints the result, or the error to stderr with exit status 1. */
int finish (const juce::var& response)
{
    if (response.hasProperty ("error"))
    {
        printError ("error: " + juce::JSON::toString (response["error"], false));
        return 1;
    }
    printLine (juce::JSON::toString (response["result"], false));
    return 0;
}

int runCLI (const juce::StringArray& arguments)
{
    try
    {
        Connection connection;
        const auto command = arguments[0];
        auto params = juce::var (new juce::DynamicObject());
        if (command == "ping")
            return finish (connection.request ("system.ping", params));
        if (command == "list")
        {
            if (arguments.size() > 1)
                params.getDynamicObject()->setProperty ("domain", arguments[1]);
            const auto response = connection.request ("system.list_commands", params);
            if (auto* commands = response["result"]["commands"].getArray())
            {
                for (const auto& entry : *commands)
                {
                    const auto name = entry["name"].toString();
                    printLine (name.paddedRight (' ', std::max (24, name.length() + 1)) + entry["summary"].toString());
                }
                return 0;
            }
            return finish (response);
        }
        if (command == "call")
        {
            if (arguments.size() < 2)
                throw RelayError (juce::String (usage));
            if (arguments.size() >= 3)
            {
                params = juce::JSON::parse (arguments[2]);
                if (! params.isObject())
                    throw RelayError ("The parameters must be a JSON object, e.g. \"{\\\"to\\\":\\\"9:1:0\\\"}\".");
            }
            return finish (connection.request (arguments[1], params));
        }
        if (command == "state")
        {
            if (arguments.size() > 1 && arguments[1] == "full")
                params.getDynamicObject()->setProperty ("detail", "full");
            return finish (connection.request ("project.get_state", params));
        }
        throw RelayError (juce::String (usage));
    }
    catch (const RelayError& error)
    {
        printError (error.text());
        return 1;
    }
}

bool inputIsConsole()
{
#if JUCE_WINDOWS
    return GetFileType (GetStdHandle (STD_INPUT_HANDLE)) == FILE_TYPE_CHAR;
#else
    return false;
#endif
}
} // namespace

int main (int argc, char* argv[])
{
#if JUCE_WINDOWS
    SetConsoleOutputCP (CP_UTF8);
    // The arguments as Unicode (argv is in the ANSI code page).
    juce::StringArray arguments;
    int count = 0;
    if (auto** wide = CommandLineToArgvW (GetCommandLineW(), &count))
    {
        for (int i = 1; i < count; ++i)
            arguments.add (juce::String (wide[i]));
        LocalFree (wide);
    }
    juce::ignoreUnused (argc, argv);
#else
    juce::StringArray arguments;
    for (int i = 1; i < argc; ++i)
        arguments.add (juce::String::fromUTF8 (argv[i]));
#endif
    if (arguments.isEmpty() || arguments == juce::StringArray { "mcp" })
    {
        if (arguments.isEmpty() && inputIsConsole())
        {
            // Started by hand in a terminal: say how to use it instead of waiting for MCP messages.
            printLine (usage);
            return 2;
        }
        return MCPServer().run();
    }
    return runCLI (arguments);
}
