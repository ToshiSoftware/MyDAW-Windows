// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ArrangerView.h"
#include "../Audio/ARAClipHost.h"
#include "../Audio/PluginCatalog.h"
#include "../Control/ControlReferences.h"
#include "../Models/ClipEditing.h"
#include "../Models/AppSettings.h"
#include "../Models/ClipLayering.h"
#include "../Models/Localization.h"
#include "../Models/Takes.h"
#include "../Models/VolumeAutomation.h"
#include "FadeSettingsDialog.h"
#include "TakeHeader.h"
#include "VolumeAutomationLane.h"
#include "WaveformCache.h"

#include <juce_audio_formats/juce_audio_formats.h>

namespace mydaw
{
using namespace Theme;

namespace
{
bool blinkLit() { return (juce::Time::currentTimeMillis() / 500) % 2 == 0; }

bool isArrangerTrack (const TrackDocument& t)
{
    // Buses and instrument outputs live in the mixer only; takes belong to their track.
    return t.kind == "audio" || t.kind == "instrument";
}

/** Bar:beat:tick (480 per beat) in beat mode, h:m:s.ms in time mode (the flag's position tooltip). */
juce::String positionText (const ProjectState& state, double time)
{
    const auto& doc = state.document();
    if (doc.showsBeats)
    {
        const auto& map = state.tempoMap();
        const auto tick = map.tick (std::max (0.0, time));
        const auto position = map.position (tick);
        const auto ticksPerBeat = MIDITiming::ticksPerMeterBeat (map.meterAtTick (tick));
        return juce::String::formatted ("%03d:%02d:%03d", (int) position.bar + 1, (int) position.beat + 1, (int) (position.tick * 480 / ticksPerBeat));
    }
    const int totalMs = juce::roundToInt (std::max (0.0, time) * 1000.0);
    const int seconds = totalMs / 1000;
    return juce::String::formatted ("%02d:%02d:%02d.%03d", seconds / 3600, (seconds / 60) % 60, seconds % 60, totalMs % 1000);
}
} // namespace

//==============================================================================
// Ruler
//==============================================================================
class ArrangerView::Ruler : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit Ruler (ArrangerView& o) : owner (o) { setRepaintsOnMouseActivity (false); }

    double lastBallX = -100.0;

    void paint (juce::Graphics& g) override
    {
        auto& state = owner.projectState;
        const auto& doc = state.document();
        const double pps = owner.pixelsPerSecond();
        const double scroll = owner.scrollX();
        const float width = (float) getWidth(), height = (float) getHeight();

        g.fillAll (rulerBackground);
        g.setColour (white (0.1));
        g.fillRect (0.0f, height - 1.0f, width, 1.0f);

        // Ticks: every beat (bars marked) or every 1 / 5 / 10 s.
        const auto& map = state.tempoMap();
        const double interval = pps > 120 ? 1.0 : (pps > 40 ? 5.0 : 10.0);
        const double firstTime = scroll / pps;
        int marker = std::max (0, (int) std::floor (firstTime / interval) - 1);
        // From the bar before the first one in view, whose number may reach in.
        auto beat = map.beatAtOrAfter (map.bar (std::max<juce::int64> (0, map.barAtTick (map.tick (firstTime)).index - 1)).startTick);
        float barLabelMaxX = -1.0e9f;
        for (;; ++marker, beat = map.beatAfter (beat))
        {
            const double time = doc.showsBeats ? map.seconds (beat.tick) : marker * interval;
            const float x = (float) (time * pps - scroll);
            if (x >= width + 40.0f)
                break;
            const bool isBarStart = doc.showsBeats && beat.isBarStart();
            if (isBarStart)
            {
                const float barWidth = drawable (map.seconds (beat.tick + MIDITiming::ticksPerBar (beat.meter)) * pps - scroll) - x;
                g.setColour (orange.withAlpha (beat.bar % 2 == 0 ? 0.055f : 0.025f));
                g.fillRect (x, 0.0f, barWidth, height);
            }
            g.setColour (isBarStart ? orange.withAlpha (0.95f) : white (0.35));
            const float tickTop = isBarStart ? height - 20.0f : height - 10.0f;
            g.fillRect (isBarStart ? x - 1.0f : x - 0.5f, tickTop, isBarStart ? 2.0f : 1.0f, height - tickTop);

            juce::String label;
            if (doc.showsBeats)
                label = isBarStart ? juce::String (beat.bar + 1) : juce::String (beat.beat + 1);
            else
                label = juce::String::formatted ("%02d:%02d", (int) time / 60, (int) time % 60);
            g.setColour (isBarStart ? orange : white (0.6));
            const auto labelFont = font (isBarStart ? 12.0f : 8.0f, true);
            g.setFont (labelFont);
            const float halfWidth = juce::GlyphArrangement::getStringWidth (labelFont, label) / 2.0f;
            if (doc.showsBeats && ! isBarStart)
            {
                // Beat numbers sit right above their tick, so they stay on it at
                // any zoom; at 25 px/s or less (the zoom value in the transport
                // bar) they would crowd, so none. One that would touch the bar
                // number is left out too.
                if ((int) pps > 25 && x - halfWidth > barLabelMaxX + 2.0f)
                    g.drawText (label, juce::Rectangle<float> (x - 40.0f, height - 16.0f - 8.0f, 80.0f, 16.0f), juce::Justification::centred, false);
            }
            else
            {
                g.drawText (label, juce::Rectangle<float> (x + 16.0f - 40.0f, 22.0f - 8.0f, 80.0f, 16.0f), juce::Justification::centred, false);
                barLabelMaxX = x + 16.0f + halfWidth;
            }
        }

        // Past the song's end: only there to fill the view.
        const float songEndX = (float) (state.songLength() * pps - scroll);
        if (songEndX < width)
        {
            g.setColour (black (0.28));
            g.fillRect (std::max (0.0f, songEndX), 0.0f, width - std::max (0.0f, songEndX), height);
        }

        // Song start / end flags (under the punch handles).
        if (auto start = state.songStartTime())
            drawFlag (g, true, *start);
        if (auto end = state.songEndTime())
            drawFlag (g, false, *end);

        // The range of the punch (red) and the repeat (green), gray with both off
        // and for the repeat during a recording, which does not repeat;
        // the punch blinks while standing by and is lit while recording inside.
        const float startX = drawable (map.secondsAtBeat (doc.punchRange.startBeat) * pps - scroll);
        const float endX = drawable (map.secondsAtBeat (doc.punchRange.endBeat) * pps - scroll);
        auto& engine = state.engine();
        const bool enabled = doc.punchRange.enabled, isActive = enabled || doc.punchRange.repeats;
        const bool repeatRests = ! enabled && isActive && engine.isRecordPass();
        const auto rangeColour = enabled ? red : (isActive && ! repeatRests ? green : juce::Colours::grey);
        const bool lit = ! (enabled && engine.isRecordPass() && ! engine.isPunchRecording()) || blinkLit();
        g.setColour (rangeColour.withAlpha (isActive ? (lit ? 0.38f : 0.12f) : 0.08f));
        g.fillRect (startX, 0.0f, std::max (1.0f, endX - startX), 10.0f);
        if (isActive)
        {
            g.setColour (white (repeatRests ? 0.5 : 0.95));
            g.setFont (font (8.0f, true));
            g.drawText (enabled ? tr ("PUNCH") : tr ("REPEAT"), juce::Rectangle<float> (startX + 7.0f, 0.0f, 60.0f, 11.0f),
                        juce::Justification::centredLeft, false);
        }
        for (float x : { punchHandleX (true), punchHandleX (false) })
        {
            const auto capsule = juce::Rectangle<float> (10.0f, 14.0f).withCentre ({ x, 6.0f });
            g.setColour (rangeColour);
            g.fillRoundedRectangle (capsule, 5.0f);
            g.setColour (juce::Colours::white);
            g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (capsule.getCentre()));
        }

        // The playhead's ball: bounces once per beat while the transport runs.
        const double now = owner.playheadTime();
        const float ballX = drawable (now * pps - scroll);
        float lift = 0.0f;
        if (engine.isPlaying())
        {
            const double ticks = map.ticks (std::max (0.0, now));
            const auto bar = map.barAtTick ((juce::int64) std::floor (ticks));
            const double phase = std::fmod ((ticks - (double) bar.startTick) / (double) MIDITiming::ticksPerMeterBeat (bar.meter), 1.0);
            lift = 16.0f * (float) std::sin (juce::MathConstants<double>::pi * phase);
        }
        g.setColour (owner.playheadColour());
        g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ ballX, height - 6.0f - lift }));
        lastBallX = ballX;

        // The dragged flag's position.
        if (drag == Drag::songStart || drag == Drag::songEnd)
        {
            const bool isStart = drag == Drag::songStart;
            if (auto t = isStart ? state.songStartTime() : state.songEndTime())
            {
                const float x = drawable (*t * pps - scroll);
                const auto text = positionText (state, *t);
                const auto f = monoFont (9.0f, true);
                const float w = juce::GlyphArrangement::getStringWidth (f, text) + 8.0f;
                const auto box = juce::Rectangle<float> (isStart ? x + 3.0f : x - 3.0f - w, 15.0f, w, 14.0f);
                g.setColour (black (0.85));
                g.fillRoundedRectangle (box, 3.0f);
                centredText (g, text, box, juce::Colours::white, f);
            }
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        auto& state = owner.projectState;
        if (e.mods.isPopupMenu())
        {
            showFlagMenu (e.position.x);
            return;
        }
        const auto p = e.position;
        // The punch handles win where they overlap a flag; Alt lets the drag through to the flag.
        if (! e.mods.isAltDown() && std::abs (p.x - punchHandleX (true)) <= 12.0f && p.y <= 22.0f)
            beginDrag (Drag::punchStart, state.tempoMap().secondsAtBeat (state.document().punchRange.startBeat));
        else if (! e.mods.isAltDown() && std::abs (p.x - punchHandleX (false)) <= 12.0f && p.y <= 22.0f)
            beginDrag (Drag::punchEnd, state.tempoMap().secondsAtBeat (state.document().punchRange.endBeat));
        else if (auto start = state.songStartTime(); start && pennantHit (true, *start, p))
            beginDrag (Drag::songStart, *start);
        else if (auto end = state.songEndTime(); end && pennantHit (false, *end, p))
            beginDrag (Drag::songEnd, *end);
        else
        {
            drag = Drag::seek;
            seekTarget.reset();
            seek (p.x);
        }
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        auto& state = owner.projectState;
        const double pps = owner.pixelsPerSecond();
        const double raw = dragStartTime + e.getDistanceFromDragStartX() / pps;
        switch (drag)
        {
            case Drag::seek:
                seek (e.position.x);
                break;
            case Drag::punchStart:
            {
                const double beat = state.tempoMap().beat (state.snappedTimelineTime (std::max (0.0, raw)));
                const auto& r = state.document().punchRange;
                state.setPunchRange (std::min (beat, r.endBeat - 1.0), r.endBeat);
                break;
            }
            case Drag::punchEnd:
            {
                const double beat = state.tempoMap().beat (state.snappedTimelineTime (std::max (0.0, raw)));
                const auto& r = state.document().punchRange;
                state.setPunchRange (r.startBeat, std::max (beat, r.startBeat + 1.0));
                break;
            }
            case Drag::songStart:
            case Drag::songEnd:
                // A press alone leaves the flag where it is, even off the grid.
                if (e.getDistanceFromDragStartX() == 0)
                    break;
                if (drag == Drag::songStart)
                    state.setSongStart (state.snappedTimelineTime (raw));
                else
                    state.setSongEnd (state.snappedTimelineTime (raw));
                break;
            case Drag::none:
                break;
        }
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        drag = Drag::none;
        seekTarget.reset();
        repaint();
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        auto& state = owner.projectState;
        juce::String tip;
        if (auto start = state.songStartTime(); start && pennantHit (true, *start, e.position))
            tip = tr ("Song start");
        else if (auto end = state.songEndTime(); end && pennantHit (false, *end, e.position))
            tip = tr ("Song end");
        setTooltip (tip);
    }

private:
    enum class Drag { none, seek, punchStart, punchEnd, songStart, songEnd };

    ArrangerView& owner;
    Drag drag = Drag::none;
    double dragStartTime = 0.0;
    std::optional<double> seekTarget;

    float timeToX (double t) const { return drawable (t * owner.pixelsPerSecond() - owner.scrollX()); }
    double xToTime (float x) const { return std::max (0.0, (x + owner.scrollX()) / owner.pixelsPerSecond()); }

    float punchHandleX (bool start) const
    {
        const auto& state = owner.projectState;
        const auto& r = state.document().punchRange;
        const double t = state.tempoMap().secondsAtBeat (start ? r.startBeat : r.endBeat);
        // Kept inside the ruler at the timeline's left end.
        const double timelineX = std::max (12.0, t * owner.pixelsPerSecond());
        return drawable (timelineX - owner.scrollX());
    }

    bool pennantHit (bool start, double time, juce::Point<float> p) const
    {
        const float x = timeToX (time);
        const float left = start ? x - 2.0f : x + 2.0f - 13.0f;
        return p.y <= 13.0f && p.x >= left && p.x <= left + 13.0f;
    }

    void drawFlag (juce::Graphics& g, bool pointsRight, double time) const
    {
        const float x = timeToX (time);
        g.setColour (flagBlue);
        g.fillRect (x - 0.75f, 0.0f, 1.5f, (float) getHeight());
        const float tip = pointsRight ? x + 10.0f : x - 10.0f;
        juce::Path p;
        p.addTriangle (x, 1.0f, tip, 6.0f, x, 11.0f);
        g.fillPath (p);
    }

    void beginDrag (Drag d, double startTime)
    {
        drag = d;
        dragStartTime = startTime;
    }

    void seek (float x)
    {
        auto& state = owner.projectState;
        const double target = state.snappedTimelineTime (xToTime (x));
        // Within one drag, seek (and so restart playback) only when the snapped position changes.
        if (seekTarget.has_value() && *seekTarget == target)
            return;
        seekTarget = target;
        state.seek (target);   // the change message redraws the lanes
    }

    void showFlagMenu (float x)
    {
        auto& state = owner.projectState;
        const double time = state.snappedTimelineTime (xToTime (x));
        juce::PopupMenu menu;
        menu.addItem (juce::PopupMenu::Item (tr ("Set Song Start Here")).setEnabled (state.canPlaceSongStart (time))
                          .setAction ([&state, time] { state.setSongStart (time); }));
        menu.addItem (juce::PopupMenu::Item (tr ("Set Song End Here")).setEnabled (state.canPlaceSongEnd (time))
                          .setAction ([&state, time] { state.setSongEnd (time); }));
        const bool hasStart = state.document().songRange.startBeat.has_value();
        const bool hasEnd = state.document().songRange.endBeat.has_value();
        if (hasStart || hasEnd)
            menu.addSeparator();
        if (hasStart)
            menu.addItem (tr ("Remove Song Start"), [&state] { state.setSongStart (std::nullopt); });
        if (hasEnd)
            menu.addItem (tr ("Remove Song End"), [&state] { state.setSongEnd (std::nullopt); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (
            juce::Rectangle<int> (1, 1).withPosition (juce::Desktop::getMousePosition())));
    }
};

//==============================================================================
// Lanes
//==============================================================================
namespace
{
juce::String formatFadeTime (double seconds)
{
    return seconds < 1.0 ? juce::String::formatted ("%.0f ms", seconds * 1000.0) : juce::String::formatted ("%.2f s", seconds);
}

juce::String formatGain (double gainDB)
{
    if (ClipEdit::isSilentGain (gainDB))
        return juce::String::fromUTF8 ("-\xe2\x88\x9e dB");
    return juce::String::formatted ("%+.1f dB", std::abs (gainDB) < 0.05 ? 0.0 : gainDB);
}

juce::String curveTitle (const FadeCurve& curve)
{
    switch (curve.kind)
    {
        case FadeCurve::Kind::automatic:  return tr ("Auto");
        case FadeCurve::Kind::equalPower: return tr ("Equal Power");
        case FadeCurve::Kind::bend:       return curve.midpoint == 0.5 ? tr ("Linear") : tr ("Custom");
    }
    return {};
}

juce::String formatCurve (const FadeCurve& curve)
{
    const auto midpointDB = juce::String::formatted ("%.1f", 20.0 * std::log10 (Fade::midpointGain (curve)));
    return trFormat ("Mid %@ dB  %@", { midpointDB, curveTitle (curve) });
}

/** "Guitar_001.wav, mono 24bit 44.1kHz 7.8MB": the name, then the format and size when the file can be read. */
juce::String fileDescription (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
        return file.getFileName();
    juce::String channels;
    switch (reader->numChannels)
    {
        case 1:  channels = "mono"; break;
        case 2:  channels = "stereo"; break;
        default: channels = juce::String ((int) reader->numChannels) + "ch"; break;
    }
    const auto bits = juce::String ((int) reader->bitsPerSample) + (reader->usesFloatingPointData ? "bit float" : "bit");
    const auto rate = juce::String::formatted ("%gkHz", std::round (reader->sampleRate / 100.0) / 10.0);
    // As ByteCountFormatter (.file) writes it, without the space.
    const double size = (double) file.getSize();
    juce::String sizeText;
    if (size < 1000.0)
        sizeText = juce::String ((juce::int64) size) + "bytes";
    else if (size < 1.0e6)
        sizeText = juce::String (juce::roundToInt (size / 1.0e3)) + "KB";
    else if (size < 1.0e9)
        sizeText = juce::String (size / 1.0e6, 1) + "MB";
    else
        sizeText = juce::String (size / 1.0e9, 2) + "GB";
    return file.getFileName() + ", " + channels + " " + bits + " " + rate + " " + sizeText;
}

void paintValueTooltip (juce::Graphics& g, const juce::String& text, juce::Point<float> topLeft, bool alignRight)
{
    const auto f = font (10.0f, true);
    const float w = juce::GlyphArrangement::getStringWidth (f, text) + 10.0f;
    auto box = juce::Rectangle<float> (topLeft.x, topLeft.y, w, 16.0f);
    if (alignRight)
        box.setX (topLeft.x - w);
    g.setColour (black (0.85));
    g.fillRoundedRectangle (box, 3.0f);
    centredText (g, text, box, juce::Colours::white, f);
}
} // namespace

