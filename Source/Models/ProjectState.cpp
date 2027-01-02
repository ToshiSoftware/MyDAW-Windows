// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ProjectState.h"
#include "../Platform/ProcessUtils.h"
#include "AppSettings.h"
#include "AutosaveController.h"
#include "Localization.h"
#include "MIDITiming.h"
#include "PianoRollController.h"
#include "SafeFile.h"
#include "SnapIndicator.h"
#include "Takes.h"
#include "../Audio/ARAClipEditor.h"
#include "../Audio/ARATempoBridge.h"
#include "../Audio/AudioDeviceService.h"
#include "../Audio/AudioEngine.h"

namespace mydaw
{
namespace
{
const juce::String projectExtension = ".mydaw";

juce::MessageBoxOptions alertOptions (const juce::String& title, const juce::String& message,
                                      juce::MessageBoxIconType icon = juce::MessageBoxIconType::WarningIcon)
{
    return juce::MessageBoxOptions()
        .withIconType (icon)
        .withTitle (title)
        .withMessage (message);
}

/** What the ASIO driver calls an input ("Virtual in 1": the sound of the PC,
    not a jack), empty when that says no more than its number. The names of
    Windows Audio only count the channels. */
juce::String driverInputName (AudioDeviceService& audio, int channel)
{
    auto* device = audio.manager().getCurrentAudioDevice();
    if (device == nullptr || device->getTypeName() != "ASIO")
        return {};
    const auto name = device->getInputChannelNames()[channel].trim();
    const juce::String number (channel + 1);
    for (const auto* plain : { "Input ", "In ", "" })
        if (name.equalsIgnoreCase (plain + number))
            return {};
    return name;
}

} // namespace

/** Characters a Windows file name cannot contain. */
bool isValidProjectName (const juce::String& name)
{
    return name.isNotEmpty() && ! name.startsWithChar ('.')
        && ! name.containsAnyOf ("\\/:*?\"<>|")
        && name.trimEnd() == name && ! name.endsWithChar ('.');
}

ProjectState::ProjectState (AudioDeviceService& audioService, RecentProjects& recent)
    : audio (audioService), recentProjects (recent), doc (ProjectDocument::makeDefault())
{
    // The plug-in scan starts now, in the background (as the Mac's ProjectState does).
    catalog = std::make_unique<PluginCatalog>();
    ARAClipHost::setCatalog (catalog.get());
    catalog->onListChanged = [this]
    {
        if (! catalog->isScanning())
            settleARAWhenIdle();
        syncEngine();   // plug-ins that could not be found are tried again
        audioEngine->araTempoBridge().catalogChanged();
        sendChangeMessage();
    };
    audioEngine = std::make_unique<AudioEngine> (audio, *catalog);
    audioEngine->onTakesRecorded = [this] (std::vector<RecordedTake> takes) { addRecordedTakes (std::move (takes)); };
    audioEngine->onMIDIRecordingStopped = [this] (double stopTime) { finishMIDIRecording (stopTime); };
    audioEngine->onRecordingWriteFailed = []
    {
        presentError (tr ("The recording could not be written to the disk completely. Check the free space on the disk. What was written is on the track."));
    };
    audioEngine->onReachSongEnd = [this]
    {
        doc.currentTime = audioEngine->currentTime();
        sendChangeMessage();
    };
    audioEngine->onReturnToRepeatStart = [this] (double time) { revealPlayhead (time); };
    audioEngine->onRestartPlayback = [this] (double time) { seek (time); };
    pianoRollController = std::make_unique<PianoRollController> (*this);
    syncEngine();
    autosave = std::make_unique<AutosaveController> (*this);
}

ProjectState::~ProjectState()
{
    delete recoveryReport.getComponent();   // unanswered: shown again at the next launch
    autosave.reset();
    ARAClipEditor::instance().projectStateGone();
    ARAClipHost::closeAll();
    ARAClipHost::setCatalog (nullptr);
    // The engine's last stop must not reach a half-destroyed state.
    audioEngine->onTakesRecorded = nullptr;
    audioEngine->onMIDIRecordingStopped = nullptr;
    audioEngine->onRecordingWriteFailed = nullptr;
    audioEngine->onReachSongEnd = nullptr;
    audioEngine->onReturnToRepeatStart = nullptr;
    audioEngine->onRestartPlayback = nullptr;
    midiTakeTimer.reset();
    shutDownMasterExport();
    shutDownRecordingOptimization();
    pianoRollController.reset();
    catalog->onListChanged = nullptr;
    audioEngine.reset();
    catalog.reset();
}

juce::String ProjectState::openProjectName() const
{
    return projectOpen ? currentProjectFile.getFileNameWithoutExtension() : juce::String();
}

void ProjectState::presentError (const juce::String& message)
{
    juce::AlertWindow::showAsync (alertOptions ("MyDAW", message).withButton (tr ("OK")), nullptr);
}

//==============================================================================
juce::String ProjectState::relativePath (const juce::File& file, const juce::File& folder)
{
    if (file.isAChildOf (folder))
        return file.getRelativePathFrom (folder).replaceCharacter ('\\', '/');
    return file.getFullPathName().replaceCharacter ('\\', '/');
}

juce::File ProjectState::resolvePath (const juce::String& path, const juce::File& folder)
{
    const auto native = path.replaceCharacter ('/', juce::File::getSeparatorChar());
    if (juce::File::isAbsolutePath (native))
        return juce::File (native);
    return folder.getChildFile (native);
}

//==============================================================================
juce::File ProjectState::panelStartDirectory() const
{
    // The folder holding the last project's folder, so a new project gets a
    // folder of its own beside it rather than sharing the last one's Recordings.
    juce::File last = projectOpen ? currentProjectFile : juce::File();
    if (last == juce::File() && ! recentProjects.entries().empty())
        last = recentProjects.entries().front().file();
    if (last == juce::File())
        return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    return last.getParentDirectory().getParentDirectory();
}

void ProjectState::createNewProject()
{
    if (pendingRecovery.has_value())
        return;   // the report waits for its answer
    if (audioEngine->isPlaying())
    {
        presentError (tr ("Stop playback or recording first."));
        return;
    }
    chooser = std::make_unique<juce::FileChooser> (tr ("New MyDAW Project"),
                                                   panelStartDirectory().getChildFile (tr ("MyDAW Project") + projectExtension),
                                                   "*" + projectExtension, true);
    const auto flags = juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                     | juce::FileBrowserComponent::warnAboutOverwriting;
    // (An external command can have MyDAW fit recordings to the tempo while the
    // system's dialog is open; the project must not change then.)
    chooser->launchAsync (flags, [weak = juce::WeakReference<ProjectState> (this)] (const juce::FileChooser& fc)
    { ClipStretcher::whenIdle ([weak, answer = fc.getResult()]
    {
        auto* self = weak.get();
        if (self == nullptr)
            return;
        auto chosen = answer;
        if (chosen == juce::File())
            return;
        if (self->audioEngine->isPlaying() || self->isOptimizingRecordings())   // an external command, meanwhile
        {
            presentError (tr ("Stop playback or recording first."));
            return;
        }
        if (! chosen.hasFileExtension (projectExtension))
            chosen = chosen.withFileExtension (projectExtension);

        const auto recordings = chosen.getParentDirectory().getChildFile ("Recordings");
        if (! recordings.createDirectory())
        {
            presentError (trFormat ("Could not create the Recordings folder: %@", { recordings.getFullPathName() }));
            return;
        }
        // As in the Mac version, the current state is saved as the new project.
        self->moveProjectTo (chosen);
        // A new project starts from its own default export name.
        self->doc.masterExportFileName.reset();
        self->doc.masterExportSettings.reset();
        self->doc.masterExportFolderPath.reset();
        self->projectOpen = true;
        self->session.begin (chosen, SessionRecord::Activity::stopped);
        if (self->saveProject())
            self->autosave->projectSaved (self->makeProjectDocument(), true);
        self->syncEngine();
        self->sendChangeMessage();
    }); });
}

void ProjectState::moveProjectTo (const juce::File& newProjectFile)
{
    // Paths in the document are relative to the old folder; keep them
    // pointing at the same files from the new one.
    const auto oldFolder = projectOpen ? projectFolder() : juce::File();
    const auto newFolder = newProjectFile.getParentDirectory();
    if (projectOpen && oldFolder != newFolder)
    {
        for (auto& track : doc.tracks)
            for (auto& clip : track.clips)
                clip.changeFilePaths ([&] (const juce::String& path) { return relativePath (resolvePath (path, oldFolder), newFolder); });
    }
    currentProjectFile = newProjectFile;
}

void ProjectState::openProjectWithChooser()
{
    if (! canOpenProject())
        return;
    chooser = std::make_unique<juce::FileChooser> (tr ("Open MyDAW Project"), panelStartDirectory(),
                                                   "*" + projectExtension, true);
    const auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    chooser->launchAsync (flags, [weak = juce::WeakReference<ProjectState> (this)] (const juce::FileChooser& fc)
    { ClipStretcher::whenIdle ([weak, file = fc.getResult()]
    {
        if (auto* self = weak.get())
            if (file != juce::File())
                self->openFile (file);
    }); });
}

void ProjectState::openRecentProject (const RecentProject& entry)
{
    if (! entry.exists())
    {
        presentError (trFormat ("The project file could not be found:\n%@", { entry.path }));
        return;
    }
    loadProject (entry.file());
}

/** As the Mac version: not while playing or recording (the takes would be lost)
    nor while the open project's recordings are being optimized. Says why. */
bool ProjectState::canOpenProject() const
{
    if (pendingRecovery.has_value())
        return false;   // the report waits for its answer
    if (isOptimizingRecordings())
        presentError (tr ("Wait until the recordings are optimized before opening another project."));
    else if (audioEngine->isPlaying() && ! audioEngine->isExporting())
        presentError (tr ("Stop playback and recording before opening another project."));
    else
        return true;
    return false;
}

void ProjectState::openProjectFile (const juce::File& file, const std::optional<juce::File>& autosaveFile)
{
    if (! canOpenProject())
        return;
    if (! projectOpen)
    {
        loadProject (file, autosaveFile);
        return;
    }
    auto options = alertOptions ("MyDAW", trFormat ("Save the current project before opening %@?", { autosaveFile.value_or (file).getFileName() }))
                       .withButton (tr ("Save"))
                       .withButton (tr ("Don't Save"))
                       .withButton (tr ("Cancel"));
    juce::AlertWindow::showAsync (options, [weak = juce::WeakReference<ProjectState> (this), file, autosaveFile] (int result)
    {
        auto* self = weak.get();
        if (self == nullptr || result == 0)   // Cancel
            return;
        if (result == 1 && ! self->saveProject())
            return;
        self->loadProject (file, autosaveFile);
    });
}

bool ProjectState::loadProject (const juce::File& file, const std::optional<juce::File>& autosaveFile)
{
    return loadProject (file, autosaveFile, false);
}

bool ProjectState::loadProject (const juce::File& file, const std::optional<juce::File>& autosaveFile, bool acceptsNewerVersion)
{
    if (! canOpenProject())
        return false;
    const auto folder = file.getParentDirectory();
    const auto recordings = folder.getChildFile ("Recordings");
    if (! recordings.createDirectory())
    {
        presentError (trFormat ("Could not open project: %@",
                                { trFormat ("Could not create the Recordings folder: %@", { recordings.getFullPathName() }) }));
        return false;
    }

    // What is read: with an autosave the project file itself may even be gone.
    const auto contentFile = autosaveFile.value_or (file);
    if (! contentFile.existsAsFile())
    {
        presentError (trFormat ("The project file could not be found:\n%@", { contentFile.getFullPathName() }));
        return false;
    }

    juce::StringArray errors;
    auto loaded = ProjectDocument::fromJSON (contentFile.loadFileAsString(), errors);
    if (! loaded)
    {
        presentError (trFormat ("Could not open project: %@", { errors.joinIntoString ("\n") }));
        return false;
    }
    if (loaded->version > ProjectDocument::currentVersion && ! acceptsNewerVersion)
    {
        // What this version does not know is not loaded, and would be gone once saved.
        auto* window = new juce::AlertWindow (trFormat ("“%@” was saved by a newer version of MyDAW.", { file.getFileName() }),
                                              tr ("This version leaves out what it does not know. Saving the project here would lose it. Update MyDAW to open the project completely."),
                                              juce::MessageBoxIconType::WarningIcon);
        window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::returnKey), juce::KeyPress (juce::KeyPress::escapeKey));
        window->addButton (tr ("Open Anyway"), 1);
        window->enterModalState (true, juce::ModalCallbackFunction::create (
            [weak = juce::WeakReference<ProjectState> (this), file, autosaveFile] (int result)
            {
                if (auto* self = weak.get(); self != nullptr && result == 1)
                    self->loadProject (file, autosaveFile, true);
            }), true);
        return false;
    }

    cancelMasterExport();   // one started by export.mix, without a dialog
    if (! endMasterCapture (exportEndTimeout))
    {
        presentError (tr ("The export has not ended yet, because a plug-in does not respond. Try again later, or save the project and restart MyDAW."));
        return false;
    }
    audioEngine->stop();
    ARAClipHost::closeAll();
    // Before anything that a plug-in, a driver or a file could make fail.
    session.begin (file, SessionRecord::Activity::opening, autosaveFile);
    sessionSettlesAt.reset();

    // Run the project at its saved sample rate (the Mac version relaunches
    // for this; JUCE can switch the running device).
    if (loaded->sampleRate && std::abs (*loaded->sampleRate - audio.currentSampleRate()) > 0.5)
    {
        if (! audio.setSampleRate (*loaded->sampleRate))
            presentError (trFormat ("The audio device could not be set to the project's sample rate of %lld Hz. The project plays at %lld Hz.",
                                    { juce::String (juce::roundToInt (*loaded->sampleRate)),
                                      juce::String (juce::roundToInt (audio.currentSampleRate())) }));
    }

    doc = std::move (*loaded);
    doc.autosaveOf.reset();   // the open project is never an autosave itself
    Takes::prepareLoaded (doc);
    currentProjectFile = file;
    projectOpen = true;
    if (autosaveFile.has_value())
        useMovedRecordings();
    // The rows as the Mac version reads them (positions made consecutive).
    applyRows (rows());
    FolderGroup::validate (doc);
    resetHistory();
    loadSelectionFromDocument();
    pianoRollController->open ({}, {});   // the other project's clip is gone
    restoreMissingStretchedFiles();
    refreshClipMetadata();
    audioEngine->setCurrentTime (doc.currentTime);
    audioEngine->releasePlugins();   // loaded anew with the project's saved settings
    settleARAClips();
    syncEngine();
    recentProjects.noteOpened (file);
    if (! autosaveFile.has_value())
        if (const auto others = filesOfOtherProjects(); others.has_value())
            deleteUnusedStretchedFiles (*others);
    autosave->projectSaved (makeProjectDocument(), true);
    sendChangeMessage();
    return true;
}

