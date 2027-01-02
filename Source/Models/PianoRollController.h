// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The piano roll's state and its note edits (PianoRollController.swift). It
// edits one MIDI clip, found by ID each time (an undo replaces the clips).
// Positions given to and taken from it are timeline ticks; notes keep content
// ticks. Every edit is one undo step of the project (beginEdit / endEdit).

#pragma once

#include "DrumMap.h"
#include "NoteEditing.h"

#include <juce_events/juce_events.h>

#include <memory>
#include <set>

namespace mydaw
{
class ProjectState;

class PianoRollController : public juce::ChangeBroadcaster
{
public:
    enum class Tool { arrow, pencil, eraser };
    using Lane = NoteEditing::Lane;

    explicit PianoRollController (ProjectState& state);
    ~PianoRollController() override;

    static constexpr int divisions[] = { 1, 2, 4, 8, 16, 32 };
    static constexpr double minimumZoom = 0.005, maximumZoom = 1.0;
    static constexpr double minimumRowHeight = 6.0, maximumRowHeight = 30.0;

    // Target --------------------------------------------------------------------
    const juce::String& trackID() const { return currentTrackID; }
    const juce::String& clipID() const { return currentClipID; }
    TrackDocument* track() const;
    MIDIClipDocument* clip() const;
    /** The other clips on the track, shown grey around the open one. */
    std::vector<const MIDIClipDocument*> otherClips() const;
    /** Pitches the drum rows must have: the clip's, and its neighbours'. */
    std::set<int> shownPitches() const;
    void open (const juce::String& trackID, const juce::String& clipID);
    /** Raised to make the canvas fit the clip in view (it was opened). */
    int scrollRequest() const { return scrollRequests; }

    // Settings --------------------------------------------------------------------
    Tool tool = Tool::arrow;
    Lane lane = Lane::velocity;   // see selectLane
    int gridDivision = 16;
    bool isTripletGrid = false;
    int defaultVelocity = 100;
    /** Plays a note when it is drawn, picked or moved to another pitch. */
    bool auditionsNotes = true;
    double pixelsPerTick = 0.0625;
    double rowHeight = 12.0;
    /** Shows the same span as the arranger (scrolling with it); off after a scroll or zoom by hand. */
    bool followsArranger = false;
    /** Shows the chord track over the ruler, when the project has one. Kept
        for the next launch. */
    bool showsChordLane() const { return chordLaneShown; }
    void setShowsChordLane (bool shows);
    /** Colours the notes by the chord track: red when not in the chord. */
    bool marksNotesOutsideChords = false;
    /** The colouring needs a chord track, and notes with a pitch (no drums). */
    bool canColourByChord() const;
    bool coloursByChord() const { return marksNotesOutsideChords && canColourByChord(); }
    /** Drums shown as one row. */
    std::set<juce::String> foldedDrums;

    // Lanes ------------------------------------------------------------------------
    /** Shows lane under the notes. */
    void selectLane (Lane newLane);
    /** The lanes that always have a tab, chosen in the dialog the three-line
        tab opens. Velocity is always one of them. For the whole app, kept for
        the next launch. */
    const std::set<Lane>& shownLanes() const { return chosenLanes; }
    /** The events themselves stay as they are; hiding the lane in view shows
        the velocity, unless the track has events for it. */
    void setShownLanes (std::set<Lane> lanes);
    /** The lanes the track has events for in its clips' visible parts. Their
        tabs have an asterisk, and are there without being chosen. */
    const std::set<Lane>& usedLanes() const { return lanesInUse; }
    /** Looks the track's clips through for usedLanes: when a clip opens and
        when the content changes, not at each drawing. */
    void refreshUsedLanes();
    /** The tabs, left to right: the chosen ones, those the track has events
        for, and the one in view (so erasing its last event does not close it). */
    std::vector<Lane> laneTabs() const;
    /** The lane's name in the GUI language ("CC 091" for an unnamed control). */
    static juce::String laneTitle (Lane lane);
    /** "C3" for 60. */
    static juce::String noteName (int pitch);

