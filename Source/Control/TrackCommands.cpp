// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Tracks, folders, buses, FX channels, sends and the mixer
// (TrackCommands.swift; docs/AI_CONTROL_PLAN §5.3, §5.4, §5.8). None of these
// is in MyDAW's Undo history, as with the same operations in the UI.

#include "CommandHelpers.h"

#include "../Audio/PluginCatalog.h"
#include "../Models/MixerScale.h"

namespace mydaw::control
{
bool requiredBool (const Params& params, const juce::String& key)
{
    if (auto value = params.boolean (key))
        return *value;
    throw ControlError::missing (key);
}

namespace
{
/** A fader level in dB, at most +6 dB (the fader's top). */
std::optional<float> faderGain (const Params& params, const juce::String& key)
{
    const auto db = Units::decibels (params, key);
    if (! db)
        return std::nullopt;
    const double maximum = Units::decibels (MixerGain::maximum);
    if (*db > maximum + 0.001)
        throw ControlError::invalid (key, "at most +" + juce::String (maximum, 0) + " dB");
    return std::min (MixerGain::maximum, Units::gainOfDecibels (*db));
}

/** Pan from -100 (left) to +100 (right). */
std::optional<float> panValue (const Params& params, const juce::String& key)
{
    const auto value = params.number (key);
    if (! value)
        return std::nullopt;
    if (*value < -100 || *value > 100)
        throw ControlError::invalid (key, "from -100 (left) to 100 (right)");
    return (float) (*value / 100.0);
}

bool isMixerOnly (const TrackDocument& t) { return t.kind == "bus" || t.kind == "instrumentOutput"; }

juce::var trackJSON (const juce::String& id, ProjectState& state)
{
    auto* t = state.track (id);
    if (t == nullptr)
        return {};
    return StateSerializer::track (*t, References::arrangerIndex (*t, state), state, false);
}

juce::var folderJSON (const juce::String& id, ProjectState& state)
{
    auto* f = state.folder (id);
    if (f == nullptr)
        return {};
    const auto list = References::folders (state);
    int index = 0;
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i]->id == id)
            index = (int) i + 1;
    juce::StringArray names;
    for (const auto& trackID : state.trackIDsIn (id))
        if (auto* t = state.track (trackID))
            names.add (t->name);
    return obj ({ { "index", index }, { "id", f->id }, { "name", f->name }, { "open", f->isOpen },
                  { "mute", f->isMuted }, { "solo", f->isSoloed }, { "tracks", strings (names) } });
}

juce::var fxJSON (const juce::String& id, ProjectState& state)
{
    const auto& channels = state.document().fxChannels;
    const int index = indexOfID (channels, id);
    if (index < 0)
        return {};
    const auto& channel = channels[(size_t) index];
    return obj ({ { "index", index + 1 }, { "id", channel.id }, { "name", channel.name },
                  { "volumeDB", Units::decibels (channel.volume) }, { "pan", StateSerializer::pan (channel.pan) },
                  { "mute", channel.isMuted }, { "solo", channel.isSoloed },
                  { "inserts", StateSerializer::plugins (channel.plugins, false) } });
}

juce::var trackAndValue()
{
    return Schema::properties ({ { "track", Schema::track() }, { "value", Schema::boolean ("On (true) or off (false).") } });
}

juce::var peakJSON (const StereoPeak& peak)
{
    return obj ({ { "leftDB", Units::decibels (peak.left) }, { "rightDB", Units::decibels (peak.right) } });
}

void stoppedForInstruments (ProjectState& state, const juce::String& what)
{
    if (! state.canChangeInstrument())
        throw ControlError (ControlError::Reason::engineRunning, what + " only while stopped.", {}, "Stop first (transport.stop).");
}

const char* const colorDescription = "\"#RRGGBB\" or red, orange, yellow, green, cyan, blue, purple, pink, gray.";
} // namespace

