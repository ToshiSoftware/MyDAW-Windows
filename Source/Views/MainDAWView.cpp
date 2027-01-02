// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MainDAWView.h"
#include "Theme.h"
#include "../AppInfo.h"
#include "../Audio/ARATempoBridge.h"
#include "../Models/Localization.h"
#include "../Models/PianoRollController.h"
#include "../Models/Takes.h"
#include "../Models/UpdateChecker.h"
#include "../Platform/ProcessUtils.h"
#include "AboutDialog.h"
#include "MasterExportDialog.h"
#include "SettingsDialog.h"
#include "UpdateNotice.h"

namespace mydaw
{
MainDAWView::MainDAWView (AudioDeviceService& audioService, ProjectState& state, RecentProjects& recent)
    : audio (audioService), projectState (state), recentProjects (recent)
{
    commands.registerAllCommandsForTarget (this);
    commands.setFirstCommandTarget (this);
    setWantsKeyboardFocus (true);   // the key mappings listen on the window (MainWindow)

    projectState.addChangeListener (this);
    pluginWindows = std::make_unique<PluginWindows> (projectState, commands, *this);
    tuner = std::make_unique<TunerHost> (projectState.engine(), commands, *this);
    tuner->onClose = [this] { if (transportBar != nullptr) transportBar->refreshTunerButton(); };
    channelMeter = std::make_unique<ChannelMeterHost> (projectState, commands, *this);
    midiMonitor = std::make_unique<MIDIMonitorHost> (projectState.engine().midiInputs().monitorFeed(), commands, *this);
    silenceStrip = std::make_unique<SilenceStripHost> (projectState, commands, *this);
    clipPitch = std::make_unique<ClipPitchHost> (projectState, commands, *this);
    projectState.engine().midiInputs().onStatusChanged = [this]
    {
        if (midiIndicator != nullptr)
        {
            resized();
            midiIndicator->repaint();
        }
    };
    projectState.engine().araTempoBridge().onPortTaken = [this] (const juce::String& instrument)
    {
        UpdateNotice::show (*this, instrument, trFormat ("Another app is using the ARA bridge of %@.", { instrument }) + "\n"
                                                   + trFormat ("%@ may take the tempos of that app's song. Quit that app, then open the project again.", { instrument }));
    };
    if (auto* chat = ChatCenter::instance())
        chat->addChangeListener (this);
    updateContent();
    setSize (1400, 900);
    exportGuard = std::make_unique<ExportGuard> (projectState, *this, [this] { return relaunch(); });
}

MainDAWView::~MainDAWView()
{
    exportGuard = nullptr;
    if (auto* chat = ChatCenter::instance())
        chat->removeChangeListener (this);
    chatWindow = nullptr;
    chatPanel = nullptr;
    projectState.engine().midiInputs().onStatusChanged = nullptr;
    projectState.engine().araTempoBridge().onPortTaken = nullptr;
    pluginWindows = nullptr;
    tuner = nullptr;
    midiMonitor = nullptr;
    clipPitch = nullptr;
    silenceStrip = nullptr;
    projectState.removeChangeListener (this);
}

/** The tuning fork. Opening the tuner listens to the selected track's input
    when that track is armed, otherwise to the last chosen input. */
void MainDAWView::toggleTuner()
{
    if (tuner->isVisible())
    {
        tuner->hide();
        return;
    }
    const auto& doc = projectState.document();
    for (const auto& track : doc.tracks)
        if (doc.selectedTrackId.has_value() && track.id == *doc.selectedTrackId && track.isRecordArmed)
        {
            // An armed take is played into its track's input.
            const auto* parent = Takes::parentOf (doc, track);
            tuner->select ((int) (parent != nullptr ? *parent : track).inputChannelIndex);
        }
    tuner->show();
}

void MainDAWView::updateChat()
{
    auto* chat = ChatCenter::instance();
    if (chat == nullptr)
        return;
    const bool floating = chat->layout() == ChatLayout::floating;
    const bool showPanel = chat->isVisible() && ! floating && arranger != nullptr;
    const bool docked = chat->layout() == ChatLayout::docked;
    bool layoutChanged = false;
    if (showPanel && chatPanel == nullptr)
    {
        chatPanel = std::make_unique<ChatPanel> (*chat, false);
        chatPanel->onWidthChanged = [this] { resized(); };
        addAndMakeVisible (*chatPanel);
        layoutChanged = true;
        juce::Component::SafePointer<ChatPanel> panel (chatPanel.get());
        juce::MessageManager::callAsync ([panel] { if (panel != nullptr) panel->focusInput(); });
    }
    else if (! showPanel && chatPanel != nullptr)
    {
        chatPanel.reset();
        layoutChanged = true;
    }
    if (chatDocked != docked)
    {
        chatDocked = docked;
        layoutChanged = true;
    }

    const bool showWindow = chat->isVisible() && floating;
    if (showWindow && chatWindow == nullptr)
    {
        chatWindow = std::make_unique<ChatWindow> (*chat);
        chatWindow->setVisible (true);
        // Stays in front of the main window and is minimised with it, as the plug-in windows.
        if (auto* top = getTopLevelComponent())
            ProcessUtils::setOwnerWindow (chatWindow->getWindowHandle(), top->getWindowHandle());
        chatWindow->toFront (true);
    }
    else if (! showWindow && chatWindow != nullptr)
        chatWindow.reset();

    if (transportBar != nullptr)
        transportBar->refreshChatButton();
    if (layoutChanged)
        resized();
}

void MainDAWView::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (auto* chat = ChatCenter::instance(); chat != nullptr && source == chat)
    {
        updateChat();
        return;
    }
    updateContent();
    commands.commandStatusChanged();
    repaint();
}

