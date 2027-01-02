// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The registry, the checks every command goes through, and the system.* and
// batch commands (CommandRegistry.swift, ControlCommands.swift).

#include "CommandRegistry.h"

#include "../AppInfo.h"
#include "../Audio/AudioEngine.h"
#include "../Audio/ClipStretching.h"
#include "../Models/ProjectState.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw::control
{
juce::var Command::schema() const
{
    auto props = Schema::properties();
    if (auto* object = properties.getDynamicObject())
        for (const auto& property : object->getProperties())
            set (props, property.name, property.value);
    if ((attributes & Attribute::destructive) != 0)
        set (props, "confirm", obj ({ { "type", "boolean" },
                                      { "description", "Send true only after the user has agreed. Without it, a command that would lose something or cannot be taken back answers NEEDS_CONFIRMATION and says what." } }));
    auto result = obj ({ { "type", "object" }, { "properties", props } });
    if (! required.isEmpty())
        set (result, "required", strings (required));
    return result;
}

juce::var Command::listing() const
{
    juce::StringArray names;
    if ((attributes & Attribute::mutating) != 0)     names.add ("mutating");
    if ((attributes & Attribute::destructive) != 0)  names.add ("destructive");
    if ((attributes & Attribute::stoppedOnly) != 0)  names.add ("stoppedOnly");
    if ((attributes & Attribute::longRunning) != 0)  names.add ("longRunning");
    if ((attributes & Attribute::needsProject) != 0) names.add ("needsProject");
    if ((attributes & Attribute::core) != 0)         names.add ("core");
    return obj ({ { "name", name }, { "summary", summary }, { "params", schema() }, { "attributes", strings (names) } });
}

namespace Schema
{
juce::var position()
{
    return obj ({ { "description", "Position: \"bar:beat:tick\" (bar and beat from 1, e.g. \"9:1:0\"), quarter-note beats from 0 (number), or {\"sec\": seconds}." },
                  { "anyOf", arr ({ obj ({ { "type", "string" } }), obj ({ { "type", "number" } }), obj ({ { "type", "object" } }) }) } });
}

juce::var track()
{
    return obj ({ { "description", "Track: ID, number from the top (1-based), or exact name." },
                  { "anyOf", arr ({ obj ({ { "type", "string" } }), obj ({ { "type", "integer" } }) }) } });
}

juce::var string (const juce::String& description, const juce::StringArray& values)
{
    auto schema = obj ({ { "type", "string" }, { "description", description } });
    if (! values.isEmpty())
        set (schema, "enum", strings (values));
    return schema;
}

juce::var number (const juce::String& description)  { return obj ({ { "type", "number" }, { "description", description } }); }
juce::var integer (const juce::String& description) { return obj ({ { "type", "integer" }, { "description", description } }); }
juce::var boolean (const juce::String& description) { return obj ({ { "type", "boolean" }, { "description", description } }); }

juce::var properties (std::initializer_list<Entry> entries)
{
    return obj (entries);
}

juce::var withDescription (juce::var schema, const juce::String& description)
{
    auto copy = obj();
    if (auto* object = schema.getDynamicObject())
        for (const auto& property : object->getProperties())
            set (copy, property.name, property.value);
    set (copy, "description", description);
    return copy;
}
} // namespace Schema

// ---------------------------------------------------------------------------

CommandRegistry::CommandRegistry()
{
    registerSystemCommands (*this);
    registerProjectCommands (*this);
    registerTransportCommands (*this);
    registerTrackCommands (*this);
    registerClipCommands (*this);
    registerTakeCommands (*this);
    registerMIDICommands (*this);
    registerChordCommands (*this);
    registerSettingsCommands (*this);
    registerPluginCommands (*this);
    registerAutomationCommands (*this);
    registerExportCommands (*this);
    registerAnalyzeViewCommands (*this);
    registerBatchCommand (*this);
}

void CommandRegistry::add (Command command)
{
    jassert (commands.count (command.name) == 0);   // duplicate command
    order.push_back (command.name);
    auto name = command.name;
    commands.emplace (name, std::move (command));
}

const Command* CommandRegistry::find (const juce::String& name) const
{
    auto it = commands.find (name);
    return it == commands.end() ? nullptr : &it->second;
}

static juce::String paramsSummary (const juce::var& params)
{
    auto* object = params.getDynamicObject();
    if (object == nullptr || object->getProperties().isEmpty())
        return {};
    auto text = Json::encode (params);
    return text.length() > 200 ? text.substring (0, 200) + juce::String::fromUTF8 ("\xe2\x80\xa6") : text;
}

std::optional<juce::String> CommandRegistry::respond (const juce::String& line, ProjectState& state, const Log& log)
{
    auto reply = [] (const juce::var& id, const juce::Identifier& key, const juce::var& value)
    {
        return Json::encode (obj ({ { "jsonrpc", "2.0" }, { "id", id }, { key, value } }));
    };

    const auto decoded = Json::decode (line);
    if (! decoded || decoded->getDynamicObject() == nullptr)
    {
        ControlError error (ControlError::Reason::parseError, "The request is not a JSON object.");
        log ("(unparsed)", false, error.message);
        return reply ({}, "error", error.toVar());
    }
    auto* message = decoded->getDynamicObject();
    const bool isNotification = ! message->hasProperty ("id");
    const auto id = message->getProperty ("id");
    const auto methodValue = message->getProperty ("method");
    if (! methodValue.isString())
    {
        ControlError error (ControlError::Reason::invalidParams, "The request has no \"method\".");
        log ("(no method)", false, error.message);
        return reply (id, "error", error.toVar());
    }
    const auto method = methodValue.toString();
    auto params = message->getProperty ("params");
    if (params.isVoid() || params.isUndefined())
        params = obj();
    else if (params.getDynamicObject() == nullptr)
    {
        ControlError error (ControlError::Reason::invalidParams, "\"params\" must be an object.");
        log (method, false, error.message);
        if (isNotification)
            return std::nullopt;
        return reply (id, "error", error.toVar());
    }

    try
    {
        const auto result = run (method, params, state);
        log (method, true, paramsSummary (params));
        if (isNotification)
            return std::nullopt;
        return reply (id, "result", result);
    }
    catch (const ControlError& error)
    {
        log (method, false, error.message);
        if (isNotification)
            return std::nullopt;
        return reply (id, "error", error.toVar());
    }
    catch (const std::exception& exception)
    {
        ControlError error (ControlError::Reason::internalError, exception.what());
        log (method, false, error.message);
        if (isNotification)
            return std::nullopt;
        return reply (id, "error", error.toVar());
    }
    catch (...)   // a plug-in can throw anything
    {
        ControlError error (ControlError::Reason::internalError, "An unknown exception.");
        log (method, false, error.message);
        if (isNotification)
            return std::nullopt;
        return reply (id, "error", error.toVar());
    }
}

juce::var CommandRegistry::run (const juce::String& method, const juce::var& paramValues, ProjectState& state)
{
    const auto* command = find (method);
    if (command == nullptr)
        throw ControlError (ControlError::Reason::methodNotFound, "Unknown command \"" + method + "\".", {},
                            "system.list_commands lists every command.");
    Params params (paramValues.getDynamicObject() != nullptr ? paramValues : obj());
    for (const auto& key : command->required)
        if (! params.has (key))
            throw ControlError::missing (key);
    Context context { state, params, *this };
    auto& engine = state.engine();

    if (ClipStretcher::isRunning())   // the edit that waits for it must not see the project change
        throw ControlError (ControlError::Reason::busy, "MyDAW is converting recordings (tempo or pitch).", {}, "Wait a moment and try again.");
    if ((command->attributes & Attribute::needsProject) != 0 && ! state.isProjectOpen())
        throw ControlError (ControlError::Reason::noProject, "No project is open.", {},
                            "Open one with project.open or create one with project.new.");
    if ((command->attributes & Attribute::stoppedOnly) != 0)
    {
        if (engine.isRecording() || engine.isRecordPass())
            throw ControlError (ControlError::Reason::recording, "Not possible while recording.", {}, "Stop first (transport.stop).");
        if (engine.isPlaying() && ! state.isExportRenderHung())   // the project can still be saved then
            throw ControlError (ControlError::Reason::engineRunning, "Only possible while the transport is stopped.", {},
                                "Stop first (transport.stop).");
    }
    if (state.isExportRenderHung()
        && ((command->attributes & Attribute::mutating) != 0 || method.startsWith ("transport.") || method == "export.mix"))
        throw ControlError (ControlError::Reason::busy, "A plug-in does not respond, so the cancelled export cannot be ended.", {}, hungExportHint);
    // Asks the plug-in itself, which may not answer while it hangs in the export.
    if (method == "plugin.get_state" && (state.isExportCancelling() || state.exportStallSeconds() > ProjectState::exportStallLimit))
        throw ControlError (ControlError::Reason::busy, "The export is waiting for a plug-in.", {}, "Look at export.status, then try again.");
    const auto& exportState = state.masterExport();
    if ((exportState.exporting || exportState.converting)
        && ((command->attributes & Attribute::mutating) != 0 || method.startsWith ("transport.")))
        throw ControlError (ControlError::Reason::busy, "MyDAW is exporting the mix.", {},
                            "Wait for export.status to report done, or export.cancel.");
    if (state.isOptimizingRecordings()
        && ((command->attributes & (Attribute::mutating | Attribute::stoppedOnly)) != 0 || method.startsWith ("transport.")))
        throw ControlError (ControlError::Reason::busy, "MyDAW is optimizing the recordings.", {}, "Wait until it is done and try again.");
    if ((command->attributes & Attribute::mutating) != 0 && isUserDragging (state))
        throw ControlError (ControlError::Reason::busy, "The user is dragging in MyDAW.", {}, "Wait a moment and try again.");
    if ((command->attributes & Attribute::destructive) != 0 && ! params.isConfirmed())
    {
        std::optional<juce::String> loss = juce::String ("This operation cannot be undone.");
        if (command->confirmation)
            loss = command->confirmation (context);
        if (loss)
            throw ControlError (ControlError::Reason::needsConfirmation, *loss, {},
                                "Ask the user, then call again with \"confirm\": true.");
    }
    // An edit whose recordings could not be converted is taken back
    // when it ends, unseen by the command: it must not report what is gone.
    const int takenBack = state.takenBackEditCount();
    const auto failIfTakenBack = [&]
    {
        if (state.takenBackEditCount() != takenBack)
            throw ControlError (ControlError::Reason::internalError,
                                "The recordings could not be converted to the tempo or pitch, or the user cancelled it, so the change was taken back.", {},
                                "Ask the user before trying again.");
    };
    try
    {
        auto result = command->handler (context);
        failIfTakenBack();
        return result;
    }
    catch (const ControlError&)
    {
        failIfTakenBack();
        throw;
    }
}

bool CommandRegistry::isUserDragging (ProjectState& state)
{
    if (state.clipDragPreview().has_value() || state.marqueeRect().has_value())
        return true;
    return juce::Process::isForegroundProcess()
        && juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown();
}

// system.* ------------------------------------------------------------------------

static const char* const describeText = R"TEXT(MyDAW external control.

References
- Tracks: "track" takes the track ID, its number from the top of the arranger (1-based, folder rows not counted) or its exact name. Buses are found by ID or name. If several tracks share a name, give the ID or number.
- FX channels: "fx" takes the ID, the number (1-based) or the name.

Positions
- "bar:beat:tick": bar and beat from 1 in the project's meter; ticks within the beat (960 per quarter note, 480 per eighth-note beat in x/8). "9:1:0" is the downbeat of bar 9.
- A number: quarter-note beats from the start (0 = the very start).
- {"sec": 12.5}: seconds from the start. Also {"beat": n}, {"tick": n}, {"bbt": "..."}.
Returned positions carry all three: {"bbt": "9:1:0", "beat": 32, "sec": 16}.

Levels: dB ("-inf" for silence). Pan: -100 (left) ... +100 (right).

Clips and notes
- Clips: "clip" takes the clip ID (from clip.list / midiclip.list), or its number together with "track".
- Note starts are timeline positions (as above), not offsets in the clip.
- Lengths: quarter-note beats (0.5 = an eighth), a note value "1/8", "1/16t", "1/4.", or {"tick": n}.
- Pitches: 0-127 or a name; MyDAW names C3 = 60 (as its piano roll), so C4 = 72.
- Drums: midi.drum_map gives the kit's note numbers.
- Chord names: the chord track under the ruler (one per project). chord.add writes names over spans (one bar by default), chord.list reads them.
- Several edits as one Undo step: batch.
- Track and mixer changes are not in Undo (as in MyDAW's UI); clip, MIDI, chord and automation edits are.

Takes
- An audio track in take mode has takes: "track" plus "take" (the number shown, e.g. 1 for TAKE 01). Takes are not counted in track numbers; a track's "takes" in project.get_state and take.list show them.
- The track itself plays its own clips. One take per track can be soloed (take.set_solo): it then plays instead of the track, also in exports.
- To build the best version ("comping"), copy ranges of takes to the track with take.copy_to_track. clip.* commands edit clips in takes by clip ID, or by number with "track" and "take".

Group folders
- A folder with "group": true (folder.set) holds tracks recorded together, such as the microphones of a drum kit. clip.*, range.*, take.*, track.set_record_arm and track.set_input_monitor on one of its audio tracks work on all of them; the result lists the others under "group".
- Send such a command for ONE track only: repeating it for the others would apply it again (reversed twice, copied several times, gain changed again).
- Volume, pan, M, S, plug-ins, sends and automation stay per track, for the balance of the microphones.
- A track with takes cannot become part of a group. track.duplicate and folder.duplicate with "without_takes": true make copies that can.

Plug-ins
- Inserts are addressed by "track" / "fx" / "master": true plus "plugin" (ID, slot from 1, or name); a track's instrument by "track" + "instrument": true.
- Parameter values: MyDAW's built-in effects in the parameter's own units (min...max from plugin.list_params), VST3 normalized 0...1; a choice's text also works.
- Parameter changes are not undoable: take plugin.get_state first to be able to go back (plugin.set_state).
- Sounds: plugin.list_presets, then plugin.load_preset (number or name). When its result has a "guide", pick the preset from it; don't search files or other projects for presets.
- Before writing notes for an instrument you have not used yet (drums especially), call plugin.list_presets with "instrument": true: a "guide" may give its note map and playable range.

Export and analysis
- export.mix renders offline in the background, usually faster than the song plays; poll export.status until done, then analyze.file measures the file (LUFS, peak).
- The AI cannot hear: use analyze.* and view.screenshot to check results.

Rules
- Commands run one at a time in the order sent.
- Destructive commands answer NEEDS_CONFIRMATION with what would be lost. Ask the user, then send the same command with "confirm": true. MyDAW itself never shows a dialog for an external command.
- Commands marked stoppedOnly answer ENGINE_RUNNING during playback: stop first.
- BUSY means the user is dragging in MyDAW or something long is running: wait a moment and retry.
- External commands never change what the user has selected on screen.
- Clip and MIDI edits go into MyDAW's Undo history like the user's own (edit.undo).
- project.save saves; MyDAW asks the user about unsaved changes only when quitting.)TEXT";

void registerSystemCommands (CommandRegistry& registry)
{
    registry.add ({ "system.ping",
                    "Checks that MyDAW answers. Returns its version, the protocol version and whether a project is open.",
                    {}, {}, 0, {},
                    [] (Context& c) -> juce::var
                    {
                        return obj ({ { "app", "MyDAW" },
                                      { "version", juce::String (AppInfo::version) },
                                      { "protocol", protocolVersion },
                                      { "projectOpen", c.state.isProjectOpen() },
                                      { "project", c.state.isProjectOpen() ? juce::var (c.state.openProjectName()) : juce::var() } });
                    } });

    registry.add ({ "system.list_commands",
                    "Lists every command with its parameters (JSON Schema) and attributes. 'domain' filters by the part before the dot.",
                    Schema::properties ({ { "domain", Schema::string ("Only commands of this domain, e.g. \"transport\".") } }),
                    {}, 0, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto domain = c.params.string ("domain");
                        auto list = arr();
                        for (const auto& name : c.registry.names())
                        {
                            if (domain && ! (name.startsWith (*domain + ".") || name == *domain))
                                continue;
                            if (const auto* command = c.registry.find (name))
                                append (list, command->listing());
                        }
                        return obj ({ { "commands", list } });
                    } });

    registry.add ({ "system.describe",
                    "How to use the commands: references, units, confirmation. Read this first.",
                    {}, {}, 0, {},
                    [] (Context&) -> juce::var
                    {
                        return obj ({ { "text", juce::String::fromUTF8 (describeText) }, { "protocol", protocolVersion } });
                    } });
}

