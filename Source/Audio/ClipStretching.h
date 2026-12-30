// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Makes stretched copies on background threads while the edit that needs them
// waits (ClipStretcher in ClipStretching.swift).

#pragma once

#include "TimeStretch.h"

namespace mydaw::ClipStretcher
{
struct Outcome
{
    bool ok = true;
    /** The user cancelled in the progress window. */
    bool cancelled = false;
    juce::String error;
};

/** Makes the copies, with a progress window when it takes longer than a
    moment. Returns when all are made or it has given up. Windows and timers
    stay alive meanwhile, but the project must not change: external commands
    are refused while isRunning(). */
Outcome run (const std::vector<StretchJob>& jobs);

bool isRunning();
} // namespace mydaw::ClipStretcher
