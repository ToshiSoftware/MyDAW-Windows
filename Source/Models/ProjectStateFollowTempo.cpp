// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Audio clips that follow the tempo, have their pitch changed or were edited in
// an ARA plug-in
// (ProjectState+FollowTempo.swift): which converted copy each of them needs,
// and making it (ClipTempo, ClipStretcher).

#include "ProjectState.h"
#include "../Audio/AudioEngine.h"
#include "../Audio/ARAClipHost.h"
#include "../Audio/ClipStretching.h"
#include "../Platform/UnicodeText.h"
#include "ClipEditing.h"
#include "Localization.h"
#include "PianoRollController.h"
#include "../Audio/PluginCatalog.h"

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
    void add (ARARenderJob job)
    {
        if (keys.insert (job.destination.getFullPathName()).second)
            edited.push_back (std::move (job));
    }
    void add (StretchJob job)
    {
        juce::String key;
        for (const auto& file : job.destinations)
            key << file.getFullPathName() << "|";
        if (keys.insert (key).second)
            jobs.push_back (std::move (job));
    }
    bool isEmpty() const { return jobs.empty() && edited.empty(); }
    std::vector<StretchJob> jobs;
    /** Sound to be written by ARA plug-ins first. */
    std::vector<ARARenderJob> edited;

private:
    std::set<juce::String> keys;
};

/** A part of a recording, in seconds. */
struct RecordingPart
{
    /** Converted on each side of what a clip uses, so its edges can be drawn
        out; made again when less than leastSpare is left. */
    static constexpr double spare = 5.0, leastSpare = 1.0;

    double start = 0.0, end = 0.0;

    bool operator== (const RecordingPart&) const = default;
    double length() const { return end - start; }
    RecordingPart unionWith (const RecordingPart& other) const { return { std::min (start, other.start), std::max (end, other.end) }; }

    /** With the spare sides, in whole seconds within the recording. */
    RecordingPart widened (double duration) const
    {
        const double first = std::max (0.0, std::floor (start - spare));
        const double last = std::min (duration, std::ceil (end + spare));
        // A clip beyond the end of its recording plays silence.
        return first < last ? RecordingPart { first, last } : RecordingPart { 0.0, duration };
    }
};

/** What one clip needs at the song's tempos and its pitch. */
struct StretchPlan
{
    FolderGroup::ClipRef ref;
    ClipTempo tempo;
    juce::String original;
    /** Length of the recording in seconds. */
    double duration = 0.0;
    /** Ticks from the recording's own tempos to where the clip now is. */
    double place = 0.0;
    /** Whether the clip plays a copy, and the curve of that one: the
        recording's own tempos when only the pitch is changed. */
    bool needsCopy = false;
    std::vector<TempoPoint> tempos;
    double offset = 0.0;
    /** Ticks in the recording of the clip's edges and its fades' ends. */
    double start = 0.0, end = 0.0, fadeInEnd = 0.0, fadeOutStart = 0.0;
    std::vector<juce::String> together;
    /** The ARA plug-in's edits; nothing also when they cannot be had here. */
    std::optional<ClipARAEdit> ara;
    /** The plug-in is not there: only the part it has edited can be played. */
    bool isARAFixed = false;
    /** What a copy with another pitch or edits covers; nothing: all of the recording. */
    std::optional<RecordingPart> part;

    ClipWarp warp() const { return ClipWarp (tempo, tempos, offset, part ? part->start : 0.0); }
    std::optional<double> partStart() const { return part ? std::optional<double> (part->start) : std::nullopt; }
    bool needsPart() const { return tempo.pitch || ara; }
    double convertedDuration() const { return part ? part->length() : duration; }

    /** The clip's edges in the recording, in seconds. */
    RecordingPart used() const
    {
        const TempoMap recorded (tempo.tempos, {});
        return { recorded.seconds (start) - tempo.origin, recorded.seconds (end) - tempo.origin };
    }

    /** The part its present copy covers, while the clip's edges are not too
        near its ends. */
    std::optional<RecordingPart> presentPart() const
    {
        const auto& rendered = tempo.rendered;
        if (! rendered || ! rendered->start || (rendered->ara ? rendered->ara->editID : juce::String()) != (ara ? ara->id() : juce::String())
            || (! ara && rendered->pitch != tempo.pitch))
            return std::nullopt;
        const RecordingPart present { *tempo.rendered->start, *tempo.rendered->start + tempo.rendered->duration };
        if (isARAFixed)
            return present;
        const auto u = used();
        if ((present.start <= 0.0 || present.start <= u.start - RecordingPart::leastSpare)
            && (present.end >= duration - 0.001 || present.end >= u.end + RecordingPart::leastSpare))
            return present;
        return std::nullopt;
    }