void MainDAWView::updateContent()
{
    if (projectState.isProjectOpen())
    {
        selectionView.reset();
        if (arranger == nullptr)
        {
            transportBar = std::make_unique<TransportBar> (projectState, audio);
            transportBar->onShowSettings = [this] { showSettings(); };
            transportBar->onToggleTuner = [this] { toggleTuner(); };
            transportBar->isTunerShown = [this] { return tuner->isVisible(); };
            transportBar->onToggleChat = [this] { commands.invokeDirectly (toggleChat, false); };
            transportBar->isChatShown = [] { auto* chat = ChatCenter::instance(); return chat != nullptr && chat->isVisible(); };
            transportBar->isChatResponding = [] { auto* chat = ChatCenter::instance(); return chat != nullptr && chat->isResponding(); };
            arranger = std::make_unique<ArrangerView> (projectState);
            mixer = std::make_unique<MixerView> (projectState, *channelMeter);
            loadIndicator = std::make_unique<AudioLoadIndicator> (projectState.engine().loadMonitor());
            midiIndicator = std::make_unique<MIDIInputIndicator> (projectState.engine().midiInputs());
            midiIndicator->onClick = [this] { midiMonitor->toggle(); };
            arranger->onShowInMixer = [this] (const juce::String& rowID) { mixer->showInMixer (rowID); };
            // The mixer may grow until the tracks above reach their least height.
            mixer->growthLimit = [this] { return std::max (0, arranger->getHeight() - minimumArrangerHeight); };
            mixer->onHeightChanged = [this] { resized(); };
            addAndMakeVisible (*transportBar);
            addAndMakeVisible (*arranger);
            addAndMakeVisible (*mixer);
            addAndMakeVisible (*loadIndicator);
            addAndMakeVisible (*midiIndicator);
        }
    }
    else
    {
        loadIndicator.reset();
        midiIndicator.reset();
        mixer.reset();
        transportBar.reset();
        arranger.reset();
        if (selectionView == nullptr)
        {
            selectionView = std::make_unique<ProjectSelectionView> (projectState, recentProjects);
            addAndMakeVisible (*selectionView);
        }
    }
    updateChat();
    resized();
    updateWindowTitle();
}

void MainDAWView::updateWindowTitle()
{
    if (auto* window = findParentComponentOfClass<juce::DocumentWindow>())
    {
        const auto name = projectState.openProjectName();
        window->setName (name.isNotEmpty() ? "MyDAW - " + name : tr ("MyDAW - Professional Audio Workstation"));
    }
}

