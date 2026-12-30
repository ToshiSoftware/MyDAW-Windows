// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The tempo an audio clip was recorded at, and whether it follows the song's
// (ClipTempo.swift), as clips do unless they are taken out: where the two
// differ it plays a stretched copy of its recording, at the same pitch. The
// recording itself is never changed.

#pragma once

#include "TempoMap.h"

namespace mydaw
{
class ClipWarp;

struct ClipTempo
{
    /** A stretched copy, in Recordings\Stretched. It can be made again from
        what is here, so it may be deleted at any time. Paths are written as
        the clip's own (relative to the project folder). */
    struct Rendered
    {
        /** The clip's recording. */
        juce::String original;
        /** The recordings stretched together, `original` among them: the
            microphones of one group keep their phases to each other. */
        std::vector<juce::String> together;
        /** Length of the recording in seconds. */
        double duration = 0.0;
        /** The song's tempos the copy was made for. */
        std::vector<TempoPoint> tempos;
        /** Ticks from a place in the recording's own tempos to where it is
            heard in the song. */
        double offset = 0.0;

        bool operator== (const Rendered&) const = default;
    };

    /** The song's tempos when the clip was recorded. */
    std::vector<TempoPoint> tempos;
    /** The time, at those tempos, where the recording's file begins. */
    double origin = 0.0;
    bool follows = true;
    /** Set while the clip plays a stretched copy. */
    std::optional<Rendered> rendered;

    bool operator== (const ClipTempo&) const = default;

    /** How the recording is heard in the copy, if it plays one. */
    std::optional<ClipWarp> warp() const;
    /** The place of a time in the file the clip plays, in ticks of the
        recording's own tempos. */
    double contentTick (double fileTime) const;
};

/** The curve between times in a recording and times in its stretched copy. */
class ClipWarp
{
public:
    ClipWarp (const ClipTempo& tempo, const std::vector<TempoPoint>& tempos, double offset);

    double heardTimeAtTick (double tick) const { return song.seconds (tick + offset) - start; }
    double heardTime (double recordingTime) const { return heardTimeAtTick (recorded.ticks (origin + recordingTime)); }
    double recordingTime (double heardTime) const { return recorded.seconds (song.ticks (start + heardTime) - offset) - origin; }

    /** Whether the recording of that length sounds as it is. */
    bool isUnchanged (double duration) const;

    /** A name for the copy: the same for the same recordings and curve,
        wherever in the song it is heard (and the same on the Mac). */
    juce::String fileName (const juce::String& original, const std::vector<juce::String>& together, double duration) const;

private:
    TempoMap recorded;
    double origin;
    TempoMap song;
    double offset;
    double start;
};
} // namespace mydaw
