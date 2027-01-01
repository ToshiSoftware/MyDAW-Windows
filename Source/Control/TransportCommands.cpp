// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// project.get_state / save, selection.get, transport.* and the project
// settings (TransportCommands.swift, SettingsCommands.swift). Settings are
// not in Undo, as in the UI.

#include "CommandHelpers.h"

#include "../Models/PianoRollController.h"
#include "../Models/Takes.h"

namespace mydaw::control
{
namespace
{
/** Stops playback at transport.play's "until". */
class StopWatch : private juce::Timer
{
public:
    static StopWatch& instance()
    {
        static StopWatch watch;
        return watch;
    }

    void watch (ProjectState& s, double time)
    {
        state = &s;
        stopTime = time;
        startTimer (5);
    }

    void cancel()
    {
        stopTimer();
        state = nullptr;
    }

private:
    ProjectState* state = nullptr;
    double stopTime = 0.0;

    void timerCallback() override
    {
        if (state == nullptr)
        {
            stopTimer();
            return;
        }
        auto& engine = state->engine();
        if (! engine.isPlaying() || engine.isRecording())
        {
            cancel();
            return;
        }
        if (engine.currentTime() >= stopTime)
        {
            auto* s = state;
            cancel();
            s->stopTransport();
        }
    }
};

juce::var subObject (const juce::var& value, const juce::Identifier& key)
{
    if (auto* object = value.getDynamicObject())
        return object->getProperty (key);
    return obj();
}
} // namespace

void registerProjectCommands (CommandRegistry& registry)
{
    registry.add ({ "project.get_state",
                    "The whole project in brief: tempo, meter, song range, tracks (number, name, kind, level, pan, M/S, inserts, sends, content range), FX channels, MASTER, transport. detail \"full\" adds clips and plug-in slots. Notes are read with midi.get_notes.",
                    Schema::properties ({ { "detail", Schema::string ("summary (default) or full.", { "summary", "full" }) } }),
                    {}, Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto detail = c.params.string ("detail").value_or ("summary");
                        if (detail != "summary" && detail != "full")
                            throw ControlError::invalid ("detail", "\"summary\" or \"full\"");
                        return StateSerializer::state (c.state, detail == "full");
                    } });

    registry.add ({ "project.save",
                    "Saves the open project to its file (as File > Save). Only while stopped; a project never saved yet cannot be saved this way (the user saves it once in MyDAW).",
                    {}, {}, Attribute::needsProject | Attribute::stoppedOnly | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        if (c.state.projectFile() == juce::File())
                            throw ControlError (ControlError::Reason::invalidParams, "This project has no file yet.", {},
                                                "Ask the user to save it once in MyDAW (File > Save).");
                        juce::String error;
                        if (! c.state.saveProject (error))
                            throw ControlError (ControlError::Reason::internalError,
                                                error.isNotEmpty() ? error : juce::String ("The project could not be saved."));
                        return obj ({ { "saved", c.state.projectFile().getFullPathName() } });
                    } });

    registry.add ({ "selection.get",
                    "What the user has selected on screen (read only; commands never change it): current track, selected audio and MIDI clips, the time range (with its take number when it lies in a take), and the clip open in the piano roll with its selected notes.",
                    {}, {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        auto& doc = state.document();
                        auto result = obj();
                        if (doc.selectedTrackId)
                            if (auto* t = state.track (*doc.selectedTrackId))
                            {
                                const auto* parent = Takes::parentOf (doc, *t);
                                const auto& owner = parent != nullptr ? *parent : *t;
                                auto entry = obj ({ { "name", owner.name }, { "id", owner.id } });
                                if (Takes::isTake (*t))
                                    set (entry, "take", Takes::number (*t));
                                set (result, "track", entry);
                            }
                        auto clips = arr();
                        auto midiClips = arr();
                        for (const auto& t : doc.tracks)
                        {
                            for (const auto& clip : t.clips)
                                if (state.isClipSelected (t.id, clip.id))
                                    append (clips, clipJSON (clip, t, state));
                            for (const auto& clip : t.midiClips)
                                if (state.isClipSelected (t.id, clip.id))
                                    append (midiClips, midiClipJSON (clip, t, state));
                        }
                        set (result, "clips", clips);
                        set (result, "midiClips", midiClips);
                        if (const auto& range = state.timeSelection())
                        {
                            juce::StringArray names;
                            std::optional<int> take;   // a range in a take lies in that take alone
                            for (const auto& t : doc.tracks)
                                if (std::find (range->trackIDs.begin(), range->trackIDs.end(), t.id) != range->trackIDs.end())
                                {
                                    const auto* parent = Takes::parentOf (doc, t);
                                    names.add (parent != nullptr ? parent->name : t.name);
                                    if (Takes::isTake (t))
                                        take = Takes::number (t);
                                }
                            auto entry = obj ({ { "start", Units::positionJSON (range->start, state) },
                                                { "end", Units::positionJSON (range->end, state) },
                                                { "tracks", strings (names) } });
                            if (take)
                                set (entry, "take", *take);
                            set (result, "timeRange", entry);
                        }
                        auto& roll = state.pianoRoll();
                        if (state.bottomPanel() == ProjectState::BottomPanel::pianoRoll && roll.track() != nullptr && roll.clip() != nullptr)
                        {
                            const auto selection = roll.validSelection();
                            set (result, "pianoRoll", obj ({ { "clip", midiClipJSON (*roll.clip(), *roll.track(), state) },
                                                             { "selectedNotes", notesJSON (*roll.clip(), state, &selection) } }));
                        }
                        return result;
                    } });
}

