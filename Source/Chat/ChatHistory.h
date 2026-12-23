// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Past conversations, kept so they can be read again and continued
// (ChatHistory.swift; docs/AI_CHAT_PLAN §5.6). One JSON file per conversation
// in %APPDATA%\MyDAW\ChatHistory, in the Mac version's format.

#pragma once

#include "ChatItem.h"

#include <vector>

namespace mydaw
{
struct ChatConversationSummary
{
    juce::Uuid id;
    juce::String title;
    juce::Time updated;
    /** The folder Claude worked in (the project's folder). */
    juce::String directory;
};

struct ChatConversationRecord
{
    juce::Uuid id;
    juce::String title;
    juce::Time created, updated;
    juce::String sessionID;   // empty: none
    juce::String directory;
    std::vector<ChatItem> items;
};

namespace ChatHistory
{
    /** The oldest are removed past this many. */
    constexpr int limit = 200;

    juce::File folder();
    void save (const ChatConversationRecord& record);
    std::optional<ChatConversationRecord> load (const juce::Uuid& id);
    void remove (const juce::Uuid& id);
    /** Newest first; trims the folder to limit. */
    std::vector<ChatConversationSummary> list();
}
} // namespace mydaw
