// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The chord track (one per project, under the ruler) and its chords
// (ChordCommands.swift). Chord edits are Undo steps; adding or removing the
// track is not undone, as with tracks.

#include "CommandHelpers.h"

#include <cmath>

namespace mydaw::control
{
namespace
{
juce::var chordRef()
{
    return anyValue ("Chord: its ID, or its number in time order (1-based).", { "string", "integer" });
}

juce::var lengthSchema()
{
    return anyValue ("Length: quarter-note beats (number), a note value such as \"1/2\" or \"1/4.\", or {\"tick\": n}. Default: one bar.");
}

ControlError noTrack()
{
    return ControlError (ControlError::Reason::notFound, "The project has no chord track.", {}, "Add one with chordtrack.add or chord.add.");
}

/** A position as quarter-note beats. */
double beatOf (const juce::var& value, ProjectState& state, const juce::String& field)
{
    const double seconds = Units::secondsFrom (value, state, field);
    return std::max (0.0, Units::ticksOfSeconds (seconds, state) / (double) MIDITiming::ticksPerBeat);
}

/** A length in quarter-note beats (the forms MIDI lengths take). */
double lengthBeatsOf (const juce::var& value, const juce::String& field)
{
    // The same forms as a note length: beats, a note value or {"tick": n}.
    std::optional<double> ticks;
    const double perBeat = (double) MIDITiming::ticksPerBeat;
    if (Params::isNumber (value))
        ticks = (double) value * perBeat;
    else if (value.isString())
    {
        const auto text = value.toString();
        if (auto beats = Params::numberFromString (text))
            ticks = *beats * perBeat;
        else
        {
            auto body = text.toLowerCase().trim();
            double factor = 1.0;
            if (body.endsWithChar ('t')) { factor = 2.0 / 3.0; body = body.dropLastCharacters (1); }
            else if (body.endsWithChar ('.')) { factor = 1.5; body = body.dropLastCharacters (1); }
            juce::StringArray parts;
            parts.addTokens (body, "/", {});
            if (parts.size() == 2)
            {
                const auto top = Params::numberFromString (parts[0]);
                const auto bottom = Params::numberFromString (parts[1]);
                if (top && bottom && *top > 0 && *bottom > 0)
                    ticks = perBeat * 4.0 * *top / *bottom * factor;
            }
        }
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
    return std::round (*ticks) / perBeat;
}

const ChordEvent& findChord (const juce::var& value, const std::vector<ChordEvent>& chords)
{
    if (Params::isNumber (value))
    {
        const auto index = (int) (double) value;
        if (index < 1 || index > (int) chords.size())
            throw ControlError (ControlError::Reason::notFound, "There is no chord number " + juce::String (index)
                                                                    + " (the track has " + juce::String ((int) chords.size()) + ").", "chord");
        return chords[(size_t) index - 1];
    }
    if (value.isString())
    {
        const auto text = value.toString();
        for (const auto& chord : chords)
            if (chord.id.equalsIgnoreCase (text))
                return chord;
        if (text.isNotEmpty() && text.containsOnly ("0123456789"))
        {
            const auto index = text.getIntValue();
            if (index >= 1 && index <= (int) chords.size())
                return chords[(size_t) index - 1];
        }
    }
    throw ControlError (ControlError::Reason::notFound, "No chord matches " + value.toString() + ".", "chord");
}

juce::var list (ProjectState& state)
{
    return obj ({ { "chordTrack", state.chordTrack().has_value() }, { "chords", StateSerializer::chordsJSON (state) } });
}

/** One Undo step for everything body changes (placeChord takes its own steps otherwise). */
void edit (ProjectState& state, const std::function<void()>& body)
{
    state.beginClipEdit();
    ++state.clipEditHoldDepth;
    body();
    --state.clipEditHoldDepth;
    state.endClipEdit (false);
}
} // namespace

juce::var StateSerializer::chordsJSON (ProjectState& state)
{
    auto result = arr();
    const auto& track = state.chordTrack();
    if (! track)
        return result;
    const double perBeat = (double) MIDITiming::ticksPerBeat;
    for (size_t i = 0; i < track->chords.size(); ++i)
    {
        const auto& chord = track->chords[i];
        append (result, obj ({ { "number", (int) i + 1 },
                               { "id", chord.id },
                               { "name", chord.name },
                               { "start", Units::positionJSONOfTicks ((juce::int64) std::round (chord.startBeat * perBeat), state) },
                               { "lengthBeats", rounded (chord.lengthBeats, 3) },
                               { "end", Units::positionJSONOfTicks ((juce::int64) std::round (chord.endBeat() * perBeat), state) } }));
    }
    return result;
}

void registerChordCommands (CommandRegistry& registry)
{
    registry.add ({ "chordtrack.add", "Adds the chord track under the ruler (one per project; nothing happens when there is one).",
                    {}, {}, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        c.state.addChordTrack();
                        return list (c.state);
                    } });

    registry.add ({ "chordtrack.remove", "Removes the chord track and all its chords.",
                    {}, {}, Attribute::needsProject | Attribute::mutating | Attribute::destructive,
                    [] (Context& c) -> std::optional<juce::String>
                    {
                        const auto count = c.state.chordTrack() ? (int) c.state.chordTrack()->chords.size() : 0;
                        return "Removing the chord track deletes its " + juce::String (count) + " chord(s). This cannot be undone.";
                    },
                    [] (Context& c) -> juce::var
                    {
                        if (! c.state.chordTrack())
                            throw noTrack();
                        c.state.removeChordTrack();
                        return obj ({ { "removed", true } });
                    } });