void MainDAWView::paint (juce::Graphics& g)
{
    g.fillAll (Theme::windowBackground);
    if (statusBounds.isEmpty())
        return;

    // Status bar: the audio device and its inputs, and the transport keys.
    using namespace Theme;
    g.setColour (statusBackground);
    g.fillRect (statusBounds);
    g.setColour (white (0.08));
    g.drawRect (statusBounds, 1);
    auto* device = audio.manager().getCurrentAudioDevice();
    const int inputs = projectState.engine().inputChannelCount();
    const bool active = device != nullptr && device->isPlaying() && inputs > 0;
    auto r = statusBounds.reduced (12, 0);
    g.setColour (active ? green : red);
    g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ (float) r.getX() + 3.5f, (float) r.getCentreY() }));
    g.setColour (white (0.85));
    g.setFont (font (10.0f, true));
    const auto deviceText = (device != nullptr ? device->getName() : tr ("No Device")) + " (" + juce::String (inputs) + " In)";
    g.drawText (deviceText, r.withTrimmedLeft (13), juce::Justification::centredLeft);
    for (const int dividerX : { statusDividerX, midiDividerX })
        if (dividerX >= 0)
        {
            g.setColour (white (0.15));
            g.fillRect (dividerX, statusBounds.getCentreY() - 6, 1, 12);
        }

    g.setColour (white (0.4));
    g.setFont (font (9.0f));
    const juce::String keys[] = { tr ("Space: Play/Stop"), tr ("Rewind: |<<"), tr ("[R]: Arm Record") };
    int x = r.getRight();
    for (int i = 2; i >= 0; --i)
    {
        const int w = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font (9.0f), keys[i])) + 2;
        x -= w;
        g.drawText (keys[i], x, r.getY(), w, r.getHeight(), juce::Justification::centredLeft);
        x -= 12;
    }
}

void MainDAWView::showSettings()
{
    juce::Component::SafePointer<MainDAWView> self (this);
    SettingsDialog::show (this, audio, projectState, [self] (bool needsRestart)
    {
        if (self == nullptr)
            return;
        self->repaint();
        if (needsRestart)
            self->promptRestart();
    });
}

void MainDAWView::paintOverChildren (juce::Graphics& g)
{
    // "Project saved." and the like in the middle of the window (showBriefMessage).
    const auto& message = projectState.saveConfirmationMessage();
    if (message.isEmpty())
        return;
    const juce::Font font (Theme::font (14.0f, true));
    const auto textWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, message));
    auto box = juce::Rectangle<int> (textWidth + 40, 36).withCentre (getLocalBounds().getCentre());
    g.setColour (juce::Colours::black.withAlpha (0.75f));
    g.fillRoundedRectangle (box.toFloat(), 8.0f);
    g.setColour (juce::Colours::white);
    g.setFont (font);
    g.drawText (message, box, juce::Justification::centred);
}

void MainDAWView::resized()
{
    statusBounds = {};
    statusDividerX = -1;
    midiDividerX = -1;
    if (selectionView != nullptr)
        selectionView->setBounds (getLocalBounds());
    if (arranger != nullptr)
    {
        auto area = getLocalBounds();
        transportBar->setBounds (area.removeFromTop (TransportBar::preferredHeight));
        statusBounds = area.removeFromBottom (24);
        // The chat: a column that narrows the arranger and mixer (side panel), or over them (overlay).
        if (chatPanel != nullptr)
        {
            const int width = std::min (ChatPanel::preferredWidth(), std::max (300, area.getWidth() - 200));
            if (chatDocked)
                chatPanel->setBounds (area.removeFromRight (width));
            else
                chatPanel->setBounds (area.withLeft (area.getRight() - width));
        }
        // The mixer between the arranger and the status bar; a window too low
        // for both squeezes the mixer before the tracks.
        const int mixerHeight = std::min (mixer->preferredHeight(),
                                          std::max (MixerView::collapsedHeight, area.getHeight() - minimumArrangerHeight));
        mixer->setBounds (area.removeFromBottom (mixerHeight));
        arranger->setBounds (area);
        if (chatPanel != nullptr && ! chatDocked)
            chatPanel->toFront (false);

        // Status bar: device | CPU indicator (HStack spacing 16).
        auto* device = audio.manager().getCurrentAudioDevice();
        const auto deviceText = (device != nullptr ? device->getName() : tr ("No Device"))
                                + " (" + juce::String (projectState.engine().inputChannelCount()) + " In)";
        const int deviceWidth = 13 + juce::roundToInt (juce::GlyphArrangement::getStringWidth (Theme::font (10.0f, true), deviceText));
        statusDividerX = statusBounds.getX() + 12 + deviceWidth + 16;
        // Then the MIDI inputs, then the audio load (HStack spacing 16, dividers between).
        const int midiWidth = midiIndicator->preferredWidth();
        midiIndicator->setBounds (statusDividerX + 1 + 16, statusBounds.getCentreY() - 7, midiWidth, 14);
        midiDividerX = midiIndicator->getRight() + 16;
        const int width = loadIndicator->preferredWidth();
        loadIndicator->setBounds (midiDividerX + 1 + 16, statusBounds.getCentreY() - 7, width, 14);
    }
}

