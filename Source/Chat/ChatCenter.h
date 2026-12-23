// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The built-in chat (ChatCenter.swift; docs/AI_CHAT_PLAN): runs the user's
// Claude Code CLI and keeps the conversation. Billing goes to the user's own
// Claude plan through the CLI; MyDAW holds no key. Made by the application
// next to the control center; the views listen to it (a change message at
// each change).

#pragma once

#include "ChatHistory.h"
#include "ClaudeProcess.h"

#include <map>

namespace mydaw
{
class ProjectState;

/** How the chat is shown (header menu; remembered). */
enum class ChatLayout
{
    overlay,    // over the right side of the main window
    docked,     // a column at the right; the arranger and mixer get narrower
    floating    // its own window
};

class ChatCenter : public juce::ChangeBroadcaster
{
public:
    enum class Availability { unknown, ready, notInstalled };

    explicit ChatCenter (ProjectState& state);
    ~ChatCenter() override;

    /** The one made by the application, or nullptr. */
    static ChatCenter* instance();

    // What the views show ----------------------------------------------------------
    bool isVisible() const { return visible; }
    void setVisible (bool shouldBeVisible);
    void toggleVisible();
    ChatLayout layout() const { return currentLayout; }
    void setLayout (ChatLayout newLayout);
    static juce::String title (ChatLayout layout);

    const std::vector<ChatItem>& items() const { return conversation; }
    bool isResponding() const { return responding; }
    Availability availability() const { return installed; }
    juce::String model() const { return modelName; }
    /** "connected", "failed"… from the CLI's start message; empty before. */
    juce::String mydawToolsStatus() const { return toolsStatus; }
    /** The plan's usage window closest to its limit (0…1) and its name; negative fraction: unknown. */
    double usageFraction() const { return usage; }
    juce::String usageWindow() const { return usageName; }
    const std::vector<ChatConversationSummary>& history() const { return pastConversations; }
    juce::Uuid conversationID() const { return currentID; }

    /** The input field's text (shared by the panel and the floating window). */
    juce::String draft;

    /** The chat's text size (header A- / A+). */
    static constexpr double defaultFontSize = 12.0, minimumFontSize = 9.0, maximumFontSize = 24.0;
    double fontSize() const { return textSize; }
    void setFontSize (double size);
    /** A size designed at the default 12 pt, scaled to the chosen size. */
    float scaled (float designed) const { return (float) (textSize + designed - defaultFontSize); }

    // Settings ------------------------------------------------------------------------
    /** The chat runs MyDAW's tools without asking (other tools still ask). */
    static bool autoAllowsMyDAW();
    /** The chat also runs commands and edits files without asking. */
    static bool autoAllowsAll();
    /** The CLI reads these only at start: a running one is stopped and the next message resumes. */
    void setAutoAllowMyDAW (bool allow);
    void setAutoAllowAll (bool allow);

    // Actions -------------------------------------------------------------------------
    void recheckInstallation();
    void sendDraft();
    /** Stops the reply in progress (the send button's Stop). */
    void interrupt();
    /** Keeps the conversation in the history and starts with an empty one. */
    void newConversation();
    void refreshHistory();
    /** Shows a past conversation; the next message continues it. */
    void openConversation (const juce::Uuid& id);
    void deleteConversation (const juce::Uuid& id);
    void answer (const juce::String& requestID, bool allow, bool always = false);
    /** At MyDAW's quit. */
    void shutdown();

private:
    ProjectState& state;
    bool visible = false;
    ChatLayout currentLayout = ChatLayout::overlay;
    std::vector<ChatItem> conversation;
    bool responding = false;
    Availability installed = Availability::unknown;
    juce::String modelName, toolsStatus, usageName;
    double usage = -1.0;
    double textSize = defaultFontSize;
    std::vector<ChatConversationSummary> pastConversations;
    juce::Uuid currentID;
    juce::Time conversationCreated = juce::Time::getCurrentTime();

    std::unique_ptr<ClaudeProcess> process;
    juce::String sessionID;
    juce::File sessionDirectory;
    /** The folder this conversation's Claude session lives in (a session resumes only from there). */
    juce::String conversationDirectory;
    bool isStopping = false;
    bool pendingRestart = false;
    juce::StringArray streamedMessageIDs;
    juce::String currentMessageID;
    std::map<int, juce::Uuid> streamedBlocks;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);

    static juce::StringArray allowedTools();
    juce::File workingDirectory() const;
    bool startProcessIfNeeded();
    void stopProcess();
    void processDidExit (int status, const juce::String& stderrTail);
    juce::String writeMCPConfig() const;
    juce::String systemPrompt() const;
    void resetConversation();
    void saveConversation();
    ChatItem* find (const juce::Uuid& id);
    ChatItem* findTool (const juce::String& toolUseID);
    void sendAnswer (const ChatItem& request, bool allow, bool always);
    void append (ChatItem item);
    void changed() { sendChangeMessage(); }

    void handle (const juce::var& message);
    void handleStreamEvent (const juce::var& event);
    void handleAssistant (const juce::var& body);
    void handleToolResults (const juce::var& body);
    void handleControlRequest (const juce::var& message);
    static juce::String textOf (const juce::var& content);

    JUCE_DECLARE_NON_COPYABLE (ChatCenter)
};
} // namespace mydaw