    /** The file its edits are written to; path gives a name in Recordings\ARA as clips have it. */
    std::optional<ClipTempo::EditedSound> editedSound (const std::function<juce::String (const juce::String&)>& path) const
    {
        if (! ara || ! part)
            return std::nullopt;
        return ClipTempo::EditedSound { ara->id(), path (ara->fileName (original, part->start, part->length())) };
    }

    bool changesOnlyPitch() const { return tempos == tempo.tempos && offset == 0.0; }

    /** Whether one copy can serve both. */
    bool sharesCopy (const StretchPlan& other) const
    {
        if (together != other.together || tempo.pitch != other.tempo.pitch || ara != other.ara || isARAFixed || other.isARAFixed)
            return false;
        // Without stretching it does not matter where they were recorded.
        return (changesOnlyPitch() && other.changesOnlyPitch())
            || (tempo.tempos == other.tempo.tempos && std::abs (tempo.origin - other.tempo.origin) < 1e-6
                && tempos == other.tempos && std::abs (offset - other.offset) < 0.01);
    }
};

/** recordingDuration: of the whole recording, also when the copy is made of a part. */
StretchPlan makePlan (const FolderGroup::ClipRef& ref, const ClipDocument& clip, const TempoMap& map, double recordingDuration,
                      const std::function<bool (const juce::String&)>& exists)
{
    StretchPlan p;
    p.ref = ref;
    p.tempo = *clip.tempo;
    const auto& tempo = p.tempo;
    const double edge = clip.sourceStartTime;
    p.original = clip.recordingPath();
    p.duration = recordingDuration;
    p.start = tempo.contentTick (edge);
    p.place = map.ticks (clip.startTime) - p.start;
    // Quicker than looking along the curve again.
    const bool isStretchedForNow = tempo.isStretched() && tempo.rendered->tempos == map.tempos()
                                && std::abs (tempo.rendered->offset - p.place) < 0.001;
    const bool stretches = tempo.follows
                        && (isStretchedForNow || ! ClipWarp (tempo, map.tempos(), p.place).isUnchanged (p.duration));
    p.ara = tempo.ara;
    p.tempos = stretches ? map.tempos() : tempo.tempos;
    p.offset = stretches ? p.place : 0.0;
    p.end = tempo.contentTick (edge + clip.duration);
    p.fadeInEnd = tempo.contentTick (edge + clip.fadeInDuration);
    p.fadeOutStart = tempo.contentTick (edge + clip.duration - clip.fadeOutDuration);
    p.together = { p.original };
    // The plug-in is asked for only when there is something to make.
    if (tempo.ara)
    {
        const bool hasSound = tempo.rendered && tempo.rendered->ara && tempo.rendered->ara->editID == tempo.ara->id() && exists (tempo.rendered->ara->file);
        if (! (hasSound && p.presentPart()) && ! ARAClipHost::canUse (*tempo.ara))
        {
            p.isARAFixed = hasSound;
            if (! hasSound)
                p.ara.reset();
        }
    }
    p.needsCopy = stretches || tempo.pitch || p.ara;
    return p;
}

bool isAlongside (const StretchPlan& a, const StretchPlan& b)
{
    return a.tempo.follows == b.tempo.follows && a.tempo.pitch == b.tempo.pitch && a.tempo.tempos == b.tempo.tempos
        && std::abs (a.tempo.origin - b.tempo.origin) < 1e-6 && std::abs (a.place - b.place) < 0.01
        && std::abs (a.duration - b.duration) < 1e-6;
}
} // namespace

juce::File ProjectState::stretchedFolder() const
{
    return takesFolder().getChildFile ("Stretched");
}