void registerTransportCommands (CommandRegistry& registry)
{
    registry.add ({ "transport.get", "Whether MyDAW is playing or recording, and the playhead position.",
                    {}, {}, Attribute::core, {},
                    [] (Context& c) -> juce::var { return StateSerializer::transport (c.state); } });

    registry.add ({ "transport.play",
                    "Starts playback (not recording). 'from' moves the playhead first; 'until' stops playback when the playhead reaches it. Playing already: only 'from' and 'until' apply.",
                    Schema::properties ({ { "from", Schema::position() }, { "until", Schema::position() } }),
                    {}, Attribute::needsProject | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        auto& engine = state.engine();
                        const auto from = Units::position (c.params, "from", state);
                        const auto until = Units::position (c.params, "until", state);
                        if (from && until && *until <= *from)
                            throw ControlError::invalid ("until", "after 'from'");
                        if (engine.isRecording() || engine.isRecordPass())
                            throw ControlError (ControlError::Reason::recording, "MyDAW is recording.", {}, "Stop first (transport.stop).");
                        StopWatch::instance().cancel();
                        if (from)
                            state.seek (*from);
                        state.revealPlayhead (from.value_or (engine.currentTime()));
                        if (! engine.isPlaying())
                        {
                            state.toggleTransport (false);
                            if (! engine.isPlaying())
                                throw ControlError (ControlError::Reason::internalError, "Playback did not start.");
                        }
                        if (until)
                            StopWatch::instance().watch (state, *until);
                        return StateSerializer::transport (state);
                    } });

    registry.add ({ "transport.stop", "Stops playback or recording. Recorded takes are kept, as with the stop button.",
                    {}, {}, Attribute::needsProject | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        StopWatch::instance().cancel();
                        auto& engine = c.state.engine();
                        if (engine.isPlaying() || engine.isRecording())
                            c.state.stopTransport();
                        return StateSerializer::transport (c.state);
                    } });

    registry.add ({ "transport.locate",
                    "Moves the playhead. 'to' is a position, or \"song_start\" / \"start\" (the very start). Playback goes on from there if running.",
                    Schema::properties ({ { "to", anyValue ("Position, \"song_start\" (the start flag, or the start without one) or \"start\".") } }),
                    { "to" }, Attribute::needsProject | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        auto& engine = state.engine();
                        if (engine.isRecording() || engine.isRecordPass())
                            throw ControlError (ControlError::Reason::recording, "MyDAW is recording.", {}, "Stop first (transport.stop).");
                        const auto to = c.params.raw ("to");
                        double target = 0.0;
                        if (to.isString() && to.toString() == "start")
                            target = 0.0;
                        else if (to.isString() && to.toString() == "song_start")
                            target = state.songStartTime().value_or (0.0);
                        else
                            target = Units::position (c.params, "to", state).value_or (0.0);
                        state.seek (target);
                        state.revealPlayhead (target);
                        return StateSerializer::transport (state);
                    } });
}

