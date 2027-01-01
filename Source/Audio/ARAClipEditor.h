// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The window of an ARA plug-in, showing the clips of one track it edits
// (ARAClipEditor.swift). What is changed there is taken over by the clip at
// once, as an undo step; what changes in the song is passed on to the plug-in.

#pragma once

#include "ARAClipHost.h"
#include "../Models/TempoMap.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>
#include <memory>
#include <optional>

namespace mydaw
{
class ProjectState;
struct ClipDocument;
struct ClipTempo;

class ARAClipEditor : private juce::Timer
{
public:
    static ARAClipEditor& instance();

    bool isOpen() const { return editor != nullptr; }
    /** Opens the clip, in the window that is already there for another one.
        Throws an ARAError. */
    void open (const juce::String& trackID, const juce::String& clipID, const ARAPlugin& plugin, ProjectState& project);
    /** The edits stay in the clips. */
    void close();
    /** The project goes now: nothing is taken over any more. */
    void projectStateGone();

    /** Set by the plug-in windows: gives a new window the keys, its place and
        the window it belongs to. */
    std::function<void (juce::DocumentWindow&, bool isFirst)> onWindowMade;
    juce::DocumentWindow* windowShown() const { return window.get(); }

private:
    ARAClipEditor() = default;
    class Window;

    /** A clip as the plug-in has it. */
    struct Shown
    {
        ara::Modification* modification = nullptr;
        juce::File recording;
        ara::Region* region = nullptr;
        std::optional<ara::Place> place;
        /** The plug-in's state without any edits. */
        std::optional<ClipARAEdit> blank;
        /** The edits it has now. */
        std::optional<ClipARAEdit> edit;
        /** The user's actions in the window when it was given those. */
        int actions = 0;
    };

    ProjectState* project = nullptr;
    ARADocument* document = nullptr;
    std::unique_ptr<juce::DocumentWindow> window;
    std::optional<juce::Point<int>> position;   // where the last one was
    ara::Editor* editor = nullptr;
    double editorRate = 0.0;
    juce::String trackID;
    ara::Track* track = nullptr;
    juce::String openedID;
    std::map<juce::String, Shown> shown;
    /** The last change taken over, and how many undo steps there were then. */
    struct Taken
    {
        juce::String clipID;
        int actions = 0, undoSteps = 0;
    } taken;
    /** Selected in the window once it is ready. */
    bool isSelectionDue = false;
    std::optional<TempoMap> song;
    bool isTicking = false;

    void timerCallback() override;
    /** The opened clip and the others of its track the plug-in has edited. */
    std::vector<juce::String> clipIDs() const;
    const ClipDocument* clip (const juce::String& id) const;
    juce::File recordingOf (const ClipDocument& clip) const;
    /** From the window to the clips. */
    void takeOverChanges();
    /** From the song to the window. */
    void update();
    void passSong();
    /** Takes the present track and its clips away. */
    void removeTrack();
    static ara::Place placeOf (const ClipDocument& clip, const ClipTempo& recordedTempo);

    // The plug-in's undo keys and transport buttons
    void undo (bool isRedo);
    void setPlaying (bool plays);
    void locate (double time);
};
} // namespace mydaw