class ArrangerView::Lanes : public juce::Component,
                            public juce::FileDragAndDropTarget,
                            private juce::ChangeListener
{
public:
    explicit Lanes (ArrangerView& o) : owner (o), automation (o.projectState)
    {
        setOpaque (true);
        WaveformCache::instance().addChangeListener (this);
    }

    ~Lanes() override { WaveformCache::instance().removeChangeListener (this); }

    float lastPlayheadX = -100.0f;

    void projectChanged()
    {
        peakCache.clear();
        existsCache.clear();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto& state = owner.projectState;
        const double pps = owner.pixelsPerSecond();
        const double scroll = owner.scrollX();
        const float width = (float) getWidth();
        const auto folder = state.isProjectOpen() ? state.projectFolder() : juce::File();
        const auto clipBounds = g.getClipBounds();

        g.fillAll (lanesBackground);

        for (const auto& row : owner.rows)
        {
            const int top = rowLocalTop (row);
            if (top > clipBounds.getBottom() || top + row.height < clipBounds.getY())
                continue;
            paintRow (g, row, folder);
        }

        paintTimeSelection (g);
        paintDragPreview (g, folder);
        paintMIDIDragImages (g);
        paintMarquee (g);

        // Past the song's end.
        const float songEndX = (float) (state.songLength() * pps - scroll);
        if (songEndX < width)
        {
            g.setColour (black (0.28));
            g.fillRect (std::max (0.0f, songEndX), 0.0f, width - std::max (0.0f, songEndX), (float) owner.contentHeight - (float) owner.scrollY);
        }

        // Playhead line (its ball is in the ruler).
        const float x = drawable (owner.playheadTime() * pps - scroll);
        g.setColour (owner.playheadColour());
        g.fillRect (x - 1.0f, 0.0f, 2.0f, (float) std::max (getHeight(), 300));
        lastPlayheadX = x;

        paintHandleTooltip (g);
        automation.paintDragLabel (g);
    }

    /** One row's lane with its clips. */
    void paintRow (juce::Graphics& g, const RowLayout& row, const juce::File& folder)
    {
        auto& state = owner.projectState;
        const double pps = owner.pixelsPerSecond();
        const double scroll = owner.scrollX();
        const float width = (float) getWidth();
        const double timelineWidth = owner.timelineWidth();
        const auto lane = juce::Rectangle<float> (0.0f, (float) rowLocalTop (row), width, (float) row.height);
        const float laneRight = std::min (width, (float) (timelineWidth - scroll));

        if (row.row.isFolder)
        {
            // A folder's lane: empty, with the edges of a track's lane.
            g.setColour (laneBackground);
            g.fillRect (lane.withRight (laneRight));
            return;
        }
        auto* track = state.track (row.row.id);
        if (track == nullptr)
            return;
        const bool isTake = Takes::isTake (*track);
        const bool hasTakes = state.hasTakes (track->id);

        // Lane, tinted red while the track is armed. Not a track in take mode: its armed take is.
        g.setColour (track->isRecordArmed && ! hasTakes ? laneArmedBackground : laneBackground);
        g.fillRect (lane.withRight (laneRight));

        // Grid lines every second (or every 5 s zoomed out).
        const double step = pps > 60 ? 1.0 : 5.0;
        g.setColour (white (0.04));
        for (double t = std::floor (scroll / pps / step) * step; t * pps - scroll < width; t += step)
            g.fillRect ((float) (t * pps - scroll), lane.getY(), 1.0f, lane.getHeight());

        const bool isLive = state.engine().recordingTakeStart().has_value() && liveTakeOf (*track) != nullptr;
        if (! track->clips.empty() || isLive)
            paintClips (g, *track, lane, folder);
        else if (! track->midiClips.empty())
            paintMIDIClips (g, *track, lane);
        else if (isTake ? track->isRecordArmed : ! hasTakes)
            paintPlaceholder (g, *track, lane, timelineWidth - scroll);

        // The lower half of a take selects ranges.
        if (isTake)
        {
            const auto area = lane.withTrimmedTop (lane.getHeight() / 2.0f).withRight (laneRight);
            g.setColour (black (0.12));
            g.fillRect (area);
            g.setColour (white (0.18));
            g.fillRect (area.withHeight (0.5f));
        }

        // The [A] line over the clips.
        if (track->isVolumeAutomationEnabled)
            automation.paint (g, track->id, automationGeometry (row));

        g.setColour (white (0.06));
        g.drawRect (lane, 0.5f);
    }

    // Mouse ------------------------------------------------------------------------

    void mouseDown (const juce::MouseEvent& e) override
    {
        auto& state = owner.projectState;
        resetDrag();
        const auto p = e.position;
        pressContent = toContent (p);
        const auto* row = rowAt (pressContent.y);
        auto* rowTrack = row != nullptr && ! row->row.isFolder ? state.track (row->row.id) : nullptr;
        if (e.mods.isPopupMenu())
        {
            // A dot of the [A] line has its own menu.
            if (rowTrack != nullptr && automation.showMenu (p, rowTrack->id, automationGeometry (*row)))
                return;
            showLaneMenu (p);
            return;
        }
        // Shift-click in the time range lets go of it, the selected dots staying; on a dot, Shift means the dot.
        if (rowTrack != nullptr && e.mods.isShiftDown() && ! e.mods.isCtrlDown() && ! e.mods.isAltDown()
            && state.isInTimeSelection (rowTrack->id, pressContent.x / owner.pixelsPerSecond())
            && ! automation.hitsDot (p, rowTrack->id, automationGeometry (*row)))
        {
            state.clearTimeSelection();
            return;
        }
        // The [A] line and its dots lie over the clips.
        if (rowTrack != nullptr && automation.mouseDown (e, rowTrack->id, automationGeometry (*row)))
        {
            mode = Mode::automation;
            repaint();
            return;
        }
        const auto hit = hitTest (p);
        if (! hit.onTrack)
            return;   // a folder's lane takes no clicks
        hitTrackID = hit.trackID;
        hitClipID = hit.clipID;
        trimClipID = hit.trimClipID;
        if (hit.takeRange)
        {
            mode = Mode::pendingTakeRange;
            return;
        }
        if (hit.midi)
        {
            if (hit.target == Target::trimLeft || hit.target == Target::trimRight)
                mode = hit.target == Target::trimLeft ? Mode::midiPendingTrimLeft : Mode::midiPendingTrimRight;
            else
            {
                mode = Mode::midiPending;
                pressedInLowerHalf = hit.lowerHalf;
                midiPressDown (e);
            }
            return;
        }
        auto* c = hit.clipID.isNotEmpty() ? state.clip (hit.trackID, hit.clipID) : nullptr;
        if (c == nullptr)
        {
            mode = Mode::pendingEmpty;
            return;
        }
        switch (hit.target)
        {
            case Target::gain:
            case Target::fadeIn:
            case Target::fadeOut:
            case Target::curveIn:
            case Target::curveOut:
                beginHandle (hit.target, *c);
                return;
            case Target::trimLeft:
            case Target::trimRight:
                mode = hit.target == Target::trimLeft ? Mode::pendingTrimLeft : Mode::pendingTrimRight;
                pressDown (e.mods);
                return;
            case Target::body:
            case Target::none:
                mode = hit.fileMissing ? Mode::missingClip : Mode::pendingClip;
                pressedInLowerHalf = hit.lowerHalf;
                pressDown (e.mods);
                return;
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;
        if (mode == Mode::automation)
        {
            automation.mouseDrag (e);
            repaint();
            return;
        }
        auto& state = owner.projectState;
        const auto current = toContent (e.position);
        const double pps = owner.pixelsPerSecond();
        const int distance = e.getDistanceFromDragStart();
        if (midiDrag (e, current))
            return;
        auto* c = hitClipID.isNotEmpty() ? state.clip (hitTrackID, hitClipID) : nullptr;

        switch (mode)
        {
            case Mode::pendingEmpty:
                if (distance < 3)
                    return;
                if (e.mods.isCtrlDown())
                {
                    state.beginTimeSelection (pressContent.x / pps, pressContent.y);
                    mode = Mode::timeRange;
                }
                else
                {
                    state.beginMarquee (pressContent, e.mods.isShiftDown());
                    mode = Mode::marquee;
                }
                break;
            case Mode::pendingTakeRange:
                if (distance < 1)
                    return;
                state.beginTimeSelection (pressContent.x / pps, pressContent.y);
                mode = Mode::timeRange;
                rangePress = RangePress::take;
                break;
            case Mode::pendingClip:
                // A range starts at once; with a key held a click adds to the
                // selection, so it may shake a little. Moving a clip starts later.
                if (distance < (e.mods.isCtrlDown() || pressedInLowerHalf ? (e.mods.isCtrlDown() || e.mods.isShiftDown() ? rangeClickDistance : 1) : 10)
                    || c == nullptr)
                    return;
                if (e.mods.isCtrlDown() || pressedInLowerHalf)
                {
                    // Ctrl-drag on a clip, or a drag from its lower half (as in
                    // a take), selects a time range instead of moving.
                    state.beginTimeSelection (pressContent.x / pps, pressContent.y);
                    mode = Mode::timeRange;
                    rangePress = RangePress::clip;
                    break;
                }
                state.beginClipEdit();
                if (! state.isClipSelected (hitTrackID, hitClipID))
                {
                    if (e.mods.isShiftDown())
                        state.toggleClipSelection (hitTrackID, hitClipID);
                    else
                        state.selectClip (hitTrackID, hitClipID);
                }
                state.beginGroupDrag();
                if (e.mods.isAltDown())
                    state.duplicateSelectedClipsInPlace();
                initialStart = state.clip (hitTrackID, hitClipID)->startTime;
                state.beginClipDragPreview();
                mode = Mode::clipMove;
                break;
            case Mode::pendingTrimLeft:
            case Mode::pendingTrimRight:
                if (distance < 10 || state.clip (hitTrackID, trimClipID) == nullptr)
                    return;
                hitClipID = trimClipID;
                state.beginClipTrim (hitTrackID, hitClipID, mode == Mode::pendingTrimLeft);
                mode = mode == Mode::pendingTrimLeft ? Mode::trimLeft : Mode::trimRight;
                break;
            default:
                break;
        }

        c = hitClipID.isNotEmpty() ? state.clip (hitTrackID, hitClipID) : nullptr;
        switch (mode)
        {
            case Mode::marquee:
                state.updateMarquee (pressContent, current);
                break;
            case Mode::timeRange:
                state.updateTimeSelection (current.x / pps, current.y);
                break;
            case Mode::clipMove:
            {
                const double raw = initialStart + (current.x - pressContent.x) / pps;
                // Shift keeps the clips at their time, to move them straight up or down.
                state.updateGroupDrag (e.mods.isShiftDown() ? 0.0 : state.snappedTimelineTime (raw) - initialStart);
                const auto pointerTrack = state.trackIDAtY (current.y);
                dragTrackDelta = trackDelta (pointerTrack);
                // Sideways only until the pointer leaves the clip's own track, as for MIDI clips.
                const bool isOnOwnTrack = pointerTrack.has_value() && *pointerTrack == hitTrackID;
                state.updateClipDragPreview (isOnOwnTrack ? 0.0 : current.y - pressContent.y, dragTrackDelta);
                break;
            }
            case Mode::trimLeft:
                if (c != nullptr)
                {
                    // Past the file's first sample (or the minimum length) the edge stops.
                    const double time = state.snappedTimelineTime (std::max (0.0, current.x / pps));
                    state.editClipHandle ([time] (const auto& handle, auto& doc) { handle.trimStart (doc, time); });
                }
                break;
            case Mode::trimRight:
                if (c != nullptr)
                {
                    const double time = state.snappedTimelineTime (std::max (0.0, current.x / pps));
                    state.editClipHandle ([time] (const auto& handle, auto& doc) { handle.trimEnd (doc, time); });
                }
                break;
            case Mode::gain:
                if (c != nullptr)
                {
                    // 24 dB per 80 points; from -inf the drag starts at the lowest finite gain.
                    const double base = ClipEdit::isSilentGain (initialValue) ? ClipEdit::silenceGainDB : initialValue;
                    const double gainDB = base - e.getDistanceFromDragStartY() * (24.0 / 80.0);
                    state.editClipHandle ([gainDB] (const auto& handle, auto& doc) { handle.setGain (doc, gainDB); });
                }
                break;
            case Mode::fadeIn:
                if (c != nullptr)
                {
                    const double length = std::min (c->duration, std::max (0.0, initialValue + e.getDistanceFromDragStartX() / pps));
                    state.editClipHandle ([length] (const auto& handle, auto& doc) { handle.setFade (doc, true, length); });
                }
                break;
            case Mode::fadeOut:
                if (c != nullptr)
                {
                    const double length = std::min (c->duration, std::max (0.0, initialValue - e.getDistanceFromDragStartX() / pps));
                    state.editClipHandle ([length] (const auto& handle, auto& doc) { handle.setFade (doc, false, length); });
                }
                break;
            case Mode::curveIn:
            case Mode::curveOut:
                if (c != nullptr)
                {
                    const auto curve = Fade::withMidpoint (initialValue - e.getDistanceFromDragStartY() / std::max (20.0, (double) dragBoxHeight));
                    const bool atStart = mode == Mode::curveIn;
                    state.editClipHandle ([curve, atStart] (const auto& handle, auto& doc) { handle.setCurve (doc, atStart, curve); });
                }
                break;
            default:
                break;
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;
        auto& state = owner.projectState;
        const bool isClick = e.getDistanceFromDragStart() <= 10;
        switch (mode)
        {
            case Mode::pendingEmpty:
                state.clearSelection();
                state.setMasterAutomationTarget (false);
                break;
            case Mode::pendingTakeRange:
                state.clearSelection();
                state.selectTrack (hitTrackID);
                break;
            case Mode::pendingClip:
            case Mode::pendingTrimLeft:
            case Mode::pendingTrimRight:
            case Mode::missingClip:
                pressUp (e.mods, isClick);
                break;
            case Mode::marquee:
                state.endMarquee();
                state.endTimeSelection();
                break;
            case Mode::timeRange:
                state.endTimeSelection();
                // Hardly moved: a click.
                if (e.getDistanceFromDragStart() < rangeClickDistance)
                {
                    if (rangePress == RangePress::clip)
                        selectOnClick (e.mods);
                    else if (rangePress == RangePress::take)
                        state.clearSelection();
                }
                break;
            case Mode::clipMove:
                state.endGroupDrag (dragTrackDelta);
                state.endClipDragPreview();
                state.endClipEdit();
                break;
            case Mode::trimLeft:
            case Mode::trimRight:
            case Mode::gain:
            case Mode::fadeIn:
            case Mode::fadeOut:
            case Mode::curveIn:
            case Mode::curveOut:
                state.endClipHandleEdit();
                break;
            case Mode::automation:
                automation.mouseUp();
                break;
            case Mode::midiPending:
            case Mode::midiPendingTrimLeft:
            case Mode::midiPendingTrimRight:
                midiPressUp (e.mods, e.getDistanceFromDragStart() <= 3);
                break;
            case Mode::midiMove:
                midiDragOffset = 0.0f;
                state.endMIDIClipDrag (dragTrackDelta);
                break;
            case Mode::midiTrimLeft:
            case Mode::midiTrimRight:
                state.endClipEdit();
                break;
            case Mode::none:
                break;
        }
        resetDrag();
        repaint();
    }

    void mouseDoubleClick (const juce::MouseEvent& e) override
    {
        // On a curve diamond: back to Auto.
        auto& state = owner.projectState;
        const auto hit = hitTest (e.position);
        if (hit.target != Target::curveIn && hit.target != Target::curveOut)
        {
            // On empty space of an instrument lane (not on the [A] line): a new MIDI clip.
            if (! hit.onTrack || hit.midi || hit.clipID.isNotEmpty() || e.mods.isPopupMenu())
                return;
            const auto* row = rowAt (toContent (e.position).y);
            const auto* t = state.track (hit.trackID);
            if (row == nullptr || t == nullptr || t->kind != "instrument"
                || automation.hits (e.position, t->id, automationGeometry (*row)))
                return;
            state.createMIDIClip (t->id, toContent (e.position).x / owner.pixelsPerSecond());
            return;
        }
        if (state.clip (hit.trackID, hit.clipID) != nullptr)
        {
            const bool atStart = hit.target == Target::curveIn;
            state.beginClipHandleEdit (hit.trackID, hit.clipID);
            state.editClipHandle ([atStart] (const auto& handle, auto& doc) { handle.setCurve (doc, atStart, FadeCurve()); });
            state.endClipHandleEdit();
        }
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        using Cursor = juce::MouseCursor;
        if (const auto* row = rowAt (toContent (e.position).y); row != nullptr && ! row->row.isFolder
            && automation.hits (e.position, row->row.id, automationGeometry (*row)))
        {
            setMouseCursor (Cursor::PointingHandCursor);
            return;
        }
        const auto hit = hitTest (e.position);
        if (hit.takeRange)
        {
            setMouseCursor (Cursor::IBeamCursor);
            return;
        }
        const auto* t = hit.onTrack ? owner.projectState.track (hit.trackID) : nullptr;
        // An open hand over the upper half of a clip and of a take, where clips
        // are moved; the text pointer over a clip's lower half, which selects ranges.
        const bool isClip = hit.clipID.isNotEmpty() && ! hit.fileMissing;
        const auto plain = isClip && hit.lowerHalf ? Cursor::IBeamCursor
                         : isClip || (t != nullptr && Takes::isTake (*t)) ? Cursor::DraggingHandCursor : Cursor::NormalCursor;
        switch (hit.target)
        {
            case Target::trimLeft:  setMouseCursor (trimLeftCursor); break;
            case Target::trimRight: setMouseCursor (trimRightCursor); break;
            case Target::gain:      setMouseCursor (Cursor::UpDownResizeCursor); break;
            case Target::fadeIn:
            case Target::fadeOut:
            case Target::curveIn:
            case Target::curveOut:  setMouseCursor (Cursor::PointingHandCursor); break;
            case Target::body:
            case Target::none:      setMouseCursor (plain); break;
        }
    }

    // Files ------------------------------------------------------------------------

    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        for (const auto& f : files)
            if (juce::File (f).hasFileExtension ("wav;wave;aif;aiff;mid;midi;smf"))
                return true;
        return false;
    }

    void filesDropped (const juce::StringArray& files, int x, int y) override
    {
        auto& state = owner.projectState;
        const auto trackID = state.trackIDAtY (toContent ({ (float) x, (float) y }).y);
        if (! trackID.has_value())
            return;
        for (const auto& f : files)
            if (juce::File (f).hasFileExtension ("wav;wave;aif;aiff;mid;midi;smf"))
            {
                // The first file only, as on the Mac.
                const auto file = juce::File (f);
                const auto id = *trackID;
                juce::MessageManager::callAsync ([weak = juce::WeakReference<ProjectState> (&state), file, id]
                {
                    if (auto* s = weak.get())
                    {
                        if (file.hasFileExtension ("mid;midi;smf"))
                            s->importMIDIFile (file, id);
                        else
                            s->importAudioFile (file, id);
                    }
                });
                return;
            }
    }

private:
    enum class Target { none, body, trimLeft, trimRight, gain, fadeIn, fadeOut, curveIn, curveOut };
    enum class Mode { none, pendingEmpty, pendingTakeRange, marquee, timeRange, pendingClip, missingClip, clipMove,
                      pendingTrimLeft, pendingTrimRight, trimLeft, trimRight, gain, fadeIn, fadeOut, curveIn, curveOut,
                      automation, midiPending, midiMove, midiPendingTrimLeft, midiPendingTrimRight, midiTrimLeft, midiTrimRight };

    struct Hit
    {
        bool onTrack = false;
        juce::String trackID, clipID;
        Target target = Target::none;
        bool fileMissing = false;
        bool midi = false;   // clipID is a MIDI clip's
        bool takeRange = false;   // the lower half of a take, which selects ranges
        bool lowerHalf = false;   // of a clip, which selects ranges too
        juce::String trimClipID;  // the clip whose edge is trimmed: clipID, or one below it
    };

    struct ClipGeometry
    {
        /** To draw: an end far off the screen lies just off it. */
        juce::Rectangle<float> box;
        /** Where the ends are. */
        double left = 0.0, right = 0.0;
        double fadeInWidth = 0.0, fadeOutWidth = 0.0;
        double centre() const { return (left + right) / 2.0; }
        double fadeInEnd() const { return left + fadeInWidth; }
        double fadeOutStart() const { return right - fadeOutWidth; }
        bool fadeInHidden = false, fadeOutHidden = false;   // wholly under other clips
        bool fadeInLocked = false, fadeOutLocked = false;   // no handles
        /** Where the curve handles are on the fades (0 = silent end, 1 = full level). */
        double fadeInHandle = 0.5, fadeOutHandle = 0.5;
        double curveInX() const { return left + fadeInWidth * fadeInHandle; }
        double curveOutX() const { return right - fadeOutWidth * fadeOutHandle; }
        FadeCurve fadeInCurve, fadeOutCurve;
    };

    ArrangerView& owner;
    std::map<juce::String, std::shared_ptr<const WaveformPeaks>> peakCache;
    std::map<juce::String, bool> existsCache;

    /** The pointer over a clip's edge, as on the Mac: a line on the edge and an arrow into the clip. */
    static juce::MouseCursor edgeCursor (bool isLeftEdge)
    {
        constexpr float width = 24.0f, height = 20.0f, line = 6.0f, middle = height / 2.0f;
        constexpr int detail = 4;   // drawn larger, for high display scales
        juce::Path shape;
        shape.addRectangle (line - 1.0f, middle - 7.0f, 2.0f, 14.0f);
        shape.addArrow ({ line + 3.0f, middle, line + 14.0f, middle }, 2.0f, 9.0f, 6.0f);
        if (! isLeftEdge)
            shape.applyTransform (juce::AffineTransform::scale (-1.0f, 1.0f).translated (width, 0.0f));
        juce::Image image (juce::Image::ARGB, (int) width * detail, (int) height * detail, true);
        {
            juce::Graphics g (image);
            g.addTransform (juce::AffineTransform::scale ((float) detail));
            g.setColour (juce::Colours::white);
            g.strokePath (shape, juce::PathStrokeType (2.5f, juce::PathStrokeType::curved));
            g.setColour (juce::Colours::black);
            g.fillPath (shape);
        }
        return { juce::ScaledImage (image, (double) detail), { juce::roundToInt (isLeftEdge ? line : width - line), juce::roundToInt (middle) } };
    }
    const juce::MouseCursor trimLeftCursor = edgeCursor (true), trimRightCursor = edgeCursor (false);

    Mode mode = Mode::none;
    juce::Point<double> pressContent;
    juce::String hitTrackID, hitClipID;
    juce::String trimClipID;   // becomes hitClipID once its edge is dragged: a click is on the upper clip
    bool handledOnPress = false, pressedInLowerHalf = false;
    /** Where the press of a range drag landed: released within rangeClickDistance of it, it was a click there. */
    enum class RangePress { emptyLane, clip, take };
    RangePress rangePress = RangePress::emptyLane;
    static constexpr int rangeClickDistance = 3;
    double initialStart = 0.0, initialValue = 0.0;
    float dragBoxHeight = 20.0f;
    std::optional<float> imageOriginX;   // while a lane is painted into an image (paintInverted)
    int dragTrackDelta = 0;
    juce::int64 midiDragStartTick = 0;   // the pressed MIDI clip's start, or the trimmed edge
    float midiDragOffset = 0.0f;         // while MIDI clips are dragged to another track
    bool midiPressWasSelected = false;   // for a double-click (the piano roll)
    VolumeAutomationLane automation;

    VolumeAutomationLane::Geometry automationGeometry (const RowLayout& row) const
    {
        VolumeAutomationLane::Geometry geo;
        geo.lane = juce::Rectangle<float> (0.0f, (float) rowLocalTop (row), (float) getWidth(), (float) row.height);
        geo.pixelsPerSecond = owner.pixelsPerSecond();
        geo.scrollX = owner.scrollX();
        return geo;
    }

    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        peakCache.clear();
        repaint();
    }

    juce::Point<double> toContent (juce::Point<float> p) const
    {
        return { p.x + owner.scrollX(), p.y + owner.scrollY };
    }

    int rowLocalTop (const RowLayout& row) const
    {
        return row.top - juce::roundToInt (owner.scrollY) + owner.reorderOffset (row.row.id);
    }

    const RowLayout* rowAt (double contentY) const
    {
        for (const auto& row : owner.rows)
            if (contentY >= row.top && contentY < row.top + row.height)
                return &row;
        return nullptr;
    }

    bool fileExists (const juce::File& f)
    {
        const auto key = f.getFullPathName();
        auto it = existsCache.find (key);
        if (it == existsCache.end())
            it = existsCache.emplace (key, f.existsAsFile()).first;
        return it->second;
    }

    juce::File clipFile (const ClipDocument& c) const
    {
        auto& state = owner.projectState;
        return ProjectState::resolvePath (c.filePath, state.isProjectOpen() ? state.projectFolder() : juce::File());
    }

    std::shared_ptr<const WaveformPeaks> peaksFor (const juce::File& f)
    {
        const auto key = f.getFullPathName();
        auto it = peakCache.find (key);
        if (it != peakCache.end())
            return it->second;
        auto p = WaveformCache::instance().peaks (f);
        if (p != nullptr)
            peakCache[key] = p;
        return p;
    }

    /** The lane's layering: only clips whose files exist take part, as in playback;
        clips dragged to another track already count there. */
    std::vector<ClipLayerSpan> laneSpans (const TrackDocument& track) { return ClipLayering::spans (laneClips (track)); }

    std::vector<ClipDocument> laneClips (const TrackDocument& track)
    {
        std::vector<ClipDocument> present;
        for (const auto& c : owner.projectState.layeringClips (track))
            if (fileExists (clipFile (c)))
                present.push_back (c);
        return present;
    }

    /** Middle of a curve handle at progress on its fade, from the clip's top. In a
        take it stays in the upper half, off the fade line when the curve is low:
        the lower half selects ranges. */
    static float curveHandleY (const FadeCurve& curve, double progress, float boxHeight, bool isTake)
    {
        const float y = boxHeight * (float) (1.0 - Fade::value (curve, progress));
        return isTake ? std::min (y, std::max (0.0f, boxHeight / 2.0f - 8.0f)) : y;
    }

    /** What is being recorded into this lane: a track in take mode records into its armed take. */
    const AudioEngine::LiveTake* liveTakeOf (const TrackDocument& track) const
    {
        const auto& state = owner.projectState;
        if (! track.isRecordArmed || ! Takes::holdsAudioClips (track) || state.hasTakes (track.id))
            return nullptr;
        return owner.projectState.engine().liveTake (Takes::isTake (track) ? track.parentTrackID.value_or (juce::String()) : track.id);
    }

    static float boxHeightFor (float laneHeight) { return std::max (20.0f, laneHeight - 4.0f); }

    /** A box from left to right whose ends stay near the screen: far off it they
        would be too large to draw with, and take long to draw dashed. */
    juce::Rectangle<float> visibleBox (double left, double right, float top, float height) const
    {
        const double low = -256.0, high = getWidth() + 256.0;
        const float x = (float) juce::jlimit (low, high, left);
        return { x, top, (float) juce::jlimit (low, high, right) - x, height };
    }

    ClipGeometry geometry (const ClipDocument& c, float laneTop, float laneHeight, const std::vector<ClipLayerSpan>& spans) const
    {
        const double pps = owner.pixelsPerSecond();
        ClipGeometry g;
        g.left = c.startTime * pps - owner.scrollX();
        g.right = g.left + std::max (4.0, c.duration * pps);
        g.box = visibleBox (g.left, g.right, laneTop + 2.0f, boxHeightFor (laneHeight));
        g.fadeInWidth = c.fadeInDuration * pps;
        g.fadeOutWidth = c.fadeOutDuration * pps;
        g.fadeInHidden = ClipLayering::isFadeCovered (spans, c.id, true, c.fadeInDuration);
        g.fadeOutHidden = ClipLayering::isFadeCovered (spans, c.id, false, c.fadeOutDuration);
        // Not while the handle is held: it would vanish under the pointer when the
        // fade gets short enough to lie wholly under the upper clip.
        const bool isHeld = c.id == hitClipID;
        g.fadeInLocked = ! (isHeld && mode == Mode::fadeIn) && ClipLayering::isFadeLocked (spans, c.id, true, c.fadeInDuration);
        g.fadeOutLocked = ! (isHeld && mode == Mode::fadeOut) && ClipLayering::isFadeLocked (spans, c.id, false, c.fadeOutDuration);
        g.fadeInHandle = ClipLayering::curveHandleProgress (spans, c.id, true, c.fadeInDuration);
        g.fadeOutHandle = ClipLayering::curveHandleProgress (spans, c.id, false, c.fadeOutDuration);
        g.fadeInCurve = ClipLayering::resolvedCurve (spans, c.id, true);
        g.fadeOutCurve = ClipLayering::resolvedCurve (spans, c.id, false);
        return g;
    }

    /** The edge of a clip from left to right at x inside it, else its body. */
    static Target edgeAt (double x, double left, double right, double width)
    {
        return x >= right - width ? Target::trimRight : x < left + width ? Target::trimLeft : Target::body;
    }

    static Target midiEdgeAt (double x, double left, double right)
    {
        return x < left + 6.0 ? Target::trimLeft : x >= right - 6.0 ? Target::trimRight : Target::body;
    }

    Hit hitTest (juce::Point<float> p)
    {
        auto& state = owner.projectState;
        Hit hit;
        const auto content = toContent (p);
        const auto* row = rowAt (content.y);
        if (row == nullptr || row->row.isFolder)
            return hit;
        auto* track = state.track (row->row.id);
        if (track == nullptr)
            return hit;
        hit.onTrack = true;
        hit.trackID = track->id;
        const float laneTop = (float) rowLocalTop (*row);
        const bool isTake = Takes::isTake (*track);
        if (isTake && p.y >= laneTop + (float) row->height / 2.0f)
        {
            hit.takeRange = true;
            return hit;
        }
        const auto spans = laneSpans (*track);
        // Under the upper clip's own handles: the start or end of a clip below
        // it, the topmost one first.
        auto findCoveredEdge = [&] (auto below)
        {
            for (; below != track->clips.rend(); ++below)
            {
                if (const auto* preview = state.silencePreview(); preview != nullptr && preview->cutsOf (below->id) != nullptr)
                    continue;
                const auto g = geometry (*below, laneTop, (float) row->height, spans);
                const auto target = edgeAt (p.x, g.left, g.right, 10.0);
                if (target == Target::body || ! g.box.contains (p) || ! fileExists (clipFile (*below)))
                    continue;
                hit.target = target;
                hit.trimClipID = below->id;
                return;
            }
        };
        // The topmost clip under the pointer (later clips lie on top).
        for (auto it = track->clips.rbegin(); it != track->clips.rend(); ++it)
        {
            // While Strip Silence shows what will be left of a clip, it takes no clicks.
            if (const auto* preview = state.silencePreview(); preview != nullptr && preview->cutsOf (it->id) != nullptr)
                continue;
            const auto g = geometry (*it, laneTop, (float) row->height, spans);
            if (! g.box.contains (p))
                continue;
            hit.clipID = it->id;
            hit.fileMissing = ! fileExists (clipFile (*it));
            if (hit.fileMissing)
            {
                hit.target = Target::body;
                findCoveredEdge (std::next (it));
                return hit;
            }
            const double lx = p.x - g.left, w = g.right - g.left;
            const float ly = p.y - g.box.getY(), h = g.box.getHeight();
            hit.lowerHalf = ! isTake && ly > h / 2.0f;
            auto near = [&] (double cx, float cy, float half) { return std::abs (lx - cx) <= half && std::abs (ly - cy) <= half; };
            // From the top of the clip's overlays down.
            if (! g.fadeOutLocked && g.fadeOutWidth >= 16.0 && near (g.curveOutX() - g.left, curveHandleY (g.fadeOutCurve, g.fadeOutHandle, h, isTake), 10.0f))
                hit.target = Target::curveOut;
            else if (! g.fadeInLocked && g.fadeInWidth >= 16.0 && near (g.curveInX() - g.left, curveHandleY (g.fadeInCurve, g.fadeInHandle, h, isTake), 10.0f))
                hit.target = Target::curveIn;
            else if (! g.fadeOutLocked && near (w - g.fadeOutWidth, 0.0f, 8.0f))
                hit.target = Target::fadeOut;
            else if (! g.fadeInLocked && near (g.fadeInWidth, 0.0f, 8.0f))
                hit.target = Target::fadeIn;
            else if (std::abs (lx - w / 2.0) <= 12.0 && ly <= 13.0f)
                hit.target = Target::gain;
            else
            {
                hit.target = edgeAt (p.x, g.left, g.right, 10.0);
                hit.trimClipID = it->id;
                if (hit.target == Target::body)
                    findCoveredEdge (std::next (it));
            }
            return hit;
        }
        // MIDI clips: the topmost, at least 4 px wide; 6 px edges trim, also those
        // of a clip below it. Not while recording.
        if (state.isEditLocked())
            return hit;
        for (auto it = track->midiClips.rbegin(); it != track->midiClips.rend(); ++it)
        {
            const auto midi = midiBox (*it, laneTop, (float) row->height);
            const double right = std::max (midi.left + 4.0, midi.right);
            if (p.x < midi.left || p.x >= right || p.y < midi.box.getY() || p.y >= midi.box.getBottom())
                continue;
            hit.clipID = it->id;
            hit.midi = true;
            hit.lowerHalf = p.y > midi.box.getCentreY();
            hit.target = midiEdgeAt (p.x, midi.left, right);
            hit.trimClipID = it->id;
            for (auto below = std::next (it); hit.target == Target::body && below != track->midiClips.rend(); ++below)
            {
                const auto box = midiBox (*below, laneTop, (float) row->height);
                const double end = std::max (box.left + 4.0, box.right);
                if (p.x < box.left || p.x >= end)
                    continue;
                hit.target = midiEdgeAt (p.x, box.left, end);
                hit.trimClipID = below->id;
            }
            return hit;
        }
        return hit;
    }

    void resetDrag()
    {
        midiDragOffset = 0.0f;
        mode = Mode::none;
        hitTrackID.clear();
        hitClipID.clear();
        trimClipID.clear();
        handledOnPress = pressedInLowerHalf = false;
        rangePress = RangePress::emptyLane;
        dragTrackDelta = 0;
    }

    /** Mouse-down on an unselected clip selects it (Shift adds); Ctrl waits for
        mouse-up, as Ctrl-drag selects a time range instead. */
    void pressDown (const juce::ModifierKeys& mods)
    {
        auto& state = owner.projectState;
        handledOnPress = ! mods.isCtrlDown() && ! state.isClipSelected (hitTrackID, hitClipID);
        if (! handledOnPress)
            return;
        if (mods.isShiftDown())
            state.toggleClipSelection (hitTrackID, hitClipID);
        else
            state.selectClip (hitTrackID, hitClipID);
    }

    /** Mouse-up without a drag: Ctrl / Shift toggles, otherwise the only selection,
        unless mouse-down already selected. */
    void pressUp (const juce::ModifierKeys& mods, bool isClick)
    {
        if (isClick && ! handledOnPress)
            selectOnClick (mods);
    }

    void selectOnClick (const juce::ModifierKeys& mods)
    {
        auto& state = owner.projectState;
        if (mods.isCtrlDown() || mods.isShiftDown())
            state.toggleClipSelection (hitTrackID, hitClipID);
        else
            state.selectClip (hitTrackID, hitClipID);
    }

    void beginHandle (Target target, const ClipDocument& c)
    {
        auto& state = owner.projectState;
        const auto* row = rowAt (pressContent.y);
        dragBoxHeight = boxHeightFor (row != nullptr ? (float) row->height : 24.0f);
        switch (target)
        {
            case Target::gain:    mode = Mode::gain; initialValue = c.gainDB; break;
            case Target::fadeIn:  mode = Mode::fadeIn; initialValue = c.fadeInDuration; break;
            case Target::fadeOut: mode = Mode::fadeOut; initialValue = c.fadeOutDuration; break;
            case Target::curveIn:
            case Target::curveOut:
            {
                auto* track = state.track (hitTrackID);
                const auto spans = laneSpans (*track);
                const bool atStart = target == Target::curveIn;
                mode = atStart ? Mode::curveIn : Mode::curveOut;
                initialValue = Fade::midpointGain (ClipLayering::resolvedCurve (spans, c.id, atStart));
                break;
            }
            default:
                break;
        }
        state.beginClipHandleEdit (hitTrackID, hitClipID);
        repaint();
    }

    /** Tracks from the dragged clip's track to destination (0 outside every track). */
    int trackDelta (const std::optional<juce::String>& destination) const
    {
        if (! destination.has_value())
            return 0;
        const auto laneIDs = owner.projectState.visibleTrackIDs();
        auto from = std::find (laneIDs.begin(), laneIDs.end(), hitTrackID);
        auto to = std::find (laneIDs.begin(), laneIDs.end(), *destination);
        if (from == laneIDs.end() || to == laneIDs.end())
            return 0;
        return (int) (to - from);
    }

    // MIDI clips (WaveformLaneView's MIDIClipView) ---------------------------------------

    struct MIDIBox
    {
        juce::Rectangle<float> box;   // to draw (visibleBox)
        double left = 0.0, right = 0.0;
    };

    MIDIBox midiBox (const MIDIClipDocument& c, float laneTop, float laneHeight) const
    {
        auto& state = owner.projectState;
        const double pps = owner.pixelsPerSecond();
        MIDIBox result;
        result.left = state.secondsOfTick (c.startTick) * pps - owner.scrollX();
        result.right = std::max (result.left + 2.0, state.secondsOfTick (c.startTick + c.lengthTicks) * pps - owner.scrollX());
        result.box = visibleBox (result.left, result.right, laneTop + 2.0f, std::max (1.0f, laneHeight - 4.0f));
        return result;
    }

    /** Mouse-down: a press on an unselected clip selects it (Shift adds); Ctrl
        waits for mouse-up, as Ctrl-drag selects a time range instead. A
        double-click opens the piano roll only on a clip that was selected before it. */
    void midiPressDown (const juce::MouseEvent& e)
    {
        auto& state = owner.projectState;
        const bool selected = state.isClipSelected (hitTrackID, hitClipID);
        if (e.getNumberOfClicks() >= 2)
        {
            handledOnPress = true;
            if (midiPressWasSelected && selected)
            {
                state.selectClip (hitTrackID, hitClipID);
                state.openPianoRoll (hitTrackID, hitClipID);
            }
            return;
        }
        midiPressWasSelected = selected;
        handledOnPress = ! selected && ! e.mods.isCtrlDown();
        if (! handledOnPress)
            return;
        if (e.mods.isShiftDown())
            state.toggleClipSelection (hitTrackID, hitClipID);
        else
            state.selectClip (hitTrackID, hitClipID);
    }

    /** Mouse-up without a drag on a clip that was already selected: it becomes the
        only selection (Shift or Ctrl removes it), so a press on a selection can still drag it all. */
    void midiPressUp (const juce::ModifierKeys& mods, bool isClick) { pressUp (mods, isClick); }

    /** Instrument tracks from the pressed clip's track to destination (0 when it is not one). */
    int midiTrackDelta (const std::optional<juce::String>& destination) const
    {
        auto& state = owner.projectState;
        if (! destination.has_value())
            return 0;
        std::vector<juce::String> instrumentLanes;
        for (const auto& id : state.visibleTrackIDs())
            if (const auto* t = state.track (id); t != nullptr && t->kind == "instrument")
                instrumentLanes.push_back (id);
        auto from = std::find (instrumentLanes.begin(), instrumentLanes.end(), hitTrackID);
        auto to = std::find (instrumentLanes.begin(), instrumentLanes.end(), *destination);
        if (from == instrumentLanes.end() || to == instrumentLanes.end())
            return 0;
        return (int) (to - from);
    }

    /** Dragging a MIDI clip: its upper half moves the selection on the beat grid (Alt
        copies; up or down to other instrument tracks), its lower half or Ctrl-drag
        selects a time range as on an audio clip (false from there: mouseDrag goes on),
        an edge trims. False when no MIDI clip is pressed. */
    bool midiDrag (const juce::MouseEvent& e, juce::Point<double> current)
    {
        auto& state = owner.projectState;
        const double pps = owner.pixelsPerSecond();
        const int distance = e.getDistanceFromDragStart();
        auto* c = state.midiClip (hitTrackID, hitClipID);
        switch (mode)
        {
            case Mode::midiPending:
                if (c == nullptr)
                    return true;
                if (e.mods.isCtrlDown() || pressedInLowerHalf)
                {
                    // With a key held a click adds to the selection, so it may shake a little.
                    if (distance < (e.mods.isCtrlDown() || e.mods.isShiftDown() ? rangeClickDistance : 1))
                        return true;
                    state.beginTimeSelection (pressContent.x / pps, pressContent.y);
                    mode = Mode::timeRange;
                    rangePress = RangePress::clip;
                    return false;
                }
                if (distance < 3)
                    return true;
                if (! state.isClipSelected (hitTrackID, hitClipID))
                {
                    if (e.mods.isShiftDown())
                        state.toggleClipSelection (hitTrackID, hitClipID);
                    else
                        state.selectClip (hitTrackID, hitClipID);
                }
                midiDragStartTick = c->startTick;
                state.beginMIDIClipDrag (e.mods.isAltDown());
                mode = Mode::midiMove;
                break;
            case Mode::midiPendingTrimLeft:
            case Mode::midiPendingTrimRight:
                if (distance < 1)
                    return true;
                c = state.midiClip (hitTrackID, trimClipID);
                if (c == nullptr)
                    return true;
                hitClipID = trimClipID;
                state.selectClip (hitTrackID, hitClipID);
                state.beginClipEdit();
                midiDragStartTick = mode == Mode::midiPendingTrimLeft ? c->startTick : c->startTick + c->lengthTicks;
                mode = mode == Mode::midiPendingTrimLeft ? Mode::midiTrimLeft : Mode::midiTrimRight;
                break;
            case Mode::midiMove:
            case Mode::midiTrimLeft:
            case Mode::midiTrimRight:
                break;
            default:
                return false;
        }

        const double dx = (current.x - pressContent.x) / pps;
        const double edgeSeconds = state.secondsOfTick (midiDragStartTick);
        if (mode == Mode::midiMove)
        {
            // Shift keeps the time, as for audio clips.
            state.updateMIDIClipDrag (e.mods.isShiftDown() ? 0 : state.snappedTick (edgeSeconds + dx) - midiDragStartTick);
            const auto pointerTrack = state.trackIDAtY (current.y);
            dragTrackDelta = midiTrackDelta (pointerTrack);
            // Off its own track the clip follows the pointer, also over an
            // audio track (where it cannot land, as for audio clips).
            midiDragOffset = ! pointerTrack.has_value() || *pointerTrack == hitTrackID ? 0.0f : (float) (current.y - pressContent.y);
            repaint();
        }
        else if (mode == Mode::midiTrimLeft)
            state.trimMIDIClipStart (hitTrackID, hitClipID, state.snappedTick (edgeSeconds + dx));
        else
            state.trimMIDIClipEnd (hitTrackID, hitClipID, state.snappedTick (edgeSeconds + dx));
        return true;
    }

    /** A MIDI clip drawn as its notes, the pitch range filling its height up to a
        note thickness that still reads as a note (MIDIClipPreview). */
    static void paintMIDIClip (juce::Graphics& g, const MIDIClipDocument& c, const MIDIBox& place,
                               juce::Colour trackColour, const TempoMap& map, bool selected)
    {
        constexpr float maximumNoteHeight = 10.0f;
        const auto box = place.box;
        g.saveState();
        juce::Path shape;
        shape.addRoundedRectangle (box, 3.0f);
        g.reduceClipRegion (shape);
        g.setColour (trackColour.withAlpha (c.isMuted ? 0.15f : (selected ? 0.75f : 0.45f)));
        g.fillRect (box);

        const auto visibleEnd = c.contentOffsetTicks + c.lengthTicks;
        int low = 128, high = -1;
        for (const auto& n : c.notes)
            if (n.startTick >= c.contentOffsetTicks && n.startTick < visibleEnd)
            {
                low = std::min (low, n.pitch);
                high = std::max (high, n.pitch);
            }
        if (high >= low && c.lengthTicks > 0)
        {
            const float rows = (float) std::max (1, high - low + 1);
            const float available = box.getHeight() - 6.0f;
            const float rowHeight = std::max (1.0f, std::min (maximumNoteHeight, available / rows));
            // A narrow pitch range sits in the middle of the clip.
            const float top = box.getY() + 3.0f + std::max (0.0f, (available - rows * rowHeight) / 2.0f);
            // Notes lie where they sound: closer together where it is faster.
            const double clipStart = map.seconds (c.startTick);
            const double scale = (place.right - place.left) / std::max (1.0e-9, map.seconds (c.startTick + c.lengthTicks) - clipStart);
            const auto xOf = [&] (juce::int64 contentTick)
            { return place.left + (map.seconds (c.startTick + contentTick - c.contentOffsetTicks) - clipStart) * scale; };
            const auto clip = g.getClipBounds().toFloat();
            juce::RectangleList<float> bars;
            for (const auto& n : c.notes)
            {
                if (n.isMuted || n.startTick < c.contentOffsetTicks || n.startTick >= visibleEnd)
                    continue;
                const double left = xOf (n.startTick), right = std::max (left + 1.0, xOf (n.startTick + n.lengthTicks));
                if (left > clip.getRight() || right < clip.getX())
                    continue;
                const float x = drawable (left), w = drawable (right) - x;
                const float y = top + (float) (high - n.pitch) * rowHeight;
                bars.addWithoutMerging ({ x, y, std::min (w, box.getRight() - x), std::max (1.0f, rowHeight - 0.5f) });
            }
            g.setColour (white (0.85));
            g.fillRectList (bars);
        }
        g.restoreState();
        g.setColour (selected ? juce::Colours::white : trackColour);
        g.drawRoundedRectangle (box.reduced (selected ? 0.75f : 0.5f), 3.0f, selected ? 1.5f : 1.0f);
    }

    /** The width of a badge's box with this text. */
    static float badgeWidth (const juce::String& text)
    {
        return std::max (12.0f, std::ceil (juce::GlyphArrangement::getStringWidth (font (9.0f, true), text)) + 6.0f);
    }

    static float paintBadge (juce::Graphics& g, const juce::String& text, float x, float y)
    {
        const auto box = juce::Rectangle<float> (x, y, badgeWidth (text), 11.0f);
        g.setColour (juce::Colour::greyLevel (0.12f));
        g.fillRoundedRectangle (box, 2.5f);
        g.setColour (white (0.45));
        g.drawRoundedRectangle (box.reduced (0.25f), 2.5f, 0.5f);
        centredText (g, text, box, juce::Colours::white, font (9.0f, true));
        return box.getRight();
    }

    /** At a clip's top left: its place in the track's layer order (1 = bottom),
        then in boxes of their own a change of its pitch and the take it was
        copied from, those that lie inside the clip (ClipLayerBadge,
        ClipTextBadge). A metronome shows that a copy stretched to the tempo is
        played. */
    static void paintBadges (juce::Graphics& g, juce::Rectangle<float> clipBox, float offsetY, const std::map<juce::String, int>& numbers,
                             const juce::String& clipID, const ClipDocument* clip = nullptr)
    {
        constexpr float margin = 4.0f, spacing = 3.0f;
        float x = clipBox.getX() + margin;
        const float y = clipBox.getY() + offsetY;
        if (const auto it = numbers.find (clipID); it != numbers.end())
        {
            const juce::String number (it->second);
            if (clipBox.getWidth() >= 20.0f)
                paintBadge (g, number, x, y);
            x += badgeWidth (number) + spacing;
        }
        if (clip == nullptr)
            return;
        juce::StringArray texts;
        if (clip->araEdit())
            texts.add ("ARA");
        if (const auto pitch = clip->pitch())
            texts.add (pitch->label());
        if (clip->sourceTakeNumber)
            texts.add ("TAKE " + juce::String (*clip->sourceTakeNumber).paddedLeft ('0', 2));
        bool hasText = false;
        for (const auto& text : texts)
            if (x + badgeWidth (text) + margin <= clipBox.getRight())
            {
                paintBadge (g, text, x, y);
                x += badgeWidth (text) + spacing;
                hasText = true;
            }
        if (clip->isStretched() && clipBox.getWidth() >= 70.0f && (! hasText || x + 13.0f + margin <= clipBox.getRight()))
        {
            const juce::Rectangle<float> box (x, y, 13.0f, 11.0f);
            g.setColour (juce::Colour::greyLevel (0.12f));
            g.fillRoundedRectangle (box, 2.5f);
            g.setColour (white (0.45));
            g.drawRoundedRectangle (box, 2.5f, 0.5f);
            metronomeSymbol (g, box, juce::Colours::white, 8.0f);
        }
    }

    void paintMIDIClips (juce::Graphics& g, const TrackDocument& track, juce::Rectangle<float> lane)
    {
        const auto numbers = ClipLayering::layerNumbers (ClipLayering::spans (track.midiClips));
        auto& state = owner.projectState;
        const float width = (float) getWidth();
        const auto trackColour = colour (track.color);
        for (const auto& c : track.midiClips)
        {
            const bool selected = state.isClipSelected (track.id, c.id);
            // While dragged to another track the clips are drawn above every lane.
            if (selected && midiDragOffset != 0.0f)
                continue;
            const auto place = midiBox (c, lane.getY(), lane.getHeight());
            if (place.left > width || place.right < 0.0)
                continue;
            paintMIDIClip (g, c, place, trackColour, state.tempoMap(), selected);
            paintBadges (g, place.box, 3.0f, numbers, c.id);
        }
    }

    /** The MIDI clips being dragged to another track: dashed outline, at their own
        track's place plus the drag's vertical offset (MIDIClipDragImage). */
    void paintMIDIDragImages (juce::Graphics& g)
    {
        if (mode != Mode::midiMove || midiDragOffset == 0.0f)
            return;
        auto& state = owner.projectState;
        for (const auto& row : owner.rows)
        {
            auto* track = row.row.isFolder ? nullptr : state.track (row.row.id);
            if (track == nullptr)
                continue;
            const auto trackColour = colour (track->color);
            for (const auto& c : track->midiClips)
            {
                if (! state.isClipSelected (track->id, c.id))
                    continue;
                const auto place = midiBox (c, (float) rowLocalTop (row) + midiDragOffset, (float) row.height);
                if (place.left > getWidth() || place.right < 0.0)
                    continue;
                const auto box = place.box;
                g.beginTransparencyLayer (c.isMuted ? 0.35f : 0.85f);
                paintMIDIClip (g, c, place, trackColour, state.tempoMap(), true);
                g.endTransparencyLayer();
                juce::Path outline, dashed;
                outline.addRoundedRectangle (box.reduced (1.0f), 3.0f);
                const float dashes[] = { 6.0f, 3.0f };
                juce::PathStrokeType (2.0f).createDashedStroke (dashed, outline, dashes, 2);
                g.setColour (trackColour.withAlpha (0.95f));
                g.fillPath (dashed);
            }
        }
    }

    // Painting ---------------------------------------------------------------------

    void paintPlaceholder (juce::Graphics& g, const TrackDocument& track, juce::Rectangle<float> lane, double timelineRight)
    {
        // Centred in the timeline, as on the Mac.
        const float centre = (float) (timelineRight - owner.timelineWidth() / 2.0);
        const auto r = juce::Rectangle<float> (centre - 300.0f, lane.getY(), 600.0f, lane.getHeight());
        if (track.isRecordArmed && Takes::holdsAudioClips (track))
        {
            const auto text = tr ("Ready to Record: Press Start / Spacebar");
            const auto f = font (11.0f);
            const float w = juce::GlyphArrangement::getStringWidth (f, text);
            const float x0 = centre - (w + 14.0f) / 2.0f;
            g.setColour (red);
            g.fillEllipse (x0, lane.getCentreY() - 4.0f, 8.0f, 8.0f);
            g.setColour (red.withAlpha (0.8f));
            g.setFont (f);
            g.drawText (text, juce::Rectangle<float> (x0 + 14.0f, lane.getY(), w + 4.0f, lane.getHeight()), juce::Justification::centredLeft, false);
        }
        else
            centredText (g, tr ("No Audio Recorded - Click [R] to Arm for Recording"), r, white (0.25), font (11.0f));
    }

    /** A lower clip heard through the fades of the clip being drawn. */
    struct CrossfadeLayer
    {
        juce::File file;
        std::shared_ptr<const WaveformPeaks> peaks;
        double rate = 48000.0;
        /** Seconds in the file at the clip's start. */
        double sourceStart = 0.0;
        /** The clip's own gain (linear). */
        double level = 1.0;
        ClipLayering::Envelope envelope;
    };

    /** What a waveform shows besides its samples. */
    struct WaveformParts
    {
        /** Playback gain: the waveform is drawn at the level it will be heard. */
        std::optional<ClipLayering::Envelope> envelope;
        /** Left blank, in seconds from the clip's start. */
        std::vector<std::pair<double, double>> hidden;
        /** Clips below, added where they are heard with it. */
        std::vector<CrossfadeLayer> crossfades;
        /** The parts to draw while silence is being stripped. */
        const SilenceCuts* cuts = nullptr;
    };

    /** The clips heard together with the clip while it fades: those under it. */
    std::vector<CrossfadeLayer> crossfadesUnder (const ClipDocument& c, const std::vector<ClipDocument>& clips, const std::vector<ClipLayerSpan>& spans)
    {
        std::vector<CrossfadeLayer> layers;
        if (c.isMuted || (! (c.fadeInDuration > 0.0) && ! (c.fadeOutDuration > 0.0)))
            return layers;
        const auto upper = std::find_if (spans.begin(), spans.end(), [&] (const ClipLayerSpan& s) { return s.id == c.id; });
        if (upper == spans.end())
            return layers;
        for (auto span = spans.begin(); span != upper; ++span)
        {
            if (span->isMuted || span->start >= upper->end || span->end <= upper->start)
                continue;
            const auto lower = std::find_if (clips.begin(), clips.end(), [&] (const ClipDocument& x) { return x.id == span->id; });
            if (lower == clips.end())
                continue;
            const auto file = clipFile (*lower);
            auto peaks = peaksFor (file);
            auto envelope = ClipLayering::Envelope::make (spans, span->id);
            if (peaks == nullptr || ! envelope.has_value())
                continue;
            const double rate = peaks->sampleRate > 0.0 ? peaks->sampleRate : 48000.0;
            layers.push_back ({ file, std::move (peaks), rate, lower->sourceStartTime, ClipEdit::linearGain (lower->gainDB), std::move (*envelope) });
        }
        return layers;
    }

    /** Reads a lower clip's waveform by timeline position, at the same level of
        detail as paintWaveform. */
    struct CrossfadeReader
    {
        const CrossfadeLayer& layer;
        double samplesPerColumn;
        const WaveformPeaks::Level& level;
        const std::vector<juce::int16>& data;
        std::shared_ptr<const WaveformSampleWindow> window;
        const std::vector<float>* samples = nullptr;

        /** from ... to: the visible part (timeline seconds). */
        CrossfadeReader (const CrossfadeLayer& l, int channel, double secondsPerColumn, double from, double to)
            : layer (l), samplesPerColumn (l.rate * secondsPerColumn),
              level (l.peaks->fine.count() > 0 && samplesPerColumn < WaveformPeaks::samplesPerPeak ? l.peaks->fine : l.peaks->coarse),
              data (level.data (channel))
        {
            from = std::max (from, l.envelope.span().start);
            to = std::min (to, l.envelope.span().end);
            if (! (from < to) || &level != &l.peaks->fine || samplesPerColumn >= WaveformPeaks::fineSamplesPerPeak)
                return;
            const auto start = std::max<juce::int64> (0, (juce::int64) position (from) - 1);
            window = WaveformCache::instance().samples (l.file, start, (juce::int64) std::ceil (position (to)));
            if (window != nullptr && ! window->combined.empty())
                samples = &window->samples (channel);
        }

        /** The frame of the file heard at time. */
        double position (double time) const { return (time - layer.envelope.span().start + layer.sourceStart) * layer.rate; }

        bool hasSamples (double from, double to) const
        {
            // The clip's edges may cut a column: the rest of it is silent.
            const auto first = (juce::int64) position (std::max (from, layer.envelope.span().start));
            const auto last = (juce::int64) position (std::min (to, layer.envelope.span().end));
            return samples != nullptr && first >= window->startFrame && last <= window->endFrame();
        }

        double sample (double time) const
        {
            const double place = position (time) - (double) window->startFrame;
            const auto index = (juce::int64) std::floor (place);
            if (index < 0 || index >= (juce::int64) samples->size())
                return 0.0;
            const double value = (*samples)[(size_t) index];
            const double next = index + 1 < (juce::int64) samples->size() ? (double) (*samples)[(size_t) index + 1] : value;
            return value + (next - value) * (place - (double) index);
        }

        /** Lowest and highest value of the column starting at time. */
        std::optional<std::pair<double, double>> extremes (double time) const
        {
            const double start = std::max (0.0, position (time));
            const int count = (int) data.size() / 2;
            const double size = level.samplesPerPeak;
            if (start / size >= count)
                return std::nullopt;
            const int first = (int) (start / size);
            const int last = std::min (count, std::max (first + 1, (int) std::ceil ((start + samplesPerColumn) / size)));
            int low = 32767, high = -32767;
            for (int i = first; i < last; ++i)
            {
                low = std::min (low, (int) data[(size_t) i * 2]);
                high = std::max (high, (int) data[(size_t) i * 2 + 1]);
            }
            return std::make_pair (low / 32767.0, high / 32767.0);
        }
    };

    /** The waveform of a clip in its box (both channels on a stereo track); clipX: where the clip starts. */
    void paintClipWaveform (juce::Graphics& g, const ClipDocument& c, double clipX, juce::Rectangle<float> box, bool stereo,
                            const WaveformParts& parts, juce::Colour trackColour)
    {
        const auto file = clipFile (c);
        auto peaks = peaksFor (file);
        if (peaks == nullptr)
            return;
        if (stereo)
        {
            const float half = (box.getHeight() - 1.0f) / 2.0f;
            paintWaveform (g, file, *peaks, 0, box.withHeight (half), c, parts, trackColour, clipX);
            paintWaveform (g, file, *peaks, 1, box.withTrimmedTop (half + 1.0f), c, parts, trackColour, clipX);
        }
        else
            paintWaveform (g, file, *peaks, -1, box, c, parts, trackColour, clipX);
    }

    /** A clip while Strip Silence is open: the boxes that will be left with their
        waveform and fades, and the threshold (SilencePreviewClipView). */
    void paintSilenceCuts (juce::Graphics& g, const ClipDocument& c, const ClipGeometry& geo, const SilenceCuts& cuts, bool stereo, juce::Colour trackColour)
    {
        const double pps = owner.pixelsPerSecond();
        const auto box = geo.box;
        g.saveState();
        if (c.isMuted)
            g.beginTransparencyLayer (0.35f);
        g.reduceClipRegion (box.toNearestInt());

        std::vector<const SilenceCuts::Piece*> shown;
        for (const auto& piece : cuts.pieces)
            if (geo.left + piece.end * pps >= 0.0 && geo.left + piece.start * pps <= getWidth())
                shown.push_back (&piece);
        auto boxOf = [&] (const SilenceCuts::Piece& piece)
        {
            const double left = geo.left + piece.start * pps;
            return visibleBox (left, std::max (left + 1.0, geo.left + piece.end * pps), box.getY(), box.getHeight());
        };
        g.setColour (trackColour.withAlpha (0.16f));
        for (const auto* piece : shown)
            g.fillRoundedRectangle (boxOf (*piece), 3.0f);

        WaveformParts parts;
        parts.cuts = &cuts;
        paintClipWaveform (g, c, geo.left, box, stereo, parts, trackColour);

        // The threshold, above and below the centre of each channel.
        auto thresholdLines = [&] (juce::Rectangle<float> r)
        {
            const double level = std::pow (10.0, cuts.thresholdDB / 20.0) * r.getHeight() / 2.0 * 0.92
                                 * owner.projectState.document().waveformVerticalScale;
            if (level >= r.getHeight() / 2.0)
                return;
            g.setColour (yellow.withAlpha (0.7f));
            for (const double y : { r.getCentreY() - level, r.getCentreY() + level })
                g.fillRect (box.getX(), (float) y - 0.5f, box.getWidth(), 1.0f);
        };
        if (stereo)
        {
            const float half = (box.getHeight() - 1.0f) / 2.0f;
            thresholdLines (box.withHeight (half));
            thresholdLines (box.withTrimmedTop (half + 1.0f));
        }
        else
            thresholdLines (box);

        for (const auto* piece : shown)
        {
            g.setColour (juce::Colours::white);
            g.drawRoundedRectangle (boxOf (*piece).reduced (0.75f), 3.0f, 1.5f);
            paintFadeLine (g, box, geo.left + piece->start * pps, piece->fadeIn * pps, piece->fadeInCurve);
            paintFadeLine (g, box, geo.left + piece->end * pps, -piece->fadeOut * pps, piece->fadeOutCurve);
        }
        if (c.isMuted)
            g.endTransparencyLayer();
        g.restoreState();
    }

    void paintClips (juce::Graphics& g, const TrackDocument& track, juce::Rectangle<float> lane, const juce::File& folder)
    {
        juce::ignoreUnused (folder);
        auto& state = owner.projectState;
        const double pps = owner.pixelsPerSecond();
        const double scroll = owner.scrollX();
        const float width = (float) getWidth();
        const auto trackColour = colour (track.color);
        const bool stereo = track.channelMode != "Mono";
        const auto clips = laneClips (track);
        const auto spans = ClipLayering::spans (clips);
        const auto numbers = ClipLayering::layerNumbers (spans);
        const auto& preview = state.clipDragPreview();
        // While a clip is moved over this lane, or the start or end of one in it
        // is dragged, its clips show their plain waveforms, and nothing where they
        // lie under another one, to line up the zero crossings. The fades show
        // again once it is dropped.
        const auto& moving = preview.has_value() ? preview->clipIDs : state.trimmedClipIDs();
        const bool isMoving = std::any_of (spans.begin(), spans.end(), [&] (const ClipLayerSpan& s) { return moving.count (s.id) > 0; });

        for (const auto& c : track.clips)
        {
            // While dragged the clips are drawn by the preview instead.
            if (preview.has_value() && preview->clipIDs.count (c.id) > 0)
                continue;
            const auto geo = geometry (c, lane.getY(), lane.getHeight(), spans);
            const auto box = geo.box;
            if (geo.left > width || geo.right < 0.0)
                continue;
            const auto file = clipFile (c);
            const bool selected = state.isClipSelected (track.id, c.id);

            if (! fileExists (file))
            {
                g.setColour (red.withAlpha (0.12f));
                g.fillRect (box);
                g.setColour (red.withAlpha (0.85f));
                g.drawRect (box, selected ? 2.0f : 1.0f);
                const auto text = box.withWidth ((float) std::min (4000.0, geo.right - geo.left)).withCentre ({ drawable (geo.centre()), box.getCentreY() }).reduced (8.0f, 0.0f);
                icon (g, Icons::warning, text.withHeight (box.getHeight() / 2.0f - 2.0f).withY (box.getCentreY() - 30.0f), red.withAlpha (0.9f), 14.0f);
                centredText (g, tr ("The recording file cannot be found."), text.withHeight (16.0f).withCentre (text.getCentre()),
                             white (0.9), font (11.0f, true));
                centredText (g, file.getFileName(), text.withHeight (14.0f).withCentre (text.getCentre().translated (0.0f, 16.0f)),
                             white (0.7), monoFont (10.0f));
                paintBadges (g, box, 8.0f, numbers, c.id, &c);
                continue;
            }

            if (const auto* silence = state.silencePreview())
                if (const auto* cuts = silence->cutsOf (c.id))
                {
                    paintSilenceCuts (g, c, geo, *cuts, stereo, trackColour);
                    continue;
                }

            g.saveState();
            if (c.isMuted)
                g.beginTransparencyLayer (0.35f);
            g.reduceClipRegion (box.toNearestInt());

            g.setColour (trackColour.withAlpha (0.08f));
            g.fillRoundedRectangle (box, 3.0f);

            // Where clips overlap, the top one draws what is heard, crossfades
            // included; the ones below draw nothing.
            WaveformParts parts;
            parts.hidden = ClipLayering::coveredRanges (spans, c.id);
            if (! isMoving)
            {
                parts.envelope = ClipLayering::Envelope::make (spans, c.id);
                parts.crossfades = crossfadesUnder (c, clips, spans);
            }
            paintClipWaveform (g, c, geo.left, box, stereo, parts, trackColour);
            if (! isMoving)
                paintFadeLines (g, box, geo);

            // Parts fully hidden under upper clips.
            for (const auto& s : ClipLayering::segments (spans, c.id))
                if (s.kind == ClipLayering::SegmentKind::hidden)
                {
                    const float x0 = drawable (s.start * pps - scroll), x1 = drawable (s.end * pps - scroll);
                    if (x1 > x0)
                    {
                        g.setColour (black (0.55));
                        g.fillRect (x0, box.getY(), x1 - x0, box.getHeight());
                    }
                }

            g.setColour (selected ? juce::Colours::white : trackColour.withAlpha (0.9f));
            g.drawRoundedRectangle (box.reduced (selected ? 1.0f : 0.5f), 3.0f, selected ? 2.0f : 1.0f);
            // Under the handles, so all of them stay visible.
            paintBadges (g, box, 8.0f, numbers, c.id, &c);
            paintHandles (g, geo, Takes::isTake (track), ! isMoving);
            if (c.isMuted)
                g.endTransparencyLayer();
            g.restoreState();
        }

        paintLiveTake (g, track, lane, boxHeightFor (lane.getHeight()), trackColour, stereo);
    }

    /** Gain capsule, fade dots and curve diamonds (WaveformLaneView's clip overlays). */
    void paintHandles (juce::Graphics& g, const ClipGeometry& geo, bool isTake, bool withFades)
    {
        const auto box = geo.box;
        auto shadowed = [&g] (const juce::Path& p)
        {
            g.setColour (black (0.35));
            g.fillPath (p, juce::AffineTransform::translation (0.0f, 1.0f));
            g.setColour (white (0.95));
            g.fillPath (p);
        };
        // Gain: a capsule at the top centre.
        g.setColour (white (0.95));
        g.fillRoundedRectangle (juce::Rectangle<float> (8.5f, 5.0f).withCentre ({ drawable (geo.centre()), box.getY() + 6.5f }), 2.5f);
        if (! withFades)
            return;
        auto isOnScreen = [this] (double x) { return x > -20.0 && x < getWidth() + 20.0; };
        // Fade dots, centred on the top edge (half shown).
        for (int side = 0; side < 2; ++side)
        {
            const bool in = side == 0;
            if (in ? geo.fadeInLocked : geo.fadeOutLocked)
                continue;
            const double place = in ? geo.fadeInEnd() : geo.fadeOutStart();
            if (! isOnScreen (place))
                continue;
            const float x = (float) place;
            juce::Path dot;
            dot.addEllipse (juce::Rectangle<float> (10.0f, 10.0f).withCentre ({ x, box.getY() }));
            shadowed (dot);
        }
        // Curve diamonds on each fade line, halfway or where the fade shows.
        for (int side = 0; side < 2; ++side)
        {
            const bool in = side == 0;
            const double fadeWidth = in ? geo.fadeInWidth : geo.fadeOutWidth;
            const double place = in ? geo.curveInX() : geo.curveOutX();
            if ((in ? geo.fadeInLocked : geo.fadeOutLocked) || fadeWidth < 16.0 || ! isOnScreen (place))
                continue;
            const auto& curve = in ? geo.fadeInCurve : geo.fadeOutCurve;
            const float x = (float) place;
            const float y = box.getY() + curveHandleY (curve, in ? geo.fadeInHandle : geo.fadeOutHandle, box.getHeight(), isTake);
            juce::Path diamond;
            diamond.addRectangle (-4.0f, -4.0f, 8.0f, 8.0f);
            diamond.applyTransform (juce::AffineTransform::rotation (juce::MathConstants<float>::pi / 4.0f).translated (x, y));
            shadowed (diamond);
        }
    }

    /** x moved to the nearest edge of a physical pixel. The bars of a waveform share their edges: between two
        pixels (display scale 125 % or 150 %, scrolled by a fraction) each seam would show as a faint stripe. */
    struct PixelColumns
    {
        float scale, origin;
        float operator() (float x) const { return std::round ((x + origin) * scale) / scale - origin; }
    };

    PixelColumns pixelColumns (juce::Graphics& g) const
    {
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const float origin = imageOriginX.has_value() ? *imageOriginX
                                                      : getTopLevelComponent()->getLocalPoint (this, juce::Point<float>()).x;
        return { scale > 0.0f ? scale : 1.0f, origin };
    }

    /** One rectangle per pixel column, from its lowest to its highest sample, at the level it is heard.
        clipX: where the clip starts (zoomed in, far off the screen). */
    void paintWaveform (juce::Graphics& g, const juce::File& file, const WaveformPeaks& peaks, int channel, juce::Rectangle<float> r,
                        const ClipDocument& clip, const WaveformParts& parts, juce::Colour c, double clipX)
    {
        const double pps = owner.pixelsPerSecond();
        const double rate = peaks.sampleRate > 0 ? peaks.sampleRate : 48000.0;
        const double samplesPerColumn = rate / pps;
        const bool useFine = peaks.fine.count() > 0 && samplesPerColumn < WaveformPeaks::samplesPerPeak;
        const auto& level = useFine ? peaks.fine : peaks.coarse;
        const auto& data = level.data (channel);
        const int count = (int) data.size() / 2;
        const double samplesPerPeak = level.samplesPerPeak;
        const double laneScale = owner.projectState.document().waveformVerticalScale;
        const double verticalScale = laneScale * ClipEdit::linearGain (clip.gainDB);

        const float centreY = r.getCentreY();
        const double unit = r.getHeight() / 2.0 * 0.92;
        if (parts.cuts == nullptr)
        {
            g.setColour (white (0.12));
            g.fillRect (r.getX(), centreY - 0.5f, r.getWidth(), 1.0f);
        }

        // Columns are counted from the clip's start; those on screen.
        const auto firstColumn = (juce::int64) std::floor (std::max (0.0, -clipX));
        const auto lastColumn = (juce::int64) std::ceil (std::min (clip.duration * pps, (double) getWidth() - clipX));
        if (firstColumn >= lastColumn)
            return;
        const bool shaped = parts.envelope.has_value() && parts.envelope->hasShape();

        juce::RectangleList<float> bars;
        const auto snapped = pixelColumns (g);
        const double startSample = clip.sourceStartTime * rate;

        // Zoomed in past the fine level, the raw samples of the visible part
        // (read in the background; the fine level until then).
        std::shared_ptr<const WaveformSampleWindow> window;
        const std::vector<float>* samples = nullptr;
        juce::int64 samplesStart = 0;
        if (useFine && samplesPerColumn < WaveformPeaks::fineSamplesPerPeak)
        {
            const auto neededStart = (juce::int64) (startSample + (double) firstColumn * samplesPerColumn);
            const auto neededEnd = (juce::int64) std::ceil (startSample + (double) lastColumn * samplesPerColumn);
            window = WaveformCache::instance().samples (file, std::max<juce::int64> (0, neededStart - 1), neededEnd);
            if (window != nullptr)
            {
                samples = &window->samples (channel);
                samplesStart = window->startFrame;
            }
        }

        std::vector<CrossfadeReader> readers;
        for (const auto& layer : parts.crossfades)
        {
            const double from = clip.startTime + (double) firstColumn / pps, to = clip.startTime + (double) lastColumn / pps;
            if (std::max (from, layer.envelope.span().start) < std::min (to, layer.envelope.span().end))
                readers.emplace_back (layer, channel, 1.0 / pps, from, to);
        }
        std::vector<std::pair<const CrossfadeReader*, double>> heard;

        // Only what is painted again (the playhead moves a few pixels at a time).
        const auto painted = g.getClipBounds();
        const auto paintFirst = std::max (firstColumn, (juce::int64) std::floor (painted.getX() - clipX) - 2);
        const auto paintLast = std::min (lastColumn, (juce::int64) std::ceil (painted.getRight() - clipX) + 2);
        for (auto column = paintFirst; column < paintLast; ++column)
        {
            const double middleTime = ((double) column + 0.5) / pps;
            if (std::any_of (parts.hidden.begin(), parts.hidden.end(), [&] (const auto& range) { return middleTime >= range.first && middleTime <= range.second; }))
                continue;
            double gain = 1.0;
            if (parts.cuts != nullptr)
            {
                const auto cutGain = parts.cuts->gain (middleTime);
                if (! cutGain.has_value())
                    continue;
                gain = *cutGain;
            }
            const double columnStart = startSample + (double) column * samplesPerColumn;
            float lowValue = 1.0f, highValue = -1.0f;
            // Frames of this column in the sample window; the previous sample
            // is included so neighbouring columns join.
            const auto sampleFirst = (juce::int64) columnStart - 1 - samplesStart;
            const auto sampleLast = (juce::int64) std::ceil (columnStart + samplesPerColumn) - samplesStart;
            const bool hasSamples = samples != nullptr && ! samples->empty() && sampleFirst >= 0 && sampleLast <= (juce::int64) samples->size();
            if (hasSamples)
            {
                lowValue = std::numeric_limits<float>::infinity();
                highValue = -std::numeric_limits<float>::infinity();
                for (auto i = sampleFirst; i < std::max (sampleFirst + 1, sampleLast); ++i)
                {
                    lowValue = std::min (lowValue, (*samples)[(size_t) i]);
                    highValue = std::max (highValue, (*samples)[(size_t) i]);
                }
            }
            else
            {
                const int first = (int) (columnStart / samplesPerPeak);
                if (first >= count)
                    break;
                const int last = std::min (count, std::max (first + 1, (int) std::ceil ((columnStart + samplesPerColumn) / samplesPerPeak)));
                int low = 32767, high = -32767;
                for (int i = first; i < last; ++i)
                {
                    low = std::min (low, (int) data[(size_t) i * 2]);
                    high = std::max (high, (int) data[(size_t) i * 2 + 1]);
                }
                lowValue = (float) (low / 32767.0);
                highValue = (float) (high / 32767.0);
            }
            if (shaped)
                gain = parts.envelope->gain (parts.envelope->span().start + middleTime);
            const double ownLevel = verticalScale * gain;
            double lowest = lowValue * ownLevel, highest = highValue * ownLevel;

            // In a crossfade, the sum of what is heard.
            heard.clear();
            const double columnTime = clip.startTime + (double) column / pps;
            for (const auto& reader : readers)
                if (const double lower = reader.layer.envelope.gain (clip.startTime + middleTime) * reader.layer.level * laneScale; lower > 0.0)
                    heard.push_back ({ &reader, lower });
            if (! heard.empty())
            {
                if (hasSamples && std::all_of (heard.begin(), heard.end(), [&] (const auto& h)
                                               { return h.first->hasSamples (columnTime - 1.0 / rate, columnTime + 1.0 / pps); }))
                {
                    lowest = std::numeric_limits<double>::infinity();
                    highest = -lowest;
                    for (auto i = sampleFirst; i < std::max (sampleFirst + 1, sampleLast); ++i)
                    {
                        const double time = clip.startTime + ((double) (i + samplesStart) - startSample) / rate;
                        double value = (*samples)[(size_t) i] * ownLevel;
                        for (const auto& [reader, lower] : heard)
                            value += reader->sample (time) * lower;
                        lowest = std::min (lowest, value);
                        highest = std::max (highest, value);
                    }
                }
                else
                {
                    // Only extremes are known: the middles add up, the widths as unrelated sounds do.
                    double middle = (lowest + highest) / 2.0;
                    double square = std::pow ((highest - lowest) / 2.0, 2.0);
                    for (const auto& [reader, lower] : heard)
                        if (const auto peak = reader->extremes (columnTime))
                        {
                            middle += (peak->first + peak->second) / 2.0 * lower;
                            square += std::pow ((peak->second - peak->first) / 2.0 * lower, 2.0);
                        }
                    lowest = middle - std::sqrt (square);
                    highest = middle + std::sqrt (square);
                }
            }

            float top = centreY - (float) (highest * unit);
            float bottom = centreY - (float) (lowest * unit);
            if (bottom - top < 1.0f)
            {
                const float middle = (top + bottom) / 2.0f;
                top = middle - 0.5f;
                bottom = middle + 0.5f;
            }
            top = juce::jlimit (r.getY(), r.getBottom(), top);
            bottom = juce::jlimit (r.getY(), r.getBottom(), bottom);
            if (bottom > top)
            {
                const float left = snapped ((float) (clipX + (double) column));
                bars.addWithoutMerging ({ left, top, snapped ((float) (clipX + (double) (column + 1))) - left, bottom - top });
            }
        }
        g.setGradientFill (juce::ColourGradient (c.withAlpha (0.95f), 0.0f, r.getY(), c.withAlpha (0.6f), 0.0f, r.getBottom(), false));
        g.fillRectList (bars);
    }

    /** One fade line from the silent end at edge over width pixels (to the left when negative). */
    void paintFadeLine (juce::Graphics& g, juce::Rectangle<float> box, double edge, double width, const FadeCurve& curve)
    {
        constexpr int steps = 32;
        if (std::abs (width) < 1.0e-6)
            return;
        // Only the part on screen: zoomed in, a fade is many screens wide.
        const double low = -20.0, high = getWidth() + 20.0;
        double from = (juce::jlimit (low, high, edge) - edge) / width, to = (juce::jlimit (low, high, edge + width) - edge) / width;
        if (! (to > from))
            return;
        juce::Path p;
        for (int i = 0; i <= steps; ++i)
        {
            const double ramp = from + (to - from) * i / steps;
            const juce::Point<float> pt ((float) (edge + width * ramp), box.getY() + box.getHeight() * (float) (1.0 - Fade::value (curve, ramp)));
            i == 0 ? p.startNewSubPath (pt) : p.lineTo (pt);
        }
        g.setColour (white (0.85));
        g.strokePath (p, juce::PathStrokeType (1.5f));
    }

    /** A fade lying wholly under other clips has no line: it would show through them. */
    void paintFadeLines (juce::Graphics& g, juce::Rectangle<float> box, const ClipGeometry& geo)
    {
        const double length = geo.right - geo.left;
        if (geo.fadeInWidth > 0.0 && ! geo.fadeInHidden)
            paintFadeLine (g, box, geo.left, std::min (length, geo.fadeInWidth), geo.fadeInCurve);
        if (geo.fadeOutWidth > 0.0 && ! geo.fadeOutHidden)
            paintFadeLine (g, box, geo.right, -std::min (length, geo.fadeOutWidth), geo.fadeOutCurve);
    }

    /** The range selected in a take, shown inverted. JUCE has no blend mode for
        it: the visible part of the lane is painted again into an image. */
    void paintInverted (juce::Graphics& g, const RowLayout& row, juce::Rectangle<float> range)
    {
        const auto area = range.getIntersection (getLocalBounds().toFloat()).getSmallestIntegerContainer().getIntersection (g.getClipBounds());
        if (area.isEmpty())
            return;
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        juce::Image image (juce::Image::RGB, (int) std::ceil (area.getWidth() * scale), (int) std::ceil (area.getHeight() * scale), true,
                           juce::SoftwareImageType());
        {
            juce::Graphics lane (image);
            lane.addTransform (juce::AffineTransform::translation ((float) -area.getX(), (float) -area.getY()).scaled (scale));
            const auto& state = owner.projectState;
            const juce::ScopedValueSetter<std::optional<float>> origin (imageOriginX, (float) -area.getX());
            paintRow (lane, row, state.isProjectOpen() ? state.projectFolder() : juce::File());
        }
        {
            // The Mac's "difference" with a 90 % white.
            const juce::Image::BitmapData data (image, juce::Image::BitmapData::readWrite);
            for (int y = 0; y < data.height; ++y)
                for (int x = 0; x < data.width; ++x)
                {
                    auto* pixel = data.getPixelPointer (x, y);
                    for (int i = 0; i < 3; ++i)
                        pixel[i] = (juce::uint8) std::abs (230 - (int) pixel[i]);
                }
        }
        juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (range.toNearestInt());
        g.setOpacity (1.0f);
        g.drawImageTransformed (image, juce::AffineTransform::scale (1.0f / scale).translated ((float) area.getX(), (float) area.getY()));
    }

    /** Shaded band over each track in the time selection; a take's range is shown inverted. */
    void paintTimeSelection (juce::Graphics& g)
    {
        const auto& selection = owner.projectState.timeSelection();
        if (! selection.has_value())
            return;
        const double pps = owner.pixelsPerSecond();
        const float x = drawable (selection->start * pps - owner.scrollX());
        const float w = std::max (1.0f, drawable (selection->end * pps - owner.scrollX()) - x);
        for (const auto& row : owner.rows)
        {
            if (row.row.isFolder
                || std::find (selection->trackIDs.begin(), selection->trackIDs.end(), row.row.id) == selection->trackIDs.end())
                continue;
            const auto r = juce::Rectangle<float> (x, (float) rowLocalTop (row), w, (float) row.height);
            if (const auto* t = owner.projectState.track (row.row.id); t != nullptr && Takes::isTake (*t))
            {
                paintInverted (g, row, r);
                continue;
            }
            g.setColour (white (0.14));
            g.fillRect (r);
            g.setColour (white (0.6));
            g.drawRect (r, 1.0f);
        }
    }

    void paintMarquee (juce::Graphics& g)
    {
        const auto& rect = owner.projectState.marqueeRect();
        if (! rect.has_value())
            return;
        // Its sides far off the screen lie just off it.
        const auto r = rect->translated (-owner.scrollX(), -owner.scrollY).getIntersection (getLocalBounds().toDouble().expanded (256.0)).toFloat();
        g.setColour (white (0.08));
        g.fillRect (r);
        juce::Path outline;
        outline.addRectangle (r);
        juce::Path dashed;
        const float dashes[] = { 4.0f, 3.0f };
        juce::PathStrokeType (1.0f).createDashedStroke (dashed, outline, dashes, 2);
        g.setColour (white (0.8));
        g.fillPath (dashed);
    }

    /** The clips being dragged to another track: dashed outline in the track colour,
        at their own track's place plus the drag's vertical offset. */
    void paintDragPreview (juce::Graphics& g, const juce::File& folder)
    {
        juce::ignoreUnused (folder);
        auto& state = owner.projectState;
        const auto& preview = state.clipDragPreview();
        if (! preview.has_value())
            return;
        const double pps = owner.pixelsPerSecond();
        const auto laneIDs = state.visibleTrackIDs();
        for (const auto& row : owner.rows)
        {
            if (row.row.isFolder)
                continue;
            auto* track = state.track (row.row.id);
            if (track == nullptr)
                continue;
            const auto trackColour = colour (track->color);
            // The plain waveform, to line up the zero crossings; the fades show once
            // it is dropped. Blank where it would lie under another clip.
            std::optional<std::vector<ClipLayerSpan>> landingSpans;
            for (const auto& c : track->clips)
            {
                if (preview->clipIDs.count (c.id) == 0)
                    continue;
                const double left = c.startTime * pps - owner.scrollX(), right = left + std::max (4.0, c.duration * pps);
                if (left > getWidth() || right < 0.0)
                    continue;
                const auto box = visibleBox (left, right, (float) rowLocalTop (row) + 2.0f + (float) preview->verticalOffset, boxHeightFor ((float) row.height));
                if (! landingSpans.has_value())
                {
                    const auto own = std::find (laneIDs.begin(), laneIDs.end(), track->id);
                    const auto landing = own - laneIDs.begin() + preview->trackDelta;
                    const auto* target = own != laneIDs.end() && landing >= 0 && landing < (std::ptrdiff_t) laneIDs.size()
                                             ? state.track (laneIDs[(size_t) landing]) : nullptr;
                    landingSpans = laneSpans (target != nullptr ? *target : *track);
                }
                g.setColour (trackColour.withAlpha (0.18f));
                g.fillRoundedRectangle (box, 3.0f);
                g.saveState();
                g.beginTransparencyLayer (c.isMuted ? 0.35f : 0.85f);
                g.reduceClipRegion (box.toNearestInt());
                if (fileExists (clipFile (c)))
                {
                    WaveformParts parts;
                    parts.hidden = ClipLayering::coveredRanges (*landingSpans, c.id);
                    paintClipWaveform (g, c, left, box, track->channelMode != "Mono", parts, trackColour);
                }
                g.endTransparencyLayer();
                g.restoreState();

                juce::Path outline, dashed;
                outline.addRoundedRectangle (box.reduced (1.0f), 3.0f);
                const float dashes[] = { 6.0f, 3.0f };
                juce::PathStrokeType (2.0f).createDashedStroke (dashed, outline, dashes, 2);
                g.setColour (trackColour.withAlpha (0.95f));
                g.fillPath (dashed);
            }
        }
    }

    /** The value of the handle being dragged, beside it. */
    void paintHandleTooltip (juce::Graphics& g)
    {
        if (mode != Mode::gain && mode != Mode::fadeIn && mode != Mode::fadeOut && mode != Mode::curveIn && mode != Mode::curveOut)
            return;
        auto& state = owner.projectState;
        auto* c = state.clip (hitTrackID, hitClipID);
        auto* track = state.track (hitTrackID);
        if (c == nullptr || track == nullptr)
            return;
        const RowLayout* row = nullptr;
        for (const auto& r : owner.rows)
            if (r.row.id == hitTrackID)
                row = &r;
        if (row == nullptr)
            return;
        const auto geo = geometry (*c, (float) rowLocalTop (*row), (float) row->height, laneSpans (*track));
        const auto box = geo.box;
        switch (mode)
        {
            case Mode::gain:
                paintValueTooltip (g, formatGain (c->gainDB), { drawable (geo.centre()) + 50.0f - 30.0f, box.getY() + 2.0f }, false);
                break;
            case Mode::fadeIn:
                paintValueTooltip (g, trFormat ("Fade In %@", { formatFadeTime (c->fadeInDuration) }),
                                   { drawable (geo.fadeInEnd()) + 8.0f, box.getY() + 2.0f }, false);
                break;
            case Mode::fadeOut:
                paintValueTooltip (g, trFormat ("Fade Out %@", { formatFadeTime (c->fadeOutDuration) }),
                                   { drawable (geo.fadeOutStart()) - 8.0f, box.getY() + 2.0f }, true);
                break;
            case Mode::curveIn:
            case Mode::curveOut:
            {
                const bool in = mode == Mode::curveIn;
                const auto& curve = in ? geo.fadeInCurve : geo.fadeOutCurve;
                const float handleX = drawable (in ? geo.curveInX() : geo.curveOutX());
                paintValueTooltip (g, formatCurve (curve),
                                   { handleX + 12.0f, box.getY() + curveHandleY (curve, in ? geo.fadeInHandle : geo.fadeOutHandle, box.getHeight(), Takes::isTake (*track)) - 8.0f }, false);
                break;
            }
            default:
                break;
        }
    }

    /** The take being recorded, growing with the playhead. A punch (or
        rollback) take shows only its part inside the range. */
    void paintLiveTake (juce::Graphics& g, const TrackDocument& track, juce::Rectangle<float> lane, float boxHeight,
                        juce::Colour c, bool stereo)
    {
        auto& engine = owner.projectState.engine();
        const auto fileStart = engine.recordingTakeStart();
        const auto* live = liveTakeOf (track);
        if (! fileStart.has_value() || live == nullptr)
            return;
        const double pps = owner.pixelsPerSecond();
        const double scroll = owner.scrollX();
        const double now = owner.playheadTime();
        const auto punch = engine.recordingTakePunch();
        const double liveEnd = engine.isPunchRecording() || ! punch.has_value() ? now : std::min (now, punch->second);
        const double displayStart = punch.has_value() ? std::max (punch->first, *fileStart) : *fileStart;
        if (liveEnd <= displayStart)
            return;   // waiting for the punch-in
        const double x = displayStart * pps - scroll;
        const double w = std::max (4.0, (liveEnd - displayStart) * pps);
        if (x > getWidth() || x + w < 0.0)
            return;
        const auto box = visibleBox (x, x + w, lane.getY() + 2.0f, boxHeight);

        g.saveState();
        g.reduceClipRegion (box.toNearestInt());
        g.setColour (c.withAlpha (0.08f));
        g.fillRoundedRectangle (box, 3.0f);

        const double rate = engine.sampleRate() > 0 ? engine.sampleRate() : 48000.0;
        const double secondsPerPeak = AudioEngine::livePeakFrames / rate;
        const double verticalScale = owner.projectState.document().waveformVerticalScale;
        auto drawChannel = [&] (int channel, juce::Rectangle<float> r)
        {
            const float centreY = r.getCentreY();
            const double maxAmplitude = r.getHeight() / 2.0 * 0.92 * verticalScale;
            g.setColour (white (0.12));
            g.fillRect (r.getX(), centreY - 0.5f, r.getWidth(), 1.0f);
            juce::RectangleList<float> bars;
            const auto snapped = pixelColumns (g);
            const int firstColumn = std::max (0, (int) std::floor (-x));
            const int lastColumn = (int) std::ceil (std::min (w, getWidth() - x));
            for (int column = firstColumn; column < lastColumn; ++column)
            {
                const double t0 = displayStart + column / pps - *fileStart;
                const double t1 = t0 + 1.0 / pps;
                const int first = (int) std::floor (t0 / secondsPerPeak);
                const int last = std::max (first + 1, (int) std::ceil (t1 / secondsPerPeak));
                if (first >= live->count())
                    break;
                float low = 1.0f, high = -1.0f;
                for (int i = std::max (0, first); i < std::min (last, live->count()); ++i)
                {
                    low = std::min (low, live->peaks[(size_t) i * 4 + (size_t) channel * 2]);
                    high = std::max (high, live->peaks[(size_t) i * 4 + (size_t) channel * 2 + 1]);
                }
                if (high < low)
                    continue;
                float top = centreY - (float) (high * maxAmplitude);
                float bottom = centreY - (float) (low * maxAmplitude);
                if (bottom - top < 1.0f)
                {
                    const float middle = (top + bottom) / 2.0f;
                    top = middle - 0.5f;
                    bottom = middle + 0.5f;
                }
                top = juce::jlimit (r.getY(), r.getBottom(), top);
                bottom = juce::jlimit (r.getY(), r.getBottom(), bottom);
                if (bottom > top)
                {
                    const float left = snapped ((float) (x + column));
                    bars.addWithoutMerging ({ left, top, snapped ((float) (x + column + 1)) - left, bottom - top });
                }
            }
            g.setGradientFill (juce::ColourGradient (c.withAlpha (0.95f), 0.0f, r.getY(), c.withAlpha (0.6f), 0.0f, r.getBottom(), false));
            g.fillRectList (bars);
        };
        if (stereo)
        {
            const float half = (box.getHeight() - 1.0f) / 2.0f;
            drawChannel (0, box.withHeight (half));
            drawChannel (1, box.withTrimmedTop (half + 1.0f));
        }
        else
            drawChannel (0, box);

        g.setColour (c.withAlpha (0.9f));
        g.drawRoundedRectangle (box.reduced (0.5f), 3.0f, 1.0f);
        g.restoreState();
    }

    // Menus ------------------------------------------------------------------------

    /** The range menu inside the time selection; on a clip the clip menu (the clip
        is selected first unless it is already selected); elsewhere the clipboard menu. */
    void showLaneMenu (juce::Point<float> p)
    {
        auto& state = owner.projectState;
        const auto content = toContent (p);
        const auto* row = rowAt (content.y);
        if (row == nullptr || row->row.isFolder)
            return;
        auto* track = state.track (row->row.id);
        if (track == nullptr)
            return;
        const double time = content.x / owner.pixelsPerSecond();
        juce::PopupMenu menu;
        const bool inRange = state.isInTimeSelection (track->id, time);
        const ClipDocument* clicked = nullptr;
        if (! inRange)
        {
            // The topmost clip drawn at x (later clips lie on top).
            const double pps = owner.pixelsPerSecond();
            for (auto it = track->clips.rbegin(); it != track->clips.rend() && clicked == nullptr; ++it)
            {
                const double start = it->startTime * pps;
                if (content.x >= start && content.x <= start + std::max (4.0, it->duration * pps))
                    clicked = &*it;
            }
        }
        const MIDIClipDocument* clickedMIDI = nullptr;
        if (! inRange && clicked == nullptr)
        {
            // The topmost MIDI clip drawn at x.
            const double pps = owner.pixelsPerSecond();
            for (auto it = track->midiClips.rbegin(); it != track->midiClips.rend() && clickedMIDI == nullptr; ++it)
            {
                const double start = state.secondsOfTick (it->startTick) * pps;
                if (content.x >= start && content.x <= std::max (start + 4.0, state.secondsOfTick (it->startTick + it->lengthTicks) * pps))
                    clickedMIDI = &*it;
            }
        }
        if (clicked != nullptr)
        {
            const auto trackID = track->id, clipID = clicked->id;
            state.selectForMenu (trackID, clipID);
            buildClipMenu (menu, trackID, clipID);
        }
        else if (clickedMIDI != nullptr)
            buildMIDIClipMenu (menu, track->id, clickedMIDI->id);
        else
        {
            if (inRange && Takes::isTake (*track))
            {
                // In a take's range, copying it to the track comes first.
                menu.addItem (item (tr ("Copy to Track"), state.canCopyToTrack (track->id),
                                    [s = &state, takeID = track->id] { s->copySelectedRangeToTrack (takeID); }));
                menu.addSeparator();
            }
            addEditItems (menu);
            menu.addSeparator();
            addFadeSettingsItem (menu);
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (
            juce::Rectangle<int> (1, 1).withPosition (juce::Desktop::getMousePosition())));
    }

    static juce::PopupMenu::Item item (const juce::String& text, bool enabled, std::function<void()> action,
                                       const juce::String& shortcut = {})
    {
        juce::PopupMenu::Item i (text);
        i.setEnabled (enabled);
        i.setAction (std::move (action));
        i.shortcutKeyDescription = shortcut;
        return i;
    }

    /** Only with an ARA plug-in MyDAW supports on this PC, or to take back what
        one has changed. */
    void addARAItem (juce::PopupMenu& menu, const std::vector<std::pair<juce::String, juce::String>>& targets,
                     const juce::String& trackID, const juce::String& clipID)
    {
        auto& state = owner.projectState;
        juce::StringArray edits;
        for (const auto& [t, c] : targets)
            if (const auto edit = state.clip (t, c)->araEdit())
                edits.addIfNotAlreadyThere (edit->plugin());
        juce::PopupMenu submenu;
        if (ARAClipHost::isOn())
            for (const auto& plugin : ARAPlugin::all())
            {
                if (! ARAClipHost::isInstalled (plugin))
                    continue;
                // One clip has the edits of one plug-in.
                const bool isEnabled = state.canEditWithARA() && targets.size() == 1
                                    && ! state.isClipFileMissing (*state.clip (targets[0].first, targets[0].second))
                                    && (edits.isEmpty() || edits[0] == plugin.id);
                submenu.addItem (item (plugin.name, isEnabled, [s = &state, &plugin, trackID, clipID] { s->editWithARA (plugin, trackID, clipID); })
                                     .setTicked (edits.contains (plugin.id)));
            }
        if (submenu.getNumItems() == 0 && edits.isEmpty())
            return;
        submenu.addSeparator();
        submenu.addItem (item (tr ("Remove the Edits"), state.canEditWithARA() && ! edits.isEmpty(),
                               [s = &state, trackID, clipID] { s->removeARAEdits (trackID, clipID); }));
        menu.addSubMenu (tr ("Edit with ARA"), submenu);
    }

    /** The fades clips get by themselves. A clip's own fades are set with its handles. */
    void addFadeSettingsItem (juce::PopupMenu& menu)
    {
        menu.addItem (item (tr ("Fade Shape Settings\xe2\x80\xa6"), ! owner.projectState.isEditLocked(),
                            [weak = juce::Component::SafePointer<ArrangerView> (&owner)]
                            {
                                if (weak != nullptr)
                                    FadeSettingsDialog::show (weak->getTopLevelComponent(), weak->projectState);
                            }));
    }

    /** Clipboard commands, plus the range commands when a range is selected. */
    void addEditItems (juce::PopupMenu& menu)
    {
        auto& state = owner.projectState;
        auto* s = &state;
        const bool isRecording = state.isEditLocked();
        menu.addItem (item (tr ("Cut"), ! isRecording && state.canCopy(), [s] { s->cutSelection(); }, "Ctrl+X"));
        menu.addItem (item (tr ("Copy"), state.canCopy(), [s] { s->copySelection(); }, "Ctrl+C"));
        menu.addItem (item (tr ("Paste at Playhead"), ! isRecording && state.canPaste(), [s] { s->paste(); }, "Ctrl+V"));
        if (! state.timeSelection().has_value())
            return;
        // With a range selected, Delete and Ctrl+T act on the range.
        menu.addSeparator();
        menu.addItem (item (tr ("Delete Range"), ! isRecording, [s] { s->deleteTimeSelection(); }, "Delete"));
        menu.addItem (item (tr ("Crop to Range"), ! isRecording, [s] { s->cropToTimeSelection(); }));
        menu.addItem (item (tr ("Split at Range Edges"), ! isRecording, [s] { s->splitAtTimeSelection(); }, "Ctrl+T"));
        menu.addSeparator();
        const bool canUseRange = ! state.engine().isRecordPass();
        menu.addItem (item (tr ("Repeat This Range"), canUseRange, [s] { s->useTimeSelection (true); }));
        menu.addItem (item (tr ("Punch This Range"), canUseRange, [s] { s->useTimeSelection (false); }));
    }

    /** The "Bring Hidden Clip to Top" submenu ("[2] Guitar_001.wav  (5:1:0)"),
        when clips are hidden. The number is the one drawn on the clip. */
    struct HiddenItem { juce::String id, name; double ticks; };
    void addHiddenClipItems (juce::PopupMenu& menu, const std::vector<HiddenItem>& hidden, const std::map<juce::String, int>& numbers,
                             std::function<void (const juce::String&)> bringToTop)
    {
        if (hidden.empty())
            return;
        auto& state = owner.projectState;
        const bool isRecording = state.isEditLocked();
        juce::PopupMenu hiddenMenu;
        for (const auto& h : hidden)
        {
            const auto number = numbers.find (h.id);
            // The position tells pieces of one file apart.
            hiddenMenu.addItem (item ((number != numbers.end() ? "[" + juce::String (number->second) + "] " : juce::String())
                                          + h.name + "  (" + control::Units::bbtText (h.ticks, state) + ")",
                                      ! isRecording, [bringToTop, id = h.id] { bringToTop (id); }));
        }
        menu.addSubMenu (tr ("Bring Hidden Clip to Top"), hiddenMenu, ! isRecording);
    }

    /** Commands on the clicked MIDI clip, or on every selected MIDI clip when it is
        part of the selection (selected first when it is not), then the clipboard commands. */
    void buildMIDIClipMenu (juce::PopupMenu& menu, const juce::String& trackID, const juce::String& clipID)
    {
        auto& state = owner.projectState;
        auto* s = &state;
        const auto* c = state.midiClip (trackID, clipID);
        if (c == nullptr)
            return;
        if (! state.isClipSelected (trackID, clipID))
            state.selectClip (trackID, clipID);
        const bool isRecording = state.isEditLocked();
        const bool range = state.timeSelection().has_value();
        menu.addItem (item (tr (c->isMuted ? "Unmute Clip" : "Mute Clip"), ! isRecording,
                            [s, trackID, clipID] { s->toggleMuteMIDIClips (trackID, clipID); }, "Ctrl+M"));
        menu.addItem (item (tr ("Duplicate Clip"), ! isRecording,
                            [s, trackID, clipID] { s->duplicateMIDIClips (trackID, clipID); }, "Ctrl+D"));
        menu.addItem (item (tr ("Split at Cursor"), state.canChangeInstrument(),
                            [s, trackID, clipID] { s->splitMIDIClips (trackID, clipID); }, range ? juce::String() : "Ctrl+T"));
        menu.addItem (item (tr ("Merge Clips"), ! isRecording && state.canMergeMIDIClips(),
                            [s] { s->mergeSelectedMIDIClips(); }, "Ctrl+J"));
        menu.addItem (item (tr ("Apply Sustain to Notes…"), ! isRecording,
                            [s, trackID, clipID] { s->applySustainToNotes (trackID, clipID); }));
        menu.addSeparator();
        const auto& clips = state.track (trackID)->midiClips;
        const auto count = std::count_if (clips.begin(), clips.end(), [&] (const auto& m) { return state.isClipSelected (trackID, m.id); });
        menu.addItem (item (count > 1 ? trFormat ("Bring These Clips to Top (%lld)", { juce::String ((int) count) }) : tr ("Bring This Clip to Top"),
                            ! isRecording && state.canBringMIDIClipsToTop (clipID),
                            [s, trackID, clipID] { s->bringMIDIClipsToTop (trackID, clipID); }));
        const auto spans = ClipLayering::spans (clips);
        std::vector<HiddenItem> hidden;
        for (const auto& hiddenID : ClipLayering::hiddenClips (spans, clipID))
            hidden.push_back ({ hiddenID, tr ("MIDI Clip"), (double) state.midiClip (trackID, hiddenID)->startTick });
        addHiddenClipItems (menu, hidden, ClipLayering::layerNumbers (spans),
                            [s, trackID] (const juce::String& hiddenID) { s->bringHiddenMIDIClipToTop (trackID, hiddenID); });
        menu.addSeparator();
        menu.addItem (item (tr ("Delete Clip"), ! isRecording,
                            [s, trackID, clipID] { s->deleteMIDIClips (trackID, clipID); }, range ? juce::String() : "Delete"));
        menu.addSeparator();
        addEditItems (menu);
    }

    /** Commands on the clicked clip, or on every selected clip when it is part of the selection. */
    void buildClipMenu (juce::PopupMenu& menu, const juce::String& trackID, const juce::String& clipID)
    {
        auto& state = owner.projectState;
        auto* s = &state;
        auto* c = state.clip (trackID, clipID);
        if (c == nullptr)
            return;
        const bool isRecording = state.isEditLocked();
        const bool isBusy = state.engine().isPlaying() || isRecording;
        const auto targets = state.menuTargets (trackID, clipID);
        const int count = (int) targets.size();
        const bool isMulti = count > 1;
        const auto file = clipFile (*c);
        const bool missing = ! file.existsAsFile();
        // A lone clip whose file is missing only offers what can fix or drop it.
        const bool isMissingOnly = ! isMulti && missing;
        const auto n = juce::String (count);
        // Keys of the clip commands, unless a range is selected (then the same key acts on the range).
        const bool range = state.timeSelection().has_value();

        // The numbers shown on the clips.
        const auto spans = ClipLayering::spans (state.track (trackID)->clips);
        const auto numbers = ClipLayering::layerNumbers (spans);
        const auto numbered = numbers.find (clipID);
        const auto number = numbered != numbers.end() ? "[" + juce::String (numbered->second) + "] " : juce::String();

        if (isMulti)
            menu.addItem (item (trFormat ("%lld Clips", { n }), false, nullptr));
        else if (missing)
            menu.addItem (item (number + file.getFileName(), false, nullptr));
        else
        {
            // The recording itself, also while a stretched copy is played.
            const auto recording = ProjectState::resolvePath (c->recordingPath(), state.projectFolder());
            menu.addItem (item (number + fileDescription (recording), true, [recording] { recording.revealToUser(); }));
        }

        if (! isMissingOnly)
        {
            menu.addSeparator();
            addEditItems (menu);
            menu.addSeparator();
            menu.addItem (item (isMulti ? trFormat ("Normalize (%lld)", { n }) : tr ("Normalize"), ! isRecording,
                                [s, trackID, clipID] { s->normalizeClips (trackID, clipID); }));
            menu.addItem (item (isMulti ? trFormat ("Reverse (%lld)", { n }) : tr ("Reverse"), ! isRecording,
                                [s, trackID, clipID] { s->reverseClips (trackID, clipID); }));
            menu.addItem (item (isMulti ? trFormat ("Strip Silence\xe2\x80\xa6 (%lld)", { n }) : tr ("Strip Silence\xe2\x80\xa6"),
                                state.canStripSilence (trackID, clipID), [s, trackID, clipID] { s->showStripSilence (trackID, clipID); }));
            const bool changesPitch = std::any_of (targets.begin(), targets.end(),
                                                   [s] (const auto& t) { return s->clip (t.first, t.second)->pitch().has_value(); });
            menu.addItem (item (isMulti ? trFormat ("Change Pitch\xe2\x80\xa6 (%lld)", { n }) : tr ("Change Pitch\xe2\x80\xa6"),
                                state.canShowClipPitch (trackID, clipID), [s, trackID, clipID] { s->showClipPitch (trackID, clipID); })
                              .setTicked (changesPitch));
            addARAItem (menu, targets, trackID, clipID);
            const auto following = std::count_if (targets.begin(), targets.end(),
                                                  [s] (const auto& t) { return s->clip (t.first, t.second)->followsTempo(); });
            menu.addItem (item (isMulti ? trFormat ("Stretch to Follow the Tempo (%lld)", { n }) : tr ("Stretch to Follow the Tempo"),
                                state.canEditTempoMap(), [s, trackID, clipID] { s->toggleFollowTempo (trackID, clipID); })
                              .setTicked (following == count));
        }

        menu.addSeparator();
        menu.addItem (item (tr ("Choose Recording File\xe2\x80\xa6"), ! isMulti && ! isBusy,
                            [s, trackID, clipID] { s->locateClipFile (trackID, clipID); }));

        menu.addSeparator();
        const bool willMute = std::any_of (targets.begin(), targets.end(),
                                           [s] (const auto& t) { return ! s->clip (t.first, t.second)->isMuted; });
        juce::String muteTitle;
        if (isMulti)
            muteTitle = trFormat (willMute ? "Mute Recordings (%lld)" : "Unmute Recordings (%lld)", { n });
        else
            muteTitle = tr (willMute ? "Mute Recording" : "Unmute Recording");
        menu.addItem (item (muteTitle, ! isRecording, [s, trackID, clipID] { s->toggleMuteMenuTargets (trackID, clipID); }, "Ctrl+M"));

        menu.addSeparator();
        if (! isMissingOnly)
        {
            addFadeSettingsItem (menu);
            menu.addSeparator();
            menu.addItem (item (isMulti ? trFormat ("Duplicate Recordings (%lld)", { n }) : tr ("Duplicate Recording"), ! isRecording,
                                [s, trackID, clipID] { s->duplicateMenuTargets (trackID, clipID); }, "Ctrl+D"));
            const int splitCount = (int) state.splittableMenuTargets (trackID, clipID).size();
            menu.addItem (item (isMulti ? trFormat ("Split at Cursor (%lld)", { juce::String (splitCount) }) : tr ("Split at Cursor"),
                                splitCount > 0 && ! isBusy,
                                [s, trackID, clipID] { s->splitMenuTargets (trackID, clipID); }, range ? juce::String() : "Ctrl+T"));
            menu.addSeparator();
            menu.addItem (item (isMulti ? trFormat ("Bring These Clips to Top (%lld)", { n }) : tr ("Bring This Clip to Top"),
                                ! isRecording && state.canBringMenuTargetsToTop (trackID, clipID),
                                [s, trackID, clipID] { s->bringMenuTargetsToTop (trackID, clipID); }));
            std::vector<HiddenItem> hidden;
            for (const auto& hiddenID : ClipLayering::hiddenClips (spans, clipID))
            {
                const auto* h = state.clip (trackID, hiddenID);
                hidden.push_back ({ hiddenID, clipFile (*h).getFileName(), control::Units::ticksOfSeconds (h->startTime, state) });
            }
            addHiddenClipItems (menu, hidden, numbers,
                                [s, trackID] (const juce::String& hiddenID) { s->bringHiddenClipToTop (trackID, hiddenID); });
            menu.addSeparator();
        }
        menu.addItem (item (isMulti ? trFormat ("Delete Recordings (%lld)", { n }) : tr ("Delete Recording"), ! isRecording,
                            [s, trackID, clipID] { s->deleteMenuTargets (trackID, clipID); }, range ? juce::String() : "Delete"));
    }
};

