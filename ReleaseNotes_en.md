# MyDAW for Windows Release Notes

[日本語](ReleaseNotes_jp.md)

Download: [Releases](https://github.com/ToshiSoftware/MyDAW-Windows/releases) (`MyDAW-<version>-Setup.exe`) · Mac version: [MyDAW](https://github.com/ToshiSoftware/MyDAW)

## Changes in 6.3 (Latest)

Released: 2027-01-02

- **Copy and paste the dots** of pitch bend and control changes in the piano roll's lower lane (Ctrl+C, Ctrl+X, Ctrl+V). The first dot lands on the playhead.
- Added **swing to the quantize**: Quantize Swing sets how late the off-beats fall (0% straight, 33% a triplet feel, 50% dotted).
- The default velocity and the quantize strength and swing in the piano roll's left panel now have **sliders**.
- The **chord track can be shown over the piano roll** and edited there. It is always the same as the one in the track view.
- Added a button to the piano roll that shows **notes outside the chord in red**.
- The piano roll's Snap to Grid button is now **orange** while on, like the snap button in the transport bar.
- The piano roll's Qtz button is now orange whenever there are notes to quantize.
- **MIDI clips now work like audio clips**: drag the upper half to move the clip, the lower half to select a time range. Ctrl+T then splits at both ends of the range, and the range can be deleted, copied and so on.
- Where clips overlap, the **left and right edges of the lower clip can now be dragged** even where they lie under the upper one. MIDI clips work the same way.

## Changes in 6.2

Released: 2027-01-02

- **Instruments that take the tempo through ARA**, such as singing synthesizers, now follow MyDAW's tempo and time signature automatically, including changes during the song and gradual ones. The ARA plug-in (VST3) of the same product has to be installed as well. A tempo entered in the instrument is replaced.
- Fixed 44.1 kHz and 88.2 kHz being shown as "44 kHz" and "88 kHz" in Settings and the transport bar.
- Dragging the start or end of a clip where it was split now **moves the neighbouring clip's edge with it**, without adding a fade. If there is a fade at the cut, or the volumes differ, only the dragged edge moves.
- When the volume of only one piece of a split clip is changed, the cut now becomes a **crossfade** automatically, so the level no longer jumps.
- When a plug-in stops responding and the export cannot be cancelled, MyDAW now offers to **save the project and restart**. Before, it could freeze without a chance to save.
- When Repeat is on while recording, its button and the range on the ruler are now shown in gray, as recordings do not repeat.

## Changes in 6.1

Released: 2026-12-31

- The **pitch of an audio clip can be changed** without changing its length, in semitones and cents (hundredths of a semitone): Change Pitch… in the right-click menu. Use it to correct notes that are slightly out of tune. The character of a voice can be kept. The recorded files are not changed.
- Audio clips can be **opened in Melodyne to correct the pitch note by note** (ARA support): Edit with ARA in the right-click menu. This needs the VST3 version of Melodyne, sold separately. The edits are saved with the project and the recorded files are not changed. It can be turned off in Settings.
- Added **repeat playback**: the Repeat button to the left of Play plays a range again and again without a gap. It uses the same range as the punch-in, so turning one on turns the other off. Recordings and exports do not repeat.
- Right-click a selected range to choose **Repeat This Range** or **Punch This Range**.
- The range on the ruler shows "PUNCH" only while punch is on, and "REPEAT" only while repeat is on.
- The **Snap button blinks** while the mouse moves something on the beats, such as a clip or a range selection.
- Fixed the Delete key in a plug-in or other window sometimes deleting the selected clips.

**Opening in an older MyDAW**: a project with clips whose pitch was changed gives a warning in MyDAW 6.0 (earlier versions may give none). If you edit it there anyway, the pitch may go back or the sound may shift. The same goes for projects with clips edited in Melodyne; saving one in an older MyDAW loses those edits.

## Changes in 6.0

Released: 2026-12-30

- The **tempo and time signature can change during the song**. Choose Show Tempo Track in the + menu to see them under the ruler. Gradual changes (rit., accel.) are possible.
- When the tempo changes, recorded audio clips are **stretched to follow it** at the same pitch. This can be turned off for each clip in its right-click menu. The recorded files are not changed.
- When the tempo changes, audio clips and automation now move with their bars.
- The chord track is now **shown or hidden** instead of deleted. Hiding it keeps its chords.
- MIDI files are read and written with their tempo and time signature changes.
- Importing a MIDI file can be undone with Ctrl+Z.
- Copying a range of a take to the track now **places the take's clips as they are** instead of making one clip of them. The copy stays the same as the take when the tempo changes. Only clips are copied, not the silence around or between them.
- In dialogs, the button that the Enter key presses is now **shown in blue**. When you are asked whether to delete a track or the like, Enter now cancels instead of deleting.
- **Drag the lower half of an audio clip's waveform to select a range**, and the upper half to move the clip. A range cut out with Ctrl+T goes to the top layer.
- **Fades are added automatically** where the sound would break off when a clip is moved onto another one, moved away or deleted. Set their length and shape with Fade Shape Settings… in the right-click menu. Fades that are already there are not changed.
- Where overlapping clips crossfade, **one waveform shows what is heard**. While a clip or one of its edges is dragged, the plain waveform is shown without fades.
- The **highest horizontal zoom is now 16 times higher** (Ctrl + mouse wheel or the magnifier buttons).
- **Strip Silence…** in a clip's right-click menu now shows the result on screen while you move the sliders for threshold, minimum silence, fade time and fade curve. OK applies it.
- **R, M, S and I are now to the right of the track name** in the track header, so they can be pressed even at the smallest track height. TAKE and Mono / Stereo moved to the row below.
- Dragging the lower half of a waveform now **starts the range selection at once**, and very short ranges can be selected at high zoom.
- Fixed Ctrl+T on a range shorter than 20 ms removing that part of the audio, or not cutting at all. Clips can now be as short as 0.1 ms.
- A clip being moved now goes sideways only while the mouse pointer is within its own track.
- Where clips overlap, the lower clip's fade can now be changed too.
- Fixed: at high zoom, waveforms could keep flickering when clips using the same recording were side by side.
- The keys for changing the waveform height with the mouse wheel are now **Ctrl+Shift** instead of Alt+Shift.
- The chat's text size can be changed with Ctrl+-, Ctrl+= and Ctrl+0 (normal size).
- **Note**: MyDAW 5.6 and earlier do not read tempo and time signature changes during the song, and saving there loses them.

## Changes in 5.6

Released: 2026-12-30

- **MIDI files can be exported**, one for each instrument track (File → Export MIDI Files by Track). They are saved in the `midi` folder of the project folder.
- The piano roll's lower lane has a **Sustain** tab, and can show and edit other MIDI controls (CC) such as expression. Choose them with the three lines at the left end of the tabs. Controls found in the track get a tab marked ＊ by themselves.
- Added a **MIDI monitor**, a list of the MIDI messages coming from keyboards and other devices. Open it by clicking "MIDI:" in the status bar or from the Window menu.
- Piano roll: move notes with ← →, duplicate them with Ctrl+D, **Quantize Strength** and **Legato**.
- Added **Apply Sustain to Notes…** to a MIDI clip's right-click menu. It turns the effect of the sustain pedal into note lengths and deletes the sustain control.
- In the piano roll's velocity lane, drag a frame with the arrow tool to select the notes whose velocity dot is inside. Drag the dot of a selected note to change all the selected velocities in proportion. Use the pencil tool to set velocities by dragging.
- In the piano roll's pitch bend and CC graphs, drag a frame with the arrow tool to select dots, then move them together sideways (time) or up and down (value). ← → and Delete work on them too.
- The pitch bend and CC lanes show the graphs of the track's other clips in grey, and what a clip's trimmed edges hide as a faint dashed line (not editable there).

## Changes in 5.5

Released: 2026-12-29

- Added **autosave**. While a project is open, its project file is saved at a set interval in the `autosave` folder. The interval (1–60 minutes, 5 at first) and the number of files kept (5–99, 20 at first) can be changed in the settings. Nothing is saved during playback and recording; MyDAW saves after you stop. Your own project file does not change.
- When MyDAW did not quit normally, the next launch reports it and can **restore** the project from the last autosave, or open it as you last saved it.
- Opening a file in the `autosave` folder opens the original project as it was at that time, to go back to an earlier state.
- When the audio device did not have the input a track was set to (a project made with a larger interface, for example), MyDAW recorded input 1 without saying so. Such an input is now shown in red with a warning mark, and recording does not start but tells you which tracks need another input. The setting is kept, so it works again with the original device. Input monitoring no longer plays input 1 in its place either.
- The input channel menu now also shows the name the ASIO driver gives an input ("Input 3 - Virtual in 1", for example), so that virtual inputs, which record the sound of the PC, can be told from the jacks.
- The input, Mono/Stereo and + (Add Take) buttons of a track armed for recording (R) are no longer tinted red, so the red of a missing input is easier to tell.

## Changes in 5.4

Released: 2026-12-28

- A folder can be made a **group**, to record and edit tracks recorded with several microphones, such as drums, together. Turn on the folder's G button, and what you do to one of its audio tracks happens to all of them: making and recording takes, moving, splitting, fading and changing the volume of clips, range edits, and copying to the track. Volume, pan, M, S and effects stay per track. Tracks and takes in a group have a green square before their names.
- If the clips do not start and end together when a group is made, they are filled with silence to the same length (the original recordings are not changed).
- The right-click menus have “Duplicate Track Without Takes” and “Duplicate Folder Without Takes”. Tracks with takes cannot be made a group, so use such copies for that.
- The AI can turn groups on and off, duplicate without takes, and arm, comp and edit a whole group.
- Fixed: the AI could not move a track into the folder right above it.
- Fixed: audio files with another sample rate than the audio device (such as 44.1 kHz files on a 48 kHz device) played about 2 milliseconds late.
- Fixed: with the track height slider (or Alt + mouse wheel), tracks resized one by one kept their different height. They now return to the standard height, so that all tracks scale together, and the slider keeps the current track in place.
- Fixed: with a Windows display scale such as 150 %, faint vertical stripes showed in the waveforms of audio clips.
- Fixed: in low track rows the meter covered its “REC IN” / “OUT” label, and in a low mixer the numbers of the fader scale overlapped.
- Fixed: the AI was not told the names of MyAmbient's rooms (BOOTH, STUDIO, WOOD, STONE).
- Fixed: saving to a full disk could damage the project file. If a project cannot be saved, the previous file is kept and MyDAW tells you.
- Fixed: quitting MyDAW or opening another project while recording left the recording out of the project. MyDAW now stops the recording before it saves and quits, and another project can be opened once playback and recording are stopped.
- Fixed: MyDAW seemed to record when it could not, for example with an audio device that has no input. It now tells you why, and also when the disk fills up during a recording.
- If MyDAW ends unexpectedly while recording, almost all of the recording file up to then can still be used.
- Fixed: opening a damaged project could crash MyDAW.
- Fixed: MyDAW could freeze when the AI gave a position extremely far away.
- Fixed: when the AI copied an extremely long range of a take to its track, MyDAW kept writing until the disk was full. A range too long for one file (4 GB, about 3 hours in stereo at 48 kHz) is now refused with a message.
- MyDAW is less likely to quit when a plug-in fails while it is loaded, its settings are saved or its window is opened.

## Changes in 5.3

Released: 2026-12-28

- New built-in effect **MyExpander**: an expander that turns quiet sound down further, for use as a noise gate between phrases.
- New built-in effect **MyOverDrive**: distortion from hard to soft clipping, and a bit crusher. A picture of the wave shows how the sound is distorted.
- New built-in effect **MyAmbient**: adds the sound of a studio room to dry sources. There are four rooms (BOOTH, STUDIO, WOOD and STONE), with adjustable size and microphone distance.
- MyReverb shows the reverb you have set in pictures: a graph of the pre-delay and reverb time, the frequency range HPF and LPF leave, and the stereo width. You can also drag the pictures to change the settings.
- MyDelay has a graph of when, on which side and how loud the echoes come back.
- MyChannelStrip has phase invert for each channel, left/right swap, and WIDTH (0 % mono, 100 % unchanged, up to 200 %). Existing projects sound the same.
- Each mixer channel has a button that opens a large meter: the level coming into the channel and leaving it (PEAK / VU / RMS / loudness), and the spectrum.
- Click the time display in the transport bar to switch between beats and time (its separate button is gone).
- The right-click menu of an audio clip shows the clip's layer number before the file name.
- The piano roll now has a vertical scroll bar at its right edge.
- The height of the piano roll's lower lane (velocity and so on) can be changed by dragging the empty space right of its tabs.

## Changes in 5.2

Released: 2026-12-27

- Audio tracks now have **takes**: record several versions on one track and collect the best parts. Turn on TAKE in the track header and the takes appear below the track (it cannot be turned off again). A take's R chooses where to record, and its S lets you compare takes. Drag over the lower half of a take to select a range, then copy it to the track with “Copy to Track” in the right-click menu or the ↑ button. A copied clip shows the take it came from, such as “TAKE 01”.
- Dragging clips with Shift held moves them to another track or take without changing their time. Hold Alt as well to copy (MIDI clips too).
- The AI can work with takes too: list, add and delete them, set R and S, and copy a range to the track.
- Clips now show a small number at their top left for their layer order, counted through the whole track (1 is the bottom, and higher layers have higher numbers). The Bring Hidden Clip to Top list shows the same number, as “[number] file name”. MIDI clips have the numbers and the Bring to Top commands too.
- Several volume automation dots can be selected and moved or deleted together. Click a dot to select it and Shift-click to add more, drag a box around them from an empty part of the lane, or Ctrl-drag to select a time range. Only dots of one track (or of MASTER) can be selected together. After selecting a time range with its dots, Shift-click to take out or add single dots, or to deselect only the range. With both audio and dots selected, copy, cut, paste and delete take both. Ctrl+C and Ctrl+V copy the selected dots to the playhead, on another track or MASTER too.
- Fixed: duplicating a track or folder lost the curves of its volume automation line, leaving straight lines.
- Fixed: the playhead was hardly ever visible while playing with the timeline zoomed in a lot.
- Fixed: after a split MIDI clip was moved, the piano roll showed grey notes in the wrong place. It now shows the notes of the track’s other clips where they play, and the ranges without any clip are plain, without stripes.
- With “Follow the Track View” on in the piano roll, opening a MIDI clip now leaves it on and does not zoom.
- Fixed: in a narrow window, the chat button at the right end of the transport bar was hidden. When there is not enough room, the view scaling sliders now get shorter, and in a still narrower window some items are hidden.

## Changes in 5.1

Released: 2026-12-26

- The master mix can now be exported offline. The song is not played, so the export is silent and usually takes less time than the song lasts. Real-time export, as before, can still be chosen under “Rendering” in the export dialog (Offline is the default). Exports by the AI are offline too.
- Fixed: while the AI exported the song repeatedly, for example to measure levels, the playhead could stay off screen from the second time on. The start now comes into view, and afterwards the playhead and the view return to where they were. Stopping playback or moving the playhead now cancels an export started by the AI.
- Fixed: when MyDAW was closed by double-clicking the icon at the left of the title bar, the confirmation dialog could follow the mouse pointer.
- You can change which of the overlapping clips is on top: right-click a clip and choose Bring This Clip to Top. A clip hidden completely underneath can be brought up from the same menu. When an edit makes clips newly overlap, a join without a fade automatically gets a 10 ms fade.
- Added steps to chapter 18 of the operation manual for registering MyDAW with ChatGPT and other AI besides Claude.

## Changes in 5.0

Released: 2026-12-23

- New: a chat with Claude, the AI, built into MyDAW. Click the chat button at the right end of the transport bar (Ctrl+Shift+C) and ask in plain words, for example "Put test.wav on Audio 1 at bar 9" or "Set the tempo to 100", and Claude operates MyDAW. It uses Claude Code with your own Claude plan (Pro, Max, Team or Enterprise); MyDAW charges nothing. The chat can be shown over the window, as a panel at its right or as a separate window. Past conversations are kept, and the text size can be changed.
- New: external control. With **Accept commands from AI and other programs** turned on in Settings (off at first), Claude and other programs on this PC can operate almost every MyDAW function: tracks, the mixer, audio and MIDI clips, notes, tempo and time signature, plug-ins and their settings, volume automation, export, and loudness measurement. An **AI** lamp in the transport bar lights while commands arrive. MyDAW shows no dialogs for these commands; Claude asks you in the chat before anything hard to undo. Clip, MIDI and automation edits can be undone with Ctrl+Z.
- Claude Code in PowerShell or VS Code can also operate MyDAW: copy the registration command in Settings and run it once in PowerShell. Commands go through mydaw-mcp.exe, which is installed with MyDAW.
- Settings now has two columns (Environment, Audio and Compensation on the left; Other and External Control on the right): with the new External Control items it is still shorter than before.
- New: a chord track. **+** > **Add Chord Track** adds a row under the ruler for chord names (C, Am7 …), one per project, always in view while the tracks scroll. Double-click to write a one-bar chord; move and resize it like a clip. The AI can write chords too. Chord tracks made in the Mac version open as they are.
- The ruler's beat numbers (2, 3, 4 …) now sit right above their beat lines, so they stay in place when zoomed out; at a zoom of 25 or less they are left out.
- Volume automation lines (tracks and MASTER) can now be curved: hold Alt and drag the line between two dots up or down. Right-click a curved line and choose Straighten Curve to make it straight again. The AI can set curves too. Curves drawn in the Mac version open as they are.
- The AI picks plug-in sounds faster: when a plug-in provides a description of its sounds in `Documents\MyDAW\AIGuides` (what each preset sounds like; for drums, which key plays what), the AI reads it with the preset list.
- The operation manual has a new chapter, "Operating MyDAW with AI (Claude chat)", and a "Chord track" section.

## Changes in 4.1

Released: 2026-12-18

- A startup window appears as soon as MyDAW is launched. Opening the audio device can take several seconds with some ASIO drivers, and nothing was shown until then.
- The version is shown with the build date and time (e.g. 4.1.20261218.2156) on the start screen and in About, as in the Mac version. Release tags and file names carry the same version.
- Waveforms zoomed in to the maximum are drawn from the audio samples themselves instead of stretched peaks, as in the Mac version.
- MIDI clips can be made without recording: double-click an empty part of an instrument track to make an empty one-bar clip at that bar and open it in the piano roll. In the piano roll, double-clicking outside the clip (the shaded part) opens the clip there, or makes a new one.
- Help > Check for Updates… looks for a newer version on GitHub. MyDAW also checks once a day at launch and speaks up only when a new version is out. The notice opens these release notes and the download page. At launch it appears at the top of the main window and does not block MyDAW: you can keep working or quit while it is shown.

## Changes in 4.0.1 and 4.0.2

Released: 2026-12-15

- An operation manual for the Windows version (PDF, English and Japanese). The installer puts it next to MyDAW; Help > MyDAW Help (F1) opens it.
- Track and folder names and the mixer labels are one step larger.
- MyMaximizer has the Mac version's two modes. MODERN (new inserts) is louder at the same settings and distorts low notes less; CHAR sets the speed of its limiter. CLASSIC is the previous sound, and projects saved before open in it.

## Changes in 4.0

Released: 2026-12-14

- The first release of the Windows version: the features of MyDAW 4.0 for Mac, on Windows.
- Recording and playback with ASIO® and WASAPI audio devices.
- Arranger editing, the mixer and volume automation, VST3 effects and instruments, MyDAW's built-in effects, MIDI recording and the piano roll.
- Projects (the `.mydaw` file and its `Recordings` folder) are shared with the Mac version: either version opens them.
- The installer can install for all users or only for you, and can associate `.mydaw` files with MyDAW.

ASIO is a registered trademark of Steinberg Media Technologies GmbH.