juce::File ProjectState::araFolder() const
{
    return takesFolder().getChildFile ("ARA");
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

void ProjectState::setClipPitch (const std::vector<FolderGroup::ClipRef>& wanted,
                                 const std::function<std::optional<ClipPitch> (const ClipDocument&)>& value)
{
    const auto folder = projectOpen ? projectFolder() : juce::File();
    std::vector<FolderGroup::ClipRef> targets;
    for (const auto& ref : wanted)
        if (const auto* c = clip (ref.trackID, ref.clipID); c != nullptr && resolvePath (c->filePath, folder).existsAsFile())
            targets.push_back (ref);
    if (! canChangeClipPitch() || targets.empty())
        return;
    beginClipEdit();
    for (const auto& set : FolderGroup::clipSets (doc, targets))
    {
        const auto pitch = value (*clip (set.front().trackID, set.front().clipID));
        for (const auto& member : set)
        {
            auto& c = *clip (member.trackID, member.clipID);
            if (c.pitch() == pitch)
                continue;
            if (! c.tempo)
                c.tempo = recordedTempo (c, doc.tempoMap);
            c.tempo->pitch = pitch;
        }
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

ClipStretcher::Outcome ProjectState::makeStretchedFiles (const std::vector<StretchJob>& jobs, const std::vector<ARARenderJob>& edited)
{
    // The windows are drawn while it waits, before clipsChanged: the piano
    // roll must not look for notes that an edit or an undo has just removed.
    if (! jobs.empty() || ! edited.empty())
        pianoRollController->validateSelection();
    return ClipStretcher::run (jobs, edited);
}

ProjectState::StretchResult ProjectState::refreshStretchedClips()
{
    const auto map = doc.tempoMap;
    const auto folder = projectOpen ? projectFolder() : juce::File();
    std::map<juce::String, bool> known;
    const std::function<bool (const juce::String&)> exists = [&] (const juce::String& path)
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
            if (! c.tempo || ! (c.tempo->follows || c.tempo->rendered || c.tempo->pitch || c.tempo->ara)
                // A plug-in's sound may be missing: the recording is there.
                || ! (c.originalDuration > 0.0 || (c.tempo->rendered && c.tempo->rendered->ara)) || ! exists (c.recordingPath()))
                continue;
            targets.push_back ({ t.id, c.id });
            ids.insert (c.id);
        }
    if (targets.empty())
        return {};

    std::map<juce::String, double> lengths;   // of recordings looked up so far
    /** A copy made of a part knows only that part. */
    auto recordingDuration = [&] (const ClipDocument& c)
    {
        if (! c.playsCopy())
            return c.originalDuration;
        const auto& rendered = *c.tempo->rendered;
        if (! rendered.start)
            return rendered.duration;
        auto it = lengths.find (rendered.original);
        if (it == lengths.end())
        {
            const auto reader = openAudioFile (resolvePath (rendered.original, folder));
            it = lengths.emplace (rendered.original, reader != nullptr && reader->sampleRate > 0.0
                                                         ? (double) reader->lengthInSamples / reader->sampleRate
                                                         : *rendered.start + rendered.duration).first;
        }
        return it->second;
    };
    std::vector<StretchPlan> plans;
    /** Plans whose copy needs a new part of the recording, by index. */
    struct NewPart { std::vector<size_t> members; RecordingPart part; };
    std::vector<NewPart> newParts;
    for (const auto& set : FolderGroup::clipSets (doc, targets))
    {
        std::vector<StretchPlan> members;
        for (const auto& ref : set)
            if (ids.count (ref.clipID) > 0)
            {
                const auto& c = *clip (ref.trackID, ref.clipID);
                members.push_back (makePlan (ref, c, map, recordingDuration (c), exists));
            }
        // Recorded together: converted together, except those a plug-in has
        // changed, whose phase is another.
        const auto plainEnd = std::stable_partition (members.begin(), members.end(), [] (const StretchPlan& p) { return ! p.ara; });
        const auto plain = (size_t) (plainEnd - members.begin());
        bool isTogether = false;
        if (plain > 1 && std::all_of (members.begin(), plainEnd, [&] (const StretchPlan& p) { return isAlongside (p, members.front()); }))
        {
            std::vector<juce::String> all;
            std::optional<double> rate;
            bool sameRate = true;
            for (size_t i = 0; i < plain; ++i)
                if (const auto& p = members[i]; std::find (all.begin(), all.end(), p.original) == all.end())
                {
                    all.push_back (p.original);
                    const double r = recordingSampleRate (resolvePath (p.original, folder));
                    sameRate = sameRate && r == rate.value_or (r);
                    rate = r;
                }
            isTogether = sameRate;
            if (isTogether)
            {
                // By name, as on the Mac: the copies' names depend on the order.
                std::sort (all.begin(), all.end(), [&] (const juce::String& a, const juce::String& b)
                           { return resolvePath (a, folder).getFileName().compare (resolvePath (b, folder).getFileName()) < 0; });
                for (size_t i = 0; i < plain; ++i)
                    members[i].together = all;
            }
        }
        const auto first = plans.size();
        for (auto& p : members)
            plans.push_back (std::move (p));
        std::vector<std::vector<size_t>> sharing;
        for (auto index = first; index < plans.size(); ++index)
        {
            if (sharing.empty() || ! isTogether || index >= first + plain)
                sharing.emplace_back();
            sharing.back().push_back (index);
        }
        for (const auto& shared : sharing)
        {
            const auto& lead = plans[shared.front()];
            if (! lead.needsCopy || ! lead.needsPart())
                continue;
            if (const auto part = lead.presentPart();
                part && std::all_of (shared.begin(), shared.end(), [&] (size_t i) { return plans[i].presentPart() == part; }))
            {
                for (const auto index : shared)
                    plans[index].part = part;
                continue;
            }
            // Clips near one another in a recording share a copy, so the sound
            // goes on without a break where they meet.
            auto used = lead.used();
            for (const auto index : shared)
                used = used.unionWith (plans[index].used());
            NewPart entry { shared, used.widened (lead.duration) };
            for (auto it = newParts.begin(); it != newParts.end();)
            {
                if (! plans[it->members.front()].sharesCopy (lead)
                    || ! (it->part.start < entry.part.end && entry.part.start < it->part.end))
                {
                    ++it;
                    continue;
                }
                entry.members.insert (entry.members.end(), it->members.begin(), it->members.end());
                entry.part = entry.part.unionWith (it->part);
                it = newParts.erase (it);
            }
            newParts.push_back (std::move (entry));
        }
    }
    for (const auto& entry : newParts)
        for (const auto index : entry.members)
            plans[index].part = entry.part;

    struct Change { StretchPlan* plan; juce::String path; };
    std::vector<Change> changes;
    JobList work;
    for (auto& plan : plans)
    {
        const auto& c = *clip (plan.ref.trackID, plan.ref.clipID);
        const auto& rendered = plan.tempo.rendered;
        if (! plan.needsCopy)
        {
            if (rendered)
                changes.push_back ({ &plan, plan.original });
            continue;
        }
        const double duration = plan.convertedDuration();
        const auto edited = plan.editedSound ([&] (const juce::String& name) { return relativePath (araFolder().getChildFile (name), folder); });
        // Most clips of an edit: still the same copy.
        if (rendered && rendered->tempos == plan.tempos && std::abs (rendered->offset - plan.offset) < 0.001
            && rendered->together == plan.together && rendered->pitch == plan.tempo.pitch && rendered->ara == edited && rendered->start == plan.partStart()
            && std::abs (rendered->duration - duration) < 1e-6 && exists (c.filePath))
            continue;
        const auto warp = plan.warp();
        auto copyOf = [&] (const juce::String& original)
        {
            return stretchedFolder().getChildFile (warp.fileName (original, plan.together, duration, plan.partStart(), plan.tempo.pitch,
                                                                       plan.ara ? plan.ara->id() : juce::String()));
        };
        // With nothing but the edits, the clip plays the edited sound itself.
        const bool isOnlyEdited = edited && plan.changesOnlyPitch() && ! plan.tempo.pitch;
        const auto destination = isOnlyEdited ? edited->file : relativePath (copyOf (plan.original), folder);
        changes.push_back ({ &plan, destination });
        if (! exists (destination))
        {
            if (edited && ! exists (edited->file))
                work.add (ARARenderJob { resolvePath (plan.original, folder), *plan.ara, plan.part->start, duration, resolvePath (edited->file, folder) });
            if (isOnlyEdited)
                continue;
            // The edited sound is a file of its own, of that part only.
            StretchJob job { {}, {}, warp, duration, plan.part && ! edited ? plan.part->start : 0.0, plan.tempo.pitch };
            for (const auto& original : plan.together)
            {
                job.originals.push_back (resolvePath (edited ? edited->file : original, folder));
                job.destinations.push_back (copyOf (original));
            }
            work.add (std::move (job));
        }
    }
    if (const auto outcome = makeStretchedFiles (work.jobs, work.edited); ! outcome.ok)
        return { false, outcome.cancelled, false, outcome.error };
    // Nothing should change the clips during the wait; if something did, the
    // whole edit is taken back rather than half of it kept.
    if (! work.isEmpty()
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
            tempo.rendered = ClipTempo::Rendered { plan.original, plan.together, plan.partStart(), plan.convertedDuration(),
                                                  plan.tempo.pitch, plan.tempos, plan.offset,
                                                  plan.editedSound ([&] (const juce::String& name) { return relativePath (araFolder().getChildFile (name), folder); }) };
        if (change.path == c->filePath)
        {
            c->tempo = tempo;   // moved, but still the same copy
            continue;
        }
        const TempoMap recorded (tempo.tempos, {});
        const auto warp = plan.warp();
        auto time = [&] (double tick)
        {
            return tempo.rendered ? warp.heardTimeAtTick (tick) : recorded.seconds (tick) - tempo.origin;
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
            if (! c.playsCopy())
                continue;
            const auto file = resolvePath (c.filePath, folder);
            if (file.existsAsFile())
                continue;
            const auto& rendered = *c.tempo->rendered;
            const auto warp = *c.tempo->warp();
            if (rendered.ara)
            {
                const auto sound = resolvePath (rendered.ara->file, folder), original = resolvePath (rendered.original, folder);
                if (! sound.existsAsFile())
                {
                    const auto& edit = c.tempo->ara;
                    if (! original.existsAsFile() || ! edit || edit->id() != rendered.ara->editID || ! ARAClipHost::canUse (*edit))
                        continue;
                    work.add (ARARenderJob { original, *edit, rendered.start.value_or (0.0), rendered.duration, sound });
                }
                if (file != sound)
                    work.add (StretchJob { { sound }, { file }, warp, rendered.duration, 0.0, rendered.pitch });
                continue;
            }
            StretchJob job { {}, {}, warp, rendered.duration, rendered.start.value_or (0.0), rendered.pitch };
            bool complete = true;
            for (const auto& original : rendered.together)
            {
                job.originals.push_back (resolvePath (original, folder));
                complete = complete && job.originals.back().existsAsFile();
                job.destinations.push_back (original == rendered.original
                                                ? file
                                                : file.getSiblingFile (warp.fileName (original, rendered.together, rendered.duration, rendered.start, rendered.pitch)));
            }
            if (complete && ! job.originals.empty())
                work.add (std::move (job));
        }
    // What cannot be made stays missing, and is shown so.
    if (const auto outcome = makeStretchedFiles (work.jobs, work.edited); ! outcome.ok)
        juce::Logger::writeToLog ("Could not make converted recordings again: " + outcome.error);
}

void ProjectState::settleARAClips()
{
    settlesARAWhenScanned = false;
    std::vector<FolderGroup::ClipRef> edited;
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
            if (c.araEdit())
                edited.push_back ({ t.id, c.id });
    if (edited.empty())
        return;
    const auto folder = projectFolder();
    auto plays = [&] (const ClipDocument& c)
    {
        return c.playsCopy() && c.tempo->rendered->ara && resolvePath (c.filePath, folder).existsAsFile();
    };
    auto areAllHeard = [&]
    {
        return std::all_of (edited.begin(), edited.end(), [&] (const auto& ref) { return plays (*clip (ref.trackID, ref.clipID)); });
    };
    // At MyDAW's start the list of plug-ins may not be complete yet.
    if (! areAllHeard() && ARAClipHost::isOn() && catalog->isScanning())
    {
        settlesARAWhenScanned = true;
        return;
    }
    StretchResult result;
    try
    {
        result = refreshStretchedClips();
    }
    catch (const std::exception& e)
    {
        result = { false, false, false, e.what() };
    }
    if (! result.ok)
        juce::Logger::writeToLog ("Could not bring back the sound edited in plug-ins: " + result.error);
    int silent = 0;
    juce::StringArray names;
    for (const auto& ref : edited)
        if (const auto* c = clip (ref.trackID, ref.clipID); c != nullptr && c->araEdit() && ! plays (*c))
        {
            ++silent;
            names.addIfNotAlreadyThere (ARAPlugin::nameOf (c->araEdit()->plugin()));
        }
    if (silent == 0)
        return;
    names.sort (false);
    presentError (trFormat ("%lld clips were edited with %@, and the edited sound could not be found or made here. They play the original recordings. The edits are kept in the project.",
                            { juce::String (silent), names.joinIntoString (", ") }));
}

void ProjectState::deleteUnusedStretchedFiles (const std::vector<juce::File>& others)
{
    std::set<juce::String> used;
    for (const auto& file : others)
        used.insert (fileKey (file));
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
        {
            used.insert (fileKey (resolvePath (c.filePath, projectFolder())));
            if (c.playsCopy() && c.tempo->rendered->ara)
                used.insert (fileKey (resolvePath (c.tempo->rendered->ara->file, projectFolder())));
        }
    juce::Array<juce::File> files;
    for (const auto& folder : { stretchedFolder(), araFolder() })
        if (folder.isDirectory())
            folder.findChildFiles (files, juce::File::findFiles | juce::File::ignoreHiddenFiles, false, "*.wav");
    for (const auto& file : files)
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
