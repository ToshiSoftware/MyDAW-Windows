// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The arranger (ArrangerView.swift, WaveformLaneView.swift,
// WaveformCanvas.swift): the "TRACKS" title and the ruler on top, the track
// and folder headers on the left, the lanes with their clips and waveforms,
// the playhead, and the timeline scroll bar at the bottom.
//
// Ruler: click or drag moves the playhead (with the grid snap); the punch
// handles and the song start / end flags can be dragged; right-click places or
// removes the flags; the wheel zooms. While playing, the view follows the
// playhead when auto-scroll is on. The take being recorded is drawn as it grows.
//
// Headers: dragging one reorders the rows (a folder takes its tracks along,
// a track can go into or out of a folder); right-click opens the header menu.
//
// Lanes: clicking selects clips (Shift / Ctrl toggles), dragging moves the
// selection (also to other tracks; Alt leaves copies), the edges trim, the
// top handle sets the gain, the dots set the fades and the diamonds their
// curves (double-click: Auto). Dragging across empty space selects with a
// rubber band (Shift adds); Ctrl-drag selects a time range. Right-click opens
// the clip or range menu. A WAV file dropped on a lane is imported.
//
// Chord track (V5.0): its row (ChordLane) sits under the ruler, outside the
// vertical scroll; the "+" menu adds it (one per project).
//
// Takes of an audio track (V5.2) lie under it, with headers of their own
// (TakeHeader). The upper half of a take's lane edits clips; dragging across
// the lower half selects a time range in that take, to copy to the track.
//
// Volume automation: a track's [A] line lies over its lane; the master's has a
// lane of its own under the tracks while the master's [A] is on.
//
// MIDI clips (instrument tracks) are drawn as their notes. A click selects
// (Shift adds), dragging moves the selection on the beat grid (Alt copies; up
// or down to other instrument tracks), the 6 px edges trim, right-click has
// the MIDI clip menu. Shift while dragging clips keeps their time (audio and MIDI). A MIDI file dropped on a lane is imported. The "+" and
// header menus add instrument tracks, one per scanned instrument.

#pragma once

#include "../Audio/AudioEngine.h"
#include "../Models/ProjectState.h"
#include "ChordLane.h"
#include "TempoLane.h"
#include "FolderHeader.h"
#include "Theme.h"
#include "TrackHeader.h"

namespace mydaw
{
class ArrangerView : public juce::Component,
                     private juce::ChangeListener,
                     private AudioEngine::Listener,
                     private juce::ScrollBar::Listener,
                     private juce::Timer
{
public:
    static constexpr int headerWidth = 310;          // ArrangerLayout.headerWidth
    static constexpr int folderIndent = 18;          // ArrangerLayout.folderIndent
    static constexpr int headerColumnWidth = headerWidth + folderIndent;
    static constexpr int rulerHeight = 32;
    static constexpr int scrollBarHeight = 20;

    explicit ArrangerView (ProjectState& state);
    ~ArrangerView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    // Geometry shared by the ruler and the lanes.
    double pixelsPerSecond() const;
    double scrollX() const;                 // timeline pixels left of the view
    double timelineWidth() const;           // the whole timeline, in pixels
    double visibleWidth() const;            // the lanes' width
    /** Where the playhead is drawn: the time of the last timer tick, so that
        painting matches the strips the tick marked for repainting. */
    double playheadTime() const { return drawnPlayheadTime; }
    juce::Colour playheadColour() const;

    ProjectState& state() { return projectState; }

    /** "Show in Mixer" from a track or folder header (the row's ID). */
    std::function<void (const juce::String&)> onShowInMixer;

private:
    class Ruler;
    class Lanes;
    class HeaderColumn;
    class DropOverlay;
    class MasterLane;

    struct RowLayout
    {
        ProjectState::Row row;
        int top = 0, height = 0;   // content coordinates (0 = the first row's top)
    };

    /** Where a header dragged in the track list would land (RowDropTarget). */
    struct DropTarget
    {
        juce::String beforeRowID;      // empty: the end of the list
        juce::String folderID;         // a dragged track goes into it; empty: out of any folder
        double lineY = 0.0;            // content coordinates
        bool isIndented = false;
        bool intoClosedFolder = false;
    };

    ProjectState& projectState;
    std::unique_ptr<Ruler> ruler;
    std::unique_ptr<Lanes> lanes;
    std::unique_ptr<HeaderColumn> headerColumn;
    std::unique_ptr<DropOverlay> dropOverlay;
    std::unique_ptr<MasterLane> masterLane;
    bool masterLaneShown = false;
    std::unique_ptr<ChordLane> chordLane;
    bool chordLaneShown = false;
    std::unique_ptr<TempoLane> tempoLane;
    bool tempoLaneShown = false;
    bool masterLaneCollapsed = false;   // folded to a track's smallest height; an app setting
    void setMasterLaneCollapsed (bool shouldCollapse);
    std::vector<std::unique_ptr<juce::Component>> headers;   // TrackHeader or FolderHeader, one per row
    Theme::FlatButton addButton;
    juce::ScrollBar verticalBar { true }, horizontalBar { false };
    double scrollY = 0.0;
    double drawnPlayheadTime = 0.0;    // see playheadTime()
    double playheadExtentTime = 0.0;   // while running: how far the timeline reaches for the playhead
    double parkedPlayheadTime = 0.0;   // stopped past the song's end: the playhead
    int tick = 0;

    std::vector<RowLayout> rows;
    int contentHeight = 0;

    // Header drag (reordering).
    juce::String reorderRowID;
    double reorderTranslation = 0.0, reorderPointerY = 0.0;

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void transportStateChanged() override;
    void metersChanged() override { updateMeters(); }
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
    void timerCallback() override;

    void rebuildRows();
    void layoutRows();
    void updateScrollBars();
    void setScrollY (double y);
    /** Sets the track height scale keeping one point of the tracks where it is on screen:
        the one anchorY below the top of the visible tracks, or the current track's middle. */
    void zoomTrackHeight (double scale, std::optional<double> anchorY);
    void followPlayhead();
    void updateMeters();

    std::set<juce::String> reorderMovingIDs() const;
    /** How far a row is drawn from its place (the rows of a header being dragged follow the pointer). */
    int reorderOffset (const juce::String& rowID) const;
    std::optional<DropTarget> reorderDropTarget() const;
    void reorderDrag (const ProjectState::Row& row, const juce::MouseEvent& e);
    void reorderEnd (const ProjectState::Row& row);
    void showHeaderMenu (const ProjectState::Row& row);
    void addInstrumentSubmenu (juce::PopupMenu& menu, const juce::String& aboveRowID);
    void showAddMenu();

    friend class Ruler;
    friend class Lanes;
    friend class HeaderColumn;
    friend class DropOverlay;
    friend class MasterLane;

    JUCE_DECLARE_NON_COPYABLE (ArrangerView)
};
} // namespace mydaw
