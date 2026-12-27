// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Instrument tracks, MIDI clips in the arranger, MIDI file import and MIDI
// recording (the instrument parts of ProjectState.swift,
// ProjectState+MIDIClips.swift and the MIDI capture of AudioEngineManager).
//
// MIDI clips share the clip selection with audio clips (clip IDs are UUIDs,
// so a track's set can hold both). Their positions are ticks; the commands
// work on ticks of the playhead at the project tempo.

#include "ProjectState.h"
#include "PianoRollController.h"
#include "AppSettings.h"
#include "ClipEditing.h"
#include "ClipLayering.h"
#include "Localization.h"
#include "MIDITiming.h"
#include "StandardMIDIFile.h"
#include "../Audio/AudioEngine.h"
#include "../Audio/PluginCatalog.h"

#include <algorithm>
#include <cmath>

namespace mydaw
{
namespace
{
/** Shortest MIDI clip a trim leaves: a sixteenth note. */
constexpr juce::int64 minimumMIDIClipTicks = MIDITiming::ticksPerBeat / 4;

class CallbackTimer : public juce::Timer
{
public:
    explicit CallbackTimer (std::function<void()> f) : callback (std::move (f)) {}
    void timerCallback() override { callback(); }

private:
    std::function<void()> callback;
};

/** Two-button question; done (true for the first button) runs unless the state went away. */
void ask (const juce::String& title, const juce::String& message, const juce::String& yes, const juce::String& no,
          std::function<void (bool)> done)
{
    auto* window = new juce::AlertWindow (title, message, juce::MessageBoxIconType::QuestionIcon);
    window->addButton (yes, 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton (no, 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([done] (int result) { done (result == 1); }), true);
}

juce::String tempoText (double tempo)
{
    return tempo == std::round (tempo) ? juce::String ((juce::int64) tempo) : juce::String (tempo, 2);
}

juce::String meterText (const MusicalMeter& m)
{
    return juce::String (m.beatsPerBar) + "/" + juce::String (m.beatUnit);
}

juce::int64 endTick (const MIDIClipDocument& c) { return c.startTick + c.lengthTicks; }
juce::int64 timelineTick (const MIDIClipDocument& c, juce::int64 contentTick) { return c.startTick + contentTick - c.contentOffsetTicks; }

MIDIClipDocument duplicateClip (const MIDIClipDocument& c, juce::int64 startTick)
{
    auto copy = c;
    copy.id = ClipEdit::newID();
    copy.startTick = MIDITiming::clamped (std::max<juce::int64> (0, startTick));
    return copy;
}

size_t indexOf (const std::vector<MIDIClipDocument>& clips, const juce::String& id)
{
    for (size_t i = 0; i < clips.size(); ++i)
        if (clips[i].id == id)
            return i;
    return clips.size();
}
} // namespace

//==============================================================================
// Instrument tracks

bool ProjectState::canChangeInstrument() const
{
    return ! audioEngine->isPlaying() && ! audioEngine->isRecordPass();
}

juce::String ProjectState::trackName (const TrackPluginDescriptor& instrument)
{
    auto name = instrument.name;
    if (const int colon = name.indexOf (": "); colon >= 0)
        name = name.substring (colon + 2);
    // A trailing " (2->4)": the plug-in's channel layout.
    if (name.endsWithChar (')'))
    {
        const int open = name.lastIndexOfChar ('(');
        const auto inner = open >= 0 ? name.substring (open + 1, name.length() - 1) : juce::String();
        const int arrow = inner.indexOf ("->");
        if (arrow > 0 && arrow + 2 < inner.length()
            && inner.substring (0, arrow).containsOnly ("0123456789")
            && inner.substring (arrow + 2).containsOnly ("0123456789"))
            name = name.substring (0, open).trimEnd();
    }
    return name.isEmpty() ? instrument.name : name;
}

void ProjectState::addInstrumentTrack (const TrackPluginDescriptor& instrument, const juce::String& aboveRowID)
{
    if (! canChangeInstrument())
        return;
    auto [index, folderID] = newTrackPlace();
    if (aboveRowID.isNotEmpty())
    {
        const auto list = rows();
        for (int i = 0; i < (int) list.size(); ++i)
        {
            if (list[(size_t) i].id != aboveRowID)
                continue;
            if (list[(size_t) i].isFolder)
            {
                index = i + 1;
                folderID = aboveRowID;
            }
            else if (auto* t = track (aboveRowID))
            {
                index = i;
                folderID = t->folderID.value_or (juce::String());
            }
            break;
        }
    }
    const auto plugin = PluginCatalog::newInstance (instrument);
    NewTrack options;
    options.instrumentTrack = true;
    options.name = trackName (plugin);
    options.armed = true;
    options.instrument = plugin;
    insertNewTrack (index, folderID, options);
    openPluginUI (plugin.id);
}

void ProjectState::setInstrument (const juce::String& trackID, const std::optional<TrackPluginDescriptor>& instrument, bool openWindow)
{
    auto* t = track (trackID);
    if (! canChangeInstrument() || t == nullptr || t->kind != "instrument")
        return;
    std::optional<TrackPluginDescriptor> plugin;
    if (instrument.has_value())
        plugin = PluginCatalog::newInstance (*instrument);
    const auto oldName = t->instrument.has_value() ? std::optional<juce::String> (trackName (*t->instrument)) : std::nullopt;
    if (plugin.has_value() && ((oldName.has_value() && t->name == *oldName) || t->name.startsWith ("Instrument ")))
        t->name = trackName (*plugin);
    t->instrument = plugin;

    // The new instrument has outputs of its own.
    auto list = rows();
    std::set<juce::String> removed;
    for (const auto& other : doc.tracks)
        if (other.parentTrackID == trackID)
            removed.insert (other.id);
    if (! removed.empty())
    {
        list.erase (std::remove_if (list.begin(), list.end(), [&] (const Row& r) { return ! r.isFolder && removed.count (r.id) > 0; }),
                    list.end());
        doc.tracks.erase (std::remove_if (doc.tracks.begin(), doc.tracks.end(),
                                          [&] (const TrackDocument& other) { return removed.count (other.id) > 0; }),
                          doc.tracks.end());
        for (const auto& id : removed)
            clipSelection.erase (id);
        applyRows (list);
        if (doc.selectedTrackId.has_value() && removed.count (*doc.selectedTrackId) > 0)
            doc.selectedTrackId = trackID;
    }
    syncEngine();
    sendChangeMessage();
    if (plugin.has_value() && openWindow)
        openPluginUI (plugin->id);
}

void ProjectState::openInstrumentUI (const juce::String& trackID)
{
    if (auto* t = track (trackID); t != nullptr && t->instrument.has_value())
        openPluginUI (t->instrument->id);
}

//==============================================================================
// MIDI file import

void ProjectState::chooseMIDIFileToImport()
{
    if (! canChangeInstrument())
        return;
    chooser = std::make_unique<juce::FileChooser> (tr ("Import MIDI File"), panelStartDirectory(), "*.mid;*.midi;*.smf");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [weak = juce::WeakReference<ProjectState> (this)] (const juce::FileChooser& fc)
                          {
                              auto* self = weak.get();
                              const auto file = fc.getResult();
                              if (self == nullptr || file == juce::File())
                                  return;
                              self->importMIDIFile (file, self->doc.selectedTrackId.value_or (juce::String()));
                          });
}

void ProjectState::importMIDIFile (const juce::File& file, const juce::String& trackID)
{
    if (! canChangeInstrument())
        return;
    juce::MemoryBlock data;
    juce::String error;
    std::optional<StandardMIDIFile> read;
    if (! file.loadFileAsData (data))
        error = file.getFullPathName();
    else
        read = StandardMIDIFile::read (data, error);
    if (! read.has_value())
    {
        presentError (trFormat ("Could not read the MIDI file.\n\n%@", { tr (error) }));
        return;
    }
    auto smf = std::make_shared<StandardMIDIFile> (std::move (*read));
    smf->tracks.erase (std::remove_if (smf->tracks.begin(), smf->tracks.end(), [] (const auto& t) { return t.isEmpty(); }),
                       smf->tracks.end());
    if (smf->tracks.empty())
    {
        presentError (tr ("The MIDI file has no notes."));
        return;
    }

    const auto weak = juce::WeakReference<ProjectState> (this);
    const auto fileName = file.getFileNameWithoutExtension();
    // Places the clips once the tempo and meter questions are answered.
    auto place = [weak, smf, fileName, trackID]
    {
        auto* self = weak.get();
        if (self == nullptr || ! self->canChangeInstrument())
            return;
        auto& doc = self->doc;
        const auto bar = std::max<juce::int64> (1, MIDITiming::ticksPerBar (doc.meter));
        juce::String target;
        if (auto* t = self->track (trackID); t != nullptr && t->kind == "instrument")
            target = trackID;
        juce::String firstTrack;
        for (const auto& fileTrack : smf->tracks)
        {
            const auto first = fileTrack.firstTick();
            const auto last = fileTrack.lastTick();
            if (! first.has_value() || ! last.has_value())
                continue;
            const auto clipStart = *first / bar * bar;
            const auto clipEnd = std::max (clipStart + bar, (*last + bar - 1) / bar * bar);
            MIDIClipDocument clip;
            clip.id = ClipEdit::newID();
            clip.startTick = clipStart;
            clip.lengthTicks = clipEnd - clipStart;
            for (auto note : fileTrack.notes)
            {
                note.startTick -= clipStart;
                clip.notes.push_back (note);
            }
            for (auto event : fileTrack.events)
            {
                event.tick -= clipStart;
                clip.events.push_back (event);
            }
            juce::String id;
            if (target.isNotEmpty())
            {
                id = target;
                target = {};
            }
            else
            {
                NewTrack options;
                options.instrumentTrack = true;
                options.name = fileTrack.name.value_or (fileName);
                const auto [index, folderID] = self->newTrackPlace();
                id = self->insertNewTrack (index, folderID, options);
            }
            self->track (id)->midiClips.push_back (clip);
            if (firstTrack.isEmpty())
                firstTrack = id;
        }
        if (firstTrack.isNotEmpty())
            doc.selectedTrackId = firstTrack;
        self->syncEngine();
        self->sendChangeMessage();
    };

    // A meter MyDAW cannot select stays out, without asking.
    auto askMeter = [weak, smf, place]
    {
        auto* self = weak.get();
        if (self == nullptr)
            return;
        const auto& current = self->doc.meter;
        if (! smf->meter.has_value() || ! smf->meter->isSelectable()
            || (smf->meter->beatsPerBar == current.beatsPerBar && smf->meter->beatUnit == current.beatUnit))
        {
            place();
            return;
        }
        const auto meter = *smf->meter;
        ask (tr ("Use the MIDI file's time signature?"),
             trFormat ("The file is in %@; the project is in %@.", { meterText (meter), meterText (current) }),
             tr ("Use File Time Signature"), tr ("Keep Project Time Signature"),
             [weak, meter, place] (bool adopt)
             {
                 if (auto* s = weak.get(); s != nullptr && adopt)
                     s->setMeter (meter);
                 place();
             });
    };

    if (smf->tempo.has_value())
    {
        const double rounded = std::round (*smf->tempo * 100.0) / 100.0;
        if (std::abs (rounded - doc.bpm) > 0.005)
        {
            ask (tr ("Use the MIDI file's tempo?"),
                 trFormat ("The file is at %@ BPM; the project is at %@ BPM.", { tempoText (rounded), tempoText (doc.bpm) }),
                 tr ("Use File Tempo"), tr ("Keep Project Tempo"),
                 [weak, rounded, askMeter] (bool adopt)
                 {
                     if (auto* s = weak.get(); s != nullptr && adopt)
                         s->setBPM (rounded);
                     askMeter();
                 });
            return;
        }
    }
    askMeter();
}

//==============================================================================
// MIDI recording

MIDIRecordMode ProjectState::midiRecordMode() const
{
    return AppSettings::get().properties().getValue (AppSettings::midiRecordModeKey) == "replace"
        ? MIDIRecordMode::replace : MIDIRecordMode::overdub;
}

void ProjectState::setMIDIRecordMode (MIDIRecordMode mode)
{
    AppSettings::get().properties().setValue (AppSettings::midiRecordModeKey,
                                              mode == MIDIRecordMode::replace ? "replace" : "overdub");
    sendChangeMessage();
}

void ProjectState::beginMIDIRecording (const std::vector<juce::String>& trackIDs)
{
    if (trackIDs.empty())
        return;
    // One undo step for the whole recording (audio takes join it).
    if (! recordingUndoStepTaken)
    {
        recordClipEdit();
        recordingUndoStepTaken = true;
    }
    const auto bar = std::max<juce::int64> (1, MIDITiming::ticksPerBar (doc.meter));
    const double start = audioEngine->midiRecordingRange().first;
    const auto startTick = MIDITiming::ticks (std::max (0.0, start), doc.bpm) / bar * bar;
    midiTakes.clear();
    for (const auto& id : trackIDs)
    {
        auto* t = track (id);
        if (t == nullptr)
            continue;
        MIDIClipDocument clip;
        clip.id = ClipEdit::newID();
        clip.startTick = startTick;
        clip.lengthTicks = bar;
        t->midiClips.push_back (clip);
        midiTakes.emplace_back (id, clip.id, bar);
    }
    midiTakeTimer = std::make_unique<CallbackTimer> ([this] { drainMIDIRecording(); });
    midiTakeTimer->startTimerHz (30);
    sendChangeMessage();
}

void ProjectState::drainMIDIRecording()
{
    if (midiTakes.empty())
        return;
    const auto captured = audioEngine->drainCapturedMIDI();
    const auto [from, to] = audioEngine->midiRecordingRange();
    const double now = audioEngine->currentTime();
    for (auto& take : midiTakes)
    {
        auto* clip = midiClip (take.trackID, take.clipID);
        if (clip == nullptr)
            continue;
        for (const auto& item : captured)
            take.receive (*clip, item.message, item.seconds, from, to, doc.bpm);
        if (audioEngine->isPlaying())
            take.grow (*clip, now, doc.bpm);
    }
    sendChangeMessage();
}

void ProjectState::finishMIDIRecording (double stopTime)
{
    if (midiTakes.empty())
        return;
    drainMIDIRecording();
    midiTakeTimer.reset();
    const auto [from, to] = audioEngine->midiRecordingRange();
    const double recordedEnd = std::min (stopTime, to);
    const auto bar = std::max<juce::int64> (1, MIDITiming::ticksPerBar (doc.meter));
    const auto mode = midiRecordMode();
    for (auto& take : midiTakes)
    {
        auto* t = track (take.trackID);
        auto* clip = midiClip (take.trackID, take.clipID);
        if (t == nullptr || clip == nullptr)
            continue;
        take.closeHeldNotes (*clip, recordedEnd, doc.bpm);
        MIDIRecordingTake::finish (*t, take.clipID, bar, mode, from, recordedEnd, doc.bpm);
    }
    midiTakes.clear();
    clipsChanged();
}

//==============================================================================
// MIDI clips

MIDIClipDocument* ProjectState::midiClip (const juce::String& trackID, const juce::String& clipID)
{
    if (auto* t = track (trackID))
        for (auto& c : t->midiClips)
            if (c.id == clipID)
                return &c;
    return nullptr;
}

juce::int64 ProjectState::snappedTick (double seconds) const
{
    return MIDITiming::ticks (snappedTimelineTime (seconds), doc.bpm);
}

double ProjectState::secondsOfTick (juce::int64 tick) const
{
    return MIDITiming::seconds (tick, doc.bpm);
}

std::vector<std::pair<juce::String, juce::String>> ProjectState::selectedMIDIClips() const
{
    std::vector<std::pair<juce::String, juce::String>> result;
    for (const auto& t : doc.tracks)
        for (const auto& c : t.midiClips)
            if (isClipSelected (t.id, c.id))
                result.push_back ({ t.id, c.id });
    return result;
}

std::vector<std::pair<juce::String, juce::String>> ProjectState::midiMenuTargets (const juce::String& trackID, const juce::String& clipID)
{
    if (midiClip (trackID, clipID) == nullptr)
        return {};
    if (! isClipSelected (trackID, clipID))
    {
        clipSelection.clear();
        clipSelection[trackID] = { clipID };
        timeRange.reset();
        doc.selectedTrackId = trackID;
    }
    return selectedMIDIClips();
}

void ProjectState::beginMIDIClipDrag (bool copy)
{
    beginClipEdit();
    midiDragStarts.clear();
    dragCopyIDs.clear();
    const auto selected = selectedMIDIClips();
    for (const auto& [trackID, clipID] : selected)
        midiDragStarts.emplace (clipID, midiClip (trackID, clipID)->startTick);
    if (! copy)
        return;
    // A copy stays where each clip was, just below it.
    for (const auto& [trackID, clipID] : selected)
    {
        auto& clips = track (trackID)->midiClips;
        const auto index = indexOf (clips, clipID);
        auto stay = duplicateClip (clips[index], clips[index].startTick);
        dragCopyIDs.insert (stay.id);
        clips.insert (clips.begin() + (std::ptrdiff_t) index, stay);
    }
}

void ProjectState::updateMIDIClipDrag (juce::int64 deltaTicks)
{
    juce::int64 earliest = 0;
    if (! midiDragStarts.empty())
    {
        earliest = std::numeric_limits<juce::int64>::max();
        for (const auto& [id, start] : midiDragStarts)
            earliest = std::min (earliest, start);
    }
    const auto delta = std::max (-earliest, deltaTicks);
    for (const auto& [trackID, clipID] : selectedMIDIClips())
        if (auto it = midiDragStarts.find (clipID); it != midiDragStarts.end())
            midiClip (trackID, clipID)->startTick = MIDITiming::clamped (it->second + delta);
    sendChangeMessage();
}

void ProjectState::endMIDIClipDrag (int trackDelta)
{
    bool isMoved = false;
    for (const auto& [trackID, clipID] : selectedMIDIClips())
        if (auto it = midiDragStarts.find (clipID); it != midiDragStarts.end() && it->second != midiClip (trackID, clipID)->startTick)
            isMoved = true;
    if (trackDelta != 0)
    {
        std::vector<juce::String> lanes;
        for (const auto& id : visibleTrackIDs())
            if (track (id)->kind == "instrument")
                lanes.push_back (id);
        struct Move { juce::String clipID, from, to; };
        std::vector<Move> moves;
        bool possible = true;
        for (const auto& [trackID, clipID] : selectedMIDIClips())
        {
            auto it = std::find (lanes.begin(), lanes.end(), trackID);
            const int destination = it == lanes.end() ? -1 : (int) (it - lanes.begin()) + trackDelta;
            if (it == lanes.end() || destination < 0 || destination >= (int) lanes.size())
            {
                possible = false;
                break;
            }
            moves.push_back ({ clipID, trackID, lanes[(size_t) destination] });
        }
        if (possible)
        {
            isMoved = isMoved || ! moves.empty();
            std::vector<std::pair<juce::String, MIDIClipDocument>> removed;
            for (const auto& m : moves)
            {
                auto& clips = track (m.from)->midiClips;
                const auto index = indexOf (clips, m.clipID);
                if (index == clips.size())
                    continue;
                removed.push_back ({ m.to, clips[index] });
                clips.erase (clips.begin() + (std::ptrdiff_t) index);
                clipSelection[m.from].erase (m.clipID);
            }
            for (auto& [to, c] : removed)
            {
                track (to)->midiClips.push_back (c);
                clipSelection[to].insert (c.id);
            }
            if (! moves.empty())
                doc.selectedTrackId = moves.front().to;
        }
    }
    // As for audio clips: no copy exactly under its original.
    if (! isMoved && ! dragCopyIDs.empty())
        for (auto& t : doc.tracks)
            t.midiClips.erase (std::remove_if (t.midiClips.begin(), t.midiClips.end(),
                                               [this] (const MIDIClipDocument& c) { return dragCopyIDs.count (c.id) > 0; }),
                               t.midiClips.end());
    midiDragStarts.clear();
    dragCopyIDs.clear();
    endClipEdit();
}

void ProjectState::trimMIDIClipStart (const juce::String& trackID, const juce::String& clipID, juce::int64 tick)
{
    auto* c = midiClip (trackID, clipID);
    if (c == nullptr)
        return;
    const auto start = std::min (std::max<juce::int64> (0, tick), endTick (*c) - minimumMIDIClipTicks);
    const auto delta = start - c->startTick;
    if (delta == 0)
        return;
    c->contentOffsetTicks += delta;
    c->lengthTicks -= delta;
    c->startTick = start;
    sendChangeMessage();
}

void ProjectState::trimMIDIClipEnd (const juce::String& trackID, const juce::String& clipID, juce::int64 tick)
{
    auto* c = midiClip (trackID, clipID);
    if (c == nullptr)
        return;
    c->lengthTicks = std::max (minimumMIDIClipTicks, tick - c->startTick);
    sendChangeMessage();
}

void ProjectState::toggleMuteMIDIClips (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked())
        return;
    const auto targets = midiMenuTargets (trackID, clipID);
    if (targets.empty())
        return;
    // All muted: unmute all; otherwise mute all.
    const bool mute = std::any_of (targets.begin(), targets.end(),
                                   [this] (const auto& t) { return ! midiClip (t.first, t.second)->isMuted; });
    beginClipEdit();
    for (const auto& [t, c] : targets)
        midiClip (t, c)->isMuted = mute;
    endClipEdit();
}

