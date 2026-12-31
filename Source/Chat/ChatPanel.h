// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The chat's view (ChatPanelView.swift): header (model, text size, past
// conversations, layout, new, close), a banner while external control is off,
// the conversation, the input field (Enter sends, Shift+Enter makes a new
// line) and a footer with the MyDAW tools' state and the plan's usage. Shown
// over or beside the arranger (MainDAWView) or in its own window
// (ChatWindow); several panels may show the same ChatCenter.

#pragma once

#include "ChatCenter.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>

namespace mydaw
{
class ChatPanel : public juce::Component,
                  private juce::ChangeListener,
                  private juce::Timer
{
public:
    /** inWindow: in the floating window (no resize edge). */
    ChatPanel (ChatCenter& chat, bool inWindow);
    ~ChatPanel() override;

    /** The left edge was dragged (overlay and side panel): the host lays out again. */
    std::function<void()> onWidthChanged;
    /** The width chosen by dragging the left edge (remembered). */
    static int preferredWidth();

    void paint (juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;

    /** Gives the input field the keyboard. */
    void focusInput();

    class ItemView;

private:
    ChatCenter& chat;
    const bool inWindow;

    class Button;
    class ResizeEdge;
    class Input;
    class Content;
    class TextSizeKeys;

    std::unique_ptr<ResizeEdge> edge;
    std::unique_ptr<Button> smallerButton, largerButton, historyButton, layoutButton, newButton, closeButton, sendButton;
    juce::Label bannerText;
    juce::TextButton bannerButton;
    juce::Label missingTitle, missingText, missingCommand, missingNote;
    juce::TextButton checkAgainButton, openPowerShellButton;
    juce::Viewport viewport;
    std::unique_ptr<Content> content;
    std::unique_ptr<Input> input;
    std::unique_ptr<TextSizeKeys> textSizeKeys;
    juce::Rectangle<int> headerBounds, footerBounds, bannerBounds, inputBounds;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void refresh();
    void submitInput();
    void showHistoryMenu();
    void showLayoutMenu();
    bool showsBanner() const;
};

/** The chat's own window for ChatLayout::floating (ChatWindowController). */
class ChatWindow : public juce::DocumentWindow
{
public:
    explicit ChatWindow (ChatCenter& chat);
    ~ChatWindow() override;
    void closeButtonPressed() override;

private:
    ChatCenter& chat;
};
} // namespace mydaw
