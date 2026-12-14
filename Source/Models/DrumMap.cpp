// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "DrumMap.h"

#include <algorithm>

namespace mydaw
{
std::optional<int> DrumMap::Drum::variation (int note, int step) const
{
    if (step == 0)
        return std::nullopt;
    int index = -1;
    for (int i = 0; i < (int) hits.size(); ++i)
        if (hits[(size_t) i].note == note)
        {
            index = i;
            break;
        }
    if (index < 0)
        return std::nullopt;
    int remaining = std::abs (step);
    std::optional<int> found;
    while (remaining > 0)
    {
        index += step > 0 ? 1 : -1;
        if (index < 0 || index >= (int) hits.size())
            break;
        if (hits[(size_t) index].isVariation)
        {
            found = hits[(size_t) index].note;
            --remaining;
        }
    }
    return found;
}

std::optional<DrumMap> DrumMap::parse (const juce::String& json, juce::String& error)
{
    juce::var root;
    const auto result = juce::JSON::parse (json, root);
    if (result.failed())
    {
        error = result.getErrorMessage();
        return std::nullopt;
    }
    auto* object = root.getDynamicObject();
    if (object == nullptr || ! root["subtype"].isString() || ! root["manufacturer"].isString() || ! root["drums"].isArray())
    {
        error = "subtype, manufacturer and drums are required";
        return std::nullopt;
    }
    DrumMap map;
    map.subtype = root["subtype"].toString();
    map.manufacturer = root["manufacturer"].toString();
    if (root["vst3ClassID"].isString())
        map.vst3ClassID = root["vst3ClassID"].toString();
    for (const auto& drumValue : *root["drums"].getArray())
    {
        if (! drumValue["id"].isString() || ! drumValue["name"].isString() || ! drumValue["hits"].isArray())
        {
            error = "a drum needs id, name and hits";
            return std::nullopt;
        }
        Drum drum;
        drum.id = drumValue["id"].toString();
        drum.name = drumValue["name"].toString();
        for (const auto& hitValue : *drumValue["hits"].getArray())
        {
            const auto& note = hitValue["note"];
            if (! (note.isInt() || note.isInt64() || note.isDouble()) || ! hitValue["name"].isString())
            {
                error = "a hit needs note and name";
                return std::nullopt;
            }
            Hit hit;
            hit.note = (int) note;
            hit.name = hitValue["name"].toString();
            if (hitValue.hasProperty ("isVariation"))
                hit.isVariation = (bool) hitValue["isVariation"];
            drum.hits.push_back (hit);
        }
        map.drums.push_back (std::move (drum));
    }
    if (auto* addresses = root["outputBusPanAddresses"].getArray())
        for (const auto& a : *addresses)
            map.outputBusPanAddresses.push_back ((juce::uint64) (juce::int64) a);
    return map;
}

juce::uint32 DrumMap::fourCC (const juce::String& text)
{
    const auto utf8 = text.toStdString();
    if (utf8.size() != 4)
        return 0;
    juce::uint32 code = 0;
    for (const char c : utf8)
        code = (code << 8) | (juce::uint8) c;
    return code;
}

juce::String DrumMap::juceVST3ClassID (juce::uint32 manufacturer, juce::uint32 pluginCode)
{
    auto hex = [] (juce::uint32 v) { return juce::String::toHexString ((juce::int64) v).paddedLeft ('0', 8); };
    return ("ABCDEF019182FAEB" + hex (manufacturer) + hex (pluginCode)).toUpperCase();
}

bool DrumMap::matches (const TrackPluginDescriptor& instrument) const
{
    const auto sub = fourCC (subtype);
    const auto maker = fourCC (manufacturer);
    if (sub != 0 && maker != 0 && (juce::uint32) instrument.componentSubType == sub
        && (juce::uint32) instrument.componentManufacturer == maker)
        return true;
    if (! instrument.pluginUID.has_value())
        return false;
    const auto uid = instrument.pluginUID->toUpperCase();
    if (vst3ClassID.has_value() && uid == vst3ClassID->removeCharacters ("-{} ").toUpperCase())
        return true;
    return sub != 0 && maker != 0 && uid == juceVST3ClassID (maker, sub);
}

juce::File DrumMap::folder()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("MyDAW").getChildFile ("DrumMaps");
}

const std::vector<DrumMap>& DrumMap::all()
{
    static const std::vector<DrumMap> maps = []
    {
        std::vector<DrumMap> result;
        auto files = folder().findChildFiles (juce::File::findFiles, false, "*.json");
        files.sort();
        for (const auto& file : files)
        {
            juce::String error;
            if (auto map = parse (file.loadFileAsString(), error))
                result.push_back (std::move (*map));
            else
                juce::Logger::writeToLog ("Drum map " + file.getFileName() + ": " + error);
        }
        return result;
    }();
    return maps;
}