void ProjectState::createMIDIClip (const juce::String& trackID, double time)
{
    createMIDIClipAtTick (trackID, MIDITiming::ticks (std::max (0.0, time), doc.bpm));
}

void ProjectState::openOrCreateMIDIClip (const juce::String& trackID, juce::int64 tick)
{
    auto* t = track (trackID);
    if (isEditLocked() || t == nullptr)
        return;
    // The topmost clip there (later clips lie on top).
    for (auto it = t->midiClips.rbegin(); it != t->midiClips.rend(); ++it)
        if (tick >= it->startTick && tick < endTick (*it))
        {
            selectClip (trackID, it->id);
            openPianoRoll (trackID, it->id);
            return;
        }
    createMIDIClipAtTick (trackID, tick);
}

void ProjectState::createMIDIClipAtTick (const juce::String& trackID, juce::int64 tick)
{
    auto* t = track (trackID);
    if (isEditLocked() || t == nullptr || t->kind != "instrument")
        return;
    const auto bar = std::max<juce::int64> (1, MIDITiming::ticksPerBar (doc.meter));
    MIDIClipDocument clip;
    clip.id = ClipEdit::newID();
    clip.startTick = std::max<juce::int64> (0, tick) / bar * bar;
    clip.lengthTicks = bar;
    beginClipEdit();
    t->midiClips.push_back (clip);
    endClipEdit();
    selectClip (trackID, clip.id);
    openPianoRoll (trackID, clip.id);
}

