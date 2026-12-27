// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The takes of an audio track (TakeCommands.swift; docs/AI_CONTROL_PLAN
// §5.16). A take is given as "track" and "take", its number. Copying to the
// track is one Undo step; the rest is not in Undo, as in the UI.

#include "CommandHelpers.h"

#include "../Models/Takes.h"

namespace mydaw::control
{
namespace
{
juce::var takeNumberSchema()
{
    return Schema::integer ("Take number, as shown in its header (1 = TAKE 01).");
}

juce::var trackAndTake()
{
    return Schema::properties ({ { "track", Schema::track() }, { "take", takeNumberSchema() } });
}

juce::var takeAndValue()
{
    return Schema::properties ({ { "track", Schema::track() }, { "take", takeNumberSchema() },
                                 { "value", Schema::boolean ("On (true) or off (false).") } });
}

juce::var takeJSON (const TrackDocument& take, ProjectState& state)
{
    auto clips = arr();
    for (const auto& c : take.clips)
        append (clips, clipJSON (c, take, state));
    return obj ({ { "take", Takes::number (take) }, { "recordArmed", take.isRecordArmed },
                  { "solo", take.isSoloed }, { "clips", clips } });
}

juce::var takesJSON (const TrackDocument& t, ProjectState& state)
{
    const auto indices = Takes::indicesOf (state.document(), t.id);
    auto takes = arr();
    for (const auto i : indices)
        append (takes, takeJSON (state.document().tracks[i], state));
    return obj ({ { "track", t.name }, { "trackID", t.id }, { "takeMode", ! indices.empty() },
                  { "shown", t.areTakesShown }, { "takes", takes } });
}

/** Takes come and go only while stopped, and not while a recording is being finished. */
void requireTakesCanChange (ProjectState& state)
{
    if (! state.canChangeTakes())
        throw ControlError (ControlError::Reason::recording, "Takes cannot be changed until the recording is finished.", {},
                            "Wait a moment and try again.");
}
} // namespace

void registerTakeCommands (CommandRegistry& registry)
{
    registry.add ({ "take.list", "The takes of an audio track (or of every track in take mode) with number, R, S and clips.",
                    Schema::properties ({ { "track", Schema::track() } }),
                    {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        auto tracks = arr();
                        if (c.params.has ("track"))
                            append (tracks, takesJSON (audioTrack (c.params.raw ("track"), state, "track"), state));
                        else
                            for (const auto& t : state.document().tracks)
                                if (state.hasTakes (t.id))
                                    append (tracks, takesJSON (t, state));
                        return obj ({ { "tracks", tracks } });
                    } });

    registry.add ({ "take.enable",
                    "Turns an audio track's take mode on: it gets takes 1 and 2, its clips move to take 1 and the track becomes empty. Cannot be turned off again.",
                    Schema::properties ({ { "track", Schema::track() } }),
                    { "track" }, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly | Attribute::destructive,
                    [] (Context& c) -> std::optional<juce::String>
                    {
                        const TrackDocument* t = nullptr;
                        try { t = &References::track (c.params, c.state); }
                        catch (const ControlError&) { return juce::String ("Take mode cannot be turned off again."); }
                        // Nothing to lose: the handler answers.
                        if (t->kind != "audio" || c.state.hasTakes (t->id))
                            return std::nullopt;
                        return "Take mode of \"" + t->name + "\" cannot be turned off again. Its clips move to take 1, and MyDAW's Undo history is cleared.";
                    },
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& t = audioTrack (c.params.raw ("track"), state, "track");
                        const auto id = t.id;
                        if (state.hasTakes (id))
                            throw ControlError (ControlError::Reason::invalidParams, "Track \"" + t.name + "\" is already in take mode.", "track");
                        requireTakesCanChange (state);
                        const auto current = state.document().selectedTrackId;
                        state.turnOnTakeMode (id);
                        state.document().selectedTrackId = current;
                        state.sendChangeMessage();
                        return takesJSON (*state.track (id), state);
                    } });

