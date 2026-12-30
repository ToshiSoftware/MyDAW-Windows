// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The tempo track's row under the ruler (TempoTrackView.swift, V6.0): the
// tempo as a line with a dot where it changes, and the time signatures above
// it. Fixed height, outside the tracks' vertical scroll, as the chord track.
//
// Double-click on empty space adds a tempo change there, on a dot or a time
// signature edits it; dragging moves a dot (the song follows on release; Alt:
// finely). Right-click for a menu, whose additions go to the playhead.

#pragma once

#include "../Models/ProjectState.h"

namespace mydaw
{
class ArrangerView;

class TempoLane : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    static constexpr int height = 58;
    static const juce::Colour lineColour;

    explicit TempoLane (ArrangerView& owner);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

    /** The menu at a place in the row. */
    juce::PopupMenu menuAt (juce::Point<float> p);

    float lastPlayheadX = -100.0f;
    double lastScroll = -1.0, lastPixelsPerSecond = -1.0;

private:
    ArrangerView& owner;
    ProjectState& projectState;

    /** The tempos the row's height spans. */
    struct Range { double low = 0.0, high = 1.0; };
    struct Drag
    {
        size_t index = 0;
        juce::Point<float> start;
        TempoMap map;
        Range range;
        /** The map if released now; the row alone shows it. */
        TempoMap preview;
        bool changed = false;
    };
    std::optional<Drag> drag;

    juce::Rectangle<float> laneArea() const;
    float xOfTick (juce::int64 tick) const;
    double tickAtX (float x) const;
    static Range shownRange (const TempoMap& map);
    float yOfBPM (double bpm, Range range) const;
    std::optional<size_t> tempoAt (juce::Point<float> p) const;
    juce::Rectangle<float> meterRect (const MeterChange& change) const;
    const MeterChange* meterAt (juce::Point<float> p) const;
    /** Where a new tempo goes: the beat nearest to x while snapping. */
    juce::int64 newTempoTick (float x) const;
    void addGradualItem (juce::PopupMenu& menu, size_t index);

    JUCE_DECLARE_NON_COPYABLE (TempoLane)
};
} // namespace mydaw