//==============================================================================
// The header column: background, and the guide beside the tracks of a folder.
//==============================================================================
class ArrangerView::HeaderColumn : public juce::Component
{
public:
    explicit HeaderColumn (ArrangerView& o) : owner (o) {}

    void paint (juce::Graphics& g) override
    {
        g.fillAll (headerColumnBackground);
        auto& state = owner.projectState;
        for (const auto& row : owner.rows)
        {
            if (row.row.isFolder)
                continue;
            auto* t = state.track (row.row.id);
            if (t == nullptr || ! t->folderID.has_value())
                continue;
            if (auto* f = state.folder (*t->folderID))
            {
                const int top = row.top - juce::roundToInt (owner.scrollY) + owner.reorderOffset (row.row.id);
                g.setColour (colour (f->color).withAlpha (0.6f));
                g.fillRect (folderIndent / 2 - 1, top, 2, row.height);
            }
        }
    }

private:
    ArrangerView& owner;
};

//==============================================================================
// The drop line (or closed folder outline) of a header being dragged.
//==============================================================================
class ArrangerView::DropOverlay : public juce::Component
{
public:
    explicit DropOverlay (ArrangerView& o) : owner (o) { setInterceptsMouseClicks (false, false); }

    void paint (juce::Graphics& g) override
    {
        const auto target = owner.reorderDropTarget();
        if (! target.has_value())
            return;
        const float y = (float) (target->lineY - owner.scrollY);
        if (target->intoClosedFolder)
        {
            g.setColour (white (0.9));
            g.drawRoundedRectangle (juce::Rectangle<float> (0.0f, y, (float) headerWidth, (float) ProjectState::folderRowHeight).reduced (1.0f), 3.0f, 2.0f);
        }
        else
        {
            const float x = target->isIndented ? (float) folderIndent : 0.0f;
            g.setColour (juce::Colours::white);
            g.fillRoundedRectangle (juce::Rectangle<float> (x, y - 1.5f, (float) headerWidth, 3.0f), 1.5f);
        }
    }

private:
    ArrangerView& owner;
};