    void zoom (double factor);
    void zoomRows (double factor);
    void changed();

    // Quantize -------------------------------------------------------------------
    bool quantizesStart() const { return startQuantize; }
    bool quantizesEnd() const { return endQuantize; }
    bool quantizeKeepsLength() const { return keepLengthQuantize; }
    void toggleQuantizeStart();
    void toggleQuantizeEnd();
    void toggleQuantizeKeepsLength();
    /** How far the quantize moves notes toward the grid, in percent. */
    int quantizeStrength = 100;
    /** How late the quantize puts every second grid line, in percent of a
        step: 0 is straight, 33 a triplet feel, 50 dotted. Not for a triplet grid. */
    int quantizeSwing = 0;
    static constexpr int maximumQuantizeSwing = 50;
    bool canQuantize() const;
    void quantize();

    // Grid -------------------------------------------------------------------------
    juce::int64 gridTicks() const { return NoteEditing::gridTicks (gridDivision, isTripletGrid); }
    /** On the grid while snapping is on. */
    juce::int64 snapped (juce::int64 tick) const;
    juce::int64 snappedDown (juce::int64 tick) const;
    bool snapsToGrid() const;
    juce::int64 ticksPerBar (juce::int64 tick) const;

    // Selection (indices into the clip's notes) -----------------------------------------
    std::set<int> selection;
    bool hasSelection() const;
    /** The selected indices that still have a note, in order. */
    std::vector<int> validSelection() const;
    /** Drops indices an undo or another edit left without a note. */
    void validateSelection();
    void selectAll();

    // Points of the lane (indices into the clip's events) --------------------------------
    /** Notes and points are never selected together, so Delete and the arrow
        keys act on what is seen selected. Empty once the events changed in
        another way (undo, a recording): the indices then mean nothing. */
    std::set<int> selectedLanePoints() const;
    void setSelectedLanePoints (const std::set<int>& points);
    /** Moves the points targets of events (the state at the press) in time and selects them. */
    void moveLanePoints (const std::set<int>& targets, const std::vector<MIDIChannelEvent>& events, juce::int64 ticks);
    /** Changes the values of the points targets of events by the same amount and selects them. */
    void changeLanePoints (const std::set<int>& targets, const std::vector<MIDIChannelEvent>& events, int change);

    // Edits ------------------------------------------------------------------------
    void beginEdit();
    /** Ends the edit: the clip widens to hold the notes it changed, and
        playback follows (not after a press that changed nothing). */
    void endEdit();
    /** Tells the views a drag changed the clip (no undo step yet). */
    void editing();
    std::optional<int> addNote (juce::int64 timelineTick, int pitch, juce::int64 lengthTicks, std::optional<int> velocity = {});
    /** Removes notes, keeping the selection on the notes that remain. */
    void deleteNotes (const std::set<int>& indices);
    /** Deletes the selected notes, or the points selected in the lane. */
    void deleteSelection();
    /** The finest move of the arrow keys (with Alt), in ticks. */
    static constexpr juce::int64 fineMoveTicks = 10;
    /** Moves the selected notes ticks later (earlier when negative), the first
        one to the timeline's start at most; or the points selected in the lane. */
    void moveSelection (juce::int64 ticks);
    /** Ctrl+D: copies of the selected notes right after them, which become the
        selection, so repeating it goes on (NoteEditing::duplicateOffset). */
    void duplicateSelection();
    void transposeSelection (int semitones);
    void setSelectionMuted (bool muted);
    bool selectionHasMutedNotes() const;
    bool selectionHasUnmutedNotes() const;

