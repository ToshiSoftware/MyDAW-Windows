// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Clip editing on the document (AudioClip.swift and the clip functions of
// AudioTrack.swift): trimming, gain, fades, pieces of a clip, duplicates,
// splitting, removing or keeping a time range. Pure functions on
// ClipDocument / its track's clip list, so they can be tested on their own.
//
// A track's clips are in layer order: later clips lie on top (ClipLayering).

#pragma once

#include "ProjectDocument.h"

#include <optional>
#include <set>
#include <vector>

namespace mydaw
{
namespace ClipEdit
{
    /** Shortest clip and shortest selected range: a few samples, so what is
        selected at the highest zoom can be cut out as it is. */
    constexpr double minimumDuration = 0.0001;
    /** AudioClip.silenceGainDB: a gain at or below it becomes -inf (silence). */
    constexpr double silenceGainDB = -72.0;

    /** A new clip / track / folder ID: an uppercase UUID, as Swift writes them. */
    juce::String newID();

    /** AudioClip.setTrim: start and source start at least 0, duration at least 20 ms. */
    void setTrim (ClipDocument& clip, double startTime, double sourceStartTime, double duration);

    /** AudioClip.setGainDB: -inf (silent) ... +36 dB; NaN becomes 0 dB. */
    void setGainDB (ClipDocument& clip, double gainDB);

    /** True when the clip's gain is silence (-inf, or -144 as read from a file). */
    bool isSilentGain (double gainDB);

    /** Linear gain of a clip gain in dB (0 for silence). */
    double linearGain (double gainDB);

    /** AudioClip.setFadeInDuration / setFadeOutDuration: 0 ... the clip's duration. */
    void setFadeIn (ClipDocument& clip, double seconds);
    void setFadeOut (ClipDocument& clip, double seconds);

    /** Whether two clips play the same file at the same place on the timeline, as
        the pieces of a split do. */
    bool playsOn (const ClipDocument& a, const ClipDocument& b);

    /** AudioClip.piece: a new clip holding the part between two timeline times,
        or nullopt when shorter than 20 ms. Fades stay only on the edges it
        shares with the clip. */
    std::optional<ClipDocument> piece (const ClipDocument& clip, double timelineStart, double timelineEnd);

    /** AudioClip.duplicate: a copy (new ID) starting at newStartTime. */
    ClipDocument duplicate (const ClipDocument& clip, double newStartTime);

    /** AudioTrack.splitClip: cuts the clip in two at timelineTime (more than
        20 ms from either edge). The right half goes right above it in layer
        order. Returns the right half's ID, or nullopt when nothing was cut. */
    std::optional<juce::String> splitClip (std::vector<ClipDocument>& clips, const juce::String& clipID, double timelineTime);

    /** AudioTrack.clipPieces: copies of the audio between two times, in layer order. */
    std::vector<ClipDocument> clipPieces (const std::vector<ClipDocument>& clips, double start, double end);

    /** AudioTrack.removeAudio: removes the audio between two times (leaving
        silence), cutting clips that straddle the edges. True when anything changed. */
    bool removeAudio (std::vector<ClipDocument>& clips, double start, double end);

    /** AudioTrack.cropAudio: keeps only the audio between two times. */
    bool cropAudio (std::vector<ClipDocument>& clips, double start, double end);

    /** AudioTrack.splitAudio: splits every clip that spans any of times. */
    bool splitAudio (std::vector<ClipDocument>& clips, std::vector<double> times);

    /** AudioTrack.replaceClip: the clip with clipID replaced by pieces, at its place in layer order. */
    void replaceClip (std::vector<ClipDocument>& clips, const juce::String& clipID, const std::vector<ClipDocument>& pieces);

    /** ProjectState.duplicateName: "Guitar" -> "Guitar 2", "Guitar 2" -> "Guitar 3",
        on to the next number no name in taken has. */
    juce::String duplicateName (const juce::String& name, const std::set<juce::String>& taken);

    // Comparisons (for "did this edit change anything", as the Swift snapshots compare).
    bool sameCurve (const FadeCurve& a, const FadeCurve& b);
    bool sameClip (const ClipDocument& a, const ClipDocument& b);
    bool sameClips (const std::vector<ClipDocument>& a, const std::vector<ClipDocument>& b);
    bool sameMIDIClips (const std::vector<MIDIClipDocument>& a, const std::vector<MIDIClipDocument>& b);
    bool sameAutomation (const std::vector<VolumeAutomationPoint>& a, const std::vector<VolumeAutomationPoint>& b);
}
} // namespace mydaw
