// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MIDI clips and notes (MIDICommands.swift; docs/AI_CONTROL_PLAN §5.6, §5.7).
// Positions of clips and notes are timeline positions; every edit is one Undo
// step and shows at once in an open piano roll.

#include "CommandHelpers.h"

#include "../Models/ClipEditing.h"
#include "../Models/DrumMap.h"
#include "../Models/NoteEditing.h"
#include "../Models/PianoRollController.h"
#include "../Models/StandardMIDIFile.h"

#include <cmath>

namespace mydaw::control
{
std::optional<juce::int64> tickParam (const Params& params, const juce::String& key, ProjectState& state)
{
    const auto value = params.raw (key);
    if (value.isVoid())
        return std::nullopt;
    return (juce::int64) std::round (Units::ticksOfSeconds (Units::secondsFrom (value, state, key), state));
}

namespace
{
constexpr juce::int64 minimumMIDIClipTicks = MIDITiming::ticksPerBeat / 4;   // ProjectState.minimumMIDIClipTicks

juce::int64 endTick (const MIDIClipDocument& c) { return c.startTick + c.lengthTicks; }
juce::int64 timelineTick (const MIDIClipDocument& c, juce::int64 contentTick) { return c.startTick - c.contentOffsetTicks + contentTick; }

juce::var lengthSchema()
{
    return anyValue ("Length: quarter-note beats (number, e.g. 0.5 = an eighth), a note value \"1/8\", \"1/16t\", or {\"tick\": n} (960 per quarter).",
                     { "number", "string", "object" });
}

juce::var notesSchema()
{
    return obj ({ { "type", "array" },
                  { "description", "Notes: {start (position on the timeline), length, pitch (0-127 or a name like \"C3\" = 60, \"F#2\"), velocity (1-127, default 100), channel (1-16, default 1)}." },
                  { "items", obj ({ { "type", "object" } }) } });
}

juce::var indicesSchema()
{
    return obj ({ { "type", "array" },
                  { "description", "Note numbers (from midi.get_notes, from 1). Default: every note in the clip." },
                  { "items", obj ({ { "type", "integer" } }) } });
}

// Units -------------------------------------------------------------------------------

juce::int64 tickOf (const juce::var& value, ProjectState& state, const juce::String& field)
{
    const double seconds = Units::secondsFrom (value, state, field);
    return (juce::int64) std::round (Units::ticksOfSeconds (seconds, state));
}

/** "1/8" → 480 ticks, "1/8t" → 320, "1/4." → 1440. */
std::optional<juce::int64> noteValue (const juce::String& text)
{
    auto body = text.toLowerCase().trim();
    double factor = 1.0;
    if (body.endsWithChar ('t'))
    {
        factor = 2.0 / 3.0;
        body = body.dropLastCharacters (1);
    }
    else if (body.endsWithChar ('.'))
    {
        factor = 1.5;
        body = body.dropLastCharacters (1);
    }
    juce::StringArray parts;
    parts.addTokens (body, "/", {});
    if (parts.size() != 2)
        return std::nullopt;
    const auto top = Params::numberFromString (parts[0]);
    const auto bottom = Params::numberFromString (parts[1]);
    if (! top || ! bottom || *top <= 0 || *bottom <= 0)
        return std::nullopt;
    const double ticks = (double) (MIDITiming::ticksPerBeat * 4) * *top / *bottom * factor;
    return ticks >= 1 && ticks < (double) MIDITiming::maximumTicks ? std::optional<juce::int64> ((juce::int64) std::round (ticks)) : std::nullopt;
}

/** A length in ticks. */
juce::int64 lengthOf (const juce::var& value, const juce::String& field)
{
    std::optional<double> ticks;
    const double perBeat = (double) MIDITiming::ticksPerBeat;
    if (Params::isNumber (value))
        ticks = (double) value * perBeat;
    else if (value.isString())
    {
        if (auto beats = Params::numberFromString (value.toString()))
            ticks = *beats * perBeat;
        else if (auto note = noteValue (value.toString()))
            ticks = (double) *note;
    }
    else if (auto* object = value.getDynamicObject())
    {
        if (Params::isNumber (object->getProperty ("tick")))
            ticks = (double) object->getProperty ("tick");
        else if (Params::isNumber (object->getProperty ("beat")))
            ticks = (double) object->getProperty ("beat") * perBeat;
    }
    if (! ticks || ! std::isfinite (*ticks) || std::round (*ticks) < 1 || *ticks >= (double) MIDITiming::maximumTicks)
        throw ControlError::invalid (field, "a length: beats (number), a note value like \"1/8\" or \"1/16t\", or {\"tick\": n}");
    return (juce::int64) std::round (*ticks);
}

const char* const pitchNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

/** MyDAW's names: C3 = 60 (as the piano roll shows). */
juce::String pitchName (int pitch)
{
    return juce::String (pitchNames[((pitch % 12) + 12) % 12]) + juce::String (pitch / 12 - 2);
}

int pitchOf (const juce::var& value, const juce::String& field)
{
    if (Params::isNumber (value))
    {
        const double number = value;
        if (std::round (number) == number && number >= 0 && number <= 127)
            return (int) number;
    }
    else if (value.isString())
    {
        const auto text = value.toString().trim();
        if (text.isNotEmpty() && text.containsOnly ("0123456789"))
        {
            const auto number = text.getIntValue();
            if (number >= 0 && number <= 127)
                return number;
        }
        static const std::map<juce::juce_wchar, int> letters { { 'C', 0 }, { 'D', 2 }, { 'E', 4 }, { 'F', 5 }, { 'G', 7 }, { 'A', 9 }, { 'B', 11 } };
        auto it = letters.find (juce::CharacterFunctions::toUpperCase (text[0]));
        if (it != letters.end())
        {
            int semitone = it->second;
            int position = 1;
            while (position < text.length())
            {
                const auto mark = text[position];
                if (mark == '#' || mark == 0x266F)
                    ++semitone;
                else if (mark == 'b' || mark == 0x266D)
                    --semitone;
                else
                    break;
                ++position;
            }
            const auto rest = text.substring (position);
            if (rest.isNotEmpty() && rest.containsOnly ("-0123456789"))
            {
                const auto octave = rest.getLargeIntValue();
                const auto pitch = (juce::jlimit<juce::int64> (-10, 20, octave) + 2) * 12 + semitone;
                if (octave >= -10 && octave <= 20 && pitch >= 0 && pitch <= 127)
                    return (int) pitch;
            }
        }
    }
    throw ControlError::invalid (field, "a pitch 0-127 or a name like \"C3\" (= 60), \"F#2\", \"Bb1\"");
}

std::optional<int> intIn (const juce::var& object, const juce::String& key, int low, int high, const juce::String& field)
{
    auto* dynamic = object.getDynamicObject();
    if (dynamic == nullptr || ! dynamic->hasProperty (key) || dynamic->getProperty (key).isVoid())
        return std::nullopt;
    const auto value = dynamic->getProperty (key);
    if (Params::isNumber (value))
    {
        const double number = value;
        if (std::round (number) == number && number >= low && number <= high)
            return (int) number;
    }
    throw ControlError::invalid (field, key + " from " + juce::String (low) + " to " + juce::String (high));
}

/** A note given as JSON, with its start on the timeline. */
struct NoteSpec
{
    juce::int64 startTick = 0, lengthTicks = 1;
    int pitch = 60, velocity = 100, channel = 0;
    bool isMuted = false;
};

std::vector<NoteSpec> noteSpecs (const Params& params, const juce::String& key, ProjectState& state)
{
    const auto list = params.array (key);
    if (! list)
        throw ControlError::missing (key);
    std::vector<NoteSpec> result;
    for (int index = 0; index < list->size(); ++index)
    {
        const auto& item = list->getReference (index);
        const auto field = key + "[" + juce::String (index) + "]";
        auto* object = item.getDynamicObject();
        if (object == nullptr)
            throw ControlError::invalid (field, "an object");
        if (! object->hasProperty ("start"))
            throw ControlError::missing (field + ".start");
        if (! object->hasProperty ("length"))
            throw ControlError::missing (field + ".length");
        if (! object->hasProperty ("pitch"))
            throw ControlError::missing (field + ".pitch");
        NoteSpec spec;
        spec.startTick = tickOf (object->getProperty ("start"), state, field + ".start");
        spec.lengthTicks = lengthOf (object->getProperty ("length"), field + ".length");
        spec.pitch = pitchOf (object->getProperty ("pitch"), field + ".pitch");
        spec.velocity = intIn (item, "velocity", 1, 127, field).value_or (100);
        spec.channel = intIn (item, "channel", 1, 16, field).value_or (1) - 1;
        const auto mute = object->getProperty ("mute");
        spec.isMuted = mute.isBool() && (bool) mute;
        result.push_back (spec);
    }
    return result;
}

MIDINote makeNote (const NoteSpec& spec, const MIDIClipDocument& clip)
{
    MIDINote note;
    note.startTick = spec.startTick - clip.startTick + clip.contentOffsetTicks;
    note.lengthTicks = spec.lengthTicks;
    note.pitch = spec.pitch;
    note.velocity = spec.velocity;
    note.channel = spec.channel;
    note.isMuted = spec.isMuted;
    return note;
}

MIDIClipDocument newClip (juce::int64 startTick, juce::int64 lengthTicks)
{
    MIDIClipDocument clip;
    clip.id = ClipEdit::newID();
    clip.startTick = std::max<juce::int64> (0, startTick);
    clip.lengthTicks = lengthTicks;
    return clip;
}

MIDIClipDocument duplicateClip (const MIDIClipDocument& c, juce::int64 startTick)
{
    auto copy = c;
    copy.id = ClipEdit::newID();
    copy.startTick = std::max<juce::int64> (0, startTick);
    return copy;
}

MIDIClipDocument& clipOf (ProjectState& state, const std::pair<juce::String, juce::String>& ref)
{
    auto* c = state.midiClip (ref.first, ref.second);
    if (c == nullptr)
        throw ControlError (ControlError::Reason::notFound, "The MIDI clip is gone.");
    return *c;
}

juce::var clipResult (ProjectState& state, const std::pair<juce::String, juce::String>& ref)
{
    return midiClipJSON (clipOf (state, ref), *state.track (ref.first), state);
}

/** As the piano roll: widens the clip to whole bars around notes. */
void fit (MIDIClipDocument& clip, const std::vector<MIDINote>& notes, const TempoMap& map)
{
    if (notes.empty())
        return;
    juce::int64 first = std::numeric_limits<juce::int64>::max(), last = std::numeric_limits<juce::int64>::min();
    for (const auto& note : notes)
    {
        first = std::min (first, timelineTick (clip, note.startTick));
        last = std::max (last, timelineTick (clip, note.startTick + note.lengthTicks));
    }
    if (first < clip.startTick)
    {
        const auto start = map.barStart (first);
        const auto delta = clip.startTick - start;
        clip.startTick = start;
        clip.contentOffsetTicks -= delta;
        clip.lengthTicks += delta;
    }
    if (last > endTick (clip))
        clip.lengthTicks = map.barEnd (last) - clip.startTick;
}

/** One Undo step changing a clip's notes: the clip grows (to whole bars) to
    hold the notes the edit touched, and an open piano roll follows. change
    returns the touched notes. */
void editNotes (ProjectState& state, const std::pair<juce::String, juce::String>& ref,
                const std::function<std::vector<MIDINote> (std::vector<MIDINote>&)>& change)
{
    auto notes = clipOf (state, ref).notes;
    const auto touched = change (notes);   // may throw before anything changed
    bool countChanged = false;
    {
        EditStep step (state);
        auto& clip = clipOf (state, ref);
        countChanged = notes.size() != clip.notes.size();
        clip.notes = std::move (notes);
        fit (clip, touched, state.tempoMap());
    }
    auto& roll = state.pianoRoll();
    if (roll.clipID() == ref.second)
    {
        if (countChanged)
            roll.selection.clear();
        roll.validateSelection();
        roll.changed();
    }
}

/** The note numbers of "indices" (1-based) or every note. */
std::vector<int> noteIndices (const Params& params, const MIDIClipDocument& clip)
{
    std::vector<int> result;
    const auto list = params.array ("indices");
    if (! list)
    {
        for (int i = 0; i < (int) clip.notes.size(); ++i)
            result.push_back (i);
        return result;
    }
    for (const auto& value : *list)
    {
        const double number = Params::isNumber (value) ? (double) value : -1.0;
        if (std::round (number) != number || number < 1 || number > (double) clip.notes.size())
            throw ControlError::invalid ("indices", "note numbers from 1 to " + juce::String ((int) clip.notes.size()));
        result.push_back ((int) number - 1);
    }
    return result;
}

/** Notes chosen by a time range (start inside it) and pitch range. */
std::vector<int> filteredIndices (const Params& params, const MIDIClipDocument& clip, ProjectState& state)
{
    const auto start = tickParam (params, "start", state);
    const auto end = tickParam (params, "end", state);
    const int low = params.has ("pitch_min") ? pitchOf (params.raw ("pitch_min"), "pitch_min") : 0;
    const int high = params.has ("pitch_max") ? pitchOf (params.raw ("pitch_max"), "pitch_max") : 127;
    std::vector<int> result;
    for (int i = 0; i < (int) clip.notes.size(); ++i)
    {
        const auto& note = clip.notes[(size_t) i];
        const auto at = timelineTick (clip, note.startTick);
        if ((! start || at >= *start) && (! end || at < *end) && note.pitch >= low && note.pitch <= high)
            result.push_back (i);
    }
    return result;
}

juce::var pitchSchema (const juce::String& description)
{
    return anyValue (description, { "integer", "string" });
}

/** properties plus "clip" and "track". */
juce::var clipProperties (std::initializer_list<Entry> extra)
{
    auto props = Schema::properties (extra);
    set (props, "clip", midiClipSchema());
    set (props, "track", Schema::track());
    return props;
}

juce::var withFilter (juce::var props)
{
    set (props, "start", Schema::position());
    set (props, "end", Schema::position());
    set (props, "pitch_min", pitchSchema ("Lowest pitch (number or name)."));
    set (props, "pitch_max", pitchSchema ("Highest pitch (number or name)."));
    return props;
}

juce::String expandedPath (const juce::String& path)
{
    if (path.startsWith ("~"))
        return juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName() + path.substring (1);
    return path;
}

void sortNotes (std::vector<MIDINote>& notes)
{
    std::stable_sort (notes.begin(), notes.end(), [] (const MIDINote& a, const MIDINote& b)
    {
        return a.startTick != b.startTick ? a.startTick < b.startTick : a.pitch < b.pitch;
    });
}
} // namespace

// Shared with the other command files -------------------------------------------------------

juce::var midiClipSchema()
{
    return anyValue ("MIDI clip ID (from midiclip.list), or its number on 'track' (from 1).", { "string", "integer" });
}

TrackDocument& instrumentTrack (const juce::var& value, ProjectState& state, const juce::String& field)
{
    auto& t = References::track (value, state, field);
    if (t.kind != "instrument")
        throw ControlError::invalid (field, "an instrument track (\"" + t.name + "\" is not one)");
    return t;
}

std::pair<juce::String, juce::String> midiClipRef (const Params& params, ProjectState& state, const juce::String& key)
{
    const auto value = params.raw (key);
    if (value.isVoid())
        throw ControlError::missing (key);
    if (value.isString() && References::isUUID (value.toString()))
    {
        const auto text = value.toString();
        for (const auto& t : state.document().tracks)
            for (const auto& c : t.midiClips)
                if (c.id.equalsIgnoreCase (text))
                    return { t.id, c.id };
        throw ControlError (ControlError::Reason::notFound, "No MIDI clip has ID " + text + ".", key, "List them with midiclip.list.");
    }
    std::optional<juce::int64> number;
    if (Params::isNumber (value) && std::round ((double) value) == (double) value)
        number = (juce::int64) (double) value;
    else if (value.isString() && value.toString().trim().containsOnly ("-0123456789") && value.toString().trim().isNotEmpty())
        number = value.toString().trim().getLargeIntValue();
    if (! number)
        throw ControlError::invalid (key, "a MIDI clip ID or a clip number with 'track'");
    if (! params.has ("track"))
        throw ControlError::invalid (key, "a MIDI clip ID, or a number together with 'track'");
    auto& t = instrumentTrack (params.raw ("track"), state, "track");
    if (*number < 1 || *number > (juce::int64) t.midiClips.size())
        throw ControlError (ControlError::Reason::notFound, "Track \"" + t.name + "\" has no MIDI clip " + juce::String (*number)
                                                                + " (it has " + juce::String ((int) t.midiClips.size()) + ").", key);
    return { t.id, t.midiClips[(size_t) *number - 1].id };
}

juce::var midiClipJSON (const MIDIClipDocument& clip, const TrackDocument& t, ProjectState& state)
{
    auto entry = StateSerializer::midiClip (clip, indexOfID (t.midiClips, clip.id) + 1, state);
    set (entry, "track", t.name);
    set (entry, "trackID", t.id);
    return entry;
}

static juce::var noteJSON (const MIDINote& note, int index, const MIDIClipDocument& clip, ProjectState& state)
{
    const auto start = timelineTick (clip, note.startTick);
    auto entry = obj ({ { "index", index + 1 },
                        { "start", Units::positionJSONOfTicks (start, state) },
                        { "length", (double) note.lengthTicks / (double) MIDITiming::ticksPerBeat },
                        { "lengthTicks", note.lengthTicks },
                        { "pitch", note.pitch },
                        { "name", pitchName (note.pitch) },
                        { "velocity", note.velocity },
                        { "channel", note.channel + 1 } });
    if (note.isMuted)
        set (entry, "mute", true);
    if (note.startTick < clip.contentOffsetTicks || note.startTick >= clip.contentOffsetTicks + clip.lengthTicks)
        set (entry, "hidden", true);
    return entry;
}

juce::var notesJSON (const MIDIClipDocument& clip, ProjectState& state, const std::vector<int>* indices)
{
    auto list = arr();
    if (indices == nullptr)
    {
        for (int i = 0; i < (int) clip.notes.size(); ++i)
            append (list, noteJSON (clip.notes[(size_t) i], i, clip, state));
        return list;
    }
    for (int i : *indices)
        if (i >= 0 && i < (int) clip.notes.size())
            append (list, noteJSON (clip.notes[(size_t) i], i, clip, state));
    return list;
}

// ---------------------------------------------------------------------------------

void registerMIDICommands (CommandRegistry& registry)
{
    // midiclip.* ------------------------------------------------------------------------

    registry.add ({ "midiclip.list",
                    "The MIDI clips of an instrument track (or of every one): ID, number, start / end, length, mute, note count.",
                    Schema::properties ({ { "track", Schema::track() } }),
                    {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        std::vector<const TrackDocument*> tracks;
                        if (c.params.has ("track"))
                            tracks.push_back (&instrumentTrack (c.params.raw ("track"), state, "track"));
                        else
                            for (const auto& t : state.document().tracks)
                                if (t.kind == "instrument")
                                    tracks.push_back (&t);
                        auto list = arr();
                        for (auto* t : tracks)
                        {
                            auto clips = arr();
                            for (const auto& clip : t->midiClips)
                                append (clips, midiClipJSON (clip, *t, state));
                            append (list, obj ({ { "track", t->name }, { "trackID", t->id }, { "clips", clips } }));
                        }
                        return obj ({ { "tracks", list } });
                    } });

    registry.add ({ "midiclip.create",
                    "Creates a MIDI clip on an instrument track, optionally with notes (timeline positions). Default length: 1 bar, or enough whole bars for the notes. Returns the clip.",
                    Schema::properties ({ { "track", Schema::track() }, { "at", Schema::position() }, { "length", lengthSchema() },
                                          { "bars", Schema::integer ("Length in bars (instead of 'length').") },
                                          { "notes", notesSchema() } }),
                    { "track", "at" }, Attribute::needsProject | Attribute::mutating | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        notRecording (state);
                        const auto trackID = instrumentTrack (params.raw ("track"), state, "track").id;
                        const auto start = tickParam (params, "at", state);
                        if (! start)
                            throw ControlError::missing ("at");
                        juce::int64 lengthTicks = MIDITiming::ticksPerBar (state.tempoMap().meterAtTick (*start));
                        if (auto bars = params.integer ("bars"))
                        {
                            if (*bars < 1 || *bars > 10000)
                                throw ControlError::invalid ("bars", "from 1");
                            // The same place that many bars on.
                            lengthTicks = (juce::int64) state.tempoMap().movedByBars ((double) *start, *bars) - *start;
                        }
                        else if (params.has ("length"))
                        {
                            lengthTicks = std::max (minimumMIDIClipTicks, lengthOf (params.raw ("length"), "length"));
                        }
                        const auto specs = params.has ("notes") ? noteSpecs (params, "notes", state) : std::vector<NoteSpec>();
                        for (size_t index = 0; index < specs.size(); ++index)
                            if (specs[index].startTick < *start)
                                throw ControlError::invalid ("notes[" + juce::String ((int) index) + "].start", "at or after the clip's start");
                        auto clip = newClip (*start, lengthTicks);
                        if (! specs.empty())
                        {
                            for (const auto& spec : specs)
                                clip.notes.push_back (makeNote (spec, clip));
                            fit (clip, clip.notes, state.tempoMap());
                        }
                        {
                            EditStep step (state);
                            state.track (trackID)->midiClips.push_back (clip);
                        }
                        return clipResult (state, { trackID, clip.id });
                    } });

