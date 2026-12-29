// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Saves the open project to its autosave folder at the set interval, but never
// while MyDAW plays or records: a save that came due meanwhile is made after
// the stop (AutosaveController in the Mac version's Autosave.swift). The whole
// save runs on the message thread, as playback, recording, edits and external
// commands do, so none of them can start or change the project before it is
// done.

#pragma once

#include "ProjectDocument.h"
#include "../Audio/AudioEngine.h"

#include <juce_events/juce_events.h>

namespace mydaw
{
class ProjectState;

/** MyDAW's own settings, not the project's. */
namespace AutosaveSettings
{
constexpr int minimumInterval = 1, maximumInterval = 60;   // minutes
constexpr int minimumFiles = 5, maximumFiles = 99;
int intervalMinutes();
void setIntervalMinutes (int minutes);
/** Files kept for each project. */
int fileCount();
void setFileCount (int count);
} // namespace AutosaveSettings

class AutosaveController final : private juce::Timer,
                                 private AudioEngine::Listener
{
public:
    explicit AutosaveController (ProjectState& state);
    ~AutosaveController() override;

    /** A project was opened or saved: document is what its file holds. */
    void projectSaved (const ProjectDocument& document, bool isNewlyOpened = false);

    void saveIfDue();

private:
    ProjectState& state;
    /** The interval counts from here (time since startup, unaffected by
        changes of the clock). */
    double intervalStart;
    /** The content of the last save of either kind. */
    juce::String savedContent;
    bool hasReportedFailure = false;

    void timerCallback() override;
    void transportStateChanged() override;

    JUCE_DECLARE_WEAK_REFERENCEABLE (AutosaveController)
    JUCE_DECLARE_NON_COPYABLE (AutosaveController)
};
} // namespace mydaw