bool ProjectState::saveProject()
{
    if (! projectOpen)
    {
        createNewProject();
        return false;
    }
    juce::String error;
    if (saveProject (error))
        return true;
    presentError (error);
    return false;
}

bool ProjectState::stopRecordingAndSave()
{
    if (audioEngine->isRecordPass())
        stopTransport();
    return saveProject();
}

bool ProjectState::saveProject (juce::String& error)
{
    if (! projectOpen)
    {
        error = "This project has no file yet.";
        return false;
    }

    if (audioEngine->isRecordPass())
    {
        // The takes come into the project when the recording stops.
        error = tr ("Stop playback or recording first.");
        return false;
    }

    const auto recordings = recordingsFolder();
    if (! recordings.createDirectory())
    {
        error = trFormat ("Could not prepare project folder: %@", { recordings.getFullPathName() });
        return false;
    }

    const auto document = makeProjectDocument();
    doc.pluginStates = document.pluginStates;
    if (! SafeFile::replaceWithText (currentProjectFile, document.toJSON()))
    {
        error = trFormat ("Could not save project: %@", { currentProjectFile.getFullPathName() });
        return false;
    }
    recentProjects.noteSaved (currentProjectFile);
    autosave->projectSaved (document);
    session.setProject (currentProjectFile);
    sendChangeMessage();
    return true;
}

