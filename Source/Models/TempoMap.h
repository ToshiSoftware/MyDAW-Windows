// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The tempos and time signatures of the song (TempoMap.swift): the only place
// that turns ticks into seconds, bars and beats, and back. A length converts
// differently depending on where it is, so convert its start and its end.
//
// An immutable value. Its functions neither lock nor allocate, so the audio
// thread can read one it was handed (RealtimeSwap); only making, copying and
// freeing one allocates.

#pragma once

#include "MIDITiming.h"

#include <optional>
#include <vector>

namespace mydaw
{
/** One tempo of the song, from `tick` on. A gradual one moves to the next
    point's tempo in a straight line over the beats (rit., accel.); the last
    point's tempo is constant whatever it says. */
struct TempoPoint
{
    TempoPoint() = default;
    TempoPoint (juce::int64 tick, double bpm, bool isGradual = false);

    juce::int64 tick = 0;
    double bpm = 120.0;              // quarter notes per minute
    bool isGradual = false;

    bool operator== (const TempoPoint&) const = default;
};

/** A time signature from the start of a bar on. It is kept by bar number, so
    it stays at its bar when an earlier one changes. */
struct MeterChange
{
    MeterChange() = default;
    MeterChange (juce::int64 bar, MusicalMeter meter);

    juce::int64 bar = 0;             // counted from 0
    MusicalMeter meter;

    bool operator== (const MeterChange&) const = default;
};

class TempoMap
{
public:
    static constexpr double minimumBPM = 20.0, maximumBPM = 400.0;
    static constexpr juce::int64 maximumBar = 1000000;
    static double clampedBPM (double bpm);

    explicit TempoMap (double bpm = 120.0, MusicalMeter meter = {});
    /** Takes the lists in any order. Of two at one place the later in the list
        counts; what is missing at the start is filled in. */
    TempoMap (std::vector<TempoPoint> tempos, std::vector<MeterChange> meters);

    /** In order, one per tick, the first at tick 0. */
    const std::vector<TempoPoint>& tempos() const { return tempoPoints; }
    /** In order, one per bar, the first at bar 0. */
    const std::vector<MeterChange>& meters() const { return meterChanges; }

    bool operator== (const TempoMap& other) const
    {
        return tempoPoints == other.tempoPoints && meterChanges == other.meterChanges;
    }

    /** One tempo and one time signature for the whole song. */
    bool isConstant() const { return tempoPoints.size() == 1 && meterChanges.size() == 1; }
    bool hasOneTempo() const { return tempoPoints.size() == 1; }
    /** At the start of the song. */
    double startBPM() const { return tempoPoints.front().bpm; }
    MusicalMeter startMeter() const { return meterChanges.front().meter; }

    // Tempo ---------------------------------------------------------------------

    /** Before the start of the song the first tempo goes on backwards. */
    double seconds (double tick) const;
    double seconds (juce::int64 tick) const { return seconds ((double) tick); }
    /** The exact place, between ticks too. */
    double ticks (double seconds) const;
    /** The nearest whole tick. */
    juce::int64 tick (double seconds) const;

    /** Quarter-note beats, as the punch range, song range and chords count. */
    double secondsAtBeat (double beat) const { return seconds (beat * (double) MIDITiming::ticksPerBeat); }
    double beat (double seconds) const { return ticks (seconds) / (double) MIDITiming::ticksPerBeat; }

    /** The tempo point whose section holds `tick`. */
    const TempoPoint& tempoPoint (juce::int64 tick) const { return tempoPoints[tempoIndex ((double) tick)]; }
    double bpmAtTick (double tick) const;
    /** BPM gained per beat after tempo `index`, 0 where the tempo is constant. */
    double slope (size_t index) const;
    double bpmAt (double seconds) const;

    // Bars and beats ------------------------------------------------------------