//==============================================================================
// The master's [A] line, under the tracks (MasterAutomationLane): it stays in
// view however far they are scrolled, and is there only while [A] is on. The
// triangle folds it down to a track's smallest height (remembered by the app,
// not the project).
//==============================================================================
class ArrangerView::MasterLane : public juce::Component, public juce::SettableTooltipClient
{
public:
    static constexpr int expandedHeight = 84;
    static constexpr int collapsedHeight = (int) ProjectState::minimumRowHeight;

    explicit MasterLane (ArrangerView& o) : owner (o), automation (o.projectState)
    {
        foldButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        { paintTriangle (g, r, owner.masterLaneCollapsed, white (0.75)); };
        foldButton.onClick = [this] { owner.setMasterLaneCollapsed (! owner.masterLaneCollapsed); };
        updateFoldTooltip();
        addAndMakeVisible (foldButton);

        toggle.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            const bool on = owner.projectState.document().isMasterVolumeAutomationEnabled;
            g.setColour (on ? blueAutomation : white (0.08));
            g.fillRoundedRectangle (r, 3.0f);
            centredText (g, "A", r, on ? juce::Colours::black : blueAutomation.withAlpha (0.7f), font (11.0f, true));
        };
        toggle.onClick = [this] { owner.projectState.toggleVolumeAutomation (ProjectState::masterAutomationID); };
        toggle.setTooltip (tr ("Volume Automation"));
        addAndMakeVisible (toggle);
    }

    float lastPlayheadX = -100.0f;
    double lastScroll = -1.0, lastPixelsPerSecond = -1.0;

    juce::String readout() const
    {
        const auto& d = owner.projectState.document();
        if (! d.isMasterVolumeAutomationEnabled)
            return "-- dB";
        return VolumeAutomationScale::text (VolumeAutomationScale::levelAt (owner.projectState.currentTime(), d.masterVolumeAutomation));
    }

    void refreshReadout()
    {
        if (auto text = readout(); text != readoutText)
        {
            readoutText = text;
            repaint (readoutBounds);
        }
    }

    void paint (juce::Graphics& g) override
    {
        // Header.
        g.setColour (rgb (0.15, 0.16, 0.18));
        g.fillRect (0, 0, headerColumnWidth, getHeight());
        // The name is shown reversed, like the current track's, while copied dots would be pasted here.
        const bool isTarget = owner.projectState.isMasterAutomationTarget();
        if (isTarget)
        {
            g.setColour (juce::Colours::white);
            g.fillRoundedRectangle (titleBounds.toFloat().expanded (4.0f, 0.0f), 3.0f);
        }
        g.setColour (isTarget ? juce::Colours::black : white (0.85));
        g.setFont (font (11.0f, true));
        g.drawText ("MASTER", titleBounds, juce::Justification::centredLeft);
        g.setColour (black (0.3));
        g.fillRoundedRectangle (readoutBounds.toFloat(), 3.0f);
        centredText (g, readoutText, readoutBounds.toFloat(),
                     owner.projectState.document().isMasterVolumeAutomationEnabled ? blueAutomation : white (0.3), font (9.0f, true));

        // Lane.
        const auto lane = laneArea();
        g.setColour (lanesBackground);
        g.fillRect (lane);
        automation.paint (g, ProjectState::masterAutomationID, geometry());
        if (marquee.has_value())
        {
            juce::Graphics::ScopedSaveState saved (g);
            g.reduceClipRegion (lane);
            const auto r = marquee->translated (lane.getX() - owner.scrollX(), 0.0).toFloat();
            g.setColour (white (0.08));
            g.fillRect (r);
            g.setColour (white (0.8));
            g.drawRect (r, 1.0f);
        }
        {
            juce::Graphics::ScopedSaveState saved (g);
            g.reduceClipRegion (lane);
            const float x = (float) lane.getX() + drawable (owner.playheadTime() * owner.pixelsPerSecond() - owner.scrollX());
            g.setColour (owner.playheadColour());
            g.fillRect (x - 1.0f, 0.0f, 2.0f, (float) getHeight());
            lastPlayheadX = x;
        }
        g.setColour (white (0.25));
        g.fillRect (0, 0, getWidth(), 1);
        automation.paintDragLabel (g);
    }

    void resized() override
    {
        const int titleWidth = (int) std::ceil (juce::GlyphArrangement::getStringWidth (font (11.0f, true), "MASTER"));
        if (owner.masterLaneCollapsed)
        {
            // One row: the triangle, the name, A and the readout (Mac HStack, spacing 4).
            const int centreY = getHeight() / 2;
            foldButton.setBounds (10, centreY - 8, 16, 16);
            titleBounds = { 30, centreY - 8, titleWidth, 16 };
            const int x = titleBounds.getRight() + 4 + 6;
            toggle.setBounds (x, centreY - 10, 22, 20);
            readoutBounds = { x + 26, centreY - 10, 46, 20 };
        }
        else
        {
            // The triangle and "MASTER" over A and the readout, as the Mac VStack (spacing 6).
            const int rowY = getHeight() / 2 - 10 + 11;
            foldButton.setBounds (10, rowY - 22, 16, 16);
            titleBounds = { 30, rowY - 22, titleWidth, 16 };
            toggle.setBounds (10, rowY, 22, 20);
            readoutBounds = { 36, rowY, 46, 20 };
        }
    }

    void updateFoldTooltip()
    {
        foldButton.setTooltip (owner.masterLaneCollapsed ? tr ("Expand Master Automation") : tr ("Collapse Master Automation"));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        marquee.reset();
        pressedEmpty = false;
        if (! laneArea().contains (e.getPosition()))
        {
            // Makes the master the place dots are pasted.
            if (e.x < headerColumnWidth && ! e.mods.isPopupMenu())
                owner.projectState.setMasterAutomationTarget (true);
            return;
        }
        if (e.mods.isPopupMenu())
        {
            automation.showMenu (e.position, ProjectState::masterAutomationID, geometry());
            return;
        }
        pressedEmpty = ! automation.mouseDown (e, ProjectState::masterAutomationID, geometry());
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;
        if (pressedEmpty)
        {
            // On the empty part a drag selects the dots in the rectangle (Shift adds to the selection).
            if (! marquee.has_value())
            {
                if (e.getDistanceFromDragStart() < 3)
                    return;
                owner.projectState.beginMasterAutomationMarquee (e.mods.isShiftDown());
            }
            const auto toTimeline = juce::Point<double> (owner.scrollX() - laneArea().getX(), 0.0);
            marquee = juce::Rectangle<double> (e.mouseDownPosition.toDouble() + toTimeline, e.position.toDouble() + toTimeline);
            owner.projectState.updateMasterAutomationMarquee (*marquee, laneArea().getHeight());
            repaint();
            return;
        }
        if (! automation.isActive())
            return;
        automation.mouseDrag (e);
        repaint();
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        automation.mouseUp();
        if (pressedEmpty && ! marquee.has_value())
        {
            owner.projectState.clearSelection();
            owner.projectState.setMasterAutomationTarget (true);
        }
        pressedEmpty = false;
        marquee.reset();
        repaint();
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        setMouseCursor (automation.hits (e.position, ProjectState::masterAutomationID, geometry())
                            ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
        setTooltip (readoutBounds.contains (e.getPosition()) ? tr ("Automation gain at the playhead") : juce::String());
    }

    juce::Rectangle<int> laneArea() const
    {
        return getLocalBounds().withTrimmedLeft (headerColumnWidth).withWidth ((int) owner.visibleWidth());
    }

private:
    ArrangerView& owner;
    VolumeAutomationLane automation;
    Theme::FlatButton toggle, foldButton;
    juce::Rectangle<int> readoutBounds, titleBounds;
    juce::String readoutText;
    bool pressedEmpty = false;                          // the press was off the line and the dots
    std::optional<juce::Rectangle<double>> marquee;     // x in timeline pixels, y from the lane's top

    VolumeAutomationLane::Geometry geometry() const
    {
        VolumeAutomationLane::Geometry geo;
        geo.lane = laneArea().toFloat();
        geo.pixelsPerSecond = owner.pixelsPerSecond();
        geo.scrollX = owner.scrollX();
        return geo;
    }
};

