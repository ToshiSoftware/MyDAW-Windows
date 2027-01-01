// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// File management of the Recordings folder (the "Unused recordings" and
// "Optimize recordings" parts of ProjectState.swift): the questions, the
// progress window and the reports. What is decided and written is in
// RecordingOptimizer.
//
// Other .mydaw files in the project's folder share its Recordings folder
// (Save Project As keeps the folder): the files their clips use are never
// moved, and the optimization is refused while there are any.

#include "ProjectState.h"
#include "ClipEditing.h"
#include "Localization.h"
#include "RecordingFileName.h"
#include "RecordingOptimizer.h"
#include "../Audio/AudioDeviceService.h"
#include "../Audio/AudioEngine.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
namespace
{
using RecordingOptimizer::fileKey;

/** ByteCountFormatter's file style: decimal units. */
juce::String formatByteCount (juce::int64 bytes)
{
    if (bytes < 1000)
        return trFormat ("%lld bytes", { juce::String (bytes) });
    const double kb = (double) bytes / 1000.0;
    if (kb < 999.5)
        return juce::String (juce::roundToInt (kb)) + " KB";
    const double mb = kb / 1000.0;
    if (mb < 999.95)
        return juce::String (mb, 1) + " MB";
    return juce::String (mb / 1000.0, 2) + " GB";
}

/** An alert with a scrolling list of file names under its message (listAccessoryView). */
class ListAlert final : public juce::AlertWindow
{
public:
    ListAlert (const juce::String& title, const juce::String& message, const juce::StringArray& lines,
               juce::MessageBoxIconType icon)
        : juce::AlertWindow (title, message, icon)
    {
        if (! lines.isEmpty())
        {
            list.setMultiLine (true, false);
            list.setReadOnly (true);
            list.setCaretVisible (false);
            list.setScrollbarsShown (true);
            list.setFont (juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), 13.0f, juce::Font::plain)));
            list.setText (lines.joinIntoString ("\n"), false);
            list.setSize (420, 180);
            addCustomComponent (&list);
        }
        addButton (tr ("OK"), 1, juce::KeyPress (juce::KeyPress::returnKey), juce::KeyPress (juce::KeyPress::escapeKey));
    }

    static void show (const juce::String& title, const juce::String& message, const juce::StringArray& lines,
                      juce::MessageBoxIconType icon = juce::MessageBoxIconType::InfoIcon)
    {
        auto* window = new ListAlert (title, message, lines, icon);
        window->enterModalState (true, nullptr, true);
    }

private:
    juce::TextEditor list;
};

/** "Optimize recordings to minimum size?" with its three choices (all on). */
class OptimizeQuestion final : public juce::AlertWindow
{
public:
    explicit OptimizeQuestion (double targetSampleRate)
        : juce::AlertWindow (tr ("Optimize recordings to minimum size?"),
                             tr ("Optimizes the recording files in the Recordings folder.\nRemoves the trimmed parts that are not played and creates a recording file for each clip. Following the current project settings, files are converted to the smallest format that keeps the sound quality.\nRecording files that are no longer used are moved to the Unused folder."),
                             juce::MessageBoxIconType::WarningIcon)
    {
        sampleRate.setButtonText (trFormat ("Down-convert the sample rate (to %lld Hz)",
                                            { juce::String (juce::roundToInt (targetSampleRate)) }));
        bitDepth.setButtonText (tr ("Down-convert the bit depth (to 24-bit)"));
        channels.setButtonText (tr ("Down-convert the channels (stereo to mono on mono tracks)"));
        for (auto* box : { &sampleRate, &bitDepth, &channels })
        {
            box->setToggleState (true, juce::dontSendNotification);
            box->setSize (420, 24);
            box->setMouseClickGrabsKeyboardFocus (false);   // Return stays with Optimize
            addCustomComponent (box);
        }
        note.setText (tr ("Nothing is converted up. Files at or below the current project settings keep their original values."),
                      juce::dontSendNotification);
        note.setFont (juce::Font (juce::FontOptions (12.0f)));
        note.setMinimumHorizontalScale (1.0f);   // wrapped, not squeezed onto one line
        note.setColour (juce::Label::textColourId, findColour (juce::AlertWindow::textColourId).withAlpha (0.65f));
        note.setSize (420, 34);
        addCustomComponent (&note);
        warning.setText (tr ("This cannot be undone. Do you want to continue?"), juce::dontSendNotification);
        warning.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
        warning.setSize (420, 28);
        addCustomComponent (&warning);
        addButton (tr ("Optimize"), 1, juce::KeyPress (juce::KeyPress::returnKey));
        addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    }

