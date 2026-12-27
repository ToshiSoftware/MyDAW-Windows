// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Audio clips, time ranges and Undo (ClipCommands.swift; docs/AI_CONTROL_PLAN
// §5.5, §5.11). Every clip edit is one step in MyDAW's Undo, as in the UI;
// none changes the user's selection.

#include "CommandHelpers.h"

#include "../Models/ClipEditing.h"
#include "../Models/ClipLayering.h"
#include "../Models/Takes.h"

namespace mydaw::control
{
void notRecording (ProjectState& state)
{
    if (state.engine().isRecording() || state.engine().isRecordPass())
        throw ControlError (ControlError::Reason::recording, "Not possible while recording.", {}, "Stop first (transport.stop).");
}

juce::var anyValue (const juce::String& description, const juce::StringArray& types)
{
    auto list = arr();
    for (const auto& type : types)
        append (list, obj ({ { "type", type } }));
    return obj ({ { "description", description }, { "anyOf", list } });
}

juce::var clipSchema()
{
    return anyValue ("Clip ID (from clip.list), or its number on 'track' (from 1, as clip.list gives it).", { "string", "integer" });
}

juce::var takeSchema()
{
    return Schema::integer ("Take number, with 'track': the clip number is then in that take. (A clip ID finds clips in takes by itself.)");
}

TrackDocument& audioTrack (const juce::var& value, ProjectState& state, const juce::String& field)
{
    auto& t = References::track (value, state, field);
    if (t.kind != "audio")
        throw ControlError::invalid (field, "an audio track (\"" + t.name + "\" is not one)");
    return t;
}

/** A clip number from a var (a whole number, or a string of one). */
static std::optional<juce::int64> clipNumber (const juce::var& value)
{
    if (Params::isNumber (value))
    {
        const double number = value;
        if (std::round (number) == number)
            return (juce::int64) number;
        return std::nullopt;
    }
    if (value.isString())
    {
        const auto text = value.toString().trim();
        if (text.isNotEmpty() && text.containsOnly ("-0123456789"))
            return text.getLargeIntValue();
    }
    return std::nullopt;
}

std::pair<juce::String, juce::String> audioClipRef (const Params& params, ProjectState& state, const juce::String& key)
{
    const auto value = params.raw (key);
    if (value.isVoid())
        throw ControlError::missing (key);
    if (value.isString() && References::isUUID (value.toString()))
    {
        const auto text = value.toString();
        for (const auto& t : state.document().tracks)
            for (const auto& c : t.clips)
                if (c.id.equalsIgnoreCase (text))
                    return { t.id, c.id };
        throw ControlError (ControlError::Reason::notFound, "No audio clip has ID " + text + ".", key, "List clips with clip.list.");
    }
    const auto number = clipNumber (value);
    if (! number)
        throw ControlError::invalid (key, "a clip ID or a clip number with 'track'");
    if (! params.has ("track"))
        throw ControlError::invalid (key, "a clip ID, or a number together with 'track'");
    auto& t = params.has ("take") ? References::take (params, state) : References::track (params, state);
    if (*number < 1 || *number > (juce::int64) t.clips.size())
        throw ControlError (ControlError::Reason::notFound, juce::String (Takes::isTake (t) ? "Take" : "Track") + " \""
                                                                + Takes::recordingName (state.document(), t) + "\" has no clip " + juce::String (*number)
                                                                + " (it has " + juce::String ((int) t.clips.size()) + ").", key);
    return { t.id, t.clips[(size_t) *number - 1].id };
}

juce::var clipJSON (const ClipDocument& clip, const TrackDocument& t, ProjectState& state)
{
    auto entry = StateSerializer::audioClip (clip, indexOfID (t.clips, clip.id) + 1, state);
    // A clip in a take is named by its track and the take's number.
    const auto* parent = Takes::parentOf (std::as_const (state).document(), t);
    set (entry, "track", parent != nullptr ? parent->name : t.name);
    set (entry, "trackID", parent != nullptr ? parent->id : t.id);
    if (Takes::isTake (t))
        set (entry, "take", Takes::number (t));
    return entry;
}

namespace
{
juce::var toTakeSchema()
{
    return Schema::integer ("Destination take number (of to_track, or of the clip's own track). From a take, to_track alone puts the clip on the track itself.");
}

/** Where a clip command puts a clip: 'to_track' and / or 'to_take' (a take of
    'to_track', or of the clip's own track). nullopt when neither is given. */
std::optional<juce::String> destinationOf (const Params& params, const juce::String& sourceID, ProjectState& state)
{
    TrackDocument* target = nullptr;
    if (params.has ("to_track"))
        target = &audioTrack (params.raw ("to_track"), state, "to_track");
    if (params.has ("to_take"))
    {
        if (target == nullptr)
        {
            target = state.track (sourceID);
            if (auto* parent = Takes::parentOf (state.document(), *target))
                target = parent;
        }
        target = &References::take (params, "to_take", *target, state);
    }
    return target != nullptr ? std::optional<juce::String> (target->id) : std::nullopt;
}

std::optional<FadeCurve> curve (const Params& params, const juce::String& key)
{
    const auto value = params.raw (key);
    if (value.isVoid())
        return std::nullopt;
    if (value.isString())
    {
        const auto text = value.toString();
        if (text == "auto")
            return FadeCurve { FadeCurve::Kind::automatic, 0.5 };
        if (text == "equal_power")
            return FadeCurve { FadeCurve::Kind::equalPower, 0.5 };
        if (text == "linear")
            return FadeCurve { FadeCurve::Kind::bend, 0.5 };
    }
    if (Params::isNumber (value))
    {
        const double midpoint = value;
        if (midpoint < 0.05 || midpoint > 0.95)
            throw ControlError::invalid (key, "a midpoint from 0.05 to 0.95");
        return FadeCurve { FadeCurve::Kind::bend, midpoint };
    }
    throw ControlError::invalid (key, juce::String::fromUTF8 ("\"auto\", \"equal_power\", \"linear\" or a midpoint gain 0.05\xe2\x80\xa6" "0.95"));
}

/** Positions from a single value or an array. */
std::vector<double> positions (const Params& params, const juce::String& key, ProjectState& state)
{
    const auto value = params.raw (key);
    if (value.isVoid())
        throw ControlError::missing (key);
    juce::Array<juce::var> values;
    if (value.isArray())
        values = *value.getArray();
    else
        values.add (value);
    if (values.isEmpty())
        throw ControlError::invalid (key, "one position or a list of them");
    std::vector<double> result;
    for (const auto& item : values)
        result.push_back (Units::secondsFrom (item, state, key));
    return result;
}

ClipDocument& clipOf (ProjectState& state, const std::pair<juce::String, juce::String>& ref)
{
    auto* c = state.clip (ref.first, ref.second);
    if (c == nullptr)
        throw ControlError (ControlError::Reason::notFound, "The clip is gone.");
    return *c;
}

juce::var trackClipsJSON (const TrackDocument& t, ProjectState& state, bool withID)
{
    auto clips = arr();
    for (const auto& c : t.clips)
        append (clips, clipJSON (c, t, state));
    auto entry = obj ({ { "track", Takes::recordingName (state.document(), t) }, { "clips", clips } });
    if (withID)
        set (entry, "trackID", t.id);
    return entry;
}

bool clipFileExists (ProjectState& state, const ClipDocument& c)
{
    const auto folder = state.isProjectOpen() ? state.projectFolder() : juce::File();
    return ProjectState::resolvePath (c.filePath, folder).existsAsFile();
}

Command rangeCommand (const juce::String& name, const juce::String& summary,
                      std::function<void (std::vector<ClipDocument>&, double, double)> operation)
{
    return { name, summary,
             Schema::properties ({
                 { "start", Schema::position() },
                 { "end", Schema::position() },
                 { "tracks", obj ({ { "type", "array" },
                                    { "description", "Audio tracks (ID, number or name). Default: every audio track." },
                                    { "items", obj ({ { "anyOf", arr ({ obj ({ { "type", "string" } }), obj ({ { "type", "integer" } }) }) } }) } }) },
                 { "take", Schema::integer ("Take number: works in this take of the one track given in 'tracks' instead.") } }),
             { "start", "end" }, Attribute::needsProject | Attribute::mutating, {},
             [operation] (Context& c) -> juce::var
             {
                 auto& state = c.state;
                 notRecording (state);
                 const auto start = Units::position (c.params, "start", state);
                 const auto end = Units::position (c.params, "end", state);
                 if (! start || ! end)
                     throw ControlError::missing ("start");
                 if (*end - *start < 0.001)
                     throw ControlError::invalid ("end", "after 'start'");
                 std::vector<juce::String> trackIDs;
                 if (auto list = c.params.array ("tracks"))
                 {
                     for (const auto& item : *list)
                         trackIDs.push_back (audioTrack (item, state, "tracks").id);
                 }
                 else
                 {
                     for (const auto& t : state.document().tracks)
                         if (t.kind == "audio")
                             trackIDs.push_back (t.id);
                 }
                 if (c.params.has ("take"))
                 {
                     if (! c.params.has ("tracks") || trackIDs.size() != 1)
                         throw ControlError::invalid ("tracks", "exactly one track together with 'take'");
                     trackIDs = { References::take (c.params, "take", *state.track (trackIDs.front()), state).id };
                 }
                 {
                     EditStep step (state);
                     for (const auto& id : trackIDs)
                         if (auto* t = state.track (id))
                             operation (t->clips, *start, *end);
                 }
                 auto tracks = arr();
                 for (const auto& id : trackIDs)
                     if (auto* t = state.track (id))
                         append (tracks, trackClipsJSON (*t, state, false));
                 return obj ({ { "tracks", tracks } });
             } };
}

juce::var historyJSON (ProjectState& state)
{
    return obj ({ { "canUndo", state.canUndo() }, { "canRedo", state.canRedo() } });
}
} // namespace

void registerClipCommands (CommandRegistry& registry)
{
    registry.add ({ "clip.list",
                    "The audio clips of a track (or of every audio track); those in takes are listed by take.list: ID, number, start / end, length, gain, fades, mute, file. Numbers are layer order (later ones lie on top).",
                    Schema::properties ({ { "track", Schema::track() } }),
                    {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        auto tracks = arr();
                        if (c.params.has ("track"))
                            append (tracks, trackClipsJSON (References::track (c.params, state), state, true));
                        else
                            for (const auto& t : state.document().tracks)
                                if (t.kind == "audio")
                                    append (tracks, trackClipsJSON (t, state, true));
                        return obj ({ { "tracks", tracks } });
                    } });

    registry.add ({ "clip.import_audio",
                    juce::String::fromUTF8 ("Places an audio file (WAV, AIFF, \xe2\x80\xa6) on an audio track at a position (default: the playhead). The file is copied into the project's Recordings folder (converted to 24-bit WAV at the project rate if needed), so the original may be removed afterwards. One Undo step. Returns the new clip."),
                    Schema::properties ({ { "path", Schema::string ("Absolute path of the audio file.") },
                                          { "track", Schema::track() },
                                          { "take", Schema::integer ("Take number, to place the file in a take of the track.") },
                                          { "at", Schema::position() } }),
                    { "path", "track" },
                    Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly | Attribute::longRunning | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        auto path = c.params.requiredString ("path");
                        if (path.startsWith ("~"))
                            path = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName() + path.substring (1);
                        if (! juce::File::isAbsolutePath (path) || ! juce::File (path).existsAsFile())
                            throw ControlError (ControlError::Reason::notFound, "No file at " + path + ".", "path");
                        auto* target = &audioTrack (c.params.raw ("track"), state, "track");
                        if (c.params.has ("take"))
                            target = &References::take (c.params, "take", *target, state);
                        const auto trackID = target->id;
                        const double at = Units::position (c.params, "at", state).value_or (state.currentTime());
                        juce::String clipID;
                        const auto result = state.importAudioClip (juce::File (path), trackID, at, clipID);
                        if (result.failed())
                            throw ControlError (ControlError::Reason::invalidParams, "Could not read the audio file: " + result.getErrorMessage(), "path");
                        return clipJSON (clipOf (state, { trackID, clipID }), *state.track (trackID), state);
                    } });

