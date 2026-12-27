// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "Audibility.h"
#include "Takes.h"

#include <map>

namespace mydaw
{
Audibility Audibility::of (const ProjectDocument& doc)
{
    std::map<juce::String, const TrackFolderDocument*> folders;
    for (const auto& f : doc.folders)
        folders[f.id] = &f;
    std::map<juce::String, const TrackDocument*> byID;
    for (const auto& t : doc.tracks)
        byID.emplace (t.id, &t);

    auto folderOf = [&] (const TrackDocument& t) -> const TrackFolderDocument*
    {
        if (! t.folderID.has_value())
            return nullptr;
        auto it = folders.find (*t.folderID);
        return it != folders.end() ? it->second : nullptr;
    };
    auto effectiveMuted = [&] (const TrackDocument& t)
    {
        auto* f = folderOf (t);
        return t.isMuted || (f != nullptr && f->isMuted);
    };
    auto effectiveSoloed = [&] (const TrackDocument& t)
    {
        auto* f = folderOf (t);
        return t.isSoloed || (f != nullptr && f->isSoloed);
    };
    auto parentOf = [&] (const TrackDocument& t) -> const TrackDocument*
    {
        if (! t.parentTrackID.has_value())
            return nullptr;
        auto it = byID.find (*t.parentTrackID);
        return it != byID.end() ? it->second : nullptr;
    };
    auto isMuted = [&] (const TrackDocument& t)
    {
        auto* p = parentOf (t);
        return effectiveMuted (t) || (p != nullptr && effectiveMuted (*p));
    };
    auto sendsTo = [] (const TrackDocument& t, const juce::String& fxID)
    {
        for (const auto& s : t.fxSends)
            if (s.fxChannelID == fxID && s.enabled && s.level > 0.0f)
                return true;
        return false;
    };

    std::set<juce::String> soloedFX;
    for (const auto& fx : doc.fxChannels)
        if (fx.isSoloed)
            soloedFX.insert (fx.id);

    std::set<juce::String> directSolo;
    for (const auto& t : doc.tracks)
    {
        if (Takes::isTake (t))
            continue;   // no channel: its S only chooses what its track plays
        auto* p = parentOf (t);
        if (effectiveSoloed (t) || (p != nullptr && effectiveSoloed (*p)))
            directSolo.insert (t.id);
    }

    std::set<juce::String> downstream;
    for (const auto& id : directSolo)
    {
        auto it = byID.find (id);
        auto next = it != byID.end() ? it->second->outputDestinationID : std::nullopt;
        while (next.has_value() && downstream.insert (*next).second)
        {
            auto n = byID.find (*next);
            next = n != byID.end() ? n->second->outputDestinationID : std::nullopt;
        }
    }
    auto upstream = directSolo;
    for (bool grew = true; grew;)
    {
        grew = false;
        for (const auto& t : doc.tracks)
            if (upstream.count (t.id) == 0 && t.outputDestinationID.has_value() && upstream.count (*t.outputDestinationID) != 0)
            {
                upstream.insert (t.id);
                grew = true;
            }
    }
    auto soloed = upstream;
    soloed.insert (downstream.begin(), downstream.end());
    const bool soloActive = ! soloedFX.empty() || ! directSolo.empty();

    Audibility result;
    if (soloActive)
        for (const auto& id : downstream)
            if (upstream.count (id) == 0)
                result.silentInstrumentMains.insert (id);
    for (const auto& t : doc.tracks)
    {
        if (Takes::isTake (t) || isMuted (t))
            continue;
        if (! soloActive || soloed.count (t.id) != 0)
        {
            result.tracks.insert (t.id);
            result.dryTracks.insert (t.id);
        }
        else
        {
            for (const auto& fxID : soloedFX)
                if (sendsTo (t, fxID))
                {
                    result.tracks.insert (t.id);
                    break;
                }
        }
    }
    for (const auto& fx : doc.fxChannels)
    {
        if (fx.isMuted)
            continue;
        bool audible = ! soloActive || fx.isSoloed;
        for (const auto& t : doc.tracks)
            if (! audible && soloed.count (t.id) != 0 && ! isMuted (t) && sendsTo (t, fx.id))
                audible = true;
        if (audible)
            result.fxChannels.insert (fx.id);
    }
    return result;
}
} // namespace mydaw
