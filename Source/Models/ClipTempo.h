// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The tempo an audio clip was recorded at, whether it follows the song's, as
// clips do unless they are taken out, a change of its pitch and edits made in
// an ARA plug-in (ClipTempo.swift). With any of these it plays
// a converted copy of its recording. The recording itself is never changed.

#pragma once

#include "ClipARAEdit.h"
#include "TempoMap.h"

namespace mydaw
{
class ClipWarp;

/** A change of an audio clip's pitch, its length staying the same. */
struct ClipPitch
{
    static constexpr int lowestCents = -1200, highestCents = 1200;

    /** Never 0 in a clip: that is no ClipPitch. */
    int cents = 0;
    /** Whether a voice keeps its character. */
    bool keepsFormants = false;

    /** Within the range; nothing for no change. */
    static std::optional<ClipPitch> make (double cents, bool keepsFormants);

    bool operator== (const ClipPitch&) const = default;

    /** In semitones, as on the clip: "+3", "−0.2", "+3 F" with the formants kept. */
    juce::String label() const;
};

struct ClipTempo
{
    /** A file in Recordings\ARA with the plug-in's edits of the part from
        Rendered::start on, before any stretching or change of pitch. */
    struct EditedSound
    {
        juce::String editID;
        juce::String file;

        bool operator== (const EditedSound&) const = default;
    };

    /** A converted copy, in Recordings\Stretched. It can be made again from
        what is here, so it may be deleted at any time. Paths are written as
        the clip's own (relative to the project folder). */
    struct Rendered
    {
        /** The clip's recording. */
        juce::String original;
        /** The recordings converted together, `original` among them: the
            microphones of one group keep their phases to each other. */
        std::vector<juce::String> together;
        /** Where the converted part begins in the recording, in seconds;
            nothing when all of it was converted, as without a change of pitch. */
        std::optional<double> start;
        /** Length of what was converted, in seconds. */
        double duration = 0.0;
        std::optional<ClipPitch> pitch;
        /** The song's tempos the copy was made for; the recording's own when
            only the pitch is changed. */
        std::vector<TempoPoint> tempos;
        /** Ticks from a place in the recording's own tempos to where it is
            heard in the song. */
        double offset = 0.0;
        /** The edits in an ARA plug-in it was made with. */
        std::optional<EditedSound> ara;

        bool operator== (const Rendered&) const = default;
    };

    /** The song's tempos when the clip was recorded. */
    std::vector<TempoPoint> tempos;
    /** The time, at those tempos, where the recording's file begins. */
    double origin = 0.0;
    bool follows = true;
    std::optional<ClipPitch> pitch;
    /** What was changed with an ARA plug-in such as Melodyne. */
    std::optional<ClipARAEdit> ara;
    /** Set while the clip plays a converted copy. */
    std::optional<Rendered> rendered;

    bool operator== (const ClipTempo&) const = default;

    /** Whether the clip is heard at another tempo than it was recorded at. */
    bool isStretched() const { return rendered && (rendered->tempos != tempos || rendered->offset != 0.0); }

    /** How the recording is heard in the copy, if it plays one. */
    std::optional<ClipWarp> warp() const;
    /** The place of a time in the file the clip plays, in ticks of the
        recording's own tempos. */
    double contentTick (double fileTime) const;
};

/** The curve between times in a recording, or in the part of it from partStart
    on, and times in its converted copy. */
class ClipWarp
{
public:
    ClipWarp (const ClipTempo& tempo, const std::vector<TempoPoint>& tempos, double offset, double partStart = 0.0);

    double heardTimeAtTick (double tick) const { return song.seconds (tick + offset) - start; }
    double heardTime (double recordingTime) const { return heardTimeAtTick (recorded.ticks (origin + recordingTime)); }
    double recordingTime (double heardTime) const { return recorded.seconds (song.ticks (start + heardTime) - offset) - origin; }

    /** Whether the recording of that length sounds as it is. */
    bool isUnchanged (double duration) const;

    /** A name for the copy: the same for the same recordings and curve,
        wherever in the song it is heard (and the same on the Mac). */
    juce::String fileName (const juce::String& original, const std::vector<juce::String>& together, double duration,
                           std::optional<double> partStart = {}, const std::optional<ClipPitch>& pitch = {}, const juce::String& araEditID = {}) const;

private:
    TempoMap recorded;
    double origin;
    TempoMap song;
    double offset;
    double start;
};
} // namespace mydaw