    juce::ToggleButton sampleRate, bitDepth, channels;

private:
    juce::Label note, warning;
};

/** What the background thread and the progress window share. */
struct OptimizeProgress
{
    std::atomic<int> done { 0 };
    std::atomic<bool> cancel { false };
};

/** "Optimizing Recordings": the count of files written, and Cancel. */
class OptimizeProgressWindow final : public juce::AlertWindow, private juce::Timer
{
public:
    OptimizeProgressWindow (int totalFiles, std::shared_ptr<OptimizeProgress> shared)
        : juce::AlertWindow (tr ("Optimizing Recordings"), {}, juce::MessageBoxIconType::NoIcon),
          total (totalFiles), state (std::move (shared))
    {
        addProgressBarComponent (fraction);
        addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
        update();
        getButton (0)->setWantsKeyboardFocus (false);   // a Return meant for the question before must not cancel
        setWantsKeyboardFocus (true);
        startTimerHz (10);
    }

private:
    int total;
    std::shared_ptr<OptimizeProgress> state;
    double fraction = 0.0;

    void timerCallback() override { update(); }
    void update()
    {
        const int done = state->done.load();
        fraction = (double) done / (double) std::max (1, total);
        setMessage (trFormat ("Creating recording files… (%lld / %lld)", { juce::String (done), juce::String (total) }));
    }
};

/** One file the optimization writes. */
struct Extract
{
    juce::File source;
    RecordingOptimizer::ExtractPlan plan;

    bool sameAs (const juce::String& key, const RecordingOptimizer::ExtractPlan& p) const
    {
        return fileKey (source) == key && plan.start == p.start && plan.end == p.end && plan.channelCount == p.channelCount
            && plan.sampleRate == p.sampleRate && plan.bitDepth == p.bitDepth && plan.isFloat == p.isFloat;
    }
};

/** Writes the extracts one after another; tells done (ok, error) on the message thread. */
class OptimizeWork final : public juce::Thread
{
public:
    OptimizeWork (std::vector<std::pair<Extract, juce::File>> jobsToRun, std::shared_ptr<OptimizeProgress> shared,
                  std::function<void (bool ok, juce::String error)> onDone)
        : juce::Thread ("MyDAW.OptimizeRecordings"), jobs (std::move (jobsToRun)), state (std::move (shared)),
          done (std::move (onDone))
    {
    }

    ~OptimizeWork() override
    {
        state->cancel = true;
        stopThread (10000);
    }

    void run() override
    {
        bool ok = true;
        juce::String error;
        for (const auto& [extract, destination] : jobs)
        {
            if (state->cancel.load() || threadShouldExit())
            {
                ok = false;
                break;
            }
            auto result = juce::Result::fail (extract.source.getFileName());
            try
            {
                result = RecordingOptimizer::writeExtract (extract.source, extract.plan, destination, &state->cancel);
            }
            catch (...)   // juce::Thread drops an exception: the window would wait for ever
            {
            }
            if (result.failed())
            {
                ok = false;
                error = result.getErrorMessage();
                break;
            }
            ++state->done;
        }
        if (state->cancel.load())
            error.clear();
        juce::MessageManager::callAsync ([callback = done, ok, error] { callback (ok, error); });
    }

private:
    std::vector<std::pair<Extract, juce::File>> jobs;
    std::shared_ptr<OptimizeProgress> state;
    std::function<void (bool, juce::String)> done;
};

