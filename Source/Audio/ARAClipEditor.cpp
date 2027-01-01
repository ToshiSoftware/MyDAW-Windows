// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ARAClipEditor.h"
#include "ARAWatchdog.h"
#include "AudioEngine.h"
#include "ClipStretching.h"
#include "../Models/ProjectState.h"
#include "../Models/Localization.h"
#include "../Models/Takes.h"
#include "../Platform/PluginWindowActivity.h"
#include "../Platform/ProcessUtils.h"

#include <cmath>
#include <set>
#include <utility>

namespace mydaw
{
class ARAClipEditor::Window final : public juce::DocumentWindow
{
public:
    Window (const juce::String& title, juce::AudioProcessorEditor& view)
        : DocumentWindow (title, juce::Colour (0xff2a2a2a), DocumentWindow::closeButton)
    {
        setUsingNativeTitleBar (true);
        setContentNonOwned (&view, true);   // follows a plug-in that changes its own size
        setResizable (view.isResizable(), false);
    }

    ~Window() override { clearContentComponent(); }

    void closeButtonPressed() override
    {
        // Not from within one of its own events, nor while a clip's sound is
        // being written: that one waits for the edits.
        juce::MessageManager::callAsync ([] { ClipStretcher::whenIdle ([] { instance().close(); }); });
    }
};

ARAClipEditor& ARAClipEditor::instance()
{
    static auto* clipEditor = new ARAClipEditor;   // never destroyed: JUCE may be gone before it
    return *clipEditor;
}

void ARAClipEditor::open (const juce::String& newTrackID, const juce::String& clipID, const ARAPlugin& plugin, ProjectState& state)
{
    if (document != nullptr && (! (document->plugin == plugin) || document->isBroken()))
        close();
    auto& host = ARAClipHost::editableDocument (plugin);
    project = &state;
    document = &host;
    try
    {
        if (trackID != newTrackID)
            removeTrack();
        if (track == nullptr)
        {
            const auto* source = state.track (newTrackID);
            track = source != nullptr ? ara::addTrack (host.host, source->name) : nullptr;
            if (track == nullptr)
                throw ARAError::failed (plugin.name);
            trackID = newTrackID;
        }
        openedID = clipID;
        const auto* opened = clip (clipID);
        if (opened == nullptr)
            throw ARAError::failed (plugin.name);
        passSong();
        host.prepare (recordingOf (*opened), state.araFolder());
        if (editor == nullptr)
        {
            ara::setTransport ({
                [] { juce::MessageManager::callAsync ([] { instance().setPlaying (true); }); },
                [] { juce::MessageManager::callAsync ([] { instance().setPlaying (false); }); },
                [] (double time) { juce::MessageManager::callAsync ([time] { instance().locate (time); }); } });
            editorRate = state.engine().sampleRate() > 0.0 ? state.engine().sampleRate() : 48000.0;
            editor = ara::openEditor (host.host, editorRate);
            if (editor == nullptr)
                throw ARAError::notAvailable (plugin.name);
            ARAWatchdog::instance().noteEditor (true);
            window = std::make_unique<Window> (plugin.name, *ara::view (editor));
            if (position)
                window->setTopLeftPosition (*position);
            window->setVisible (true);
            if (onWindowMade)
                onWindowMade (*window, ! position);
            PluginWindowActivity::setUndoKeys ([] (bool isRedo) { juce::MessageManager::callAsync ([isRedo] { instance().undo (isRedo); }); });
            PluginWindowActivity::watch (window->getWindowHandle());
        }
        isSelectionDue = true;
        update();
        if (host.isBroken())
            throw ARAError::failed (plugin.name);
    }
    catch (...)
    {
        close();
        throw;
    }
    window->toFront (true);
    if (! isTimerRunning())
        startTimerHz (30);
}

void ARAClipEditor::close()
{
    stopTimer();
    if (document != nullptr && ! document->isBroken())
        takeOverChanges();
    if (project != nullptr)
        project->engine().setARAPreview (nullptr, {});
    if (window != nullptr)
    {
        PluginWindowActivity::watch (nullptr);
        position = window->getPosition();
        ProcessUtils::giveFrontToOwner (window->getWindowHandle());
        window->setVisible (false);
        window = nullptr;
    }
    removeTrack();
    if (auto* closing = std::exchange (editor, nullptr))
        ara::closeEditor (closing);
    ARAWatchdog::instance().noteEditor (false);
    document = nullptr;
    project = nullptr;
    openedID.clear();
    song.reset();
    taken = {};
}

void ARAClipEditor::projectStateGone()
{
    if (project != nullptr)
        project->engine().setARAPreview (nullptr, {});
    project = nullptr;
    close();
}

// Keeping both sides the same -----------------------------------------------------------

void ARAClipEditor::timerCallback()
{
    // Writing a clip's sound lets the timers go on, this one too. And the
    // plug-in may be in the middle of a drag, a menu or a question of its own.
    if (isTicking || project == nullptr || document == nullptr || window == nullptr
        || juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown()
        || PluginWindowActivity::isBusy (window->getWindowHandle()))
        return;
    const juce::ScopedValueSetter<bool> ticking (isTicking, true, false);
    if (document->isBroken())
    {
        const auto message = ARAError::stopped (document->plugin.name).message;
        close();
        ProjectState::presentError (message);
        return;
    }
    const double rate = project->engine().sampleRate();
    if (! project->canEditWithARA() || clip (openedID) == nullptr || (rate > 0.0 && ! juce::approximatelyEqual (rate, editorRate)))
    {
        if (! ClipStretcher::isRunning())
            close();
        return;
    }
    document->poll();
    // Not within another edit, such as a clip being dragged.
    if (project->isEditingClips() || ClipStretcher::isRunning())
        return;
    takeOverChanges();
    if (editor != nullptr)
        update();
}

const ClipDocument* ARAClipEditor::clip (const juce::String& id) const
{
    return project != nullptr ? project->clip (trackID, id) : nullptr;
}

juce::File ARAClipEditor::recordingOf (const ClipDocument& c) const
{
    return ProjectState::resolvePath (c.recordingPath(), project->isProjectOpen() ? project->projectFolder() : juce::File());
}

std::vector<juce::String> ARAClipEditor::clipIDs() const
{
    std::vector<juce::String> ids;
    if (project == nullptr || document == nullptr || track == nullptr)
        return ids;
    if (const auto* source = project->track (trackID))
        for (const auto& c : source->clips)
            if (c.id == openedID || (c.araEdit() && c.araEdit()->plugin() == document->plugin.id))
                ids.push_back (c.id);
    return ids;
}

void ARAClipEditor::takeOverChanges()
{
    if (project == nullptr || document == nullptr || project->isEditingClips() || ClipStretcher::isRunning())
        return;
    for (const auto& id : clipIDs())
    {
        const auto found = shown.find (id);
        // A plug-in also reports, a while later, what was restored: only what
        // follows an action in its window is a change.
        if (found == shown.end() || ! found->second.blank || ! ara::takeChange (found->second.modification)
            || found->second.actions == PluginWindowActivity::actions())
            continue;
        auto& item = found->second;
        auto state = document->edit (item.modification);
        if (! state)
            continue;
        if (ara::isUnedited (item.modification))
            state.reset();
        if (state == item.edit)
            continue;
        item.edit = state;
        // Put back by `update` when the sound could not be made. (The window
        // may be closed meanwhile, and everything here with it.)
        const int actions = PluginWindowActivity::actions(), steps = project->undoStepCount();
        // Melodyne reports the first edit in a window twice, its state a little
        // different: without another action it is still the same undo step.
        const bool isSameAction = steps > 0 && taken.clipID == id && taken.actions == actions && taken.undoSteps == steps;
        project->setARAEdit (state, { { trackID, id } });
        if (project == nullptr || document == nullptr)
            return;
        if (isSameAction && project->undoStepCount() == steps + 1)
            project->joinLastUndoSteps();
        taken = { id, actions, project->undoStepCount() };
    }
}

void ARAClipEditor::update()
{
    if (project == nullptr || document == nullptr || track == nullptr)
        return;
    passSong();
    const auto ids = clipIDs();
    for (auto it = shown.begin(); it != shown.end();)
    {
        const auto* c = std::find (ids.begin(), ids.end(), it->first) != ids.end() ? clip (it->first) : nullptr;
        if (c == nullptr || recordingOf (*c) != it->second.recording)
        {
            document->remove (it->second.modification);
            it = shown.erase (it);
        }
        else
            ++it;
    }
    for (const auto& id : ids)
    {
        if (document->isBroken())
            break;
        const auto& c = *clip (id);
        const auto recording = recordingOf (c);
        if (shown.count (id) == 0)
        {
            // Without its recording or its edits a clip cannot be shown.
            try
            {
                document->prepare (recording, project->araFolder());
            }
            catch (const std::exception&)
            {
                continue;
            }
            auto* modification = document->addModification (recording);
            if (modification == nullptr)
                continue;
            shown[id].modification = modification;
            shown[id].recording = recording;
        }
        auto& item = shown[id];
        const auto place = placeOf (c, ProjectState::recordedTempo (c, project->tempoMap()));
        if (place != item.place)
        {
            item.region = ara::placeRegion (item.region, item.modification, track, place, recording.getFileName());
            item.place = place;
        }
        // Edits can only be restored once the recording is analysed.
        if (document->progress (recording) < 1.0)
            continue;
        if (! item.blank)
        {
            document->saveAnalysis (recording, project->araFolder());
            item.blank = document->edit (item.modification);
            item.actions = PluginWindowActivity::actions();
        }
        auto edit = c.araEdit();
        if (edit && edit->plugin() != document->plugin.id)
            edit.reset();
        if (edit != item.edit && (edit || item.blank))
        {
            document->restore (edit ? *edit : *item.blank, item.modification);
            item.edit = edit;
            item.actions = PluginWindowActivity::actions();
        }
    }
    if (editor == nullptr)
        return;
    if (const auto opened = shown.find (openedID); isSelectionDue && opened != shown.end() && opened->second.region != nullptr)
    {
        ara::show (editor, track, opened->second.region);
        isSelectionDue = false;
    }
    // A take is heard through its track.
    const auto* source = project->track (trackID);
    const auto* parent = source != nullptr ? Takes::parentOf (project->document(), *source) : nullptr;
    project->engine().setARAPreview (editor, parent != nullptr ? parent->id : trackID);
}

void ARAClipEditor::removeTrack()
{
    if (editor != nullptr)
        ara::show (editor, nullptr, nullptr);
    if (document != nullptr)
        for (auto& [id, item] : shown)
            document->remove (item.modification);
    shown.clear();
    if (auto* removed = std::exchange (track, nullptr))
        ara::removeTrack (removed);
    trackID.clear();
}

ara::Place ARAClipEditor::placeOf (const ClipDocument& c, const ClipTempo& recordedTempo)
{
    const auto& tempo = c.tempo ? *c.tempo : recordedTempo;
    const TempoMap recorded (tempo.tempos, {});
    const auto recordingTime = [&] (double time) { return recorded.seconds (tempo.contentTick (time)) - tempo.origin; };
    const double start = std::max (0.0, recordingTime (c.sourceStartTime));
    const double duration = recordingTime (c.sourceStartTime + c.duration) - start;
    // Rounding is no stretching.
    return { start, std::abs (duration - c.duration) < 0.001 ? c.duration : std::max (0.001, duration), c.startTime, c.duration };
}

void ARAClipEditor::passSong()
{
    if (project == nullptr || document == nullptr || project->tempoMap() == song)
        return;
    const auto map = project->tempoMap();
    song = map;
    // Time runs straight between the points: more of them where the tempo
    // changes gradually.
    constexpr auto beat = (double) MIDITiming::ticksPerBeat;
    const auto& tempos = map.tempos();
    std::set<double> ticks { 0.0, (double) tempos.back().tick + beat * 4.0 };
    for (size_t i = 0; i < tempos.size(); ++i)
    {
        ticks.insert ((double) tempos[i].tick);
        if (! tempos[i].isGradual || i + 1 == tempos.size())
            continue;
        const auto length = (double) (tempos[i + 1].tick - tempos[i].tick);
        const int steps = juce::jlimit (1, 256, (int) std::min (256.0, length / beat));
        for (int step = 1; step < steps; ++step)
            ticks.insert ((double) tempos[i].tick + length * step / steps);
    }
    ara::Song passed;
    for (const double tick : ticks)
        passed.tempos.push_back ({ map.seconds (tick), tick / beat });
    for (const auto& change : map.meters())
        passed.bars.push_back ({ (double) map.bar (change.bar).startTick / beat, change.meter.beatsPerBar, change.meter.beatUnit });
    ara::setSong (document->host, passed);
}

// The plug-in's undo keys and transport buttons ---------------------------------------------------------

void ARAClipEditor::undo (bool isRedo)
{
    // Not in the middle of a drag.
    if (project == nullptr || ! project->canEditWithARA() || project->isEditingClips() || ClipStretcher::isRunning()
        || juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown())
        return;
    // An action of a moment ago is a step of its own.
    takeOverChanges();
    if (project == nullptr)
        return;
    if (isRedo)
        project->redo();
    else
        project->undo();
}

void ARAClipEditor::setPlaying (bool plays)
{
    if (project != nullptr && project->canEditWithARA() && ! ClipStretcher::isRunning() && plays != project->engine().isPlaying())
        project->toggleTransport (false);
}

void ARAClipEditor::locate (double time)
{
    if (project != nullptr && project->canEditWithARA() && ! ClipStretcher::isRunning() && std::isfinite (time))
        project->seek (std::max (0.0, time));
}
} // namespace mydaw