// MARK: Commands

void MainDAWView::getAllCommands (juce::Array<juce::CommandID>& ids)
{
    ids.addArray ({ newProject, openProject, saveProject, saveProjectAs, importMidi, exportMix,
                    optimizeRecordings, moveUnusedRecordings, settings, exitApp,
                    undoClipEdit, redoClipEdit, help, checkForUpdates, about, playStop, recordStart, rewind,
                    cutClips, copyClips, pasteClips, selectAllClips, splitClips, duplicateClips, muteClips,
                    deleteClips, clearSelection, mergeClips, toggleChat, exportMidiFiles, showMidiMonitor });
}

void MainDAWView::getCommandInfo (juce::CommandID id, juce::ApplicationCommandInfo& info)
{
    using juce::ModifierKeys;
    const auto ctrl = ModifierKeys::commandModifier;
    const auto ctrlShift = ModifierKeys::commandModifier | ModifierKeys::shiftModifier;
    const auto file = "File";
    const auto edit = "Edit";

    switch (id)
    {
        case newProject:
            info.setInfo (tr ("New Project…"), {}, file, 0);
            info.addDefaultKeypress ('n', ctrl);
            break;
        case openProject:
            info.setInfo (tr ("Open Project…"), {}, file, 0);
            info.addDefaultKeypress ('o', ctrl);
            break;
        case saveProject:
            info.setInfo (tr ("Save Project…"), {}, file, 0);
            info.addDefaultKeypress ('s', ctrl);
            // Not while playing, as on the Mac (the buttons are off then, too).
            info.setActive (! projectState.engine().isPlaying());
            break;
        case saveProjectAs:
            info.setInfo (tr ("Save Project As…"), {}, file, 0);
            info.addDefaultKeypress ('s', ctrlShift);
            info.setActive (! projectState.engine().isPlaying());
            break;
        case importMidi:
            info.setInfo (tr ("Import MIDI File…"), {}, file, 0);
            info.setActive (projectState.canChangeInstrument());
            break;
        case exportMidiFiles:
            info.setInfo (tr ("Export MIDI Files by Track"), {}, file, 0);
            info.setActive (projectState.isProjectOpen() && projectState.canChangeInstrument());
            break;
        case showMidiMonitor:
            info.setInfo (tr ("MIDI Monitor"), {}, "Window", 0);
            break;
        case exportMix:
            info.setInfo (tr ("Export Master Mix…"), {}, file, 0);
            info.setActive (projectState.isProjectOpen() && ! projectState.engine().isPlaying());
            break;
        case optimizeRecordings:
            info.setInfo (tr ("Optimize Recordings to Minimum Size"), {}, file, 0);
            info.setActive (projectState.canManageRecordings());
            break;
        case moveUnusedRecordings:
            info.setInfo (tr ("Move Unused Recordings to Unused Folder"), {}, file, 0);
            info.setActive (projectState.canManageRecordings());
            break;
        case settings:
            info.setInfo (tr ("Settings…"), {}, file, 0);
            info.addDefaultKeypress (',', ctrl);
            info.setActive (! projectState.engine().isPlaying());
            break;
        case exitApp:
            info.setInfo (tr ("Exit"), {}, file, 0);
            break;
        case undoClipEdit:
            info.setInfo (tr ("Undo Clip Edit"), {}, edit, 0);
            info.addDefaultKeypress ('z', ctrl);
            info.setActive (projectState.isProjectOpen() && projectState.canUndo());
            break;
        case redoClipEdit:
            info.setInfo (tr ("Redo Clip Edit"), {}, edit, 0);
            info.addDefaultKeypress ('z', ctrlShift);
            info.addDefaultKeypress ('y', ctrl);
            info.setActive (projectState.isProjectOpen() && projectState.canRedo());
            break;
        case cutClips:
            info.setInfo (tr ("Cut"), {}, edit, 0);
            info.addDefaultKeypress ('x', ctrl);
            info.setActive (projectState.isProjectOpen());
            break;
        case copyClips:
            info.setInfo (tr ("Copy"), {}, edit, 0);
            info.addDefaultKeypress ('c', ctrl);
            info.setActive (projectState.isProjectOpen());
            break;
        case pasteClips:
            info.setInfo (tr ("Paste at Playhead"), {}, edit, 0);
            info.addDefaultKeypress ('v', ctrl);
            info.setActive (projectState.isProjectOpen());
            break;
        case selectAllClips:
            info.setInfo (tr ("Select All"), {}, edit, 0);
            info.addDefaultKeypress ('a', ctrl);
            info.setActive (projectState.isProjectOpen());
            break;
        case splitClips:
            info.setInfo (tr ("Split at Cursor"), {}, edit, 0);
            info.addDefaultKeypress ('t', ctrl);
            info.setActive (projectState.isProjectOpen());
            break;
        case duplicateClips:
            info.setInfo (tr ("Duplicate Recording"), {}, edit, 0);
            info.addDefaultKeypress ('d', ctrl);
            info.setActive (projectState.isProjectOpen());
            break;
        case muteClips:
            info.setInfo (tr ("Mute Recording"), {}, edit, 0);
            info.addDefaultKeypress ('m', ctrl);
            info.setActive (projectState.isProjectOpen());
            break;
        case deleteClips:
            info.setInfo (tr ("Delete Recording"), {}, edit, 0);
            info.addDefaultKeypress (juce::KeyPress::deleteKey, ModifierKeys::noModifiers);
            info.addDefaultKeypress (juce::KeyPress::backspaceKey, ModifierKeys::noModifiers);
            info.setActive (projectState.isProjectOpen());
            break;
        case mergeClips:
            info.setInfo (tr ("Merge Clips"), {}, edit, 0);
            info.addDefaultKeypress ('j', ctrl);
            info.setActive (projectState.isProjectOpen());
            break;
        case toggleChat:
            info.setInfo (tr ("Chat with Claude"), {}, "View", 0);
            info.addDefaultKeypress ('c', ctrlShift);
            break;
        case clearSelection:
            info.setInfo (tr ("Deselect"), {}, edit, 0);
            info.addDefaultKeypress (juce::KeyPress::escapeKey, ModifierKeys::noModifiers);
            info.setActive (projectState.isProjectOpen());
            break;
        case help:
            info.setInfo (tr ("MyDAW Help"), {}, "Help", 0);
            info.addDefaultKeypress (juce::KeyPress::F1Key, ModifierKeys::noModifiers);
            break;
        case checkForUpdates:
            info.setInfo (tr ("Check for Updates…"), {}, "Help", 0);
            break;
        case about:
            info.setInfo (tr ("About MyDAW"), {}, "Help", 0);
            break;
        // Transport keys (not in a menu, as on the Mac). A text field being
        // edited takes the keys first.
        case playStop:
            info.setInfo (tr ("Start / Pause (Spacebar)"), {}, "Transport", 0);
            info.addDefaultKeypress (juce::KeyPress::spaceKey, ModifierKeys::noModifiers);
            info.setActive (projectState.isProjectOpen());
            break;
        case recordStart:
            info.setInfo (tr ("Record Armed Tracks (R)"), {}, "Transport", 0);
            info.addDefaultKeypress ('r', ModifierKeys::noModifiers);
            info.setActive (projectState.isProjectOpen());
            break;
        case rewind:
            info.setInfo (tr ("Rewind to Song Start (on or before it: to 00:00.000)"), {}, "Transport", 0);
            info.addDefaultKeypress (juce::KeyPress::leftKey, ModifierKeys::noModifiers);
            info.setActive (projectState.isProjectOpen());
            break;
        default:
            break;
    }
}

