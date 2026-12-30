// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// What the command files share: checks, references to clips, and the JSON of
// clips and notes.

#pragma once

#include "CommandRegistry.h"
#include "ControlReferences.h"

#include "../Audio/AudioEngine.h"
#include "../Models/MIDITiming.h"
#include "../Models/ProjectState.h"

namespace mydaw::control
{
/** RECORDING while recording. */
void notRecording (ProjectState& state);

/** One undo step around what happens while it lives, then the engine and
    views catch up (ClipCommands.edit). */
struct EditStep
{
    explicit EditStep (ProjectState& s, bool syncEngine = true) : state (s), sync (syncEngine) { state.beginClipEdit(); }
    ~EditStep() { state.endClipEdit (sync); }
    ProjectState& state;
    bool sync;
    JUCE_DECLARE_NON_COPYABLE (EditStep)
};

juce::var clipSchema();
/** The "take" that goes with a clip number. */
juce::var takeSchema();
/** A required on / off parameter (TrackCommands.cpp). */
bool requiredBool (const Params& params, const juce::String& key);
juce::var midiClipSchema();
/** A position parameter as a tick of the song, if it was given (MIDICommands.cpp). */
std::optional<juce::int64> tickParam (const Params& params, const juce::String& key, ProjectState& state);
/** {"anyOf": [string, number, object]} with a description. */
juce::var anyValue (const juce::String& description, const juce::StringArray& types = { "string", "number", "object" });

/** An audio clip named by key: its ID anywhere, or a number on "track". Returns track and clip IDs. */
std::pair<juce::String, juce::String> audioClipRef (const Params& params, ProjectState& state, const juce::String& key = "clip");
TrackDocument& audioTrack (const juce::var& value, ProjectState& state, const juce::String& field);
TrackDocument& instrumentTrack (const juce::var& value, ProjectState& state, const juce::String& field);
/** A MIDI clip by ID anywhere, or a number on "track". */
std::pair<juce::String, juce::String> midiClipRef (const Params& params, ProjectState& state, const juce::String& key = "clip");

juce::var clipJSON (const ClipDocument& clip, const TrackDocument& track, ProjectState& state);
/** A clip and, under "group", the ones on the group folder's other tracks that were changed with it. */
juce::var clipGroupJSON (const std::vector<FolderGroup::ClipRef>& clips, ProjectState& state);
juce::var midiClipJSON (const MIDIClipDocument& clip, const TrackDocument& track, ProjectState& state);
/** The clip's notes (all, or those of indices), positions on the timeline. */
juce::var notesJSON (const MIDIClipDocument& clip, ProjectState& state, const std::vector<int>* indices = nullptr);

/** Index of an ID in a vector of documents with an id member, or -1. */
template <typename T>
int indexOfID (const std::vector<T>& items, const juce::String& id)
{
    for (size_t i = 0; i < items.size(); ++i)
        if (items[i].id == id)
            return (int) i;
    return -1;
}

template <typename T>
T* findByID (std::vector<T>& items, const juce::String& id)
{
    const int index = indexOfID (items, id);
    return index < 0 ? nullptr : &items[(size_t) index];
}
} // namespace mydaw::control