void ProjectState::saveProjectAndShowConfirmation()
{
    if (saveProject())
        showSaveConfirmation();
}

void ProjectState::showSaveConfirmation()
{
    showBriefMessage (tr ("Project saved."), 2000);
}

void ProjectState::showBriefMessage (const juce::String& message, int milliseconds)
{
    confirmation = message;
    const auto generation = ++confirmationGeneration;   // a later message restarts the time
    sendChangeMessage();
    juce::Timer::callAfterDelay (milliseconds, [weak = juce::WeakReference<ProjectState> (this), generation]
    {
        if (auto* self = weak.get(); self != nullptr && self->confirmationGeneration == generation)
        {
            self->confirmation.clear();
            self->sendChangeMessage();
        }
    });
}

void ProjectState::saveProjectAs()
{
    if (! projectOpen)
        return;
    const auto oldFile = currentProjectFile;
    const auto folder = oldFile.getParentDirectory();

    auto* window = new juce::AlertWindow (tr ("Save Project As"),
                                          trFormat ("Enter a new project name. The project is saved in the same folder:\n%@",
                                                    { folder.getFullPathName() }),
                                          juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("name", oldFile.getFileNameWithoutExtension());
    window->addButton (tr ("Save"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));

    auto callback = [weak = juce::WeakReference<ProjectState> (this), window, oldFile, folder] (int result)
    {
        auto* self = weak.get();
        if (self == nullptr || result != 1)
            return;
        auto name = window->getTextEditorContents ("name").trim();
        if (name.endsWithIgnoreCase (projectExtension))
            name = name.dropLastCharacters (projectExtension.length());
        if (! isValidProjectName (name))
        {
            presentError (tr ("The name cannot be empty, start with \".\", or contain any of \\ / : * ? \" < > |."));
            return;
        }
        const auto newFile = folder.getChildFile (name + projectExtension);

        auto save = [weak, oldFile, newFile]
        {
            if (auto* s = weak.get())
            {
                s->currentProjectFile = newFile;
                if (s->saveProject())
                    s->showSaveConfirmation();
                else
                    s->currentProjectFile = oldFile;
                s->sendChangeMessage();
            }
        };

        if (newFile != oldFile && newFile.existsAsFile())
        {
            auto options = alertOptions (trFormat ("%@ already exists. Do you want to replace it?", { newFile.getFileName() }),
                                         tr ("The other project is replaced. Its recordings stay in the Recordings folder."))
                               .withButton (tr ("Replace"))
                               .withButton (tr ("Cancel"));
            juce::AlertWindow::showAsync (options, [save] (int r) { if (r == 1) save(); });
            return;
        }
        save();
    };
    window->enterModalState (true, juce::ModalCallbackFunction::create (callback), true);
    if (auto* field = window->getTextEditor ("name"))
    {
        field->grabKeyboardFocus();
        field->selectAll();
    }
}

void ProjectState::confirmQuit (std::function<void (bool)> done)
{
    if (! projectOpen)
    {
        done (true);
        return;
    }
    auto options = alertOptions (tr ("Save changes to MyDAW?"), tr ("Do you want to save the project before quitting MyDAW?"))
                       .withButton (tr ("Save"))
                       .withButton (tr ("Don't Save"))
                       .withButton (tr ("Cancel"));
    juce::AlertWindow::showAsync (options, [weak = juce::WeakReference<ProjectState> (this), done] (int result)
    {
        auto* self = weak.get();
        if (self == nullptr)
        {
            done (true);
            return;
        }
        switch (result)
        {
            case 1:  done (self->stopRecordingAndSave()); break;   // Save
            case 2:  done (true); break;                  // Don't Save
            default: done (false); break;                 // Cancel
        }
    });
}

int ProjectState::recordRollbackBars() const
{
    const auto bars = AppSettings::get().properties().getIntValue (AppSettings::recordRollbackBarsKey, 2);
    return juce::jlimit (minimumRollbackBars, maximumRollbackBars, bars);
}

void ProjectState::setRecordRollbackBars (int bars)
{
    AppSettings::get().properties().setValue (AppSettings::recordRollbackBarsKey,
                                              juce::jlimit (minimumRollbackBars, maximumRollbackBars, bars));
}

bool ProjectState::recordRollbackEnabled() const
{
    return AppSettings::get().properties().getBoolValue (AppSettings::recordRollbackKey, false);
}

void ProjectState::setRecordRollbackEnabled (bool enabled)
{
    AppSettings::get().properties().setValue (AppSettings::recordRollbackKey, enabled);
}

//==============================================================================
void ProjectState::syncEngine()
{
    auto& e = *audioEngine;
    e.setTempoMap (doc.tempoMap);
    applyRepeatRange (false);
    e.setMetronome (doc.metronomeEnabled, doc.metronomeTimingOffsetMs, doc.metronomeVolume);
    e.setMasterVolume (doc.masterVolume);
    e.setManualRecordingCompensationMs (doc.manualRecordingCompensationMs);
    e.syncTracks (doc, projectOpen ? projectFolder() : juce::File());
}

void ProjectState::syncMixer()
{
    audioEngine->setMasterVolume (doc.masterVolume);
    audioEngine->updateMixerLevels (doc);
}

std::optional<double> ProjectState::songStartTime() const
{
    if (doc.songRange.startBeat.has_value())
        return doc.tempoMap.secondsAtBeat (*doc.songRange.startBeat);
    return std::nullopt;
}

std::optional<double> ProjectState::songEndTime() const
{
    if (doc.songRange.endBeat.has_value())
        return doc.tempoMap.secondsAtBeat (*doc.songRange.endBeat);
    return std::nullopt;
}

juce::File ProjectState::takesFolder() const
{
    if (projectOpen)
        return recordingsFolder();
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("MyDAW").getChildFile ("Recordings");
}

double ProjectState::currentTime() const
{
    return audioEngine->currentTime();
}

void ProjectState::toggleTransport (bool recordArmedTracks)
{
    juce::String error;
    toggleTransport (recordArmedTracks, error);
    if (error.isNotEmpty())
        presentError (error);
}

void ProjectState::toggleTransport (bool recordArmedTracks, juce::String& error)
{
    auto& e = *audioEngine;
    if (e.isExporting())
    {
        interruptControlExport();   // from the File menu, the dialog stops it
        return;
    }
    if (e.isPlaying())
    {
        stopTransport();
        return;
    }
    syncEngine();

    AudioEngine::StartOptions options;
    options.recordArmedTracks = recordArmedTracks;
    if (doc.punchRange.enabled)
    {
        options.punchIn = doc.tempoMap.secondsAtBeat (doc.punchRange.startBeat);
        options.punchOut = doc.tempoMap.secondsAtBeat (doc.punchRange.endBeat);
    }
    options.songEndTime = songEndTime();
    // Bars as on the ruler before the playhead.
    if (recordRollbackEnabled())
    {
        const double time = currentTime();
        options.rollbackDuration = time - doc.tempoMap.seconds (doc.tempoMap.movedByBars (doc.tempoMap.ticks (time), -recordRollbackBars()));
    }
    options.recordingsFolder = takesFolder();
    // The keyboard is recorded into the armed instrument tracks that have an instrument.
    if (recordArmedTracks)
        for (const auto& t : doc.tracks)
            if (t.kind == "instrument" && t.isRecordArmed && t.instrument.has_value())
                options.midiRecordTracks.push_back (t.id);
    recordingUndoStepTaken = false;
    // A tempo changed a moment ago reaches the instruments first. MyDAW's own
    // messages wait as well: to its callers, playback starts here.
    auto& bridge = e.araTempoBridge();
    bridge.sendBeforeStart();
    for (int i = 0; i < 400 && bridge.secondsToWait() > 0.0; ++i)
    {
        ProcessUtils::dispatchPluginMessages();
        juce::Thread::sleep (5);
    }
    e.start (doc, options);
    if (e.recordingStart() == AudioEngine::RecordingStart::noInput)
        error = tr ("Recording could not start: the audio device has no input. Choose a device with an input in the settings.");
    else if (e.recordingStart() == AudioEngine::RecordingStart::cannotCreateFile)
        error = trFormat ("Recording could not start: no file could be made in the Recordings folder.\n\n%@", { options.recordingsFolder.getFullPathName() });
    else if (e.recordingStart() == AudioEngine::RecordingStart::missingInputs)
    {
        constexpr int shown = 10;
        juce::StringArray lines;
        int count = 0;
        for (const auto& t : doc.tracks)
            if (t.kind == "audio" && t.isRecordArmed && ! e.hasInput (t) && ++count <= shown)
                lines.add (t.name + ": " + inputName (t));
        if (count > shown)
            lines.add (trFormat ("and %lld more", { juce::String (count - shown) }));
        error = trFormat ("Recording could not start: the audio device does not have the inputs set for these tracks. Choose their inputs again.\n\n%@",
                          { lines.joinIntoString ("\n") });
    }
    if (e.isMIDIRecordPass())
        beginMIDIRecording (options.midiRecordTracks);
    sendChangeMessage();
}

void ProjectState::stopTransport()
{
    if (audioEngine->isExporting())
    {
        interruptControlExport();
        return;
    }
    audioEngine->stop();
    doc.currentTime = audioEngine->currentTime();
    sendChangeMessage();
}

void ProjectState::seek (double time)
{
    auto& e = *audioEngine;
    const bool wasExporting = e.isExporting();
    if (wasExporting && ! interruptControlExport())
        return;
    const bool wasPlaying = wasExporting || e.isPlaying();
    // Playback goes on as playback; only a record pass goes on recording.
    const bool wasRecordPass = e.isRecordPass();
    if (e.isPlaying())
        e.stop();
    e.setCurrentTime (time);
    doc.currentTime = e.currentTime();
    if (wasPlaying)
        toggleTransport (wasRecordPass);
    else
        sendChangeMessage();
}

void ProjectState::rewindToSongStart()
{
    auto& e = *audioEngine;
    if (e.isExporting() && ! interruptControlExport())
        return;
    const auto start = songStartTime();
    const double target = start.has_value() && e.currentTime() > *start + 0.001 ? *start : 0.0;
    if (e.isPlaying())
        e.stop();
    e.setCurrentTime (target);
    doc.currentTime = target;
    // Keep the flag a little in from the left edge.
    doc.timelineScrollTime = std::max (0.0, target - 40.0 / std::max (0.001, doc.pixelsPerSecond));
    sendChangeMessage();
}

//==============================================================================
namespace
{
/** The file's length in seconds, or nullopt when it cannot be read. */
std::optional<double> audioFileDuration (juce::AudioFormatManager& formats, const juce::File& file)
{
    if (! file.existsAsFile())
        return std::nullopt;
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0.0)
        return std::nullopt;
    return (double) reader->lengthInSamples / reader->sampleRate;
}
} // namespace

