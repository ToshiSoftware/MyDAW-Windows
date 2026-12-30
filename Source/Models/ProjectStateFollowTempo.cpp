// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Audio clips that follow the tempo (ProjectState+FollowTempo.swift): which
// stretched copy each of them needs, and making it (ClipTempo, ClipStretcher).

#include "ProjectState.h"
#include "../Audio/AudioEngine.h"
#include "../Audio/ClipStretching.h"
#include "../Platform/UnicodeText.h"
#include "ClipEditing.h"
#include "Localization.h"
#include "PianoRollController.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>

namespace mydaw
{
namespace
{
std::unique_ptr<juce::AudioFormatReader> openAudioFile (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    return std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
}

juce::String fileKey (const juce::File& file)
{
    return UnicodeText::precomposed (file.getFullPathName()).toLowerCase();
}

/** Destinations of all jobs, so that no copy is made twice. */
class JobList
{
public:
    void add (StretchJob job)
    {
        juce::String key;
        for (const auto& file : job.destinations)
            key << file.getFullPathName() << "|";
        if (keys.insert (key).second)
            jobs.push_back (std::move (job));
    }
    std::vector<StretchJob> jobs;

private:
    std::set<juce::String> keys;
};

/** What one clip needs at the song's tempos. */
struct StretchPlan
{
    FolderGroup::ClipRef ref;
    ClipTempo tempo;
    juce::String original;
    double duration = 0.0;
    double offset = 0.0;
    ClipWarp warp;
    // Ticks in the recording of the clip's edges and its fades' ends.
    double start = 0.0, end = 0.0, fadeInEnd = 0.0, fadeOutStart = 0.0;
    std::vector<juce::String> together;
};

StretchPlan makePlan (const FolderGroup::ClipRef& ref, const ClipDocument& clip, const TempoMap& map)
{
    const auto& tempo = *clip.tempo;
    const double edge = clip.sourceStartTime;
    const double start = tempo.contentTick (edge);
    const double offset = map.ticks (clip.startTime) - start;
    return { ref, tempo, clip.recordingPath(),
             tempo.rendered ? tempo.rendered->duration : clip.originalDuration, offset,
             ClipWarp (tempo, map.tempos(), offset),
             start,
             tempo.contentTick (edge + clip.duration),
             tempo.contentTick (edge + clip.fadeInDuration),
             tempo.contentTick (edge + clip.duration - clip.fadeOutDuration),
             { clip.recordingPath() } };
}

bool isAlongside (const StretchPlan& a, const StretchPlan& b)
{
    return a.tempo.follows == b.tempo.follows && a.tempo.tempos == b.tempo.tempos
        && std::abs (a.tempo.origin - b.tempo.origin) < 1e-6 && std::abs (a.offset - b.offset) < 0.01
        && std::abs (a.duration - b.duration) < 1e-6;
}
} // namespace

juce::File ProjectState::stretchedFolder() const
{
    return takesFolder().getChildFile ("Stretched");
}

// Turning it on and off -----------------------------------------------------------------

void ProjectState::toggleFollowTempo (const juce::String& trackID, const juce::String& clipID)
{
    if (! canEditTempoMap())
        return;
    selectForMenu (trackID, clipID);
    const auto folder = projectOpen ? projectFolder() : juce::File();
    std::vector<FolderGroup::ClipRef> targets;
    bool follows = false;
    for (const auto& [t, c] : menuTargets (trackID, clipID))
    {
        const auto& target = *clip (t, c);
        if (! resolvePath (target.filePath, folder).existsAsFile())
            continue;
        targets.push_back ({ t, c });
        follows = follows || ! target.followsTempo();   // off when all of them follow
    }
    setFollowTempo (follows, targets);
}

bool ProjectState::doMenuTargetsFollowTempo (const juce::String& trackID, const juce::String& clipID) const
{
    const auto targets = menuTargets (trackID, clipID);
    return std::all_of (targets.begin(), targets.end(), [this] (const auto& t)
                        { return const_cast<ProjectState*> (this)->clip (t.first, t.second)->followsTempo(); });
}

void ProjectState::setFollowTempo (bool follows, const std::vector<FolderGroup::ClipRef>& targets)
{
    if (! canEditTempoMap() || targets.empty())
        return;
    beginClipEdit();
    for (const auto& set : FolderGroup::clipSets (doc, targets))
        for (const auto& member : set)
        {
            auto& c = *clip (member.trackID, member.clipID);
            if (! c.tempo)
                c.tempo = recordedTempo (c, doc.tempoMap);
            c.tempo->follows = follows;
        }
    endClipEdit();
}

ClipTempo ProjectState::recordedTempo (const ClipDocument& c, const TempoMap& map)
{
    ClipTempo tempo;
    tempo.tempos = map.tempos();
    tempo.origin = c.startTime - c.sourceStartTime;
    return tempo;
}

void ProjectState::noteRecordedTempos()
{
    if (doc.tempoMap.hasOneTempo() || audioEngine->isRecording() || isRecordingLocked())
        return;
    for (auto& t : doc.tracks)
        for (auto& c : t.clips)
            if (! c.tempo)
                c.tempo = recordedTempo (c, doc.tempoMap);
}

// Keeping the copies right -----------------------------------------------------------------

ClipStretcher::Outcome ProjectState::makeStretchedFiles (const std::vector<StretchJob>& jobs)
{
    // The windows are drawn while it waits, before clipsChanged: the piano
    // roll must not look for notes that an edit or an undo has just removed.
    if (! jobs.empty())
        pianoRollController->validateSelection();
    return ClipStretcher::run (jobs);
}

ProjectState::StretchResult ProjectState::refreshStretchedClips()
{
    const auto map = doc.tempoMap;
    const auto folder = projectOpen ? projectFolder() : juce::File();
    std::map<juce::String, bool> known;
    auto exists = [&] (const juce::String& path)
    {
        auto it = known.find (path);
        if (it == known.end())
            it = known.emplace (path, resolvePath (path, folder).existsAsFile()).first;
        return it->second;
    };
    std::vector<FolderGroup::ClipRef> targets;
    std::set<juce::String> ids;
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
        {
            // Without a noted tempo the song's has not changed since. A
            // recording that is gone must not stand in the way of the rest.
            if (! c.tempo || ! (c.tempo->follows || c.tempo->rendered) || ! (c.originalDuration > 0.0) || ! exists (c.recordingPath()))
                continue;
            targets.push_back ({ t.id, c.id });
            ids.insert (c.id);
        }
    if (targets.empty())
        return {};

    std::vector<StretchPlan> plans;
    for (const auto& set : FolderGroup::clipSets (doc, targets))
    {
        std::vector<StretchPlan> members;
        for (const auto& ref : set)
            if (ids.count (ref.clipID) > 0)
                members.push_back (makePlan (ref, *clip (ref.trackID, ref.clipID), map));
        // Recorded together: stretched together.
        if (members.size() > 1 && std::all_of (members.begin(), members.end(), [&] (const StretchPlan& p) { return isAlongside (p, members.front()); }))
        {
            std::vector<juce::String> all;
            std::optional<double> rate;
            bool sameRate = true;
            for (const auto& p : members)
                if (std::find (all.begin(), all.end(), p.original) == all.end())
                {
                    all.push_back (p.original);
                    const double r = recordingSampleRate (resolvePath (p.original, folder));
                    sameRate = sameRate && r == rate.value_or (r);
                    rate = r;
                }
            if (sameRate)
            {
                // By name, as on the Mac: the copies' names depend on the order.
                std::sort (all.begin(), all.end(), [&] (const juce::String& a, const juce::String& b)
                           { return resolvePath (a, folder).getFileName().compare (resolvePath (b, folder).getFileName()) < 0; });
                for (auto& p : members)
                    p.together = all;
            }
        }
        for (auto& p : members)
            plans.push_back (std::move (p));
    }

    struct Change { StretchPlan* plan; juce::String path; };
    std::vector<Change> changes;
    JobList work;
    for (auto& plan : plans)
    {
        const auto& c = *clip (plan.ref.trackID, plan.ref.clipID);
        const auto& rendered = plan.tempo.rendered;
        // Most clips of an edit: still the same copy.
        if (plan.tempo.follows && rendered && rendered->tempos == map.tempos() && std::abs (rendered->offset - plan.offset) < 0.001
            && rendered->together == plan.together && exists (c.filePath))
            continue;
        if (! plan.tempo.follows || plan.warp.isUnchanged (plan.duration))
        {
            if (rendered)
                changes.push_back ({ &plan, plan.original });
            continue;
        }
        auto copyOf = [&] (const juce::String& original)
        {
            return stretchedFolder().getChildFile (plan.warp.fileName (original, plan.together, plan.duration));
        };
        const auto destination = relativePath (copyOf (plan.original), folder);
        changes.push_back ({ &plan, destination });
        if (! exists (destination))
        {
            StretchJob job { {}, {}, plan.warp, plan.duration };
            for (const auto& original : plan.together)
            {
                job.originals.push_back (resolvePath (original, folder));
                job.destinations.push_back (copyOf (original));
            }
            work.add (std::move (job));
        }
    }
    if (const auto outcome = makeStretchedFiles (work.jobs); ! outcome.ok)
        return { false, outcome.cancelled, false, outcome.error };
    // Nothing should change the clips during the wait; if something did, the
    // whole edit is taken back rather than half of it kept.
    if (! work.jobs.empty()
        && std::any_of (plans.begin(), plans.end(), [this] (const StretchPlan& p) { return clip (p.ref.trackID, p.ref.clipID) == nullptr; }))
        return { false, true, false, {} };

    bool changed = false;
    for (const auto& change : changes)
    {
        const auto& plan = *change.plan;
        auto* c = clip (plan.ref.trackID, plan.ref.clipID);
        if (c == nullptr)
            continue;
        auto tempo = plan.tempo;
        tempo.rendered.reset();
        if (change.path != plan.original)
            tempo.rendered = ClipTempo::Rendered { plan.original, plan.together, plan.duration, map.tempos(), plan.offset };
        if (change.path == c->filePath)
        {
            c->tempo = tempo;   // moved, but still the same copy
            continue;
        }
        const TempoMap recorded (tempo.tempos, {});
        auto time = [&] (double tick)
        {
            return tempo.rendered ? plan.warp.heardTimeAtTick (tick) : recorded.seconds (tick) - tempo.origin;
        };
        const double start = std::max (0.0, time (plan.start)), end = time (plan.end);
        const double fadeIn = time (plan.fadeInEnd) - start, fadeOut = end - time (plan.fadeOutStart);
        c->tempo = tempo;
        ClipEdit::setTrim (*c, c->startTime, start, end - start);
        c->filePath = change.path;
        if (const auto reader = openAudioFile (resolvePath (change.path, folder)); reader != nullptr && reader->sampleRate > 0.0)
        {
            c->originalDuration = (double) reader->lengthInSamples / reader->sampleRate;
            c->duration = std::min (c->duration, std::max (0.0, c->originalDuration - c->sourceStartTime));
        }
        ClipEdit::setFadeIn (*c, fadeIn);
        ClipEdit::setFadeOut (*c, fadeOut);
        changed = true;
    }
    return { true, false, changed, {} };
}

double ProjectState::recordingSampleRate (const juce::File& file)
{
    const auto key = file.getFullPathName() + "|" + juce::String (file.getLastModificationTime().toMilliseconds());
    auto it = recordingSampleRates.find (key);
    if (it == recordingSampleRates.end())
    {
        const auto reader = openAudioFile (file);
        it = recordingSampleRates.emplace (key, reader != nullptr ? reader->sampleRate : 0.0).first;
    }
    return it->second;
}

void ProjectState::restoreMissingStretchedFiles()
{
    const auto folder = projectOpen ? projectFolder() : juce::File();
    JobList work;
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
        {
            if (! c.isStretched())
                continue;
            const auto file = resolvePath (c.filePath, folder);
            if (file.existsAsFile())
                continue;
            const auto& rendered = *c.tempo->rendered;
            const auto warp = *c.tempo->warp();
            StretchJob job { {}, {}, warp, rendered.duration };
            bool complete = true;
            for (const auto& original : rendered.together)
            {
                job.originals.push_back (resolvePath (original, folder));
                complete = complete && job.originals.back().existsAsFile();
                job.destinations.push_back (original == rendered.original
                                                ? file
                                                : file.getSiblingFile (warp.fileName (original, rendered.together, rendered.duration)));
            }
            if (complete && ! job.originals.empty())
                work.add (std::move (job));
        }
    // What cannot be made stays missing, and is shown so.
    if (const auto outcome = makeStretchedFiles (work.jobs); ! outcome.ok)
        juce::Logger::writeToLog ("Could not make stretched recordings again: " + outcome.error);
}

void ProjectState::deleteUnusedStretchedFiles (const std::vector<juce::File>& others)
{
    std::set<juce::String> used;
    for (const auto& file : others)
        used.insert (fileKey (file));
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
            used.insert (fileKey (resolvePath (c.filePath, projectFolder())));
    const auto folder = stretchedFolder();
    if (! folder.isDirectory())
        return;
    for (const auto& file : folder.findChildFiles (juce::File::findFiles | juce::File::ignoreHiddenFiles, false, "*.wav"))
    {
        // Only what this folder's names look like: recording, "_", ten hex digits.
        const auto name = file.getFileNameWithoutExtension();
        const auto digits = name.getLastCharacters (10);
        if (name.length() > 11 && name[name.length() - 11] == '_' && digits.containsOnly ("0123456789abcdef")
            && used.count (fileKey (file)) == 0)
            file.deleteFile();
    }
}
} // namespace mydaw