void ProjectState::duplicateMIDIClips (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked())
        return;
    const auto targets = midiMenuTargets (trackID, clipID);
    if (targets.empty())
        return;
    auto blockStart = std::numeric_limits<juce::int64>::max();
    for (const auto& [t, c] : targets)
        blockStart = std::min (blockStart, midiClip (t, c)->startTick);
    const auto offset = MIDITiming::ticks (currentTime(), doc.bpm) - blockStart;
    beginClipEdit();
    clipSelection.clear();
    timeRange.reset();
    for (const auto& [t, c] : targets)
    {
        auto copy = duplicateClip (*midiClip (t, c), midiClip (t, c)->startTick + offset);
        track (t)->midiClips.push_back (copy);
        clipSelection[t].insert (copy.id);
    }
    endClipEdit();
}

void ProjectState::splitMIDIClips (const juce::String& trackID, const juce::String& clipID)
{
    const auto targets = midiMenuTargets (trackID, clipID);
    splitMIDIClipsAt (targets, MIDITiming::ticks (currentTime(), doc.bpm));
}

void ProjectState::splitMIDIClipsAt (const std::vector<std::pair<juce::String, juce::String>>& targets, juce::int64 tick)
{
    if (! canChangeInstrument())
        return;
    std::vector<std::pair<juce::String, juce::String>> splittable;
    for (const auto& target : targets)
        if (const auto* c = midiClip (target.first, target.second);
            c != nullptr && tick - c->startTick >= minimumMIDIClipTicks && endTick (*c) - tick >= minimumMIDIClipTicks)
            splittable.push_back (target);
    if (splittable.empty())
        return;
    beginClipEdit();
    for (const auto& [trackID, clipID] : splittable)
    {
        auto& clips = track (trackID)->midiClips;
        const auto index = indexOf (clips, clipID);
        auto& c = clips[index];
        auto right = duplicateClip (c, tick);
        right.contentOffsetTicks = c.contentOffsetTicks + (tick - c.startTick);
        right.lengthTicks = endTick (c) - tick;
        c.lengthTicks = tick - c.startTick;
        // The right part is selected in place of the track's selected MIDI clips.
        auto& selection = clipSelection[trackID];
        for (const auto& other : clips)
            selection.erase (other.id);
        selection.insert (right.id);
        clips.insert (clips.begin() + (std::ptrdiff_t) index + 1, right);
    }
    endClipEdit();
}

