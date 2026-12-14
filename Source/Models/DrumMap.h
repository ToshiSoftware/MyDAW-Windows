// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// How a drum instrument's keys are grouped in the piano roll (DrumMap.swift,
// DrumRollLayout.swift), from JSON files in Documents\MyDAW\DrumMaps, the same
// files as on the Mac. MyDAW ships no maps: without one for the track's
// instrument, the piano roll shows plain keys.
//
// A map names its instrument by the Audio Unit's four-character subtype and
// manufacturer codes. It belongs to an instrument whose descriptor carries
// those codes (a project from the Mac), or to a VST3 instrument whose class
// ID JUCE made from the same codes: "ABCDEF01 9182FAEB" followed by the
// manufacturer and plug-in codes (JUCE's VST3 component ID, as our scanner
// writes it). An optional "vst3ClassID" key names any other VST3 class.

#pragma once

#include "ProjectDocument.h"

#include <functional>
#include <optional>
#include <set>

namespace mydaw
{
struct DrumMap
{
    struct Hit
    {
        int note = 0;
        juce::String name;
        /** False for a note that is not another way of striking: the same
            sound as another note, or a choke. */
        bool isVariation = true;
    };

    struct Drum
    {
        juce::String id, name;
        std::vector<Hit> hits;
        /** The next way of striking from note, step hits along (negative:
            towards the start); nullopt at the drum's end. */
        std::optional<int> variation (int note, int step) const;
    };

    juce::String subtype, manufacturer;
    std::optional<juce::String> vst3ClassID;
    std::vector<Drum> drums;
    /** Optional: for output bus n + 1, the address of the parameter holding its pan. */
    std::vector<juce::uint64> outputBusPanAddresses;

    /** Reads a map; nullopt (and why in error) when the file is not one. */
    static std::optional<DrumMap> parse (const juce::String& json, juce::String& error);
    /** "MyDA" → 0x4d794441; 0 for text that is not four ASCII characters. */
    static juce::uint32 fourCC (const juce::String& text);
    /** JUCE's VST3 component class ID for these codes, as 32 hex digits. */
    static juce::String juceVST3ClassID (juce::uint32 manufacturer, juce::uint32 pluginCode);
    bool matches (const TrackPluginDescriptor& instrument) const;

    /** Documents\MyDAW\DrumMaps. */
    static juce::File folder();
    /** Every readable map of folder, read once per launch. */
    static const std::vector<DrumMap>& all();
    /** The first map of maps for the instrument. */
    static const DrumMap* find (const std::vector<DrumMap>& maps, const TrackPluginDescriptor& instrument);
};

/** The piano roll's rows for a drum instrument: the hits grouped by drum,
    instead of one row per pitch. Only the display order changes; the notes
    keep their numbers. A folded drum is one row holding all its notes. Pitches
    of the clip that are no hit of the kit get rows at the end ("Other"), so
    every note stays visible. */
struct DrumRollLayout
{
    struct Group
    {
        juce::String id, name;
        int firstRow = 0, rowCount = 0;
        bool isFolded = false;
    };

    struct Row
    {
        int group = 0;
        /** The hit; on a folded drum, its first hit (a new note lands there). */
        int pitch = 0;
        juce::String name;
        bool isVariation = true;
    };

    static inline const juce::String otherGroupID { "other" };

    std::vector<Group> groups;
    std::vector<Row> rows;
    /** What the layout was made from, to tell whether it is still right. */
    std::set<juce::String> folded;
    std::vector<int> otherPitches;

    DrumRollLayout (std::vector<DrumMap::Drum> drums, std::set<juce::String> folded, std::vector<int> otherPitches,
                    const juce::String& otherName, const std::function<juce::String (int)>& noteName);

    /** The clip's pitches that are no hit of the kit, highest first. */
    static std::vector<int> otherPitchesOf (const std::set<int>& pitches, const std::vector<DrumMap::Drum>& drums);

    /** Its row; a pitch without one (only until the layout is remade) is on the last row. */
    int rowOfPitch (int pitch) const;
    std::optional<juce::String> hitName (int pitch) const;
    /** "HiHat Closed Tip": the drum's name and the hit's. */
    std::optional<juce::String> fullName (int pitch) const;
    /** The next way of striking the same drum; nullopt at the drum's end and
        for a pitch no hit of the kit. With crossesDrums the end leads on to
        the nearest way of striking of the next drum along. */
    std::optional<int> variation (int pitch, int step, bool crossesDrums = false) const;

private:
    std::vector<DrumMap::Drum> drums;
    std::vector<int> rowOf, drumOf;
    std::vector<std::optional<juce::String>> hitNames;
};
} // namespace mydaw
