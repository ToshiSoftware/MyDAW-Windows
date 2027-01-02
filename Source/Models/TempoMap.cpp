// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "TempoMap.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace mydaw
{
namespace
{
constexpr double perBeat = (double) MIDITiming::ticksPerBeat;

/** Whole ticks, from any number. */
juce::int64 saturated (double value)
{
    if (std::isnan (value))
        return 0;
    return (juce::int64) juce::jlimit (-(double) MIDITiming::maximumTicks, (double) MIDITiming::maximumTicks, value);
}

/** Index of the last element at or before `value` (0 before the first). */
template <typename Values, typename Value, typename Key>
size_t indexOf (const Values& values, Value value, Key key)
{
    size_t low = 0, high = values.size();
    while (high - low > 1)
    {
        const auto middle = (low + high) / 2;
        if (key (values[middle]) <= value) low = middle; else high = middle;
    }
    return low;
}
} // namespace

TempoPoint::TempoPoint (juce::int64 t, double b, bool gradual)
    : tick (MIDITiming::clamped (std::max<juce::int64> (0, t))), bpm (TempoMap::clampedBPM (b)), isGradual (gradual)
{
}

MeterChange::MeterChange (juce::int64 b, MusicalMeter m)
    : bar (juce::jlimit<juce::int64> (0, TempoMap::maximumBar, b)), meter (m)
{
}

double TempoMap::clampedBPM (double bpm)
{
    return std::isfinite (bpm) ? juce::jlimit (minimumBPM, maximumBPM, bpm) : 120.0;
}

TempoMap::TempoMap (double bpm, MusicalMeter meter)
    : TempoMap (std::vector<TempoPoint> { TempoPoint (0, bpm) }, std::vector<MeterChange> { MeterChange (0, meter) })
{
}

TempoMap::TempoMap (std::vector<TempoPoint> points, std::vector<MeterChange> changes)
{
    std::map<juce::int64, TempoPoint> byTick;
    for (const auto& p : points)
        byTick[p.tick] = p;
    if (byTick.empty() || byTick.begin()->first != 0)
        tempoPoints.push_back (TempoPoint (0, byTick.empty() ? 120.0 : byTick.begin()->second.bpm));
    for (const auto& [tick, p] : byTick)
        tempoPoints.push_back (p);

    std::map<juce::int64, MeterChange> byBar;
    for (const auto& c : changes)
        byBar[c.bar] = c;
    if (byBar.empty() || byBar.begin()->first != 0)
        meterChanges.push_back (MeterChange (0, {}));
    for (const auto& [number, c] : byBar)
        meterChanges.push_back (c);

    tempoSeconds.push_back (0.0);
    for (size_t i = 0; i + 1 < tempoPoints.size(); ++i)
        tempoSeconds.push_back (tempoSeconds[i]
                                + sectionSeconds (i, (double) (tempoPoints[i + 1].tick - tempoPoints[i].tick) / perBeat));
    meterTicks.push_back (0);
    for (size_t i = 0; i + 1 < meterChanges.size(); ++i)
        meterTicks.push_back (MIDITiming::clamped (meterTicks[i]
                                                   + (meterChanges[i + 1].bar - meterChanges[i].bar)
                                                         * MIDITiming::ticksPerBar (meterChanges[i].meter)));
}

//==============================================================================
size_t TempoMap::tempoIndex (double tick) const
{
    return indexOf (tempoPoints, tick, [] (const TempoPoint& p) { return (double) p.tick; });
}

size_t TempoMap::meterIndex (juce::int64 tick) const
{
    return indexOf (meterTicks, std::max<juce::int64> (0, tick), [] (juce::int64 t) { return t; });
}

double TempoMap::slope (size_t index) const
{
    const auto& point = tempoPoints[index];
    if (! point.isGradual || index + 1 >= tempoPoints.size())
        return 0.0;
    const auto& next = tempoPoints[index + 1];
    return next.tick > point.tick ? (next.bpm - point.bpm) * perBeat / (double) (next.tick - point.tick) : 0.0;
}

double TempoMap::sectionSeconds (size_t index, double beats) const
{
    const double bpm = tempoPoints[index].bpm, s = slope (index);
    const double gain = s * beats / bpm;
    if (s == 0.0 || gain == 0.0)
        return beats * 60.0 / bpm;
    return 60.0 / s * std::log1p (gain);   // log1p keeps nearly equal tempos exact
}

double TempoMap::sectionBeats (size_t index, double seconds) const
{
    const double bpm = tempoPoints[index].bpm, s = slope (index);
    return s == 0.0 ? seconds * bpm / 60.0 : bpm / s * std::expm1 (s * seconds / 60.0);
}

double TempoMap::seconds (double tick) const
{
    if (tempoPoints.size() == 1 || tick <= 0.0)
        return tick / perBeat * 60.0 / tempoPoints.front().bpm;
    const auto i = tempoIndex (tick);
    return tempoSeconds[i] + sectionSeconds (i, (tick - (double) tempoPoints[i].tick) / perBeat);
}

double TempoMap::ticks (double seconds) const
{
    if (tempoPoints.size() == 1 || seconds <= 0.0)
        return seconds * tempoPoints.front().bpm / 60.0 * perBeat;
    const auto i = indexOf (tempoSeconds, seconds, [] (double s) { return s; });
    return (double) tempoPoints[i].tick + sectionBeats (i, seconds - tempoSeconds[i]) * perBeat;
}

juce::int64 TempoMap::tick (double seconds) const
{
    return saturated (std::round (ticks (seconds)));
}

double TempoMap::bpmAtTick (double tick) const
{
    const auto i = tempoIndex (tick);
    const auto& point = tempoPoints[i];
    const double s = slope (i);
    return s == 0.0 || tick <= (double) point.tick ? point.bpm : point.bpm + s * (tick - (double) point.tick) / perBeat;
}

double TempoMap::bpmAt (double seconds) const
{
    return tempoPoints.size() == 1 ? tempoPoints.front().bpm : bpmAtTick (ticks (seconds));
}

//==============================================================================
TempoMap::Bar TempoMap::barAtTick (juce::int64 tick) const
{
    tick = std::max<juce::int64> (0, tick);
    const auto i = meterIndex (tick);
    const auto meter = meterChanges[i].meter;
    const auto perBar = MIDITiming::ticksPerBar (meter);
    const auto bars = (tick - meterTicks[i]) / perBar;
    return { meterChanges[i].bar + bars, meterTicks[i] + bars * perBar, meter };
}

TempoMap::Bar TempoMap::bar (juce::int64 number) const
{
    // More bars than maximumTicks holds, so a loop over the bars always gets on.
    number = juce::jlimit<juce::int64> (0, maximumBar * 100000, number);
    const auto i = indexOf (meterChanges, number, [] (const MeterChange& c) { return c.bar; });
    const auto meter = meterChanges[i].meter;
    return { number, meterTicks[i] + (number - meterChanges[i].bar) * MIDITiming::ticksPerBar (meter), meter };
}

juce::int64 TempoMap::gridLineAtOrBefore (juce::int64 tick, juce::int64 step) const
{
    step = std::max<juce::int64> (1, step);
    const auto origin = meterTicks[meterIndex (tick)];
    return origin + std::max<juce::int64> (0, tick - origin) / step * step;
}

juce::int64 TempoMap::gridLineAfter (juce::int64 tick, juce::int64 step) const
{
    const auto i = meterIndex (tick);
    const auto line = gridLineAtOrBefore (tick, step) + std::max<juce::int64> (1, step);
    return i + 1 < meterTicks.size() ? std::min (line, meterTicks[i + 1]) : line;
}

juce::int64 TempoMap::nearestGridLine (juce::int64 tick, juce::int64 step) const
{
    if (tick <= 0)
        return 0;
    const auto before = gridLineAtOrBefore (tick, step), after = gridLineAfter (tick, step);
    return tick - before < after - tick ? before : after;
}

juce::int64 TempoMap::nearestGridLine (juce::int64 tick, juce::int64 step, int swing) const
{
    step = std::max<juce::int64> (1, step);
    const auto here = barAtTick (tick);
    if (swing <= 0 || tick <= 0 || MIDITiming::ticksPerBar (here.meter) % step != 0)
        return nearestGridLine (tick, step);
    const auto pair = here.startTick + (tick - here.startTick) / (2 * step) * 2 * step;
    const auto next = pair + 2 * step;
    if (next > here.endTick())
        return nearestGridLine (tick, step);
    // 33 is a third: exactly on the triplet.
    const double delay = swing == 33 ? (double) step / 3.0 : (double) (step * std::min (50, swing)) / 100.0;
    const auto late = pair + step + (juce::int64) std::llround (delay);
    if (tick < late)
        return tick - pair < late - tick ? pair : late;
    return tick - late < next - tick ? late : next;
}

juce::int64 TempoMap::barEnd (juce::int64 tick) const
{
    const auto here = barAtTick (tick);
    return tick <= here.startTick ? here.startTick : here.endTick();
}

TempoMap::Position TempoMap::position (juce::int64 tick) const
{
    tick = std::max<juce::int64> (0, tick);
    const auto here = barAtTick (tick);
    const auto unit = MIDITiming::ticksPerMeterBeat (here.meter);
    const auto rest = tick - here.startTick;
    return { here.index, rest / unit, rest % unit };
}

juce::int64 TempoMap::tickOf (juce::int64 number, juce::int64 beat) const
{
    const auto b = bar (number);
    return b.startTick + beat * MIDITiming::ticksPerMeterBeat (b.meter);
}

double TempoMap::movedByBars (double ticks, juce::int64 count) const
{
    const auto here = barAtTick (saturated (ticks));
    const auto target = here.index + count;
    const double into = ticks - (double) here.startTick;
    if (target < 0)
        return into + (double) (target * MIDITiming::ticksPerBar (bar (0).meter));
    const auto there = bar (target);
    return (double) there.startTick + std::min (into, (double) MIDITiming::ticksPerBar (there.meter));
}

juce::int64 TempoMap::nearestBeat (double tick) const
{
    if (! (tick > 0.0))
        return 0;
    const auto here = barAtTick (saturated (std::floor (tick)));
    const auto unit = MIDITiming::ticksPerMeterBeat (here.meter);
    return here.startTick + saturated (std::round ((tick - (double) here.startTick) / (double) unit)) * unit;
}

TempoMap::Beat TempoMap::beatAtOrAfter (juce::int64 tick) const
{
    const auto here = barAtTick (tick);
    const auto unit = MIDITiming::ticksPerMeterBeat (here.meter);
    const auto beat = (std::max<juce::int64> (0, tick) - here.startTick + unit - 1) / unit;
    if (beat < here.meter.beatsPerBar)
        return { here.startTick + beat * unit, here.index, (int) beat, here.meter };
    return { here.endTick(), here.index + 1, 0, meterAtTick (here.endTick()) };
}

//==============================================================================
TempoMap::PlayPosition TempoMap::playPosition (double seconds) const noexcept
{
    PlayPosition result;
    const auto i = indexOf (tempoSeconds, seconds, [] (double s) { return s; });
    const auto& tempo = tempoPoints[i];
    const double elapsed = seconds - tempoSeconds[i], s = slope (i);
    const double start = (double) tempo.tick / perBeat;
    if (s == 0.0 || elapsed <= 0.0)
    {
        result.bpm = tempo.bpm;
        result.beat = start + elapsed * tempo.bpm / 60.0;
    }
    else
    {
        const double gain = std::expm1 (s * elapsed / 60.0);
        result.bpm = tempo.bpm * (1.0 + gain);
        result.beat = start + tempo.bpm / s * gain;
    }
    const auto m = indexOf (meterTicks, result.beat * perBeat, [] (juce::int64 t) { return (double) t; });
    result.meter = meterChanges[m].meter;
    const double bar = (double) MIDITiming::ticksPerBar (result.meter) / perBeat;
    const double meterStart = (double) meterTicks[m] / perBeat;
    result.downbeat = meterStart + std::floor ((result.beat - meterStart) / bar) * bar;
    return result;
}

//==============================================================================
TempoMap TempoMap::withStartBPM (double bpm) const
{
    auto points = tempoPoints;
    points.front().bpm = clampedBPM (bpm);
    return TempoMap (std::move (points), meterChanges);
}

TempoMap TempoMap::withStartMeter (MusicalMeter meter) const
{
    auto changes = meterChanges;
    changes.front().meter = meter;
    return TempoMap (tempoPoints, std::move (changes));
}

} // namespace mydaw
