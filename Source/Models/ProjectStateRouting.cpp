// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Buses, where each channel's output goes, and an instrument's output buses
// as channels of their own (ProjectState+OutputRouting.swift,
// ProjectState+InstrumentOutputs.swift).
//
// Every channel sends its output to MASTER or into another channel's fader. A
// bus is a mixer channel of kind "bus", with no clips of its own. An
// instrument output channel ("instrumentOutput") plays one of its instrument
// track's output buses (1 and up); the mixer shows it right after that track
// and the arranger does not show it. It can also go to its own instrument
// track's fader. Destinations never form a loop.
//
// The engine plays all of this already (AudioEngine::resolvedDestination and
// the instruments' enabled buses); these are the operations of the mixer.
// As on the Mac, none of them is an undo step.

#include "ProjectState.h"
#include "ClipEditing.h"
#include "DrumMap.h"
#include "Localization.h"
#include "../Audio/AudioEngine.h"
#include "../Audio/InstrumentHost.h"

#include <algorithm>

namespace mydaw
{
// Buses and output destinations -------------------------------------------------------

std::vector<TrackDocument*> ProjectState::buses()
{
    std::vector<TrackDocument*> result;
    for (auto& t : doc.tracks)
        if (t.kind == "bus")
            result.push_back (&t);
    return result;
}

bool ProjectState::canChangeRouting() const
{
    // Routing changes rebuild the graph: not during transport.
    return ! audioEngine->isPlaying() && ! audioEngine->isRecording();
}

void ProjectState::addBus()
{
    if (! canChangeRouting())
        return;
    const int number = (int) buses().size() + 1;
    TrackDocument bus;
    bus.id = ClipEdit::newID();
    bus.kind = "bus";
    bus.name = trFormat ("Bus %lld", { juce::String (number) });
    bus.color = defaultTrackColor (number - 1);
    doc.tracks.push_back (bus);
    applyRows (rows());
    syncEngine();
    sendChangeMessage();
}

void ProjectState::confirmDeleteBus (const juce::String& id)
{
    auto* bus = track (id);
    if (! canChangeRouting() || bus == nullptr || bus->kind != "bus")
        return;
    confirmDeletion (bus->name,
                     tr ("The bus's plug-ins and sends will be removed, and channels going to it will go to MASTER. This cannot be undone."),
                     [weak = juce::WeakReference<ProjectState> (this), id]
                     {
                         if (auto* self = weak.get(); self != nullptr && self->canChangeRouting())
                             self->deleteTrack (id);
                     });
}

bool ProjectState::reaches (const TrackDocument& start, const juce::String& trackID)
{
    // Whether start's output comes (through any channels) to the track.
    const TrackDocument* current = &start;
    for (size_t steps = 0; current != nullptr && steps <= doc.tracks.size(); ++steps)
    {
        if (current->id == trackID)
            return true;
        current = current->outputDestinationID.has_value() ? track (*current->outputDestinationID) : nullptr;
    }
    return false;
}

std::vector<TrackDocument*> ProjectState::outputDestinations (const juce::String& trackID)
{
    auto* t = track (trackID);
    if (t == nullptr)
        return {};
    // Buses, and for an instrument output its own instrument track first;
    // never the channel itself or anything that comes back to it.
    auto choices = buses();
    if (t->parentTrackID.has_value())
        if (auto* parent = track (*t->parentTrackID))
            choices.insert (choices.begin(), parent);
    choices.erase (std::remove_if (choices.begin(), choices.end(),
                                   [&] (TrackDocument* c) { return reaches (*c, trackID); }),
                   choices.end());
    return choices;
}

void ProjectState::setOutputDestination (const juce::String& trackID, const std::optional<juce::String>& destinationID)
{
    auto* t = track (trackID);
    if (! canChangeRouting() || t == nullptr || t->outputDestinationID == destinationID)
        return;
    if (destinationID.has_value())
    {
        const auto choices = outputDestinations (trackID);
        if (std::none_of (choices.begin(), choices.end(), [&] (TrackDocument* c) { return c->id == *destinationID; }))
            return;
    }
    t->outputDestinationID = destinationID;
    syncEngine();
    sendChangeMessage();
}

// Instrument outputs (para-out) ------------------------------------------------------

std::vector<TrackDocument*> ProjectState::instrumentOutputs (const juce::String& parentID)
{
    std::vector<TrackDocument*> result;
    for (auto& t : doc.tracks)
        if (t.parentTrackID == parentID)
            result.push_back (&t);
    return result;
}

std::vector<ProjectState::InstrumentOutputChoice> ProjectState::instrumentOutputBuses (const juce::String& trackID)
{
    // The buses the track's instrument offers beyond its main one, once it is loaded.
    auto* t = track (trackID);
    auto slot = audioEngine->instrumentSlot (trackID);
    if (t == nullptr || slot == nullptr)
        return {};
    // A drum map may name the parameter holding each output's pan: the channel
    // starts where the sound was in the instrument's own mix.
    std::vector<juce::uint64> panAddresses;
    if (t->instrument.has_value())
        if (auto* map = DrumMap::find (DrumMap::all(), *t->instrument))
            panAddresses = map->outputBusPanAddresses;
    auto panOf = [&] (int index) -> float
    {
        if (index - 1 >= (int) panAddresses.size())
            return 0.0f;
        const auto address = juce::String ((juce::int64) panAddresses[(size_t) (index - 1)]);
        for (auto* parameter : slot->plugin().getParameters())
            if (auto* hosted = dynamic_cast<juce::HostedAudioProcessorParameter*> (parameter))
                if (hosted->getParameterID() == address)
                    // A pan of -1 … 1, as the plug-in's normalised value.
                    return juce::jlimit (-1.0f, 1.0f, parameter->getValue() * 2.0f - 1.0f);
        return 0.0f;
    };
    std::vector<InstrumentOutputChoice> result;
    for (const auto& bus : slot->extraOutputBuses())
        result.push_back ({ bus.index,
                            bus.name.isNotEmpty() ? bus.name : trFormat ("Output %lld", { juce::String (bus.index + 1) }),
                            panOf (bus.index) });
    return result;
}

int ProjectState::instrumentOutputBusCount (const juce::String& trackID) const
{
    auto slot = audioEngine->instrumentSlot (trackID);
    return slot != nullptr ? (int) slot->extraOutputBuses().size() : 0;
}

void ProjectState::toggleOutputChannelsHidden (const juce::String& parentID)
{
    // Hidden channels keep sounding; a hidden one stops being the current one or in the group.
    auto* parent = track (parentID);
    if (parent == nullptr)
        return;
    parent->areOutputChannelsHidden = ! parent->areOutputChannelsHidden;
    if (parent->areOutputChannelsHidden)
    {
        std::set<juce::String> hidden;
        for (auto* output : instrumentOutputs (parentID))
            hidden.insert (output->id);
        if (doc.selectedTrackId.has_value() && hidden.count (*doc.selectedTrackId) > 0)
            doc.selectedTrackId = parentID;
        for (const auto& id : hidden)
            mixerGroup.erase (id);
    }
    sendChangeMessage();
}

void ProjectState::setInstrumentOutput (const juce::String& parentID, const InstrumentOutputChoice& bus, bool isOn)
{
    // Gives the bus its own channel, or takes it away (its sound goes wherever
    // the instrument sends it then: for a drum kit, back to the mix).
    auto* parent = track (parentID);
    if (! canChangeInstrument() || parent == nullptr || parent->kind != "instrument")
        return;
    if (isOn)
        addInstrumentOutputs ({ bus }, parentID);
    else
        removeInstrumentOutputs (parentID, bus.index);
    syncEngine();
    sendChangeMessage();
}

void ProjectState::setAllInstrumentOutputs (const juce::String& parentID, bool isOn)
{
    auto* parent = track (parentID);
    if (! canChangeInstrument() || parent == nullptr || parent->kind != "instrument")
        return;
    if (isOn)
        addInstrumentOutputs (instrumentOutputBuses (parentID), parentID);
    else
        removeInstrumentOutputs (parentID, std::nullopt);
    syncEngine();
    sendChangeMessage();
}

void ProjectState::addInstrumentOutputs (const std::vector<InstrumentOutputChoice>& outputBuses, const juce::String& parentID)
{
    auto* parent = track (parentID);
    if (parent == nullptr)
        return;
    std::set<juce::int64> taken;
    for (auto* output : instrumentOutputs (parentID))
        taken.insert (output->outputBus);
    const auto color = parent->color;
    const auto folderID = parent->folderID;
    for (const auto& bus : outputBuses)
    {
        if (taken.count (bus.index) > 0)
            continue;
        TrackDocument channel;
        channel.id = ClipEdit::newID();
        channel.kind = "instrumentOutput";
        channel.name = bus.name;
        channel.pan = bus.defaultPan;
        channel.color = color;
        channel.parentTrackID = parentID;
        channel.outputBus = bus.index;
        // Through the instrument's own fader to wherever it goes.
        channel.outputDestinationID = parentID;
        channel.folderID = folderID;
        doc.tracks.push_back (channel);   // parent may move: not used below
    }
    // applyRows puts them right after their instrument track.
    applyRows (rows());
}

void ProjectState::removeInstrumentOutputs (const juce::String& parentID, std::optional<int> busIndex)
{
    std::set<juce::String> removed;
    for (auto* output : instrumentOutputs (parentID))
        if (! busIndex.has_value() || output->outputBus == *busIndex)
            removed.insert (output->id);
    if (removed.empty())
        return;
    auto list = rows();
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const Row& r) { return ! r.isFolder && removed.count (r.id) > 0; }),
                list.end());
    applyRows (list);
    // Channels that went to a removed one go to MASTER.
    for (auto& other : doc.tracks)
        if (other.outputDestinationID.has_value() && track (*other.outputDestinationID) == nullptr)
            other.outputDestinationID.reset();
    for (const auto& id : removed)
    {
        clipSelection.erase (id);
        mixerGroup.erase (id);
    }
    if (doc.selectedTrackId.has_value() && track (*doc.selectedTrackId) == nullptr)
        doc.selectedTrackId = parentID;
}