void ProjectState::deleteMIDIClips (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked())
        return;
    if (midiMenuTargets (trackID, clipID).empty())
        return;
    beginClipEdit();
    removeSelectedMIDIClips();
    endClipEdit();
}

bool ProjectState::canBringMIDIClipsToTop (const juce::String& clipID) const
{
    // Asked for a menu, whose clip is already selected.
    for (const auto& t : doc.tracks)
    {
        auto targets = selectedClipIDs (t.id);
        targets.insert (clipID);
        if (auto clips = t.midiClips; ClipLayering::raiseClips (clips, targets, clipID))
            return true;
    }
    return false;
}

void ProjectState::bringMIDIClipsToTop (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked() || midiMenuTargets (trackID, clipID).empty() || ! canBringMIDIClipsToTop (clipID))
        return;
    beginClipEdit();
    for (auto& t : doc.tracks)
        ClipLayering::raiseClips (t.midiClips, selectedClipIDs (t.id), clipID);
    endClipEdit();
}

void ProjectState::bringHiddenMIDIClipToTop (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked() || midiClip (trackID, clipID) == nullptr)
        return;
    selectClip (trackID, clipID);
    bringMIDIClipsToTop (trackID, clipID);
}

void ProjectState::removeSelectedMIDIClips()
{
    for (auto& t : doc.tracks)
    {
        auto& selection = clipSelection[t.id];
        t.midiClips.erase (std::remove_if (t.midiClips.begin(), t.midiClips.end(),
                                           [&] (const MIDIClipDocument& c) { return selection.count (c.id) > 0; }),
                           t.midiClips.end());
    }
}

