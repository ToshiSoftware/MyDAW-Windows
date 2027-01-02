// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The open project and its file handling (the project part of
// ProjectState.swift): new, open, save, save as, the quit question.
//
// As in the Mac version there is always a project state (a new one has the
// tracks "Audio 1" and "Audio 2"); "open" means it has a .mydaw file. A
// project is a .mydaw file with a Recordings folder beside it; several .mydaw
// files in one folder share that Recordings folder.
//
// Phase 1 keeps the whole document as read, so every value the later phases
// do not use yet goes back to the file unchanged.

#pragma once

#include "ClipPitchEditing.h"
#include "FolderGroup.h"
#include "SilenceStripping.h"
#include "MIDIRecording.h"
#include "ProjectDocument.h"
#include "RecentProjects.h"
#include "SessionRecord.h"
#include "SustainConversion.h"
#include "../Audio/ClipStretching.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <map>
#include <set>

namespace mydaw
{
class AudioDeviceService;
class AutosaveController;
class AudioEngine;
class PianoRollController;
class PluginCatalog;
struct RecordedTake;

/** A name a Windows file can have (not empty, no \ / : * ? " < > |, not starting or ending with "."). */
bool isValidProjectName (const juce::String& name);

class ProjectState : public juce::ChangeBroadcaster
{
public:
    static constexpr int minimumRollbackBars = 1;    // recordRollbackBarsRange
    static constexpr int maximumRollbackBars = 16;

    ProjectState (AudioDeviceService& audio, RecentProjects& recent);
    ~ProjectState() override;

    bool isProjectOpen() const { return projectOpen; }
    const juce::File& projectFile() const { return currentProjectFile; }
    juce::File projectFolder() const { return currentProjectFile.getParentDirectory(); }
    juce::File recordingsFolder() const { return projectFolder().getChildFile ("Recordings"); }
    /** The project's name (the file name without .mydaw), empty when none is open. */
    juce::String openProjectName() const;

    ProjectDocument& document() { return doc; }
    const ProjectDocument& document() const { return doc; }

    /** Asks for the new project's file name and folder; the .mydaw file and
        its Recordings folder are created side by side in that folder. */
    void createNewProject();

    /** File > Open Project. */
    void openProjectWithChooser();

    /** Opens a project from the start screen's recent list. */
    void openRecentProject (const RecentProject& entry);

    /** Opens a .mydaw file double-clicked in Explorer (or passed on the
        command line). An open project is offered for saving first. */
    void openProjectFile (const juce::File& file);

    /** Reads file; on failure shows why and keeps the current project. With
        autosave, opens the project `file` with the content of one of its
        autosaves: the project file stays as it is until the user saves. */
    bool loadProject (const juce::File& file, const std::optional<juce::File>& autosave = std::nullopt);

    /** False, with a message, while playing, recording or optimizing recordings. */
    bool canOpenProject() const;

    /** Saves to the project's file. With no project open, asks for a new one
        (and returns false: that save happens later). */
    bool saveProject();
    /** For external commands: no dialog; why it failed goes to error. */
    bool saveProject (juce::String& error);
    /** Before MyDAW quits or restarts: a recording is stopped first, so that it
        is in the project. */
    bool stopRecordingAndSave();
    void saveProjectAndShowConfirmation();

    /** Saves under a new name in the same folder, so the project keeps using
        that folder's Recordings. */
    void saveProjectAs();

    /** Asked for every quit. Calls done (true to go on quitting) after the
        user has answered and any save has finished. */
    void confirmQuit (std::function<void (bool proceed)> done);

    /** "Project saved." for two seconds after a save (empty otherwise). */
    const juce::String& saveConfirmationMessage() const { return confirmation; }

    // Autosave and recovery (ProjectStateRecovery.cpp) ---------------------------

    /** The open project as a project file holds it, for saves and autosaves. */
    ProjectDocument makeProjectDocument();
    /** Whether an autosave may be made now: stopped, with nothing going on
        that is changing the project or waits for an answer. */
    bool canAutosave() const;
    void showAutosaveFailure();
    /** Keeps the session record saying what MyDAW is doing. */
    void updateSessionActivity();
    /** MyDAW quits or restarts: nothing to report at the next launch. */
    void endSession();
    /** Once the window is up: reports an abnormal end of the last session, or
        else opens the project file given at launch (none: File()). A MyDAW
        restarted by itself reports nothing. */
    void reportAbnormalEndOrOpen (const juce::File& launchFile, bool isRestart);

    int recordRollbackBars() const;
    void setRecordRollbackBars (int bars);
    bool recordRollbackEnabled() const;
    void setRecordRollbackEnabled (bool enabled);

    // Transport (phase 2) ------------------------------------------------------

    AudioEngine& engine() { return *audioEngine; }

    /** Hands tracks, clips, tempo, metronome and master volume to the engine:
        call after any change to them. */
    void syncEngine();
    /** Hands only the mixer values (volume, pan, mute, solo, arm, monitor). */
    void syncMixer();

    /** Space / R: starts (or stops) playback, or recording on armed tracks. */
    void toggleTransport (bool recordArmedTracks);
    /** The input a track is set to, whether the device has it or not. */
    static juce::String inputName (const TrackDocument& track);

    /** For external commands: no dialog; why recording did not start goes to error. */
    void toggleTransport (bool recordArmedTracks, juce::String& error);
    void stopTransport();
    /** Moves the playhead; while playing, playback goes on from there. */
    void seek (double time);
    /** To the song start flag, or to 0 when already on it, before it or without one. */
    void rewindToSongStart();
    /** With auto-scroll on, scrolls to `time` when it is off screen: playing on
        only scrolls forward, so a start left of the view stayed unseen. */
    void revealPlayhead (double time);
    double currentTime() const;

    /** The song's tempos and time signatures: all that turns bars, beats or ticks into seconds. */
    const TempoMap& tempoMap() const { return doc.tempoMap; }
    std::optional<double> songStartTime() const;
    std::optional<double> songEndTime() const;

    /** Where takes are written: the project's Recordings folder, or
        Music\MyDAW\Recordings while no project is open. */
    juce::File takesFolder() const;

    /** Reads each clip's file length (AudioClip.loadMetadata): originalDuration,
        and duration clamped to what the file holds. */
    void refreshClipMetadata();

    // Tracks (header buttons) ---------------------------------------------------

    TrackDocument* track (const juce::String& id);
    const TrackFolderDocument* folderOf (const TrackDocument& track) const;
    bool isMutedByFolder (const TrackDocument& track) const;
    bool isSoloedByFolder (const TrackDocument& track) const;
    /** From the Record button until stop, what is recorded stays fixed (isRecordingLocked). */
    bool isRecordingLocked() const;

    void selectTrack (const juce::String& id);
    void addAudioTrack();
    void toggleRecordArm (const juce::String& id);
    void toggleMute (const juce::String& id);
    void toggleSolo (const juce::String& id);
    void toggleInputMonitoring (const juce::String& id);
    void setChannelMode (const juce::String& id, bool stereo);
    void setInputChannel (const juce::String& id, int channel);
    void renameTrack (const juce::String& id, const juce::String& name);
    void setTrackHeight (const juce::String& id, double height);
    void setTrackColor (const juce::String& id, ColorDocument color);

    struct InputOption { int channel; juce::String name; };
    /** "Input 1", "Input 2", … or "Input 1-2", "Input 3-4", … of the device, with the
        names an ASIO driver gives them ("Input 3 - Virtual in 1"). */
    std::vector<InputOption> inputOptions (bool stereo) const;

    // Tempo, click, punch, song flags ---------------------------------------------

    /** Set the tempo or time signature at the start of the song, without an
        undo step (a song of one tempo with nothing kept in seconds). */
    void setBPM (double bpm);
    void setMeter (MusicalMeter meter);

    // Tempo and time signature changes within the song (ProjectStateTempoMap.cpp).
    // Each is one undo step; clips and automation stay at their bars and beats.

