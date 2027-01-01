// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Changing the pitch of clips from its window (the ProjectState part of
// ClipPitchEditing.swift). The conversion: ProjectStateFollowTempo.cpp.

#include "ProjectState.h"
#include "../Audio/AudioEngine.h"
#include "../Audio/BasePitch.h"

#include <thread>

namespace mydaw
{
bool ProjectState::canChangeClipPitch() const
{
    return ! audioEngine->isRecording() && ! isRecordingLocked() && ! isEditLocked();
}

bool ProjectState::canShowClipPitch (const juce::String& trackID, const juce::String& clipID) const
{
    if (! canChangeClipPitch())
        return false;
    const auto folder = projectOpen ? projectFolder() : juce::File();
    for (const auto& [t, c] : menuTargets (trackID, clipID))
        if (const auto* found = FolderGroup::clip (doc, { t, c }); found != nullptr && resolvePath (found->filePath, folder).existsAsFile())
            return true;
    return false;
}

void ProjectState::showClipPitch (const juce::String& trackID, const juce::String& clipID)
{
    if (! canChangeClipPitch())
        return;
    cancelStripSilence();
    closeClipPitch();
    selectForMenu (trackID, clipID);
    const auto folder = projectOpen ? projectFolder() : juce::File();
    std::vector<FolderGroup::ClipRef> targets;
    for (const auto& [t, c] : menuTargets (trackID, clipID))
        if (resolvePath (clip (t, c)->filePath, folder).existsAsFile())
            targets.push_back ({ t, c });
    if (targets.empty())
        return;
    std::vector<std::vector<juce::String>> sets;
    std::vector<std::optional<ClipPitch>> pitches;
    for (const auto& set : FolderGroup::clipSets (doc, targets))
    {
        sets.emplace_back();
        for (const auto& ref : set)
        {
            sets.back().push_back (ref.clipID);
            pitches.push_back (clip (ref.trackID, ref.clipID)->pitch());
        }
    }
    pitchEditor = std::make_shared<ClipPitchEditor> (std::move (sets), pitches);
    ++pitchEditorSerial;
    findPresentPitch();
    sendChangeMessage();
}

void ProjectState::closeClipPitch()
{
    if (pitchEditor == nullptr || isApplyingClipPitch)
        return;
    pitchEditor = nullptr;
    sendChangeMessage();
}

std::vector<std::vector<FolderGroup::ClipRef>> ProjectState::clipPitchTargets() const
{
    std::vector<std::vector<FolderGroup::ClipRef>> targets;
    if (pitchEditor == nullptr)
        return targets;
    std::map<juce::String, juce::String> trackOf;
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
            trackOf[c.id] = t.id;
    for (const auto& set : pitchEditor->sets)
    {
        std::vector<FolderGroup::ClipRef> refs;
        for (const auto& id : set)
            if (const auto found = trackOf.find (id); found != trackOf.end())
                refs.push_back ({ found->second, id });
        if (! refs.empty())
            targets.push_back (std::move (refs));
    }
    return targets;
}

bool ProjectState::changesClipPitch() const
{
    for (const auto& set : clipPitchTargets())
        for (const auto& ref : set)
        {
            const auto pitch = FolderGroup::clip (doc, ref)->pitch();
            if (pitchEditor->changing (pitch) != pitch)
                return true;
        }
    return false;
}

void ProjectState::applyClipPitch()
{
    if (pitchEditor == nullptr || isApplyingClipPitch || ! canChangeClipPitch() || ! changesClipPitch())
        return;
    std::vector<FolderGroup::ClipRef> targets;
    for (const auto& set : clipPitchTargets())
        targets.insert (targets.end(), set.begin(), set.end());
    const auto editor = pitchEditor;
    {
        const juce::ScopedValueSetter<bool> applying (isApplyingClipPitch, true, false);
        setClipPitch (targets, [&] (const ClipDocument& c) { return editor->changing (c.pitch()); });
    }
    findPresentPitch();
    sendChangeMessage();
}

void ProjectState::findPresentPitch()
{
    const int search = ++pitchSearch;
    pitchEditor->presentPitch.clear();
    const auto sets = clipPitchTargets();
    if (sets.size() != 1)
        return;
    const auto& c = *clip (sets.front().front().trackID, sets.front().front().clipID);
    const auto file = resolvePath (c.filePath, projectOpen ? projectFolder() : juce::File());
    try
    {
        std::thread ([self = juce::WeakReference<ProjectState> (this), search, file, start = c.sourceStartTime, duration = c.duration]
        {
            std::optional<double> frequency;
            try
            {
                frequency = BasePitch::steadyPitch (file, start, duration);
            }
            catch (...) {}   // none to show
            if (! frequency)
                return;
            juce::MessageManager::callAsync ([self, search, hertz = *frequency]
            {
                if (self == nullptr || self->pitchEditor == nullptr || self->pitchSearch != search)
                    return;
                self->pitchEditor->presentPitch = ClipPitchEditor::nameOfFrequency (hertz);
                self->sendChangeMessage();
            });
        }).detach();
    }
    catch (const std::exception&) {}   // no thread left: nothing is shown
}
} // namespace mydaw
