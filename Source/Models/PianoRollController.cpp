// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "PianoRollController.h"
#include "MIDIPlaybackPlan.h"
#include "MIDITiming.h"
#include "ProjectState.h"
#include "../Audio/AudioEngine.h"

#include <algorithm>

namespace mydaw
{
PianoRollController::PianoRollController (ProjectState& state) : projectState (state) {}

PianoRollController::~PianoRollController()
{
    for (const int pitch : std::set<int> (heldAuditions))
        stopAudition (pitch);
}

TrackDocument* PianoRollController::track() const
{
    return currentTrackID.isEmpty() ? nullptr : projectState.track (currentTrackID);
}

MIDIClipDocument* PianoRollController::clip() const
{
    return currentClipID.isEmpty() ? nullptr : projectState.midiClip (currentTrackID, currentClipID);
}

std::vector<const MIDIClipDocument*> PianoRollController::otherClips() const
{
    std::vector<const MIDIClipDocument*> result;
    if (auto* t = track())
        for (const auto& c : t->midiClips)
            if (c.id != currentClipID)
                result.push_back (&c);
    return result;
}

std::set<int> PianoRollController::shownPitches() const
{
    std::set<int> pitches;
    if (auto* c = clip())
        for (const auto& n : c->notes)
            pitches.insert (n.pitch);
    for (const auto* other : otherClips())
        for (const auto& n : other->notes)
            if (NoteEditing::isAudible (*other, n))
                pitches.insert (n.pitch);
    return pitches;
}

void PianoRollController::open (const juce::String& trackID, const juce::String& clipID)
{
    if (currentClipID != clipID)
        selection.clear();
    currentTrackID = trackID;
    currentClipID = clipID;
    ++scrollRequests;
    changed();
}

void PianoRollController::zoom (double factor)
{
    followsArranger = false;
    pixelsPerTick = juce::jlimit (minimumZoom, maximumZoom, pixelsPerTick * factor);
    changed();
}

void PianoRollController::zoomRows (double factor)
{
    rowHeight = juce::jlimit (minimumRowHeight, maximumRowHeight, rowHeight * factor);
    changed();
}

// Quantize --------------------------------------------------------------------------

void PianoRollController::toggleQuantizeStart()
{
    startQuantize = ! startQuantize;
    if (startQuantize)
        keepLengthQuantize = false;
    changed();
}

void PianoRollController::toggleQuantizeEnd()
{
    endQuantize = ! endQuantize;
    if (endQuantize)
        keepLengthQuantize = false;
    changed();
}

void PianoRollController::toggleQuantizeKeepsLength()
{
    keepLengthQuantize = ! keepLengthQuantize;
    if (keepLengthQuantize)
    {
        startQuantize = false;
        endQuantize = false;
    }
    changed();
}

bool PianoRollController::canQuantize() const
{
    return hasSelection() && (startQuantize || endQuantize || keepLengthQuantize);
}

void PianoRollController::quantize()
{
    auto* c = clip();
    if (c == nullptr || ! canQuantize())
        return;
    std::vector<size_t> targets;
    for (const int i : selection)
        targets.push_back ((size_t) i);
    beginEdit();
    NoteEditing::quantize (*c, targets, gridTicks(), startQuantize, endQuantize, keepLengthQuantize);
    endEdit();
}

// Grid ------------------------------------------------------------------------------

bool PianoRollController::snapsToGrid() const { return projectState.snapToGrid(); }

juce::int64 PianoRollController::snapped (juce::int64 tick) const
{
    return snapsToGrid() ? NoteEditing::nearestStep (tick, gridTicks()) : std::max<juce::int64> (0, tick);
}

juce::int64 PianoRollController::snappedDown (juce::int64 tick) const
{
    return snapsToGrid() ? NoteEditing::stepAtOrBefore (tick, gridTicks()) : std::max<juce::int64> (0, tick);
}

juce::int64 PianoRollController::ticksPerBar() const
{
    return std::max<juce::int64> (1, MIDITiming::ticksPerBar (projectState.document().meter));
}

// Selection ---------------------------------------------------------------------------

bool PianoRollController::hasSelection() const
{
    return clip() != nullptr && ! selection.empty();
}

std::vector<int> PianoRollController::validSelection() const
{
    std::vector<int> result;
    if (auto* c = clip())
        for (const int i : selection)
            if (i >= 0 && i < (int) c->notes.size())
                result.push_back (i);
    return result;
}

void PianoRollController::validateSelection()
{
    auto* c = clip();
    const int count = c != nullptr ? (int) c->notes.size() : 0;
    std::set<int> valid;
    for (const int i : selection)
        if (i < count)
            valid.insert (i);
    if (valid != selection)
    {
        selection = std::move (valid);
        changed();
    }
}

void PianoRollController::selectAll()
{
    auto* c = clip();
    if (c == nullptr)
        return;
    selection.clear();
    for (int i = 0; i < (int) c->notes.size(); ++i)
        if (NoteEditing::isAudible (*c, c->notes[(size_t) i]))
            selection.insert (i);
    changed();
}

// Edits ---------------------------------------------------------------------------------

void PianoRollController::beginEdit()
{
    projectState.beginClipEdit();
    if (auto* c = clip(); c != nullptr && ! editStart.has_value())
        editStart = EditStart { c->notes, c->events, c->startTick, c->lengthTicks, c->contentOffsetTicks };
}

void PianoRollController::endEdit()
{
    const auto before = std::move (editStart);
    editStart.reset();
    bool changedClip = false;
    if (auto* c = clip())
    {
        // Only notes this edit added or changed widen the clip: notes a trim hides stay hidden.
        NoteEditing::fitClip (*c, NoteEditing::changedNotes (before.has_value() ? before->notes : std::vector<MIDINote> {}, c->notes),
                              ticksPerBar());
        if (before.has_value())
        {
            const bool sameNotes = before->notes.size() == c->notes.size()
                && std::equal (before->notes.begin(), before->notes.end(), c->notes.begin(), NoteEditing::sameNote);
            const bool sameEvents = before->events.size() == c->events.size()
                && std::equal (before->events.begin(), before->events.end(), c->events.begin(),
                               [] (const MIDIChannelEvent& a, const MIDIChannelEvent& b)
                               { return a.tick == b.tick && a.status == b.status && a.data1 == b.data1 && a.data2 == b.data2; });
            changedClip = ! sameNotes || ! sameEvents || before->start != c->startTick
                       || before->length != c->lengthTicks || before->offset != c->contentOffsetTicks;
        }
    }
    // A click that changed nothing does not reach the engine (it would cut the notes sounding).
    projectState.endClipEdit (changedClip);
    validateSelection();
    changed();
}

void PianoRollController::editing()
{
    projectState.sendChangeMessage();
    changed();
}

std::optional<int> PianoRollController::addNote (juce::int64 timelineTick, int pitch, juce::int64 lengthTicks, std::optional<int> velocity)
{
    auto* c = clip();
    if (c == nullptr)
        return std::nullopt;
    MIDINote note;
    note.startTick = std::max<juce::int64> (0, timelineTick - c->startTick + c->contentOffsetTicks);
    note.lengthTicks = std::max<juce::int64> (1, lengthTicks);
    note.pitch = juce::jlimit (0, 127, pitch);
    note.velocity = juce::jlimit (1, 127, velocity.value_or (defaultVelocity));
    c->notes.push_back (note);
    return (int) c->notes.size() - 1;
}

void PianoRollController::deleteNotes (const std::set<int>& indices)
{
    auto* c = clip();
    if (c == nullptr || indices.empty())
        return;
    std::vector<MIDINote> remaining;
    std::map<int, int> newIndex;
    for (int i = 0; i < (int) c->notes.size(); ++i)
        if (indices.count (i) == 0)
        {
            newIndex[i] = (int) remaining.size();
            remaining.push_back (c->notes[(size_t) i]);
        }
    c->notes = std::move (remaining);
    std::set<int> kept;
    for (const int i : selection)
        if (auto it = newIndex.find (i); it != newIndex.end())
            kept.insert (it->second);
    selection = std::move (kept);
}

void PianoRollController::deleteSelection()
{
    if (selection.empty())
        return;
    beginEdit();
    deleteNotes (selection);
    selection.clear();
    endEdit();
}

void PianoRollController::transposeSelection (int semitones)
{
    auto* c = clip();
    const auto targets = validSelection();
    if (c == nullptr || targets.empty())
        return;
    int low = 127, high = 0;
    for (const int i : targets)
    {
        low = std::min (low, c->notes[(size_t) i].pitch);
        high = std::max (high, c->notes[(size_t) i].pitch);
    }
    const int shift = std::max (-low, std::min (127 - high, semitones));
    if (shift == 0)
        return;
    beginEdit();
    int top = targets.front();
    for (const int i : targets)
    {
        c->notes[(size_t) i].pitch += shift;
        if (c->notes[(size_t) i].pitch > c->notes[(size_t) top].pitch)
            top = i;
    }
    const auto topNote = c->notes[(size_t) top];
    endEdit();
    audition (topNote.pitch, topNote.velocity);
}

void PianoRollController::setSelectionMuted (bool muted)
{
    auto* c = clip();
    if (c == nullptr || selection.empty())
        return;
    beginEdit();
    for (const int i : validSelection())
        c->notes[(size_t) i].isMuted = muted;
    endEdit();
}

bool PianoRollController::selectionHasMutedNotes() const
{
    auto* c = clip();
    if (c != nullptr)
        for (const int i : validSelection())
            if (c->notes[(size_t) i].isMuted)
                return true;
    return false;
}

bool PianoRollController::selectionHasUnmutedNotes() const
{
    auto* c = clip();
    if (c != nullptr)
        for (const int i : validSelection())
            if (! c->notes[(size_t) i].isMuted)
                return true;
    return false;
}

// Drums --------------------------------------------------------------------------------

const std::vector<DrumMap::Drum>* PianoRollController::drumKit() const
{
    auto* t = track();
    if (t == nullptr || ! t->instrument.has_value())
        return nullptr;
    auto* map = DrumMap::find (DrumMap::all(), *t->instrument);
    return map != nullptr ? &map->drums : nullptr;
}

std::unique_ptr<DrumRollLayout> PianoRollController::makeDrumLayout (const juce::String& otherName) const
{
    auto* kit = drumKit();
    if (kit == nullptr)
        return nullptr;
    const auto pitches = shownPitches();
    static const char* const names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return std::make_unique<DrumRollLayout> (*kit, foldedDrums, DrumRollLayout::otherPitchesOf (pitches, *kit), otherName,
                                             [] (int p) { return juce::String (names[p % 12]) + juce::String (p / 12 - 2); });
}

void PianoRollController::toggleDrumFolded (const juce::String& id)
{
    if (foldedDrums.erase (id) == 0)
        foldedDrums.insert (id);
    changed();
}

std::optional<int> PianoRollController::moveSelectionToVariation (int step, bool crossesDrums, const juce::String& otherName)
{
    auto* c = clip();
    auto layout = makeDrumLayout (otherName);
    if (c == nullptr || selection.empty() || layout == nullptr)
        return std::nullopt;
    auto notes = c->notes;
    std::optional<std::pair<int, int>> first;
    for (const int i : validSelection())
    {
        auto pitch = layout->variation (notes[(size_t) i].pitch, step, crossesDrums);
        if (! pitch.has_value())
            continue;
        notes[(size_t) i].pitch = *pitch;
        if (! first.has_value())
            first = std::make_pair (*pitch, notes[(size_t) i].velocity);
    }
    if (! first.has_value())
        return std::nullopt;
    beginEdit();
    clip()->notes = std::move (notes);
    endEdit();
    audition (first->first, first->second);
    return first->first;
}

// Inspector -------------------------------------------------------------------------------

void PianoRollController::adjustSelection (const std::function<void (std::vector<MIDINote>&, const std::vector<int>&)>& change)
{
    auto* c = clip();
    if (c == nullptr || selection.empty())
        return;
    beginEdit();
    change (c->notes, validSelection());
    endEdit();
}

namespace
{
int clampedVelocity (double value) { return juce::jlimit (1, 127, juce::roundToInt (value)); }
} // namespace

void PianoRollController::applyFixedLength()
{
    const auto length = NoteEditing::gridTicks (fixedLengthDivision, fixedLengthIsTriplet);
    adjustSelection ([length] (auto& notes, const auto& targets)
    {
        for (const int i : targets)
            notes[(size_t) i].lengthTicks = length;
    });
}

void PianoRollController::removeOverlapsInEdit (MIDIClipDocument& c)
{
    const auto targets = validSelection();
    std::vector<MIDINote> picked;
    for (const int i : targets)
        picked.push_back (c.notes[(size_t) i]);
    const auto fixes = NoteEditing::overlapFixes (picked);
    if (fixes.lengths.empty() && fixes.removed.empty())
        return;
    for (const auto& [position, length] : fixes.lengths)
        c.notes[(size_t) targets[position]].lengthTicks = length;
    std::set<int> removed;
    for (const auto position : fixes.removed)
        removed.insert (targets[position]);
    deleteNotes (removed);
}

void PianoRollController::removeOverlaps()
{
    auto* c = clip();
    if (c == nullptr || selection.empty())
        return;
    beginEdit();
    removeOverlapsInEdit (*c);
    endEdit();
}

void PianoRollController::applySwing()
{
    auto* c = clip();
    if (c == nullptr || selection.empty())
        return;
    beginEdit();
    const auto clipStart = c->contentOffsetTicks;
    const auto clipEnd = c->contentOffsetTicks + c->lengthTicks;
    for (const int i : validSelection())
    {
        auto& note = c->notes[(size_t) i];
        const auto low = -swingStartEarlier * swingStepTicks;
        const auto high = swingStartLater * swingStepTicks;
        const auto shiftRandom = low + (juce::int64) random.nextInt ((int) (high - low) + 1);
        // A note stays inside the clip as it is (one already past an edge is not moved further out).
        const auto earliest = std::min<juce::int64> (0, clipStart - note.startTick);
        const auto latest = std::max<juce::int64> (0, clipEnd - (note.startTick + note.lengthTicks));
        note.startTick += std::max (earliest, std::min (latest, shiftRandom));
        const int velocityChange = -swingVelocityDown + random.nextInt (swingVelocityDown + swingVelocityUp + 1);
        note.velocity = juce::jlimit (1, 127, note.velocity + velocityChange);
    }
    removeOverlapsInEdit (*c);
    endEdit();
}

void PianoRollController::applyFixedVelocity()
{
    const int v = clampedVelocity (fixedVelocity);
    adjustSelection ([v] (auto& notes, const auto& targets)
    {
        for (const int i : targets)
            notes[(size_t) i].velocity = v;
    });
}

void PianoRollController::applyVelocityScale()
{
    const double scale = velocityScalePercent / 100.0;
    adjustSelection ([scale] (auto& notes, const auto& targets)
    {
        for (const int i : targets)
            notes[(size_t) i].velocity = clampedVelocity (notes[(size_t) i].velocity * scale);
    });
}

void PianoRollController::applyVelocityOffset()
{
    const int offset = velocityOffset;
    adjustSelection ([offset] (auto& notes, const auto& targets)
    {
        for (const int i : targets)
            notes[(size_t) i].velocity = clampedVelocity (notes[(size_t) i].velocity + offset);
    });
}

// Clipboard ------------------------------------------------------------------------------

void PianoRollController::copySelection()
{
    auto* c = clip();
    if (c == nullptr)
        return;
    std::vector<MIDINote> notes;
    for (const int i : validSelection())
        notes.push_back (c->notes[(size_t) i]);
    if (notes.empty())
        return;
    auto origin = NoteEditing::timelineTick (*c, notes.front().startTick);
    for (const auto& n : notes)
        origin = std::min (origin, NoteEditing::timelineTick (*c, n.startTick));
    clipboard.clear();
    for (auto n : notes)
    {
        n.startTick = NoteEditing::timelineTick (*c, n.startTick) - origin;
        clipboard.push_back (n);
    }
    changed();
}

void PianoRollController::cutSelection()
{
    copySelection();
    deleteSelection();
}

void PianoRollController::paste()
{
    auto* c = clip();
    if (c == nullptr || clipboard.empty())
        return;
    const auto origin = snappedDown (MIDITiming::ticks (projectState.currentTime(), projectState.document().bpm));
    beginEdit();
    c = clip();
    std::set<int> added;
    for (auto n : clipboard)
    {
        n.startTick = origin + n.startTick - c->startTick + c->contentOffsetTicks;
        c->notes.push_back (n);
        added.insert ((int) c->notes.size() - 1);
    }
    selection = std::move (added);
    endEdit();
}

bool PianoRollController::handle (Command command)
{
    if (! hasKeyboard())
        return false;
    switch (command)
    {
        case Command::cut:        cutSelection(); break;
        case Command::copy:       copySelection(); break;
        case Command::paste:      paste(); break;
        case Command::selectAll:  selectAll(); break;
        case Command::clear:      selection.clear(); changed(); break;
        // Ctrl+M: mutes the selected notes, or unmutes them when all are muted.
        case Command::toggleMute: setSelectionMuted (selectionHasUnmutedNotes()); break;
        case Command::remove:     deleteSelection(); break;
    }
    return true;
}

// Audition --------------------------------------------------------------------------------

void PianoRollController::audition (int pitch, int velocity)
{
    if (! auditionsNotes)
        return;
    startAudition (pitch, velocity);
    juce::Timer::callAfterDelay (300, [weak = juce::WeakReference<PianoRollController> (this), pitch]
    {
        if (auto* self = weak.get())
            self->stopAudition (pitch);
    });
}

void PianoRollController::startAudition (int pitch, int velocity)
{
    if (currentTrackID.isEmpty())
        return;
    const int key = juce::jlimit (0, 127, pitch);
    auto& engine = projectState.engine();
    if (heldAuditions.count (key) > 0)
        engine.sendMIDI (currentTrackID, MIDIPlaybackPlan::pack (0x80, key, 0));
    heldAuditions.insert (key);
    engine.sendMIDI (currentTrackID, MIDIPlaybackPlan::pack (0x90, key, juce::jlimit (1, 127, velocity)));
}

void PianoRollController::stopAudition (int pitch)
{
    const int key = juce::jlimit (0, 127, pitch);
    if (heldAuditions.erase (key) == 0 || currentTrackID.isEmpty())
        return;
    projectState.engine().sendMIDI (currentTrackID, MIDIPlaybackPlan::pack (0x80, key, 0));
}
} // namespace mydaw
