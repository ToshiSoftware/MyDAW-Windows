// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Editing clips in ARA plug-ins such as Melodyne (ClipARAEditing.swift). The
// plug-in's window: Audio/ARAClipEditor; its sound: ProjectStateFollowTempo.cpp.

#include "ProjectState.h"
#include "../Audio/ARAClipEditor.h"
#include "../Audio/ARAClipHost.h"
#include "../Audio/ARATempoBridge.h"
#include "../Audio/AudioEngine.h"

namespace mydaw
{
bool ProjectState::canEditWithARA() const
{
    return ! audioEngine->isRecording() && ! isRecordingLocked() && ! isEditLocked()
        && ! exportState.exporting && ! isOptimizingRecordings();
}

bool ProjectState::isClipFileMissing (const ClipDocument& c) const
{
    return ! resolvePath (c.filePath, projectOpen ? projectFolder() : juce::File()).existsAsFile();
}

void ProjectState::editWithARA (const ARAPlugin& plugin, const juce::String& trackID, const juce::String& clipID)
{
    if (! canEditWithARA() || clip (trackID, clipID) == nullptr)
        return;
    cancelStripSilence();
    closeClipPitch();
    selectForMenu (trackID, clipID);
    try
    {
        ARAClipEditor::instance().open (trackID, clipID, plugin, *this);
    }
    catch (const ARAError& e)
    {
        presentError (e.message);
    }
    catch (const std::exception& e)
    {
        presentError (e.what());
    }
}

void ProjectState::setARAEdit (const std::optional<ClipARAEdit>& edit, const std::vector<FolderGroup::ClipRef>& clips)
{
    std::vector<FolderGroup::ClipRef> changing;
    for (const auto& ref : clips)
        if (const auto* c = clip (ref.trackID, ref.clipID); c != nullptr && c->araEdit() != edit)
            changing.push_back (ref);
    if (! canEditWithARA() || changing.empty())
        return;
    beginClipEdit();
    for (const auto& ref : changing)
    {
        auto& c = *clip (ref.trackID, ref.clipID);
        auto tempo = c.tempo ? *c.tempo : recordedTempo (c, doc.tempoMap);
        tempo.ara = edit;
        c.tempo = std::move (tempo);
    }
    endClipEdit();
}

void ProjectState::removeARAEdits (const juce::String& trackID, const juce::String& clipID)
{
    std::vector<FolderGroup::ClipRef> targets;
    for (const auto& [t, c] : menuTargets (trackID, clipID))
        targets.push_back ({ t, c });
    setARAEdit (std::nullopt, targets);
}

void ProjectState::setUsesARA (bool on)
{
    if (on == ARAClipHost::isOn())
        return;
    ARAClipHost::setOn (on);
    audioEngine->araTempoBridge().settingChanged();
    if (! on || ! projectOpen || audioEngine->isPlaying() || ! canEditWithARA())
        return;
    settleARAClips();
    clipsChanged();
}

void ProjectState::settleARAWhenIdle()
{
    if (! settlesARAWhenScanned)
        return;
    if (isEditingClips() || ClipStretcher::isRunning() || audioEngine->isPlaying() || ! canEditWithARA())
    {
        juce::Timer::callAfterDelay (200, [weak = juce::WeakReference<ProjectState> (this)]
        {
            if (auto* self = weak.get())
                self->settleARAWhenIdle();
        });
        return;
    }
    settleARAClips();
    clipsChanged();
}
} // namespace mydaw
