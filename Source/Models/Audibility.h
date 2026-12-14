// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Tracks and FX channels heard under the current mute and solo (audibility()
// in AudioEngineManager.swift). Soloing a track keeps the FX channels it sends
// to. Soloing an FX channel plays only its return: the tracks that send to it
// keep feeding their sends (tracks) but their dry sound is off (dryTracks).
// A track's folder mutes and solos it too; an instrument output follows its
// instrument track; a soloed channel keeps the channels its output passes
// through, and a soloed bus the channels sending to it.

#pragma once

#include "ProjectDocument.h"

#include <set>

namespace mydaw
{
struct Audibility
{
    std::set<juce::String> tracks;      // fader open (dry and sends)
    std::set<juce::String> dryTracks;   // dry path to the master open
    std::set<juce::String> fxChannels;  // return open
    /** Instrument tracks open only for what passes through their fader (an
        output channel routed to them): their instrument's main output stays silent. */
    std::set<juce::String> silentInstrumentMains;

    static Audibility of (const ProjectDocument& doc);
};
} // namespace mydaw