bool ProjectState::canMergeMIDIClips() const
{
    for (const auto& t : doc.tracks)
    {
        int count = 0;
        for (const auto& c : t.midiClips)
            if (isClipSelected (t.id, c.id))
                ++count;
        if (count >= 2)
            return true;
    }
    return false;
}

void ProjectState::mergeSelectedMIDIClips()
{
    if (isEditLocked() || ! canMergeMIDIClips())
        return;
    beginClipEdit();
    for (auto& t : doc.tracks)
    {
        std::vector<MIDIClipDocument> clips;
        for (const auto& c : t.midiClips)
            if (isClipSelected (t.id, c.id))
                clips.push_back (c);
        if (clips.size() < 2)
            continue;
        auto start = std::numeric_limits<juce::int64>::max();
        auto end = std::numeric_limits<juce::int64>::min();
        for (const auto& c : clips)
        {
            start = std::min (start, c.startTick);
            end = std::max (end, endTick (c));
        }
        // What the clips play: trimmed-off notes are left out, notes cut at a
        // clip's end keep that length, a muted clip's notes become muted notes.
        MIDIClipDocument merged;
        merged.id = ClipEdit::newID();
        merged.startTick = start;
        merged.lengthTicks = end - start;
        for (const auto& c : clips)
        {
            const auto visibleEnd = c.contentOffsetTicks + c.lengthTicks;
            for (const auto& note : c.notes)
            {
                if (note.startTick < c.contentOffsetTicks || note.startTick >= visibleEnd)
                    continue;
                const auto on = timelineTick (c, note.startTick);
                const auto off = std::min (timelineTick (c, note.startTick + note.lengthTicks), endTick (c));
                auto n = note;
                n.startTick = on - start;
                n.lengthTicks = std::max<juce::int64> (1, off - on);
                n.isMuted = note.isMuted || c.isMuted;
                merged.notes.push_back (n);
            }
            // A muted clip's controller moves are not heard; they are dropped.
            if (! c.isMuted)
                for (const auto& event : c.events)
                    if (event.tick >= c.contentOffsetTicks && event.tick < visibleEnd)
                    {
                        auto e = event;
                        e.tick = timelineTick (c, event.tick) - start;
                        merged.events.push_back (e);
                    }
        }
        std::stable_sort (merged.notes.begin(), merged.notes.end(), [] (const MIDINote& a, const MIDINote& b)
        {
            return a.startTick != b.startTick ? a.startTick < b.startTick : a.pitch < b.pitch;
        });
        std::stable_sort (merged.events.begin(), merged.events.end(),
                          [] (const MIDIChannelEvent& a, const MIDIChannelEvent& b) { return a.tick < b.tick; });
        // The merged clip takes the place of the topmost of the clips.
        const auto top = indexOf (t.midiClips, clips.back().id);
        t.midiClips.insert (t.midiClips.begin() + (std::ptrdiff_t) top + 1, merged);
        auto& selection = clipSelection[t.id];
        std::set<juce::String> gone;
        for (const auto& c : clips)
            gone.insert (c.id);
        t.midiClips.erase (std::remove_if (t.midiClips.begin(), t.midiClips.end(),
                                           [&] (const MIDIClipDocument& c) { return gone.count (c.id) > 0; }),
                           t.midiClips.end());
        for (const auto& c : t.midiClips)
            selection.erase (c.id);
        for (const auto& id : gone)
            selection.erase (id);
        selection.insert (merged.id);
    }
    endClipEdit();
}