    registry.add ({ "clip.move", "Moves a clip to a position and/or to another audio track or take.",
                    Schema::properties ({ { "clip", clipSchema() }, { "track", Schema::track() }, { "take", takeSchema() },
                                          { "to", Schema::position() },
                                          { "to_track", Schema::string ("Destination audio track (ID, number or name).") },
                                          { "to_take", toTakeSchema() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        auto ref = audioClipRef (c.params, state);
                        const auto to = Units::position (c.params, "to", state);
                        const auto destination = destinationOf (c.params, ref.first, state);
                        if (! to && ! destination)
                            throw ControlError::missing ("to");
                        {
                            EditStep step (state);
                            if (destination && *destination != ref.first)
                            {
                                auto& from = state.track (ref.first)->clips;
                                const int index = indexOfID (from, ref.second);
                                auto moved = from[(size_t) index];
                                from.erase (from.begin() + index);
                                Takes::updateSourceTake (moved, *state.track (ref.first), *state.track (*destination));
                                state.track (*destination)->clips.push_back (moved);
                                ref.first = *destination;
                            }
                            if (to)
                                clipOf (state, ref).startTime = std::max (0.0, *to);
                        }
                        return clipJSON (clipOf (state, ref), *state.track (ref.first), state);
                    } });

    registry.add ({ "clip.trim",
                    "Moves a clip's start and/or end edge (the audio stays in place on the timeline; edges cannot go past the recorded audio).",
                    Schema::properties ({ { "clip", clipSchema() }, { "track", Schema::track() }, { "take", takeSchema() },
                                          { "start", Schema::position() }, { "end", Schema::position() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = audioClipRef (c.params, state);
                        const auto clip = clipOf (state, ref);
                        const double newStart = Units::position (c.params, "start", state).value_or (clip.startTime);
                        const double newEnd = Units::position (c.params, "end", state).value_or (clip.startTime + clip.duration);
                        // Where the file's audio lies on the timeline.
                        const double fileStart = clip.startTime - clip.sourceStartTime;
                        const double fileEnd = fileStart + std::max (clip.originalDuration, clip.sourceStartTime + clip.duration);
                        if (newStart < fileStart - 0.0005)
                            throw ControlError::invalid ("start", "at or after " + Units::bbtText (Units::ticksOfSeconds (std::max (0.0, fileStart), state), state)
                                                                      + " (the audio begins there)");
                        if (newEnd > fileEnd + 0.0005)
                            throw ControlError::invalid ("end", "at or before " + Units::bbtText (Units::ticksOfSeconds (fileEnd, state), state)
                                                                    + " (the audio ends there)");
                        if (newEnd - newStart < 0.02)
                            throw ControlError::invalid ("end", "at least 20 ms after the start");
                        {
                            EditStep step (state);
                            auto& target = clipOf (state, ref);
                            const double fadeIn = target.fadeInDuration, fadeOut = target.fadeOutDuration;
                            ClipEdit::setTrim (target, newStart, std::max (0.0, newStart - fileStart), std::min (newEnd, fileEnd) - newStart);
                            ClipEdit::setFadeIn (target, fadeIn);
                            ClipEdit::setFadeOut (target, fadeOut);
                        }
                        return clipJSON (clipOf (state, ref), *state.track (ref.first), state);
                    } });

    registry.add ({ "clip.split", "Splits a clip at one or more positions inside it. Returns the pieces.",
                    Schema::properties ({ { "clip", clipSchema() }, { "track", Schema::track() }, { "take", takeSchema() },
                                          { "at", anyValue ("A position or a list of positions.", { "string", "number", "object", "array" }) } }),
                    { "clip", "at" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = audioClipRef (c.params, state);
                        auto times = positions (c.params, "at", state);
                        const auto clip = clipOf (state, ref);
                        const double start = clip.startTime, end = clip.startTime + clip.duration;
                        for (double time : times)
                            if (! (time - start > 0.02 && end - time > 0.02))
                                throw ControlError::invalid ("at", "inside the clip (between its start and end, at least 20 ms from each)");
                        std::set<juce::String> before;
                        for (const auto& existing : state.track (ref.first)->clips)
                            before.insert (existing.id);
                        std::sort (times.begin(), times.end(), std::greater<double>());
                        times.erase (std::unique (times.begin(), times.end()), times.end());
                        {
                            EditStep step (state);
                            // From the right: the left part keeps the clip's ID.
                            for (double time : times)
                                ClipEdit::splitClip (state.track (ref.first)->clips, ref.second, time);
                        }
                        auto& t = *state.track (ref.first);
                        std::vector<const ClipDocument*> pieces;
                        for (const auto& piece : t.clips)
                            if (piece.id == ref.second || before.count (piece.id) == 0)
                                pieces.push_back (&piece);
                        std::sort (pieces.begin(), pieces.end(), [] (auto* a, auto* b) { return a->startTime < b->startTime; });
                        auto list = arr();
                        for (auto* piece : pieces)
                            append (list, clipJSON (*piece, t, state));
                        return obj ({ { "pieces", list } });
                    } });

    registry.add ({ "clip.delete", "Removes a clip (its file stays in Recordings, so Undo brings it back).",
                    Schema::properties ({ { "clip", clipSchema() }, { "track", Schema::track() }, { "take", takeSchema() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = audioClipRef (c.params, state);
                        const auto name = state.track (ref.first)->name;
                        {
                            EditStep step (state);
                            auto& clips = state.track (ref.first)->clips;
                            clips.erase (clips.begin() + indexOfID (clips, ref.second));
                        }
                        return obj ({ { "deleted", ref.second }, { "track", name } });
                    } });

    registry.add ({ "clip.bring_to_top",
                    "Puts a clip on top of all others on its track. Where clips overlap only the top one plays, and the crossfade lies at the top clip's edges. New seams without a fade get 10 ms. Clip numbers on the track change (they are layer order).",
                    Schema::properties ({ { "clip", clipSchema() }, { "track", Schema::track() }, { "take", takeSchema() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = audioClipRef (c.params, state);
                        {
                            EditStep step (state);
                            ClipLayering::raiseClips (state.track (ref.first)->clips, { ref.second }, ref.second);
                        }
                        return clipJSON (clipOf (state, ref), *state.track (ref.first), state);
                    } });

    registry.add ({ "clip.duplicate",
                    "Copies a clip to a position (default: right after it) and optionally another audio track or take. Returns the copy.",
                    Schema::properties ({ { "clip", clipSchema() }, { "track", Schema::track() }, { "take", takeSchema() },
                                          { "at", Schema::position() },
                                          { "to_track", Schema::string ("Destination audio track (ID, number or name).") },
                                          { "to_take", toTakeSchema() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = audioClipRef (c.params, state);
                        const auto clip = clipOf (state, ref);
                        const double at = Units::position (c.params, "at", state).value_or (clip.startTime + clip.duration);
                        const auto destination = destinationOf (c.params, ref.first, state).value_or (ref.first);
                        auto copy = ClipEdit::duplicate (clip, at);
                        Takes::updateSourceTake (copy, *state.track (ref.first), *state.track (destination));
                        {
                            EditStep step (state);
                            state.track (destination)->clips.push_back (copy);
                        }
                        return clipJSON (clipOf (state, { destination, copy.id }), *state.track (destination), state);
                    } });

    registry.add ({ "clip.set",
                    juce::String::fromUTF8 ("Changes a clip's gain (dB, \"-inf\" silent, up to +36), fade-in / fade-out length (seconds) and curve (\"auto\", \"equal_power\", \"linear\" or a midpoint gain 0.05\xe2\x80\x93" "0.95), or mute."),
                    Schema::properties ({ { "clip", clipSchema() }, { "track", Schema::track() }, { "take", takeSchema() },
                                          { "gain_db", Schema::number ("Clip gain in dB, or \"-inf\".") },
                                          { "fade_in_sec", Schema::number ("Fade-in length in seconds.") },
                                          { "fade_out_sec", Schema::number ("Fade-out length in seconds.") },
                                          { "fade_in_curve", anyValue (juce::String::fromUTF8 ("auto, equal_power, linear, or a midpoint gain 0.05\xe2\x80\xa6" "0.95."), { "string", "number" }) },
                                          { "fade_out_curve", anyValue (juce::String::fromUTF8 ("auto, equal_power, linear, or a midpoint gain 0.05\xe2\x80\xa6" "0.95."), { "string", "number" }) },
                                          { "mute", Schema::boolean ("Mute the clip.") } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        notRecording (state);
                        const auto ref = audioClipRef (params, state);
                        const auto clip = clipOf (state, ref);
                        const auto gain = Units::decibels (params, "gain_db");
                        const auto fadeIn = params.number ("fade_in_sec");
                        const auto fadeOut = params.number ("fade_out_sec");
                        for (const auto& [key, value] : { std::make_pair (juce::String ("fade_in_sec"), fadeIn),
                                                          std::make_pair (juce::String ("fade_out_sec"), fadeOut) })
                            if (value && (*value < 0 || *value > clip.duration))
                                throw ControlError::invalid (key, "from 0 to the clip's length (" + juce::String (clip.duration, 3) + " s)");
                        if (fadeIn && fadeOut && *fadeIn + *fadeOut > clip.duration)
                            throw ControlError::invalid ("fade_out_sec", "such that both fades fit in the clip");
                        const auto inCurve = curve (params, "fade_in_curve");
                        const auto outCurve = curve (params, "fade_out_curve");
                        const auto mute = params.boolean ("mute");
                        if (gain || fadeIn || fadeOut || inCurve || outCurve)
                        {
                            EditStep step (state);
                            auto& target = clipOf (state, ref);
                            if (gain)
                                ClipEdit::setGainDB (target, *gain);
                            if (fadeIn)
                                ClipEdit::setFadeIn (target, *fadeIn);
                            if (fadeOut)
                                ClipEdit::setFadeOut (target, *fadeOut);
                            if (inCurve)
                                target.fadeInCurve = *inCurve;
                            if (outCurve)
                                target.fadeOutCurve = *outCurve;
                        }
                        // As in the clip menu: muting is not an Undo step.
                        if (mute && clipOf (state, ref).isMuted != *mute)
                        {
                            clipOf (state, ref).isMuted = *mute;
                            state.syncEngine();
                            state.sendChangeMessage();
                        }
                        return clipJSON (clipOf (state, ref), *state.track (ref.first), state);
                    } });

    registry.add ({ "clip.normalize", "Sets a clip's gain so its loudest sample reaches 0 dBFS (the file is not changed).",
                    Schema::properties ({ { "clip", clipSchema() }, { "track", Schema::track() }, { "take", takeSchema() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating | Attribute::longRunning, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = audioClipRef (c.params, state);
                        if (! clipFileExists (state, clipOf (state, ref)))
                            throw ControlError (ControlError::Reason::notFound, "The clip's file is missing.");
                        {
                            EditStep step (state);
                            state.normalizeClip (clipOf (state, ref));
                        }
                        return clipJSON (clipOf (state, ref), *state.track (ref.first), state);
                    } });

    registry.add ({ "clip.reverse", "Reverses a clip's audio (written as a new file in Recordings; Undo goes back to the original).",
                    Schema::properties ({ { "clip", clipSchema() }, { "track", Schema::track() }, { "take", takeSchema() } }),
                    { "clip" }, Attribute::needsProject | Attribute::mutating | Attribute::longRunning, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto ref = audioClipRef (c.params, state);
                        if (! clipFileExists (state, clipOf (state, ref)))
                            throw ControlError (ControlError::Reason::notFound, "The clip's file is missing.");
                        juce::Result result = juce::Result::ok();
                        {
                            EditStep step (state);
                            result = state.reverseClip (ref.first, clipOf (state, ref));
                        }
                        if (result.failed())
                            throw ControlError (ControlError::Reason::internalError, "Could not reverse the clip: " + result.getErrorMessage());
                        return clipJSON (clipOf (state, ref), *state.track (ref.first), state);
                    } });

    registry.add (rangeCommand ("range.split", "Splits the audio clips at both edges of a time range.",
                                [] (std::vector<ClipDocument>& clips, double start, double end) { ClipEdit::splitAudio (clips, { start, end }); }));
    registry.add (rangeCommand ("range.delete", "Removes the audio inside a time range (leaving silence, nothing shifts).",
                                [] (std::vector<ClipDocument>& clips, double start, double end) { ClipEdit::removeAudio (clips, start, end); }));
    registry.add (rangeCommand ("range.crop", "Keeps only the audio inside a time range on the tracks.",
                                [] (std::vector<ClipDocument>& clips, double start, double end) { ClipEdit::cropAudio (clips, start, end); }));

    registry.add ({ "edit.can_undo",
                    "Whether Undo and Redo are possible. Undo covers clip, MIDI and automation edits, not track or mixer changes.",
                    {}, {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var { return historyJSON (c.state); } });

    registry.add ({ "edit.undo",
                    "Undoes the last clip, MIDI or automation edit (the user's or an external one), as Edit > Undo.",
                    {}, {}, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        if (! c.state.canUndo())
                            throw ControlError (ControlError::Reason::invalidParams, "There is nothing to undo.");
                        c.state.undo();
                        return historyJSON (c.state);
                    } });

    registry.add ({ "edit.redo", "Redoes the last undone edit.",
                    {}, {}, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly, {},
                    [] (Context& c) -> juce::var
                    {
                        if (! c.state.canRedo())
                            throw ControlError (ControlError::Reason::invalidParams, "There is nothing to redo.");
                        c.state.redo();
                        return historyJSON (c.state);
                    } });
}
} // namespace mydaw::control