bool MainDAWView::perform (const InvocationInfo& invocation)
{
    // While the piano roll has the keyboard, the edit keys act on its notes.
    using PianoCommand = PianoRollController::Command;
    auto& piano = projectState.pianoRoll();
    const bool keyRepeat = invocation.isKeyDown && invocation.millisecsSinceKeyPressed != 0;
    switch (invocation.commandID)
    {
        case cutClips:       if (piano.handle (PianoCommand::cut)) return true; break;
        case copyClips:      if (piano.handle (PianoCommand::copy)) return true; break;
        case pasteClips:     if (piano.handle (PianoCommand::paste)) return true; break;
        case selectAllClips: if (piano.handle (PianoCommand::selectAll)) return true; break;
        case clearSelection: if (piano.handle (PianoCommand::clear)) return true; break;
        case deleteClips:    if (piano.handle (PianoCommand::remove)) return true; break;
        case muteClips:
            if (piano.hasKeyboard())
            {
                if (! keyRepeat)
                    piano.handle (PianoCommand::toggleMute);
                return true;
            }
            break;
        case duplicateClips: if (piano.handle (PianoCommand::duplicate)) return true; break;
        case splitClips: case mergeClips:
            if (piano.hasKeyboard())
                return true;
            break;
        default: break;
    }

    switch (invocation.commandID)
    {
        case newProject:    projectState.createNewProject(); return true;
        case openProject:   projectState.openProjectWithChooser(); return true;
        case saveProject:   projectState.saveProjectAndShowConfirmation(); return true;
        case saveProjectAs: projectState.saveProjectAs(); return true;
        case settings:
            showSettings();
            return true;
        case playStop:
            if (! invocation.isKeyDown || invocation.millisecsSinceKeyPressed == 0)   // not on key repeat
                projectState.toggleTransport (false);
            return true;
        case recordStart:
            if (! invocation.isKeyDown || invocation.millisecsSinceKeyPressed == 0)
                projectState.toggleTransport (true);
            return true;
        case rewind:
            projectState.rewindToSongStart();
            return true;
        case undoClipEdit:   projectState.undo(); return true;
        case redoClipEdit:   projectState.redo(); return true;
        case cutClips:       projectState.cutSelection(); return true;
        case copyClips:      projectState.copySelection(); return true;
        case pasteClips:     projectState.paste(); return true;
        case selectAllClips: projectState.selectAllClips(); return true;
        case splitClips:     projectState.splitSelectionAtPlayhead(); return true;
        case duplicateClips: projectState.duplicateSelectedClips(); return true;
        case muteClips:
            if (! invocation.isKeyDown || invocation.millisecsSinceKeyPressed == 0)   // not on key repeat
                projectState.toggleMuteSelectedClips();
            return true;
        case deleteClips:
            // Not for a key pressed in another window, such as a plug-in's.
            if (invocation.invocationMethod == InvocationInfo::fromKeyPress && invocation.originatingComponent != nullptr
                && invocation.originatingComponent->getTopLevelComponent() != getTopLevelComponent())
                return true;
            // The piano roll first (above), then the chords, then the clips and the automation dots.
            if (! projectState.deleteSelectedChords())
                projectState.deleteSelection();
            return true;
        case clearSelection:
            projectState.clearSelection();
            projectState.clearChordSelection();
            return true;
        case mergeClips:     projectState.mergeSelectedMIDIClips(); return true;
        case toggleChat:
            if (auto* chat = ChatCenter::instance())
            {
                chat->toggleVisible();
                if (chat->isVisible() && chatWindow != nullptr)
                    chatWindow->toFront (true);
            }
            return true;
        case importMidi:     projectState.chooseMIDIFileToImport(); return true;
        case exportMidiFiles: projectState.exportMIDIFiles(); return true;
        case showMidiMonitor: midiMonitor->show(); return true;
        case exportMix:      MasterExportDialog::show (this, projectState); return true;
        case optimizeRecordings:   projectState.optimizeRecordings(); return true;
        case moveUnusedRecordings: projectState.moveUnusedRecordings(); return true;
        case exitApp:
            juce::JUCEApplication::getInstance()->systemRequestedQuit();
            return true;
        case help:
        {
            const bool japanese = Localization::current() == AppLanguage::japanese;
            const auto installed = juce::File::getSpecialLocation (juce::File::currentExecutableFile)
                                       .getSiblingFile (japanese ? AppInfo::manualFileJapanese : AppInfo::manualFileEnglish);
            if (! (installed.existsAsFile() && installed.startAsProcess()))
                juce::URL (japanese ? AppInfo::manualUrlJapanese : AppInfo::manualUrlEnglish).launchInDefaultBrowser();
            return true;
        }
        case checkForUpdates:
            UpdateChecker::checkForUpdates (this);
            return true;
        case about:
            AboutDialog::show (this);
            return true;
        default:
            return false;
    }
}

