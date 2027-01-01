// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "TempoLane.h"
#include "../Models/Localization.h"
#include "../Models/SnapIndicator.h"
#include "ArrangerView.h"
#include "Theme.h"

#include <limits>

namespace mydaw
{
using namespace Theme;

namespace
{
constexpr float meterHeight = 16.0f;
constexpr float hitRadius = 7.0f;
} // namespace

const juce::Colour TempoLane::lineColour = rgb (0.98, 0.62, 0.24);

TempoLane::TempoLane (ArrangerView& o) : owner (o), projectState (o.state())
{
    setRepaintsOnMouseActivity (false);
    setTooltip (tr ("Tempo track: double-click the lane to add a tempo change, drag its dot to move it, right-click for more."));
}

// Geometry -------------------------------------------------------------------------

juce::Rectangle<float> TempoLane::laneArea() const
{
    return getLocalBounds().toFloat().withTrimmedLeft ((float) ArrangerView::headerColumnWidth);
}

float TempoLane::xOfTick (juce::int64 tick) const
{
    return (float) ArrangerView::headerColumnWidth
         + drawable (projectState.tempoMap().seconds (tick) * owner.pixelsPerSecond() - owner.scrollX());
}

double TempoLane::tickAtX (float x) const
{
    return std::max (0.0, projectState.tempoMap().ticks ((x - (float) ArrangerView::headerColumnWidth + owner.scrollX()) / owner.pixelsPerSecond()));
}

TempoLane::Range TempoLane::shownRange (const TempoMap& map)
{
    // At least 40 BPM, so a small change looks small.
    double low = map.tempos().front().bpm, high = low;
    for (const auto& tempo : map.tempos())
    {
        low = std::min (low, tempo.bpm);
        high = std::max (high, tempo.bpm);
    }
    const double spare = std::max (6.0, (40.0 - (high - low)) / 2.0);
    return { low - spare, high + spare };
}

float TempoLane::yOfBPM (double bpm, Range range) const
{
    const float top = meterHeight + 12.0f, bottom = (float) getHeight() - 7.0f;
    return bottom - (float) ((bpm - range.low) / (range.high - range.low)) * (bottom - top);
}

std::optional<size_t> TempoLane::tempoAt (juce::Point<float> p) const
{
    const auto& tempos = projectState.tempoMap().tempos();
    if (! laneArea().contains (p))
        return std::nullopt;
    const auto range = shownRange (projectState.tempoMap());
    for (size_t i = tempos.size(); i-- > 0;)
        if (std::abs (xOfTick (tempos[i].tick) - p.x) <= hitRadius && std::abs (yOfBPM (tempos[i].bpm, range) - p.y) <= hitRadius + 2.0f)
            return i;
    return std::nullopt;
}

juce::Rectangle<float> TempoLane::meterRect (const MeterChange& change) const
{
    return { xOfTick (projectState.tempoMap().bar (change.bar).startTick), 1.0f, 34.0f, meterHeight - 2.0f };
}

const MeterChange* TempoLane::meterAt (juce::Point<float> p) const
{
    const auto& meters = projectState.tempoMap().meters();
    if (! laneArea().contains (p))
        return nullptr;
    for (auto it = meters.rbegin(); it != meters.rend(); ++it)
        if (meterRect (*it).contains (p))
            return &*it;
    return nullptr;
}

juce::int64 TempoLane::newTempoTick (float x) const
{
    const double tick = tickAtX (x);
    if (projectState.snapToGrid())
    {
        SnapIndicator::instance().noteSnap();
        return projectState.tempoMap().nearestBeat (tick);
    }
    return MIDITiming::clamped ((juce::int64) std::llround (std::min (tick, (double) MIDITiming::maximumTicks)));
}

// Drawing --------------------------------------------------------------------------

void TempoLane::paint (juce::Graphics& g)
{
    const float rowHeight = (float) getHeight();

    // Header.
    const auto header = getLocalBounds().withWidth (ArrangerView::headerColumnWidth);
    g.setColour (rgb (0.15, 0.16, 0.18));
    g.fillRect (header);
    metronomeSymbol (g, header.withTrimmedLeft (10).withWidth (14).toFloat(), lineColour, 11.0f);
    g.setColour (white (0.85));
    g.setFont (font (11.0f, true));
    g.drawText (tr ("TEMPO"), header.withTrimmedLeft (30), juce::Justification::centredLeft);

    // Lane.
    const auto lane = laneArea();
    juce::Graphics::ScopedSaveState saved (g);
    g.reduceClipRegion (lane.getSmallestIntegerContainer());
    g.setColour (rgb (0.10, 0.10, 0.13));
    g.fillRect (lane);
    const double pps = owner.pixelsPerSecond();
    if (pps <= 0.0)
        return;
    const auto& map = projectState.tempoMap();

    // Bar lines, none closer together than 4 points.
    g.setColour (white (0.08));
    float lastX = -std::numeric_limits<float>::infinity();
    for (auto bar = map.barAtTick ((juce::int64) tickAtX (lane.getX()));; bar = map.bar (bar.index + 1))
    {
        const float x = xOfTick (bar.startTick);
        if (x > lane.getRight())
            break;
        if (x >= lane.getX() && x - lastX >= 4.0f)
        {
            g.fillRect (x, 0.0f, 1.0f, rowHeight);
            lastX = x;
        }
    }

    // The line. Its x are the song's as it plays now, also while a dot is
    // dragged: the song moves on release.
    const auto& shown = drag.has_value() ? drag->preview : map;
    const auto& tempos = shown.tempos();
    const auto range = drag.has_value() ? drag->range : shownRange (shown);
    // Far outside the view a path would lose its precision.
    const auto limited = [&] (float x) { return juce::jlimit (lane.getX() - 20.0f, lane.getRight() + 20.0f, x); };
    juce::Path line;
    for (size_t i = 0; i < tempos.size(); ++i)
    {
        const float startX = xOfTick (tempos[i].tick), startY = yOfBPM (tempos[i].bpm, range);
        const bool hasNext = i + 1 < tempos.size();
        const float endX = hasNext ? xOfTick (tempos[i + 1].tick) : std::max (startX, lane.getRight());
        if (i == 0)
            line.startNewSubPath (limited (startX), startY);
        else
            line.lineTo (limited (startX), startY);
        if (! hasNext || ! tempos[i].isGradual)
        {
            line.lineTo (limited (endX), startY);
            continue;
        }
        // Straight over the beats is a curve over time.
        for (float x = std::max (startX, lane.getX()); x < std::min (endX, lane.getRight()); x += 4.0f)
            line.lineTo (x, yOfBPM (shown.bpmAtTick (tickAtX (x)), range));
        // (Cut off by the view's edge, its end is out of sight.)
        line.lineTo (limited (endX), yOfBPM (tempos[i + 1].bpm, range));
    }
    g.setColour (lineColour);
    g.strokePath (line, juce::PathStrokeType (1.5f));

    const auto labelFont = monoFont (10.0f, true);
    float labelEnd = -std::numeric_limits<float>::infinity();
    for (size_t i = 0; i < tempos.size(); ++i)
    {
        const juce::Point<float> centre { xOfTick (tempos[i].tick), yOfBPM (tempos[i].bpm, range) };
        if (centre.x < lane.getX() - 60.0f || centre.x > lane.getRight() + 10.0f)
            continue;
        const bool isDragged = drag.has_value() && drag->index == i;
        g.setColour (isDragged ? juce::Colours::white : lineColour);
        g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (centre));
        const float labelX = centre.x + 6.0f;
        if (labelX <= labelEnd && ! isDragged)
            continue;
        const auto text = ProjectState::tempoText (tempos[i].bpm);
        const float width = juce::GlyphArrangement::getStringWidth (labelFont, text) + 2.0f;
        g.setColour (white (0.9));
        g.setFont (labelFont);
        g.drawText (text, juce::Rectangle<float> (labelX, centre.y - 14.0f, width, 12.0f), juce::Justification::centredLeft, false);
        labelEnd = labelX + width + 1.0f;
    }