void ProjectState::refreshClipMetadata()
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto folder = projectOpen ? projectFolder() : juce::File();
    for (auto& track : doc.tracks)
        for (auto& clip : track.clips)
        {
            const auto length = audioFileDuration (formats, resolvePath (clip.filePath, folder));
            if (! length.has_value())
                continue;   // a missing file keeps its saved values and plays nothing
            clip.originalDuration = *length;
            if (clip.duration <= 0.0)
                clip.duration = *length;
            else
                clip.duration = std::min (clip.duration, std::max (0.0, *length - clip.sourceStartTime));
        }
}

void ProjectState::addRecordedTakes (std::vector<RecordedTake> takes)
{
    constexpr double minimumTake = 0.02;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    const auto folder = projectOpen ? projectFolder() : juce::File();
    // A recording is one undo step (taken before its clips are added; a MIDI
    // recording took it at the start).
    if (! takes.empty() && ! recordingUndoStepTaken)
        recordClipEdit();
    recordingUndoStepTaken = false;

    juce::StringArray recordedTakeIDs;
    std::map<juce::String, FolderGroup::ClipRef> recordedClips;
    for (const auto& take : takes)
    {
        auto track = std::find_if (doc.tracks.begin(), doc.tracks.end(), [&] (const TrackDocument& t) { return t.id == take.trackID; });
        const auto length = audioFileDuration (formats, take.file);
        if (track == doc.tracks.end() || ! length.has_value() || *length <= 0.0)
            continue;

        ClipDocument clip;
        clip.id = juce::Uuid().toDashedString().toUpperCase();
        clip.startTime = take.fileTimelineStart;
        clip.sourceStartTime = 0.0;
        clip.duration = *length;
        clip.originalDuration = *length;
        clip.filePath = relativePath (take.file, folder);

        if (take.punch.has_value())
        {
            // trimToPunchRange: the whole pass was recorded; keep the punch range.
            const double fileEnd = take.fileTimelineStart + *length;
            const double start = std::max (take.punch->first, take.fileTimelineStart);
            const double end = std::min (take.punch->second, fileEnd);
            if (end - start < minimumTake)
            {
                // Stopped before reaching the punch range: nothing was punched in.
                take.file.deleteFile();
                continue;
            }
            clip.startTime = start;
            clip.sourceStartTime = start - take.fileTimelineStart;
            clip.duration = end - start;
            clip.fadeInDuration = AudioEngine::punchCrossfadeDuration;
            clip.fadeOutDuration = AudioEngine::punchCrossfadeDuration;
        }
        if (take.songEndCut.has_value() && clip.startTime + clip.duration > *take.songEndCut
            && *take.songEndCut - clip.startTime >= minimumTake)
        {
            clip.duration = *take.songEndCut - clip.startTime;
        }
        if (clip.startTime < 0.0)
        {
            // Latency compensation moved a take started at 0 before the
            // timeline: it starts at 0 and skips what lies before.
            const double skip = -clip.startTime;
            clip.startTime = 0.0;
            clip.sourceStartTime += skip;
            clip.duration -= skip;
            if (clip.duration < minimumTake)
            {
                take.file.deleteFile();
                continue;
            }
        }
        // On top of the other clips of the track, or of its armed take in take
        // mode (R is locked while recording, so it is still the one recorded into).
        auto* target = Takes::armedTake (doc, track->id);
        auto& lane = target != nullptr ? *target : *track;
        lane.clips.push_back (clip);
        recordedClips[track->id] = { lane.id, clip.id };
        if (target != nullptr)
            recordedTakeIDs.add (target->id);
    }
    FolderGroup::matchRecordedClips (doc, recordedClips);
    // S of the recorded take goes on, so that playing back is what was just
    // recorded. Not for a hidden take, whose S could not be seen.
    for (const auto& id : recordedTakeIDs)
        if (const auto* target = this->track (id); target != nullptr && isTrackVisible (*target) && ! target->isSoloed)
            setTakeSolo (id, true);
    syncEngine();
    sendChangeMessage();
}