// MARK: Menus

juce::StringArray MainDAWView::getMenuBarNames()
{
    return { tr ("File"), tr ("Edit"), tr ("Window"), tr ("Help") };
}

juce::PopupMenu MainDAWView::getMenuForIndex (int index, const juce::String&)
{
    juce::PopupMenu menu;
    switch (index)
    {
        case 0:
            menu.addCommandItem (&commands, newProject);
            menu.addCommandItem (&commands, openProject);
            menu.addCommandItem (&commands, saveProject);
            menu.addCommandItem (&commands, saveProjectAs);
            menu.addSeparator();
            menu.addCommandItem (&commands, importMidi);
            menu.addCommandItem (&commands, exportMidiFiles);
            menu.addCommandItem (&commands, exportMix);
            menu.addSeparator();
            menu.addCommandItem (&commands, optimizeRecordings);
            menu.addCommandItem (&commands, moveUnusedRecordings);
            menu.addSeparator();
            menu.addCommandItem (&commands, settings);
            menu.addSeparator();
            menu.addCommandItem (&commands, exitApp);
            break;
        case 1:
            menu.addCommandItem (&commands, undoClipEdit);
            menu.addCommandItem (&commands, redoClipEdit);
            break;
        case 2:
            menu.addCommandItem (&commands, showMidiMonitor);
            break;
        case 3:
            menu.addCommandItem (&commands, help);
            menu.addCommandItem (&commands, checkForUpdates);
            menu.addSeparator();
            menu.addCommandItem (&commands, about);
            break;
        default:
            break;
    }
    return menu;
}