namespace
{
void stopped (ProjectState& state)
{
    if (! state.canEditTempoMap())
        throw ControlError (ControlError::Reason::engineRunning, "Only possible while the transport is stopped.", {}, "Stop first (transport.stop).");
}
} // namespace

void registerSettingsCommands (CommandRegistry& registry)
{
    registry.add ({ "project.get_tempo_map",
                    "Every tempo and time signature of the song, in order. A gradual tempo moves evenly over the beats to the next one (rit., accel.).",
                    {}, {}, Attribute::needsProject | Attribute::core, {},
                    [] (Context& c) -> juce::var { return StateSerializer::tempoMap (c.state); } });

    registry.add ({ "project.set_tempo",
                    "Sets the tempo (BPM in quarter notes, 20-400): the song's first one, or from 'at' on, adding a tempo change there or changing the one already there. MIDI, chords and the song range keep their bars; audio clips move with them, too, and are stretched to the tempo at the same pitch, except those taken out with clip.set_follow_tempo. For a rit. or accel. set gradual on the tempo where it begins, and a second tempo where it ends.",
                    Schema::properties ({ { "bpm", Schema::number ("Beats per minute, 20-400 (decimals allowed).") },
                                          { "at", Schema::position() },
                                          { "gradual", Schema::boolean ("Move evenly from here to the next tempo change.") } }),
                    { "bpm" }, Attribute::needsProject | Attribute::mutating | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto bpm = c.params.number ("bpm");
                        if (! bpm || *bpm < 20 || *bpm > 400)
                            throw ControlError::invalid ("bpm", "from 20 to 400");
                        notRecording (state);
                        const auto gradual = c.params.boolean ("gradual");
                        const auto tick = tickParam (c.params, "at", state).value_or (0);
                        const double value = rounded (*bpm, 2);
                        if (tick == 0 && ! gradual.value_or (false) && state.tempoMap().hasOneTempo() && ! state.hasTimedContent())
                            state.setBPM (value);
                        else
                        {
                            stopped (state);
                            state.setTempo (value, tick, gradual);
                        }
                        return StateSerializer::tempoMap (state);
                    } });

    registry.add ({ "project.delete_tempo",
                    "Removes the tempo change at 'at' (as project.get_tempo_map gives it); the tempo before it goes on. The song's first tempo stays.",
                    Schema::properties ({ { "at", Schema::position() } }),
                    { "at" }, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto tick = tickParam (c.params, "at", state).value_or (0);
                        // Positions given in seconds are rounded.
                        std::optional<juce::int64> nearest;
                        for (const auto& point : state.tempoMap().tempos())
                            if (point.tick > 0 && (! nearest || std::abs (point.tick - tick) < std::abs (*nearest - tick)))
                                nearest = point.tick;
                        if (! nearest || std::abs (*nearest - tick) > 4)
                            throw ControlError (ControlError::Reason::notFound, "No tempo change there.", "at", "See project.get_tempo_map.");
                        state.deleteTempo (*nearest);
                        return StateSerializer::tempoMap (state);
                    } });

    registry.add ({ "project.set_meter",
                    "Sets the time signature: 1-16 beats over 4 or 8, the song's first one, or from 'bar' on, adding a change there or changing the one already there. Notes and clips stay where they are; later changes stay at their bar numbers.",
                    Schema::properties ({ { "beats_per_bar", Schema::integer ("1-16.") }, { "beat_unit", Schema::integer ("4 or 8.") },
                                          { "bar", Schema::integer ("Bar number from 1 (default 1).") } }),
                    {}, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto number = c.params.integer ("bar").value_or (1);
                        if (number < 1 || number > TempoMap::maximumBar)
                            throw ControlError::invalid ("bar", "from 1");
                        const auto here = state.tempoMap().bar (number - 1).meter;
                        const auto beats = c.params.integer ("beats_per_bar").value_or (here.beatsPerBar);
                        const auto unit = c.params.integer ("beat_unit").value_or (here.beatUnit);
                        if (beats < 1 || beats > 16)
                            throw ControlError::invalid ("beats_per_bar", "from 1 to 16");
                        if (unit != 4 && unit != 8)
                            throw ControlError::invalid ("beat_unit", "4 or 8");
                        notRecording (state);
                        const MusicalMeter meter { (int) beats, (int) unit };
                        if (number == 1 && state.tempoMap().meters().size() == 1)
                            state.setMeter (meter);
                        else
                        {
                            stopped (state);
                            state.setMeterAtBar (meter, number - 1);
                        }
                        return StateSerializer::tempoMap (state);
                    } });

    registry.add ({ "project.delete_meter",
                    "Removes the time signature change at 'bar'; the one before it goes on. The song's first one stays.",
                    Schema::properties ({ { "bar", Schema::integer ("Bar number, as project.get_tempo_map gives it.") } }),
                    { "bar" }, Attribute::needsProject | Attribute::mutating | Attribute::stoppedOnly, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto number = c.params.integer ("bar").value_or (1);
                        const auto& meters = state.tempoMap().meters();
                        if (number <= 1 || std::none_of (meters.begin(), meters.end(), [&] (const MeterChange& m) { return m.bar == number - 1; }))
                            throw ControlError (ControlError::Reason::notFound, "No time signature change there.", "bar", "See project.get_tempo_map.");
                        state.deleteMeter (number - 1);
                        return StateSerializer::tempoMap (state);
                    } });

    registry.add ({ "project.set_song_range",
                    "Places the song start / end flags (playback and export use them). null removes a flag; a missing key leaves it.",
                    Schema::properties ({ { "start", Schema::position() }, { "end", Schema::position() } }),
                    {}, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        auto* values = c.params.all().getDynamicObject();
                        const bool hasStartKey = values != nullptr && values->hasProperty ("start");
                        const bool hasEndKey = values != nullptr && values->hasProperty ("end");
                        const auto start = Units::position (c.params, "start", state);
                        const auto end = Units::position (c.params, "end", state);
                        if (start && end && *end - *start < 0.01)
                            throw ControlError::invalid ("end", "after 'start'");
                        // Order so the start / end clamping does not bite: a new end
                        // first when it moves later, else the start first.
                        const double currentEnd = state.songEndTime().value_or (std::numeric_limits<double>::infinity());
                        if (hasEndKey && end && *end > currentEnd)
                        {
                            state.setSongEnd (end);
                            if (hasStartKey)
                                state.setSongStart (start);
                        }
                        else
                        {
                            if (hasStartKey)
                                state.setSongStart (start);
                            if (hasEndKey)
                                state.setSongEnd (end);
                        }
                        return subObject (subObject (StateSerializer::state (state, false), "project"), "songRange");
                    } });

    registry.add ({ "project.set_punch_range",
                    "Sets the punch-in / punch-out range and / or turns punch recording on or off. Playback repeats the same range with "
                    "'repeat' on (recordings and exports do not); while it is on, playback started outside the range starts at the range's "
                    "start. Punch and repeat turn each other off.",
                    Schema::properties ({ { "start", Schema::position() }, { "end", Schema::position() },
                                          { "enabled", Schema::boolean ("Punch on.") },
                                          { "repeat", Schema::boolean ("Playback repeats the range.") } }),
                    {}, Attribute::needsProject | Attribute::mutating, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        const auto& punch = state.document().punchRange;
                        auto beat = [&state] (double seconds) { return Units::ticksOfSeconds (seconds, state) / (double) MIDITiming::ticksPerBeat; };
                        const auto startSeconds = Units::position (c.params, "start", state);
                        const auto endSeconds = Units::position (c.params, "end", state);
                        const double start = startSeconds ? beat (*startSeconds) : punch.startBeat;
                        const double end = endSeconds ? beat (*endSeconds) : punch.endBeat;
                        if (end <= start)
                            throw ControlError::invalid ("end", "after 'start'");
                        const auto enabled = c.params.boolean ("enabled"), repeats = c.params.boolean ("repeat");
                        if (enabled.value_or (false) && repeats.value_or (false))
                            throw ControlError::invalid ("repeat", "off while 'enabled' is on");
                        state.setPunchRange (start, end);
                        state.setPunchEnabled (enabled.value_or (punch.enabled && ! repeats.value_or (false)));
                        if (repeats.has_value())
                            state.setRepeatEnabled (*repeats);
                        return subObject (subObject (StateSerializer::state (state, false), "project"), "punch");
                    } });

    registry.add ({ "transport.set_metronome",
                    juce::String::fromUTF8 ("Metronome on / off, volume (0-100 %) and timing offset (ms, -500\xe2\x80\xa6" "500)."),
                    Schema::properties ({ { "enabled", Schema::boolean ("Click on.") },
                                          { "volume", Schema::number ("0-100 %.") },
                                          { "offset_ms", Schema::number ("Timing offset in ms.") } }),
                    {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        auto& doc = state.document();
                        const auto volume = c.params.number ("volume");
                        const auto offset = c.params.number ("offset_ms");
                        const auto enabled = c.params.boolean ("enabled");
                        if (volume && (*volume < 0 || *volume > 100))
                            throw ControlError::invalid ("volume", "from 0 to 100");
                        if (offset && (*offset < -500 || *offset > 500))
                            throw ControlError::invalid ("offset_ms", "from -500 to 500");
                        if (offset)
                            doc.metronomeTimingOffsetMs = *offset;
                        if (volume)
                            state.setMetronomeVolume (*volume / 100.0);
                        if (enabled)
                            state.setMetronomeEnabled (*enabled);
                        state.engine().setMetronome (doc.metronomeEnabled, doc.metronomeTimingOffsetMs, doc.metronomeVolume);
                        state.sendChangeMessage();
                        return obj ({ { "enabled", doc.metronomeEnabled }, { "volume", std::round (doc.metronomeVolume * 100.0) },
                                      { "offsetMs", doc.metronomeTimingOffsetMs } });
                    } });

    registry.add ({ "transport.set_record_options",
                    "Recording and editing options: rollback (on, bars), MIDI record mode (overdub / replace), snap to grid, auto-scroll.",
                    Schema::properties ({ { "rollback", Schema::boolean ("Rollback recording on.") },
                                          { "rollback_bars", Schema::integer ("Bars to roll back.") },
                                          { "midi_record_mode", Schema::string ("overdub or replace.", { "overdub", "replace" }) },
                                          { "snap", Schema::boolean ("Snap to grid.") },
                                          { "auto_scroll", Schema::boolean ("Follow the playhead.") } }),
                    {}, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        notRecording (state);
                        if (auto bars = c.params.integer ("rollback_bars"))
                        {
                            if (*bars < ProjectState::minimumRollbackBars || *bars > ProjectState::maximumRollbackBars)
                                throw ControlError::invalid ("rollback_bars", "from " + juce::String (ProjectState::minimumRollbackBars)
                                                                                  + " to " + juce::String (ProjectState::maximumRollbackBars));
                            state.setRecordRollbackBars ((int) *bars);
                        }
                        if (auto mode = c.params.string ("midi_record_mode"))
                        {
                            if (*mode != "overdub" && *mode != "replace")
                                throw ControlError::invalid ("midi_record_mode", "overdub or replace");
                            state.setMIDIRecordMode (*mode == "replace" ? MIDIRecordMode::replace : MIDIRecordMode::overdub);
                        }
                        if (auto rollback = c.params.boolean ("rollback"))
                            state.setRecordRollbackEnabled (*rollback);
                        if (auto snap = c.params.boolean ("snap"))
                            state.setSnapToGrid (*snap);
                        if (auto follow = c.params.boolean ("auto_scroll"))
                            state.setAutoScrollEnabled (*follow);
                        return obj ({ { "rollback", state.recordRollbackEnabled() },
                                      { "rollbackBars", state.recordRollbackBars() },
                                      { "midiRecordMode", state.midiRecordMode() == MIDIRecordMode::replace ? "replace" : "overdub" },
                                      { "snap", state.snapToGrid() },
                                      { "autoScroll", state.autoScrollEnabled() } });
                    } });
}
} // namespace mydaw::control