    /** Not while the transport runs. */
    bool canEditTempoMap() const;
    juce::int64 playheadTick() const;
    /** Whether something is kept in seconds, so a tempo change has to move it.
        A song without any follows a tempo as it is typed, also while playing. */
    bool hasTimedContent() const;
    bool changeTempoMap (const TempoMap& map);
    /** Takes over a MIDI file's tempos (nullptr: keep the project's) and time signatures (none: keep). */
    void adoptTempoMap (const std::vector<TempoPoint>* tempos, const std::vector<MeterChange>& meters);
    static bool areSameTempos (const std::vector<TempoPoint>& a, const std::vector<TempoPoint>& b);
    /** Sets the tempo at `tick`: a new point, or the one already there. */
    bool setTempo (double bpm, juce::int64 tick, std::optional<bool> isGradual = std::nullopt);
    /** The map with a point moved in time and value, kept between its
        neighbours. The song's first point stays at the start. */
    static TempoMap movedTempo (size_t index, juce::int64 toTick, double bpm, const TempoMap& map);
    void deleteTempo (juce::int64 tick);
    /** Bars count from 0. */
    bool setMeterAtBar (MusicalMeter meter, juce::int64 bar);
    void deleteMeter (juce::int64 bar);
    /** The transport bar's: those of the section the playhead is in. */
    void setTempoAtPlayhead (double bpm);
    void setMeterAtPlayhead (MusicalMeter meter);
    /** Dialogs for a value at `tick`, or from the start of `bar` on. */
    void askTempo (juce::int64 tick, bool isNew);
    void askMeter (juce::int64 bar, bool isNew);
    static juce::String tempoText (double bpm);
    void setShowsTempoTrack (bool shown);

    // Clips that follow the tempo or have another pitch (ProjectStateFollowTempo.cpp)

    /** Where converted copies are kept: Recordings\Stretched. */
    juce::File stretchedFolder() const;
    /** Turns following on for the menu's clips, and the ones that go with them in
        a group; off when all of them follow. One undo step. */
    void toggleFollowTempo (const juce::String& trackID, const juce::String& clipID);
    bool doMenuTargetsFollowTempo (const juce::String& trackID, const juce::String& clipID) const;
    void setFollowTempo (bool follows, const std::vector<FolderGroup::ClipRef>& targets);
    /** Changes the clips' pitch to value; nothing: back to the recording's. Those
        that go together in a group get the value of the first of them. One undo step. */
    void setClipPitch (const std::vector<FolderGroup::ClipRef>& targets,
                       const std::function<std::optional<ClipPitch> (const ClipDocument&)>& value);

    // The Change Pitch window (ProjectStatePitch.cpp) --------------------------------
    bool canChangeClipPitch() const;
    /** Also that one of the menu's clips has its file. */
    bool canShowClipPitch (const juce::String& trackID, const juce::String& clipID) const;
    /** Opens the window that changes the pitch of the menu's clips. */
    void showClipPitch (const juce::String& trackID, const juce::String& clipID);
    /** Set while the window is open. */
    ClipPitchEditor* clipPitchEditor() const { return pitchEditor.get(); }
    int clipPitchEditorSerial() const { return pitchEditorSerial; }
    /** Values that were not applied are dropped. */
    void closeClipPitch();
    /** Whether Apply would change a clip. */
    bool changesClipPitch() const;
    /** One undo step. The window stays open for another try, also when the
        conversion was cancelled. */
    void applyClipPitch();

    // ARA plug-ins such as Melodyne (ProjectStateARA.cpp) ------------------------------
    /** Where their sound and analyses are kept: Recordings\ARA. */
    juce::File araFolder() const;
    /** Not while the clips' sound must stay as it is either. The plug-in's
        window closes when this becomes false. */
    bool canEditWithARA() const;
    bool isClipFileMissing (const ClipDocument& clip) const;
    /** Opens the clip in the plug-in's window. */
    void editWithARA (const ARAPlugin& plugin, const juce::String& trackID, const juce::String& clipID);
    /** One undo step. Nothing: the clips play their recordings again. */
    void setARAEdit (const std::optional<ClipARAEdit>& edit, const std::vector<FolderGroup::ClipRef>& clips);
    void removeARAEdits (const juce::String& trackID, const juce::String& clipID);
    /** From the settings. Turned on again, clips whose edited sound was missing get it back. */
    void setUsesARA (bool on);

    void setMetronomeEnabled (bool enabled);
    void setMetronomeVolume (double volume);
    /** The range shared by the punch and the repeat; turning one on turns the other off. */
    void setPunchRange (double startBeat, double endBeat);
    void setPunchEnabled (bool enabled);
    /** Playback repeats the range (a recording or an export does not). */
    void setRepeatEnabled (bool repeats);
    /** Turns the selected range into the one repeated, or punched. With the grid
        on it is widened to the beats around it. */
    void useTimeSelection (bool repeating);
    /** Start and end (seconds) moved outwards to the grid, when it is on. */
    std::pair<double, double> widenedToGrid (double start, double end) const;
    static constexpr double minimumSongLengthBeats = 1.0;
    bool canPlaceSongStart (double time) const;
    bool canPlaceSongEnd (double time) const;
    void setSongStart (std::optional<double> time);
    void setSongEnd (std::optional<double> time);

    // View --------------------------------------------------------------------

    static constexpr double minimumPixelsPerSecond = 5.0;
    static constexpr double maximumPixelsPerSecond = 51200.0;   // about one sample per pixel at 48 kHz
    static constexpr double maximumWaveformVerticalScale = 256.0;
    static constexpr double minimumRowHeight = 28.0;    // TrackHeaderView.minimumRowHeight
    static constexpr double controlsRowHeight = 56.0;   // TrackHeaderView.controlsRowHeight
    static constexpr double minimumTrackHeightScale = minimumRowHeight / TrackDocument::defaultTrackHeight;
    static constexpr double controlsTrackHeightScale = controlsRowHeight / TrackDocument::defaultTrackHeight;
    static constexpr double maximumTrackHeightScale = 3.0;

    void setShowsBeats (bool showsBeats);
    /** Zooms keeping the playhead where it is on screen. */
    void setPixelsPerSecond (double pixelsPerSecond);
    /** Zooms keeping the time anchorOffset pixels from the timeline's left edge in place. */
    void setPixelsPerSecond (double pixelsPerSecond, double anchorOffset);
    void zoomIn() { setPixelsPerSecond (doc.pixelsPerSecond * 1.25); }
    void zoomOut() { setPixelsPerSecond (doc.pixelsPerSecond / 1.25); }
    /** Sets the all-tracks height scale from the user's controls. First returns manually
        resized tracks to the standard height, so that all follow the scale from the same size. */
    void setTrackHeightScale (double scale);
    /** The same from the slider: the current track stays where it is on screen. */
    void zoomTrackHeightAroundCurrentTrack (double scale);
    std::function<void (double scale)> trackHeightZoomAroundCurrentTrack;   // set by the arranger
    void setWaveformVerticalScale (double scale);
    void setTimelineScrollTime (double time);

    bool snapToGrid() const;
    void setSnapToGrid (bool snap);
    bool autoScrollEnabled() const;
    void setAutoScrollEnabled (bool enabled);
    /** time on the nearest beat while the grid snap is on (snappedTimelineTime). */
    double snappedTimelineTime (double time) const;

    /** The song's length: its clips and end flag (plus 5 s), at least a minute. */
    double songLength() const;

    // Rows: tracks and folder headers (ProjectState+Folders.swift) -------------------

    /** One row of the track list. The order is kept in the document as the
        order of doc.tracks plus each folder's position among the rows. */
    struct Row
    {
        bool isFolder = false;
        juce::String id;
    };

    static constexpr int folderRowHeight = 28;   // TrackFolder.rowHeight (not scaled)

    /** Every row in order, the mixer-only tracks too. */
    std::vector<Row> rows() const;
    /** The rows drawn in the arranger: no mixer-only tracks, no tracks of closed
        folders, no hidden takes. */
    std::vector<Row> visibleRows() const;
    /** The tracks of visibleRows, top to bottom. Editing across tracks works on these only. */
    std::vector<juce::String> visibleTrackIDs() const;
    bool isTrackVisible (const TrackDocument& track) const;

    TrackFolderDocument* folder (const juce::String& id);
    const TrackFolderDocument* folder (const juce::String& id) const;
    std::vector<juce::String> trackIDsIn (const juce::String& folderID) const;

    /** Height a row is drawn at, and the row geometry (rows 1 px apart). */
    int rowHeight (const Row& row) const;
    int rowTop (const juce::String& rowID) const;
    int contentHeight() const;
    /** The track drawn at y (nullopt over a folder or outside every row). */
    std::optional<juce::String> trackIDAtY (double y) const;

    void addFolder();
    void addFolderAbove (const juce::String& rowID);
    void addTrackAbove (const juce::String& rowID);
    bool canDuplicateRows() const;
    /** withoutTakes: the copy is an ordinary track, below the folder when that
        is a group (whose tracks all have the same takes). */
    void duplicateTrack (const juce::String& id, bool withoutTakes = false);
    /** withoutTakes: ordinary tracks in a folder that is not a group, but can become one. */
    void duplicateFolder (const juce::String& id, bool withoutTakes = false);
    void confirmDeleteTrack (const juce::String& id);
    void deleteTrack (const juce::String& id);
    void confirmDeleteFolder (const juce::String& id);
    void deleteFolder (const juce::String& id);
    void toggleFolderOpen (const juce::String& id);
    void toggleFolderMute (const juce::String& id);
    void toggleFolderSolo (const juce::String& id);
    void renameFolder (const juce::String& id, const juce::String& name);
    void setFolderColor (const juce::String& id, ColorDocument color);
    /** Moves a track before the row beforeRowID (to the end when empty), into folderID or out of any folder.
        One that may not join a group stays where it is (confirmMove tells the user why). */
    void moveTrack (const juce::String& id, const juce::String& beforeRowID, const juce::String& folderID);
    /** Moves a folder with its tracks before the row beforeRowID (to the end when empty). */
    void moveFolder (const juce::String& id, const juce::String& beforeRowID);