    registry.add ({ "chord.list", "Lists the chords in time order: number, ID, name, start, length in quarter-note beats and end.",
                    {}, {}, Attribute::needsProject | Attribute::core, {},
                    [] (Context& c) -> juce::var { return list (c.state); } });

    registry.add ({ "chord.add",
                    "Writes chord names on the chord track (added first if there is none). Give one chord (at, name, length) or several in 'chords'. A chord takes its span: chords it covers are removed and chords it overlaps are shortened. All of it is one Undo step.",
                    Schema::properties ({ { "at", Schema::position() },
                                          { "name", Schema::string ("Chord name, e.g. \"Am7\", \"G/B\".") },
                                          { "length", lengthSchema() },
                                          { "chords", obj ({ { "type", "array" },
                                                             { "description", juce::String::fromUTF8 ("Several chords: [{\"at\": \"1:1:0\", \"name\": \"C\", \"length\": 4}, \xe2\x80\xa6].") },
                                                             { "items", obj ({ { "type", "object" } }) } }) } }),
                    {}, Attribute::needsProject | Attribute::mutating | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        juce::Array<juce::var> specs;
                        const bool listed = c.params.has ("chords");
                        if (auto array = c.params.array ("chords"))
                        {
                            for (int index = 0; index < array->size(); ++index)
                            {
                                if (array->getReference (index).getDynamicObject() == nullptr)
                                    throw ControlError::invalid ("chords[" + juce::String (index) + "]", "an object");
                                specs.add (array->getReference (index));
                            }
                        }
                        else
                        {
                            specs.add (c.params.all());
                        }
                        if (specs.isEmpty())
                            throw ControlError::missing ("chords");
                        // Checked before anything changes.
                        struct Parsed { double start, length; juce::String name; };
                        std::vector<Parsed> parsed;
                        for (int index = 0; index < specs.size(); ++index)
                        {
                            const auto field = specs.size() > 1 || listed ? "chords[" + juce::String (index) + "]." : juce::String();
                            const Params params (specs.getReference (index));
                            if (! params.has ("at"))
                                throw ControlError::missing (field + "at");
                            const double start = beatOf (params.raw ("at"), state, field + "at");
                            const auto name = params.string ("name").value_or (juce::String()).trim();
                            if (name.isEmpty())
                                throw ControlError::missing (field + "name");
                            const double length = params.has ("length") ? lengthBeatsOf (params.raw ("length"), field + "length")
                                                                        : state.chordBarBeats();
                            if (! (length > 0))
                                throw ControlError::invalid (field + "length", "longer than 0");
                            parsed.push_back ({ start, length, name });
                        }
                        state.addChordTrack();
                        edit (state, [&]
                        {
                            for (const auto& p : parsed)
                                state.placeChord (p.start, p.length, p.name);
                        });
                        return list (state);
                    } });

    registry.add ({ "chord.set",
                    "Changes a chord's name, start and / or length. A chord moved over others takes its span (they are removed or shortened).",
                    Schema::properties ({ { "chord", chordRef() }, { "name", Schema::string ("New chord name.") },
                                          { "at", Schema::position() }, { "length", lengthSchema() } }),
                    { "chord" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        if (! state.chordTrack())
                            throw noTrack();
                        auto chord = findChord (c.params.raw ("chord"), state.chordTrack()->chords);
                        if (auto name = c.params.string ("name"))
                        {
                            if (name->trim().isEmpty())
                                throw ControlError::invalid ("name", "not empty");
                            chord.name = name->trim();
                        }
                        if (c.params.has ("at"))
                            chord.startBeat = beatOf (c.params.raw ("at"), state, "at");
                        if (c.params.has ("length"))
                            chord.lengthBeats = lengthBeatsOf (c.params.raw ("length"), "length");
                        edit (state, [&]
                        {
                            auto& chords = state.document().chordTrack->chords;
                            auto updated = ChordTrack::cleared (chords, chord);
                            updated.push_back (chord);
                            ChordTrack::sortByStart (updated);
                            chords = std::move (updated);
                        });
                        return list (state);
                    } });

    registry.add ({ "chord.delete", "Deletes chords (an Undo step). Give 'chord' for one, 'chords' for several, or 'all': true.",
                    Schema::properties ({ { "chord", chordRef() },
                                          { "chords", obj ({ { "type", "array" }, { "description", "Chord IDs or numbers." }, { "items", chordRef() } }) },
                                          { "all", Schema::boolean ("Every chord.") } }),
                    {}, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        if (! state.chordTrack())
                            throw noTrack();
                        const auto& chords = state.chordTrack()->chords;
                        std::set<juce::String> ids;
                        if (c.params.boolean ("all").value_or (false))
                        {
                            for (const auto& chord : chords)
                                ids.insert (chord.id);
                        }
                        else
                        {
                            auto refs = c.params.array ("chords").value_or (juce::Array<juce::var>());
                            if (c.params.has ("chord"))
                                refs.add (c.params.raw ("chord"));
                            if (refs.isEmpty())
                                throw ControlError::missing ("chord");
                            for (const auto& ref : refs)
                                ids.insert (findChord (ref, chords).id);
                        }
                        state.deleteChords (ids);
                        return list (state);
                    } });
}
} // namespace mydaw::control