//==============================================================================
// ArrangerView
//==============================================================================
ArrangerView::ArrangerView (ProjectState& state) : projectState (state)
{
    projectState.trackHeightZoomAroundCurrentTrack = [this] (double scale) { zoomTrackHeight (scale, std::nullopt); };
    ruler = std::make_unique<Ruler> (*this);
    lanes = std::make_unique<Lanes> (*this);
    headerColumn = std::make_unique<HeaderColumn> (*this);
    dropOverlay = std::make_unique<DropOverlay> (*this);
    masterLaneCollapsed = AppSettings::get().properties().getBoolValue (AppSettings::masterLaneCollapsedKey, false);
    masterLane = std::make_unique<MasterLane> (*this);
    addChildComponent (*masterLane);
    struct ChordHost : ChordLane::Host
    {
        explicit ChordHost (ArrangerView& o) : owner (o) {}
        ArrangerView& owner;
        int headerWidth() const override { return headerColumnWidth; }
        double xOfBeat (double beat) const override
        {
            return owner.projectState.tempoMap().secondsAtBeat (beat) * owner.pixelsPerSecond() - owner.scrollX();
        }
        double beatAtX (double x) const override
        {
            return owner.projectState.tempoMap().beat ((x + owner.scrollX()) / owner.pixelsPerSecond());
        }
        double playheadX() const override { return owner.playheadTime() * owner.pixelsPerSecond() - owner.scrollX(); }
        juce::Colour playheadColour() const override { return owner.playheadColour(); }
        void hide() override { owner.projectState.hideChordTrack(); }
    };
    chordLane = std::make_unique<ChordLane> (projectState, std::make_unique<ChordHost> (*this));
    addChildComponent (*chordLane);
    chordLaneShown = projectState.document().visibleChordTrack() != nullptr;
    tempoLane = std::make_unique<TempoLane> (*this);
    addChildComponent (*tempoLane);
    tempoLaneShown = projectState.document().showsTempoTrack;
    addAndMakeVisible (*ruler);
    addAndMakeVisible (*lanes);
    addAndMakeVisible (*headerColumn);
    addAndMakeVisible (*dropOverlay);

    addButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        g.setColour (white (0.12));
        g.fillRoundedRectangle (r, 4.0f);
        icon (g, Icons::add, r, juce::Colours::white, 9.0f);
    };
    addButton.onClick = [this] { showAddMenu(); };
    addButton.setTooltip (tr ("Add Track or Folder"));
    addAndMakeVisible (addButton);

    for (auto* bar : { &verticalBar, &horizontalBar })
    {
        bar->addListener (this);
        bar->setAutoHide (true);   // no thumb when everything shows
        bar->setColour (juce::ScrollBar::thumbColourId, scrollThumb);
        bar->setColour (juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);
        addAndMakeVisible (*bar);
    }

    projectState.addChangeListener (this);
    projectState.engine().addListener (this);
    drawnPlayheadTime = projectState.currentTime();
    masterLaneShown = projectState.document().isMasterVolumeAutomationEnabled;
    rebuildRows();
    startTimerHz (60);
}