/** The other .mydaw files in folder, sorted as Finder sorts. */
juce::Array<juce::File> otherProjectFiles (const juce::File& folder, const juce::File& current)
{
    juce::Array<juce::File> result;
    if (! folder.isDirectory())
        return result;
    for (const auto& file : folder.findChildFiles (juce::File::findFiles, false, "*"))
        if (file.hasFileExtension ("mydaw") && ! file.isHidden() && fileKey (file) != fileKey (current))
            result.add (file);
    std::sort (result.begin(), result.end(), [] (const juce::File& a, const juce::File& b)
    {
        return a.getFileName().compareNatural (b.getFileName()) < 0;
    });
    return result;
}

std::int64_t totalSize (const std::set<juce::String>& keys)
{
    std::int64_t total = 0;
    for (const auto& key : keys)
        total += juce::File (key).getSize();
    return total;
}
} // namespace

//==============================================================================
struct ProjectState::RecordingOptimization
{
    struct Rewrite
    {
        juce::String trackID, clipID;
        size_t extract = 0;
        double sourceStartTime = 0.0;
    };

    std::vector<Extract> extracts;
    std::vector<juce::File> destinations;
    std::vector<Rewrite> rewrites;
    juce::StringArray unreadable;
    std::int64_t sizeBefore = 0;
    std::shared_ptr<OptimizeProgress> progress = std::make_shared<OptimizeProgress>();
    std::unique_ptr<OptimizeWork> work;
    juce::Component::SafePointer<juce::Component> window;

    void deleteDestinations()
    {
        for (const auto& file : destinations)
            file.deleteFile();
    }
};

bool ProjectState::canManageRecordings() const
{
    return projectOpen && ! audioEngine->isPlaying() && ! audioEngine->isRecording() && ! isRecordingLocked()
        && ! exportState.exporting && optimization == nullptr;
}

//==============================================================================
// Unused recordings

void ProjectState::moveUnusedRecordings()
{
    if (! canManageRecordings())
        return;
    // Decided on the open project, so it is saved first: otherwise files the
    // last saved version still uses could be moved.
    auto options = juce::MessageBoxOptions()
                       .withIconType (juce::MessageBoxIconType::InfoIcon)
                       .withTitle (tr ("The project needs to be saved"))
                       .withMessage (tr ("The project will be saved before proceeding.\nThe last recording clip move cannot be undone (Ctrl+Z)."))
                       .withButton (tr ("Save Project and Continue"))
                       .withButton (tr ("Cancel"));
    juce::AlertWindow::showAsync (options, [weak = juce::WeakReference<ProjectState> (this)] (int result)
    {
        auto* self = weak.get();
        if (self == nullptr || result != 1 || ! self->canManageRecordings() || ! self->saveProject())
            return;
        self->finishMoveUnusedRecordings();
    });
}

std::optional<std::vector<juce::File>> ProjectState::filesOfOtherProjects (juce::String* failed, juce::String* reason) const
{
    const auto folder = projectFolder();
    std::vector<juce::File> files;
    for (const auto& other : otherProjectFiles (folder, currentProjectFile))
    {
        juce::StringArray errors;
        const auto text = other.loadFileAsString();
        const auto document = text.isEmpty() ? std::nullopt : ProjectDocument::fromJSON (text, errors);
        if (! document.has_value())
        {
            if (failed != nullptr)
                *failed = other.getFileName();
            if (reason != nullptr)
                *reason = errors.isEmpty() ? other.getFullPathName() : errors.joinIntoString ("\n");
            return std::nullopt;
        }
        for (const auto& t : document->tracks)
            for (const auto& c : t.clips)
                for (const auto& path : c.filePaths())
                    files.push_back (resolvePath (path, folder));
    }
    return files;
}

