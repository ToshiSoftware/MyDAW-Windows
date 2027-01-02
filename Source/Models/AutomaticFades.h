// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The fades clip edges get by themselves at the end of an edit (settleFades
// and what it calls in ProjectState.swift). Pure functions on the document,
// so they can be tested on their own.
//
//  - An edge that came to lie inside another clip is a hard cut: it gets a
//    short crossfade.
//  - A clip moved onto another one for the first time also gets a fade at an
//    edge that lies over nothing.
//  - Moving a clip away from one it touched, or deleting it, leaves edges
//    where the sound breaks off: they get a fade, on the neighbour that stayed
//    as well.
//  - Where two pieces of a split meet the sound goes on; once the pitch (also in
//    an ARA plug-in) or the gain of one is changed it no longer does: the other is
//    drawn out by the length of a fade, and they cross there.
//
// Only edges without a fade get one, of the length and shape in the project's
// fadeSettings (0: none). A fade that was there never changes: its .auto shape
// is made a fixed one, as .auto follows what the fade crosses. Splitting alone
// adds nothing. (A pitch or a gain put back takes those crossfades away again.)

#pragma once

#include "ProjectDocument.h"

#include <map>
#include <set>
#include <vector>

namespace mydaw
{
namespace AutomaticFades
{
    struct Edit
    {
        /** Each track's clips before the edit. */
        const std::map<juce::String, std::vector<ClipDocument>>& before;
        /** Sets of clips whose cuts into one another are wanted as they are. */
        std::vector<std::set<juce::String>> wantedSeams;
        /** Clips whose fades, or having none, were chosen in this edit. */
        std::set<juce::String> chosen;
        /** A new tempo shifts clips without the user moving any. */
        bool isTempoChange = false;
    };

    /** The automatic part of an edit, in its undo step. */
    void settle (ProjectDocument& doc, const Edit& edit);
}
} // namespace mydaw
