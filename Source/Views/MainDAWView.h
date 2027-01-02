// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The main window's content (MainDAWView.swift and the menu commands of
// MyDAWApp.swift): the start screen while no project is open, the project
// otherwise (transport bar, arranger, mixer, status bar), plus the File / Edit / Help
// menus and the transport keys (Space, R, Left).

#pragma once

#include "../Audio/AudioDeviceService.h"
#include "../Chat/ChatPanel.h"
#include "../Models/ProjectState.h"
#include "../Models/RecentProjects.h"
#include "ArrangerView.h"
#include "AudioLoadIndicator.h"
#include "ClipPitchWindow.h"
#include "ExportGuard.h"
#include "MIDIInputIndicator.h"
#include "MIDIMonitorWindow.h"
#include "MixerView.h"
#include "PluginWindow.h"
#include "ProjectSelectionView.h"
#include "SilenceStripWindow.h"
#include "TransportBar.h"
#include "TunerWindow.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class MainDAWView : public juce::Component,
                    public juce::ApplicationCommandTarget,
                    public juce::MenuBarModel,
                    private juce::ChangeListener
{
public:
    enum CommandIDs
    {
        newProject = 0x2000,
        openProject,
        saveProject,
        saveProjectAs,
        importMidi,
        exportMix,
        optimizeRecordings,
        moveUnusedRecordings,
        settings,
        exitApp,
        undoClipEdit,
        redoClipEdit,
        help,
        checkForUpdates,
        about,
        playStop,
        recordStart,
        rewind,
        // Clip editing keys (not in a menu, as on the Mac).
        cutClips,
        copyClips,
        pasteClips,
        selectAllClips,
        splitClips,
        duplicateClips,
        muteClips,
        deleteClips,
        clearSelection,
        mergeClips,
        toggleChat,   // Ctrl+Shift+C
        exportMidiFiles,
        showMidiMonitor
    };

    MainDAWView (AudioDeviceService& audio, ProjectState& state, RecentProjects& recent);
    ~MainDAWView() override;

    juce::ApplicationCommandManager& commandManager() { return commands; }

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override { updateWindowTitle(); }

    // ApplicationCommandTarget
    juce::ApplicationCommandTarget* getNextCommandTarget() override { return nullptr; }
    void getAllCommands (juce::Array<juce::CommandID>&) override;
    void getCommandInfo (juce::CommandID, juce::ApplicationCommandInfo&) override;
    bool perform (const InvocationInfo&) override;

    // MenuBarModel
    juce::StringArray getMenuBarNames() override;
    juce::PopupMenu getMenuForIndex (int index, const juce::String& name) override;
    void menuItemSelected (int, int) override {}

    /** After a language change: asks whether to save, then restarts MyDAW. */
    void promptRestart();

private:
    AudioDeviceService& audio;
    ProjectState& projectState;
    RecentProjects& recentProjects;
    juce::ApplicationCommandManager commands;
    juce::TooltipWindow tooltips { this, 600 };
    std::unique_ptr<ProjectSelectionView> selectionView;
    std::unique_ptr<TransportBar> transportBar;
    std::unique_ptr<ArrangerView> arranger;
    std::unique_ptr<ChannelMeterHost> channelMeter;   // outlives the mixer
    std::unique_ptr<MixerView> mixer;
    std::unique_ptr<AudioLoadIndicator> loadIndicator;
    std::unique_ptr<MIDIInputIndicator> midiIndicator;
    std::unique_ptr<PluginWindows> pluginWindows;
    std::unique_ptr<TunerHost> tuner;
    void toggleTuner();
    std::unique_ptr<MIDIMonitorHost> midiMonitor;
    std::unique_ptr<SilenceStripHost> silenceStrip;
    std::unique_ptr<ClipPitchHost> clipPitch;
    // The chat: over or beside the arranger, or in its own window.
    std::unique_ptr<ChatPanel> chatPanel;
    std::unique_ptr<ChatWindow> chatWindow;
    bool chatDocked = false;
    void updateChat();
    juce::Rectangle<int> statusBounds;
    int statusDividerX = -1;   // between the device and the MIDI inputs
    int midiDividerX = -1;     // between the MIDI inputs and the CPU indicator
    /** The arranger's least height (MainDAWView.minimumArrangerHeight). */
    static constexpr int minimumArrangerHeight = 180;
    void showSettings();

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void updateContent();
    void updateWindowTitle();
    bool relaunch();
    std::unique_ptr<ExportGuard> exportGuard;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainDAWView)
};
} // namespace mydaw