void registerTrackCommands (CommandRegistry& registry)
{
    // track.* ----------------------------------------------------------------------

    registry.add ({ "track.list",
                    "The tracks in arranger order, with kind, level, pan, M/S, output, inserts and sends. Buses are listed separately.",
                    {}, {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto tracks = arr();
                        for (auto* t : References::arrangerTracks (c.state))
                            append (tracks, trackJSON (t->id, c.state));
                        auto buses = arr();
                        for (auto* b : c.state.buses())
                            append (buses, trackJSON (b->id, c.state));
                        return obj ({ { "tracks", tracks }, { "buses", buses } });
                    } });

    registry.add ({ "track.add",
                    "Adds an audio or instrument track (at the end unless 'before' or 'folder' is given). For an instrument track give 'instrument' (a name from plugin.list_available type \"instrument\"). Returns the new track. Not undoable.",
                    Schema::properties ({
                        { "kind", Schema::string ("audio (default) or instrument.", { "audio", "instrument" }) },
                        { "name", Schema::string ("Track name (default: Audio n / the instrument's name).") },
                        { "instrument", Schema::string ("Instrument plug-in name, for kind instrument.") },
                        { "channels", Schema::string ("mono or stereo (default), audio tracks.", { "mono", "stereo" }) },
                        { "before", Schema::track() },
                        { "folder", Schema::string ("Folder (ID, number or name) to put the track in, at its end.") },
                        { "color", Schema::string (colorDescription) } }),
                    {}, Attribute::needsProject | Attribute::mutating | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        const auto kind = params.string ("kind").value_or (params.has ("instrument") ? "instrument" : "audio");
                        if (kind != "audio" && kind != "instrument")
                            throw ControlError::invalid ("kind", "\"audio\" or \"instrument\"");
                        const bool instrumentTrack = kind == "instrument";
                        std::optional<TrackPluginDescriptor> instrument;
                        if (instrumentTrack)
                        {
                            stoppedForInstruments (state, "Instrument tracks are added");
                            if (auto name = params.string ("instrument"))
                                instrument = References::plugin (*name, state.pluginCatalog().instruments(), "instrument", "instrument");
                        }
                        const bool stereo = params.string ("channels").value_or ("stereo") != "mono";
                        juce::String before, folderID;
                        if (params.has ("before"))
                            before = References::track (params.raw ("before"), state, "before").id;
                        if (params.has ("folder"))
                            folderID = References::folder (params.raw ("folder"), state).id;
                        const auto color = Colors::color (params, "color");
                        const auto name = params.string ("name").value_or (juce::String());
                        const auto id = state.controlAddTrack (instrumentTrack, name, stereo, instrument, before, folderID);
                        if (color)
                            state.setTrackColor (id, *color);
                        return trackJSON (id, state);
                    } });

    registry.add ({ "track.delete", "Deletes a track (or bus) with its clips, plug-ins and sends.",
                    Schema::properties ({ { "track", Schema::track() } }),
                    { "track" }, Attribute::needsProject | Attribute::mutating | Attribute::destructive,
                    [] (Context& c) -> std::optional<juce::String>
                    {
                        juce::String name = "the track";
                        try { name = References::track (c.params, c.state).name; } catch (const ControlError&) {}
                        return "Deleting \"" + name + "\" removes its clips, plug-ins and sends. This cannot be undone.";
                    },
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& t = References::track (c.params, state);
                        if (state.isRecordingLocked() && t.isRecordArmed)
                            throw ControlError (ControlError::Reason::recording, "The track is being recorded.");
                        const auto name = t.name;
                        state.deleteTrack (t.id);
                        return obj ({ { "deleted", name } });
                    } });

    registry.add ({ "track.duplicate",
                    "Adds a copy of a track right below it, with its settings, clips, plug-ins and sends. Returns the copy.",
                    Schema::properties ({ { "track", Schema::track() } }),
                    { "track" }, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto id = c.state.controlDuplicateRow (References::track (c.params, c.state).id);
                        if (id.isEmpty() || c.state.track (id) == nullptr)
                            throw ControlError (ControlError::Reason::internalError, "The track could not be duplicated.");
                        return trackJSON (id, c.state);
                    } });

    registry.add ({ "track.move",
                    "Moves a track before another track, into a folder (at its end), or to the end. 'folder': null takes it out of its folder.",
                    Schema::properties ({ { "track", Schema::track() }, { "before", Schema::track() },
                                          { "folder", Schema::string ("Folder (ID, number or name), or null for none.") } }),
                    { "track" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        const auto& t = References::track (params, state);
                        if (isMixerOnly (t))
                            throw ControlError::invalid ("track", "an arranger track (not a bus)");
                        const auto id = t.id;
                        juce::String folderID = t.folderID.value_or (juce::String());
                        juce::String beforeRowID;
                        std::optional<juce::String> beforeFolder;
                        if (params.has ("before"))
                        {
                            const auto& before = References::track (params.raw ("before"), state, "before");
                            beforeRowID = before.id;
                            beforeFolder = before.folderID.value_or (juce::String());
                        }
                        auto* values = params.all().getDynamicObject();
                        if (values != nullptr && values->hasProperty ("folder"))
                        {
                            if (params.has ("folder"))
                            {
                                const auto& f = References::folder (params.raw ("folder"), state);
                                folderID = f.id;
                                if (! beforeFolder)
                                    beforeRowID = state.rowAfterFolder (f.id);
                            }
                            else
                            {
                                folderID = {};
                            }
                        }
                        else if (beforeFolder)
                        {
                            folderID = *beforeFolder;
                        }
                        state.moveTrack (id, beforeRowID, folderID);
                        return trackJSON (id, state);
                    } });

    registry.add ({ "track.set",
                    "Changes a track's name, color, channels (mono / stereo), input (hardware channel from 1) or output (\"MASTER\", a bus name, or for an instrument output its instrument track).",
                    Schema::properties ({ { "track", Schema::track() },
                                          { "name", Schema::string ("New name.") },
                                          { "color", Schema::string ("\"#RRGGBB\" or a color name.") },
                                          { "channels", Schema::string ("mono or stereo.", { "mono", "stereo" }) },
                                          { "input", Schema::integer ("Hardware input channel, from 1 (a stereo pair starts on an odd channel).") },
                                          { "output", Schema::string ("\"MASTER\" or a destination channel's name.") } }),
                    { "track" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        const auto id = References::track (params, state).id;
                        const auto kind = state.track (id)->kind;
                        const auto color = Colors::color (params, "color");
                        const auto name = params.string ("name");
                        if (name && name->trim().isEmpty())
                            throw ControlError::invalid ("name", "a non-empty name");
                        const auto channels = params.string ("channels");
                        const auto input = params.integer ("input");
                        const auto output = params.string ("output");
                        if (channels && kind != "audio")
                            throw ControlError::invalid ("channels", "only for audio tracks");
                        if (input && kind != "audio")
                            throw ControlError::invalid ("input", "only for audio tracks");
                        if (input && *input < 1)
                            throw ControlError::invalid ("input", "a channel from 1");
                        if (output && ! state.canChangeRouting())
                            throw ControlError (ControlError::Reason::engineRunning, "The output is changed only while stopped.", {},
                                                "Stop first (transport.stop).");
                        if (name)
                            state.renameTrack (id, name->trim());
                        if (color)
                            state.setTrackColor (id, *color);
                        if (channels)
                            state.setChannelMode (id, *channels != "mono");
                        if (input)
                            state.setInputChannel (id, (int) *input - 1);
                        if (output)
                        {
                            if (output->toUpperCase() == "MASTER")
                            {
                                state.setOutputDestination (id, std::nullopt);
                            }
                            else
                            {
                                const auto choices = state.outputDestinations (id);
                                const TrackDocument* destination = nullptr;
                                juce::StringArray names { "MASTER" };
                                for (auto* choice : choices)
                                {
                                    names.add (choice->name);
                                    if (destination == nullptr && (choice->name == *output || choice->id.equalsIgnoreCase (*output)))
                                        destination = choice;
                                }
                                if (destination == nullptr)
                                    throw ControlError (ControlError::Reason::notFound, "\"" + *output + "\" is not a possible output for this track.",
                                                        "output", {}, obj ({ { "choices", strings (names) } }));
                                state.setOutputDestination (id, destination->id);
                            }
                        }
                        return trackJSON (id, state);
                    } });

    registry.add ({ "track.set_volume", "Sets a track's (or bus's) fader in dB (\"-inf\" for silence, at most +6).",
                    Schema::properties ({ { "track", Schema::track() }, { "db", Schema::number ("Level in dB, or \"-inf\".") } }),
                    { "track", "db" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto id = References::track (c.params, c.state).id;
                        const auto gain = faderGain (c.params, "db");
                        if (! gain)
                            throw ControlError::missing ("db");
                        c.state.controlSetVolume (id, *gain);
                        return trackJSON (id, c.state);
                    } });

    registry.add ({ "track.set_pan", "Sets a track's pan from -100 (left) to +100 (right).",
                    Schema::properties ({ { "track", Schema::track() }, { "pan", Schema::number (juce::String::fromUTF8 ("-100 \xe2\x80\xa6 100.")) } }),
                    { "track", "pan" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto id = References::track (c.params, c.state).id;
                        const auto pan = panValue (c.params, "pan");
                        if (! pan)
                            throw ControlError::missing ("pan");
                        c.state.controlSetPan (id, *pan);
                        return trackJSON (id, c.state);
                    } });

    registry.add ({ "track.set_mute", "Turns a track's M on or off. A track held muted by its folder's M stays muted.",
                    trackAndValue(), { "track", "value" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto& t = References::track (c.params, c.state);
                        const auto id = t.id;
                        if (t.isMuted != requiredBool (c.params, "value"))
                            c.state.toggleMute (id);
                        return trackJSON (id, c.state);
                    } });

    registry.add ({ "track.set_solo", "Turns a track's S on or off.",
                    trackAndValue(), { "track", "value" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto& t = References::track (c.params, c.state);
                        const auto id = t.id;
                        if (t.isSoloed != requiredBool (c.params, "value"))
                            c.state.toggleSolo (id);
                        return trackJSON (id, c.state);
                    } });

    registry.add ({ "track.set_record_arm", "Arms a track for recording (or disarms it). Not while recording.",
                    trackAndValue(), { "track", "value" }, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& t = References::track (c.params, state);
                        if (isMixerOnly (t))
                            throw ControlError::invalid ("track", "an audio or instrument track");
                        if (state.isRecordingLocked())
                            throw ControlError (ControlError::Reason::recording, "Not while recording.");
                        if (state.hasTakes (t.id))
                            throw ControlError (ControlError::Reason::invalidParams,
                                                "Track \"" + t.name + "\" is in take mode; recording goes to one of its takes.", {},
                                                "Arm a take with take.set_record_arm.");
                        const auto id = t.id;
                        if (t.isRecordArmed != requiredBool (c.params, "value"))
                            state.toggleRecordArm (id);
                        return trackJSON (id, state);
                    } });

    registry.add ({ "track.set_input_monitor", "Turns input monitoring (the I button) on or off for an audio track.",
                    trackAndValue(), { "track", "value" }, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto& t = References::track (c.params, c.state);
                        if (t.kind != "audio")
                            throw ControlError::invalid ("track", "an audio track");
                        const auto id = t.id;
                        if (t.isInputMonitoring != requiredBool (c.params, "value"))
                            c.state.toggleInputMonitoring (id);
                        return trackJSON (id, c.state);
                    } });

    registry.add ({ "track.set_instrument",
                    "Replaces an instrument track's instrument (null removes it). Its plug-in window is not opened.",
                    Schema::properties ({ { "track", Schema::track() }, { "instrument", Schema::string ("Instrument name, or null.") } }),
                    { "track" }, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& t = References::track (c.params, state);
                        if (t.kind != "instrument")
                            throw ControlError::invalid ("track", "an instrument track");
                        const auto id = t.id;
                        std::optional<TrackPluginDescriptor> instrument;
                        if (auto name = c.params.string ("instrument"))
                            instrument = References::plugin (*name, state.pluginCatalog().instruments(), "instrument", "instrument");
                        stoppedForInstruments (state, "Instruments are changed");
                        state.setInstrument (id, instrument, false);
                        return trackJSON (id, state);
                    } });

    // folder.* ---------------------------------------------------------------------

    registry.add ({ "folder.add",
                    "Adds an empty folder before a track that is not in a folder (or at the end). Put tracks in with track.move.",
                    Schema::properties ({ { "name", Schema::string ("Folder name.") }, { "before", Schema::track() },
                                          { "color", Schema::string ("\"#RRGGBB\" or a color name.") } }),
                    {}, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        juce::String before;
                        if (c.params.has ("before"))
                        {
                            const auto& t = References::track (c.params.raw ("before"), state, "before");
                            if (t.folderID.has_value())
                                throw ControlError::invalid ("before", "a track outside any folder (folders do not nest)");
                            before = t.id;
                        }
                        const auto color = Colors::color (c.params, "color");
                        const auto id = state.controlAddFolder (c.params.string ("name").value_or (juce::String()), before);
                        if (id.isEmpty())
                            throw ControlError (ControlError::Reason::internalError, "The folder could not be added.");
                        if (color)
                            state.setFolderColor (id, *color);
                        return folderJSON (id, state);
                    } });

    registry.add ({ "folder.delete", "Removes a folder. Its tracks are kept and stay where they are, out of the folder.",
                    Schema::properties ({ { "folder", Schema::string ("Folder ID, number or name.") } }),
                    { "folder" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto& f = References::folder (c.params.raw ("folder"), c.state);
                        const auto name = f.name;
                        c.state.deleteFolder (f.id);
                        return obj ({ { "deleted", name } });
                    } });

    registry.add ({ "folder.duplicate", "Copies a folder with its tracks, right below it.",
                    Schema::properties ({ { "folder", Schema::string ("Folder ID, number or name.") } }),
                    { "folder" }, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto id = c.state.controlDuplicateRow (References::folder (c.params.raw ("folder"), c.state).id);
                        if (id.isEmpty() || c.state.folder (id) == nullptr)
                            throw ControlError (ControlError::Reason::internalError, "The folder could not be duplicated.");
                        return folderJSON (id, c.state);
                    } });

    registry.add ({ "folder.move", "Moves a folder with its tracks before a track outside any folder, or to the end.",
                    Schema::properties ({ { "folder", Schema::string ("Folder ID, number or name.") }, { "before", Schema::track() } }),
                    { "folder" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto id = References::folder (c.params.raw ("folder"), state).id;
                        juce::String before;
                        if (c.params.has ("before"))
                        {
                            const auto& t = References::track (c.params.raw ("before"), state, "before");
                            if (t.folderID.has_value())
                                throw ControlError::invalid ("before", "a track outside any folder");
                            before = t.id;
                        }
                        state.moveFolder (id, before);
                        return folderJSON (id, state);
                    } });

    registry.add ({ "folder.set",
                    "Changes a folder's name, color, open/closed, M or S (the folder's M / S hold all its tracks).",
                    Schema::properties ({ { "folder", Schema::string ("Folder ID, number or name.") },
                                          { "name", Schema::string ("New name.") },
                                          { "color", Schema::string ("\"#RRGGBB\" or a color name.") },
                                          { "open", Schema::boolean ("Open (true) or closed.") },
                                          { "mute", Schema::boolean ("Folder M.") },
                                          { "solo", Schema::boolean ("Folder S.") } }),
                    { "folder" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        const auto id = References::folder (params.raw ("folder"), state).id;
                        const auto color = Colors::color (params, "color");
                        const auto open = params.boolean ("open");
                        const auto mute = params.boolean ("mute");
                        const auto solo = params.boolean ("solo");
                        if (auto name = params.string ("name"); name && name->trim().isNotEmpty())
                            state.renameFolder (id, name->trim());
                        if (color)
                            state.setFolderColor (id, *color);
                        if (open && state.folder (id)->isOpen != *open)
                            state.toggleFolderOpen (id);
                        if (mute && state.folder (id)->isMuted != *mute)
                            state.toggleFolderMute (id);
                        if (solo && state.folder (id)->isSoloed != *solo)
                            state.toggleFolderSolo (id);
                        return folderJSON (id, state);
                    } });

    // bus.*, fx.*, send.* -------------------------------------------------------------

    registry.add ({ "bus.add", "Adds a bus (a mixer channel other channels can output to; see track.set output). Returns it.",
                    Schema::properties ({ { "name", Schema::string ("Bus name.") } }),
                    {}, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        std::set<juce::String> before;
                        for (const auto& t : state.document().tracks)
                            before.insert (t.id);
                        state.addBus();
                        juce::String id;
                        for (const auto& t : state.document().tracks)
                            if (before.count (t.id) == 0)
                                id = t.id;
                        if (id.isEmpty())
                            throw ControlError (ControlError::Reason::internalError, "The bus could not be added.");
                        if (auto name = c.params.string ("name"); name && name->trim().isNotEmpty())
                            state.renameTrack (id, name->trim());
                        return trackJSON (id, state);
                    } });

    registry.add ({ "bus.delete", "Deletes a bus; channels going to it go to MASTER.",
                    Schema::properties ({ { "bus", Schema::string ("Bus ID or name.") } }),
                    { "bus" }, Attribute::needsProject | Attribute::mutating | Attribute::destructive | Attribute::stoppedOnly,
                    [] (Context& c) -> std::optional<juce::String>
                    {
                        const auto value = c.params.raw ("bus");
                        const auto name = value.isString() ? value.toString() : juce::String ("the bus");
                        return "Deleting \"" + name + "\" removes its plug-ins and sends; channels going to it go to MASTER. This cannot be undone.";
                    },
                    [] (Context& c) -> juce::var
                    {
                        const auto& bus = References::bus (c.params.raw ("bus"), c.state);
                        const auto name = bus.name;
                        c.state.deleteTrack (bus.id);
                        return obj ({ { "deleted", name } });
                    } });

    registry.add ({ "fx.add", "Adds an FX channel (tracks reach it through send.set). Returns it.",
                    Schema::properties ({ { "name", Schema::string ("FX channel name (default FX n).") } }),
                    {}, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        std::set<juce::String> before;
                        for (const auto& fx : state.document().fxChannels)
                            before.insert (fx.id);
                        state.addFXChannel();
                        juce::String id;
                        for (const auto& fx : state.document().fxChannels)
                            if (before.count (fx.id) == 0)
                                id = fx.id;
                        if (id.isEmpty())
                            throw ControlError (ControlError::Reason::internalError, "The FX channel could not be added.");
                        if (auto name = c.params.string ("name"))
                            state.renameFXChannel (id, *name);
                        return fxJSON (id, state);
                    } });

    registry.add ({ "fx.delete", "Removes an FX channel with its plug-ins and every send to it.",
                    Schema::properties ({ { "fx", Schema::string ("FX channel ID, number or name.") } }),
                    { "fx" }, Attribute::needsProject | Attribute::mutating | Attribute::destructive,
                    [] (Context& c) -> std::optional<juce::String>
                    {
                        juce::String name = "the FX channel";
                        try { name = References::fxChannel (c.params.raw ("fx"), c.state).name; } catch (const ControlError&) {}
                        return "Removing \"" + name + "\" removes its plug-ins and every track's send to it. This cannot be undone.";
                    },
                    [] (Context& c) -> juce::var
                    {
                        const auto& channel = References::fxChannel (c.params.raw ("fx"), c.state);
                        const auto name = channel.name;
                        c.state.removeFXChannel (channel.id);
                        return obj ({ { "deleted", name } });
                    } });

    registry.add ({ "fx.set", "Changes an FX channel's name, level (dB), pan, M or S.",
                    Schema::properties ({ { "fx", Schema::string ("FX channel ID, number or name.") },
                                          { "name", Schema::string ("New name.") },
                                          { "db", Schema::number ("Level in dB, or \"-inf\".") },
                                          { "pan", Schema::number (juce::String::fromUTF8 ("-100 \xe2\x80\xa6 100.")) },
                                          { "mute", Schema::boolean ("M.") },
                                          { "solo", Schema::boolean ("S.") } }),
                    { "fx" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        const auto id = References::fxChannel (params.raw ("fx"), state).id;
                        const auto gain = faderGain (params, "db");
                        const auto pan = panValue (params, "pan");
                        const auto mute = params.boolean ("mute");
                        const auto solo = params.boolean ("solo");
                        if (auto name = params.string ("name"))
                            state.renameFXChannel (id, *name);
                        if (gain)
                            state.setFXVolume (id, *gain);
                        if (pan)
                            state.setFXPan (id, *pan);
                        if (mute && state.fxChannel (id)->isMuted != *mute)
                            state.toggleFXMute (id);
                        if (solo && state.fxChannel (id)->isSoloed != *solo)
                            state.toggleFXSolo (id);
                        return fxJSON (id, state);
                    } });

    registry.add ({ "send.set", "Sets a track's send to an FX channel in dB (\"-inf\" turns it off).",
                    Schema::properties ({ { "track", Schema::track() }, { "fx", Schema::string ("FX channel ID, number or name.") },
                                          { "db", Schema::number ("Send level in dB, or \"-inf\".") } }),
                    { "track", "fx", "db" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto trackID = References::track (c.params, state).id;
                        const auto fxID = References::fxChannel (c.params.raw ("fx"), state).id;
                        const auto gain = faderGain (c.params, "db");
                        if (! gain)
                            throw ControlError::missing ("db");
                        state.setSend (trackID, fxID, *gain);
                        return trackJSON (trackID, state);
                    } });

    // mixer.*, master.* -----------------------------------------------------------------

    registry.add ({ "mixer.get", "Every channel's level, pan, M/S, sends and inserts: tracks, buses, FX channels and MASTER.",
                    {}, {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto all = StateSerializer::state (c.state, false);
                        auto* object = all.getDynamicObject();
                        return obj ({ { "tracks", object->getProperty ("tracks") }, { "buses", object->getProperty ("buses") },
                                      { "fx", object->getProperty ("fx") }, { "master", object->getProperty ("master") } });
                    } });

    registry.add ({ "mixer.get_levels",
                    "The meters now (peak dB per side): tracks, FX channels and MASTER. Meaningful while playing.",
                    {}, {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& meters = state.engine().meters();
                        auto tracks = arr();
                        for (const auto& t : state.document().tracks)
                            if (t.kind != "instrumentOutput" && t.kind != "take")
                                append (tracks, obj ({ { "name", t.name }, { "peak", peakJSON (meters.track (t.id)) } }));
                        auto fx = arr();
                        for (const auto& channel : state.document().fxChannels)
                            append (fx, obj ({ { "name", channel.name }, { "peak", peakJSON (meters.fxChannel (channel.id)) } }));
                        return obj ({ { "playing", state.engine().isPlaying() }, { "tracks", tracks }, { "fx", fx },
                                      { "master", peakJSON (meters.master) } });
                    } });

    registry.add ({ "master.set_volume", "Sets the MASTER fader in dB (\"-inf\" for silence, at most +6).",
                    Schema::properties ({ { "db", Schema::number ("Level in dB, or \"-inf\".") } }),
                    { "db" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto gain = faderGain (c.params, "db");
                        if (! gain)
                            throw ControlError::missing ("db");
                        c.state.setMasterVolume (*gain);
                        return obj ({ { "volumeDB", Units::decibels (c.state.document().masterVolume) } });
                    } });
}
} // namespace mydaw::control