    // Group folders (ProjectState+FolderGroup.swift; ProjectStateFolderGroup.cpp, FolderGroup.h) -----

    /** The group folder an audio track or a take is in, or nullptr. */
    const TrackFolderDocument* groupFolderOf (const juce::String& trackID) const;
    /** The rows operated together with the track or take (only itself outside a group). */
    std::vector<juce::String> groupLanes (const juce::String& trackID) const;
    /** The clips edited together with a clip, itself first. */
    std::vector<FolderGroup::ClipRef> groupClips (const juce::String& trackID, const juce::String& clipID) const;
    /** The tracks that keep the folder from becoming a group. */
    std::vector<juce::String> tracksWithTakes (const juce::String& folderID) const;
    /** The folder's G button: explains why the group cannot be turned on, asks
        before filling clips with silence, and before turning off a group that
        could not be turned on again. */
    void confirmToggleGroup (const juce::String& folderID);
    /** Turns the group on or off, only while stopped, and on only when no track
        in the folder has takes. False when refused. */
    bool setGroup (const juce::String& folderID, bool isGroup);
    bool areFolderClipsAligned (const juce::String& folderID) const;
    /** Makes every clip in the folder start and end together with clips on the
        other tracks, as one undo step. Where the clips of all tracks that overlap
        in time do not match, each track gets one clip from the first start to the
        last end among them, with silence where it had nothing. Tracks without any
        clip stay empty. When it fails, nothing is changed. */
    juce::Result alignClips (const juce::String& folderID);
    /** Shown before anything after which tracks with takes are out of a group. */
    static juce::String groupNoReturnDetail();

    /** Why a track cannot be moved to a folder: one with takes cannot join a
        group; joining a group with takes makes rows, so only while stopped. */
    enum class GroupMoveRefusal { none, hasTakes, notStopped };
    GroupMoveRefusal groupMoveRefusal (const juce::String& trackID, const juce::String& folderID) const;
    /** What cannot be taken back when a track is moved: it has takes and could
        not be put back, or it gets the group's takes. */
    enum class GroupMoveQuestion { none, leavesWithTakes, getsTakes };
    GroupMoveQuestion groupMoveQuestion (const juce::String& trackID, const juce::String& folderID) const;
    /** Before a track is dropped somewhere: says why it cannot go there, or asks
        about what could not be taken back; then calls move. */
    void confirmMove (const juce::String& trackID, const juce::String& folderID, std::function<void()> move);

    /** Starts a drag of a fade, curve, gain or trim handle: selects the clip and
        remembers it and those that go with it as they are now. One undo step
        until endClipHandleEdit. */
    void beginClipHandleEdit (const juce::String& trackID, const juce::String& clipID);
    /** The same for the start or end edge. Where the clip was split there and the
        cut has no fade, the other piece's edge goes along, so that only the place
        of the cut changes. */
    void beginClipTrim (const juce::String& trackID, const juce::String& clipID, bool atStart);
    void editClipHandle (const std::function<void (const FolderGroup::HandleEdit&, ProjectDocument&)>& edit);
    void endClipHandleEdit();

    // Takes of audio tracks (ProjectState+Takes.swift; ProjectStateTakes.cpp, Takes.h) -----

    /** Whether the track is in take mode. */
    bool hasTakes (const juce::String& trackID) const;
    /** Takes come and go only while stopped. */
    bool canChangeTakes() const;
    /** Asks before turning take mode on, since it cannot be turned off. */
    void confirmTurnOnTakeMode (const juce::String& trackID);
    /** Gives the track its first takes and moves its clips to take 01. */
    void turnOnTakeMode (const juce::String& trackID);
    void toggleTakesShown (const juce::String& trackID);
    /** R of a take: turns it on instead of any other take's, or off. */
    void toggleTakeRecordArm (const juce::String& takeID);
    /** S of a take: it plays instead of the track, through the track's plug-ins
        and fader. Works while playing. */
    void toggleTakeSolo (const juce::String& takeID);
    /** Whether the selected range lies in the take (in a group folder also in
        those with its number) and has anything to hear. */
    bool canCopyToTrack (const juce::String& takeID) const;
    /** Copies the selected range to the take's track, on top of the clips there.
        The copy is independent of the take. */
    void copySelectedRangeToTrack (const juce::String& takeID);
    /** The copy itself, one undo step; when it fails, the message names the file.
        The take's clips are laid on the track as they are, cut to the range: they
        play the same files, so take and copy stay the same when the tempo changes
        and stretches them. Only clips are copied, never silence: in a gap the
        older clips of the track stay as they were. In a group folder each take
        with the same number is copied to its own track. If one cannot be copied,
        none is. clipIDs: the new clips on the track of takeID, bottom to top
        (none when only other takes of the group have clips there). */
    juce::Result copyToTrack (const juce::String& takeID, double start, double end, std::vector<juce::String>& clipIDs);
    bool canAddTake (const juce::String& trackID) const;
    /** Adds an empty take and shows the takes. */
    void addTake (const juce::String& trackID);
    bool canDeleteTake (const juce::String& takeID) const;
    void confirmDeleteTake (const juce::String& takeID);
    void deleteTake (const juce::String& takeID);

    // Clip selection and editing (ProjectState+Editing.swift) ------------------------

    /** A time range across adjacent tracks (top to bottom). */
    struct TimeSelection
    {
        double start = 0.0, end = 0.0;
        std::vector<juce::String> trackIDs;
    };

    /** While clips are dragged (to another track): drawn by the arranger, not in their lanes. */
    struct ClipDragPreview
    {
        std::set<juce::String> clipIDs;
        double verticalOffset = 0.0;
        int trackDelta = 0;
    };

    bool isClipSelected (const juce::String& trackID, const juce::String& clipID) const;
    std::set<juce::String> selectedClipIDs (const juce::String& trackID) const;
    const std::optional<TimeSelection>& timeSelection() const { return timeRange; }
    bool hasSelection() const;
    /** Clips, a time range or automation dots are selected. */
    bool canCopy() const { return hasSelection() || ! automationSelection.empty(); }
    bool canPaste() const;
    bool isEditLocked() const;   // recording: clip edits wait

    void selectClip (const juce::String& trackID, const juce::String& clipID);
    void toggleClipSelection (const juce::String& trackID, const juce::String& clipID);
    void selectAllClips();
    void clearSelection();

    /** Rubber band in content coordinates (x: timeline pixels from 0, y: from the first row's top). */
    void beginMarquee (juce::Point<double> point, bool additive);
    void updateMarquee (juce::Point<double> start, juce::Point<double> current);
    void endMarquee();
    const std::optional<juce::Rectangle<double>>& marqueeRect() const { return marquee; }

    /** Whether the time range covers this place. */
    bool isInTimeSelection (const juce::String& trackID, double time) const;
    /** Lets go of the time range only; selected automation dots stay. */
    void clearTimeSelection();
    void beginTimeSelection (double time, double contentY);
    void updateTimeSelection (double time, double contentY);
    void endTimeSelection();
    void deleteTimeSelection();
    void cropToTimeSelection();
    void splitAtTimeSelection();

    void deleteSelectedClips();
    /** Delete key: the time range, or else the selected clips. */
    void deleteSelectedClip();
    /** Delete key: everything selected, i.e. the clips or the audio in the time range, and the automation dots. */
    void deleteSelection();
    void splitSelectionAtPlayhead();      // Ctrl+T
    void duplicateSelectedClips();        // Ctrl+D
    void toggleMuteSelectedClips();       // Ctrl+M
    void copySelection();
    void cutSelection();
    void paste();