//==============================================================================
TrackDocument* ProjectState::track (const juce::String& id)
{
    for (auto& t : doc.tracks)
        if (t.id == id)
            return &t;
    return nullptr;
}

const TrackFolderDocument* ProjectState::folderOf (const TrackDocument& t) const
{
    if (! t.folderID.has_value())
        return nullptr;
    for (const auto& f : doc.folders)
        if (f.id == *t.folderID)
            return &f;
    return nullptr;
}

bool ProjectState::isMutedByFolder (const TrackDocument& t) const
{
    auto* f = folderOf (t);
    return f != nullptr && f->isMuted;
}

bool ProjectState::isSoloedByFolder (const TrackDocument& t) const
{
    auto* f = folderOf (t);
    return f != nullptr && f->isSoloed;
}

bool ProjectState::isRecordingLocked() const
{
    return audioEngine->isRecordPass();
}

void ProjectState::selectTrack (const juce::String& id)
{
    setMasterAutomationTarget (false);
    if (doc.selectedTrackId == id)
        return;
    doc.selectedTrackId = id;
    sendChangeMessage();
}

void ProjectState::toggleRecordArm (const juce::String& id)
{
    // What is recorded is fixed for the whole take (also the R key).
    auto* t = track (id);
    if (t == nullptr || isRecordingLocked())
        return;
    // A track in take mode records into its takes only.
    if (Takes::isTake (*t) || hasTakes (id))
        return;
    const bool isArmed = ! t->isRecordArmed;
    for (const auto& lane : groupLanes (id))
        track (lane)->isRecordArmed = isArmed;
    syncMixer();
    sendChangeMessage();
}

