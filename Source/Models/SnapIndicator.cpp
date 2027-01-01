// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "SnapIndicator.h"

namespace mydaw
{
namespace { constexpr double intervalMs = 200.0; }

SnapIndicator& SnapIndicator::instance()
{
    static auto* indicator = new SnapIndicator;   // never destroyed: JUCE may be gone before it
    return *indicator;
}

SnapIndicator::SnapIndicator()
    : isMousePressed ([] { return juce::ModifierKeys::getCurrentModifiersRealtime().isLeftButtonDown(); })
{
}

void SnapIndicator::noteSnap()
{
    if (isTimerRunning() || ! isMousePressed())
        return;
    startTimer (30);
    dim (true);   // at once: also a short click shows
}

void SnapIndicator::dim (bool isDimmed)
{
    dimmed = isDimmed;
    changedAt = juce::Time::getMillisecondCounterHiRes();
    sendSynchronousChangeMessage();
}

void SnapIndicator::timerCallback()
{
    if (! isMousePressed())
    {
        stopTimer();
        dim (false);
    }
    else if (juce::Time::getMillisecondCounterHiRes() - changedAt >= intervalMs)
        dim (! dimmed);
}
} // namespace mydaw