    /** The clips a menu opened on a clip acts on: the selection when the clip is in it, else just that clip. */
    std::vector<std::pair<juce::String, juce::String>> menuTargets (const juce::String& trackID, const juce::String& clipID) const;
    std::vector<std::pair<juce::String, juce::String>> splittableMenuTargets (const juce::String& trackID, const juce::String& clipID) const;
    void selectForMenu (const juce::String& trackID, const juce::String& clipID);
    void toggleMuteMenuTargets (const juce::String& trackID, const juce::String& clipID);
    void duplicateMenuTargets (const juce::String& trackID, const juce::String& clipID);
    void splitMenuTargets (const juce::String& trackID, const juce::String& clipID);
    void deleteMenuTargets (const juce::String& trackID, const juce::String& clipID);
    /** Whether bringMenuTargetsToTop would change the layer order. */
    bool canBringMenuTargetsToTop (const juce::String& trackID, const juce::String& clipID) const;
    /** Puts the target clips above all others on their tracks, the clicked one on
        top (both halves are selected after a split), as one undo step. */
    void bringMenuTargetsToTop (const juce::String& trackID, const juce::String& clipID);
    /** Selects a clip hidden under others and puts it on top. */
    void bringHiddenClipToTop (const juce::String& trackID, const juce::String& clipID);
    void normalizeClips (const juce::String& trackID, const juce::String& clipID);
    void reverseClips (const juce::String& trackID, const juce::String& clipID);

    // Strip Silence (ProjectStateSilence.cpp) -------------------------------------
    /** Whether the menu's clips hold one whose waveform is there. */
    bool canStripSilence (const juce::String& trackID, const juce::String& clipID) const;
    /** Opens the preview that cuts the silence out of the menu's clips. Clips that go
        together in a group folder are cut alike, where all of them are silent. */
    void showStripSilence (const juce::String& trackID, const juce::String& clipID);
    /** Set while the Strip Silence window is open. */
    const SilencePreview* silencePreview() const { return preview.has_value() ? &*preview : nullptr; }
    /** Another number for each preview: the window's sign to open anew. */
    int silencePreviewSerial() const { return previewSerial; }
    void setSilenceSettings (const SilenceSettings& settings);
    /** Closes the window; the clips were never changed. */
    void cancelStripSilence();
    /** OK: puts the pieces in place of the clips, as one undo step. They become
        the selection. The audio files are not changed. */
    void applyStripSilence();
    /** The values last confirmed. */
    static SilenceSettings rememberedSilenceSettings();

    // Automatic fades -----------------------------------------------------------------
    /** Length and shape of the fades added from now on (saved with the project). */
    const ClipFadeSettings& fadeSettings() const { return doc.fadeSettings; }
    void setFadeSettings (const ClipFadeSettings& settings);

    /** Clips whose start or end is being dragged: their lanes show plain waveforms
        meanwhile, as while a clip is moved. */
    const std::set<juce::String>& trimmedClipIDs() const { return trimmedClips; }

    void locateClipFile (const juce::String& trackID, const juce::String& clipID);

    /** A WAV dropped on a lane: copied (or converted to 24-bit at the current rate) into Recordings. */
    void importAudioFile (const juce::File& file, const juce::String& trackID);
    /** The same without dialogs or selection (external control): one undo step. */
    juce::Result importAudioClip (const juce::File& file, const juce::String& trackID, double startTime, juce::String& clipID);
    /** The clips' gains so the loudest sample of them reaches 0 dBFS, their balance
        kept (FolderGroup::normalizeGains; inside beginClipEdit / endClipEdit). */
    void normalizeClips (const std::vector<FolderGroup::ClipRef>& clips);
    /** One clip's audio reversed into a new file (inside beginClipEdit / endClipEdit). */
    juce::Result reverseClip (const juce::String& trackID, ClipDocument& clip);

    // Dragging clips (one or several selected) -----------------------------------
    void beginGroupDrag();
    void duplicateSelectedClipsInPlace();     // Alt-drag
    void updateGroupDrag (double delta);
    /** Whether a drag of the selected clips stays in their lanes: clips in a group folder move in time only. */
    bool isSelectionFixedToLanes() const;
    bool canMoveSelectedClips (int trackDelta) const;
    void endGroupDrag (int trackDelta);
    void beginClipDragPreview();
    void updateClipDragPreview (double verticalOffset, int trackDelta);
    void endClipDragPreview();
    const std::optional<ClipDragPreview>& clipDragPreview() const { return dragPreview; }
    /** The clips layered in a lane; while dragged to another track they count where they will land. */
    std::vector<ClipDocument> layeringClips (const TrackDocument& track) const;

    /** A clip of a track, for the handle drags (trim, fades, gain, curves). */
    ClipDocument* clip (const juce::String& trackID, const juce::String& clipID);

    // Undo / redo of clip edits ---------------------------------------------------
    void beginClipEdit();
    /** Ends the edit begun by beginClipEdit (one undo step when anything changed),
        hands the clips to the engine and tells the views. Without syncEngine
        (the piano roll, when its clip did not change) the engine is left as it
        is, so notes sounding are not cut. */
    void endClipEdit (bool syncEngine = true);
    /** Between the two, as while a clip is dragged. */
    bool isEditingClips() const { return activeEdit.has_value(); }
    /** The same, keeping the hard cuts between clips of one set: they are wanted.
        keepingFadesOf: clips whose fades, or having none, were chosen in this edit. */
    void endClipEdit (bool syncEngine, const std::vector<std::set<juce::String>>& wantedSeams,
                      const std::set<juce::String>& keepingFadesOf = {});
    /** Edits taken back so far because their recordings could not be
        converted, or the user cancelled that. What such an edit made is gone. */
    int takenBackEditCount() const { return takenBackEdits; }
    bool canUndo() const;
    bool canRedo() const;
    void undo();
    void redo();
    /** How many undo steps there are (batch: whether its edits made one). */
    int undoStepCount() const { return (int) undoStack.size(); }
    /** The last two undo steps become one. */
    void joinLastUndoSteps()
    {
        if (undoStack.size() >= 2)
            undoStack.pop_back();
    }
    /** Above 0 while a batch of external commands runs: their edits stay in
        the batch's one undo step (endClipEdit keeps it open, recordClipEdit
        adds none). */
    int clipEditHoldDepth = 0;

    // Mixer (ProjectState.swift, ProjectState+MixerGroup.swift) -----------------------

    FXChannelDocument* fxChannel (const juce::String& id);
    void addFXChannel();
    void renameFXChannel (const juce::String& id, const juce::String& name);
    void confirmRemoveFXChannel (const juce::String& id);
    void removeFXChannel (const juce::String& id);
    void toggleFXMute (const juce::String& id);
    void toggleFXSolo (const juce::String& id);
    void setFXVolume (const juce::String& id, float volume);
    void setFXPan (const juce::String& id, float pan);
    /** The FX channels share one colour (the FX edge line's palette). */
    void setFXColor (ColorDocument color);
    void setMasterVolume (float volume);
    /** A track's send level to an FX channel (0 when it has none). */
    float sendLevel (const TrackDocument& track, const juce::String& fxChannelID) const;
    /** Sets a send: on when level > 0; a send is created only for a level above 0. */
    void setSend (const juce::String& trackID, const juce::String& fxChannelID, float level);

    /** The channels operated with the current track (⇧/Ctrl-clicked to it);
        empty again once another track is selected. */
    const std::set<juce::String>& mixerGroupTrackIDs() const;
    /** The current track itself or one ⇧/Ctrl-clicked to it. */
    bool isMixerTarget (const juce::String& trackID) const;
    /** A click on a mixer channel: with addToGroup (⇧ or Ctrl) it joins or
        leaves the group; otherwise it becomes current and the group is dropped. */
    void clickMixerChannel (const juce::String& trackID, bool addToGroup);
    /** Fader, pan and send of a track; the other targets follow (dB / amount
        kept apart) until endMixerGroupEdit. */
    void setMixerVolume (const juce::String& trackID, float volume);
    void setMixerPan (const juce::String& trackID, float pan);
    void setMixerSend (const juce::String& trackID, const juce::String& fxChannelID, float level);
    void endMixerGroupEdit();
    /** M and S of a track; the other targets take the same state. */
    void toggleMixerMute (const juce::String& trackID);
    void toggleMixerSolo (const juce::String& trackID);

    // Buses and output routing (ProjectStateRouting.cpp) -------------------------------

    std::vector<TrackDocument*> buses();
    /** Routing changes rebuild the graph: only while stopped. */
    bool canChangeRouting() const;
    void addBus();
    /** Asks first: it cannot be undone. Channels going to it go to MASTER. */
    void confirmDeleteBus (const juce::String& id);
    /** What the channel can send to: buses, and for an instrument output its
        own instrument track; never itself or anything that comes back to it. */
    std::vector<TrackDocument*> outputDestinations (const juce::String& trackID);
    /** nullopt: MASTER. */
    void setOutputDestination (const juce::String& trackID, const std::optional<juce::String>& destinationID);