void ProjectState::finishMoveUnusedRecordings()
{
    const auto folder = projectFolder();
    const auto recordings = takesFolder();
    const auto unused = recordings.getChildFile ("Unused");

    std::set<juce::String> used;
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
            for (const auto& path : c.filePaths())
                used.insert (fileKey (resolvePath (path, folder)));
    for (const auto& entry : clipboard)
        for (const auto& path : entry.clip.filePaths())
            used.insert (fileKey (resolvePath (path, folder)));

    const auto others = otherProjectFiles (folder, currentProjectFile);
    juce::String failed, reason;
    const auto otherFiles = filesOfOtherProjects (&failed, &reason);
    if (! otherFiles.has_value())
    {
        presentError (trFormat ("Could not read the project %@ in the same folder, so no files were moved.\n\n%@", { failed, reason }));
        return;
    }
    for (const auto& file : *otherFiles)
        used.insert (fileKey (file));

    std::set<juce::String> history;
    for (const auto* stack : { &undoStack, &redoStack })
        for (const auto& snapshot : *stack)
            for (const auto& [trackID, clips] : snapshot.clips)
                for (const auto& c : clips)
                    for (const auto& path : c.filePaths())
                        history.insert (fileKey (resolvePath (path, folder)));

    if (! recordings.isDirectory())
    {
        presentError (trFormat ("Could not read the Recordings folder.\n\n%@", { recordings.getFullPathName() }));
        return;
    }
    const auto candidates = RecordingOptimizer::unusedRecordings (recordings, used);
    const auto result = RecordingOptimizer::moveToUnusedFolder (candidates, unused);
    if (! result.has_value())
    {
        presentError (trFormat ("Could not create the Unused folder.\n\n%@", { unused.getFullPathName() }));
        return;
    }

    bool clearsHistory = false;
    for (const auto& moved : result->movedSources)
        clearsHistory = clearsHistory || history.count (fileKey (moved)) > 0;
    if (clearsHistory)
    {
        undoStack.clear();
        redoStack.clear();
        sendChangeMessage();
    }

    const int otherCount = others.size();
    if (result->moved.isEmpty() && result->failed.isEmpty())
    {
        ListAlert::show (tr ("No unused recordings"),
                         otherCount > 0 ? trFormat ("Every WAV file in the Recordings folder is used by this project or by the other projects in the same folder (%lld).",
                                                    { juce::String (otherCount) })
                                        : tr ("Every WAV file in the Recordings folder is used by the project."),
                         {});
        return;
    }
    auto lines = result->moved;
    if (otherCount > 0)
    {
        lines.add ({});
        lines.add (trFormat ("Files used by the other projects in the same folder (%lld) were left in place.", { juce::String (otherCount) }));
    }
    if (clearsHistory)
    {
        lines.add ({});
        lines.add (tr ("The Undo history was cleared, since it referred to moved files."));
    }
    if (! result->failed.isEmpty())
    {
        lines.add ({});
        lines.add (tr ("Could not be moved:"));
        lines.addArray (result->failed);
    }
    ListAlert::show (trFormat ("Moved %lld unused recordings", { juce::String (result->moved.size()) }),
                     // Relative to the project folder: an alert cuts a long path it cannot wrap.
                     trFormat ("These files are not used by the project and were moved to:\n%@",
                               { unused.getRelativePathFrom (folder) }),
                     lines,
                     result->failed.isEmpty() ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon);
}

//==============================================================================
// Optimize recordings

void ProjectState::optimizeRecordings()
{
    if (! canManageRecordings())
        return;
    const auto others = otherProjectFiles (projectFolder(), currentProjectFile);
    if (! others.isEmpty())
    {
        juce::StringArray names;
        for (const auto& other : others)
            names.add (other.getFileName());
        ListAlert::show (tr ("Recordings cannot be optimized"),
                         trFormat ("Other projects in the same folder share the Recordings folder, and their clips would lose their files.\n\n%@",
                                   { names.joinIntoString ("\n") }),
                         {}, juce::MessageBoxIconType::WarningIcon);
        return;
    }

    auto* question = new OptimizeQuestion (audio.currentSampleRate());
    question->enterModalState (true, juce::ModalCallbackFunction::create (
        [weak = juce::WeakReference<ProjectState> (this), question] (int result)
        {
            auto* self = weak.get();
            if (self == nullptr || result != 1 || ! self->canManageRecordings() || ! self->saveProject())
                return;
            self->startOptimizingRecordings (question->sampleRate.getToggleState(), question->bitDepth.getToggleState(),
                                             question->channels.getToggleState());
        }), true);
}