void ProjectState::toggleMute (const juce::String& id)
{
    auto* t = track (id);
    if (t == nullptr || isMutedByFolder (*t))
        return;
    t->isMuted = ! t->isMuted;
    syncMixer();
    sendChangeMessage();
}

void ProjectState::toggleSolo (const juce::String& id)
{
    auto* t = track (id);
    if (t == nullptr || isSoloedByFolder (*t))
        return;
    t->isSoloed = ! t->isSoloed;
    syncMixer();
    sendChangeMessage();
}

void ProjectState::toggleInputMonitoring (const juce::String& id)
{
    auto* t = track (id);
    if (t == nullptr)
        return;
    const bool isMonitoring = ! t->isInputMonitoring;
    for (const auto& lane : groupLanes (id))
        track (lane)->isInputMonitoring = isMonitoring;
    syncMixer();
    sendChangeMessage();
}

juce::String ProjectState::inputName (const TrackDocument& track)
{
    const auto first = track.inputChannelIndex + 1;
    return track.channelMode == "Mono" ? trFormat ("Input %lld", { juce::String (first) })
                                       : trFormat ("Input %lld-%lld", { juce::String (first), juce::String (first + 1) });
}

std::vector<ProjectState::InputOption> ProjectState::inputOptions (bool stereo) const
{
    const int channels = audioEngine->inputChannelCount();
    std::vector<InputOption> options;
    if (stereo)
    {
        for (int i = 0; i < std::max (1, channels - 1); i += 2)
            options.push_back ({ i, trFormat ("Input %lld-%lld", { juce::String (i + 1), juce::String (i + 2) }) });
        if (options.empty())
            options.push_back ({ 0, trFormat ("Input %lld-%lld", { "1", "2" }) });
    }
    else
    {
        for (int i = 0; i < channels; ++i)
            options.push_back ({ i, trFormat ("Input %lld", { juce::String (i + 1) }) });
    }
    for (auto& o : options)
    {
        juce::StringArray names { driverInputName (audio, o.channel) };
        if (stereo)
            names.add (driverInputName (audio, o.channel + 1));
        names.removeEmptyStrings();
        if (! names.isEmpty())
            o.name << " - " << names.joinIntoString (" / ");
    }
    return options;
}

