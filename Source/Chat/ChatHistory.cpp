// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ChatHistory.h"

#include <algorithm>

namespace mydaw
{
// ToolDisplay ---------------------------------------------------------------------

namespace ToolDisplay
{
Name name (const juce::String& raw)
{
    if (raw.startsWith ("mcp__mydaw__"))
        return { raw.substring (12), true };
    if (raw.startsWith ("mcp__"))
    {
        juce::StringArray parts;
        parts.addTokens (raw, "_", {});
        parts.removeEmptyStrings();
        parts.remove (0);
        return { parts.joinIntoString ("_"), false };
    }
    return { raw, false };
}

juce::String summary (const juce::var& input)
{
    if (auto* object = input.getDynamicObject())
    {
        if (object->getProperty ("command").isString())
            return object->getProperty ("command").toString();
        if (object->getProperty ("file_path").isString())
            return object->getProperty ("file_path").toString();
        if (object->getProperties().isEmpty())
            return {};
    }
    else
        return {};
    const auto text = juce::JSON::toString (input, true);
    return text.length() > 120 ? text.substring (0, 120) + juce::String::charToString ((juce::juce_wchar) 0x2026) : text;
}

juce::String pretty (const juce::var& input)
{
    return input.isVoid() ? juce::String() : juce::JSON::toString (input, false);
}
} // namespace ToolDisplay

// ChatHistory ---------------------------------------------------------------------

namespace ChatHistory
{
namespace
{
juce::File fileFor (const juce::Uuid& id)
{
    return folder().getChildFile (id.toDashedString().toUpperCase() + ".json");
}

juce::var obj (std::initializer_list<std::pair<const char*, juce::var>> entries)
{
    auto* object = new juce::DynamicObject();
    for (const auto& [key, value] : entries)
        object->setProperty (key, value);
    return juce::var (object);
}

std::optional<juce::var> encode (const ChatItem& item)
{
    using Kind = ChatItem::Kind;
    switch (item.kind)
    {
        case Kind::user:      return obj ({ { "type", "user" }, { "text", item.text } });
        case Kind::assistant: return obj ({ { "type", "assistant" }, { "text", item.text } });
        case Kind::thinking:  return obj ({ { "type", "thinking" }, { "text", item.text } });
        case Kind::tool:
            return obj ({ { "type", "tool" }, { "id", item.toolUseID }, { "name", item.name }, { "input", item.input },
                          { "result", item.result ? juce::var (*item.result) : juce::var() }, { "isError", item.isError } });
        case Kind::permission:
        {
            const char* state = "denied";
            if (item.state == ChatItem::PermissionState::allowed)
                state = "allowed";
            else if (item.state == ChatItem::PermissionState::allowedAlways)
                state = "allowedAlways";
            return obj ({ { "type", "permission" }, { "tool", item.toolName }, { "description", item.description },
                          { "input", item.input }, { "state", state } });
        }
        case Kind::notice:    return obj ({ { "type", "notice" }, { "text", item.text }, { "isError", item.isError } });
    }
    return std::nullopt;
}

std::optional<ChatItem> decode (const juce::var& object)
{
    const auto type = object["type"].toString();
    const auto text = object["text"].toString();
    using Kind = ChatItem::Kind;
    if (type == "user")      return ChatItem::make (Kind::user, text);
    if (type == "assistant") return ChatItem::make (Kind::assistant, text);
    if (type == "thinking")  return ChatItem::make (Kind::thinking, text);
    if (type == "notice")    return ChatItem::make (Kind::notice, text, (bool) object["isError"]);
    if (type == "tool")
    {
        auto item = ChatItem::make (Kind::tool);
        item.toolUseID = object["id"].isString() ? object["id"].toString() : juce::Uuid().toDashedString();
        item.name = object["name"].isString() ? object["name"].toString() : juce::String ("tool");
        item.input = object["input"].isObject() ? object["input"] : juce::var (new juce::DynamicObject());
        // An unfinished call shows as failed, not as still running.
        const auto result = object["result"];
        item.result = result.isString() ? result.toString() : juce::String();
        item.isError = object.hasProperty ("isError") ? (bool) object["isError"] : ! result.isString();
        return item;
    }
    if (type == "permission")
    {
        auto item = ChatItem::make (Kind::permission);
        item.toolName = object["tool"].isString() ? object["tool"].toString() : juce::String ("tool");
        item.description = object["description"].toString();
        item.input = object["input"].isObject() ? object["input"] : juce::var (new juce::DynamicObject());
        const auto state = object["state"].toString();
        item.state = state == "allowed" ? ChatItem::PermissionState::allowed
                   : state == "allowedAlways" ? ChatItem::PermissionState::allowedAlways
                                              : ChatItem::PermissionState::denied;
        return item;
    }
    return std::nullopt;
}

juce::Time timeOf (const juce::var& seconds)
{
    return juce::Time ((juce::int64) ((double) seconds * 1000.0));
}

std::optional<ChatConversationRecord> recordFrom (const juce::var& object, bool withItems)
{
    const auto idText = object["id"].toString();
    if (idText.length() != 36)
        return std::nullopt;
    ChatConversationRecord record;
    record.id = juce::Uuid (idText);
    if (record.id.isNull())
        return std::nullopt;
    record.title = object["title"].toString();
    record.created = timeOf (object["created"]);
    record.updated = timeOf (object["updated"]);
    record.sessionID = object["sessionID"].isString() ? object["sessionID"].toString() : juce::String();
    record.directory = object["directory"].toString();
    if (withItems)
        if (auto* items = object["items"].getArray())
            for (const auto& entry : *items)
                if (auto item = decode (entry))
                    record.items.push_back (std::move (*item));
    return record;
}
} // namespace

juce::File folder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("MyDAW").getChildFile ("ChatHistory");
}

void save (const ChatConversationRecord& record)
{
    juce::Array<juce::var> items;
    for (const auto& item : record.items)
        if (auto encoded = encode (item))
            items.add (*encoded);
    const auto object = obj ({
        { "version", 1 },
        { "id", record.id.toDashedString().toUpperCase() },
        { "title", record.title },
        { "created", (double) record.created.toMilliseconds() / 1000.0 },
        { "updated", (double) record.updated.toMilliseconds() / 1000.0 },
        { "sessionID", record.sessionID.isNotEmpty() ? juce::var (record.sessionID) : juce::var() },
        { "directory", record.directory },
        { "items", items } });
    folder().createDirectory();
    fileFor (record.id).replaceWithText (juce::JSON::toString (object, true), false, false, "\n");
}

std::optional<ChatConversationRecord> load (const juce::Uuid& id)
{
    const auto file = fileFor (id);
    if (! file.existsAsFile())
        return std::nullopt;
    return recordFrom (juce::JSON::parse (file), true);
}

void remove (const juce::Uuid& id)
{
    fileFor (id).deleteFile();
}

std::vector<ChatConversationSummary> list()
{
    std::vector<ChatConversationSummary> summaries;
    for (const auto& file : folder().findChildFiles (juce::File::findFiles, false, "*.json"))
        if (auto record = recordFrom (juce::JSON::parse (file), false))
            summaries.push_back ({ record->id, record->title, record->updated, record->directory });
    std::sort (summaries.begin(), summaries.end(), [] (const auto& a, const auto& b) { return a.updated > b.updated; });
    if ((int) summaries.size() > limit)
    {
        for (size_t i = (size_t) limit; i < summaries.size(); ++i)
            remove (summaries[i].id);
        summaries.resize ((size_t) limit);
    }
    return summaries;
}
} // namespace ChatHistory
} // namespace mydaw