    // Time signatures.
    for (const auto& change : map.meters())
    {
        const auto box = meterRect (change);
        if (box.getRight() < lane.getX() || box.getX() > lane.getRight())
            continue;
        g.setColour (juce::Colour::greyLevel (0.30f));
        g.fillRoundedRectangle (box, 3.0f);
        centredText (g, juce::String (change.meter.beatsPerBar) + "/" + juce::String (change.meter.beatUnit), box, juce::Colours::white, labelFont);
    }

    // The playhead.
    const float x = (float) ArrangerView::headerColumnWidth + drawable (owner.playheadTime() * pps - owner.scrollX());
    g.setColour (owner.playheadColour());
    g.fillRect (x - 1.0f, 0.0f, 2.0f, rowHeight);
    lastPlayheadX = x;

    // Bottom line.
    g.setColour (white (0.18));
    g.fillRect (0.0f, rowHeight - 1.0f, (float) getWidth(), 1.0f);
}

// Mouse ----------------------------------------------------------------------------

void TempoLane::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        menuAt (e.position).showMenuAsync ({});
        return;
    }
    if (e.getNumberOfClicks() >= 2)
        return;   // mouseDoubleClick
    const auto hit = tempoAt (e.position);
    if (! hit.has_value() || ! projectState.canEditTempoMap())
        return;
    const auto& map = projectState.tempoMap();
    drag = Drag { *hit, e.position, map, shownRange (map), map, false };
    repaint();
}

