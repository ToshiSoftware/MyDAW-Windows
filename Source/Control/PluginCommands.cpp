// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Plug-ins: inserts, instruments, parameters, presets and states
// (PluginCommands.swift; docs/AI_CONTROL_PLAN §5.9). Not in Undo, as in the
// UI; a state taken with plugin.get_state puts a plug-in back.
//
// Parameters: the built-in effects in their own units (min…max, as the Mac's
// Audio Units), VST3 normalized 0…1. Presets: a VST3's programs (the Mac
// offers AU presets only) and the AIGuides guide.

#include "CommandHelpers.h"
#include "../Audio/AudioEngine.h"
#include "../Audio/InstrumentHost.h"
#include "../Audio/PluginCatalog.h"
#include "../Audio/PluginHost.h"
#include "../BuiltIn/BuiltInProcessor.h"

#include <cmath>

namespace mydaw::control
{
namespace
{
using Chain = ProjectState::PluginChain;

/** A chain and the name it is shown with. */
struct NamedChain
{
    Chain chain;
    juce::String name;
};

juce::var chainEntries (std::initializer_list<Entry> extra, bool withPlugin)
{
    auto properties = Schema::properties ({
        { "track", Schema::track() },
        { "fx", Schema::string ("FX channel (ID, number or name).") },
        { "master", Schema::boolean ("The MASTER chain.") } });
    if (withPlugin)
    {
        set (properties, "plugin", anyValue ("Plug-in ID (from plugin.list), its slot number from 1, or its name on the chain.",
                                             { "string", "integer" }));
        set (properties, "instrument", Schema::boolean ("The instrument of 'track' instead of an insert."));
    }
    for (const auto& entry : extra)
        set (properties, entry.first, entry.second);
    return properties;
}

NamedChain chainOf (const Params& params, ProjectState& state)
{
    if (params.boolean ("master").value_or (false))
        return { { Chain::Kind::master, {} }, "MASTER" };
    if (params.has ("fx"))
    {
        const auto& channel = References::fxChannel (params.raw ("fx"), state);
        return { { Chain::Kind::fx, channel.id }, channel.name };
    }
    if (params.has ("track"))
    {
        const auto& track = References::track (params, state);
        return { { Chain::Kind::track, track.id }, track.name };
    }
    throw ControlError::invalid ("track", "given (or 'fx', or 'master': true)");
}

std::vector<TrackPluginDescriptor> pluginsOf (const Chain& chain, ProjectState& state)
{
    if (const auto* list = state.plugins (chain))
        return *list;
    return {};
}

struct Target
{
    TrackPluginDescriptor plugin;
    std::optional<NamedChain> chain;
    juce::String instrumentTrackName;   // the track whose instrument it is

