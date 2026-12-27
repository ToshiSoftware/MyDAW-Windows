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
    Lane lane = Lane::velocity;
    int gridDivision = 16;
    bool isTripletGrid = false;
    int defaultVelocity = 100;
    /** Plays a note when it is drawn, picked or moved to another pitch. */
    bool auditionsNotes = true;
    double pixelsPerTick = 0.0625;
    double rowHeight = 12.0;
    /** Shows the same span as the arranger (scrolling with it); off after a scroll or zoom by hand. */
    bool followsArranger = false;
    /** Drums shown as one row. */
    std::set<juce::String> foldedDrums;

    void zoom (double factor);
    void zoomRows (double factor);
    void changed() { sendChangeMessage(); }

    // Quantize -------------------------------------------------------------------
    bool quantizesStart() const { return startQuantize; }
    bool quantizesEnd() const { return endQuantize; }
    bool quantizeKeepsLength() const { return keepLengthQuantize; }
    void toggleQuantizeStart();
    void toggleQuantizeEnd();
    void toggleQuantizeKeepsLength();
    bool canQuantize() const;
    void quantize();

    // Grid -------------------------------------------------------------------------
    juce::int64 gridTicks() const { return NoteEditing::gridTicks (gridDivision, isTripletGrid); }
    /** On the grid while snapping is on. */
    juce::int64 snapped (juce::int64 tick) const;
    juce::int64 snappedDown (juce::int64 tick) const;
    bool snapsToGrid() const;
    juce::int64 ticksPerBar() const;

    // Selection (indices into the clip's notes) -----------------------------------------
    std::set<int> selection;
    bool hasSelection() const;
    /** The selected indices that still have a note, in order. */
    std::vector<int> validSelection() const;
    /** Drops indices an undo or another edit left without a note. */
    void validateSelection();
    void selectAll();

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
    void deleteSelection();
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
    void removeOverlaps();
    void applySwing();
    void applyFixedVelocity();
    void applyVelocityScale();
    void applyVelocityOffset();

    // Clipboard -----------------------------------------------------------------------
    bool canPaste() const { return ! clipboard.empty(); }
    void copySelection();
    void cutSelection();
    /** At the playhead (on the grid); the pasted notes are selected. */
    void paste();

    /** True while the piano roll has the keyboard (clicked, with a clip open). */
    bool hasKeyboard() const { return hasKeyFocus && clip() != nullptr; }
    bool hasKeyFocus = false;
    enum class Command { cut, copy, paste, selectAll, clear, toggleMute, remove };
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
    bool startQuantize = true, endQuantize = false, keepLengthQuantize = false;
    std::vector<MIDINote> clipboard;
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
