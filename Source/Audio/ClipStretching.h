// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Makes converted copies on background threads while the edit that needs them
// waits (ClipStretcher in ClipStretching.swift).

#pragma once

#include "ARAClipHost.h"
#include "TimeStretch.h"

#include <functional>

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
    are refused while isRunning(). A second call from within the first gives
    up at once, as cancelled. The sound edited in ARA plug-ins (ara) is written
    first: it may be what is converted. */
Outcome run (const std::vector<StretchJob>& jobs, const std::vector<ARARenderJob>& ara = {});

bool isRunning();

/** Does it now, or once no copies are being made: for what comes from outside
    the windows meanwhile, such as the answer of a system file dialog. */
void whenIdle (std::function<void()> action);
} // namespace mydaw::ClipStretcher