ArrangerView::~ArrangerView()
{
    projectState.trackHeightZoomAroundCurrentTrack = nullptr;
    projectState.engine().removeListener (this);
    projectState.removeChangeListener (this);
}

double ArrangerView::pixelsPerSecond() const
{
    return std::max (0.001, projectState.document().pixelsPerSecond);
}

double ArrangerView::scrollX() const
{
    return projectState.document().timelineScrollTime * pixelsPerSecond();
}

double ArrangerView::visibleWidth() const
{
    return std::max (1, lanes->getWidth());
}

double ArrangerView::timelineWidth() const
{
    // The song, and while running a screen past the playhead; never narrower than the view.
    const double length = std::max ({ projectState.songLength(), parkedPlayheadTime, playheadExtentTime });
    return std::max (visibleWidth(), length * pixelsPerSecond());
}

juce::Colour ArrangerView::playheadColour() const
{
    // Green while playing, red while actually recording, orange when stopped.
    auto& e = projectState.engine();
    if (e.isRecording())
        return red;
    if (e.isPlaying())
        return green;
    return orange;
}

void ArrangerView::addInstrumentSubmenu (juce::PopupMenu& menu, const juce::String& aboveRowID)
{
    // The scanned instruments, by name; nothing to choose while playing.
    auto* s = &projectState;
    const auto& instruments = projectState.pluginCatalog().instruments();
    if (! projectState.canChangeInstrument() || instruments.empty())
    {
        menu.addItem (juce::PopupMenu::Item (tr ("Add Instrument Track")).setEnabled (false));
        return;
    }
    juce::PopupMenu submenu;
    for (const auto& instrument : instruments)
        submenu.addItem (instrument.name, [s, instrument, aboveRowID] { s->addInstrumentTrack (instrument, aboveRowID); });
    menu.addSubMenu (tr ("Add Instrument Track"), submenu);
}

