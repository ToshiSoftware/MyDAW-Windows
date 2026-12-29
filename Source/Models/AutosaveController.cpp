// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "AutosaveController.h"
#include "AppSettings.h"
#include "AutosaveFiles.h"
#include "ProjectState.h"

namespace mydaw
{
int AutosaveSettings::intervalMinutes()
{
    return juce::jlimit (minimumInterval, maximumInterval,
                         AppSettings::get().properties().getIntValue (AppSettings::autosaveIntervalKey, 5));
}

void AutosaveSettings::setIntervalMinutes (int minutes)
{
    AppSettings::get().properties().setValue (AppSettings::autosaveIntervalKey,
                                              juce::jlimit (minimumInterval, maximumInterval, minutes));
}

int AutosaveSettings::fileCount()
{
    return juce::jlimit (minimumFiles, maximumFiles,
                         AppSettings::get().properties().getIntValue (AppSettings::autosaveFileCountKey, 20));
}

void AutosaveSettings::setFileCount (int count)
{
    AppSettings::get().properties().setValue (AppSettings::autosaveFileCountKey,
                                              juce::jlimit (minimumFiles, maximumFiles, count));
}

//==============================================================================
AutosaveController::AutosaveController (ProjectState& projectState)
    : state (projectState), intervalStart (juce::Time::getMillisecondCounterHiRes())
{
    state.engine().addListener (this);
    startTimer (1000);
}

AutosaveController::~AutosaveController()
{
    stopTimer();
    state.engine().removeListener (this);
}

void AutosaveController::projectSaved (const ProjectDocument& document, bool isNewlyOpened)
{
    savedContent = document.contentJSON();
    if (isNewlyOpened)
    {
        intervalStart = juce::Time::getMillisecondCounterHiRes();
        hasReportedFailure = false;
    }
}

void AutosaveController::timerCallback()
{
    state.updateSessionActivity();
    saveIfDue();
}

void AutosaveController::transportStateChanged()
{
    state.updateSessionActivity();
    // A save due by the stop is made right after it, once the engine has
    // handed over the takes.
    if (! state.engine().isPlaying())
        juce::MessageManager::callAsync ([weak = juce::WeakReference<AutosaveController> (this)]
        {
            if (auto* self = weak.get())
                self->saveIfDue();
        });
}

void AutosaveController::saveIfDue()
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    if (now - intervalStart < AutosaveSettings::intervalMinutes() * 60000.0 || ! state.canAutosave())
        return;
    intervalStart = now;
    auto document = state.makeProjectDocument();
    const auto content = document.contentJSON();
    if (content == savedContent)
        return;
    document.autosaveOf = state.projectFile().getFileName();
    if (AutosaveFiles::write (document.toJSON(), state.openProjectName(), state.projectFolder(),
                              juce::Time::getCurrentTime(), AutosaveSettings::fileCount()))
    {
        savedContent = content;
        hasReportedFailure = false;
        return;
    }
    juce::Logger::writeToLog ("Autosave failed: " + AutosaveFiles::folder (state.projectFolder()).getFullPathName());
    // Once, until a save works again: the user may be busy playing.
    if (! hasReportedFailure)
    {
        hasReportedFailure = true;
        state.showAutosaveFailure();
    }
}
} // namespace mydaw