// MARK: Restart

void MainDAWView::promptRestart()
{
    // As promptRestartForAudioSettings: no Cancel, since the new language is
    // already chosen; a failed save asks again.
    juce::Component::SafePointer<MainDAWView> self (this);
    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::InfoIcon)
                       .withTitle (tr ("Restart MyDAW to apply the new settings?"))
                       .withMessage (tr ("MyDAW needs to restart for the new language to take effect. Save the project before restarting?"))
                       .withButton (tr ("Save and Restart"))
                       .withButton (tr ("Restart Without Saving"))
                       .withAssociatedComponent (this);
    juce::AlertWindow::showAsync (options, [self] (int result)
    {
        if (self == nullptr)
            return;
        if (result == 1 && self->projectState.isProjectOpen() && ! self->projectState.stopRecordingAndSave())
        {
            self->promptRestart();
            return;
        }
        self->relaunch();
    });
}

/** False, with a message, when the new process could not be started. */
bool MainDAWView::relaunch()
{
    // The new process waits for this one to end before it starts (Main.cpp),
    // so the settings file and the audio device are free by then.
    juce::StringArray arguments;
    if (projectState.isProjectOpen())
        arguments.add (projectState.projectFile().getFullPathName().quoted());
    arguments.add ("--wait-for-pid");
    arguments.add (juce::String ((juce::int64) ProcessUtils::currentProcessId()));

    const auto exe = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    if (! exe.startAsProcess (arguments.joinIntoString (" ")))
    {
        ProjectState::presentError (trFormat ("MyDAW could not restart itself. Please quit and reopen it manually.\n\n%@",
                                              { exe.getFullPathName() }));
        return false;
    }
    projectState.endSession();
    juce::JUCEApplication::getInstance()->quit();
    return true;
}
} // namespace mydaw