//==============================================================================
// Clipboard

void ProjectState::copySelectedMIDIClips()
{
    const auto lanes = visibleTrackIDs();
    struct Copied { int index; MIDIClipDocument clip; };
    std::vector<Copied> copied;
    for (const auto& [trackID, clipID] : selectedMIDIClips())
        if (auto it = std::find (lanes.begin(), lanes.end(), trackID); it != lanes.end())
            copied.push_back ({ (int) (it - lanes.begin()), *midiClip (trackID, clipID) });
    juce::int64 origin = 0;
    int topIndex = 0;
    if (! copied.empty())
    {
        origin = std::numeric_limits<juce::int64>::max();
        topIndex = std::numeric_limits<int>::max();
        for (const auto& c : copied)
        {
            origin = std::min (origin, c.clip.startTick);
            topIndex = std::min (topIndex, c.index);
        }
    }
    midiClipboard.clear();
    for (const auto& c : copied)
        midiClipboard.push_back ({ c.clip, c.clip.startTick - origin, c.index - topIndex });
}

void ProjectState::pasteMIDIClipboard (const std::vector<juce::String>& lanes, int baseIndex)
{
    if (lanes.empty())
        return;
    const auto pasteTick = MIDITiming::ticks (currentTime(), doc.bpm);
    for (const auto& item : midiClipboard)
    {
        const auto& trackID = lanes[(size_t) std::min ((int) lanes.size() - 1, baseIndex + item.trackOffset)];
        auto* t = track (trackID);
        // MIDI clips land only on instrument tracks.
        if (t == nullptr || t->kind != "instrument")
            continue;
        auto clip = duplicateClip (item.clip, pasteTick + item.tickOffset);
        t->midiClips.push_back (clip);
        clipSelection[trackID].insert (clip.id);
    }
}
// Piano roll ----------------------------------------------------------------------------

void ProjectState::setBottomPanel (BottomPanel newPanel)
{
    if (panel == newPanel)
        return;
    panel = newPanel;
    sendChangeMessage();
}

void ProjectState::openPianoRoll (const juce::String& trackID, const juce::String& clipID)
{
    pianoRollController->open (trackID, clipID);
    panel = BottomPanel::pianoRoll;
    if (onBottomPanelOpenRequest)
        onBottomPanelOpenRequest();
    sendChangeMessage();
}
} // namespace mydaw