    /** One of an instrument's output buses beyond its main one. */
    struct InstrumentOutputChoice
    {
        int index = 1;
        juce::String name;
        float defaultPan = 0.0f;
    };
    /** The instrument output channels of an instrument track. */
    std::vector<TrackDocument*> instrumentOutputs (const juce::String& parentID);
    /** The buses the track's instrument offers beyond its main one, once it is loaded. */
    std::vector<InstrumentOutputChoice> instrumentOutputBuses (const juce::String& trackID);
    /** How many of them there are (without their pans: cheap enough for every redraw). */
    int instrumentOutputBusCount (const juce::String& trackID) const;
    /** Hides or shows the track's output channels in the mixer; they keep sounding. */
    void toggleOutputChannelsHidden (const juce::String& parentID);
    void setInstrumentOutput (const juce::String& parentID, const InstrumentOutputChoice& bus, bool isOn);
    void setAllInstrumentOutputs (const juce::String& parentID, bool isOn);

    // Volume automation ([A]; ProjectState+VolumeAutomation.swift) ------------------
    // The owner is a track ID, or masterAutomationID for the master.

    static inline const juce::String masterAutomationID { "master" };
    bool isVolumeAutomationEnabled (const juce::String& ownerID) const;
    const std::vector<VolumeAutomationPoint>* volumeAutomation (const juce::String& ownerID) const;
    void toggleVolumeAutomation (const juce::String& ownerID);
    /** Adds a dot at time on the line (its shape kept); nullopt when one is already there. */
    std::optional<juce::String> addVolumeAutomationPoint (const juce::String& ownerID, double time);
    /** Bends the line from the dot to the next one (-1…1, 0 straight). */
    void setVolumeAutomationCurve (const juce::String& ownerID, const juce::String& pointID, double curve);
    /** From the line's right-click menu: the segment becomes straight again (one undo step). */
    void straightenVolumeAutomationCurve (const juce::String& ownerID, const juce::String& pointID);
    /** Moves a dot, kept between its neighbours. */
    void moveVolumeAutomationPoint (const juce::String& ownerID, const juce::String& pointID, double time, double level);
    void deleteVolumeAutomationPoint (const juce::String& ownerID, const juce::String& pointID);
    // Selected dots, all on one line: a track's or the master's.
    const std::set<juce::String>& selectedAutomationPoints() const { return automationSelection; }
    /** Selects one dot, or with toggle adds it or takes it out; a dot on another line than the selected ones is not
        added (nothing changes). Clips are deselected, so that the keys mean the dots (a time range stays with toggle);
        its track becomes the current one, as with a click on a clip. */
    void selectAutomationPoint (const juce::String& ownerID, const juce::String& pointID, bool toggle = false);
    /** Rubber band in the master's lane, which holds only dots (rect from the lane's top left, x in timeline pixels). */
    void beginMasterAutomationMarquee (bool additive);
    void updateMasterAutomationMarquee (juce::Rectangle<double> rect, double laneHeight);
    /** The master's lane was clicked after any track: copied dots are pasted there. */
    bool isMasterAutomationTarget() const { return masterTarget && masterTargetCurrentTrack == doc.selectedTrackId; }
    void setMasterAutomationTarget (bool isTarget);
    /** Starts dragging the selected dots; the caller has begun the edit. */
    void beginAutomationDrag (bool keepsTimeRange = false);
    /** Moves the selected dots by this much from where the drag began. In time they stop together at the first dot
        that is not selected (or the song's start); in level each stops at the top or bottom by itself. A dot at -inf
        stays silent (the end of a fade-out) unless it is the one dragged. */
    void dragAutomationSelection (const juce::String& draggedID, double timeOffset, double levelOffset);
    void endAutomationDrag();
    /** The dots alone, from a selected dot's menu; false when no dot is selected. */
    bool deleteSelectedAutomationPoints();
    /** Copies the selected dots, in place of any copied clips. */
    void copySelectedAutomationPoints();
    /** From a dot's menu: asks for the level in dB. */
    void enterVolumeAutomationLevel (const juce::String& ownerID, const juce::String& pointID);

    // Chord track (ProjectState+ChordTrack.swift; ProjectStateChordTrack.cpp) ------------
    // One per project, under the ruler; positions in quarter-note beats.

    const std::optional<ChordTrackDocument>& chordTrack() const { return doc.chordTrack; }
    /** Shortest chord at beat: one beat of the meter there with snap, else a sixteenth. */
    double chordMinimumLength (double beat) const;
    double snappedChordBeat (double beat) const;
    /** Shows the chord track, a new one when the project has none. */
    void showChordTrack();
    /** Takes the row away; its chords stay in the project. */
    void hideChordTrack();
    /** A new chord at beat: from the bar (or, without snap, the beat) it falls
        in, one bar long, shortened to the free space (start, length). nullopt
        when there is no room. */
    std::optional<std::pair<double, double>> chordSlot (double beat) const;
    /** One undo step. */
    std::optional<ChordEvent> addChord (double beat, const juce::String& name);
    /** Puts a chord exactly where asked (external control), cutting the span
        free. One undo step. */
    std::optional<ChordEvent> placeChord (double startBeat, double lengthBeats, const juce::String& name);
    /** Replaces a chord with the same ID (inside beginClipEdit / endClipEdit: drags). */
    void setChord (const ChordEvent& chord);
    void renameChord (const juce::String& id, const juce::String& name);
    void deleteChords (const std::set<juce::String>& ids);
    /** Delete key: removes the selected chords. False when none is selected. */
    bool deleteSelectedChords();
    const std::set<juce::String>& selectedChordIDs() const { return chordSelection; }
    void setChordSelection (std::set<juce::String> ids);
    void clearChordSelection();

    // Plug-ins (ProjectState.swift; ProjectStatePlugins.cpp) ---------------------------

    /** An insert list: a track's, an FX channel's or the master's (PluginChain). */
    struct PluginChain
    {
        enum class Kind { track, fx, master } kind = Kind::master;
        juce::String id;   // track or FX channel
        bool operator== (const PluginChain& other) const { return kind == other.kind && id == other.id; }
    };

    PluginCatalog& pluginCatalog() { return *catalog; }
    const std::vector<TrackPluginDescriptor>* plugins (const PluginChain& chain) const;
    /** Inserting, removing and moving plug-ins wait while playing or recording. */
    bool canEditPlugins() const;
    void insertPlugin (const TrackPluginDescriptor& available, const PluginChain& chain);
    void removePlugin (const juce::String& pluginID);
    /** ON / OFF (also while playing). */
    void togglePlugin (const juce::String& pluginID);
    /** A plug-in dropped on an insert list before beforePluginID (at the end
        when empty): moved within its own chain, copied with its settings to another. */
    void dropPlugin (const juce::String& pluginID, const juce::String& beforePluginID, const PluginChain& chain);
    bool isPluginUnavailable (const juce::String& pluginID) const;
    /** Opens the plug-in's window (MainDAWView sets onOpenPluginUI). */
    void openPluginUI (const juce::String& pluginID);
    std::function<void (const juce::String& pluginID)> onOpenPluginUI;
    /** External control: closes (hides) the plug-in's window, and whether it is shown (PluginWindows sets them). */
    std::function<void (const juce::String& pluginID)> onClosePluginUI;
    std::function<bool (const juce::String& pluginID)> isPluginUIOpen;
    /** Puts the loaded plug-ins' settings into the document (before a save or a copy). */
    void capturePluginStates();
    std::vector<PluginStateDocument> currentPluginStates() const;

    // Instruments and MIDI clips (ProjectStateMIDI.cpp) ---------------------------------

    /** Instruments are loaded and replaced only while stopped. */
    bool canChangeInstrument() const;
    /** Adds an instrument track playing instrument, armed so the keyboard plays
        it at once, and opens the instrument's window. With aboveRowID, above
        that row as addTrackAbove does. */
    void addInstrumentTrack (const TrackPluginDescriptor& instrument, const juce::String& aboveRowID = {});
    /** Replaces the track's instrument (nullopt: none); opens its window unless openWindow is false. */
    void setInstrument (const juce::String& trackID, const std::optional<TrackPluginDescriptor>& instrument, bool openWindow = true);
    void openInstrumentUI (const juce::String& trackID);
    /** "Vendor: Bass" → "Bass", "Piano 80 (0->2)" → "Piano 80". */
    static juce::String trackName (const TrackPluginDescriptor& instrument);
    /** File > Import MIDI File…: into the current track when it is an instrument track. */
    void chooseMIDIFileToImport();
    /** The first of the file's tracks goes into trackID (an instrument track);
        the others get new instrument tracks. */
    void importMIDIFile (const juce::File& file, const juce::String& trackID);

    /** File > Export MIDI Files by Track: one Standard MIDI File for each
        instrument track with something to play, like stems, in the "midi" folder
        of the project folder. Every file starts at the song's start. Muted clips
        and notes are left out; the tracks' M and S do not matter. */
    void exportMIDIFiles();