void ProjectState::startOptimizingRecordings (bool reducesSampleRate, bool reducesBitDepth, bool reducesChannels)
{
    const auto folder = projectFolder();
    const auto recordings = takesFolder();
    const double targetSampleRate = audio.currentSampleRate();
    RecordingOptimizer::Options options;
    // Without a device there is no rate to convert to.
    options.reducesSampleRate = reducesSampleRate && targetSampleRate > 0.0;
    options.reducesBitDepth = reducesBitDepth;
    options.reducesChannels = reducesChannels;

    auto run = std::make_shared<RecordingOptimization>();
    std::set<juce::String> usedBefore;
    std::map<juce::String, std::optional<RecordingOptimizer::FileInfo>> infos;
    for (const auto& t : doc.tracks)
    {
        for (const auto& c : t.clips)
        {
            for (const auto& path : c.filePaths())
                usedBefore.insert (fileKey (resolvePath (path, folder)));
            // A stretched copy and the recording it is made from stay as they
            // are, also when a plug-in's edits cannot be played here.
            if (c.playsCopy() || c.araEdit())
                continue;
            const auto file = resolvePath (c.filePath, folder);
            const auto key = fileKey (file);
            auto found = infos.find (key);
            if (found == infos.end())
                found = infos.emplace (key, RecordingOptimizer::fileInfo (file)).first;
            const auto& info = found->second;
            if (! info.has_value() || info->sampleRate <= 0.0)
            {
                run->unreadable.add (file.getFileName());
                continue;
            }
            RecordingOptimizer::ExtractPlan plan;
            if (RecordingOptimizer::extractDecision (*info, c.sourceStartTime, c.duration, t.channelMode == "Mono",
                                                     targetSampleRate, options, plan)
                != RecordingOptimizer::Decision::extract)
                continue;
            size_t index = 0;
            while (index < run->extracts.size() && ! run->extracts[index].sameAs (key, plan))
                ++index;
            if (index == run->extracts.size())
                run->extracts.push_back ({ file, plan });
            run->rewrites.push_back ({ t.id, c.id, index, plan.sourceStartTime });
        }
    }
    run->sizeBefore = totalSize (usedBefore);

    if (run->extracts.empty())
    {
        juce::StringArray lines;
        if (! run->unreadable.isEmpty())
        {
            lines.add (tr ("Could not be read:"));
            lines.addArray (run->unreadable);
        }
        ListAlert::show (tr ("Recordings are already optimized"), tr ("Every clip already plays a file of the minimum size."), lines);
        return;
    }

    // "Optimized_001.wav", "Optimized_002.wav", … An empty file holds each
    // name, so the next name skips it; the writer then replaces it.
    for (size_t i = 0; i < run->extracts.size(); ++i)
    {
        const auto file = RecordingFileName::nextFile (recordings, "Optimized");
        if (! file.create().wasOk())
        {
            run->deleteDestinations();
            presentError (trFormat ("Could not optimize the recordings. No files were changed.\n\n%@", { file.getFileName() }));
            return;
        }
        run->destinations.push_back (file);
    }

    std::vector<std::pair<Extract, juce::File>> jobs;
    for (size_t i = 0; i < run->extracts.size(); ++i)
        jobs.push_back ({ run->extracts[i], run->destinations[i] });

    auto* window = new OptimizeProgressWindow ((int) jobs.size(), run->progress);
    run->window = window;
    run->work = std::make_unique<OptimizeWork> (std::move (jobs), run->progress,
                                                [weak = juce::WeakReference<ProjectState> (this)] (bool ok, juce::String error)
                                                {
                                                    if (auto* self = weak.get())
                                                        self->finishOptimizingRecordings (ok, error);
                                                });
    optimization = run;
    sendChangeMessage();
    // Cancel closes the window at once; the thread stops at its next chunk and reports back.
    window->enterModalState (true, juce::ModalCallbackFunction::create ([progress = run->progress] (int)
    {
        progress->cancel = true;
    }), true);
    run->work->startThread();
}