void ArrangerView::showAddMenu()
{
    juce::PopupMenu menu;
    menu.addItem (tr ("Add Audio Track"), [this] { projectState.addAudioTrack(); });
    addInstrumentSubmenu (menu, {});
    menu.addItem (tr ("Add Folder"), [this] { projectState.addFolder(); });
    menu.addSeparator();
    // One per project.
    const bool showsChords = projectState.document().showsChordTrack, showsTempo = projectState.document().showsTempoTrack;
    menu.addItem (tr (showsChords ? "Hide Chord Track" : "Show Chord Track"), [this, showsChords]
    {
        if (showsChords)
            projectState.hideChordTrack();
        else
            projectState.showChordTrack();
    });
    menu.addItem (tr (showsTempo ? "Hide Tempo Track" : "Show Tempo Track"), [this, showsTempo] { projectState.setShowsTempoTrack (! showsTempo); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addButton));
}

void ArrangerView::showHeaderMenu (const ProjectState::Row& row)
{
    // Additions go above the clicked row, or for a folder a track goes in as its
    // first; a track inside a folder offers no folder, since folders do not nest.
    auto* s = &projectState;
    const auto id = row.id;
    juce::PopupMenu menu;
    auto* t = row.isFolder ? nullptr : projectState.track (id);
    if (t != nullptr && Takes::isTake (*t))
    {
        const auto parentID = t->parentTrackID.value_or (juce::String());
        menu.addItem (juce::PopupMenu::Item (tr ("Add Take")).setEnabled (projectState.canAddTake (parentID))
                          .setAction ([s, parentID] { s->addTake (parentID); }));
        menu.addItem (juce::PopupMenu::Item (tr ("Delete Take")).setEnabled (projectState.canDeleteTake (id))
                          .setAction ([s, id] { s->confirmDeleteTake (id); }));
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (
            juce::Rectangle<int> (1, 1).withPosition (juce::Desktop::getMousePosition())));
        return;
    }
    menu.addItem (tr ("Add Audio Track"), [s, id] { s->addTrackAbove (id); });
    addInstrumentSubmenu (menu, id);
    if (row.isFolder || (t != nullptr && ! t->folderID.has_value()))
        menu.addItem (tr ("Add Folder"), [s, id] { s->addFolderAbove (id); });
    menu.addSeparator();
    if (row.isFolder)
        menu.addItem (juce::PopupMenu::Item (tr ("Duplicate Folder")).setEnabled (projectState.canDuplicateRows())
                          .setAction ([s, id] { s->duplicateFolder (id); }));
    else
        menu.addItem (juce::PopupMenu::Item (tr ("Duplicate Track")).setEnabled (projectState.canDuplicateRows())
                          .setAction ([s, id] { s->duplicateTrack (id); }));
    if (row.isFolder && ! projectState.tracksWithTakes (id).empty())
        menu.addItem (juce::PopupMenu::Item (tr ("Duplicate Folder Without Takes")).setEnabled (projectState.canDuplicateRows())
                          .setAction ([s, id] { s->duplicateFolder (id, true); }));
    else if (projectState.hasTakes (id))
        menu.addItem (juce::PopupMenu::Item (tr ("Duplicate Track Without Takes")).setEnabled (projectState.canDuplicateRows())
                          .setAction ([s, id] { s->duplicateTrack (id, true); }));
    menu.addSeparator();
    menu.addItem (tr ("Show in Mixer"), [this, id]
    {
        if (onShowInMixer)
            onShowInMixer (id);
    });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (
        juce::Rectangle<int> (1, 1).withPosition (juce::Desktop::getMousePosition())));
}

void ArrangerView::rebuildRows()
{
    const auto visible = projectState.visibleRows();
    bool same = visible.size() == headers.size();
    for (size_t i = 0; same && i < visible.size(); ++i)
    {
        if (visible[i].isFolder)
        {
            auto* h = dynamic_cast<FolderHeader*> (headers[i].get());
            same = h != nullptr && h->folderID() == visible[i].id;
        }
        else if (auto* take = dynamic_cast<TakeHeader*> (headers[i].get()))
            same = take->takeID() == visible[i].id;
        else
        {
            auto* h = dynamic_cast<TrackHeader*> (headers[i].get());
            same = h != nullptr && h->trackID() == visible[i].id;
        }
    }
    if (! same)
    {
        headers.clear();
        for (const auto& row : visible)
        {
            RowHeaderHooks hooks;
            hooks.onReorderDrag = [this, row] (const juce::MouseEvent& e) { reorderDrag (row, e); };
            hooks.onReorderEnd = [this, row] (const juce::MouseEvent&) { reorderEnd (row); };
            hooks.onContextMenu = [this, row] { showHeaderMenu (row); };
            if (row.isFolder)
            {
                auto h = std::make_unique<FolderHeader> (projectState, row.id);
                h->hooks = hooks;
                headers.push_back (std::move (h));
            }
            else if (const auto* t = projectState.track (row.id); t != nullptr && Takes::isTake (*t))
            {
                auto h = std::make_unique<TakeHeader> (projectState, row.id);
                h->hooks = hooks;
                headers.push_back (std::move (h));
            }
            else
            {
                auto h = std::make_unique<TrackHeader> (projectState, row.id);
                h->hooks = hooks;
                headers.push_back (std::move (h));
            }
            headerColumn->addAndMakeVisible (*headers.back());
        }
    }
    else
        for (auto& h : headers)
        {
            if (auto* th = dynamic_cast<TrackHeader*> (h.get()))
                th->refresh();
            else if (auto* fh = dynamic_cast<FolderHeader*> (h.get()))
                fh->refresh();
            else if (auto* take = dynamic_cast<TakeHeader*> (h.get()))
                take->refresh();
        }
    layoutRows();
}

void ArrangerView::layoutRows()
{
    rows.clear();
    int y = 0;
    for (const auto& row : projectState.visibleRows())
    {
        const int h = projectState.rowHeight (row);
        rows.push_back ({ row, y, h });
        y += h + 1;
    }
    contentHeight = std::max (0, y - 1);
    setScrollY (scrollY);
}