std::vector<ProjectState::Row> ProjectState::withChildTracksInPlace (const std::vector<Row>& list)
{
    // Each instrument output right after its instrument track, in bus order,
    // in its folder; an output whose track is gone is dropped. The same for
    // takes and their audio track, in number order.
    std::map<juce::String, std::vector<TrackDocument*>> outputs;
    std::vector<Row> result;
    bool any = false;
    for (const auto& row : list)
    {
        auto* t = row.isFolder ? nullptr : track (row.id);
        if (t != nullptr && (t->kind == "instrumentOutput" || t->kind == "take") && t->parentTrackID.has_value())
        {
            outputs[*t->parentTrackID].push_back (t);
            any = true;
        }
        else
            result.push_back (row);
    }
    if (! any)
        return list;
    for (size_t index = 0; index < result.size(); ++index)
    {
        if (result[index].isFolder)
            continue;
        auto it = outputs.find (result[index].id);
        if (it == outputs.end())
            continue;
        auto* parent = track (result[index].id);
        auto children = it->second;
        std::stable_sort (children.begin(), children.end(),
                          [] (const TrackDocument* a, const TrackDocument* b) { return a->outputBus < b->outputBus; });
        std::vector<Row> inserted;
        for (auto* child : children)
        {
            child->folderID = parent != nullptr ? parent->folderID : std::nullopt;
            inserted.push_back ({ false, child->id });
        }
        result.insert (result.begin() + (std::ptrdiff_t) index + 1, inserted.begin(), inserted.end());
        index += inserted.size();
    }
    return result;
}
} // namespace mydaw