    registry.add ({ "take.add", "Adds an empty take to a track in take mode (the next number, at most 99). Returns it.",
                    Schema::properties ({ { "track", Schema::track() } }),
                    { "track" }, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& t = audioTrack (c.params.raw ("track"), state, "track");
                        const auto id = t.id;
                        if (! state.hasTakes (id))
                            throw ControlError (ControlError::Reason::invalidParams, "Track \"" + t.name + "\" is not in take mode.", "track",
                                                "take.enable turns it on.");
                        requireTakesCanChange (state);
                        std::set<juce::String> before;
                        for (const auto i : Takes::indicesOf (state.document(), id))
                            before.insert (state.document().tracks[i].id);
                        state.addTake (id);
                        for (const auto i : Takes::indicesOf (state.document(), id))
                            if (before.count (state.document().tracks[i].id) == 0)
                                return takeJSON (state.document().tracks[i], state);
                        throw ControlError (ControlError::Reason::invalidParams,
                                            "The track already has " + juce::String (Takes::maximumNumber) + " takes.", "track");
                    } });

    registry.add ({ "take.delete", "Deletes a take with its clips (the last take stays; the others keep their numbers).",
                    trackAndTake(), { "track", "take" },
                    Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly | Attribute::destructive,
                    [] (Context& c) -> std::optional<juce::String>
                    {
                        juce::String name ("the take");
                        try { name = Takes::recordingName (c.state.document(), References::take (c.params, c.state)); }
                        catch (const ControlError&) {}
                        return "Deleting \"" + name + "\" removes the take and its clips. This cannot be undone.";
                    },
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& take = References::take (c.params, state);
                        requireTakesCanChange (state);
                        if (! state.canDeleteTake (take.id))
                            throw ControlError (ControlError::Reason::invalidParams, "The last take of a track cannot be deleted.", "take");
                        const auto number = Takes::number (take);
                        const auto parentID = *take.parentTrackID;
                        state.deleteTake (juce::String (take.id));
                        auto numbers = arr();
                        for (const auto i : Takes::indicesOf (state.document(), parentID))
                            append (numbers, Takes::number (state.document().tracks[i]));
                        return obj ({ { "deleted", number }, { "track", state.track (parentID)->name }, { "takes", numbers } });
                    } });

    registry.add ({ "take.set_record_arm",
                    "Turns a take's R on or off. One take per track: turning one on turns the others off. Recording on the track goes to that take. Not while recording.",
                    takeAndValue(), { "track", "take", "value" }, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& take = References::take (c.params, state);
                        if (state.isRecordingLocked())
                            throw ControlError (ControlError::Reason::recording, "Not while recording.");
                        const auto id = take.id;
                        if (take.isRecordArmed != requiredBool (c.params, "value"))
                            state.toggleTakeRecordArm (id);
                        return takeJSON (*state.track (id), state);
                    } });

    registry.add ({ "take.set_solo",
                    "Turns a take's S on or off. One take per track: it plays instead of the track's own clips, through the track's plug-ins and fader, and is what an export contains. Works during playback. The takes are shown if they were hidden (hiding them turns S off). Not saved with the project.",
                    takeAndValue(), { "track", "take", "value" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& take = References::take (c.params, state);
                        const auto id = take.id;
                        const bool value = requiredBool (c.params, "value");
                        if (take.isSoloed != value)
                        {
                            const auto& parent = *state.track (*take.parentTrackID);
                            if (value && ! state.isTrackVisible (parent))
                                throw ControlError (ControlError::Reason::invalidParams,
                                                    "Track \"" + parent.name + "\" is hidden in a closed folder, where a take cannot be soloed.",
                                                    "track", "Open the folder with folder.set.");
                            if (value && ! parent.areTakesShown)
                                state.toggleTakesShown (juce::String (parent.id));
                            state.toggleTakeSolo (id);
                        }
                        return takeJSON (*state.track (id), state);
                    } });

    registry.add ({ "take.copy_to_track",
                    "Copies a time range of a take to its track, at the same time, as one new clip on top of the clips there (it replaces what is heard in the range, silence included). It sounds as the take does there (gain, fades, overlaps) and is independent of the take. One Undo step. Returns the new clip. It is heard once no take of the track is soloed.",
                    Schema::properties ({ { "track", Schema::track() }, { "take", takeNumberSchema() },
                                          { "start", Schema::position() }, { "end", Schema::position() } }),
                    { "track", "take", "start", "end" }, Attribute::needsProject | Attribute::mutating | Attribute::longRunning, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto& take = References::take (c.params, state);
                        const auto start = Units::position (c.params, "start", state);
                        const auto end = Units::position (c.params, "end", state);
                        if (! start)
                            throw ControlError::missing ("start");
                        if (! end)
                            throw ControlError::missing ("end");
                        if (*end - *start < 0.02)
                            throw ControlError::invalid ("end", "at least 20 ms after 'start'");
                        if (! Takes::hasSound (take, *start, *end))
                            throw ControlError (ControlError::Reason::invalidParams,
                                                "Take " + juce::String (Takes::number (take)) + " has no unmuted clip in this range.", {},
                                                "take.list shows its clips.");
                        const auto parentID = *take.parentTrackID;
                        juce::String clipID;
                        const auto result = state.copyToTrack (juce::String (take.id), *start, *end, clipID);
                        if (result.failed())
                            throw ControlError (ControlError::Reason::internalError, "The range could not be copied: " + result.getErrorMessage());
                        return clipJSON (*state.clip (parentID, clipID), *state.track (parentID), state);
                    } });
}
} // namespace mydaw::control