    MIDIRecordMode midiRecordMode() const;
    void setMIDIRecordMode (MIDIRecordMode mode);

    MIDIClipDocument* midiClip (const juce::String& trackID, const juce::String& clipID);
    /** Timeline ticks of seconds, on the beat grid while snapping. */
    juce::int64 snappedTick (double seconds) const;
    double secondsOfTick (juce::int64 tick) const;
    /** Starts moving the selected MIDI clips; with copy (Alt-drag) copies stay behind. */
    void beginMIDIClipDrag (bool copy);
    void updateMIDIClipDrag (juce::int64 deltaTicks);
    /** Ends the drag, moving the clips trackDelta instrument tracks down (up when negative). */
    void endMIDIClipDrag (int trackDelta);
    /** Edge drags (inside beginClipEdit / endClipEdit). */
    void trimMIDIClipStart (const juce::String& trackID, const juce::String& clipID, juce::int64 tick);
    void trimMIDIClipEnd (const juce::String& trackID, const juce::String& clipID, juce::int64 tick);
    void toggleMuteMIDIClips (const juce::String& trackID, const juce::String& clipID);
    /** Double-click on an empty part of an instrument lane: a new empty clip, one bar
        long, from the start of the bar at time (as a MIDI recording starts one),
        selected and opened in the piano roll. One undo step. */
    void createMIDIClip (const juce::String& trackID, double time);
    /** Double-click outside the open clip in the piano roll: the track's clip at tick
        (timeline ticks) opens there; with none, a new one as createMIDIClip makes. */
    void openOrCreateMIDIClip (const juce::String& trackID, juce::int64 tick);
    void createMIDIClipAtTick (const juce::String& trackID, juce::int64 tick);
    void duplicateMIDIClips (const juce::String& trackID, const juce::String& clipID);
    void splitMIDIClips (const juce::String& trackID, const juce::String& clipID);
    void deleteMIDIClips (const juce::String& trackID, const juce::String& clipID);
    bool canMergeMIDIClips() const;
    void mergeSelectedMIDIClips();   // Ctrl+J
    /** Explains the command and asks, warns of a pedal held for long, then writes
        the sustain pedal of the selected clips into their notes (one undo step). */
    void applySustainToNotes (const juce::String& trackID, const juce::String& clipID);
    std::optional<SustainConversion> sustainConversion() const;
    void applySustainConversion (const SustainConversion& conversion);
    /** The layer order of MIDI clips decides what is drawn on top and clicked;
        overlapping MIDI clips all sound. As for audio clips otherwise. */
    bool canBringMIDIClipsToTop (const juce::String& clipID) const;
    void bringMIDIClipsToTop (const juce::String& trackID, const juce::String& clipID);
    void bringHiddenMIDIClipToTop (const juce::String& trackID, const juce::String& clipID);

    // Piano roll (the bottom panel's second tab) ----------------------------------------
    enum class BottomPanel { mixer, pianoRoll };
    BottomPanel bottomPanel() const { return panel; }
    void setBottomPanel (BottomPanel newPanel);
    PianoRollController& pianoRoll() { return *pianoRollController; }
    /** A double-click on a selected MIDI clip: edits it in the piano roll and shows the panel. */
    void openPianoRoll (const juce::String& trackID, const juce::String& clipID);
    /** The bottom panel unfolds (MixerView sets it). */
    std::function<void()> onBottomPanelOpenRequest;
    /** The arranger's timeline width in pixels (the piano roll's "follow" shows the same span). */
    double timelineViewportWidth = 0.0;

    // Master export (phase 8, ProjectState+export in the Mac version) --------------------
    struct MasterExport
    {
        ExportSettings settings;       // as chosen in the dialog
        juce::String baseName;         // the file name without extension
        bool exporting = false, converting = false, completed = false;
        /** Exporting, but waiting for MyDAW's own instruments to read their sounds. */
        bool loadingInstruments = false;
        double progress = 0.0;         // 0…1 of the current stage
        juce::String error;            // the last failure, worded
    };
    MasterExport& masterExport() { return exportState; }
    /** File > Export Master Mix…: prepares the dialog; false while playing. */
    bool beginMasterExportDialog();
    /** The punch range while P is on, else the song flags, else 0 to the end of the last clip. */
    std::pair<double, double> masterExportDefaultRange() const;
    /** Where the last clip ends, audio or MIDI. */
    double audioContentEndTime() const;
    /** The folder the export goes to. */
    juce::File masterExportFolder() const;
    void chooseMasterExportFolder (std::function<void()> chosen);
    /** Renders [start, end) of the master and converts it (asks before replacing a file). */
    void exportMasterMix (double start, double end);
    /** Ends the export, at once as a rule. When a plug-in is slow to return, it
        ends a little later: isExportCancelling() until then. */
    void cancelMasterExport();
    bool isExportCancelling() const { return exportCancelled; }
    /** A cancelled export whose plug-in has not returned for 10 s: as a rule
        only the end of the process ends it. */
    bool isExportRenderHung() const;
    /** For how long a plug-in has kept the export waiting (0: it goes on). */
    double exportStallSeconds() const;
    /** The export has to end, but a plug-in has not returned yet. */
    std::function<void()> onExportEndAwaited;
    /** Above this, controls that reach the engine could freeze MyDAW. */
    static constexpr double exportStallLimit = 0.3;
    /** Before anything is taken down on quitting: false when a plug-in hangs in
        the export's render. The process must then end as it is. */
    bool endExportForQuit();
    /** Told when the export's state or progress changes (the dialog). */
    std::function<void()> onMasterExportChanged;

    // Recording files (phase 8; ProjectStateFiles.cpp) ------------------------------------
    /** A project is open, nothing plays, records, exports or is being optimized. */
    bool canManageRecordings() const;
    bool isOptimizingRecordings() const { return optimization != nullptr; }
    /** File > Move Unused Recordings to Unused Folder: saves first, then moves
        the WAV files in Recordings no clip, clipboard entry or other project
        in the folder uses into Recordings\Unused and lists them. */
    void moveUnusedRecordings();
    /** File > Optimize Recordings to Minimum Size: one file per clip holding
        only what it plays, converted down as chosen; the replaced files go to
        Recordings\Unused. Not done when other projects share the folder. */
    void optimizeRecordings();

    // External control (ProjectState+Control.swift; ProjectStateControl.cpp) ----------------
    // Versions of the UI's operations with the target given, no dialogs, no
    // window opened, and the user's current track and selection kept.

    /** Adds a track before the arranger track beforeTrackID (in its folder),
        at the end of folderID, or at the very end; returns its ID. */
    juce::String controlAddTrack (bool instrumentTrack, const juce::String& name, bool stereo,
                                  const std::optional<TrackPluginDescriptor>& instrument,
                                  const juce::String& beforeTrackID, const juce::String& folderID);
    /** Adds a folder before the row beforeRowID (the end when empty); its ID, empty when that row is in a folder. */
    juce::String controlAddFolder (const juce::String& name, const juce::String& beforeRowID);
    /** The copy duplicateTrack / duplicateFolder adds; its ID (empty when none was added). */
    juce::String controlDuplicateRow (const juce::String& id, bool withoutTakes = false);
    /** The row right after the folder's last track (empty at the end), leaving
        out a track and its takes that lie there. */
    juce::String rowAfterFolder (const juce::String& folderID, const juce::String& exceptTrackID = {}) const;
    /** Starts a master export to destination without dialogs (an existing file is replaced);
        an error text when it could not start. Follow it with masterExport(). */
    juce::String controlExportMasterMix (double start, double end, const ExportSettings& settings, const juce::File& destination);
    AudioDeviceService& deviceService() { return audio; }
    /** A fader or pan of one channel only (no mixer group). */
    void controlSetVolume (const juce::String& trackID, float volume);
    void controlSetPan (const juce::String& trackID, float pan);

    /** Shows message in an alert window (presentProjectError). */
    static void presentError (const juce::String& message);

    /** Clip paths: relative to the project folder with "/" separators when
        inside it, else the full path (relativePath / resolveClipURL). */
    static juce::String relativePath (const juce::File& file, const juce::File& folder);
    static juce::File resolvePath (const juce::String& path, const juce::File& folder);

    /** A clip that has seen no tempo change yet was recorded at the song's tempos, where it is. */
    static ClipTempo recordedTempo (const ClipDocument& clip, const TempoMap& map);

private:
    AudioDeviceService& audio;
    RecentProjects& recentProjects;
    std::unique_ptr<PluginCatalog> catalog;   // before the engine, which uses it
    std::unique_ptr<AudioEngine> audioEngine;
    ProjectDocument doc;
    juce::File currentProjectFile;
    bool projectOpen = false;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String confirmation;
    int confirmationGeneration = 0;

