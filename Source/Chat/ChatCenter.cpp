// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ChatCenter.h"
#include "ClaudeLocator.h"
#include "../Control/ControlCenter.h"
#include "../Models/AppSettings.h"
#include "../Models/Localization.h"
#include "../Models/ProjectState.h"

namespace mydaw
{
namespace
{
ChatCenter* current = nullptr;

juce::var object (std::initializer_list<std::pair<const char*, juce::var>> entries)
{
    auto* o = new juce::DynamicObject();
    for (const auto& [key, value] : entries)
        o->setProperty (key, value);
    return juce::var (o);
}

juce::PropertiesFile& settings()
{
    return AppSettings::get().properties();
}

ChatLayout layoutFromText (const juce::String& text)
{
    if (text == "docked")
        return ChatLayout::docked;
    if (text == "floating")
        return ChatLayout::floating;
    return ChatLayout::overlay;
}

juce::String layoutText (ChatLayout layout)
{
    switch (layout)
    {
        case ChatLayout::docked:   return "docked";
        case ChatLayout::floating: return "floating";
        case ChatLayout::overlay:  break;
    }
    return "overlay";
}
} // namespace

ChatCenter::ChatCenter (ProjectState& s) : state (s)
{
    current = this;
    currentLayout = layoutFromText (settings().getValue (AppSettings::chatLayoutKey));
    textSize = juce::jlimit (minimumFontSize, maximumFontSize,
                             settings().getDoubleValue (AppSettings::chatFontSizeKey, defaultFontSize));
}

ChatCenter::~ChatCenter()
{
    *alive = false;
    shutdown();
    if (current == this)
        current = nullptr;
}

ChatCenter* ChatCenter::instance()
{
    return current;
}

// Showing --------------------------------------------------------------------------

void ChatCenter::setVisible (bool shouldBeVisible)
{
    if (visible == shouldBeVisible)
        return;
    visible = shouldBeVisible;
    if (visible && installed == Availability::unknown)
        recheckInstallation();
    changed();
}

void ChatCenter::toggleVisible()
{
    setVisible (! visible);
}

void ChatCenter::setLayout (ChatLayout newLayout)
{
    if (newLayout == currentLayout)
        return;
    currentLayout = newLayout;
    settings().setValue (AppSettings::chatLayoutKey, layoutText (newLayout));
    changed();
}

juce::String ChatCenter::title (ChatLayout layout)
{
    switch (layout)
    {
        case ChatLayout::docked:   return tr ("Side Panel");
        case ChatLayout::floating: return tr ("Floating Window");
        case ChatLayout::overlay:  break;
    }
    return tr ("Overlay");
}

void ChatCenter::setFontSize (double size)
{
    textSize = juce::jlimit (minimumFontSize, maximumFontSize, size);
    settings().setValue (AppSettings::chatFontSizeKey, textSize);
    changed();
}

void ChatCenter::recheckInstallation()
{
    installed = ClaudeLocator::executable() == juce::File() ? Availability::notInstalled : Availability::ready;
    changed();
}

// Settings -------------------------------------------------------------------------

bool ChatCenter::autoAllowsMyDAW()
{
    return AppSettings::get().properties().getBoolValue (AppSettings::chatAutoAllowMyDAWKey, false);
}

bool ChatCenter::autoAllowsAll()
{
    return AppSettings::get().properties().getBoolValue (AppSettings::chatAutoAllowAllKey, false);
}

void ChatCenter::setAutoAllowMyDAW (bool allow)
{
    if (allow == autoAllowsMyDAW())
        return;
    settings().setValue (AppSettings::chatAutoAllowMyDAWKey, allow);
    if (! responding && process != nullptr)
        stopProcess();
    pendingRestart = pendingRestart || responding;
}

void ChatCenter::setAutoAllowAll (bool allow)
{
    if (allow == autoAllowsAll())
        return;
    settings().setValue (AppSettings::chatAutoAllowAllKey, allow);
    if (! responding && process != nullptr)
        stopProcess();
    pendingRestart = pendingRestart || responding;
}

juce::StringArray ChatCenter::allowedTools()
{
    // Deny rules in the user's own Claude Code settings still win.
    juce::StringArray tools;
    if (autoAllowsMyDAW())
        tools.add ("mcp__mydaw");
    if (autoAllowsAll())
        tools.addArray ({ "Bash", "PowerShell", "Read", "Edit", "Write", "MultiEdit", "NotebookEdit",
                          "Glob", "Grep", "LS", "WebFetch", "WebSearch", "TodoWrite" });
    return tools;
}

// Sending --------------------------------------------------------------------------

void ChatCenter::append (ChatItem item)
{
    conversation.push_back (std::move (item));
}

void ChatCenter::sendDraft()
{
    const auto text = draft.trim();
    if (text.isEmpty() || responding)
        return;
    if (! startProcessIfNeeded())
    {
        changed();
        return;
    }
    draft.clear();
    append (ChatItem::make (ChatItem::Kind::user, text));
    responding = true;
    process->send (object ({ { "type", "user" }, { "message", object ({ { "role", "user" }, { "content", text } }) } }));
    changed();
}

void ChatCenter::interrupt()
{
    if (! responding || process == nullptr)
        return;
    process->send (object ({ { "type", "control_request" }, { "request_id", juce::Uuid().toDashedString() },
                             { "request", object ({ { "subtype", "interrupt" } }) } }));
    // Any question still open is answered no, or the turn would wait.
    for (auto& item : conversation)
        if (item.kind == ChatItem::Kind::permission && item.state == ChatItem::PermissionState::pending)
        {
            item.state = ChatItem::PermissionState::denied;
            ++item.revision;
            sendAnswer (item, false, false);
        }
    changed();
}

void ChatCenter::newConversation()
{
    saveConversation();
    stopProcess();
    resetConversation();
    changed();
}

void ChatCenter::resetConversation()
{
    sessionID.clear();
    conversationDirectory.clear();
    currentID = juce::Uuid();
    conversationCreated = juce::Time::getCurrentTime();
    conversation.clear();
}

// History --------------------------------------------------------------------------

void ChatCenter::refreshHistory()
{
    pastConversations = ChatHistory::list();
    changed();
}

void ChatCenter::openConversation (const juce::Uuid& id)
{
    if (id == currentID || responding)
        return;
    auto record = ChatHistory::load (id);
    if (! record)
        return;
    saveConversation();
    stopProcess();
    resetConversation();
    currentID = record->id;
    conversationCreated = record->created;
    sessionID = record->sessionID;
    conversationDirectory = record->directory;
    conversation = std::move (record->items);
    refreshHistory();
}

void ChatCenter::deleteConversation (const juce::Uuid& id)
{
    if (id == currentID)
    {
        if (responding)
            return;
        stopProcess();
        resetConversation();
    }
    ChatHistory::remove (id);
    refreshHistory();
}

void ChatCenter::saveConversation()
{
    // Nothing until the user has said something.
    const auto first = std::find_if (conversation.begin(), conversation.end(),
                                     [] (const ChatItem& item) { return item.kind == ChatItem::Kind::user; });
    if (first == conversation.end())
        return;
    auto line = first->text.upToFirstOccurrenceOf ("\n", false, false).trim();
    if (line.length() > 80)
        line = line.substring (0, 80) + juce::String::charToString ((juce::juce_wchar) 0x2026);
    ChatConversationRecord record;
    record.id = currentID;
    record.title = line;
    record.created = conversationCreated;
    record.updated = juce::Time::getCurrentTime();
    record.sessionID = sessionID;
    record.directory = conversationDirectory.isNotEmpty() ? conversationDirectory : workingDirectory().getFullPathName();
    record.items = conversation;
    ChatHistory::save (record);
}

void ChatCenter::shutdown()
{
    saveConversation();
    isStopping = true;
    if (process != nullptr)
        process->kill();
    process.reset();
}

// Permissions ----------------------------------------------------------------------

void ChatCenter::answer (const juce::String& requestID, bool allow, bool always)
{
    for (auto& item : conversation)
        if (item.kind == ChatItem::Kind::permission && item.requestID == requestID
            && item.state == ChatItem::PermissionState::pending)
        {
            item.state = allow ? (always ? ChatItem::PermissionState::allowedAlways : ChatItem::PermissionState::allowed)
                               : ChatItem::PermissionState::denied;
            ++item.revision;
            sendAnswer (item, allow, always);
            changed();
            return;
        }
}

void ChatCenter::sendAnswer (const ChatItem& request, bool allow, bool always)
{
    if (process == nullptr)
        return;
    juce::var response;
    if (allow)
    {
        response = object ({ { "behavior", "allow" }, { "updatedInput", request.input } });
        if (always && request.suggestions.isArray() && request.suggestions.size() > 0)
            response.getDynamicObject()->setProperty ("updatedPermissions", request.suggestions);
    }
    else
    {
        response = object ({ { "behavior", "deny" }, { "message", "The user declined this in MyDAW's chat." } });
    }
    process->send (object ({ { "type", "control_response" },
                             { "response", object ({ { "subtype", "success" }, { "request_id", request.requestID },
                                                     { "response", response } }) } }));
}

// The CLI process ------------------------------------------------------------------

juce::File ChatCenter::workingDirectory() const
{
    // The project's folder, else Documents\MyDAW.
    if (state.isProjectOpen())
        return state.projectFolder();
    auto documents = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("MyDAW");
    documents.createDirectory();
    return documents;
}

bool ChatCenter::startProcessIfNeeded()
{
    const auto directory = workingDirectory();
    if (process != nullptr && process->isRunning())
    {
        if (sessionDirectory == directory)
            return true;
        // Another project: Claude would work in the old folder.
        stopProcess();
        sessionID.clear();
        conversationDirectory.clear();
        append (ChatItem::make (ChatItem::Kind::notice, tr ("The project changed, so a new conversation starts.")));
    }
    if (sessionID.isNotEmpty() && conversationDirectory.isNotEmpty() && juce::File (conversationDirectory) != directory)
    {
        // A past conversation from another project: Claude cannot pick it up here.
        sessionID.clear();
        append (ChatItem::make (ChatItem::Kind::notice, tr ("This conversation was in another project, so Claude starts afresh from here.")));
    }
    const auto executable = ClaudeLocator::executable();
    if (executable == juce::File())
    {
        installed = Availability::notInstalled;
        return false;
    }
    installed = Availability::ready;

    ClaudeProcess::Options options;
    options.executable = executable;
    options.workingDirectory = directory;
    options.mcpConfigPath = writeMCPConfig();
    options.appendSystemPrompt = systemPrompt();
    options.resumeSessionID = sessionID;
    options.allowedTools = allowedTools();
    auto newProcess = std::make_unique<ClaudeProcess> (options);
    auto* raw = newProcess.get();
    newProcess->onMessages = [this, raw] (const std::vector<juce::var>& messages)
    {
        if (process.get() != raw)
            return;
        for (const auto& message : messages)
            handle (message);
        changed();
    };
    newProcess->onExit = [this, raw] (int status, const juce::String& tail)
    {
        if (process.get() != raw)
            return;
        processDidExit (status, tail);
    };
    juce::String error;
    if (! newProcess->start (error))
    {
        append (ChatItem::make (ChatItem::Kind::notice, trFormat ("Could not start Claude Code: %@", { error }), true));
        return false;
    }
    process = std::move (newProcess);
    sessionDirectory = directory;
    conversationDirectory = directory.getFullPathName();
    isStopping = false;
    // Makes this app the one that answers permission prompts.
    process->send (object ({ { "type", "control_request" }, { "request_id", "init-" + juce::Uuid().toDashedString() },
                             { "request", object ({ { "subtype", "initialize" } }) } }));
    return true;
}

void ChatCenter::stopProcess()
{
    isStopping = true;
    if (process != nullptr)
        process->stop();
    process.reset();
    responding = false;
}

void ChatCenter::processDidExit (int status, const juce::String& stderrTail)
{
    process.reset();
    const bool wasResponding = responding;
    responding = false;
    if (! isStopping && (wasResponding || status != 0))
    {
        auto text = trFormat ("Claude Code stopped (status %lld).", { juce::String (status) });
        const auto detail = stderrTail.trim();
        if (detail.isNotEmpty())
            text << "\n" << (detail.length() > 600 ? detail.getLastCharacters (600) : detail);
        append (ChatItem::make (ChatItem::Kind::notice, text, true));
    }
    if (! isStopping)
        saveConversation();
    changed();
}

juce::String ChatCenter::writeMCPConfig() const
{
    // --mcp-config: this MyDAW's relay, so the chat reaches this MyDAW.
    const auto config = object ({ { "mcpServers", object ({ { "mydaw", object ({
        { "type", "stdio" },
        { "command", control::ControlCenter::relayFile().getFullPathName() },
        { "args", juce::Array<juce::var>() } }) } }) } });
    const auto file = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                          .getChildFile ("MyDAW").getChildFile ("chat-mcp.json");
    file.getParentDirectory().createDirectory();
    if (! file.replaceWithText (juce::JSON::toString (config, false)))
        return {};
    return file.getFullPathName();
}

juce::String ChatCenter::systemPrompt() const
{
    juce::String text = "You are running inside the chat panel built into MyDAW, a digital audio workstation on this Windows PC. "
                        "The user talks to you while working in MyDAW. Operate MyDAW through the \"mydaw\" MCP tools; "
                        "call mydaw_describe once before the first MyDAW command. Keep replies short: the panel is narrow.";
    if (state.isProjectOpen())
        text << " The open project is \"" << state.openProjectName() << "\" (" << state.projectFile().getFullPathName()
             << "); the working directory is its folder.";
    else
        text << " No project is open in MyDAW.";
    return text;
}

// Messages from the CLI ------------------------------------------------------------

ChatItem* ChatCenter::find (const juce::Uuid& id)
{
    for (auto& item : conversation)
        if (item.id == id)
            return &item;
    return nullptr;
}

ChatItem* ChatCenter::findTool (const juce::String& toolUseID)
{
    for (auto& item : conversation)
        if (item.kind == ChatItem::Kind::tool && item.toolUseID == toolUseID)
            return &item;
    return nullptr;
}

void ChatCenter::handle (const juce::var& message)
{
    const auto type = message["type"].toString();
    if (type == "system")
    {
        if (message["subtype"].toString() == "init")
        {
            if (message["session_id"].isString())
                sessionID = message["session_id"].toString();
            modelName = message["model"].toString();
            if (auto* servers = message["mcp_servers"].getArray())
                for (const auto& server : *servers)
                    if (server["name"].toString() == "mydaw")
                        toolsStatus = server["status"].toString();
        }
    }
    else if (type == "stream_event")
        handleStreamEvent (message["event"]);
    else if (type == "assistant")
        handleAssistant (message["message"]);
    else if (type == "user")
        handleToolResults (message["message"]);
    else if (type == "control_request")
        handleControlRequest (message);
    else if (type == "result")
    {
        responding = false;
        if (pendingRestart)
        {
            pendingRestart = false;
            // After this message's batch: the settings changed while Claude replied.
            juce::Timer::callAfterDelay (1, [this, token = std::weak_ptr<bool> (alive)]
            {
                if (token.lock() != nullptr && ! responding)
                    stopProcess();
            });
        }
        currentMessageID.clear();
        streamedBlocks.clear();
        if (message["session_id"].isString())
            sessionID = message["session_id"].toString();
        if ((bool) message["is_error"])
        {
            juce::String text;
            if (message["result"].isString())
                text = message["result"].toString();
            else if (auto* errors = message["errors"].getArray())
            {
                juce::StringArray lines;
                for (const auto& e : *errors)
                    lines.add (e.toString());
                text = lines.joinIntoString ("\n");
            }
            if (text.isEmpty())
                text = tr ("Claude Code reported an error.");
            append (ChatItem::make (ChatItem::Kind::notice, text, true));
        }
        saveConversation();
    }
    else if (type == "rate_limit_event")
    {
        const auto info = message["rate_limit_info"];
        if (info.isObject() && (info["utilization"].isDouble() || info["utilization"].isInt() || info["utilization"].isInt64()))
        {
            usage = (double) info["utilization"];
            usageName = info["rateLimitType"].toString().replace ("_", "-");
        }
    }
}

void ChatCenter::handleStreamEvent (const juce::var& event)
{
    const auto type = event["type"].toString();
    if (type == "message_start")
    {
        currentMessageID = event["message"]["id"].toString();
        if (currentMessageID.isNotEmpty())
            streamedMessageIDs.addIfNotAlreadyThere (currentMessageID);
        streamedBlocks.clear();
    }
    else if (type == "content_block_start")
    {
        const int index = event["index"];
        const auto block = event["content_block"];
        const auto blockType = block["type"].toString();
        if (blockType == "text" || blockType == "thinking")
        {
            auto item = ChatItem::make (blockType == "text" ? ChatItem::Kind::assistant : ChatItem::Kind::thinking,
                                        block[blockType == "text" ? "text" : "thinking"].toString());
            streamedBlocks[index] = item.id;
            append (std::move (item));
        }
    }
    else if (type == "content_block_delta")
    {
        const int index = event["index"];
        const auto delta = event["delta"];
        const auto found = streamedBlocks.find (index);
        if (found == streamedBlocks.end())
            return;
        if (auto* item = find (found->second))
        {
            const auto deltaType = delta["type"].toString();
            if (item->kind == ChatItem::Kind::assistant && deltaType == "text_delta")
                item->text << delta["text"].toString();
            else if (item->kind == ChatItem::Kind::thinking && deltaType == "thinking_delta")
                item->text << delta["thinking"].toString();
            else
                return;
            ++item->revision;
        }
    }
}

void ChatCenter::handleAssistant (const juce::var& body)
{
    const bool wasStreamed = body["id"].isString() && streamedMessageIDs.contains (body["id"].toString());
    if (auto* blocks = body["content"].getArray())
        for (const auto& block : *blocks)
        {
            const auto type = block["type"].toString();
            if (type == "text" && ! wasStreamed)
                append (ChatItem::make (ChatItem::Kind::assistant, block["text"].toString()));
            else if (type == "tool_use")
            {
                const auto id = block["id"].toString();
                if (id.isEmpty() || findTool (id) != nullptr)
                    continue;
                auto item = ChatItem::make (ChatItem::Kind::tool);
                item.toolUseID = id;
                item.name = block["name"].isString() ? block["name"].toString() : juce::String ("tool");
                item.input = block["input"].isObject() ? block["input"] : juce::var (new juce::DynamicObject());
                append (std::move (item));
            }
        }
    // Thinking blocks that stayed empty (only a signature is sent) are noise.
    conversation.erase (std::remove_if (conversation.begin(), conversation.end(),
                                        [] (const ChatItem& item) { return item.kind == ChatItem::Kind::thinking && item.text.isEmpty(); }),
                        conversation.end());
}

void ChatCenter::handleToolResults (const juce::var& body)
{
    if (auto* content = body["content"].getArray())
        for (const auto& block : *content)
        {
            if (block["type"].toString() != "tool_result")
                continue;
            if (auto* item = findTool (block["tool_use_id"].toString()))
            {
                item->result = textOf (block["content"]);
                item->isError = (bool) block["is_error"];
                ++item->revision;
            }
        }
}

void ChatCenter::handleControlRequest (const juce::var& message)
{
    const auto requestID = message["request_id"].toString();
    const auto request = message["request"];
    if (requestID.isEmpty() || ! request.isObject())
        return;
    if (request["subtype"].toString() != "can_use_tool")
    {
        // Nothing else is asked of this host; answer so the CLI goes on.
        if (process != nullptr)
            process->send (object ({ { "type", "control_response" },
                                     { "response", object ({ { "subtype", "error" }, { "request_id", requestID },
                                                             { "error", "Not supported by MyDAW" } }) } }));
        return;
    }
    auto item = ChatItem::make (ChatItem::Kind::permission);
    item.requestID = requestID;
    item.toolName = request["display_name"].isString() ? request["display_name"].toString()
                  : request["tool_name"].isString() ? request["tool_name"].toString() : juce::String ("tool");
    item.description = request["description"].toString();
    item.input = request["input"].isObject() ? request["input"] : juce::var (new juce::DynamicObject());
    item.suggestions = request["permission_suggestions"].isArray() ? request["permission_suggestions"] : juce::var (juce::Array<juce::var>());
    append (std::move (item));
}

juce::String ChatCenter::textOf (const juce::var& content)
{
    if (content.isString())
        return content.toString();
    juce::StringArray parts;
    if (auto* blocks = content.getArray())
        for (const auto& block : *blocks)
        {
            if (block["type"].toString() == "text")
                parts.add (block["text"].toString());
            else if (block["type"].toString() == "image")
                parts.add ("[image]");
        }
    return parts.joinIntoString ("\n");
}
} // namespace mydaw