    // Drums --------------------------------------------------------------------------
    /** The kit when the track's instrument has a drum map: the rows are grouped by drum. */
    const std::vector<DrumMap::Drum>* drumKit() const;
    std::unique_ptr<DrumRollLayout> makeDrumLayout (const juce::String& otherName) const;
    void toggleDrumFolded (const juce::String& id);
    /** Moves each selected note to the next way of striking its drum; returns the first note's new pitch. */
    std::optional<int> moveSelectionToVariation (int step, bool crossesDrums, const juce::String& otherName);

    // Inspector ----------------------------------------------------------------------
    int fixedLengthDivision = 16;
    bool fixedLengthIsTriplet = false;
    int fixedVelocity = 100;
    int velocityScalePercent = 100;
    int velocityOffset = 0;
    int transposeSemitones = 0;
    int swingVelocityDown = 10, swingVelocityUp = 10;
    int swingStartEarlier = 10, swingStartLater = 10;
    /** One swing step: 1/128 of a 4/4 bar, in every meter. */
    static constexpr juce::int64 swingStepTicks = 3840 / 128;

    void applyFixedLength();
    void applyLegato();
    void removeOverlaps();
    void applySwing();
    void applyFixedVelocity();
    void applyVelocityScale();
    void applyVelocityOffset();

    // Clipboard -----------------------------------------------------------------------
    bool canPaste() const { return ! clipboard.empty() || pointClipboard.has_value(); }
    /** The selected notes, or the points selected in the lane. */
    void copySelection();
    void cutSelection();
    /** At the playhead (on the grid); the pasted notes or points are selected.
        Points go into the lane in view (into their own one from the velocity). */
    void paste();

    /** True while the piano roll has the keyboard (clicked, with a clip open). */
    bool hasKeyboard() const { return hasKeyFocus && clip() != nullptr; }
    bool hasKeyFocus = false;
    enum class Command { cut, copy, paste, duplicate, selectAll, clear, toggleMute, remove };
    /** An edit key while the piano roll has the keyboard; false leaves it to the arranger. */
    bool handle (Command command);

    // Audition -------------------------------------------------------------------------
    /** Plays pitch briefly on the track's instrument (when auditioning is on). */
    void audition (int pitch, int velocity);
    /** Holds pitch until stopAudition (the keyboard, which always sounds). */
    void startAudition (int pitch, int velocity);
    void stopAudition (int pitch);

private:
    ProjectState& projectState;
    juce::String currentTrackID, currentClipID;
    int scrollRequests = 0;
    std::set<Lane> chosenLanes, lanesInUse;
    /** The points selected in the lane, with what they were selected from. */
    struct LanePointSelection
    {
        juce::String clipID;
        Lane lane = Lane::velocity;
        std::vector<MIDIChannelEvent> events;
        std::set<int> indices;
    };
    std::optional<LanePointSelection> lanePointSelection;
    void closeLaneWithoutTab();
    void deleteSelectedLanePoints();
    bool startQuantize = true, endQuantize = false, keepLengthQuantize = false;
    bool chordLaneShown = true;
    /** What was copied last: notes, or points of the lane (their ticks from
        the first one). Never both. */
    std::vector<MIDINote> clipboard;
    struct CopiedPoints
    {
        Lane lane = Lane::velocity;
        std::vector<MIDIChannelEvent> events;
    };
    std::optional<CopiedPoints> pointClipboard;
    void pastePoints();
    struct EditStart
    {
        std::vector<MIDINote> notes;
        std::vector<MIDIChannelEvent> events;
        juce::int64 start = 0, length = 0, offset = 0;
    };
    std::optional<EditStart> editStart;
    std::set<int> heldAuditions;
    juce::Random random;

    void adjustSelection (const std::function<void (std::vector<MIDINote>&, const std::vector<int>&)>& change);
    void removeOverlapsInEdit (MIDIClipDocument& clip);

    JUCE_DECLARE_WEAK_REFERENCEABLE (PianoRollController)
};
} // namespace mydaw