    juce::String place() const
    {
        if (instrumentTrackName.isNotEmpty())
            return instrumentTrackName + " (instrument)";
        return chain ? chain->name : juce::String();
    }
};

std::optional<Target> findTarget (const juce::String& id, ProjectState& state)
{
    const auto& d = state.document();
    for (const auto& track : d.tracks)
    {
        for (const auto& p : track.plugins)
            if (p.id.equalsIgnoreCase (id))
                return Target { p, NamedChain { { Chain::Kind::track, track.id }, track.name }, {} };
        if (track.instrument && track.instrument->id.equalsIgnoreCase (id))
            return Target { *track.instrument, std::nullopt, track.name };
    }
    for (const auto& channel : d.fxChannels)
        for (const auto& p : channel.plugins)
            if (p.id.equalsIgnoreCase (id))
                return Target { p, NamedChain { { Chain::Kind::fx, channel.id }, channel.name }, {} };
    for (const auto& p : d.masterPlugins)
        if (p.id.equalsIgnoreCase (id))
            return Target { p, NamedChain { { Chain::Kind::master, {} }, "MASTER" }, {} };
    return std::nullopt;
}

Target targetOf (const Params& params, ProjectState& state)
{
    if (params.boolean ("instrument").value_or (false))
    {
        if (! params.has ("track"))
            throw ControlError::missing ("track");
        const auto& track = References::track (params, state);
        if (! track.instrument)
            throw ControlError (ControlError::Reason::notFound, "Track \"" + track.name + "\" has no instrument.", "track");
        return { *track.instrument, std::nullopt, track.name };
    }
    if (! params.has ("plugin"))
        throw ControlError::missing ("plugin");
    const auto value = params.raw ("plugin");
    if (value.isString() && References::isUUID (value.toString()))
    {
        if (auto found = findTarget (value.toString(), state))
            return *found;
        throw ControlError (ControlError::Reason::notFound, "No plug-in has ID " + value.toString() + ".", "plugin",
                            "List them with plugin.list.");
    }
    const auto chain = chainOf (params, state);
    const auto plugins = pluginsOf (chain.chain, state);
    if (Params::isNumber (value))
    {
        const double number = value;
        const int slot = (int) number;
        if (std::round (number) != number || slot < 1 || slot > (int) plugins.size())
            throw ControlError (ControlError::Reason::notFound, chain.name + " has no slot " + value.toString()
                                                                    + " (it has " + juce::String ((int) plugins.size()) + ").", "plugin");
        return { plugins[(size_t) slot - 1], chain, {} };
    }
    if (! value.isString())
        throw ControlError::invalid ("plugin", "an ID, a slot number or a name");
    const auto text = value.toString();
    std::vector<const TrackPluginDescriptor*> matches;
    for (const auto& p : plugins)
        if (p.name == text)
            matches.push_back (&p);
    if (matches.empty())
        for (const auto& p : plugins)
            if (p.name.containsIgnoreCase (text))
                matches.push_back (&p);
    if (matches.size() != 1)
    {
        juce::StringArray names;
        for (const auto& p : plugins)
            names.add (p.name);
        throw ControlError (matches.empty() ? ControlError::Reason::notFound : ControlError::Reason::invalidParams,
                            matches.empty() ? "No plug-in \"" + text + "\" on " + chain.name + "."
                                            : "Several plug-ins on " + chain.name + " match \"" + text + "\"; give the slot or ID.",
                            "plugin", {}, obj ({ { "slots", strings (names) } }));
    }
    return { *matches.front(), chain, {} };
}

/** The loaded instance, and what keeps it alive. */
struct Live
{
    std::shared_ptr<void> owner;
    juce::AudioPluginInstance* plugin = nullptr;
    BuiltInProcessor* builtIn = nullptr;
};

Live loadedOf (const juce::String& pluginID, ProjectState& state)
{
    if (auto slot = state.engine().pluginSlot (pluginID))
        return { slot, &slot->plugin(), dynamic_cast<BuiltInProcessor*> (&slot->plugin()) };
    if (auto slot = state.engine().instrumentSlotForPlugin (pluginID))
        return { slot, &slot->plugin(), dynamic_cast<BuiltInProcessor*> (&slot->plugin()) };
    return {};
}

Live liveOf (const Target& target, ProjectState& state)
{
    auto live = loadedOf (target.plugin.id, state);
    if (live.plugin != nullptr)
        return live;
    if (state.isPluginUnavailable (target.plugin.id))
        throw ControlError (ControlError::Reason::notFound, target.plugin.name + " could not be loaded.");
    throw ControlError (ControlError::Reason::busy, target.plugin.name + " is still loading.", {}, "Try again in a moment.");
}

juce::String formatName (const TrackPluginDescriptor& plugin)
{
    return BuiltIn::isBuiltIn (plugin) ? "built-in" : plugin.kind;
}

juce::var slotJSON (const TrackPluginDescriptor& plugin, std::optional<int> slot, ProjectState& state)
{
    auto entry = obj ({
        { "id", plugin.id },
        { "name", plugin.name },
        { "format", formatName (plugin) },
        { "enabled", plugin.enabled },
        { "loaded", loadedOf (plugin.id, state).plugin != nullptr },
        { "windowOpen", state.isPluginUIOpen != nullptr && state.isPluginUIOpen (plugin.id) } });
    if (slot)
        set (entry, "slot", *slot);
    if (state.isPluginUnavailable (plugin.id))
        set (entry, "unavailable", true);
    return entry;
}

juce::var chainJSON (const NamedChain& chain, ProjectState& state)
{
    auto plugins = arr();
    int slot = 0;
    for (const auto& p : pluginsOf (chain.chain, state))
        append (plugins, slotJSON (p, ++slot, state));
    return obj ({ { "chain", chain.name }, { "plugins", plugins } });
}

void stoppedForPlugins (ProjectState& state)
{
    if (! state.canEditPlugins())
        throw ControlError (ControlError::Reason::engineRunning, "Plug-ins are inserted, removed and moved only while stopped.", {},
                            "Stop first (transport.stop).");
}

// Parameters ----------------------------------------------------------------------

juce::var builtInParameterJSON (const fx::Parameter& parameter, BuiltInProcessor& processor)
{
    const auto value = processor.parameterValue (parameter.address);
    auto entry = obj ({
        { "param", parameter.address },
        { "id", parameter.identifier },
        { "name", parameter.displayName },
        { "value", rounded ((double) value, 6) },
        { "min", (double) parameter.minimum },
        { "max", (double) parameter.maximum },
        { "text", parameter.displayString (value) } });
    if (! parameter.valueStrings.isEmpty())
        set (entry, "choices", strings (parameter.valueStrings));
    return entry;
}

const fx::Parameter& builtInParameter (const juce::var& value, BuiltInProcessor& processor)
{
    const auto& parameters = processor.kernel().parameters();
    if (Params::isNumber (value))
        for (const auto& p : parameters)
            if (p.address == (int) value)
                return p;
    if (value.isString())
    {
        const auto text = value.toString();
        for (const auto& p : parameters)
            if (p.identifier == text)
                return p;
        for (const auto& p : parameters)
            if (p.displayName == text)
                return p;
        for (const auto& p : parameters)
            if (p.displayName.equalsIgnoreCase (text))
                return p;
        if (text.isNotEmpty() && text.containsOnly ("0123456789"))
            for (const auto& p : parameters)
                if (p.address == text.getIntValue())
                    return p;
    }
    throw ControlError (ControlError::Reason::notFound, "No parameter " + value.toString() + ".", "param",
                        "List them with plugin.list_params.");
}

/** A VST3 parameter's number: its VST3 ID when the host gives one, else its index. */
juce::int64 parameterNumber (juce::AudioProcessorParameter& parameter)
{
    if (auto* hosted = dynamic_cast<juce::HostedAudioProcessorParameter*> (&parameter))
    {
        const auto id = hosted->getParameterID();
        if (id.isNotEmpty() && id.containsOnly ("0123456789"))
            return id.getLargeIntValue();
    }
    return parameter.getParameterIndex();
}

bool isStepped (juce::AudioProcessorParameter& parameter)
{
    return parameter.isDiscrete() || parameter.getNumSteps() < juce::AudioProcessor::getDefaultNumParameterSteps();
}

juce::var pluginParameterJSON (juce::AudioProcessorParameter& parameter)
{
    const auto value = parameter.getValue();
    auto entry = obj ({
        { "param", parameterNumber (parameter) },
        { "name", parameter.getName (256) },
        { "value", rounded ((double) value, 6) },
        { "min", 0.0 },
        { "max", 1.0 },
        { "normalized", true } });
    const auto text = parameter.getText (value, 256);
    if (text.isNotEmpty())
        set (entry, "text", text);
    const auto label = parameter.getLabel();
    if (label.isNotEmpty())
        set (entry, "unit", label);
    if (isStepped (parameter) && parameter.getNumSteps() > 1)
        set (entry, "steps", parameter.getNumSteps());
    return entry;
}

juce::AudioProcessorParameter& pluginParameter (const juce::var& value, juce::AudioPluginInstance& plugin)
{
    const auto& parameters = plugin.getParameters();
    std::optional<juce::int64> number;
    if (Params::isNumber (value))
        number = (juce::int64) (double) value;
    else if (value.isString())
    {
        const auto text = value.toString();
        for (auto* p : parameters)
            if (p->getName (256) == text)
                return *p;
        for (auto* p : parameters)
            if (p->getName (256).equalsIgnoreCase (text))
                return *p;
        if (text.isNotEmpty() && text.containsOnly ("0123456789"))
            number = text.getLargeIntValue();
    }
    if (number)
        for (auto* p : parameters)
            if (parameterNumber (*p) == *number)
                return *p;
    throw ControlError (ControlError::Reason::notFound, "No parameter " + value.toString() + ".", "param",
                        "List them with plugin.list_params.");
}

juce::var paramValueSchema()
{
    return anyValue ("Address / ID (number), identifier or name.", { "integer", "string" });
}

// Presets -------------------------------------------------------------------------

/** A plug-in's preset guide for AI control: Documents\MyDAW\AIGuides\<name>.md,
    the name without the "Vendor: " part (installed with the plug-in; MyDAW ships none). */
std::optional<juce::String> presetGuide (const juce::String& pluginName)
{
    const auto folder = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                            .getChildFile ("MyDAW").getChildFile ("AIGuides");
    const auto shortName = pluginName.fromLastOccurrenceOf (": ", false, false);
    for (const auto& name : { shortName, pluginName })
    {
        if (name.isEmpty() || name.containsAnyOf ("/\\:"))
            continue;
        const auto file = folder.getChildFile (name + ".md");
        if (file.existsAsFile())
            return file.loadFileAsString();
    }
    return std::nullopt;
}

juce::var programs (juce::AudioPluginInstance& plugin)
{
    auto list = arr();
    const int count = plugin.getNumPrograms();
    if (count > 1)
        for (int i = 0; i < count; ++i)
            append (list, obj ({ { "number", i }, { "name", plugin.getProgramName (i) } }));
    return list;
}
} // namespace

void registerPluginCommands (CommandRegistry& registry)
{
    // Inserts ------------------------------------------------------------------------

    registry.add ({ "plugin.list_available",
                    "The plug-ins MyDAW can use: effects (VST3 and built-in) or instruments (VST3). Optional text filter.",
                    Schema::properties ({
                        { "type", Schema::string ("effect (default) or instrument.", { "effect", "instrument" }) },
                        { "query", Schema::string ("Only names containing this.") } }),
                    {}, Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto type = c.params.string ("type").value_or ("effect");
                        if (type != "effect" && type != "instrument")
                            throw ControlError::invalid ("type", "effect or instrument");
                        auto& catalog = c.state.pluginCatalog();
                        const auto& list = type == "effect" ? catalog.available() : catalog.instruments();
                        const auto query = c.params.string ("query").value_or ("");
                        auto plugins = arr();
                        for (const auto& p : list)
                            if (query.isEmpty() || p.name.containsIgnoreCase (query))
                                append (plugins, obj ({ { "name", p.name }, { "format", formatName (p) } }));
                        return obj ({ { "type", type }, { "plugins", plugins } });
                    } });

