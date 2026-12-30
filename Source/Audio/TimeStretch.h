// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Time stretching that keeps the pitch, for audio clips that follow the tempo
// (TimeStretch.cpp and ClipStretching.swift on the Mac). Signalsmith Stretch
// does the work; this drives it along the clip's curve (ClipWarp).

#pragma once

#include "../Models/ClipTempo.h"

#include <functional>
#include <vector>

namespace mydaw
{
/** Stretched copies to make in one go: recordings of one length and sample
    rate along one curve. */
struct StretchJob
{
    std::vector<juce::File> originals, destinations;
    ClipWarp warp;
    double duration = 0.0;           // of the recordings, in seconds
};

/** Writes the job's copies (32-bit float: stretched peaks can pass 0 dB). They
    get their names when complete, so a file under its final name is a whole
    one. advance is told the seconds of recording done since the last call; when
    it returns false the work stops and nothing is left. */
juce::Result renderStretched (const StretchJob& job, const std::function<bool (double seconds)>& advance);
} // namespace mydaw
