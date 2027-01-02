// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Autosaves and recovery (the parts of the Mac version's ProjectState.swift
// and SessionRecord.swift that need the open project or a dialog). The design
// is the Mac version's docs/AUTOSAVE_PLAN_jp.md.

#include "ProjectState.h"
#include "AutosaveFiles.h"
#include "Localization.h"
#include "Takes.h"
#include "../Audio/AudioDeviceService.h"
#include "../Audio/AudioEngine.h"

#include <algorithm>
#include <utility>

namespace mydaw
{
namespace
{
using Choice = RecoveryPlan::Choice;

/** Date and time to the second, in the GUI language. */
juce::String longDate (juce::Time time)
{
    const auto clock = time.formatted ("%H:%M:%S");
    if (Localization::current() == AppLanguage::japanese)
        return juce::String (time.getYear()) + juce::String::fromUTF8 ("年") + juce::String (time.getMonth() + 1)
             + juce::String::fromUTF8 ("月") + juce::String (time.getDayOfMonth()) + juce::String::fromUTF8 ("日 ") + clock;
    return time.getMonthName (false) + " " + juce::String (time.getDayOfMonth()) + ", " + juce::String (time.getYear()) + ", " + clock;
}

juce::String activityText (SessionRecord::Activity activity)
{
    switch (activity)
    {
        case SessionRecord::Activity::opening:   return tr ("opening the project");
        case SessionRecord::Activity::playing:   return tr ("playing");
        case SessionRecord::Activity::recording: return tr ("recording");
        case SessionRecord::Activity::stopped:   break;
    }
    return tr ("stopped");
}

/** The report shown at the launch after an abnormal end. */
class RecoveryReport final : public juce::AlertWindow
{
public:
    /** What a button returns: its choice + 1 (0 is no answer). */
    static int resultFor (Choice choice) { return (int) choice + 1; }

    explicit RecoveryReport (const RecoveryPlan& plan)
        : juce::AlertWindow (tr ("MyDAW did not quit normally last time."), messageFor (plan), juce::MessageBoxIconType::WarningIcon)
    {
        if (! plan.unusedRecordings.isEmpty())
        {
            heading.setText (tr ("Recordings not used by any clip (in the Recordings folder; they can be imported):"), juce::dontSendNotification);
            heading.setFont (juce::Font (juce::FontOptions (12.5f)));
            heading.setMinimumHorizontalScale (1.0f);   // wrapped, not squeezed onto one line
            heading.setSize (460, 36);
            addCustomComponent (&heading);
            list.setMultiLine (true, false);
            list.setReadOnly (true);
            list.setCaretVisible (false);
            list.setScrollbarsShown (true);
            list.setEscapeAndReturnKeysConsumed (false);
            list.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
            list.setText (plan.unusedRecordings.joinIntoString ("\n"), false);
            list.setSize (460, juce::jlimit (28, 130, plan.unusedRecordings.size() * 16 + 14));
            addCustomComponent (&list);
        }
        if (plan.crashReport.has_value())
        {
            crashReport.setButtonText (tr ("Show Crash Report in Explorer"));
            crashReport.onClick = [report = *plan.crashReport] { report.revealToUser(); };
            crashReport.setSize (260, 24);
            addCustomComponent (&crashReport);
        }

        // The suggested one first: Return chooses it, and it is highlighted.
        const auto suggested = plan.defaultChoice();
        auto choices = plan.choices();
        std::stable_partition (choices.begin(), choices.end(), [suggested] (Choice c) { return c == suggested; });
        for (const auto choice : choices)
        {
            const auto label = choice == Choice::restore  ? tr ("Restore: Open Last Autosave")
                            : choice == Choice::openSaved ? tr ("Open Last Manual Save")
                                                          : tr ("Don't Open");
            addButton (label, resultFor (choice),
                       choice == suggested ? juce::KeyPress (juce::KeyPress::returnKey) : juce::KeyPress(),
                       choice == Choice::dontOpen ? juce::KeyPress (juce::KeyPress::escapeKey) : juce::KeyPress());
        }
    }

    /** MyDAW can be closed without an answer; the report then comes again.
        (While a modal window is up, JUCE ignores the close button of a window
        that events may not go to.) */
    bool canModalEventBeSentToComponent (const juce::Component* target) override
    {
        return target != nullptr && target->isOnDesktop() && dynamic_cast<const juce::DocumentWindow*> (target) != nullptr;
    }