void ProjectState::setChannelMode (const juce::String& id, bool stereo)
{
    // Not on an armed track while recording: the mode sets how many input
    // channels the take captures.
    auto* t = track (id);
    if (t == nullptr || (isRecordingLocked() && t->isRecordArmed))
        return;
    t->channelMode = stereo ? "Stereo" : "Mono";
    if (stereo)
    {
        // Stereo pairs start on even channels (1-2, 3-4, …).
        const int pairStart = (int) (t->inputChannelIndex - t->inputChannelIndex % 2);
        const auto options = inputOptions (true);
        const bool exists = std::any_of (options.begin(), options.end(), [&] (const InputOption& o) { return o.channel == pairStart; });
        t->inputChannelIndex = exists ? pairStart : (options.empty() ? 0 : options.front().channel);
    }
    Takes::followTracks (doc);
    syncMixer();
    sendChangeMessage();
}

void ProjectState::setInputChannel (const juce::String& id, int channel)
{
    auto* t = track (id);
    if (t == nullptr || (isRecordingLocked() && t->isRecordArmed))
        return;
    t->inputChannelIndex = std::max (0, channel);
    syncMixer();
    sendChangeMessage();
}

void ProjectState::renameTrack (const juce::String& id, const juce::String& name)
{
    if (auto* t = track (id))
    {
        t->name = name;
        sendChangeMessage();
    }
}

void ProjectState::setTrackHeight (const juce::String& id, double height)
{
    if (auto* t = track (id))
    {
        const double scale = std::max (doc.trackHeightScale, 0.01);
        t->trackHeight = std::max (minimumRowHeight / scale, height);
        sendChangeMessage();
    }
}

void ProjectState::setTrackColor (const juce::String& id, ColorDocument color)
{
    if (auto* t = track (id))
    {
        t->color = color;
        Takes::followTracks (doc);
        sendChangeMessage();
    }
}

//==============================================================================
void ProjectState::setBPM (double bpm)
{
    doc.tempoMap = doc.tempoMap.withStartBPM (bpm);
    syncEngine();   // the tempo and the MIDI clips' timing
    sendChangeMessage();
}

void ProjectState::setMeter (MusicalMeter meter)
{
    doc.tempoMap = doc.tempoMap.withStartMeter (meter);
    audioEngine->setTempoMap (doc.tempoMap);
    sendChangeMessage();
}

void ProjectState::setMetronomeEnabled (bool enabled)
{
    doc.metronomeEnabled = enabled;
    audioEngine->setMetronome (doc.metronomeEnabled, doc.metronomeTimingOffsetMs, doc.metronomeVolume);
    sendChangeMessage();
}

void ProjectState::setMetronomeVolume (double volume)
{
    doc.metronomeVolume = juce::jlimit (0.0, 1.0, volume);
    audioEngine->setMetronome (doc.metronomeEnabled, doc.metronomeTimingOffsetMs, doc.metronomeVolume);
    sendChangeMessage();
}

void ProjectState::setPunchEnabled (bool enabled)
{
    doc.punchRange.enabled = enabled;
    doc.punchRange.repeats = doc.punchRange.repeats && ! enabled;
    applyRepeatRange (false);
    sendChangeMessage();
}

void ProjectState::setRepeatEnabled (bool repeats)
{
    doc.punchRange.repeats = repeats;
    doc.punchRange.enabled = doc.punchRange.enabled && ! repeats;
    applyRepeatRange (repeats);
    sendChangeMessage();
}

void ProjectState::useTimeSelection (bool repeating)
{
    if (audioEngine->isRecordPass() || ! timeRange.has_value())
        return;
    const auto [start, end] = widenedToGrid (timeRange->start, timeRange->end);
    auto& range = doc.punchRange;
    range.startBeat = doc.tempoMap.beat (start);
    range.endBeat = doc.tempoMap.beat (end);
    range.enabled = ! repeating;
    range.repeats = repeating;
    applyRepeatRange (repeating);
    sendChangeMessage();
}

void ProjectState::applyRepeatRange (bool entering)
{
    // An edited file can hold an end before its start.
    const auto& range = doc.punchRange;
    audioEngine->setRepeatRange (range.repeats && range.startBeat < range.endBeat
                                     ? std::make_optional (std::make_pair (range.startBeat, range.endBeat)) : std::nullopt,
                                 entering);
}

std::pair<double, double> ProjectState::widenedToGrid (double start, double end) const
{
    if (! snapToGrid())
        return { start, end };
    const auto& map = doc.tempoMap;
    // A tenth of a tick beside a beat is on it.
    const auto first = (juce::int64) std::floor (map.ticks (start) + 0.1);
    const auto last = (juce::int64) std::ceil (map.ticks (end) - 0.1);
    const auto bar = map.barAtTick (first);
    const auto unit = MIDITiming::ticksPerMeterBeat (bar.meter);
    const auto startTick = bar.startTick + std::max<juce::int64> (0, first - bar.startTick) / unit * unit;
    return { map.seconds (startTick), map.seconds (map.beatAtOrAfter (std::max (startTick + 1, last)).tick) };
}

