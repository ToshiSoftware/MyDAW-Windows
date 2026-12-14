// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Status bar item "CPU [bar] 34% ● Dropout" (AudioLoadIndicator.swift). The
// bar goes from green through yellow and orange to red as the audio cycle
// fills up; the dropout mark stays for three seconds. The tooltip has the
// average and peak load, MyDAW's CPU usage and the dropouts since launch.

#pragma once

#include "../Audio/AudioLoadMonitor.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class AudioLoadIndicator : public juce::Component, public juce::TooltipClient
{
public:
    explicit AudioLoadIndicator (AudioLoadMonitor& monitor);
    ~AudioLoadIndicator() override;

    /** Its width, with room kept for the dropout mark so the status bar does not shift. */
    int preferredWidth() const;

    void paint (juce::Graphics&) override;
    juce::String getTooltip() override;

    /** Green while there is room, through yellow and orange to red. */
    static juce::Colour colourFor (double load);

private:
    AudioLoadMonitor& monitor;
    double load = 0.0;
    bool showingDropout = false;
    juce::String testLabel;   // "TEST +70%" while MYDAW_LOAD_TEST_OFFSET is set

    void refresh();

    JUCE_DECLARE_NON_COPYABLE (AudioLoadIndicator)
};
} // namespace mydaw
