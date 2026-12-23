// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Volume automation, the [A] line of tracks and MASTER
// (AutomationCommands.swift; docs/AI_CONTROL_PLAN §5.10). Point edits are
// Undo steps, as in the UI.

#include "CommandHelpers.h"

#include "../Models/ClipEditing.h"
#include "../Models/VolumeAutomation.h"

#include <cmath>

namespace mydaw::control
{
namespace
{
/** The UI keeps dots at least this far apart. */
constexpr double spacing = 0.001;

juce::var ownerProperties (std::initializer_list<Entry> extra = {})
{
    auto props = Schema::properties (extra);
    set (props, "track", Schema::track());
    set (props, "master", Schema::boolean ("MASTER's line instead of a track's."));
    return props;
}

juce::var pointsSchema()
{
    return obj ({ { "type", "array" }, { "items", obj ({ { "type", "object" } }) },
                  { "description", juce::String::fromUTF8 ("[{at: position, db: level in dB (\"-inf\" \xe2\x80\xa6 +12), curve: optional -1 \xe2\x80\xa6 1, the shape of the line from this point to the next: 0 straight (default), positive bulges upwards, negative downwards (e.g. 0.5 for a fade-in that rises quickly, -0.5 for a fade-out that drops quickly)}, \xe2\x80\xa6]") } });
}

struct Owner
{
    juce::String id;     // a track ID or ProjectState::masterAutomationID
    juce::String name;
};

Owner owner (const Params& params, ProjectState& state)
{
    if (params.boolean ("master").value_or (false))
        return { ProjectState::masterAutomationID, "MASTER" };
    if (! params.has ("track"))
        throw ControlError::invalid ("track", "given (or 'master': true)");
    const auto& t = References::track (params.raw ("track"), state);
    return { t.id, t.name };
}

std::vector<VolumeAutomationPoint>& pointsOf (ProjectState& state, const Owner& o)
{
    if (o.id == ProjectState::masterAutomationID)
        return state.document().masterVolumeAutomation;
    return state.track (o.id)->volumeAutomation;
}

bool isEnabled (ProjectState& state, const Owner& o)
{
    if (o.id == ProjectState::masterAutomationID)
        return state.document().isMasterVolumeAutomationEnabled;
    return state.track (o.id)->isVolumeAutomationEnabled;
}

double level (const juce::var& value, const juce::String& field)
{
    if (value.isString())
    {
        const auto text = value.toString().trim().toLowerCase();
        if (text == "-inf" || text == "-infinity" || text == juce::String::fromUTF8 ("-\xe2\x88\x9e"))
            return 0.0;
    }
    std::optional<double> db;
    if (Params::isNumber (value))
        db = (double) value;
    else if (value.isString())
        db = Params::numberFromString (value.toString());
    if (! db)
        throw ControlError::invalid (field, "a level in dB or \"-inf\"");
    if (! std::isfinite (*db) || *db > VolumeAutomationScale::maximumDB + 0.001)
        throw ControlError::invalid (field, "at most +" + juce::String ((int) VolumeAutomationScale::maximumDB) + " dB");
    return VolumeAutomationScale::levelForDB (*db);
}

juce::var json (ProjectState& state, const Owner& o)
{
    auto points = arr();
    for (const auto& point : pointsOf (state, o))
    {
        auto entry = obj ({ { "at", Units::positionJSON (point.time, state) },
                            { "db", VolumeAutomationScale::text (point.level) } });
        if (point.curve != 0.0)
            set (entry, "curve", rounded (point.curve, 3));
        append (points, entry);
    }
    return obj ({ { "owner", o.name }, { "enabled", isEnabled (state, o) }, { "points", points } });
}

std::vector<VolumeAutomationPoint> parsePoints (const Params& params, ProjectState& state)
{
    const auto list = params.array ("points");
    if (! list)
        throw ControlError::missing ("points");
    std::vector<VolumeAutomationPoint> points;
    for (int index = 0; index < list->size(); ++index)
    {
        const auto& item = list->getReference (index);
        const auto field = "points[" + juce::String (index) + "]";
        auto* object = item.getDynamicObject();
        if (object == nullptr || ! object->hasProperty ("at") || ! object->hasProperty ("db"))
            throw ControlError::invalid (field, "{at, db}");
        VolumeAutomationPoint point;
        point.id = ClipEdit::newID();
        if (object->hasProperty ("curve"))
        {
            const auto value = object->getProperty ("curve");
            if (! Params::isNumber (value) || ! std::isfinite ((double) value) || std::abs ((double) value) > 1.0)
                throw ControlError::invalid (field + ".curve", "a number from -1 to 1");
            point.curve = (double) value;
        }
        point.time = Units::secondsFrom (object->getProperty ("at"), state, field + ".at");
        point.level = level (object->getProperty ("db"), field + ".db");
        points.push_back (point);
    }
    std::stable_sort (points.begin(), points.end(), [] (const auto& a, const auto& b) { return a.time < b.time; });
    for (size_t i = 1; i < points.size(); ++i)
        if (points[i].time - points[i - 1].time < spacing)
            throw ControlError::invalid ("points", "points at different positions (1 ms apart at least)");
    return points;
}

/** The engine and the views follow a changed line. */
void update (ProjectState& state)
{
    state.engine().updateVolumeAutomation (state.document());
    state.sendChangeMessage();
}

/** Replaces the dots in [start, end) (all when both are nullopt) as one Undo step. */
void replace (ProjectState& state, const Owner& o, const std::vector<VolumeAutomationPoint>& added,
              std::optional<double> start, std::optional<double> end)
{
    {
        EditStep step (state, false);
        auto& points = pointsOf (state, o);
        std::vector<VolumeAutomationPoint> kept;
        for (const auto& point : points)
        {
            const bool inside = (! start || point.time >= *start) && (! end || point.time < *end);
            if (inside)
                continue;
            // A new dot takes the place of one too close to it.
            const bool replaced = std::any_of (added.begin(), added.end(),
                                               [&point] (const auto& n) { return std::abs (n.time - point.time) < spacing; });
            if (! replaced)
                kept.push_back (point);
        }
        kept.insert (kept.end(), added.begin(), added.end());
        std::stable_sort (kept.begin(), kept.end(), [] (const auto& a, const auto& b) { return a.time < b.time; });
        points = std::move (kept);
    }
    update (state);
}
} // namespace

void registerAutomationCommands (CommandRegistry& registry)
{
    registry.add ({ "automation.get",
                    "A track's (or MASTER's) volume automation: whether [A] is on, and the points (position, dB). The line is apart from the fader: the gain is both.",
                    ownerProperties(), {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var { return json (c.state, owner (c.params, c.state)); } });

    registry.add ({ "automation.set_enabled",
                    "Turns a track's (or MASTER's) volume automation [A] on or off. Off, the line is kept but not played.",
                    ownerProperties ({ { "value", Schema::boolean ("On.") } }),
                    { "value" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto o = owner (c.params, state);
                        const auto value = c.params.boolean ("value");
                        if (! value)
                            throw ControlError::missing ("value");
                        if (isEnabled (state, o) != *value)
                            state.toggleVolumeAutomation (o.id);
                        return json (state, o);
                    } });

    registry.add ({ "automation.set_points",
                    "Replaces the automation points between 'start' and 'end' (default: all) with the given ones; the line runs straight between points. Turn [A] on with automation.set_enabled for it to play. One Undo step.",
                    ownerProperties ({ { "points", pointsSchema() }, { "start", Schema::position() }, { "end", Schema::position() } }),
                    { "points" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto o = owner (c.params, state);
                        const auto added = parsePoints (c.params, state);
                        replace (state, o, added, Units::position (c.params, "start", state), Units::position (c.params, "end", state));
                        return json (state, o);
                    } });

    registry.add ({ "automation.add_points", "Adds points (a point at the same position replaces the old one). One Undo step.",
                    ownerProperties ({ { "points", pointsSchema() } }),
                    { "points" }, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto o = owner (c.params, state);
                        const auto added = parsePoints (c.params, state);
                        // Nothing removed but the dots the new ones replace: an empty range.
                        replace (state, o, added, std::numeric_limits<double>::infinity(), std::nullopt);
                        return json (state, o);
                    } });

    registry.add ({ "automation.delete_points",
                    "Deletes the points between 'start' and 'end', or every point with 'all': true. One Undo step.",
                    ownerProperties ({ { "start", Schema::position() }, { "end", Schema::position() },
                                       { "all", Schema::boolean ("Delete every point.") } }),
                    {}, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto o = owner (c.params, state);
                        const auto start = Units::position (c.params, "start", state);
                        const auto end = Units::position (c.params, "end", state);
                        const bool all = c.params.boolean ("all").value_or (false);
                        if (! start && ! end && ! all)
                            throw ControlError::invalid ("start", "given (or 'end', or 'all': true)");
                        replace (state, o, {}, start, end);
                        return json (state, o);
                    } });
}
} // namespace mydaw::control