void ProjectState::setPunchRange (double startBeat, double endBeat)
{
    const double lower = std::max (0.0, std::min (startBeat, endBeat));
    const double upper = std::max (lower + 1.0, std::max (startBeat, endBeat));
    doc.punchRange.startBeat = lower;
    doc.punchRange.endBeat = upper;
    applyRepeatRange (false);
    sendChangeMessage();
}

bool ProjectState::canPlaceSongStart (double time) const
{
    if (! doc.songRange.endBeat.has_value())
        return true;
    return doc.tempoMap.beat (time) <= *doc.songRange.endBeat - minimumSongLengthBeats;
}

bool ProjectState::canPlaceSongEnd (double time) const
{
    const double startBeat = doc.songRange.startBeat.value_or (0.0);
    return doc.tempoMap.beat (time) >= startBeat + minimumSongLengthBeats;
}

void ProjectState::setSongStart (std::optional<double> time)
{
    if (time.has_value())
    {
        double beat = std::max (0.0, doc.tempoMap.beat (*time));
        if (doc.songRange.endBeat.has_value())
            beat = std::max (0.0, std::min (beat, *doc.songRange.endBeat - minimumSongLengthBeats));
        doc.songRange.startBeat = beat;
    }
    else
        doc.songRange.startBeat.reset();
    sendChangeMessage();
}

void ProjectState::setSongEnd (std::optional<double> time)
{
    if (time.has_value())
    {
        const double lowest = doc.songRange.startBeat.value_or (0.0) + minimumSongLengthBeats;
        doc.songRange.endBeat = std::max (lowest, doc.tempoMap.beat (*time));
    }
    else
        doc.songRange.endBeat.reset();
    sendChangeMessage();
}

//==============================================================================
void ProjectState::setShowsBeats (bool showsBeats)
{
    doc.showsBeats = showsBeats;
    sendChangeMessage();
}

void ProjectState::setPixelsPerSecond (double value)
{
    const double clamped = juce::jlimit (minimumPixelsPerSecond, maximumPixelsPerSecond, value);
    if (clamped == doc.pixelsPerSecond)
        return;
    const double now = currentTime();
    const double cursorOffsetPixels = std::max (0.0, now - doc.timelineScrollTime) * doc.pixelsPerSecond;
    doc.pixelsPerSecond = clamped;
    doc.timelineScrollTime = std::max (0.0, now - cursorOffsetPixels / clamped);
    sendChangeMessage();
}

void ProjectState::setPixelsPerSecond (double value, double anchorOffset)
{
    const double clamped = juce::jlimit (minimumPixelsPerSecond, maximumPixelsPerSecond, value);
    if (clamped == doc.pixelsPerSecond)
        return;
    const double anchorTime = doc.timelineScrollTime + anchorOffset / doc.pixelsPerSecond;
    doc.pixelsPerSecond = clamped;
    doc.timelineScrollTime = std::max (0.0, anchorTime - anchorOffset / clamped);
    sendChangeMessage();
}

void ProjectState::setTrackHeightScale (double scale)
{
    for (auto& t : doc.tracks)
        t.trackHeight = t.defaultHeight();
    doc.trackHeightScale = juce::jlimit (minimumTrackHeightScale, maximumTrackHeightScale, scale);
    sendChangeMessage();
}

void ProjectState::zoomTrackHeightAroundCurrentTrack (double scale)
{
    if (trackHeightZoomAroundCurrentTrack)
        trackHeightZoomAroundCurrentTrack (scale);
    else
        setTrackHeightScale (scale);
}

void ProjectState::setWaveformVerticalScale (double scale)
{
    doc.waveformVerticalScale = juce::jlimit (1.0, maximumWaveformVerticalScale, scale);
    sendChangeMessage();
}

void ProjectState::setTimelineScrollTime (double time)
{
    const double t = ProjectFileLimits::seconds (time);
    if (t == doc.timelineScrollTime)
        return;
    doc.timelineScrollTime = t;
    sendChangeMessage();
}

void ProjectState::revealPlayhead (double time)
{
    if (! autoScrollEnabled() || timelineViewportWidth <= 1.0)
        return;
    const double visible = timelineViewportWidth / std::max (0.001, doc.pixelsPerSecond);
    if (time < doc.timelineScrollTime || time >= doc.timelineScrollTime + visible * 0.9)
        setTimelineScrollTime (std::max (0.0, time - visible * 0.1));
}

bool ProjectState::snapToGrid() const
{
    return AppSettings::get().properties().getBoolValue (AppSettings::snapToGridKey, true);
}

void ProjectState::setSnapToGrid (bool snap)
{
    AppSettings::get().properties().setValue (AppSettings::snapToGridKey, snap);
    sendChangeMessage();
}

bool ProjectState::autoScrollEnabled() const
{
    return AppSettings::get().properties().getBoolValue (AppSettings::autoScrollKey, true);
}

void ProjectState::setAutoScrollEnabled (bool enabled)
{
    AppSettings::get().properties().setValue (AppSettings::autoScrollKey, enabled);
    sendChangeMessage();
}

double ProjectState::snappedTimelineTime (double time) const
{
    const double clamped = std::max (0.0, time);
    if (! snapToGrid())
        return clamped;
    SnapIndicator::instance().noteSnap();
    return doc.tempoMap.seconds (doc.tempoMap.nearestBeat (doc.tempoMap.ticks (clamped)));
}

double ProjectState::songLength() const
{
    double clipEnd = 0.0;
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
            clipEnd = std::max (clipEnd, c.startTime + c.duration);
    for (const auto& t : doc.tracks)
        for (const auto& c : t.midiClips)
            clipEnd = std::max (clipEnd, doc.tempoMap.seconds (c.startTick + c.lengthTicks));
    return std::max ({ 60.0, clipEnd + 5.0, songEndTime().value_or (0.0) + 5.0 });
}
} // namespace mydaw
