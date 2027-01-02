// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Per-user settings (the Mac version's UserDefaults), stored in
// %APPDATA%\MyDAW\MyDAW.settings. Created by the application in initialise()
// and destroyed in shutdown(), so it never outlives the message loop.

#pragma once

#include <juce_data_structures/juce_data_structures.h>

namespace mydaw
{
class AppSettings
{
public:
    AppSettings();
    ~AppSettings();

    /** The instance made by the application; asserts if there is none. */
    static AppSettings& get();

    juce::PropertiesFile& properties();
    void saveNow();

    // Keys (named after the Mac version's UserDefaults keys where there is one)
    static constexpr const char* languageKey = "language";                       // "en" / "ja"; absent: the system's
    static constexpr const char* audioDeviceStateKey = "audioDeviceState";       // AudioDeviceManager XML
    static constexpr const char* recentProjectsKey = "MyDAW.recentProjects";     // JSON
    static constexpr const char* recordRollbackBarsKey = "MyDAW.recordRollbackBars";
    static constexpr const char* recordRollbackKey = "MyDAW.recordRollback";     // bool
    static constexpr const char* autosaveIntervalKey = "MyDAW.autosaveIntervalMinutes";   // 1-60, default 5
    static constexpr const char* autosaveFileCountKey = "MyDAW.autosaveFileCount";        // 5-99, default 20
    static constexpr const char* snapToGridKey = "MyDAW.snapToGrid";             // bool, default true
    static constexpr const char* autoScrollKey = "MyDAW.autoScroll";             // bool, default true
    static constexpr const char* midiRecordModeKey = "MyDAW.midiRecordMode";     // "overdub" (default) / "replace"
    static constexpr const char* stripSilenceThresholdKey = "MyDAW.stripSilenceThresholdDB";       // default -72
    static constexpr const char* stripSilenceMinimumKey = "MyDAW.stripSilenceMinimumDuration";     // seconds, default 1
    static constexpr const char* stripSilenceFadeKey = "MyDAW.stripSilenceFadeMilliseconds";       // default 10
    static constexpr const char* stripSilenceMidpointKey = "MyDAW.stripSilenceFadeMidpoint";       // 0.05-0.95, default 0.5
    static constexpr const char* stripSilenceWindowKey = "MyDAWStripSilenceWindow";                // the window's place
    static constexpr const char* usesARAPluginsKey = "MyDAW.usesARAPlugins";     // bool, default true
    static constexpr const char* clipPitchWindowKey = "MyDAWClipPitchWindow";                      // the window's place
    static constexpr const char* mixerHeightKey = "mixer.height";                                  // default 460
    static constexpr const char* mixerPluginSectionHeightKey = "mixer.pluginSectionHeight";        // default 110
    static constexpr const char* mixerSendSectionHeightKey = "mixer.sendSectionHeight";            // default 80
    static constexpr const char* mixerCollapsedKey = "mixer.collapsed";                            // bool, default false
    static constexpr const char* pianoRollLaneHeightKey = "pianoRoll.laneHeight";                // 40-160, default 80
    static constexpr const char* pianoRollLanesKey = "pianoRoll.lanes";                          // "velocity,pitchBend,cc1,…"; absent: the default tabs
    static constexpr const char* pianoRollChordLaneKey = "pianoRoll.chordLane";                  // bool, default true
    static constexpr const char* midiMonitorWindowKey = "MyDAWMIDIMonitorWindow";                // the window's place and size
    static constexpr const char* masterLaneCollapsedKey = "arranger.masterLaneCollapsed";          // bool, default false
    static constexpr const char* updateCheckLastDateKey = "UpdateCheckLastDate";                  // ms since 1970 (UpdateChecker)
    static constexpr const char* externalControlEnabledKey = "MyDAW.externalControlEnabled";       // bool, default false
    static constexpr const char* chatAutoAllowMyDAWKey = "MyDAW.chatAutoAllowMyDAW";             // bool, default false
    static constexpr const char* chatAutoAllowAllKey = "MyDAW.chatAutoAllowAll";                 // bool, default false
    static constexpr const char* chatFontSizeKey = "MyDAW.chatFontSize";                         // default 12
    static constexpr const char* chatWidthKey = "MyDAW.chatWidth";                               // default 420
    static constexpr const char* chatLayoutKey = "MyDAW.chatLayout";                               // overlay (default) / docked / floating
    static constexpr const char* updateCheckTestVersionKey = "UpdateCheckTestVersion";            // testing only (UpdateChecker)

private:
    juce::ApplicationProperties applicationProperties;
    static AppSettings* instance;

    JUCE_DECLARE_NON_COPYABLE (AppSettings)
};
} // namespace mydaw
