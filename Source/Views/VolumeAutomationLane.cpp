// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "VolumeAutomationLane.h"
#include "../Models/Localization.h"
#include "../Models/VolumeAutomation.h"

namespace mydaw
{
using namespace Theme;

namespace
{
constexpr float inset = (float) VolumeAutomationScale::laneInset;   // room for a dot at the top and bottom
constexpr double scaleMarks[] = { 12, 6, 0, -6, -12, -24, -48 };
constexpr double shortScaleMarks[] = { 12, 0, -24 };   // lanes under 110 high
constexpr float dotDiameter = 11.0f, dotHitRadius = 8.5f, lineHitDistance = 5.0f;

constexpr float bendPixels = 80.0f;                  // Alt-dragging this far bends a segment from straight to fully curved

float distanceToSegment (juce::Point<float> p, juce::Point<float> a, juce::Point<float> b)
{
    juce::Point<float> nearest;
    return juce::Line<float> (a, b).getDistanceFromPoint (p, nearest);
}

/** The dot that starts the segment under time (between two dots); nullptr before the first dot and after the last. */
const VolumeAutomationPoint* segmentStart (double time, const std::vector<VolumeAutomationPoint>& points)
{
    for (size_t i = points.size(); i-- > 0;)
        if (points[i].time <= time)
            return i + 1 < points.size() ? &points[i] : nullptr;
    return nullptr;
}

/** "Curve +35 %" while bending; "Straight Line" at 0. */
juce::String curveText (double curve)
{
    const int percent = (int) std::round (curve * 100.0);
    if (percent == 0)
        return tr ("Straight Line");
    return trFormat ("Curve %+d %%", { (percent > 0 ? "+" : "") + juce::String (percent) });
}
} // namespace

std::vector<juce::Point<float>> VolumeAutomationLane::linePoints (const std::vector<VolumeAutomationPoint>& points, const Geometry& geo)
{
    // Only the part around the lane: zoomed in, the line is millions of pixels long.
    const double left = geo.lane.getX() - 1000.0, right = geo.lane.getRight() + 1000.0;
    auto place = [&] (double time) { return geo.lane.getX() + time * geo.pixelsPerSecond - geo.scrollX; };
    std::vector<juce::Point<float>> line;
    const double unity = VolumeAutomationScale::unityLevel();
    if (points.empty() || place (points.front().time) > left)
        line.emplace_back ((float) left, geo.y (points.empty() ? unity : points.front().level));
    for (size_t i = 0; i < points.size(); ++i)
    {
        const double x = place (points[i].time);
        if (i > 0)
        {
            const auto& previous = points[i - 1];
            const double startX = place (previous.time);
            if (x > left && startX < right && x > startX)
            {
                const double first = std::max (0.0, (left - startX) / (x - startX)), last = std::min (1.0, (right - startX) / (x - startX));
                const bool isCurved = previous.curve != 0.0 && previous.level != points[i].level;
                const float startY = geo.y (previous.level), endY = geo.y (points[i].level);
                auto add = [&] (double fraction)
                {
                    line.emplace_back ((float) (startX + (x - startX) * fraction),
                                       isCurved ? geo.y (VolumeAutomationScale::segmentLevel (previous, points[i], fraction))
                                                : startY + (endY - startY) * (float) fraction);
                };
                if (first > 0.0)
                    add (first);
                if (isCurved)
                {
                    const int pieces = (int) std::min (first > 0.0 || last < 1.0 ? 400.0 : 96.0, std::max (8.0, (x - startX) * (last - first) / 3.0));
                    for (int piece = 1; piece < pieces; ++piece)
                        add (first + (last - first) * piece / pieces);
                }
                if (last < 1.0)
                    add (last);
            }
        }
        if (x >= left && x <= right)
            line.emplace_back ((float) x, geo.y (points[i].level));
    }
    if (points.empty() || place (points.back().time) < right)
        line.emplace_back ((float) right, geo.y (points.empty() ? unity : points.back().level));
    return line;
}

float VolumeAutomationLane::Geometry::y (double level) const
{
    return lane.getY() + (float) VolumeAutomationScale::laneY (level, lane.getHeight());
}

double VolumeAutomationLane::Geometry::level (float py) const
{
    return VolumeAutomationScale::clamped (1.0 - (double) ((py - lane.getY() - inset) / std::max (1.0f, lane.getHeight() - inset * 2.0f)));
}

void VolumeAutomationLane::paint (juce::Graphics& g, const juce::String& ownerID, const Geometry& geo) const
{
    const auto* points = projectState.volumeAutomation (ownerID);
    if (points == nullptr)
        return;
    juce::Graphics::ScopedSaveState saved (g);
    g.reduceClipRegion (geo.lane.getSmallestIntegerContainer());
    const float left = geo.lane.getX(), right = geo.lane.getRight();

    // dB grid, 0 dB stronger.
    for (double db : scaleMarks)
    {
        if (db == 0.0)
            continue;
        g.setColour (blueAutomation.withAlpha (0.10f));
        g.fillRect (left, geo.y (VolumeAutomationScale::levelForDB (db)) - 0.5f, right - left, 1.0f);
    }
    g.setColour (blueAutomation.withAlpha (0.28f));
    g.fillRect (left, geo.y (VolumeAutomationScale::unityLevel()) - 0.5f, right - left, 1.0f);

    // The line: flat before the first dot and after the last; a curved segment
    // in short straight pieces of its own shape.
    const auto line = linePoints (*points, geo);
    juce::Path path;
    if (! line.empty())
        path.startNewSubPath (line.front());
    for (size_t i = 1; i < line.size(); ++i)
        path.lineTo (line[i]);
    g.setColour (blueAutomation);
    g.strokePath (path, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // dB numbers at the left edge of the visible lane.
    const bool tall = geo.lane.getHeight() >= 110.0f;
    g.setFont (monoFont (8.0f));
    g.setColour (blueAutomation.withAlpha (0.75f));
    auto drawMark = [&] (const juce::String& text, double level)
    {
        g.drawText (text, juce::Rectangle<float> (left + 4.0f, geo.y (level) - 5.0f, 40.0f, 10.0f), juce::Justification::centredLeft, false);
    };
    if (tall)
        for (double db : scaleMarks)
            drawMark (db > 0 ? "+" + juce::String ((int) db) : juce::String ((int) db), VolumeAutomationScale::levelForDB (db));
    else
        for (double db : shortScaleMarks)
            drawMark (db > 0 ? "+" + juce::String ((int) db) : juce::String ((int) db), VolumeAutomationScale::levelForDB (db));
    g.setFont (font (8.0f));   // the infinity glyph
    drawMark (juce::String::fromUTF8 ("-∞"), 0.0);

    // Dots.
    for (const auto& p : *points)
    {
        const auto centre = juce::Point<float> (geo.x (p.time), geo.y (p.level));
        if (centre.x < left - dotDiameter || centre.x > right + dotDiameter)
            continue;
        const auto dot = juce::Rectangle<float> (dotDiameter, dotDiameter).withCentre (centre);
        const bool selected = projectState.selectedAutomationPoints().count (p.id) > 0;
        g.setColour (selected ? juce::Colours::white : blueAutomation);
        g.fillEllipse (dot);
        g.setColour (selected ? blueAutomation : juce::Colours::white);
        g.drawEllipse (dot, selected ? 2.5f : 1.0f);
    }
}

void VolumeAutomationLane::paintDragLabel (juce::Graphics& g) const
{
    if (! label.has_value())
        return;
    const auto f = monoFont (10.0f, true);
    g.setFont (f);
    const float w = juce::GlyphArrangement::getStringWidth (f, label->second) + 8.0f;
    const auto centre = juce::Point<float> (label->first.x + 32.0f, std::max (10.0f + dragGeometry.lane.getY(), label->first.y - 12.0f));
    const auto box = juce::Rectangle<float> (w, 14.0f).withCentre (centre);
    g.setColour (black (0.75));
    g.fillRoundedRectangle (box, 3.0f);
    centredText (g, label->second, box, juce::Colours::white, font (10.0f, true));
}

const VolumeAutomationPoint* VolumeAutomationLane::pointAt (juce::Point<float> p, const std::vector<VolumeAutomationPoint>& points,
                                                            const Geometry& geo) const
{
    const VolumeAutomationPoint* best = nullptr;
    float bestDistance = dotHitRadius;
    for (const auto& point : points)
    {
        const float d = p.getDistanceFrom ({ geo.x (point.time), geo.y (point.level) });
        if (d <= bestDistance)
        {
            best = &point;
            bestDistance = d;
        }
    }
    return best;
}

bool VolumeAutomationLane::onLine (juce::Point<float> p, const std::vector<VolumeAutomationPoint>& points, const Geometry& geo) const
{
    if (! geo.lane.contains (p))
        return false;
    const auto line = linePoints (points, geo);
    for (size_t i = 1; i < line.size(); ++i)
        if (distanceToSegment (p, line[i - 1], line[i]) <= lineHitDistance)
            return true;
    return false;
}

bool VolumeAutomationLane::hitsDot (juce::Point<float> p, const juce::String& ownerID, const Geometry& geo) const
{
    if (! projectState.isVolumeAutomationEnabled (ownerID))
        return false;
    const auto* points = projectState.volumeAutomation (ownerID);
    return points != nullptr && pointAt (p, *points, geo) != nullptr;
}

bool VolumeAutomationLane::hits (juce::Point<float> p, const juce::String& ownerID, const Geometry& geo) const
{
    if (! projectState.isVolumeAutomationEnabled (ownerID))
        return false;
    const auto* points = projectState.volumeAutomation (ownerID);
    return points != nullptr && (pointAt (p, *points, geo) != nullptr || onLine (p, *points, geo));
}

bool VolumeAutomationLane::mouseDown (const juce::MouseEvent& e, const juce::String& ownerID, const Geometry& geo)
{
    mouseUp();
    if (! projectState.isVolumeAutomationEnabled (ownerID))
        return false;
    const auto* points = projectState.volumeAutomation (ownerID);
    if (points == nullptr)
        return false;
    if (auto* point = pointAt (e.position, *points, geo))
    {
        // A click selects the dot (Shift adds it to the selection or takes it out); it moves from 1 point of dragging,
        // with every other selected dot.
        const bool wasSelected = projectState.selectedAutomationPoints().count (point->id) > 0;
        activeOwner = ownerID;
        if (e.mods.isShiftDown())
        {
            projectState.selectAutomationPoint (ownerID, point->id, true);
            if (projectState.selectedAutomationPoints().count (point->id) == 0)
                return true;   // taken out, or on another line than the selected dots: nothing to drag
            addedWithShift = true;
        }
        else if (wasSelected)
            pressedSelected = true;
        else
            projectState.selectAutomationPoint (ownerID, point->id);
        pointID = point->id;
        startTime = point->time;
        startLevel = point->level;
        dragGeometry = geo;
        waitingForMove = true;
        return true;
    }
    if (! onLine (e.position, *points, geo))
        return false;
    if (e.mods.isAltDown())
    {
        // Alt-drag on the line bends the segment under the mouse (none before the first dot or after the last).
        activeOwner = ownerID;
        dragGeometry = geo;
        if (auto* segment = segmentStart (geo.time (e.position.x), *points))
        {
            projectState.beginClipEdit();
            started = true;
            bendStart = std::make_pair (segment->id, segment->curve);
        }
        return true;
    }
    // A press on the line adds a dot there and drags it.
    projectState.beginClipEdit();
    started = true;
    const double time = projectState.snappedTimelineTime (geo.time (e.position.x));
    auto id = projectState.addVolumeAutomationPoint (ownerID, time);
    if (! id.has_value())
    {
        // With snap on, the press may land on a dot already there.
        for (const auto& p : *projectState.volumeAutomation (ownerID))
            if (std::abs (p.time - time) < 0.001)
                id = p.id;
    }
    activeOwner = ownerID;
    pointID = id.value_or (juce::String());
    startTime = time;
    startLevel = VolumeAutomationScale::levelAt (time, *projectState.volumeAutomation (ownerID));
    dragGeometry = geo;
    if (pointID.isNotEmpty())
        projectState.selectAutomationPoint (ownerID, pointID);
    projectState.beginAutomationDrag();
    return true;
}

void VolumeAutomationLane::mouseDrag (const juce::MouseEvent& e)
{
    if (activeOwner.isNotEmpty() && bendStart.has_value())
    {
        const double curve = VolumeAutomationScale::clampedCurve (bendStart->second - e.getDistanceFromDragStartY() / (double) bendPixels);
        projectState.setVolumeAutomationCurve (activeOwner, bendStart->first, curve);
        label = std::make_pair (e.position, curveText (curve));
        return;
    }
    if (activeOwner.isEmpty() || pointID.isEmpty())
        return;
    if (waitingForMove)
    {
        if (e.getDistanceFromDragStart() < 1)
            return;
        waitingForMove = false;
        projectState.beginClipEdit();
        projectState.beginAutomationDrag (addedWithShift);
        started = true;
    }
    const auto& geo = dragGeometry;
    const float dx = (float) e.getDistanceFromDragStartX(), dy = (float) e.getDistanceFromDragStartY();
    const float startX = geo.x (startTime), startY = geo.y (startLevel);
    const double time = dx == 0.0f ? startTime : projectState.snappedTimelineTime (geo.time (startX + dx));
    // The two last pixels at the bottom reach silence for sure.
    double level = geo.level (startY + dy);
    if (geo.y (level) >= geo.lane.getBottom() - inset - 2.0f)
        level = 0.0;
    projectState.dragAutomationSelection (pointID, time - startTime, level - startLevel);
    if (const auto* points = projectState.volumeAutomation (activeOwner))
        for (const auto& p : *points)
            if (p.id == pointID)
                label = std::make_pair (juce::Point<float> (geo.x (p.time), geo.y (p.level)), VolumeAutomationScale::text (p.level));
}

void VolumeAutomationLane::mouseUp()
{
    if (started)
        projectState.endClipEdit();
    projectState.endAutomationDrag();
    if (pressedSelected && waitingForMove)
        projectState.selectAutomationPoint (activeOwner, pointID);
    started = waitingForMove = pressedSelected = addedWithShift = false;
    bendStart.reset();
    activeOwner.clear();
    pointID.clear();
    label.reset();
}

bool VolumeAutomationLane::showMenu (juce::Point<float> p, const juce::String& ownerID, const Geometry& geo)
{
    if (! projectState.isVolumeAutomationEnabled (ownerID))
        return false;
    const auto* points = projectState.volumeAutomation (ownerID);
    if (points == nullptr)
        return false;
    // Within 9 points of a dot.
    const VolumeAutomationPoint* hit = nullptr;
    for (const auto& point : *points)
        if (p.getDistanceFrom ({ geo.x (point.time), geo.y (point.level) }) <= 9.0f)
        {
            hit = &point;
            break;
        }
    auto* s = &projectState;
    if (hit == nullptr)
    {
        // A right-click on a curved part of the line: make it straight again.
        const double time = geo.time (p.x);
        const auto* segment = segmentStart (time, *points);
        if (segment == nullptr || segment->curve == 0.0
            || std::abs (geo.y (VolumeAutomationScale::levelAt (time, *points)) - p.y) > 8.0f)
            return false;
        const auto segmentID = segment->id;
        juce::PopupMenu menu;
        menu.addItem (tr ("Straighten Curve"), [s, ownerID, segmentID] { s->straightenVolumeAutomationCurve (ownerID, segmentID); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (
            juce::Rectangle<int> (1, 1).withPosition (juce::Desktop::getMousePosition())));
        return true;
    }
    const auto id = hit->id;
    if (projectState.selectedAutomationPoints().count (id) == 0)
        projectState.selectAutomationPoint (ownerID, id);
    auto item = [] (const juce::String& text, bool enabled, std::function<void()> action, const juce::String& shortcut)
    {
        juce::PopupMenu::Item i (text);
        i.setEnabled (enabled);
        i.setAction (std::move (action));
        i.shortcutKeyDescription = shortcut;
        return i;
    };
    juce::PopupMenu menu;
    menu.addItem (tr ("Enter Value…"), [s, ownerID, id] { s->enterVolumeAutomationLevel (ownerID, id); });
    menu.addItem (item (tr ("Copy"), true, [s] { s->copySelection(); }, "Ctrl+C"));
    menu.addItem (item (tr ("Paste at Playhead"), ! s->isEditLocked() && s->canPaste(), [s] { s->paste(); }, "Ctrl+V"));
    if (projectState.selectedAutomationPoints().size() > 1)
        menu.addItem (tr ("Delete Selected Points"), [s] { s->deleteSelectedAutomationPoints(); });
    else
        menu.addItem (tr ("Delete"), [s, ownerID, id] { s->deleteVolumeAutomationPoint (ownerID, id); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (
        juce::Rectangle<int> (1, 1).withPosition (juce::Desktop::getMousePosition())));
    return true;
}
} // namespace mydaw