const DrumMap* DrumMap::find (const std::vector<DrumMap>& maps, const TrackPluginDescriptor& instrument)
{
    for (const auto& map : maps)
        if (map.matches (instrument))
            return &map;
    return nullptr;
}

// DrumRollLayout --------------------------------------------------------------------

DrumRollLayout::DrumRollLayout (std::vector<DrumMap::Drum> drumList, std::set<juce::String> foldedIDs,
                                std::vector<int> others, const juce::String& otherName,
                                const std::function<juce::String (int)>& noteName)
    : folded (std::move (foldedIDs)), otherPitches (std::move (others)), drums (std::move (drumList)),
      rowOf (128, -1), drumOf (128, -1), hitNames (128)
{
    auto add = [this] (const juce::String& id, const juce::String& name, const std::vector<DrumMap::Hit>& hits)
    {
        if (hits.empty())
            return;
        const bool isFolded = folded.count (id) > 0;
        groups.push_back ({ id, name, (int) rows.size(), isFolded ? 1 : (int) hits.size(), isFolded });
        const int groupIndex = (int) groups.size() - 1;
        for (const auto& hit : hits)
        {
            if (hit.note < 0 || hit.note >= 128)
                continue;
            int offset = 0;
            if (! isFolded)
                for (int i = 0; i < (int) hits.size(); ++i)
                    if (hits[(size_t) i].note == hit.note)
                    {
                        offset = i;
                        break;
                    }
            rowOf[(size_t) hit.note] = (int) rows.size() + offset;
            hitNames[(size_t) hit.note] = hit.name;
        }
        if (isFolded)
            rows.push_back ({ groupIndex, hits.front().note, hits.front().name, hits.front().isVariation });
        else
            for (const auto& hit : hits)
                rows.push_back ({ groupIndex, hit.note, hit.name, hit.isVariation });
    };

    for (int index = 0; index < (int) drums.size(); ++index)
    {
        for (const auto& hit : drums[(size_t) index].hits)
            if (hit.note >= 0 && hit.note < 128)
                drumOf[(size_t) hit.note] = index;
        add (drums[(size_t) index].id, drums[(size_t) index].name, drums[(size_t) index].hits);
    }
    std::vector<DrumMap::Hit> otherHits;
    for (const int pitch : otherPitches)
        otherHits.push_back ({ pitch, noteName (pitch), false });
    add (otherGroupID, otherName, otherHits);
}

std::vector<int> DrumRollLayout::otherPitchesOf (const std::set<int>& pitches, const std::vector<DrumMap::Drum>& drums)
{
    std::set<int> mapped;
    for (const auto& d : drums)
        for (const auto& h : d.hits)
            mapped.insert (h.note);
    std::vector<int> result;
    for (const int p : pitches)
        if (mapped.count (p) == 0)
            result.push_back (p);
    std::sort (result.begin(), result.end(), std::greater<int>());
    return result;
}

int DrumRollLayout::rowOfPitch (int pitch) const
{
    if (pitch < 0 || pitch >= 128 || rowOf[(size_t) pitch] < 0)
        return std::max (0, (int) rows.size() - 1);
    return rowOf[(size_t) pitch];
}

std::optional<juce::String> DrumRollLayout::hitName (int pitch) const
{
    if (pitch < 0 || pitch >= 128)
        return std::nullopt;
    return hitNames[(size_t) pitch];
}

std::optional<juce::String> DrumRollLayout::fullName (int pitch) const
{
    auto hit = hitName (pitch);
    if (! hit.has_value())
        return std::nullopt;
    if (drumOf[(size_t) pitch] < 0)
        return hit;
    return drums[(size_t) drumOf[(size_t) pitch]].name + " " + *hit;
}

std::optional<int> DrumRollLayout::variation (int pitch, int step, bool crossesDrums) const
{
    if (pitch < 0 || pitch >= 128 || drumOf[(size_t) pitch] < 0)
        return std::nullopt;
    if (auto same = drums[(size_t) drumOf[(size_t) pitch]].variation (pitch, step))
        return same;
    if (! crossesDrums || step == 0)
        return std::nullopt;
    int index = drumOf[(size_t) pitch] + (step > 0 ? 1 : -1);
    while (index >= 0 && index < (int) drums.size())
    {
        std::vector<int> notes;
        for (const auto& h : drums[(size_t) index].hits)
            if (h.isVariation)
                notes.push_back (h.note);
        if (! notes.empty())
            return step > 0 ? notes.front() : notes.back();
        index += step > 0 ? 1 : -1;
    }
    return std::nullopt;
}
} // namespace mydaw