    registry.add ({ "midiclip.move", "Moves a MIDI clip (with its notes) to a position and/or to another instrument track.",
                    Schema::properties ({ { "clip", midiClipSchema() }, { "track", Schema::track() }, { "to", Schema::position() },
                                          { "to_track", Schema::string ("Destination instrument track (ID, number or name).") } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        auto ref = midiClipRef (c.params, state);
                        const auto to = tickParam (c.params, "to", state);
                        std::optional<juce::String> destination;
                        if (c.params.has ("to_track"))
                            destination = instrumentTrack (c.params.raw ("to_track"), state, "to_track").id;
                        if (! to && ! destination)
                            throw ControlError::missing ("to");
                        {
                            EditStep step (state);
                            if (destination && *destination != ref.first)
                            {
                                auto& from = state.track (ref.first)->midiClips;
                                const int index = indexOfID (from, ref.second);
                                auto moved = from[(size_t) index];
                                from.erase (from.begin() + index);
                                state.track (*destination)->midiClips.push_back (moved);
                                ref.first = *destination;
                            }
                            if (to)
                                clipOf (state, ref).startTick = std::max<juce::int64> (0, *to);
                        }
                        return clipResult (state, ref);
                    } });

    registry.add ({ "midiclip.trim",
                    "Moves a MIDI clip's start and/or end edge; the notes stay where they are (notes outside are hidden, not deleted).",
                    Schema::properties ({ { "clip", midiClipSchema() }, { "track", Schema::track() },
                                          { "start", Schema::position() }, { "end", Schema::position() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = midiClipRef (c.params, state);
                        const auto start = tickParam (c.params, "start", state);
                        const auto end = tickParam (c.params, "end", state);
                        const auto& clip = clipOf (state, ref);
                        const auto newStart = start.value_or (clip.startTick);
                        const auto newEnd = end.value_or (endTick (clip));
                        if (newEnd - newStart < minimumMIDIClipTicks)
                            throw ControlError::invalid ("end", "at least a sixteenth note after the start");
                        {
                            EditStep step (state);
                            if (start)
                                state.trimMIDIClipStart (ref.first, ref.second, *start);
                            if (end)
                                state.trimMIDIClipEnd (ref.first, ref.second, newEnd);
                        }
                        return clipResult (state, ref);
                    } });

    registry.add ({ "midiclip.split", "Splits a MIDI clip at one or more positions inside it. Returns the pieces.",
                    Schema::properties ({ { "clip", midiClipSchema() }, { "track", Schema::track() },
                                          { "at", anyValue ("A position or a list of positions.", { "string", "number", "object", "array" }) } }),
                    { "clip", "at" }, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto ref = midiClipRef (c.params, state);
                        const auto value = c.params.raw ("at");
                        juce::Array<juce::var> values;
                        if (value.isArray())
                            values = *value.getArray();
                        else
                            values.add (value);
                        if (values.isEmpty())
                            throw ControlError::invalid ("at", "one position or a list of them");
                        std::vector<juce::int64> ticks;
                        for (const auto& item : values)
                            ticks.push_back (tickOf (item, state, "at"));
                        {
                            const auto& clip = clipOf (state, ref);
                            for (auto tick : ticks)
                                if (! (tick - clip.startTick >= minimumMIDIClipTicks && endTick (clip) - tick >= minimumMIDIClipTicks))
                                    throw ControlError::invalid ("at", "inside the clip, at least a sixteenth note from each edge");
                        }
                        std::sort (ticks.begin(), ticks.end(), std::greater<juce::int64>());
                        ticks.erase (std::unique (ticks.begin(), ticks.end()), ticks.end());
                        std::vector<juce::String> pieces { ref.second };
                        {
                            EditStep step (state);
                            auto& clips = state.track (ref.first)->midiClips;
                            for (auto tick : ticks)
                            {
                                const int index = indexOfID (clips, ref.second);
                                auto& clip = clips[(size_t) index];
                                auto right = duplicateClip (clip, tick);
                                right.contentOffsetTicks = clip.contentOffsetTicks + (tick - clip.startTick);
                                right.lengthTicks = endTick (clip) - tick;
                                clip.lengthTicks = tick - clip.startTick;
                                pieces.push_back (right.id);
                                clips.insert (clips.begin() + index + 1, right);
                            }
                        }
                        auto& t = *state.track (ref.first);
                        std::vector<const MIDIClipDocument*> sorted;
                        for (const auto& id : pieces)
                            if (auto* piece = state.midiClip (t.id, id))
                                sorted.push_back (piece);
                        std::sort (sorted.begin(), sorted.end(), [] (auto* a, auto* b) { return a->startTick < b->startTick; });
                        auto list = arr();
                        for (auto* piece : sorted)
                            append (list, midiClipJSON (*piece, t, state));
                        return obj ({ { "pieces", list } });
                    } });

    registry.add ({ "midiclip.delete", "Removes a MIDI clip with its notes (Undo brings it back).",
                    Schema::properties ({ { "clip", midiClipSchema() }, { "track", Schema::track() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = midiClipRef (c.params, state);
                        const auto name = state.track (ref.first)->name;
                        {
                            EditStep step (state);
                            auto& clips = state.track (ref.first)->midiClips;
                            clips.erase (clips.begin() + indexOfID (clips, ref.second));
                        }
                        if (state.pianoRoll().clipID() == ref.second)
                            state.pianoRoll().selection.clear();
                        return obj ({ { "deleted", ref.second }, { "track", name } });
                    } });

    registry.add ({ "midiclip.duplicate",
                    "Copies a MIDI clip to a position (default: right after it) and optionally another instrument track. Returns the copy.",
                    Schema::properties ({ { "clip", midiClipSchema() }, { "track", Schema::track() }, { "at", Schema::position() },
                                          { "to_track", Schema::string ("Destination instrument track (ID, number or name).") } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = midiClipRef (c.params, state);
                        const auto& clip = clipOf (state, ref);
                        const auto at = tickParam (c.params, "at", state).value_or (endTick (clip));
                        juce::String destination = ref.first;
                        if (c.params.has ("to_track"))
                            destination = instrumentTrack (c.params.raw ("to_track"), state, "to_track").id;
                        const auto copy = duplicateClip (clip, at);
                        {
                            EditStep step (state);
                            state.track (destination)->midiClips.push_back (copy);
                        }
                        return clipResult (state, { destination, copy.id });
                    } });

    registry.add ({ "midiclip.set_mute", "Mutes or unmutes a MIDI clip.",
                    Schema::properties ({ { "clip", midiClipSchema() }, { "track", Schema::track() }, { "value", Schema::boolean ("Muted.") } }),
                    { "clip", "value" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = midiClipRef (c.params, state);
                        const auto mute = c.params.boolean ("value");
                        if (! mute)
                            throw ControlError::missing ("value");
                        {
                            EditStep step (state);
                            clipOf (state, ref).isMuted = *mute;
                        }
                        return clipResult (state, ref);
                    } });

    registry.add ({ "midiclip.import_smf",
                    "Reads a Standard MIDI File (.mid) into one MIDI clip on an instrument track. By default all the file's parts go into the clip at the file's own positions; 'at' moves the clip's first bar there; 'file_track' takes one part only (from 1). The project's tempo and time signature stay unless use_tempo / use_meter is true. Returns the clip.",
                    Schema::properties ({ { "path", Schema::string ("Absolute path of the .mid file.") },
                                          { "track", Schema::track() },
                                          { "at", Schema::position() },
                                          { "file_track", Schema::integer ("Only this part of the file (from 1, as the result's 'parts' lists them).") },
                                          { "use_tempo", Schema::boolean ("Replace all tempos of the project with the file's (with 'at': only its first).") },
                                          { "use_meter", Schema::boolean ("Replace all time signatures of the project with the file's (with 'at': only its first).") } }),
                    { "path", "track" }, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        const auto path = expandedPath (params.requiredString ("path"));
                        if (! juce::File::isAbsolutePath (path) || ! juce::File (path).existsAsFile())
                            throw ControlError (ControlError::Reason::notFound, "No file at " + path + ".", "path");
                        const auto trackID = instrumentTrack (params.raw ("track"), state, "track").id;
                        juce::MemoryBlock data;
                        juce::String error;
                        std::optional<StandardMIDIFile> file;
                        if (juce::File (path).loadFileAsData (data))
                            file = StandardMIDIFile::read (data, error);
                        else
                            error = "The file could not be read.";
                        if (! file)
                            throw ControlError (ControlError::Reason::invalidParams, "Could not read the MIDI file: " + error, "path");
                        std::vector<StandardMIDIFile::Track> parts;
                        for (const auto& part : file->tracks)
                            if (! part.isEmpty())
                                parts.push_back (part);
                        if (parts.empty())
                            throw ControlError (ControlError::Reason::invalidParams, "The MIDI file has no notes.", "path");
                        auto partList = arr();
                        for (size_t i = 0; i < parts.size(); ++i)
                            append (partList, obj ({ { "number", (int) i + 1 }, { "name", parts[i].name.value_or (juce::String()) },
                                                     { "notes", (int) parts[i].notes.size() } }));
                        if (auto number = params.integer ("file_track"))
                        {
                            if (*number < 1 || *number > (juce::int64) parts.size())
                                throw ControlError (ControlError::Reason::notFound, "The file has " + juce::String ((int) parts.size()) + " parts.",
                                                    "file_track", {}, obj ({ { "parts", partList } }));
                            parts = { parts[(size_t) *number - 1] };
                        }
                        const auto at = tickParam (params, "at", state);
                        auto tempos = params.boolean ("use_tempo").value_or (false) ? file->tempos : std::vector<TempoPoint>();
                        auto meters = params.boolean ("use_meter").value_or (false) ? file->selectableMeters() : std::vector<MeterChange>();
                        if (at)
                        {
                            // Moved, the file's changes would be at the wrong bars.
                            tempos.resize (std::min<size_t> (1, tempos.size()));
                            meters.resize (std::min<size_t> (1, meters.size()));
                        }
                        if (! tempos.empty() || ! meters.empty())
                        {
                            const int takenBack = state.takenBackEditCount();
                            state.adoptTempoMap (tempos.empty() ? nullptr : &tempos, meters);
                            // Not the clip alone, at another tempo than asked for
                            // (CommandRegistry::run says why).
                            if (state.takenBackEditCount() != takenBack)
                                throw ControlError (ControlError::Reason::internalError, "The tempo change was taken back.");
                        }
                        std::optional<juce::int64> first, last;
                        for (const auto& part : parts)
                        {
                            if (auto f = part.firstTick())
                                first = first ? std::min (*first, *f) : *f;
                            if (auto l = part.lastTick())
                                last = last ? std::max (*last, *l) : *l;
                        }
                        const auto firstTick = first.value_or (0);
                        const auto lastTick = last.value_or (firstTick);
                        const auto firstBar = state.tempoMap().barAtTick (firstTick);
                        const auto fileStart = firstBar.startTick;
                        const auto fileEnd = std::max (firstBar.endTick(), state.tempoMap().barEnd (lastTick));
                        auto clip = newClip (at.value_or (fileStart), fileEnd - fileStart);
                        for (const auto& part : parts)
                        {
                            for (auto note : part.notes)
                            {
                                note.startTick -= fileStart;
                                clip.notes.push_back (note);
                            }
                            for (auto event : part.events)
                            {
                                event.tick -= fileStart;
                                clip.events.push_back (event);
                            }
                        }
                        sortNotes (clip.notes);
                        std::stable_sort (clip.events.begin(), clip.events.end(), [] (const auto& a, const auto& b) { return a.tick < b.tick; });
                        {
                            EditStep step (state);
                            state.track (trackID)->midiClips.push_back (clip);
                        }
                        auto result = clipResult (state, { trackID, clip.id });
                        set (result, "parts", partList);
                        set (result, "bpm", state.tempoMap().startBPM());
                        if (const auto tempo = file->tempo())
                            set (result, "fileTempo", *tempo);
                        if (const auto meter = file->meter())
                            set (result, "fileMeter", Units::meterText (*meter));
                        set (result, "fileTempoCount", (int) file->tempos.size());
                        set (result, "fileMeterCount", (int) file->meters.size());
                        return result;
                    } });

    // midi.* ------------------------------------------------------------------------------

    registry.add ({ "midi.get_notes",
                    "A MIDI clip's notes: number, start (timeline position), length (beats and ticks), pitch and name (C3 = 60), velocity, channel. Filter by a time range (note starts) and pitch range.",
                    withFilter (clipProperties ({})),
                    { "clip" }, Attribute::needsProject | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto ref = midiClipRef (c.params, state);
                        const auto& clip = clipOf (state, ref);
                        const auto indices = filteredIndices (c.params, clip, state);
                        return obj ({ { "clip", clipResult (state, ref) }, { "notes", notesJSON (clip, state, &indices) } });
                    } });

    registry.add ({ "midi.add_notes",
                    "Adds notes (timeline positions). Give 'clip', or 'track' alone: the notes then go into the track's clip under the first note, or a new clip (whole bars) when there is none. The clip grows to hold the notes. Returns the clip and the notes added.",
                    clipProperties ({ { "notes", notesSchema() } }),
                    { "notes" }, Attribute::needsProject | Attribute::mutating | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        notRecording (state);
                        const auto specs = noteSpecs (params, "notes", state);
                        if (specs.empty())
                            throw ControlError::invalid ("notes", "at least one note");
                        juce::int64 firstStart = specs.front().startTick;
                        for (const auto& spec : specs)
                            firstStart = std::min (firstStart, spec.startTick);
                        std::pair<juce::String, juce::String> ref;
                        bool created = false;
                        if (params.has ("clip"))
                        {
                            ref = midiClipRef (params, state);
                        }
                        else
                        {
                            if (! params.has ("track"))
                                throw ControlError::missing ("clip");
                            auto& t = instrumentTrack (params.raw ("track"), state, "track");
                            for (auto it = t.midiClips.rbegin(); it != t.midiClips.rend(); ++it)
                                if (firstStart >= it->startTick && firstStart < endTick (*it))
                                {
                                    ref = { t.id, it->id };
                                    break;
                                }
                            if (ref.second.isEmpty())
                            {
                                const auto bar = state.tempoMap().barAtTick (firstStart);
                                auto clip = newClip (bar.startTick, MIDITiming::ticksPerBar (bar.meter));
                                ref = { t.id, clip.id };
                                // The new clip and its notes are one undo step.
                                state.beginClipEdit();
                                t.midiClips.push_back (clip);
                                created = true;
                            }
                        }
                        const auto before = (int) clipOf (state, ref).notes.size();
                        const auto clipCopy = clipOf (state, ref);
                        try
                        {
                            editNotes (state, ref, [&specs, &clipCopy] (std::vector<MIDINote>& notes)
                            {
                                std::vector<MIDINote> added;
                                for (const auto& spec : specs)
                                    added.push_back (makeNote (spec, clipCopy));
                                notes.insert (notes.end(), added.begin(), added.end());
                                return added;
                            });
                        }
                        catch (...)
                        {
                            if (created)
                                state.endClipEdit();
                            throw;
                        }
                        if (created)
                            state.endClipEdit();
                        std::vector<int> addedIndices;
                        for (int i = before; i < (int) clipOf (state, ref).notes.size(); ++i)
                            addedIndices.push_back (i);
                        return obj ({ { "clip", clipResult (state, ref) }, { "added", notesJSON (clipOf (state, ref), state, &addedIndices) } });
                    } });

    registry.add ({ "midi.set_notes",
                    "Replaces the notes starting inside a time range (default: the whole clip) with the given ones (an empty list clears the range).",
                    clipProperties ({ { "notes", notesSchema() }, { "start", Schema::position() }, { "end", Schema::position() } }),
                    { "clip", "notes" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        notRecording (state);
                        const auto ref = midiClipRef (params, state);
                        const auto specs = noteSpecs (params, "notes", state);
                        const auto start = tickParam (params, "start", state);
                        const auto end = tickParam (params, "end", state);
                        const auto clip = clipOf (state, ref);
                        std::set<size_t> replaced;
                        for (size_t i = 0; i < clip.notes.size(); ++i)
                        {
                            const auto at = timelineTick (clip, clip.notes[i].startTick);
                            if ((! start || at >= *start) && (! end || at < *end))
                                replaced.insert (i);
                        }
                        editNotes (state, ref, [&] (std::vector<MIDINote>& notes)
                        {
                            std::vector<MIDINote> kept;
                            for (size_t i = 0; i < notes.size(); ++i)
                                if (replaced.count (i) == 0)
                                    kept.push_back (notes[i]);
                            std::vector<MIDINote> added;
                            for (const auto& spec : specs)
                                added.push_back (makeNote (spec, clip));
                            kept.insert (kept.end(), added.begin(), added.end());
                            sortNotes (kept);
                            notes = kept;
                            return added;
                        });
                        return obj ({ { "clip", clipResult (state, ref) }, { "removed", (int) replaced.size() }, { "added", (int) specs.size() } });
                    } });

    registry.add ({ "midi.edit_notes",
                    juce::String::fromUTF8 ("Changes notes by number: start, length, pitch, velocity, channel, mute. Each item is {index, \xe2\x80\xa6the fields to change}."),
                    clipProperties ({ { "notes", obj ({ { "type", "array" }, { "items", obj ({ { "type", "object" } }) },
                                                         { "description", "{index (from 1), start?, length?, pitch?, velocity?, channel?, mute?}" } }) } }),
                    { "clip", "notes" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        notRecording (state);
                        const auto ref = midiClipRef (params, state);
                        const auto clip = clipOf (state, ref);
                        const auto list = params.array ("notes");
                        if (! list)
                            throw ControlError::missing ("notes");
                        std::vector<std::pair<int, juce::var>> changes;
                        for (int position = 0; position < list->size(); ++position)
                        {
                            const auto& item = list->getReference (position);
                            const auto field = "notes[" + juce::String (position) + "]";
                            std::optional<int> index;
                            if (item.getDynamicObject() != nullptr)
                                index = intIn (item, "index", 1, std::max (1, (int) clip.notes.size()), field);
                            if (! index || *index - 1 >= (int) clip.notes.size())
                                throw ControlError::invalid (field + ".index", "a note number from 1 to " + juce::String ((int) clip.notes.size()));
                            changes.emplace_back (*index - 1, item);
                        }
                        std::vector<int> edited;
                        editNotes (state, ref, [&] (std::vector<MIDINote>& notes)
                        {
                            std::vector<MIDINote> touched;
                            for (const auto& [index, item] : changes)
                            {
                                const auto field = "notes[" + juce::String (index + 1) + "]";
                                auto* object = item.getDynamicObject();
                                auto note = notes[(size_t) index];
                                if (object->hasProperty ("start"))
                                {
                                    const auto start = tickOf (object->getProperty ("start"), state, field + ".start");
                                    note.startTick = std::max<juce::int64> (0, start - clip.startTick + clip.contentOffsetTicks);
                                }
                                if (object->hasProperty ("length"))
                                    note.lengthTicks = lengthOf (object->getProperty ("length"), field + ".length");
                                if (object->hasProperty ("pitch"))
                                    note.pitch = pitchOf (object->getProperty ("pitch"), field + ".pitch");
                                if (auto velocity = intIn (item, "velocity", 1, 127, field))
                                    note.velocity = *velocity;
                                if (auto channel = intIn (item, "channel", 1, 16, field))
                                    note.channel = *channel - 1;
                                if (object->getProperty ("mute").isBool())
                                    note.isMuted = (bool) object->getProperty ("mute");
                                notes[(size_t) index] = note;
                                touched.push_back (note);
                                edited.push_back (index);
                            }
                            return touched;
                        });
                        return obj ({ { "clip", clipResult (state, ref) }, { "notes", notesJSON (clipOf (state, ref), state, &edited) } });
                    } });

    {
        auto props = withFilter (clipProperties ({ { "indices", indicesSchema() }, { "all", Schema::boolean ("Delete every note.") } }));
        registry.add ({ "midi.delete_notes",
                        "Deletes notes by number ('indices'), or those matching a time range / pitch range. With neither, 'all': true deletes every note.",
                        props, { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                        [] (Context& c) -> juce::var
                        {
                            auto& state = c.state;
                            const auto& params = c.params;
                            notRecording (state);
                            const auto ref = midiClipRef (params, state);
                            const auto& clip = clipOf (state, ref);
                            const bool hasFilter = params.has ("start") || params.has ("end") || params.has ("pitch_min") || params.has ("pitch_max");
                            std::vector<int> targets;
                            if (params.has ("indices"))
                                targets = noteIndices (params, clip);
                            else if (hasFilter)
                                targets = filteredIndices (params, clip, state);
                            else if (params.boolean ("all").value_or (false))
                                for (int i = 0; i < (int) clip.notes.size(); ++i)
                                    targets.push_back (i);
                            else
                                throw ControlError::invalid ("indices", "given, or a range, or all: true");
                            const std::set<int> removed (targets.begin(), targets.end());
                            editNotes (state, ref, [&removed] (std::vector<MIDINote>& notes)
                            {
                                std::vector<MIDINote> kept;
                                for (int i = 0; i < (int) notes.size(); ++i)
                                    if (removed.count (i) == 0)
                                        kept.push_back (notes[(size_t) i]);
                                notes = kept;
                                return std::vector<MIDINote>();
                            });
                            return obj ({ { "clip", clipResult (state, ref) }, { "deleted", (int) removed.size() } });
                        } });
    }

    registry.add ({ "midi.transpose", "Moves notes up or down by semitones (all notes, or 'indices'). Notes stop at 0 and 127.",
                    clipProperties ({ { "semitones", Schema::integer ("Semitones, e.g. 12 or -5.") }, { "indices", indicesSchema() } }),
                    { "clip", "semitones" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = midiClipRef (c.params, state);
                        const auto semitones = c.params.integer ("semitones");
                        if (! semitones || std::abs (*semitones) > 127)
                            throw ControlError::invalid ("semitones", "a whole number from -127 to 127");
                        const auto targets = noteIndices (c.params, clipOf (state, ref));
                        editNotes (state, ref, [&] (std::vector<MIDINote>& notes)
                        {
                            for (int index : targets)
                                notes[(size_t) index].pitch = juce::jlimit (0, 127, notes[(size_t) index].pitch + (int) *semitones);
                            return std::vector<MIDINote>();
                        });
                        return obj ({ { "clip", clipResult (state, ref) }, { "notes", notesJSON (clipOf (state, ref), state, &targets) } });
                    } });

    registry.add ({ "midi.quantize",
                    juce::String::fromUTF8 ("Moves note starts (and optionally ends) toward a grid, as the piano roll's Quantize: grid \"1/16\", \"1/8t\"\xe2\x80\xa6, strength 0-100 %, keep_length keeps each note's length, swing 0-50 % delays every second grid line (0 straight, 33 triplet feel, 50 dotted)."),
                    clipProperties ({ { "grid", Schema::string ("Grid note value, e.g. \"1/16\", \"1/8\", \"1/8t\".") },
                                      { "strength", Schema::number ("Percent of the way to the grid (default 100).") },
                                      { "swing", Schema::integer ("How late every second grid line falls, in percent of a grid step: 0 (straight, default) to 50 (dotted); 33 is a triplet feel. Not with a triplet or dotted grid.") },
                                      { "start", Schema::boolean ("Quantize starts (default true).") },
                                      { "end", Schema::boolean ("Quantize ends (default false).") },
                                      { "keep_length", Schema::boolean ("Keep each note's length (default false).") },
                                      { "indices", indicesSchema() } }),
                    { "clip", "grid" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        notRecording (state);
                        const auto ref = midiClipRef (params, state);
                        const auto grid = params.requiredString ("grid");
                        const auto step = noteValue (grid);
                        if (! step)
                            throw ControlError::invalid ("grid", "a note value like \"1/16\" or \"1/8t\"");
                        const auto swing = params.integer ("swing").value_or (0);
                        if (swing < 0 || swing > PianoRollController::maximumQuantizeSwing)
                            throw ControlError::invalid ("swing", "from 0 to 50");
                        if (swing > 0 && grid.containsAnyOf ("tT."))
                            throw ControlError::invalid ("swing", "0 with a triplet or dotted grid");
                        const double strength = params.number ("strength").value_or (100.0) / 100.0;
                        if (strength < 0 || strength > 1)
                            throw ControlError::invalid ("strength", "from 0 to 100");
                        const bool doStart = params.boolean ("start").value_or (true);
                        const bool doEnd = params.boolean ("end").value_or (false);
                        const bool keepLength = params.boolean ("keep_length").value_or (false);
                        const auto clip = clipOf (state, ref);
                        const auto targets = noteIndices (params, clip);
                        auto toward = [&] (juce::int64 tick)
                        {
                            const auto nearest = state.tempoMap().nearestGridLine (tick, *step, (int) swing);
                            return tick + (juce::int64) std::round ((double) (nearest - tick) * strength);
                        };
                        editNotes (state, ref, [&] (std::vector<MIDINote>& notes)
                        {
                            for (int index : targets)
                            {
                                auto& note = notes[(size_t) index];
                                const auto start = timelineTick (clip, note.startTick);
                                const auto end = start + note.lengthTicks;
                                auto newStart = start, newEnd = end;
                                if (keepLength)
                                {
                                    newStart = toward (start);
                                    newEnd = newStart + note.lengthTicks;
                                }
                                else
                                {
                                    if (doStart)
                                        newStart = toward (start);
                                    if (doEnd)
                                        newEnd = toward (end);
                                    if (newEnd <= newStart)
                                        newEnd = newStart + std::max<juce::int64> (1, (juce::int64) ((double) *step * strength));
                                }
                                note.startTick += newStart - start;
                                note.lengthTicks = newEnd - newStart;
                            }
                            return std::vector<MIDINote>();
                        });
                        return obj ({ { "clip", clipResult (state, ref) }, { "notes", notesJSON (clipOf (state, ref), state, &targets) } });
                    } });

    registry.add ({ "midi.set_velocity",
                    "Changes velocities: 'fixed' (1-127), or 'scale_percent' then 'offset' (results kept within 1-127).",
                    clipProperties ({ { "fixed", Schema::integer ("Every note to this velocity.") },
                                      { "scale_percent", Schema::number ("Multiply by this percent.") },
                                      { "offset", Schema::integer ("Add this (may be negative).") },
                                      { "indices", indicesSchema() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        notRecording (state);
                        const auto ref = midiClipRef (params, state);
                        const auto fixed = params.integer ("fixed");
                        if (fixed && (*fixed < 1 || *fixed > 127))
                            throw ControlError::invalid ("fixed", "from 1 to 127");
                        const double scale = params.number ("scale_percent").value_or (100.0) / 100.0;
                        const auto offset = params.integer ("offset").value_or (0);
                        if (! fixed && ! params.has ("scale_percent") && ! params.has ("offset"))
                            throw ControlError::invalid ("fixed", "given, or scale_percent / offset");
                        const auto targets = noteIndices (params, clipOf (state, ref));
                        editNotes (state, ref, [&] (std::vector<MIDINote>& notes)
                        {
                            for (int index : targets)
                            {
                                auto& note = notes[(size_t) index];
                                const double value = fixed ? (double) *fixed : (double) note.velocity * scale + (double) offset;
                                note.velocity = juce::jlimit (1, 127, (int) std::round (value));
                            }
                            return std::vector<MIDINote>();
                        });
                        return obj ({ { "clip", clipResult (state, ref) }, { "notes", notesJSON (clipOf (state, ref), state, &targets) } });
                    } });

    registry.add ({ "midi.set_length",
                    "Sets every chosen note to a 'fixed' length, and/or 'remove_overlaps' (a note running into the next of the same pitch ends where it starts).",
                    clipProperties ({ { "fixed", lengthSchema() },
                                      { "remove_overlaps", Schema::boolean ("Remove overlaps of same-pitch notes.") },
                                      { "indices", indicesSchema() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        notRecording (state);
                        const auto ref = midiClipRef (params, state);
                        std::optional<juce::int64> fixed;
                        if (params.has ("fixed"))
                            fixed = lengthOf (params.raw ("fixed"), "fixed");
                        const bool removeOverlaps = params.boolean ("remove_overlaps").value_or (false);
                        if (! fixed && ! removeOverlaps)
                            throw ControlError::invalid ("fixed", "given, or remove_overlaps: true");
                        const auto targets = noteIndices (params, clipOf (state, ref));
                        editNotes (state, ref, [&] (std::vector<MIDINote>& notes)
                        {
                            std::vector<MIDINote> touched;
                            if (fixed)
                                for (int index : targets)
                                {
                                    notes[(size_t) index].lengthTicks = *fixed;
                                    touched.push_back (notes[(size_t) index]);
                                }
                            if (removeOverlaps)
                            {
                                const auto fixes = NoteEditing::overlapFixes (notes);
                                for (const auto& [index, length] : fixes.lengths)
                                    notes[index].lengthTicks = std::max<juce::int64> (1, length);
                                std::vector<MIDINote> kept;
                                for (size_t i = 0; i < notes.size(); ++i)
                                    if (fixes.removed.count (i) == 0)
                                        kept.push_back (notes[i]);
                                notes = kept;
                            }
                            return touched;
                        });
                        return obj ({ { "clip", clipResult (state, ref) } });
                    } });

    registry.add ({ "midi.drum_map",
                    "The drum map of an instrument track's instrument (drum instruments with a map): drums and the note numbers of their hits. Empty when there is none.",
                    Schema::properties ({ { "track", Schema::track() } }),
                    { "track" }, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& t = instrumentTrack (c.params.raw ("track"), c.state, "track");
                        const DrumMap* map = t.instrument ? DrumMap::find (DrumMap::all(), *t.instrument) : nullptr;
                        auto drums = arr();
                        if (map != nullptr)
                            for (const auto& drum : map->drums)
                            {
                                auto hits = arr();
                                for (const auto& hit : drum.hits)
                                    append (hits, obj ({ { "note", hit.note }, { "name", hit.name }, { "noteName", pitchName (hit.note) } }));
                                append (drums, obj ({ { "name", drum.name }, { "hits", hits } }));
                            }
                        return obj ({ { "track", t.name }, { "drums", drums } });
                    } });
}
} // namespace mydaw::control
