// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Time stretching and pitch shifting for audio clips that follow the tempo or
// have their pitch changed (TimeStretch.cpp and ClipStretching.swift on the
// Mac). Signalsmith Stretch does the work; this drives it along the clip's
// curve (ClipWarp).

#pragma once

#include "../Models/ClipTempo.h"

#include <functional>
#include <vector>

namespace mydaw
{
/** Converted copies to make in one go: recordings of one length and sample
    rate along one curve, with one change of pitch. */
struct StretchJob
{
    std::vector<juce::File> originals, destinations;
    ClipWarp warp;
    /** Length of the converted part of the recordings, in seconds, and where
        it begins in them. warp counts from there. */
    double duration = 0.0;
    double start = 0.0;
    std::optional<ClipPitch> pitch;
};

/** Writes the job's copies (32-bit float: converted peaks can pass 0 dB). They
    get their names when complete, so a file under its final name is a whole
    one. advance is told the seconds of recording done since the last call; when
    it returns false the work stops and nothing is left. */
juce::Result renderStretched (const StretchJob& job, const std::function<bool (double seconds)>& advance);

/** Whether the finished file holds that many frames: the header says so, and
    the samples are there. */
bool hasLength (const juce::File& file, juce::int64 frames);
/** Gives a file just written its name. It can be held for a moment by a virus
    scanner or by Google Drive. */
bool moveIntoPlace (const juce::File& part, const juce::File& destination);
} // namespace mydaw