void TempoLane::mouseDrag (const juce::MouseEvent& e)
{
    if (! drag.has_value())
        return;
    const auto moved = e.position - drag->start;
    if (! drag->changed && moved.getDistanceFromOrigin() < 3.0f)
        return;
    drag->changed = true;
    const auto original = drag->map.tempos()[drag->index];
    const double perPoint = (drag->range.high - drag->range.low) / (double) ((float) getHeight() - 7.0f - meterHeight - 12.0f);
    const bool fine = e.mods.isAltDown();
    const double raw = original.bpm - moved.y * perPoint * (fine ? 0.1 : 1.0);
    // Sideways only when meant: a small slip keeps the place.
    const bool moves = std::abs (moved.x) >= 6.0f || drag->preview.tempos()[drag->index].tick != original.tick;
    const auto tick = moves ? newTempoTick (xOfTick (original.tick) + moved.x) : original.tick;
    const double bpm = std::abs (moved.y) < 3.0f ? original.bpm : fine ? std::round (raw * 10.0) / 10.0 : std::round (raw);
    drag->preview = ProjectState::movedTempo (drag->index, tick, bpm, drag->map);
    repaint();
}

void TempoLane::mouseUp (const juce::MouseEvent&)
{
    if (! drag.has_value())
        return;
    const auto finished = std::move (*drag);
    drag.reset();
    repaint();
    if (finished.changed)
        projectState.changeTempoMap (finished.preview);
}

void TempoLane::mouseDoubleClick (const juce::MouseEvent& e)
{
    drag.reset();
    if (e.mods.isPopupMenu() || ! laneArea().contains (e.position))
        return;
    const auto& tempos = projectState.tempoMap().tempos();
    if (const auto* change = meterAt (e.position))
        projectState.askMeter (change->bar, false);
    else if (const auto hit = tempoAt (e.position))
        projectState.askTempo (tempos[*hit].tick, false);
    else
    {
        const auto tick = newTempoTick (e.position.x);
        projectState.askTempo (tick, std::none_of (tempos.begin(), tempos.end(), [tick] (const TempoPoint& t) { return t.tick == tick; }));
    }
}

// Menu -----------------------------------------------------------------------------

juce::PopupMenu TempoLane::menuAt (juce::Point<float> p)
{
    juce::PopupMenu menu;
    auto* s = &projectState;
    const auto& map = projectState.tempoMap();
    const auto& tempos = map.tempos();
    const bool canEdit = projectState.canEditTempoMap();
    if (p.x >= (float) ArrangerView::headerColumnWidth)
    {
        if (const auto* change = meterAt (p))
        {
            const auto bar = change->bar;
            menu.addItem (tr ("Change Time Signature…"), canEdit, false, [s, bar] { s->askMeter (bar, false); });
            menu.addItem (tr ("Delete Time Signature Change"), canEdit && bar > 0, false, [s, bar] { s->deleteMeter (bar); });
        }
        else if (const auto index = tempoAt (p))
        {
            const auto tick = tempos[*index].tick;
            menu.addItem (tr ("Change Tempo…"), canEdit, false, [s, tick] { s->askTempo (tick, false); });
            addGradualItem (menu, *index);
            menu.addItem (tr ("Delete Tempo Change"), canEdit && *index > 0, false, [s, tick] { s->deleteTempo (tick); });
        }
        else
        {
            // At the playhead, not where the menu was opened; a time signature
            // at the start of the bar the playhead is in.
            const auto tick = projectState.playheadTick();
            const auto bar = map.barAtTick (tick).index;
            const bool isTaken = std::any_of (tempos.begin(), tempos.end(), [tick] (const TempoPoint& t) { return t.tick == tick; });
            const bool hasMeter = std::any_of (map.meters().begin(), map.meters().end(), [bar] (const MeterChange& m) { return m.bar == bar; });
            menu.addItem (tr ("Add Tempo Change at Playhead…"), canEdit && ! isTaken, false, [s, tick] { s->askTempo (tick, true); });
            menu.addItem (tr ("Add Time Signature Change at Playhead…"), canEdit && ! hasMeter, false, [s, bar] { s->askMeter (bar, true); });
            const auto* section = &map.tempoPoint ((juce::int64) tickAtX (p.x));
            addGradualItem (menu, (size_t) (section - tempos.data()));
        }
        menu.addSeparator();
    }
    menu.addItem (tr ("Hide Tempo Track"), [s] { s->setShowsTempoTrack (false); });
    return menu;
}

void TempoLane::addGradualItem (juce::PopupMenu& menu, size_t index)
{
    // Whether the tempo moves gradually to the next change.
    const auto tempo = projectState.tempoMap().tempos()[index];
    const bool hasNext = index + 1 < projectState.tempoMap().tempos().size();
    menu.addItem (tr ("Change Gradually to the Next Tempo"), projectState.canEditTempoMap() && hasNext, tempo.isGradual && hasNext,
                  [s = &projectState, tempo] { s->setTempo (tempo.bpm, tempo.tick, ! tempo.isGradual); });
}
} // namespace mydaw