    /** Alt+F4 here closes MyDAW, too. */
    void userTriedToCloseWindow() override
    {
        if (auto* app = juce::JUCEApplicationBase::getInstance())
            app->systemRequestedQuit();
    }

private:
    juce::Label heading;
    juce::TextEditor list;
    juce::TextButton crashReport;

    static juce::String messageFor (const RecoveryPlan& plan)
    {
        const auto date = [] (const std::optional<juce::Time>& time) { return time.has_value() ? longDate (*time) : tr ("none"); };
        juce::StringArray lines;
        lines.add (trFormat ("Project: %@", { plan.record.projectName() }));
        lines.add (plan.record.projectFile.getParentDirectory().getFullPathName());
        lines.add (trFormat ("At that time: %@", { activityText (plan.record.activity) }));
        lines.add (trFormat ("Last autosave: %@", { date (plan.autosave.has_value() ? std::optional<juce::Time> (plan.autosave->date) : std::nullopt) }));
        lines.add (trFormat ("Last manual save: %@", { date (plan.savedAt) }));
        lines.add ({});
        if (plan.failedWhileRestoring())
            lines.add (tr ("It ended again while restoring. A plug-in in the project may be the cause."));
        else if (plan.defaultChoice() == Choice::restore)
            lines.add (tr ("The newest autosave can be restored. The project file does not change until you save."));
        else if (plan.autosave.has_value())
            lines.add (tr ("The manual save is newer than the autosave."));
        else if (plan.savedAt.has_value())
            lines.add (tr ("There is no autosave from that time."));
        else
            lines.add (tr ("The project file could not be found."));
        if (plan.hasUnreadableAutosave)
            lines.add (tr ("A newer autosave could not be read."));
        return lines.joinIntoString ("\n");
    }
};
} // namespace

//==============================================================================
// Autosave

ProjectDocument ProjectState::makeProjectDocument()
{
    if (audio.currentSampleRate() > 0.0)
        doc.sampleRate = audio.currentSampleRate();
    const bool exporting = audioEngine->isExporting();
    doc.currentTime = exporting ? audioEngine->timeBeforeExport() : audioEngine->currentTime();
    storeSelectionInDocument();
    auto document = Takes::forSaving (doc);
    if (exporting && autoScrollEnabled())
        document.timelineScrollTime = exportScrollTime;
    document.pluginStates = currentPluginStates();
    return document;
}

bool ProjectState::canAutosave() const
{
    return projectOpen && ! audioEngine->isPlaying() && ! audioEngine->isRecordPass()
        && ! audioEngine->isExporting() && ! exportState.exporting && ! exportState.converting
        && ! isOptimizingRecordings()
        && ! activeEdit.has_value() && ! dragPreview.has_value()
        && ! juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown()
        && juce::ModalComponentManager::getInstance()->getNumModalComponents() == 0;
}

void ProjectState::showAutosaveFailure()
{
    showBriefMessage (tr ("The project could not be autosaved. Check the disk of the project folder."), 4000);
}

//==============================================================================
// Opening an autosave

void ProjectState::openFile (const juce::File& file)
{
    const auto source = AutosaveFiles::sourceOf (file);
    if (! source.has_value())
    {
        loadProject (file);
        return;
    }
    confirmOpeningAutosave (source->projectFile, source->date, [this, file, project = source->projectFile]
    {
        loadProject (project, file);
    });
}

void ProjectState::openProjectFile (const juce::File& file)
{
    if (pendingRecovery.has_value())
    {
        fileToOpenAfterRecovery = file;
        return;
    }
    if (projectOpen && file == currentProjectFile)
        return;
    const auto source = AutosaveFiles::sourceOf (file);
    if (! source.has_value())
    {
        openProjectFile (file, std::nullopt);
        return;
    }
    if (! canOpenProject())
        return;
    confirmOpeningAutosave (source->projectFile, source->date, [this, file, project = source->projectFile]
    {
        openProjectFile (project, std::optional<juce::File> (file));
    });
}

void ProjectState::confirmOpeningAutosave (const juce::File& project, juce::Time date, std::function<void()> open)
{
    const auto options = juce::MessageBoxOptions()
                             .withIconType (juce::MessageBoxIconType::QuestionIcon)
                             .withTitle (trFormat ("Open an autosave of “%@”?", { project.getFileNameWithoutExtension() }))
                             .withMessage (trFormat ("The project opens as it was autosaved at %@. The project file does not change until you save.", { longDate (date) }))
                             .withButton (tr ("Open"))
                             .withButton (tr ("Cancel"));
    juce::AlertWindow::showAsync (options, [weak = juce::WeakReference<ProjectState> (this), proceed = std::move (open)] (int result)
    {
        if (weak != nullptr && result == 1)
            proceed();
    });
}

/** Recordings moved to Recordings\Unused since the autosave was made (Move
    Unused Recordings, Optimize Recordings) are used from there. */
void ProjectState::useMovedRecordings()
{
    const auto folder = projectFolder();
    const auto recordings = recordingsFolder();
    for (auto& track : doc.tracks)
        for (auto& clip : track.clips)
            clip.changeFilePaths ([&] (const juce::String& path)
            {
                const auto file = resolvePath (path, folder);
                if (file.existsAsFile() || file.getParentDirectory() != recordings)
                    return path;
                const auto moved = recordings.getChildFile ("Unused").getChildFile (file.getFileName());
                return moved.existsAsFile() ? relativePath (moved, folder) : path;
            });
}

//==============================================================================
// Abnormal ends

void ProjectState::updateSessionActivity()
{
    const auto& record = session.record();
    if (! record.has_value())
        return;
    if (audioEngine->isRecordPass())
        session.setActivity (SessionRecord::Activity::recording);
    else if (audioEngine->isPlaying())
        session.setActivity (SessionRecord::Activity::playing);
    else if (record->activity == SessionRecord::Activity::opening)
    {
        // Until the plug-ins have run for a moment: one that crashes on its
        // settings does so about now.
        const auto now = juce::Time::getMillisecondCounterHiRes();
        if (catalog->isScanning())
            sessionSettlesAt.reset();   // plug-ins found by the scan are loaded after it
        else if (! sessionSettlesAt.has_value())
            sessionSettlesAt = now + 5000.0;
        else if (now >= *sessionSettlesAt)
            session.setActivity (SessionRecord::Activity::stopped);
    }
    else
        session.setActivity (SessionRecord::Activity::stopped);
}

void ProjectState::endSession()
{
    session.end();
}

void ProjectState::reportAbnormalEndOrOpen (const juce::File& launchFile, bool isRestart)
{
    if (! isRestart)
        pendingRecovery = session.abandonedRecord();
    if (! pendingRecovery.has_value())
    {
        if (launchFile != juce::File())
            openProjectFile (launchFile);
        return;
    }
    fileToOpenAfterRecovery = launchFile;
    showRecoveryReportWhenReady();
}

void ProjectState::showRecoveryReportWhenReady()
{
    // Not on top of another message (the audio device could not be opened).
    if (juce::ModalComponentManager::getInstance()->getNumModalComponents() > 0)
    {
        juce::Timer::callAfterDelay (300, [weak = juce::WeakReference<ProjectState> (this)]
        {
            if (auto* self = weak.get())
                self->showRecoveryReportWhenReady();
        });
        return;
    }
    const RecoveryPlan plan (*pendingRecovery, RecoveryPlan::defaultCrashReportFolders());
    auto* report = new RecoveryReport (plan);
    recoveryReport = report;
    report->enterModalState (true, juce::ModalCallbackFunction::create ([weak = juce::WeakReference<ProjectState> (this), plan] (int result)
    {
        auto* self = weak.get();
        if (self == nullptr)
            return;
        for (const auto choice : plan.choices())
            if (result == RecoveryReport::resultFor (choice))
                self->finishRecovery (plan, choice);
        // Closed without an answer (MyDAW quits): asked again.
    }), true);
    report->toFront (true);
}

void ProjectState::finishRecovery (const RecoveryPlan& plan, Choice choice)
{
    session.removeAbandoned();
    pendingRecovery.reset();
    if (choice == Choice::restore && plan.autosave.has_value())
        loadProject (plan.record.projectFile, plan.autosave->file);
    else if (choice == Choice::openSaved)
        loadProject (plan.record.projectFile);
    const auto next = std::exchange (fileToOpenAfterRecovery, juce::File());
    if (next != juce::File())
        openProjectFile (next);
}
} // namespace mydaw
