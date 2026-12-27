// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The [A] line of a lane (VolumeAutomationViews.swift): the dB scale, the blue
// line through the dots (flat before the first and after the last) and the
// dots. Pressing on the line adds a dot there (with the grid snap) and drags
// it. A click selects a dot (Shift adds or takes out) and a drag moves every
// selected dot with it, on other lanes too (kept between the dots that are not
// selected); the bottom two
// pixels mean silence; the value is shown while dragging. Right-click on a dot:
// "Enter Value…", "Copy", "Paste at Playhead" and "Delete". Alt-dragging the line up or down bends the
// segment under the mouse (V5.0); right-click on a curved segment: "Straighten
// Curve". A drag is one undo step with the clips.
//
// Used by the track lanes and the master lane: this class draws and handles the
// mouse for one lane rectangle at a time; the component owns the events.

#pragma once

#include "../Models/ProjectState.h"
#include "Theme.h"

namespace mydaw
{
class VolumeAutomationLane
{
public:
    explicit VolumeAutomationLane (ProjectState& state) : projectState (state) {}

    /** Where a lane lies: its rectangle in the component, and the timeline. */
    struct Geometry
    {
        juce::Rectangle<float> lane;
        double pixelsPerSecond = 80.0;
        double scrollX = 0.0;   // timeline pixels left of the lane's left edge

        float x (double time) const { return lane.getX() + (float) (time * pixelsPerSecond - scrollX); }
        double time (float px) const { return std::max (0.0, (px - lane.getX() + scrollX) / pixelsPerSecond); }
        float y (double level) const;
        double level (float py) const;
    };

    void paint (juce::Graphics& g, const juce::String& ownerID, const Geometry& geometry) const;
    /** The value shown beside a dot being dragged (drawn last, over everything). */
    void paintDragLabel (juce::Graphics& g) const;

    /** A press: when it is on the line or a dot of ownerID's lane, takes it and returns true. */
    bool mouseDown (const juce::MouseEvent& e, const juce::String& ownerID, const Geometry& geometry);
    void mouseDrag (const juce::MouseEvent& e);
    void mouseUp();
    bool isActive() const { return activeOwner.isNotEmpty(); }

    /** A right-click on a dot: its menu (returns false off the dots). */
    bool showMenu (juce::Point<float> p, const juce::String& ownerID, const Geometry& geometry);

    /** Whether p is on a dot. */
    bool hitsDot (juce::Point<float> p, const juce::String& ownerID, const Geometry& geometry) const;
    /** Whether p is on the line or a dot (for the cursor). */
    bool hits (juce::Point<float> p, const juce::String& ownerID, const Geometry& geometry) const;

private:
    ProjectState& projectState;
    juce::String activeOwner, pointID;
    Geometry dragGeometry;
    double startTime = 0.0, startLevel = 0.0;
    bool started = false, waitingForMove = false;
    bool addedWithShift = false;    // the time range stays, also when the dot is dragged on
    bool pressedSelected = false;   // on a dot already selected: without a drag, it alone stays so
    std::optional<std::pair<juce::String, double>> bendStart;   // Alt-drag: the segment's first dot and its curve
    std::optional<std::pair<juce::Point<float>, juce::String>> label;

    const VolumeAutomationPoint* pointAt (juce::Point<float> p, const std::vector<VolumeAutomationPoint>& points,
                                          const Geometry& geometry) const;
    bool onLine (juce::Point<float> p, const std::vector<VolumeAutomationPoint>& points, const Geometry& geometry) const;
    /** The line through the dots as screen points (curved segments in short straight pieces), from far left to far right. */
    static std::vector<juce::Point<float>> linePoints (const std::vector<VolumeAutomationPoint>& points, const Geometry& geometry);
};
} // namespace mydaw