void ArrangerView::zoomTrackHeight (double scale, std::optional<double> anchorY)
{
    // The anchor as a row and a fraction of that row's height.
    layoutRows();
    juce::String anchorID;
    double fraction = 0.5, viewportY = 0.0;
    for (const auto& r : rows)
    {
        if (anchorY.has_value())
        {
            anchorID = r.row.id;
            viewportY = *anchorY;
            fraction = (scrollY + viewportY - r.top) / std::max (1, r.height);
            if (scrollY + viewportY < r.top + r.height + 1)
                break;
        }
        else if (r.row.id == projectState.document().selectedTrackId)
        {
            anchorID = r.row.id;
            viewportY = r.top + r.height * 0.5 - scrollY;
            break;
        }
    }
    projectState.setTrackHeightScale (scale);
    layoutRows();
    for (const auto& r : rows)
        if (anchorID.isNotEmpty() && r.row.id == anchorID)
        {
            setScrollY (r.top + r.height * fraction - viewportY);
            break;
        }
}

void ArrangerView::setScrollY (double y)
{
    const double maximum = std::max (0.0, (double) contentHeight - headerColumn->getHeight() + 40.0);
    scrollY = juce::jlimit (0.0, maximum, y);
    for (size_t i = 0; i < headers.size() && i < rows.size(); ++i)
    {
        const auto& r = rows[i];
        int x = 0, width = headerWidth;
        if (! r.row.isFolder)
            if (auto* t = projectState.track (r.row.id))
            {
                if (t->folderID.has_value())
                    x = folderIndent;
                if (Takes::isTake (*t))
                {
                    // Under its track: one step further in, to the same right edge.
                    x += folderIndent;
                    width -= folderIndent;
                }
            }
        const int offset = reorderOffset (r.row.id);
        headers[i]->setBounds (x, r.top - juce::roundToInt (scrollY) + offset, width, r.height);
        if (offset != 0)
            headers[i]->toFront (false);
    }
    updateScrollBars();
    headerColumn->repaint();
    dropOverlay->repaint();
    lanes->repaint();
}

void ArrangerView::updateScrollBars()
{
    verticalBar.setRangeLimits (0.0, std::max ((double) contentHeight + 40.0, (double) headerColumn->getHeight()), juce::dontSendNotification);
    verticalBar.setCurrentRange (scrollY, headerColumn->getHeight(), juce::dontSendNotification);

    const double pps = pixelsPerSecond();
    horizontalBar.setRangeLimits (0.0, timelineWidth() / pps, juce::dontSendNotification);
    horizontalBar.setCurrentRange (projectState.document().timelineScrollTime, visibleWidth() / pps, juce::dontSendNotification);
}

void ArrangerView::scrollBarMoved (juce::ScrollBar* bar, double newRangeStart)
{
    if (bar == &verticalBar)
        setScrollY (newRangeStart);
    else
    {
        projectState.setTimelineScrollTime (newRangeStart);
        ruler->repaint();
        lanes->repaint();
    }
}

// Reordering --------------------------------------------------------------------------

std::set<juce::String> ArrangerView::reorderMovingIDs() const
{
    if (reorderRowID.isEmpty())
        return {};
    std::set<juce::String> ids { reorderRowID };
    if (projectState.folder (reorderRowID) != nullptr)
        for (const auto& id : projectState.trackIDsIn (reorderRowID))
            ids.insert (id);
    // A track takes its takes along.
    const auto& tracks = projectState.document().tracks;
    for (const auto& t : tracks)
        if (Takes::isTake (t) && ids.count (t.parentTrackID.value_or (juce::String())) > 0)
            ids.insert (t.id);
    return ids;
}

int ArrangerView::reorderOffset (const juce::String& rowID) const
{
    if (reorderRowID.isEmpty())
        return 0;
    if (rowID == reorderRowID)
        return juce::roundToInt (reorderTranslation);
    if (auto* t = const_cast<ProjectState&> (projectState).track (rowID))
        if (projectState.folder (reorderRowID) != nullptr ? t->folderID == reorderRowID
                                                          : Takes::isTake (*t) && t->parentTrackID == reorderRowID)
            return juce::roundToInt (reorderTranslation);
    return 0;
}

std::optional<ArrangerView::DropTarget> ArrangerView::reorderDropTarget() const
{
    // Where the dragged track or folder would land if dropped now: at the gap
    // between the rows nearest the pointer, or into a closed folder when a
    // track is held over that folder's header. Below the last track of a
    // folder (or below an empty folder's header) a track goes inside while
    // the pointer is still over that last row, outside once it is over the row below.
    if (reorderRowID.isEmpty())
        return std::nullopt;
    auto& state = const_cast<ProjectState&> (projectState);
    const auto moving = reorderMovingIDs();
    std::vector<const RowLayout*> others;
    for (const auto& row : rows)
        if (moving.count (row.row.id) == 0)
            others.push_back (&row);
    const double pointerY = reorderPointerY;
    const bool draggingTrack = state.track (reorderRowID) != nullptr;

    if (draggingTrack)
        for (size_t i = 0; i < others.size(); ++i)
        {
            const auto& entry = *others[i];
            auto* f = entry.row.isFolder ? state.folder (entry.row.id) : nullptr;
            if (f == nullptr || f->isOpen || pointerY < entry.top + entry.height * 0.25 || pointerY > entry.top + entry.height * 0.75)
                continue;
            DropTarget target;
            target.beforeRowID = i + 1 < others.size() ? others[i + 1]->row.id : juce::String();
            target.folderID = f->id;
            target.lineY = entry.top;
            target.intoClosedFolder = true;
            return target;
        }

    std::optional<std::pair<DropTarget, double>> best;
    for (size_t gap = 0; gap <= others.size(); ++gap)
    {
        const RowLayout* above = gap > 0 ? others[gap - 1] : nullptr;
        const RowLayout* below = gap < others.size() ? others[gap] : nullptr;
        // Nothing goes between a track and its takes.
        if (const auto* t = below != nullptr && ! below->row.isFolder ? state.track (below->row.id) : nullptr; t != nullptr && Takes::isTake (*t))
            continue;
        const double lineY = below != nullptr ? below->top - 0.5
                           : (! others.empty() ? others.back()->top + others.back()->height + 0.5 : 0.0);
        juce::String folderID;
        auto* belowTrack = below != nullptr && ! below->row.isFolder ? state.track (below->row.id) : nullptr;
        if (draggingTrack)
        {
            if (belowTrack != nullptr && belowTrack->folderID.has_value())
                folderID = *belowTrack->folderID;
            else if (above != nullptr)
            {
                // Right below an open folder's header or its last track.
                juce::String edgeFolderID;
                if (above->row.isFolder)
                {
                    if (auto* f = state.folder (above->row.id); f != nullptr && f->isOpen)
                        edgeFolderID = f->id;
                }
                else if (auto* t = state.track (above->row.id); t != nullptr && t->folderID.has_value())
                    edgeFolderID = *t->folderID;
                if (edgeFolderID.isNotEmpty() && pointerY < lineY)
                    folderID = edgeFolderID;
            }
        }
        else if (belowTrack != nullptr && belowTrack->folderID.has_value())
            continue;   // a folder lands only above a folder or a track out of any folder
        DropTarget target;
        target.beforeRowID = below != nullptr ? below->row.id : juce::String();
        target.folderID = folderID;
        target.lineY = lineY;
        target.isIndented = folderID.isNotEmpty();
        const double distance = std::abs (pointerY - lineY);
        if (! best.has_value() || distance < best->second)
            best = std::make_pair (target, distance);
    }
    if (! best.has_value())
        return std::nullopt;
    return best->first;
}

void ArrangerView::reorderDrag (const ProjectState::Row& row, const juce::MouseEvent& e)
{
    if (reorderRowID.isEmpty())
    {
        reorderRowID = row.id;
        // A folder never becomes the current track.
        if (! row.isFolder)
            projectState.selectTrack (row.id);
    }
    if (reorderRowID != row.id)
        return;
    reorderTranslation = e.getDistanceFromDragStartY();
    reorderPointerY = e.getEventRelativeTo (headerColumn.get()).position.y + scrollY;
    setScrollY (scrollY);
}

void ArrangerView::reorderEnd (const ProjectState::Row& row)
{
    if (reorderRowID != row.id)
        return;
    const auto target = reorderDropTarget();
    reorderRowID.clear();
    reorderTranslation = 0.0;
    if (target.has_value())
    {
        if (row.isFolder)
            projectState.moveFolder (row.id, target->beforeRowID);
        else
            projectState.confirmMove (row.id, target->folderID, [weak = juce::WeakReference<ProjectState> (&projectState), id = row.id, place = *target]
            {
                if (auto* s = weak.get())
                    s->moveTrack (id, place.beforeRowID, place.folderID);
            });
    }
    layoutRows();
}

// Updates -----------------------------------------------------------------------------

void ArrangerView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (projectState.document().isMasterVolumeAutomationEnabled != masterLaneShown)
    {
        masterLaneShown = projectState.document().isMasterVolumeAutomationEnabled;
        resized();
    }
    masterLane->refreshReadout();
    masterLane->repaint();
    const bool showsChords = projectState.document().visibleChordTrack() != nullptr, showsTempo = projectState.document().showsTempoTrack;
    if (showsChords != chordLaneShown || showsTempo != tempoLaneShown)
    {
        chordLaneShown = showsChords;
        tempoLaneShown = showsTempo;
        resized();
    }
    chordLane->projectChanged();
    tempoLane->repaint();
    rebuildRows();
    lanes->projectChanged();
    ruler->repaint();
    updateScrollBars();
    repaint (0, 0, headerColumnWidth, rulerHeight);
}

void ArrangerView::transportStateChanged()
{
    if (! projectState.engine().isPlaying())
    {
        // On stop the timeline goes back to the song (and a playhead left past its end).
        const double time = projectState.currentTime();
        parkedPlayheadTime = time > projectState.songLength() ? time : 0.0;
        playheadExtentTime = 0.0;
    }
    for (auto& h : headers)
    {
        if (auto* th = dynamic_cast<TrackHeader*> (h.get()))
            th->refresh();
        else if (auto* take = dynamic_cast<TakeHeader*> (h.get()))
            take->refresh();
    }
    lanes->repaint();
    ruler->repaint();
    updateScrollBars();
}

void ArrangerView::followPlayhead()
{
    const double time = drawnPlayheadTime;
    const double pps = pixelsPerSecond();
    const double visibleDuration = std::max (1.0, visibleWidth() / pps);
    if (time + visibleDuration + 5.0 > playheadExtentTime)
    {
        playheadExtentTime = time + visibleDuration + 30.0;
        updateScrollBars();
    }
    if (! projectState.autoScrollEnabled())
        return;
    const double margin = visibleDuration * 0.1;
    if (time >= projectState.document().timelineScrollTime + visibleDuration - margin)
    {
        projectState.setTimelineScrollTime (std::max (0.0, time - margin));
        ruler->repaint();
        lanes->repaint();
        updateScrollBars();
    }
}

void ArrangerView::updateMeters()
{
    auto& engine = projectState.engine();
    const auto& meters = engine.meters();
    const int inputs = engine.inputChannelCount();

    for (auto& header : headers)
    {
        auto* h = dynamic_cast<TrackHeader*> (header.get());
        auto* t = h != nullptr ? projectState.track (h->trackID()) : nullptr;
        if (t == nullptr)
            continue;
        float level;
        if (t->isRecordArmed && t->kind == "audio")
        {
            // REC IN: the track's input channels.
            const auto first = t->inputChannelIndex < inputs ? t->inputChannelIndex : 0;
            level = meters.input (first);
            if (t->channelMode != "Mono")
                level = std::max (level, meters.input (first + 1 < inputs ? first + 1 : first));
        }
        else
            level = meters.track (t->id).maximum();
        h->updateMeter (level);
    }
}

void ArrangerView::timerCallback()
{
    ++tick;
    auto& engine = projectState.engine();
    // The strips below are drawn a little later: at this time, or a playhead that
    // moved on meanwhile (zoomed in) would be outside them and never show.
    drawnPlayheadTime = projectState.currentTime();
    if (engine.isPlaying())
        followPlayhead();

    // The playhead: only the strips it leaves and enters are drawn again.
    const double pps = pixelsPerSecond();
    const float x = drawable (drawnPlayheadTime * pps - scrollX());
    if (std::abs (x - lanes->lastPlayheadX) >= 0.5f)
    {
        const float from = std::min (x, lanes->lastPlayheadX), to = std::max (x, lanes->lastPlayheadX);
        if (to - from < 200.0f)
        {
            // While recording the take grows behind the playhead, so the whole strip is drawn.
            lanes->repaint (juce::Rectangle<float> (from - 3.0f, 0.0f, to - from + 6.0f, (float) lanes->getHeight()).getSmallestIntegerContainer());
        }
        else
        {
            lanes->repaint (juce::Rectangle<float> (lanes->lastPlayheadX - 3.0f, 0.0f, 6.0f, (float) lanes->getHeight()).getSmallestIntegerContainer());
            lanes->repaint (juce::Rectangle<float> (x - 3.0f, 0.0f, 6.0f, (float) lanes->getHeight()).getSmallestIntegerContainer());
        }
    }
    if (masterLane->isVisible())
    {
        const float mx = x + (float) headerColumnWidth;
        if (std::abs (mx - masterLane->lastPlayheadX) >= 0.5f)
        {
            masterLane->repaint (juce::Rectangle<float> (masterLane->lastPlayheadX - 3.0f, 0.0f, 6.0f, (float) masterLane->getHeight()).getSmallestIntegerContainer());
            masterLane->repaint (juce::Rectangle<float> (mx - 3.0f, 0.0f, 6.0f, (float) masterLane->getHeight()).getSmallestIntegerContainer());
        }
        masterLane->refreshReadout();
        // The lane follows the timeline's scroll and zoom.
        if (masterLane->lastScroll != scrollX() || masterLane->lastPixelsPerSecond != pps)
        {
            masterLane->lastScroll = scrollX();
            masterLane->lastPixelsPerSecond = pps;
            masterLane->repaint();
        }
    }
    if (chordLane->isVisible())
    {
        const float cx = x + (float) headerColumnWidth;
        if (std::abs (cx - chordLane->lastPlayheadX) >= 0.5f || chordLane->lastScroll != scrollX() || chordLane->lastPixelsPerSecond != pps)
        {
            chordLane->lastScroll = scrollX();
            chordLane->lastPixelsPerSecond = pps;
            chordLane->projectChanged();   // follows the timeline's scroll and zoom; the name field too
        }
    }
    if (tempoLane->isVisible()
        && (std::abs (x + (float) headerColumnWidth - tempoLane->lastPlayheadX) >= 0.5f || tempoLane->lastScroll != scrollX()
            || tempoLane->lastPixelsPerSecond != pps))
    {
        tempoLane->lastScroll = scrollX();
        tempoLane->lastPixelsPerSecond = pps;
        tempoLane->repaint();
    }
    if (engine.isPlaying() || std::abs (x - (float) ruler->lastBallX) >= 0.5f)
    {
        ruler->repaint (juce::Rectangle<float> ((float) ruler->lastBallX - 8.0f, 0.0f, 16.0f, (float) rulerHeight).getSmallestIntegerContainer());
        ruler->repaint (juce::Rectangle<float> (x - 8.0f, 0.0f, 16.0f, (float) rulerHeight).getSmallestIntegerContainer());
    }

    if (tick % 2 == 0)
    {
        for (auto& h : headers)
        {
            if (auto* th = dynamic_cast<TrackHeader*> (h.get()))
                th->blink();
            else if (auto* take = dynamic_cast<TakeHeader*> (h.get()))
                take->blink();
        }
        if (projectState.document().punchRange.enabled && engine.isRecordPass())
            ruler->repaint (0, 0, ruler->getWidth(), 12);
    }
}

void ArrangerView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const auto local = e.getEventRelativeTo (this).position;
    const auto& mods = e.mods;
    // About one step per wheel notch (a notch is a line on the Mac).
    const double notches = (std::abs (wheel.deltaY) >= std::abs (wheel.deltaX) ? wheel.deltaY : wheel.deltaX) * 8.0;
    const bool overRuler = local.y < rulerHeight && local.x >= headerColumnWidth;

    // Before Ctrl alone, which zooms the time.
    if (mods.isCtrlDown() && mods.isShiftDown())
    {
        projectState.setWaveformVerticalScale (projectState.document().waveformVerticalScale * std::pow (1.1, notches));
        return;
    }
    if (mods.isCtrlDown() || (overRuler && ! mods.isAnyModifierKeyDown() && std::abs (wheel.deltaY) >= std::abs (wheel.deltaX)))
    {
        // Zoom around the pointer (the wheel over the ruler, or Ctrl + wheel anywhere).
        const double anchor = std::max (0.0, (double) local.x - headerColumnWidth);
        projectState.setPixelsPerSecond (projectState.document().pixelsPerSecond * std::pow (1.1, notches), anchor);
        return;
    }
    if (mods.isAltDown() && ! mods.isShiftDown())
    {
        // Track height around the pointer (the tracks start below the ruler and the lanes under it).
        const double anchorY = std::max (0.0, (double) local.y - lanes->getY());
        zoomTrackHeight (projectState.document().trackHeightScale + notches * 0.1, anchorY);
        return;
    }
    const bool horizontal = mods.isShiftDown() || std::abs (wheel.deltaX) > std::abs (wheel.deltaY);
    if (horizontal)
    {
        const double delta = (mods.isShiftDown() ? wheel.deltaY : wheel.deltaX) * 400.0;
        projectState.setTimelineScrollTime (projectState.document().timelineScrollTime - delta / pixelsPerSecond());
        ruler->repaint();
        lanes->repaint();
        updateScrollBars();
    }
    else
        setScrollY (scrollY - wheel.deltaY * 400.0);
}

void ArrangerView::paint (juce::Graphics& g)
{
    g.fillAll (lanesBackground);
    // "TRACKS (n)"
    g.setColour (tracksTitleBackground);
    g.fillRect (0, 0, headerColumnWidth, rulerHeight);
    const auto count = std::count_if (projectState.document().tracks.begin(), projectState.document().tracks.end(),
                                      [] (const TrackDocument& t) { return isArrangerTrack (t); });
    g.setColour (white (0.6));
    g.setFont (font (11.0f, true));
    g.drawText (trFormat ("TRACKS (%lld)", { juce::String ((int) count) }), 10, 0, headerColumnWidth - 50, rulerHeight,
                juce::Justification::centredLeft);

    // Bottom row: the timeline scroll bar.
    const auto bottom = getLocalBounds().removeFromBottom (scrollBarHeight);
    g.setColour (statusBackground);
    g.fillRect (bottom);
    g.setColour (white (0.5));
    g.setFont (font (11.0f, true));
    g.drawText (juce::String::charToString ((juce::juce_wchar) 0x2194), bottom.withX (headerColumnWidth - 18).withWidth (16),
                juce::Justification::centred);
}

void ArrangerView::setMasterLaneCollapsed (bool shouldCollapse)
{
    if (masterLaneCollapsed == shouldCollapse)
        return;
    masterLaneCollapsed = shouldCollapse;
    AppSettings::get().properties().setValue (AppSettings::masterLaneCollapsedKey, masterLaneCollapsed);
    masterLane->updateFoldTooltip();
    resized();
    masterLane->resized();   // the header's layout changes even when its width does not
    repaint();
}

void ArrangerView::resized()
{
    auto area = getLocalBounds();
    auto top = area.removeFromTop (rulerHeight);
    addButton.setBounds (top.withWidth (headerColumnWidth).removeFromRight (32).withSizeKeepingCentre (22, 20));
    ruler->setBounds (top.withTrimmedLeft (headerColumnWidth));

    // Under the ruler, outside the vertical scroll: always in view.
    const bool tempoShown = projectState.document().showsTempoTrack;
    tempoLane->setVisible (tempoShown);
    if (tempoShown)
        tempoLane->setBounds (area.removeFromTop (TempoLane::height));
    const bool chordShown = projectState.document().visibleChordTrack() != nullptr;
    chordLane->setVisible (chordShown);
    if (chordShown)
        chordLane->setBounds (area.removeFromTop (ChordTrack::laneHeight));

    auto bottom = area.removeFromBottom (scrollBarHeight);
    horizontalBar.setBounds (bottom.withTrimmedLeft (headerColumnWidth).withTrimmedRight (scrollBarHeight).reduced (0, 3));

    const bool masterShown = projectState.document().isMasterVolumeAutomationEnabled;
    masterLane->setVisible (masterShown);
    if (masterShown)
        masterLane->setBounds (area.removeFromBottom (masterLaneCollapsed ? MasterLane::collapsedHeight : MasterLane::expandedHeight));

    headerColumn->setBounds (area.removeFromLeft (headerColumnWidth));
    dropOverlay->setBounds (headerColumn->getBounds());
    verticalBar.setBounds (area.removeFromRight (scrollBarHeight).reduced (3, 0));   // as thick as the horizontal one
    lanes->setBounds (area);
    projectState.timelineViewportWidth = visibleWidth();
    layoutRows();
}
} // namespace mydaw
