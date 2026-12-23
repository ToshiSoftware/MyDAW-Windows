// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// One entry of the conversation as shown in the chat (ChatItem in
// ChatCenter.swift): what the user wrote, Claude's text and thinking, a tool
// call with its result, a permission question, or a notice from MyDAW.

#pragma once

#include <juce_core/juce_core.h>

#include <optional>

namespace mydaw
{
struct ChatItem
{
    enum class Kind { user, assistant, thinking, tool, permission, notice };
    enum class PermissionState { pending, allowed, allowedAlways, denied };

    Kind kind = Kind::notice;
    juce::Uuid id;
    /** user, assistant, thinking, notice: the text. */
    juce::String text;
    /** notice: shown in red; tool: the call failed. */
    bool isError = false;

    // tool
    juce::String toolUseID, name;
    juce::var input;                    // an object
    std::optional<juce::String> result; // nullopt while it runs

    // permission
    juce::String requestID, toolName, description;
    juce::var suggestions;              // an array
    PermissionState state = PermissionState::pending;

    /** Bumped at each change, so views redraw only what changed. */
    int revision = 0;

    static ChatItem make (Kind kind, const juce::String& text = {}, bool isError = false)
    {
        ChatItem item;
        item.kind = kind;
        item.text = text;
        item.isError = isError;
        return item;
    }
};

/** "MyDAW: transport_play" for mcp__mydaw__transport_play, and the input in brief (ToolDisplay). */
namespace ToolDisplay
{
    struct Name
    {
        juce::String title;
        bool isMyDAW = false;
    };
    Name name (const juce::String& raw);
    juce::String summary (const juce::var& input);
    juce::String pretty (const juce::var& input);
}
} // namespace mydaw
