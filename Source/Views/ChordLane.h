// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The chord track's row under the ruler (ChordTrackView.swift, V5.0): the
// "CHORD" header and the lane. Fixed height, outside the tracks' vertical
// scroll, scrolled and zoomed with the timeline.
//
// Lane: click selects (Shift / Ctrl toggles; clip selection is dropped),
// dragging moves a chord, its edges change the length (within the free space
// around it, on the meter's beat while snapping). Double-click on empty space
// adds a chord (named in a field; nothing typed, nothing added), on a chord
// edits its name: Enter / Tab confirm, Esc cancels. Right-click: Edit Chord
// Name, Delete Chord, Add Chord, Delete Chord Track. A click anywhere else
// drops the chord selection (so Delete acts on clips again).

#pragma once

#include "../Models/ProjectState.h"

namespace mydaw
{
class ArrangerView;

class ChordLane : public juce::Component,
                  public juce::SettableTooltipClient,
                  private juce::TextEditor::Listener
{
public:
    explicit ChordLane (ArrangerView& owner);
    ~ChordLane() override;

    static const juce::Colour boxColour;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    /** After a project change: the name field follows its chord. */
    void projectChanged();

    float lastPlayheadX = -100.0f;
    double lastScroll = -1.0, lastPixelsPerSecond = -1.0;

private:
    ArrangerView& owner;
    ProjectState& projectState;

    enum class DragMode { move, resizeStart, resizeEnd };
    struct Drag
    {
        DragMode mode = DragMode::move;
        ChordEvent original;
        float startX = 0.0f;
        bool changed = false;
    };
    std::optional<Drag> drag;

    std::unique_ptr<juce::TextEditor> nameField;
    std::optional<ChordEvent> pendingChord;   // not added yet: added when its name is entered
    juce::String editingID;                   // the chord whose name is being typed

    juce::Rectangle<float> laneArea() const;
    float xOfBeat (double beat) const;
    double beatAtX (float x) const;
    juce::Rectangle<float> rectOf (const ChordEvent& chord) const;
    const ChordEvent* chordAt (juce::Point<float> p) const;
    DragMode dragModeFor (const ChordEvent& chord, juce::Point<float> p) const;

    void showMenu (juce::Point<float> p);
    void startNewChord (double beat);
    void startEditing (const juce::String& id);
    void showField (const ChordEvent& chord);
    juce::Rectangle<int> fieldBounds (const ChordEvent& chord) const;
    void commitName();
    void cancelName();
    void removeField();

    // Any click elsewhere in the window.
    void globalMouseDown (const juce::MouseEvent&);
    struct GlobalListener : juce::MouseListener
    {
        explicit GlobalListener (ChordLane& l) : lane (l) {}
        void mouseDown (const juce::MouseEvent& e) override { lane.globalMouseDown (e); }
        ChordLane& lane;
    } globalListener { *this };

    void textEditorReturnKeyPressed (juce::TextEditor&) override { commitName(); }
    void textEditorEscapeKeyPressed (juce::TextEditor&) override { cancelName(); }
    void textEditorFocusLost (juce::TextEditor&) override;

    JUCE_DECLARE_NON_COPYABLE (ChordLane)
};
} // namespace mydaw