    void showSaveConfirmation();
    /** Shows a message over the window for a moment, without stopping work. */
    void showBriefMessage (const juce::String& message, int milliseconds);

    std::unique_ptr<AutosaveController> autosave;
    SessionLog session;
    /** What an abnormal end left, until the user has answered the report. */
    std::optional<SessionRecord> pendingRecovery;
    /** A file opened meanwhile, to be opened after the answer. */
    juce::File fileToOpenAfterRecovery;
    juce::Component::SafePointer<juce::Component> recoveryReport;
    /** When a project being opened counts as open (updateSessionActivity). */
    std::optional<double> sessionSettlesAt;
    void showRecoveryReportWhenReady();
    void finishRecovery (const RecoveryPlan& plan, RecoveryPlan::Choice choice);
    /** Opens a project file the user chose, asking first about an autosave. */
    void openFile (const juce::File& file);
    void openProjectFile (const juce::File& file, const std::optional<juce::File>& autosaveFile);
    /** Asks whether to open an autosave of project; then runs open. */
    void confirmOpeningAutosave (const juce::File& project, juce::Time date, std::function<void()> open);
    void useMovedRecordings();
    bool loadProject (const juce::File& file, const std::optional<juce::File>& autosave, bool acceptsNewerVersion);
    /** The files the clips of the folder's other projects need; nullopt when
        one cannot be read (failed: its name, reason: why). */
    std::optional<std::vector<juce::File>> filesOfOtherProjects (juce::String* failed = nullptr, juce::String* reason = nullptr) const;
    juce::File panelStartDirectory() const;
    void moveProjectTo (const juce::File& newProjectFile);
    void addRecordedTakes (std::vector<RecordedTake> takes);

    // Phase 3 state.
    struct ClipboardClip
    {
        ClipDocument clip;
        double timeOffset = 0.0;
        int trackOffset = 0;
        std::optional<FolderGroup::ClipboardPlace> groupPlace;   // nullopt when it was not in a group folder
    };
    struct EditSnapshot
    {
        std::map<juce::String, std::vector<ClipDocument>> clips;
        std::map<juce::String, std::set<juce::String>> selection;
        std::map<juce::String, std::vector<MIDIClipDocument>> midiClips;
        std::map<juce::String, std::vector<VolumeAutomationPoint>> automation;
        std::vector<VolumeAutomationPoint> masterAutomation;
        std::optional<std::vector<ChordEvent>> chords;   // nullopt when there was no chord track
        TempoMap tempoMap;
        /** Set when the step changed the tempo map: only then does undoing it
            bring the old one back (a tempo typed in the transport bar is not
            undone by undoing an edit from before it). */
        bool restoresTempoMap = false;
    };
    std::map<juce::String, std::set<juce::String>> clipSelection;
    std::optional<TimeSelection> timeRange;
    std::optional<std::pair<double, int>> timeAnchor;   // time, index in visibleTrackIDs
    std::optional<juce::Rectangle<double>> marquee;
    std::map<juce::String, std::set<juce::String>> marqueeBase;
    std::vector<ClipboardClip> clipboard;
    std::map<juce::String, double> groupDragStarts;
    /** The copies an Alt-drag left in place, audio and MIDI. They are taken away
        again when the drag ends where it began. */
    std::set<juce::String> dragCopyIDs;
    std::optional<ClipDragPreview> dragPreview;
    std::optional<FolderGroup::HandleEdit> clipHandleEdit;   // the drag of a clip handle in progress
    std::set<juce::String> trimmedClips;
    std::optional<SilencePreview> preview;
    int previewSerial = 0;
    std::shared_ptr<ClipPitchEditor> pitchEditor;
    int pitchEditorSerial = 0, pitchSearch = 0;
    bool isApplyingClipPitch = false;   // its own edits do not close the window
    /** The clips of the window that are still there, in its sets. */
    std::vector<std::vector<FolderGroup::ClipRef>> clipPitchTargets() const;
    /** In the background, and only for one clip, or clips that go together. */
    void findPresentPitch();
    std::vector<EditSnapshot> undoStack, redoStack;
    std::optional<EditSnapshot> activeEdit;
    std::set<juce::String> chordSelection;

    EditSnapshot makeSnapshot() const;
    /** Hands the repeated range to the engine. */
    void applyRepeatRange (bool entering);
    void restoreSnapshot (const EditSnapshot& snapshot);
    static bool sameContent (const EditSnapshot& a, const EditSnapshot& b);
    void recordClipEdit();                 // pushes the current state as one undo step

    void keepOnBeats (const TempoMap& old, const TempoMap& newMap);
    /** The playhead and the left edge of the screen stay at their bar and beat. */
    void keepView (const TempoMap& old, const TempoMap& newMap);
    /** In a song whose tempo changes, a clip's place says what tempo it was
        recorded at: noted before an edit can move it. */
    void noteRecordedTempos();
    struct StretchResult
    {
        bool ok = true, cancelled = false;
        bool changed = false;   // a clip plays another file now
        juce::String error;
    };
    /** Gives every following clip the copy for the song's tempo where it now is,
        and every clip with a changed pitch or edits of an ARA plug-in one with
        those. Its start stays where it is; its end and fades keep their place in the
        recording. When it fails, no clip is changed. */
    StretchResult refreshStretchedClips();
    /** ClipStretcher::run, with what the views show made safe to draw meanwhile. */
    ClipStretcher::Outcome makeStretchedFiles (const std::vector<StretchJob>& jobs, const std::vector<ARARenderJob>& edited = {});
    double recordingSampleRate (const juce::File& file);
    std::map<juce::String, double> recordingSampleRates;
    int takenBackEdits = 0;
    /** Makes copies that are gone again (a deleted Stretched folder), as they were. */
    void restoreMissingStretchedFiles();
    /** After a project is opened: clips edited in ARA plug-ins whose sound is
        missing get it back, or play the recording, which the user is told. */
    void settleARAClips();
    /** The plug-in was looked for before the scan had ended. */
    bool settlesARAWhenScanned = false;
    void settleARAWhenIdle();
    /** Deletes converted copies no project here plays: they are made again when needed. */
    void deleteUnusedStretchedFiles (const std::vector<juce::File>& others);
    void resetHistory();
    /** After a command changed clips: engine and views follow. */
    void clipsChanged();
    void loadSelectionFromDocument();
    void storeSelectionInDocument();
    std::vector<std::pair<juce::String, juce::String>> selectedAudioClips() const;
    std::optional<int> trackIndexNearestY (double y) const;
    void editTimeSelection (const std::function<void (TrackDocument&, const TimeSelection&)>& edit);
    /** The time range in ticks (start, end). */
    std::pair<juce::int64, juce::int64> ticksOf (const TimeSelection& selection) const;
    void editMenuTargets (const juce::String& trackID, const juce::String& clipID,
                          const std::function<void (const juce::String& trackID, ClipDocument&)>& edit);
    void releaseSelectionOfHiddenTracks();
    /** The clicked clip by track: in a group folder the clips that go with it are raised the same way. */
    std::function<juce::String (const juce::String& trackID)> clickedClips (const juce::String& trackID, const juce::String& clipID) const;

