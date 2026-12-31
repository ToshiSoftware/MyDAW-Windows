// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Strip Silence (SilenceStripping.swift): what it removes, how loud a clip is,
// the parts that stay, and the preview while its window is open. The clips
// themselves stay as they are until OK; their lanes draw the cuts instead.
// Pure parts here; the operations are in ProjectStateSilence.cpp, the window
// in Views/SilenceStripWindow.

#pragma once

#include "FolderGroup.h"
#include "ProjectDocument.h"

#include <array>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace mydaw
{
/** What Strip Silence removes and how the new edges fade. */
struct SilenceSettings
{
    /** At or below this level (dBFS, with the clip's gain) is silence. */
    double thresholdDB = -72.0;
    /** Shorter silences stay (seconds). */
    double minimumSilence = 1.0;
    /** Length of the fades, which lie outside the sound (seconds). */
    double fade = 0.01;
    /** The fades' gain halfway (Fade::withMidpoint). */
    double midpoint = 0.5;

    static constexpr double lowestThreshold = -90.0, highestThreshold = 0.0;
    static constexpr double shortestSilence = 0.05, longestSilence = 5.0;
    static constexpr double longestFade = 0.5;

    FadeCurve curve() const;
    bool operator== (const SilenceSettings&) const = default;
};

/** A part of a clip that stays, in seconds from the clip's start. */
struct KeptPiece
{
    double start = 0.0, end = 0.0;
    /** False at an end the piece shares with the clip. */
    bool isCutAtStart = false, isCutAtEnd = false;
};

/** How loud a clip is, block by block (the waveform's fine peaks). */
struct ClipLevels
{
    /** Seconds from the clip's start to the first block (0 or less). */
    double offset = 0.0;
    double step = 0.0;
    /** The largest absolute sample of any channel, with the clip's gain. The last
        value goes on to the clip's end (where the file ends before the clip). */
    std::vector<float> values;
    /** The clip's length in seconds. */
    double length = 0.0;
    /** Blocks from the first one to the clip's end. */
    size_t blockCount() const;

    /** channels: for each the lowest and highest sample of every block, as pairs scaled to ±32767. */
    static std::optional<ClipLevels> make (const ClipDocument& clip, const std::vector<std::vector<juce::int16>>& channels,
                                           int samplesPerBlock, double sampleRate);

    /** Adds a clip that is cut at the same places: a place is silent only where both are. */
    void merge (const ClipLevels& other);

    /** The parts that stay: the sound, widened by the fades into the silence next to
        it. A silence the fades would fill stays as it is. Empty when all is silent. */
    std::vector<KeptPiece> keptPieces (const SilenceSettings& settings) const;
};

/** How a clip's waveform is drawn while silence is being stripped: what stays,
    with the fades each piece will have. */
struct SilenceCuts
{
    struct Piece
    {
        double start = 0.0, end = 0.0, fadeIn = 0.0, fadeOut = 0.0;
        FadeCurve fadeInCurve, fadeOutCurve;
    };

    /** In order of time, in seconds from the clip's start. */
    std::vector<Piece> pieces;
    double thresholdDB = 0.0;

    static SilenceCuts make (const std::vector<KeptPiece>& kept, const ClipDocument& clip, const SilenceSettings& settings);
    /** The gain at a place in the clip; nullopt where the clip is cut away. */
    std::optional<double> gain (double time) const;
};

/** Strip Silence while its window is open. */
class SilencePreview
{
public:
    /** One clip, or clips of a group that go together. */
    struct Target
    {
        std::vector<FolderGroup::ClipRef> members;
        ClipLevels levels;
    };

    SilencePreview (const ProjectDocument& doc, std::vector<Target> targets, const SilenceSettings& settings);

    const SilenceSettings& settings() const { return current; }
    void setSettings (const ProjectDocument& doc, const SilenceSettings& settings);

    const std::vector<Target>& targets() const { return list; }
    /** What is drawn for a clip; nullptr when it is not among the targets. */
    const SilenceCuts* cutsOf (const juce::String& clipID) const;

    /** True while every clip is as it was when the window opened. */
    bool isCurrent (const ProjectDocument& doc) const;
    /** Something is cut away. */
    bool changesAnything() const;
    bool isAllSilent() const;
    int clipCount() const { return (int) cuts.size(); }
    /** Clips there will be, on all tracks. */
    int pieceCount() const;
    /** Seconds cut away (of clips that go together: once). */
    double removedDuration() const;

private:
    using Place = std::array<double, 4>;

    std::vector<Target> list;
    SilenceSettings current;
    std::vector<std::vector<KeptPiece>> kept;   // by target
    std::map<juce::String, SilenceCuts> cuts;   // by clip
    std::map<juce::String, Place> places;       // where each clip was when the window opened

    static Place placeOf (const ClipDocument& clip);
};
} // namespace mydaw