    struct Bar
    {
        juce::int64 index = 0;       // counted from 0
        juce::int64 startTick = 0;
        MusicalMeter meter;
        juce::int64 endTick() const { return startTick + MIDITiming::ticksPerBar (meter); }
    };

    /** The bar that holds `tick` (the first bar before the song). */
    Bar barAtTick (juce::int64 tick) const;
    Bar bar (juce::int64 number) const;

    MusicalMeter meterAtTick (juce::int64 tick) const { return meterChange (tick).meter; }
    /** The time signature change whose section holds `tick`. */
    const MeterChange& meterChange (juce::int64 tick) const { return meterChanges[meterIndex (tick)]; }

    // Note grid -----------------------------------------------------------------

    /** The grid of `step` ticks begins again where a time signature does, so
        it stays on the bars after, say, a single bar of 7/8. This is its line
        at or before `tick`. */
    juce::int64 gridLineAtOrBefore (juce::int64 tick, juce::int64 step) const;
    juce::int64 gridLineAfter (juce::int64 tick, juce::int64 step) const;
    juce::int64 nearestGridLine (juce::int64 tick, juce::int64 step) const;
    /** The line nearest to `tick` when every second line of each bar is late,
        by `swing` percent of a step (0: straight, 33: as triplets, 50:
        dotted). A bar's last line without a partner, and a grid that does not
        fit the bar, stay straight. */
    juce::int64 nearestGridLine (juce::int64 tick, juce::int64 step, int swing) const;

    /** The start of the bar that holds `tick`. */
    juce::int64 barStart (juce::int64 tick) const { return barAtTick (tick).startTick; }
    /** The first bar line at or after `tick`. */
    juce::int64 barEnd (juce::int64 tick) const;

    /** Zero-based bar, beat in the bar, and tick in the beat. */
    struct Position { juce::int64 bar = 0, beat = 0, tick = 0; };
    Position position (juce::int64 tick) const;

    /** The tick of a zero-based bar and beat; beats past the bar's end run on
        at its beat length. */
    juce::int64 tickOf (juce::int64 bar, juce::int64 beat) const;

    /** The same place that many bars on (or back, below 0 before the song):
        as far into its bar, at most to that bar's end. */
    double movedByBars (double ticks, juce::int64 count) const;

    /** The beat of the time signature nearest to `tick`. */
    juce::int64 nearestBeat (double tick) const;

    /** One beat of the time signature. */
    struct Beat
    {
        juce::int64 tick = 0;
        juce::int64 bar = 0;         // counted from 0
        int beat = 0;
        MusicalMeter meter;
        bool isBarStart() const { return beat == 0; }
    };
    /** The first beat at or after `tick`. */
    Beat beatAtOrAfter (juce::int64 tick) const;
    Beat beatAfter (const Beat& beat) const { return beatAtOrAfter (beat.tick + 1); }

    // On the audio thread, for the plug-ins' play head -----------------------------

    struct PlayPosition
    {
        double bpm = 120.0;
        double beat = 0.0;           // quarter notes from the start of the song
        double downbeat = 0.0;       // where the bar starts, in quarter notes
        MusicalMeter meter;
    };
    PlayPosition playPosition (double seconds) const noexcept;

    // Changing it ---------------------------------------------------------------

    /** The same song with another tempo or time signature at its start. */
    TempoMap withStartBPM (double bpm) const;
    TempoMap withStartMeter (MusicalMeter meter) const;

private:
    size_t tempoIndex (double tick) const;
    size_t meterIndex (juce::int64 tick) const;
    double sectionSeconds (size_t index, double beats) const;
    double sectionBeats (size_t index, double seconds) const;

    std::vector<TempoPoint> tempoPoints;
    std::vector<MeterChange> meterChanges;
    /** Where each tempo starts in seconds, and each meter in ticks. */
    std::vector<double> tempoSeconds;
    std::vector<juce::int64> meterTicks;
};

} // namespace mydaw