    void applyRows (const std::vector<Row>& rows);
    /** rows with each instrument output and each take right after its track (rowsWithChildTracksInPlace). */
    std::vector<Row> withChildTracksInPlace (const std::vector<Row>& rows);
    void insertTakes (std::vector<TrackDocument> takes, const juce::String& trackID);
    /** S of a take, and of those with its number in a group folder. */
    void setTakeSolo (const juce::String& takeID, bool isSoloed);
    /** One clip that sounds as [start, end) of the track or take does: an unedited
        part of one clip plays from the same file, anything else is written to a
        new one (madeFile) in the Recordings folder. */
    juce::Result makeClip (const TrackDocument& source, double start, double end, const juce::String& name, const juce::String& prefix,
                           ClipDocument& clip, juce::File& madeFile);
    /** One clip over the span that sounds as clips of the track do. */
    juce::Result filledClip (const std::vector<ClipDocument>& clips, const TrackDocument& track, double start, double end,
                             ClipDocument& clip, juce::File& madeFile);
    /** An audio track that has just come into a group (moved or new) gets the R and
        I of the group's other tracks, and empty takes with the numbers they have. */
    void matchToGroup (const juce::String& trackID);
    bool reaches (const TrackDocument& start, const juce::String& trackID);
    void addInstrumentOutputs (const std::vector<InstrumentOutputChoice>& outputBuses, const juce::String& parentID);
    /** All of the track's output channels, or the one of busIndex. */
    void removeInstrumentOutputs (const juce::String& parentID, std::optional<int> busIndex);
    int endOfFolderIndex (const std::vector<Row>& rows, const juce::String& folderID) const;
    std::pair<int, juce::String> newTrackPlace() const;   // row index, folder ID
    struct NewTrack
    {
        bool instrumentTrack = false;
        juce::String name;   // empty: "Audio N" / "Instrument N"
        bool armed = false;
        std::optional<TrackPluginDescriptor> instrument;
    };
    /** Adds a track at the row index (in folderID, if any), makes it current; returns its ID. */
    juce::String insertNewTrack (int rowIndex, const juce::String& folderID, const NewTrack& options);
    juce::String insertNewTrack (int rowIndex, const juce::String& folderID) { return insertNewTrack (rowIndex, folderID, NewTrack {}); }
    void insertNewFolder (int rowIndex);
    /** withoutTakes: the track has takes that its copy does not get. */
    TrackDocument makeTrackCopy (const TrackDocument& track, std::set<juce::String>& takenNames, const std::optional<juce::String>& folderID,
                                 bool withoutTakes) const;
    /** Copies of a track's takes, with their clips, for its copy. */
    std::vector<TrackDocument> makeTakeCopies (const juce::String& trackID, const TrackDocument& trackCopy) const;
    /** Asks before a deletion that cannot be undone; Return and Escape both cancel. */
    static void confirmDeletion (const juce::String& name, const juce::String& detail, std::function<void()> onDelete);
    // Phase 4 state.
    struct MixerGroupEdit
    {
        int control = 0;           // 0 volume, 1 pan, 2 send
        juce::String fxChannelID;  // send only
        juce::String trackID;
        double base = 0.0;
        std::map<juce::String, double> others;
    };
    mutable std::set<juce::String> mixerGroup;
    mutable std::optional<juce::String> mixerGroupSelection;   // the current track the group belongs to
    std::optional<MixerGroupEdit> mixerGroupEdit;
    const MixerGroupEdit& groupEdit (int control, const juce::String& fxChannelID, const TrackDocument& track,
                                     const std::function<double (const TrackDocument&)>& value);
    std::vector<TrackDocument*> mixerFollowers (const TrackDocument& track);
    /** After M / S of tracks or FX channels. */
    void updateMixerAfterControlChange();
    std::vector<VolumeAutomationPoint>* volumeAutomationPoints (const juce::String& ownerID);
    void automationChanged();

    // Selected automation dots (AutomationSelection on the Mac).
    struct AutomationLine
    {
        std::optional<int> trackOffset;   // below the top track copied (with clips: counted as theirs); nullopt for the master's line
        std::vector<VolumeAutomationPoint> points;
    };
    struct AutomationClipboard
    {
        double origin = 0.0;   // the time that lands on the playhead: the first dot's, or the copied block's start
        std::vector<AutomationLine> lines;
    };
    std::set<juce::String> automationSelection, automationMarqueeBase;
    std::vector<std::pair<juce::String, std::vector<VolumeAutomationPoint>>> automationDragStarts;
    std::optional<AutomationClipboard> automationClipboard;   // alone, or along with copied clips
    bool masterTarget = false;
    std::optional<juce::String> masterTargetCurrentTrack;     // the current track then: choosing another ends it
    /** The lines in view, whose dots can be selected. */
    std::vector<juce::String> shownAutomationOwners() const;
    /** The line the selected dots are on; nullopt when none in view is selected. */
    std::optional<juce::String> automationSelectionOwner() const;
    /** Adds dots of one line; not while dots of another line are selected. */
    void addToAutomationSelection (const juce::String& ownerID, const std::vector<juce::String>& pointIDs);
    std::vector<juce::String> automationPointsIn (const juce::String& ownerID, juce::Rectangle<double> rect, double laneHeight) const;
    /** Whether Copy and Cut mean the dots alone. */
    bool copiesAutomationPoints() const;
    /** Puts the selected dots on the clipboard along with the clips just copied, whose block starts at origin on the
        visible track topIndex. */
    void copyAutomationPointsWithClips (double origin, int topIndex);
    /** Puts the copied dots on their lines, within the caller's edit; returns the new dots. */
    std::set<juce::String> insertCopiedAutomationPoints();
    /** Takes the selected dots away, within the caller's edit. */
    void removeSelectedAutomationPoints();
    /** Index in lanes of the track a paste starts on. */
    int pasteBaseIndex (const std::vector<juce::String>& lanes) const;
    /** The tracks dots can be pasted on: takes have no line. */
    std::vector<juce::String> automationPasteLanes() const;
    /** Where each copied line would go: one line to the current track, or to the master when that was clicked last;
        several to the current track and those below it, the master's own to the master. Lines whose [A] is off take nothing. */
    std::vector<std::pair<juce::String, const AutomationLine*>> automationPasteTargets() const;
    void pasteAutomationPoints();
    void clearClipSelection (bool keepsTimeRange = false);

    // Phase 5.
    std::vector<TrackPluginDescriptor>* pluginList (const PluginChain& chain);
    std::optional<PluginChain> chainContaining (const juce::String& pluginID) const;

    // Phase 7: MIDI clips.
    struct MIDIClipboardClip
    {
        MIDIClipDocument clip;
        juce::int64 tickOffset = 0;
        int trackOffset = 0;
    };
    std::vector<MIDIClipboardClip> midiClipboard;
    std::map<juce::String, juce::int64> midiDragStarts;
    /** The selected MIDI clips, as (track, clip) in track order. */
    std::vector<std::pair<juce::String, juce::String>> selectedMIDIClips() const;
    std::vector<std::pair<juce::String, juce::String>> midiMenuTargets (const juce::String& trackID, const juce::String& clipID);
    void splitMIDIClipsAt (const std::vector<std::pair<juce::String, juce::String>>& targets, juce::int64 tick);
    void copySelectedMIDIClips();
    void pasteMIDIClipboard (const std::vector<juce::String>& lanes, int baseIndex);
    void removeSelectedMIDIClips();

    // MIDI recording.
    std::vector<MIDIRecordingTake> midiTakes;
    std::unique_ptr<juce::Timer> midiTakeTimer;
    bool recordingUndoStepTaken = false;
    void beginMIDIRecording (const std::vector<juce::String>& trackIDs);
    void drainMIDIRecording();
    void finishMIDIRecording (double stopTime);

    // Piano roll.
    std::unique_ptr<PianoRollController> pianoRollController;
    BottomPanel panel = BottomPanel::mixer;

    // Master export.
    MasterExport exportState;
    juce::File exportStateProject;              // the project exportState.settings belong to
    std::optional<juce::File> exportFolderOverride;
    juce::File exportCapture, exportDestination;
    double exportStart = 0.0, exportEnd = 0.0;
    bool exportInRealTime = false;
    double exportReadyMs = 0.0;         // when the instruments have the song (isExportWaitingForTempos)
    double exportDeadlineMs = 0.0;      // of the instruments' sounds, then of a real-time capture
    std::unique_ptr<juce::Timer> exportTimer;
    std::unique_ptr<juce::Thread> exportConversion;   // the conversion of the capture
    std::atomic<double> conversionProgress { 0.0 };
    double exportScrollTime = 0.0;      // the view before the export
    bool exportFromControl = false;     // started by export.mix: no dialog is open
    bool interruptControlExport();
    void restoreViewAfterExport();
    void shutDownMasterExport();
    bool exportCancelled = false;       // the render was asked to end, but has not yet
    double exportCancelledMs = 0.0;     // since when
    void awaitExportEnd (double since);
    /** The plug-ins' settings when an offline render started: one that hangs
        there may never answer when asked for them. */
    std::optional<std::vector<PluginStateDocument>> exportPluginStates;
    static constexpr double exportEndTimeout = 10.0;   // seconds, as on the Mac
    bool endMasterCapture (double seconds);
    void startMasterExport (double start, double end, const juce::File& destination);
    bool isExportWaitingForTempos();
    void beginMasterCapture();
    void pollMasterExport();
    void finishMasterExport (bool ok, const juce::String& error, bool cancelled);
    void masterExportChanged();

    // Recording files. A shared_ptr: the type is complete only in ProjectStateFiles.cpp.
    struct RecordingOptimization;
    std::shared_ptr<RecordingOptimization> optimization;   // while its files are written
    void finishMoveUnusedRecordings();
    void startOptimizingRecordings (bool reducesSampleRate, bool reducesBitDepth, bool reducesChannels);
    void finishOptimizingRecordings (bool ok, const juce::String& error);
    void shutDownRecordingOptimization();

    JUCE_DECLARE_WEAK_REFERENCEABLE (ProjectState)
    JUCE_DECLARE_NON_COPYABLE (ProjectState)
};
} // namespace mydaw