// batch -----------------------------------------------------------------------------

void registerBatchCommand (CommandRegistry& registry)
{
    registry.add ({ "batch",
                    "Runs commands in order: {commands: [{command, params}], atomic}. Their clip, MIDI and automation edits become one Undo step. With atomic (default true), a failure undoes the clip / MIDI edits made so far and stops (track and mixer changes are not undone). Returns each command's result.",
                    Schema::properties ({
                        { "commands", obj ({ { "type", "array" }, { "items", obj ({ { "type", "object" } }) },
                                             { "description", "[{\"command\": \"midi.add_notes\", \"params\": {...}}, ...]" } }) },
                        { "atomic", Schema::boolean ("Undo the batch's clip / MIDI edits when one command fails (default true).") } }),
                    { "commands" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto list = c.params.array ("commands");
                        if (! list || list->isEmpty())
                            throw ControlError::invalid ("commands", "a non-empty list");
                        std::vector<std::pair<juce::String, juce::var>> steps;
                        for (int index = 0; index < list->size(); ++index)
                        {
                            const auto& item = list->getReference (index);
                            auto* object = item.getDynamicObject();
                            const auto field = "commands[" + juce::String (index) + "]";
                            if (object == nullptr || ! object->getProperty ("command").isString())
                                throw ControlError::invalid (field, "{\"command\": name, \"params\": {...}}");
                            const auto command = object->getProperty ("command").toString();
                            if (command == "batch")
                                throw ControlError::invalid (field, "a command other than batch");
                            auto params = object->getProperty ("params");
                            if (params.getDynamicObject() == nullptr)
                                params = obj();
                            steps.emplace_back (command, params);
                        }
                        const bool atomic = c.params.boolean ("atomic").value_or (true);
                        const int undoStepsBefore = state.undoStepCount();
                        auto results = arr();
                        std::optional<std::pair<int, ControlError>> failure;
                        state.beginClipEdit();
                        ++state.clipEditHoldDepth;
                        for (int index = 0; index < (int) steps.size(); ++index)
                        {
                            try
                            {
                                append (results, c.registry.run (steps[(size_t) index].first, steps[(size_t) index].second, state));
                            }
                            catch (const ControlError& error)
                            {
                                failure.emplace (index, error);
                                break;
                            }
                            catch (const std::exception& exception)
                            {
                                failure.emplace (index, ControlError (ControlError::Reason::internalError, exception.what()));
                                break;
                            }
                            catch (...)
                            {
                                failure.emplace (index, ControlError (ControlError::Reason::internalError, "An unknown exception."));
                                break;
                            }
                        }
                        --state.clipEditHoldDepth;
                        state.endClipEdit();
                        if (! failure)
                            return obj ({ { "results", results } });

                        bool rolledBack = false;
                        if (atomic && state.undoStepCount() > undoStepsBefore && ! state.engine().isPlaying())
                        {
                            state.undo();
                            rolledBack = true;
                        }
                        const auto& [index, inner] = *failure;
                        auto data = obj();
                        if (auto* object = inner.data.getDynamicObject())
                            for (const auto& property : object->getProperties())
                                set (data, property.name, property.value);
                        set (data, "failedIndex", index);
                        set (data, "failedCommand", steps[(size_t) index].first);
                        set (data, "completed", results);
                        set (data, "rolledBack", rolledBack);
                        throw ControlError (inner.reason,
                                            "Command " + juce::String (index + 1) + " (" + steps[(size_t) index].first + ") failed: " + inner.message,
                                            inner.field, inner.hint, data);
                    } });
}
} // namespace mydaw::control