    registry.add ({ "plugin.list",
                    "The inserts of a track, bus, FX channel or MASTER (slot, ID, name, format, on/off, loaded, window open), and a track's instrument.",
                    chainEntries ({}, false), {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto chain = chainOf (c.params, state);
                        auto result = chainJSON (chain, state);
                        if (chain.chain.kind == Chain::Kind::track)
                            for (const auto& t : state.document().tracks)
                                if (t.id == chain.chain.id && t.instrument)
                                    set (result, "instrument", slotJSON (*t.instrument, std::nullopt, state));
                        return result;
                    } });

    registry.add ({ "plugin.insert",
                    "Inserts an effect (a name from plugin.list_available) on a track, bus, FX channel or MASTER, at the end or before a slot. Its window is not opened. Returns the chain with the new plug-in's ID.",
                    chainEntries ({ { "name", Schema::string ("Plug-in name.") },
                                    { "before", Schema::integer ("Slot number (from 1) to insert before.") } }, false),
                    { "name" }, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto chain = chainOf (c.params, state);
                        const auto descriptor = References::plugin (c.params.requiredString ("name"),
                                                                    state.pluginCatalog().available(), "effect", "name");
                        const auto before = c.params.integer ("before");
                        const auto existing = pluginsOf (chain.chain, state);
                        if (before && (*before < 1 || *before > (juce::int64) existing.size()))
                            throw ControlError::invalid ("before", "a slot from 1 to " + juce::String ((int) existing.size()));
                        stoppedForPlugins (state);
                        state.insertPlugin (descriptor, chain.chain);
                        juce::String added;
                        for (const auto& p : pluginsOf (chain.chain, state))
                            if (std::none_of (existing.begin(), existing.end(), [&] (const auto& e) { return e.id == p.id; }))
                                added = p.id;
                        if (added.isEmpty())
                            throw ControlError (ControlError::Reason::internalError, "The plug-in was not inserted.");
                        if (before)
                            state.dropPlugin (added, existing[(size_t) *before - 1].id, chain.chain);
                        auto result = chainJSON (chain, state);
                        set (result, "inserted", added);
                        return result;
                    } });

    registry.add ({ "plugin.remove", "Removes an insert with its settings.",
                    chainEntries ({}, true), { "plugin" },
                    Attribute::needsProject | Attribute::mutating | Attribute::destructive | Attribute::stoppedOnly,
                    [] (Context& c) -> std::optional<juce::String>
                    {
                        juce::String name = "the plug-in";
                        try { name = targetOf (c.params, c.state).plugin.name; } catch (const ControlError&) {}
                        return "Removing " + name + " loses its settings (not undoable). plugin.get_state first keeps them.";
                    },
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto target = targetOf (c.params, state);
                        if (! target.chain)
                            throw ControlError::invalid ("plugin", "an insert (use track.set_instrument for instruments)");
                        stoppedForPlugins (state);
                        state.removePlugin (target.plugin.id);
                        return chainJSON (*target.chain, state);
                    } });

    registry.add ({ "plugin.move", "Moves an insert before another slot of the same chain, or to the end (before omitted).",
                    chainEntries ({ { "before", Schema::integer ("Slot number (from 1).") } }, true), { "plugin" },
                    Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto target = targetOf (c.params, state);
                        if (! target.chain)
                            throw ControlError::invalid ("plugin", "an insert");
                        const auto plugins = pluginsOf (target.chain->chain, state);
                        juce::String beforeID;
                        if (const auto before = c.params.integer ("before"))
                        {
                            if (*before < 1 || *before > (juce::int64) plugins.size())
                                throw ControlError::invalid ("before", "a slot from 1 to " + juce::String ((int) plugins.size()));
                            beforeID = plugins[(size_t) *before - 1].id;
                        }
                        stoppedForPlugins (state);
                        if (beforeID != target.plugin.id)
                            state.dropPlugin (target.plugin.id, beforeID, target.chain->chain);
                        return chainJSON (*target.chain, state);
                    } });

    registry.add ({ "plugin.set_enabled", "Turns an insert on or off (bypass).",
                    chainEntries ({ { "value", Schema::boolean ("On.") } }, true), { "plugin", "value" },
                    Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto target = targetOf (c.params, state);
                        const auto value = c.params.boolean ("value");
                        if (! value)
                            throw ControlError::invalid ("value", "true or false");
                        if (! target.chain)
                            throw ControlError::invalid ("plugin", "an insert");
                        if (target.plugin.enabled != *value)
                            state.togglePlugin (target.plugin.id);
                        return chainJSON (*target.chain, state);
                    } });

    registry.add ({ "plugin.open_ui", "Opens a plug-in's (or instrument's) window, as the user does.",
                    chainEntries ({}, true), {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto target = targetOf (c.params, c.state);
                        c.state.openPluginUI (target.plugin.id);
                        return obj ({ { "opened", target.plugin.name } });
                    } });

    registry.add ({ "plugin.close_ui", "Closes a plug-in's (or instrument's) window.",
                    chainEntries ({}, true), {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto target = targetOf (c.params, c.state);
                        if (c.state.onClosePluginUI)
                            c.state.onClosePluginUI (target.plugin.id);
                        return obj ({ { "closed", target.plugin.name } });
                    } });

    // Parameters ---------------------------------------------------------------------

    registry.add ({ "plugin.list_params",
                    "A plug-in's parameters: param (address / ID), name, value, range, unit, shown text, choices. Built-in effects' values are in the parameter's own units (min...max); VST3 values are normalized 0...1. Optional name filter.",
                    chainEntries ({ { "query", Schema::string ("Only names containing this.") } }, true), {},
                    Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto target = targetOf (c.params, state);
                        const auto query = c.params.string ("query").value_or ("");
                        const auto live = liveOf (target, state);
                        auto parameters = arr();
                        if (live.builtIn != nullptr)
                        {
                            for (const auto& p : live.builtIn->kernel().parameters())
                                if (query.isEmpty() || p.displayName.containsIgnoreCase (query))
                                    append (parameters, builtInParameterJSON (p, *live.builtIn));
                        }
                        else
                        {
                            for (auto* p : live.plugin->getParameters())
                                if (query.isEmpty() || p->getName (256).containsIgnoreCase (query))
                                    append (parameters, pluginParameterJSON (*p));
                        }
                        return obj ({ { "plugin", target.plugin.name }, { "place", target.place() }, { "params", parameters } });
                    } });

    registry.add ({ "plugin.get_param", "One parameter's value and shown text.",
                    chainEntries ({ { "param", paramValueSchema() } }, true), { "param" }, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto target = targetOf (c.params, state);
                        const auto live = liveOf (target, state);
                        const auto value = c.params.raw ("param");
                        if (live.builtIn != nullptr)
                            return builtInParameterJSON (builtInParameter (value, *live.builtIn), *live.builtIn);
                        return pluginParameterJSON (pluginParameter (value, *live.plugin));
                    } });

    registry.add ({ "plugin.set_param",
                    "Sets parameters, as the user turning them in the plug-in's window (not undoable). 'value' is in the parameter's units (built-in effects) or normalized 0...1 (VST3); for a parameter with choices, the choice's text also works. Several at once: 'params': [{param, value}, ...].",
                    chainEntries ({
                        { "param", paramValueSchema() },
                        { "value", anyValue ("New value (or a choice's text).", { "number", "string", "boolean" }) },
                        { "params", Schema::withDescription (obj ({ { "type", "array" }, { "items", obj ({ { "type", "object" } }) } }),
                                                             "[{param, value}, ...]") } }, true),
                    {}, Attribute::needsProject | Attribute::mutating | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        const auto target = targetOf (params, state);
                        std::vector<std::pair<juce::var, juce::var>> changes;
                        if (const auto list = params.array ("params"))
                        {
                            for (int i = 0; i < list->size(); ++i)
                            {
                                const auto& item = list->getReference (i);
                                auto* object = item.getDynamicObject();
                                if (object == nullptr || ! object->hasProperty ("param") || ! object->hasProperty ("value"))
                                    throw ControlError::invalid ("params[" + juce::String (i) + "]", "{param, value}");
                                changes.emplace_back (object->getProperty ("param"), object->getProperty ("value"));
                            }
                        }
                        else
                        {
                            if (! params.has ("param"))
                                throw ControlError::missing ("param");
                            if (! params.has ("value"))
                                throw ControlError::missing ("value");
                            changes.emplace_back (params.raw ("param"), params.raw ("value"));
                        }

                        const auto live = liveOf (target, state);
                        auto results = arr();
                        if (live.builtIn != nullptr)
                        {
                            // Check everything before changing anything.
                            std::vector<std::pair<const fx::Parameter*, float>> resolved;
                            for (const auto& [param, value] : changes)
                            {
                                const auto& parameter = builtInParameter (param, *live.builtIn);
                                std::optional<double> number;
                                if (Params::isNumber (value))
                                    number = (double) value;
                                else if (value.isBool())
                                    number = (bool) value ? 1.0 : 0.0;
                                else if (value.isString())
                                {
                                    const auto text = value.toString();
                                    for (int i = 0; i < parameter.valueStrings.size(); ++i)
                                        if (parameter.valueStrings[i].equalsIgnoreCase (text))
                                            number = (double) parameter.minimum + i;
                                    if (! number)
                                        number = Params::numberFromString (text);
                                    if (! number)
                                        if (const auto parsed = parameter.valueFromString (text))
                                            number = (double) *parsed;
                                }
                                if (! number)
                                    throw ControlError::invalid ("value", "a number" + (parameter.valueStrings.isEmpty() ? juce::String()
                                                                     : " or one of " + parameter.valueStrings.joinIntoString (", ")));
                                if (*number < parameter.minimum - 1e-6 || *number > parameter.maximum + 1e-6)
                                    throw ControlError::invalid ("value", "from " + juce::String (parameter.minimum) + " to "
                                                                              + juce::String (parameter.maximum) + " for " + parameter.displayName);
                                resolved.emplace_back (&parameter, (float) *number);
                            }
                            for (const auto& [parameter, value] : resolved)
                            {
                                live.builtIn->setParameter (parameter->address, value);
                                append (results, builtInParameterJSON (*parameter, *live.builtIn));
                            }
                        }
                        else
                        {
                            std::vector<std::pair<juce::AudioProcessorParameter*, float>> resolved;
                            for (const auto& [param, value] : changes)
                            {
                                auto& parameter = pluginParameter (param, *live.plugin);
                                std::optional<double> number;
                                if (Params::isNumber (value))
                                    number = (double) value;
                                else if (value.isBool())
                                    number = (bool) value ? 1.0 : 0.0;
                                else if (value.isString())
                                {
                                    const auto text = value.toString();
                                    number = Params::numberFromString (text);
                                    if (! number && isStepped (parameter) && parameter.getNumSteps() > 1)
                                    {
                                        // A choice by its shown text.
                                        const int steps = parameter.getNumSteps();
                                        for (int step = 0; step < steps && ! number; ++step)
                                        {
                                            const double normalized = (double) step / (double) (steps - 1);
                                            if (parameter.getText ((float) normalized, 256).equalsIgnoreCase (text))
                                                number = normalized;
                                        }
                                    }
                                }
                                if (! number || *number < 0.0 || *number > 1.0)
                                    throw ControlError::invalid ("value", "a normalized value 0...1 for " + parameter.getName (256));
                                resolved.emplace_back (&parameter, (float) *number);
                            }
                            for (const auto& [parameter, value] : resolved)
                            {
                                parameter->beginChangeGesture();
                                parameter->setValueNotifyingHost (value);
                                parameter->endChangeGesture();
                                append (results, pluginParameterJSON (*parameter));
                            }
                        }
                        return obj ({ { "plugin", target.plugin.name }, { "params", results } });
                    } });

    // Presets and states -------------------------------------------------------------

    registry.add ({ "plugin.list_presets",
                    "A VST3 plug-in's programs (number, name), plus \"guide\" (what each preset sounds like; for drums the note map and playable range) when Documents\\MyDAW\\AIGuides\\<plug-in name>.md exists: choose from it instead of trying presets. Built-in effects have no presets.",
                    chainEntries ({}, true), {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto target = targetOf (c.params, state);
                        const auto live = liveOf (target, state);
                        if (live.builtIn != nullptr)
                            throw ControlError::invalid ("plugin", "a VST3 plug-in (built-in effects have no presets)");
                        auto result = obj ({ { "plugin", target.plugin.name }, { "factory", programs (*live.plugin) }, { "user", arr() } });
                        if (live.plugin->getNumPrograms() > 1)
                        {
                            const int current = live.plugin->getCurrentProgram();
                            set (result, "current", obj ({ { "number", current }, { "name", live.plugin->getProgramName (current) } }));
                        }
                        if (const auto guide = presetGuide (target.plugin.name))
                            set (result, "guide", *guide);
                        return result;
                    } });

    registry.add ({ "plugin.load_preset", "Loads a VST3 program by number or name.",
                    chainEntries ({ { "preset", anyValue ("Preset number or name.", { "integer", "string" }) } }, true),
                    { "preset" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto target = targetOf (c.params, state);
                        const auto live = liveOf (target, state);
                        if (live.builtIn != nullptr)
                            throw ControlError::invalid ("plugin", "a VST3 plug-in");
                        auto& plugin = *live.plugin;
                        const auto value = c.params.raw ("preset");
                        const int count = plugin.getNumPrograms();
                        int found = -1;
                        if (Params::isNumber (value))
                        {
                            const int number = (int) (double) value;
                            if (number >= 0 && number < count)
                                found = number;
                        }
                        else if (value.isString())
                        {
                            const auto text = value.toString();
                            for (int i = 0; i < count && found < 0; ++i)
                                if (plugin.getProgramName (i) == text)
                                    found = i;
                            for (int i = 0; i < count && found < 0; ++i)
                                if (plugin.getProgramName (i).equalsIgnoreCase (text))
                                    found = i;
                            if (found < 0 && text.isNotEmpty() && text.containsOnly ("0123456789") && text.getIntValue() < count)
                                found = text.getIntValue();
                        }
                        if (found < 0 || count <= 1)
                            throw ControlError (ControlError::Reason::notFound, "No preset " + value.toString() + ".", "preset",
                                                "List them with plugin.list_presets.");
                        plugin.setCurrentProgram (found);
                        return obj ({ { "plugin", target.plugin.name },
                                      { "preset", obj ({ { "number", found }, { "name", plugin.getProgramName (found) } }) } });
                    } });

    registry.add ({ "plugin.get_state",
                    "A plug-in's whole state (base64), to put back later with plugin.set_state (e.g. before trying parameter changes).",
                    chainEntries ({}, true), {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto target = targetOf (c.params, state);
                        std::optional<juce::MemoryBlock> data;
                        if (auto slot = state.engine().pluginSlot (target.plugin.id))
                            data = slot->captureState();
                        else if (auto instrument = state.engine().instrumentSlotForPlugin (target.plugin.id))
                            data = instrument->captureState();
                        if (! data)
                            throw ControlError (ControlError::Reason::busy, target.plugin.name + " has no state yet.", {}, "Try again in a moment.");
                        return obj ({ { "plugin", target.plugin.name }, { "id", target.plugin.id },
                                      { "format", formatName (target.plugin) }, { "state", data->toBase64Encoding() } });
                    } });

    registry.add ({ "plugin.set_state", "Puts back a state taken with plugin.get_state (same plug-in type).",
                    chainEntries ({ { "state", Schema::string ("Base64 from plugin.get_state.") } }, true), { "state" },
                    Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto target = targetOf (c.params, state);
                        juce::MemoryBlock data;
                        if (! data.fromBase64Encoding (c.params.requiredString ("state")) || data.isEmpty())
                            throw ControlError::invalid ("state", "base64 text from plugin.get_state");
                        liveOf (target, state);
                        bool restored = false;
                        if (auto slot = state.engine().pluginSlot (target.plugin.id))
                            restored = slot->restoreState (data);
                        else if (auto instrument = state.engine().instrumentSlotForPlugin (target.plugin.id))
                            restored = instrument->restoreState (data);
                        if (! restored)
                            throw ControlError (ControlError::Reason::invalidParams, target.plugin.name + " did not accept the state.", "state");
                        return obj ({ { "plugin", target.plugin.name }, { "restored", true } });
                    } });
}
} // namespace mydaw::control