void ProjectState::finishOptimizingRecordings (bool ok, const juce::String& error)
{
    auto run = std::move (optimization);
    if (run == nullptr)
        return;
    // Read before the thread object goes: its destructor sets cancel.
    const bool cancelled = run->progress->cancel.load();
    run->work.reset();
    if (run->window != nullptr)
    {
        run->progress->cancel = true;   // the window's callback only sets this again
        run->window->exitModalState (0);
    }
    if (! ok || cancelled)
    {
        run->deleteDestinations();
        sendChangeMessage();
        if (! cancelled)
            presentError (trFormat ("Could not optimize the recordings. No files were changed.\n\n%@", { error }));
        return;
    }

    const auto folder = projectFolder();
    for (const auto& rewrite : run->rewrites)
    {
        auto* c = clip (rewrite.trackID, rewrite.clipID);
        if (c == nullptr)
            continue;
        const auto& destination = run->destinations[rewrite.extract];
        const double fadeIn = c->fadeInDuration, fadeOut = c->fadeOutDuration;
        // The new file begins later in the recording.
        if (c->tempo)
            c->tempo->origin += c->sourceStartTime - rewrite.sourceStartTime;
        // Trimmed first: the new file's length then limits the duration to
        // what follows the source start (AudioClip.replaceFile).
        ClipEdit::setTrim (*c, c->startTime, rewrite.sourceStartTime, c->duration);
        c->filePath = relativePath (destination, folder);
        if (const auto info = RecordingOptimizer::fileInfo (destination); info.has_value() && info->sampleRate > 0.0)
        {
            c->originalDuration = (double) info->length / info->sampleRate;
            c->duration = std::min (c->duration, std::max (0.0, c->originalDuration - c->sourceStartTime));
        }
        ClipEdit::setFadeIn (*c, fadeIn);
        ClipEdit::setFadeOut (*c, fadeOut);
    }
    // Both still point at the replaced files.
    resetHistory();
    clipboard.clear();
    clipsChanged();
    if (! saveProject())
    {
        // The project on the disk still plays the replaced files: they stay.
        presentError (tr ("The original recordings were left in place, since the project could not be saved. Save the project again; the files can then be moved with \"Move Unused Recordings to Unused Folder\"."));
        return;
    }

    std::set<juce::String> usedAfter;
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
            for (const auto& path : c.filePaths())
                usedAfter.insert (fileKey (resolvePath (path, folder)));
    const auto recordings = takesFolder();
    std::set<juce::String> seen;
    juce::Array<juce::File> replaced;
    for (const auto& extract : run->extracts)
    {
        const auto key = fileKey (extract.source);
        if (usedAfter.count (key) == 0 && seen.insert (key).second && extract.source.getParentDirectory() == recordings)
            replaced.add (extract.source);
    }
    std::sort (replaced.begin(), replaced.end(), [] (const juce::File& a, const juce::File& b)
    {
        return a.getFileName().compareNatural (b.getFileName()) < 0;
    });
    const auto unused = recordings.getChildFile ("Unused");
    const auto moved = RecordingOptimizer::moveToUnusedFolder (replaced, unused);
    if (! moved.has_value())
        presentError (trFormat ("Could not create the Unused folder.\n\n%@", { unused.getFullPathName() }));
    const auto sizeAfter = totalSize (usedAfter);

    juce::StringArray lines;
    if (moved.has_value() && ! moved->moved.isEmpty())
    {
        lines.add (tr ("Moved to the Unused folder:"));
        lines.addArray (moved->moved);
        lines.add ({});
    }
    if (moved.has_value() && ! moved->failed.isEmpty())
    {
        lines.add (tr ("Could not be moved:"));
        lines.addArray (moved->failed);
        lines.add ({});
    }
    if (! run->unreadable.isEmpty())
    {
        lines.add (tr ("Could not be read:"));
        lines.addArray (run->unreadable);
        lines.add ({});
    }
    lines.add (tr ("The Undo history and the clipboard were cleared."));
    ListAlert::show (tr ("Recordings optimized"),
                     trFormat ("Created %lld recording files.\nTotal size: %@ → %@",
                               { juce::String ((int) run->extracts.size()), formatByteCount (run->sizeBefore), formatByteCount (sizeAfter) }),
                     lines);
}

void ProjectState::shutDownRecordingOptimization()
{
    if (optimization == nullptr)
        return;
    auto run = std::move (optimization);
    run->progress->cancel = true;
    run->work.reset();   // waits for the thread
    run->deleteDestinations();
    if (run->window != nullptr)
        delete run->window.getComponent();
}
} // namespace mydaw
