// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The MIDI monitor (MIDIMonitor.swift): a window listing every message that
// comes in from the MIDI inputs, whatever track is armed. Opened from the
// status bar's MIDI item or the Window menu. It only looks at what comes in;
// closing the window stops it.

#pragma once

#include "../Audio/MIDIMonitorFeed.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
/** One line of the monitor. */
struct MIDIMonitorLine
{
    enum class Group { notes, controls, system, clock };
    static constexpr int columnCount = 6;

    Group group = Group::notes;
    /** Time, device, channel, message, value, data. */
    std::array<juce::String, columnCount> columns;

    MIDIMonitorLine (const MIDIMonitorMessage& message, const juce::String& time);
    juce::String text() const;
};

class MIDIMonitorHost : private juce::Timer
{
public:
    MIDIMonitorHost (MIDIMonitorFeed& feed, juce::ApplicationCommandManager& commands, juce::Component& mainView);
    ~MIDIMonitorHost() override;

    bool isVisible() const;
    void toggle();
    void show();
    void hide();

    class Content;

private:
    class Window;

    MIDIMonitorFeed& feed;
    juce::ApplicationCommandManager& commands;
    juce::Component& mainView;
    std::unique_ptr<Window> window;

    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE (MIDIMonitorHost)
};

/** What to show and Pause / Clear / Copy on top, the list under them, the
    newest message last. */
class MIDIMonitorHost::Content : public juce::Component, private juce::TableListBoxModel
{
public:
    explicit Content (MIDIMonitorFeed& feed);
    ~Content() override;

    bool isPaused() const { return pauseButton.getToggleState(); }
    bool shows (MIDIMonitorLine::Group group) const { return boxes[(size_t) group].getToggleState(); }
    void append (std::vector<MIDIMonitorLine> newLines);

    /** The lines of the groups shown. */
    const std::vector<MIDIMonitorLine>& shownLines() const { return shown; }
    void clear();
    void copyLines();

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    /** Lines kept. */
    static constexpr size_t capacity = 2000;

    struct Table : juce::TableListBox
    {
        std::function<void()> onCopy;
        bool keyPressed (const juce::KeyPress& key) override;
    };

    MIDIMonitorFeed& feed;
    std::array<juce::ToggleButton, 4> boxes;
    juce::TextButton pauseButton, clearButton, copyButton;
    Table table;
    std::vector<MIDIMonitorLine> lines, shown;

    void reload (bool keepsSelection);
    int getNumRows() override { return (int) shown.size(); }
    void paintRowBackground (juce::Graphics& g, int row, int width, int height, bool isSelected) override;
    void paintCell (juce::Graphics& g, int row, int column, int width, int height, bool isSelected) override;

    JUCE_DECLARE_NON_COPYABLE (Content)
};
} // namespace mydaw
