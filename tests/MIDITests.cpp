// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the MIDI model (phase 7): ticks and seconds, what an instrument
// track's clips play (MIDIPlaybackPlan), the chase before playing from a
// position, mute / solo through output routing, the piano roll's note and lane
// edits, writing MIDI files, the sustain pedal written into notes, drum maps,
// the notes of chord names, and a time range on MIDI clips.

#include "../Source/Models/Audibility.h"
#include "../Source/Models/ChordTones.h"
#include "../Source/Models/DrumMap.h"
#include "../Source/Models/NoteEditing.h"
#include "../Source/Audio/TransportLoop.h"
#include "../Source/Models/MIDIPlaybackPlan.h"
#include "../Source/Models/MIDIRecording.h"
#include "../Source/Models/StandardMIDIFile.h"
#include "../Source/Models/SustainConversion.h"
#include "../Source/Models/MIDITiming.h"

#include <array>
#include <iostream>

namespace
{
int failures = 0;

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

int statusOf (juce::uint32 m) { return (int) (m & 0xFF); }
int data1Of (juce::uint32 m) { return (int) (m >> 8 & 0x7F); }
int data2Of (juce::uint32 m) { return (int) (m >> 16 & 0x7F); }

void timing()
{
    using namespace mydaw;
    std::cout << "MIDITiming" << std::endl;
    check (TempoMap().seconds ((juce::int64) 960) == 0.5, "a beat at 120 BPM is 0.5 s");
    check (TempoMap().tick (0.5) == 960, "0.5 s at 120 BPM is 960 ticks");
    check (TempoMap().tick (1.0e300) == MIDITiming::maximumTicks, "huge times are clamped");
    MusicalMeter sixEight;
    sixEight.beatsPerBar = 6;
    sixEight.beatUnit = 8;
    check (MIDITiming::ticksPerBar (sixEight) == 6 * 480, "a 6/8 bar is six eighths");
}

void plan()
{
    using namespace mydaw;
    std::cout << "MIDIPlaybackPlan" << std::endl;
    TrackDocument track;
    track.kind = "instrument";
    MIDIClipDocument clip;
    clip.startTick = 960;            // beat 2
    clip.lengthTicks = 4 * 960;
    clip.contentOffsetTicks = 480;   // the clip shows its content from half a beat on
    MIDINote early;                  // before the visible part: not played
    early.startTick = 0;
    early.lengthTicks = 960;
    MIDINote a;                      // at the clip's start
    a.startTick = 480;
    a.lengthTicks = 480;
    a.pitch = 60;
    a.velocity = 90;
    MIDINote b = a;                  // the same key right after a: released first
    b.startTick = 960;
    b.pitch = 60;
    MIDINote longNote = a;           // cut at the clip's end
    longNote.startTick = 4000;
    longNote.lengthTicks = 10000;
    longNote.pitch = 64;
    longNote.channel = 2;
    MIDINote muted = a;
    muted.startTick = 1500;
    muted.isMuted = true;
    clip.notes = { early, a, b, longNote, muted };
    MIDIChannelEvent cc;
    cc.tick = 600;
    cc.status = 0xB0;
    cc.data1 = 7;
    cc.data2 = 100;
    clip.events = { cc };
    track.midiClips = { clip };

    const auto p = MIDIPlaybackPlan::make (track, TempoMap(), 48000.0);
    // a on, cc, a off / b on (off first), b off, long on, long off.
    check (p.messages.size() == 7, "seven messages, got " + juce::String ((int) p.messages.size()));
    if (p.messages.size() == 7)
    {
        check (p.frames[0] == 24000 && statusOf (p.messages[0]) == 0x90 && data2Of (p.messages[0]) == 90, "a starts at the clip's start");
        check (statusOf (p.messages[1]) == 0xB0 && data1Of (p.messages[1]) == 7, "the controller after it");
        check (p.frames[2] == p.frames[3] && statusOf (p.messages[2]) == 0x80 && statusOf (p.messages[3]) == 0x90,
               "a repeated key is released before it sounds again");
        const auto clipEndFrame = (juce::int64) ((960 + 4 * 960) / 960.0 * 0.5 * 48000.0);
        check (p.frames[6] == clipEndFrame && statusOf (p.messages[6]) == 0x82, "a long note ends at the clip's end");
        check ((p.messages[0] >> 24) == 3, "a note message has three bytes");
    }
    check (MIDIPlaybackPlan::pack (0xC0, 5, 0) >> 24 == 2, "a program change has two bytes");

    auto mutedClip = track;
    mutedClip.midiClips[0].isMuted = true;
    check (MIDIPlaybackPlan::make (mutedClip, TempoMap(), 48000.0).messages.empty(), "a muted clip plays nothing");
}

void chase()
{
    using namespace mydaw;
    std::cout << "MIDIPlaybackPlan.chase" << std::endl;
    MIDIPlaybackPlan p;
    auto add = [&p] (juce::int64 frame, int status, int d1, int d2)
    {
        p.frames.push_back (frame);
        p.messages.push_back (MIDIPlaybackPlan::pack (status, d1, d2));
    };
    add (0, 0xC1, 10, 0);     // program on channel 2
    add (10, 0xB0, 7, 80);    // volume
    add (20, 0xB0, 7, 90);    // volume again: the last counts
    add (30, 0xB0, 123, 0);   // all notes off: not state
    add (40, 0xE3, 0, 70);    // bend on channel 4, after the position
    add (5, 0xD0, 40, 0);     // pressure
    const auto messages = p.chase (35);
    check (messages.size() == 4, "program, controller, centred bend, pressure; got " + juce::String ((int) messages.size()));
    if (messages.size() == 4)
    {
        check (statusOf (messages[0]) == 0xC1 && data1Of (messages[0]) == 10, "the program first");
        check (statusOf (messages[1]) == 0xB0 && data2Of (messages[1]) == 90, "the last controller value");
        check (statusOf (messages[2]) == 0xE3 && data2Of (messages[2]) == 0x40, "a bend changed later starts centred");
        check (statusOf (messages[3]) == 0xD0, "pressure last");
    }
}

void repeating()
{
    using namespace mydaw;
    std::cout << "TransportLoop" << std::endl;
    TransportLoop loop;
    check (! loop.isRepeating() && loop.position (-500) == -500 && loop.position (juce::int64 (1) << 50) == juce::int64 (1) << 50, "nothing repeated: the clock itself");
    loop.start = 1000;
    loop.end = 3000;
    check (loop.position (-10) == -10 && loop.position (2999) == 2999 && loop.position (3000) == 1000 && loop.position (4999) == 2999
               && loop.position (5000) == 1000, "it turns back at the end, each time");
    check (loop.framesLeft (loop.position (4990)) == 10 && ! loop.hasReturned (2999) && loop.hasReturned (3000), "frames left before the next turn");
    loop.offset = 2000;   // after one return, as counted when the range changes
    check (loop.position (3000) == 1000 && loop.position (4999) == 2999 && loop.position (5000) == 1000, "the same places with an offset");
    check (std::abs (loop.position (3.25, 1000.0) - 1.25) < 1.0e-9, "and in seconds");

    // At the turn: the state before the start, and what only the range moved at rest.
    MIDIPlaybackPlan p;
    auto add = [&p] (juce::int64 frame, int status, int d1, int d2)
    {
        p.frames.push_back (frame);
        p.messages.push_back (MIDIPlaybackPlan::pack (status, d1, d2));
    };
    add (500, 0xB0, 1, 40);
    add (1500, 0xB0, 1, 90);     // known before: as it was
    add (1600, 0xB0, 64, 127);   // only in the range: at rest
    add (1700, 0xB0, 11, 30);
    add (1800, 0xB2, 7, 20);     // no value to rest at
    add (3500, 0xB0, 67, 127);   // after the range
    const auto messages = p.returnMessages (1000, 3000);
    check (messages == std::vector<juce::uint32> { MIDIPlaybackPlan::pack (0xB0, 11, 127), MIDIPlaybackPlan::pack (0xB0, 64, 0), MIDIPlaybackPlan::pack (0xB0, 1, 40) },
           "pedal and expression at rest, modulation as before, got " + juce::String ((int) messages.size()));
}

mydaw::TrackDocument track (const char* id, const char* kind)
{
    mydaw::TrackDocument t;
    t.id = id;
    t.kind = kind;
    return t;
}

void routing()
{
    using namespace mydaw;
    std::cout << "Audibility (routing)" << std::endl;
    ProjectDocument doc;
    auto inst = track ("inst", "instrument");
    auto out = track ("out", "instrumentOutput");
    out.parentTrackID = juce::String ("inst");
    out.outputDestinationID = juce::String ("inst");
    auto bus = track ("bus", "bus");
    auto audio = track ("audio", "audio");
    audio.outputDestinationID = juce::String ("bus");
    auto other = track ("other", "audio");
    doc.tracks = { inst, out, bus, audio, other };

    // A soloed output channel keeps its instrument track open, whose own
    // sound stays silent.
    doc.tracks[1].isSoloed = true;
    auto heard = Audibility::of (doc);
    check (heard.tracks.count ("inst") == 1 && heard.tracks.count ("out") == 1, "solo of an output: it and its destination");
    check (heard.silentInstrumentMains == std::set<juce::String> { "inst" }, "the instrument's main output is silent");
    check (heard.tracks.count ("other") == 0, "the others are not heard");
    doc.tracks[1].isSoloed = false;

    // Soloing the instrument track solos its outputs too, its main output sounds.
    doc.tracks[0].isSoloed = true;
    heard = Audibility::of (doc);
    check (heard.tracks.count ("out") == 1 && heard.silentInstrumentMains.empty(), "instrument solo: all its outputs");
    doc.tracks[0].isSoloed = false;

    // A soloed bus keeps the channels sending to it.
    doc.tracks[2].isSoloed = true;
    heard = Audibility::of (doc);
    check (heard.dryTracks.count ("audio") == 1 && heard.dryTracks.count ("other") == 0, "bus solo: its sources");
    doc.tracks[2].isSoloed = false;

    // Muting the instrument mutes its outputs.
    doc.tracks[0].isMuted = true;
    heard = Audibility::of (doc);
    check (heard.tracks.count ("out") == 0, "instrument mute: its outputs too");
}
} // namespace

/** Returns the number of failures. */
void recording()
{
    using namespace mydaw;
    std::cout << "MIDIRecordingTake" << std::endl;
    const TempoMap map;   // a beat is 0.5 s, a 4/4 bar 2 s
    TrackDocument track;
    MIDIClipDocument old;
    old.id = "old";
    old.startTick = 0;
    old.lengthTicks = 8 * 960;
    MIDINote kept, replaced;
    kept.startTick = 0;
    replaced.startTick = 4 * 960;   // bar 2, inside the recorded range
    old.notes = { kept, replaced };
    MIDIClipDocument take;
    take.id = "take";
    take.startTick = 4 * 960;
    take.lengthTicks = 4 * 960;
    track.midiClips = { old, take };

    MIDIRecordingTake recording ("track", "take", map);
    auto& clip = track.midiClips[1];
    recording.receive (clip, 0x90 | 62u << 8 | 100u << 16, 1.0, 2.0, 100.0);   // before the range: ignored
    recording.receive (clip, 0x90 | 60u << 8 | 100u << 16, 2.5, 2.0, 100.0);   // beat 2 of bar 2
    check (clip.notes.size() == 1 && clip.notes[0].startTick == 960, "a key is a note from its position in the clip");
    recording.grow (clip, 6.5);
    check (clip.notes[0].lengthTicks == 8 * 960, "a held note grows to the playhead");
    check (clip.lengthTicks == 3 * 4 * 960, "the clip stays a bar past the playhead");
    recording.receive (clip, 0x80 | 60u << 8, 3.0, 2.0, 100.0);
    check (clip.notes[0].lengthTicks == 960, "the release ends the note");
    check (MIDIRecordingTake::finish (track, "take", map, MIDIRecordMode::replace, 2.0, 4.0),
           "a take with notes is kept");
    check (track.midiClips[1].lengthTicks == 4 * 960, "the clip ends on the bar after its last note");
    check (track.midiClips[0].notes.size() == 1 && track.midiClips[0].notes[0].startTick == 0,
           "replace removes older notes in the recorded range only");

    MIDIRecordingTake empty ("track", "take", map);
    track.midiClips[1].notes.clear();
    check (! MIDIRecordingTake::finish (track, "take", map, MIDIRecordMode::overdub, 2.0, 4.0)
               && track.midiClips.size() == 1,
           "an empty take is removed");
}

void standardMIDIFile()
{
    using namespace mydaw;
    std::cout << "StandardMIDIFile" << std::endl;
    const unsigned char bytes[] = {
        'M', 'T', 'h', 'd', 0, 0, 0, 6, 0, 1, 0, 2, 0x01, 0xE0,                    // format 1, 2 tracks, 480 per quarter
        'M', 'T', 'r', 'k', 0, 0, 0, 19,
        0, 0xFF, 0x51, 3, 0x07, 0xA1, 0x20,                                          // 120 BPM
        0, 0xFF, 0x58, 4, 3, 2, 24, 8,                                               // 3/4
        0, 0xFF, 0x2F, 0,
        'M', 'T', 'r', 'k', 0, 0, 0, 21,
        0, 0xFF, 0x03, 4, 'B', 'a', 's', 's',
        0, 0x90, 60, 100,
        0x83, 0x60, 0x80, 60, 64,                                                    // a quarter later
        0, 0xFF, 0x2F, 0 };
    juce::String error;
    const auto file = StandardMIDIFile::read (juce::MemoryBlock (bytes, sizeof (bytes)), error);
    check (file.has_value(), "a small format 1 file reads: " + error);
    if (! file.has_value())
        return;
    check (file->tempo().has_value() && std::abs (*file->tempo() - 120.0) < 1.0e-9, "the tempo is read");
    check (file->meter().has_value() && file->meter()->beatsPerBar == 3 && file->meter()->beatUnit == 4, "the meter is read");
    const StandardMIDIFile::Track* bass = nullptr;
    for (const auto& t : file->tracks)
        if (t.name.value_or ("") == "Bass")
            bass = &t;
    check (bass != nullptr && bass->notes.size() == 1, "the named track has its note");
    if (bass != nullptr && ! bass->notes.empty())
        check (bass->notes[0].pitch == 60 && bass->notes[0].startTick == 0 && bass->notes[0].lengthTicks == 960,
               "file ticks become 960 per quarter");

    juce::String damaged;
    check (! StandardMIDIFile::read (juce::MemoryBlock ("RIFF", 4), damaged).has_value() && damaged.isNotEmpty(),
           "a file that is no SMF is refused with a reason");
}

mydaw::MIDINote note (juce::int64 start, juce::int64 length, int pitch = 60)
{
    mydaw::MIDINote n;
    n.startTick = start;
    n.lengthTicks = length;
    n.pitch = pitch;
    return n;
}

void noteEditing()
{
    using namespace mydaw;
    using namespace mydaw::NoteEditing;
    std::cout << "NoteEditing" << std::endl;

    check (gridTicks (16, false) == 240 && gridTicks (4, false) == 960 && gridTicks (8, true) == 320,
           "grid steps: a sixteenth is 240 ticks, an eighth triplet 320");
    check (TempoMap().nearestGridLine (130, 240) == 240 && TempoMap().nearestGridLine (110, 240) == 0 && TempoMap().gridLineAtOrBefore (470, 240) == 240,
           "steps round to the nearest and floor to the previous");

    // Same pitch: the first overlaps the second (cut), two start together (shorter removed).
    std::vector<MIDINote> notes { note (0, 960), note (480, 960), note (480, 240), note (0, 2000, 62) };
    const auto fixes = overlapFixes (notes);
    check (fixes.lengths.size() == 1 && fixes.lengths.count (0) == 1 && fixes.lengths.at (0) == 480,
           "an overlapping note ends where the next one starts");
    check (fixes.removed.size() == 1 && fixes.removed.count (2) == 1, "of two starting together the shorter goes");
    auto otherChannel = note (480, 960);
    otherChannel.channel = 1;
    check (overlapFixes ({ note (0, 960), otherChannel }).lengths.empty(), "another channel does not overlap");

    MIDIClipDocument clip;
    clip.startTick = 960;
    clip.lengthTicks = 3840;
    clip.contentOffsetTicks = 0;
    clip.notes = { note (130, 200), note (500, 100), note (230, 20) };
    quantize (clip, { 0 }, 240, TempoMap(), true, false, false);
    check (clip.notes[0].startTick == 240 - 960 + 960 && clip.notes[0].lengthTicks == 90,
           "a start moves to the grid, its end stays");
    quantize (clip, { 1 }, 240, TempoMap(), false, false, true);
    check (clip.notes[1].startTick == 480 && clip.notes[1].lengthTicks == 100, "keeping the length moves the whole note");
    quantize (clip, { 2 }, 240, TempoMap(), true, true, false);
    check (clip.notes[2].startTick == 240 && clip.notes[2].lengthTicks == 240, "a note squeezed to nothing keeps one step");

    const std::vector<MIDINote> before { note (0, 10), note (0, 10), note (20, 10) };
    const std::vector<MIDINote> after { note (0, 10), note (20, 10), note (40, 10) };
    const auto changed = changedNotes (before, after);
    check (changed.size() == 1 && changed[0].startTick == 40, "only added or changed notes count");

    MIDIClipDocument fit;
    fit.startTick = 3840;
    fit.lengthTicks = 3840;
    fit.contentOffsetTicks = 0;
    fitClip (fit, { note (-100, 50), note (3700, 100) }, TempoMap());
    check (fit.startTick == 0 && fit.contentOffsetTicks == -3840 && fit.lengthTicks == 7680,
           "the clip widens to the bar before a note before it");
    MIDIClipDocument longer;
    longer.startTick = 0;
    longer.lengthTicks = 3840;
    fitClip (longer, { note (3800, 100) }, TempoMap());
    check (longer.startTick == 0 && longer.lengthTicks == 7680, "and to the bar after a note past its end");

    const auto bend = laneEvent (Lane::pitchBend, 10, 16383, 2);
    check (bend.has_value() && bend->status == 0xE2 && bend->data1 == 0x7F && bend->data2 == 0x7F
               && laneValue (Lane::pitchBend, *bend) == 16383 && laneShows (Lane::pitchBend, *bend),
           "a pitch bend event round-trips its 14-bit value");
    const auto modulation = laneEvent (controlLane (1), 0, 200, 0);
    check (modulation.has_value() && modulation->data1 == 1 && modulation->data2 == 127
               && ! laneShows (Lane::aftertouch, *modulation),
           "modulation is CC1, clamped to 127");
    const auto pressure = laneEvent (Lane::aftertouch, 0, 64, 0);
    check (pressure.has_value() && pressure->status == 0xD0 && laneValue (Lane::aftertouch, *pressure) == 64,
           "aftertouch is channel pressure");
    MIDIChannelEvent volume;
    volume.status = 0xB0;
    volume.data1 = 7;
    check (! laneShows (controlLane (1), volume) && ! laneEvent (Lane::velocity, 0, 1, 0).has_value()
               && laneRestingValue (Lane::pitchBend) == 8192,
           "other controllers are not on the modulation lane; velocity makes no events");
}

mydaw::MIDIChannelEvent control (juce::int64 tick, int number, int value, int channel = 0)
{
    mydaw::MIDIChannelEvent e;
    e.tick = tick;
    e.status = 0xB0 | channel;
    e.data1 = number;
    e.data2 = value;
    return e;
}

mydaw::MIDIClipDocument midiClip (juce::int64 start, juce::int64 length)
{
    mydaw::MIDIClipDocument clip;
    clip.id = juce::Uuid().toDashedString();
    clip.startTick = start;
    clip.lengthTicks = length;
    clip.contentOffsetTicks = 0;
    return clip;
}

/** Quantize strength, legato, duplicate and velocities in proportion. */
void noteTools()
{
    using namespace mydaw;
    using namespace mydaw::NoteEditing;
    std::cout << "Note tools" << std::endl;

    auto clip = midiClip (0, 3840);
    clip.notes = { note (100, 200), note (100, 200) };
    quantize (clip, { 0 }, 240, TempoMap(), true, false, false, 50);
    check (clip.notes[0].startTick == 50 && clip.notes[0].lengthTicks == 250, "half strength goes half way, the end stays");
    quantize (clip, { 1 }, 240, TempoMap(), false, false, true, 25);
    check (clip.notes[1].startTick == 75 && clip.notes[1].lengthTicks == 200, "a quarter of the way keeping the length");

    clip.notes = { note (0, 100, 60), note (30, 100, 64), note (960, 2000, 62), note (1920, 300, 65) };
    clip.notes[0].startTick = 500;
    auto swung = clip;
    quantize (swung, { 0 }, 480, TempoMap(), false, false, true, 100, 33);
    check (swung.notes[0].startTick == 640, "with swing the off-beat eighth goes to the triplet");
    clip.notes[0].startTick = 0;
    legato (clip, { 0, 1, 2, 3 });
    check (clip.notes[0].lengthTicks == 960 && clip.notes[1].lengthTicks == 930 && clip.notes[2].lengthTicks == 960
               && clip.notes[3].lengthTicks == 300,
           "legato: a spread chord ends together at the next note, the last note keeps its length");
    clip.notes = { note (0, 100, 60), note (30, 100, 64), note (960, 100, 62) };
    legato (clip, { 0, 1 });
    check (clip.notes[0].lengthTicks == 960 && clip.notes[1].lengthTicks == 930 && clip.notes[2].lengthTicks == 100,
           "one selected chord goes to the clip's next note");

    check (duplicateOffset (0, 3500, TempoMap(), 240) == 3840 && duplicateOffset (0, 7000, TempoMap(), 240) == 7680,
           "a pattern whose last note ends early repeats by beats or bars");
    check (duplicateOffset (960, 1900, TempoMap(), 240) == 960 && duplicateOffset (0, 200, TempoMap(), 240) == 240
               && duplicateOffset (950, 1930, TempoMap(), 240) == 960,
           "short ones by the grid, with a little play around the lines");

    const auto louder = scaledVelocities ({ { 0, 100 }, { 1, 50 }, { 2, 10 } }, 1, 25);
    check (louder.at (1) == 75 && louder.at (0) == 127 && louder.at (2) == 15, "velocities change in proportion, up to 127");
    const auto softest = scaledVelocities ({ { 0, 100 }, { 1, 50 } }, 0, -200);
    check (softest.at (0) == 1 && softest.at (1) == 1, "and down to 1");
}

/** The lanes under the notes. */
void lanes()
{
    using namespace mydaw;
    using namespace mydaw::NoteEditing;
    std::cout << "Lanes" << std::endl;
    const auto sustain = controlLane (64), volumeLane = controlLane (7), pan = controlLane (10);

    check (controlNumberText (sustain) == "CC 064" && laneID (sustain) == "cc64" && laneID (Lane::pitchBend) == "pitchBend"
               && ! controlNumber (Lane::velocity).has_value(),
           "lane names and IDs");
    check (laneIsSwitch (sustain) && laneIsSwitch (controlLane (69)) && ! laneIsSwitch (controlLane (84)) && ! laneIsSwitch (Lane::aftertouch),
           "CC 64-69 are switches");
    check (defaultLanes().count (sustain) == 1 && allLanes().size() == 32
               && std::set<Lane> (allLanes().begin(), allLanes().end()).size() == allLanes().size(),
           "the sustain has a tab from the start; every lane is offered once");

    auto clip = midiClip (1920, 1920);
    clip.contentOffsetTicks = 960;
    clip.events = { control (0, 7, 100), control (960, 10, 64), control (1000, 91, 1), control (2880, 64, 127), control (1000, 121, 0) };
    check (usedLanes ({ clip }) == std::set<Lane> { pan, controlLane (91) }, "used lanes: the visible part only, no channel mode messages");
    check (laneTabs ({ controlLane (91), pan, Lane::velocity, controlLane (3) })
               == std::vector<Lane> { Lane::velocity, pan, controlLane (3), controlLane (91) },
           "tabs in the dialog's order, unnamed controls last");
    const auto hiddenBefore = hiddenLaneEvents (volumeLane, clip), hiddenAfter = hiddenLaneEvents (sustain, clip);
    check (laneEvents (volumeLane, clip).empty() && hiddenBefore.first.size() == 1 && hiddenBefore.second.empty()
               && hiddenAfter.first.empty() && hiddenAfter.second.size() == 1 && hiddenAfter.second[0].first == 3,
           "events before and behind the clip are told apart");

    // A pedal's line is on and off, with events only at the changes.
    auto line = lineInLane (sustain, {}, 0, { 0, 0 }, { 960, 127 }, 30, false);
    check (line.size() == 2 && line[0].data2 == 0 && line[1].data2 == 127 && line[1].tick >= 480 && line[1].tick <= 510, "a pedal line switches once");
    line = lineInLane (sustain, { control (0, 64, 127) }, 0, { 480, 127 }, { 960, 127 }, 30, false);
    check (line.size() == 1, "a line at the value it already has adds nothing");
    line = lineInLane (sustain, {}, 0, { 480, 90 }, { 480, 90 }, 30, true);
    check (line.size() == 1 && line[0].data2 == 90, "half pedal with Alt");
    line = lineInLane (volumeLane, { control (100, 7, 5), control (100, 10, 6), control (100, 7, 7, 3) }, 0, { 0, 0 }, { 300, 100 }, 30, false);
    check (line.size() == 13 && laneShows (pan, line[4]), "a line replaces its lane and channel only");
    check (line.back().tick == 300 && line.back().data2 == 100, "and ends at the pointer");

    clip = midiClip (0, 3840);
    clip.events = { control (0, 7, 10), control (480, 7, 20), control (960, 7, 30), control (960, 10, 1), control (1920, 7, 40) };
    const auto start = clip.events;
    auto moved = moveLanePoints (clip, volumeLane, start, { 1 }, 480);
    check (clip.events.size() == 4 && moved.size() == 1 && clip.events[(size_t) *moved.begin()].data2 == 20
               && clip.events[(size_t) *moved.begin()].tick == 960,
           "a point replaces the one it lands on, not another lane's");
    moved = moveLanePoints (clip, volumeLane, start, { 1 }, 720);
    check (clip.events.size() == 5 && clip.events[(size_t) *moved.begin()].tick == 1200, "one it only jumps over stays");
    moved = moveLanePoints (clip, volumeLane, start, { 0, 1 }, -5000);
    check (sameEvents (clip.events, start), "the first point stops at the clip's start");
    moved = moveLanePoints (clip, volumeLane, start, { 2, 4 }, 50000);
    check (moved.size() == 2 && clip.events.back().tick < 3840 && clip.events.size() == 5, "the last one inside its end");
    moveLanePoints (clip, volumeLane, start, { 1 }, 0);
    check (sameEvents (clip.events, start), "dragged back, all is as before");
    changeLanePoints (clip, volumeLane, start, { 0, 4 }, 100);
    check (clip.events[0].data2 == 110 && clip.events[4].data2 == 127 && clip.events[1].data2 == 20, "values change by the same amount, up to 127");
}

void writtenMIDIFile()
{
    using namespace mydaw;
    std::cout << "MIDI file writing" << std::endl;
    auto clip = midiClip (3840, 1920);
    clip.contentOffsetTicks = 480;
    clip.notes = { note (480, 240, 60), note (2000, 5000, 62), note (0, 100, 64), note (960, 100, 65) };
    clip.notes[3].isMuted = true;
    MIDIChannelEvent bend;
    bend.tick = 1000;
    bend.status = 0xE0;
    bend.data1 = 0;
    bend.data2 = 0x50;
    MIDIChannelEvent pressure;
    pressure.tick = 1100;
    pressure.status = 0xD0;
    pressure.data1 = 77;
    clip.events = { control (480, 64, 127), bend, pressure, control (5000, 7, 1) };
    for (const int format : { 0, 1 })
    {
        StandardMIDIFile::OutputTrack track;
        track.name = juce::String::fromUTF8 ("\xe3\x83\x99\xe3\x83\xbc\xe3\x82\xb9");
        track.add (clip, 0);
        juce::String error;
        const auto file = StandardMIDIFile::read (StandardMIDIFile::write (track, format, TempoMap (93.5, { 6, 8 })), error);
        check (file.has_value() && file->tracks.size() == 1 && file->format == format, "a written file reads again: " + error);
        if (! file.has_value() || file->tracks.empty())
            continue;
        const auto& t = file->tracks[0];
        check (t.name == std::optional<juce::String> (track.name), "with the track's name");
        check (std::abs (file->tempo().value_or (0) - 93.5) < 0.001 && file->meter().has_value() && file->meter()->beatsPerBar == 6 && file->meter()->beatUnit == 8,
               "the tempo and the meter");
        check (track.noteCount == 2 && t.notes.size() == 2 && t.notes[0].startTick == 3840 && t.notes[0].lengthTicks == 240
                   && t.notes[1].startTick == 3840 + 1520 && t.notes[1].lengthTicks == 400,
               "the notes heard, cut at the clip's end");
        check (t.events.size() == 3 && t.events[0].data1 == 64 && t.events[0].tick == 3840 && t.events[1].data2 == 0x50 && t.events[2].data1 == 77,
               "and the controls in the clip");
    }
    check (StandardMIDIFile::fileName (3, juce::String ("Drums"), "Kick") == "3_Drums_Kick.mid"
               && StandardMIDIFile::fileName (12, std::nullopt, "A/B:C") == "12_NoFolder_A-B-C.mid",
           "file names");
}

/** What is heard of a track with its pedal, as key, start and end: worked out
    message by message, unlike SustainConversion. */
std::vector<std::array<juce::int64, 3>> heard (const mydaw::TrackDocument& track)
{
    using namespace mydaw;
    struct Message { juce::int64 tick; int order, channel, key, value; };
    std::vector<Message> messages;
    for (const auto& clip : track.midiClips)
    {
        for (const auto& n : clip.notes)
        {
            const auto on = NoteEditing::timelineTick (clip, n.startTick);
            messages.push_back ({ on, 2, n.channel, n.pitch, 1 });
            messages.push_back ({ std::min (on + n.lengthTicks, NoteEditing::endTick (clip)), 0, n.channel, n.pitch, 0 });
        }
        for (const auto& e : clip.events)
            if (e.data1 == 64)
                messages.push_back ({ NoteEditing::timelineTick (clip, e.tick), 1, e.status & 0x0F, -1, e.data2 });
    }
    std::stable_sort (messages.begin(), messages.end(), [] (const auto& a, const auto& b)
                      { return a.tick != b.tick ? a.tick < b.tick : a.order < b.order; });
    std::vector<std::array<juce::int64, 3>> result;
    std::map<int, juce::int64> sounding;
    std::set<int> keysDown;
    bool pedal[16] = {};
    auto stop = [&] (int key, juce::int64 tick)
    {
        if (auto it = sounding.find (key); it != sounding.end())
        {
            result.push_back ({ key, it->second, tick });
            sounding.erase (it);
        }
    };
    for (const auto& m : messages)
    {
        const int key = m.channel << 7 | m.key;
        if (m.order == 1)
        {
            pedal[m.channel] = m.value >= 64;
            if (! pedal[m.channel])
                for (int k = m.channel << 7; k < (m.channel + 1) << 7; ++k)
                    if (keysDown.count (k) == 0)
                        stop (k, m.tick);
        }
        else if (m.order == 2)
        {
            stop (key, m.tick);
            sounding[key] = m.tick;
            keysDown.insert (key);
        }
        else
        {
            keysDown.erase (key);
            if (! pedal[m.channel])
                stop (key, m.tick);
        }
    }
    for (const auto& [key, start] : std::map<int, juce::int64> (sounding))
        stop (key, -1);
    std::sort (result.begin(), result.end());
    return result;
}

void sustainToNotes()
{
    using namespace mydaw;
    std::cout << "Sustain to notes" << std::endl;
    const juce::int64 bar = 3840;
    auto trackWith = [] (std::vector<MIDIClipDocument> clips)
    {
        TrackDocument track;
        track.id = "track";
        track.kind = "instrument";
        track.midiClips = std::move (clips);
        return track;
    };
    auto convert = [] (const TrackDocument& track, const std::set<juce::String>& ids)
    { return SustainConversion::make ({ track }, { { track.id, ids } }, TempoMap()); };

    auto clip = midiClip (0, bar);
    clip.notes = { note (0, 480), note (960, 100), note (100, 100, 64) };
    clip.events = { control (10, 64, 127), control (1500, 64, 0), control (20, 7, 90) };
    auto result = convert (trackWith ({ clip }), { clip.id });
    check (result.has_value() && result->changes.size() == 1 && result->noteCount == 3 && result->longPresses.empty(), "notes held by the pedal are found");
    if (result.has_value() && ! result->changes.empty())
    {
        const auto& change = result->changes[0];
        check (change.notes[0].lengthTicks == 960 && change.notes[1].lengthTicks == 540 && change.notes[2].lengthTicks == 1400,
               "they last to the release, or to the same key");
        check (change.events.size() == 1 && change.events[0].data1 == 7 && change.lengthTicks == bar, "the pedal goes, other controls stay");
    }

    // Released in the next clip, inside two bars: the clip grows to it.
    clip = midiClip (0, bar);
    clip.notes = { note (3000, 100) };
    clip.events = { control (2900, 64, 100) };
    auto next = midiClip (bar, 4 * bar);
    next.events = { control (500, 64, 0) };
    result = convert (trackWith ({ clip, next }), { clip.id, next.id });
    check (result.has_value() && result->grownClipCount == 1 && result->longPresses.empty() && ! result->changes.empty()
               && result->changes[0].lengthTicks == bar + 500 && result->changes[0].notes[0].lengthTicks == bar + 500 - 3000,
           "the clip grows to a release after it");
    next.events = { control (3 * bar, 64, 0) };
    result = convert (trackWith ({ clip, next }), { clip.id, next.id });
    check (result.has_value() && result->longPresses.size() == 1 && result->longPresses[0].endTick == std::optional<juce::int64> (4 * bar),
           "a release later than two bars after the clip is asked about");
    result = convert (trackWith ({ clip }), { clip.id });
    check (result.has_value() && result->longPresses.size() == 1 && ! result->longPresses[0].endTick.has_value() && ! result->changes.empty()
               && result->changes[0].notes[0].lengthTicks == bar - 3000,
           "one never released goes to the clip's end");
    auto longClip = midiClip (0, 8 * bar);
    longClip.notes = { note (0, 100) };
    longClip.events = { control (50, 64, 127), control (7 * bar, 64, 0) };
    result = convert (trackWith ({ longClip }), { longClip.id });
    check (result.has_value() && result->longPresses.empty() && result->changes[0].notes[0].lengthTicks == 7 * bar, "a long press inside the clip is not");
    longClip.events.clear();
    check (! convert (trackWith ({ longClip }), { longClip.id }).has_value(), "without a pedal there is nothing to do");

    // The track sounds the same before and after, whatever is played.
    juce::Random random (20261230);
    int differences = 0, heldRounds = 0;
    for (int round = 0; round < 3000; ++round)
    {
        std::vector<MIDIClipDocument> clips;
        std::set<juce::String> ids;
        for (int c = 0; c < 2; ++c)
        {
            auto played = midiClip (c * bar, bar);
            for (int pitch = 60; pitch < 64; ++pitch)
                for (juce::int64 tick = random.nextInt (900); tick < bar - 20;)
                {
                    auto n = note (tick, 10 + random.nextInt (800), pitch);
                    n.channel = pitch == 63 ? 1 : 0;
                    n.lengthTicks = std::min (n.lengthTicks, bar - tick);
                    played.notes.push_back (n);
                    tick += n.lengthTicks + random.nextInt (900);
                }
            for (int i = random.nextInt (6); i > 0; --i)
                played.events.push_back (control (random.nextInt ((int) bar), 64, random.nextInt (128), random.nextInt (2)));
            if (c == 1)
                for (const int channel : { 0, 1 })
                    played.events.push_back (control (bar - 1, 64, 0, channel));
            std::stable_sort (played.events.begin(), played.events.end(), [] (const auto& a, const auto& b) { return a.tick < b.tick; });
            ids.insert (played.id);
            clips.push_back (played);
        }
        auto track = trackWith (clips);
        const auto before = heard (track);
        if (const auto converted = convert (track, ids))
        {
            if (converted->noteCount > 0)
                ++heldRounds;
            for (const auto& change : converted->changes)
                for (auto& c : track.midiClips)
                    if (c.id == change.clipID)
                    {
                        c.notes = change.notes;
                        c.events = change.events;
                        c.lengthTicks = change.lengthTicks;
                        check (change.events.empty(), "no pedal is left");
                    }
        }
        if (heard (track) != before)
            ++differences;
    }
    check (heldRounds > 2000, "most of them use the pedal: " + juce::String (heldRounds));
    check (differences == 0, "3000 random performances sound the same: " + juce::String (differences) + " differ");
}

void drumMaps()
{
    using namespace mydaw;
    std::cout << "DrumMap" << std::endl;
    const juce::String json = R"({
        "subtype": "Kit1", "manufacturer": "Abcd",
        "drums": [
            { "id": "kick", "name": "Kick", "hits": [ { "note": 36, "name": "Center" }, { "note": 35, "name": "Off" } ] },
            { "id": "snare", "name": "Snare", "hits": [
                { "note": 38, "name": "Center" }, { "note": 40, "name": "Same", "isVariation": false },
                { "note": 37, "name": "Rim" } ] },
            { "id": "hat", "name": "HiHat", "hits": [ { "note": 42, "name": "Closed" }, { "note": 46, "name": "Open" } ] }
        ],
        "outputBusPanAddresses": [ 100, 101 ],
        "unknownKey": true
    })";
    juce::String error;
    const auto map = DrumMap::parse (json, error);
    check (map.has_value(), "a drum map reads: " + error);
    if (! map.has_value())
        return;
    check (map->drums.size() == 3 && map->drums[1].hits.size() == 3 && ! map->drums[1].hits[1].isVariation
               && map->outputBusPanAddresses.size() == 2,
           "drums, hits, isVariation and pan addresses are read");
    juce::String bad;
    check (! DrumMap::parse (R"({ "subtype": "Kit1" })", bad).has_value() && bad.isNotEmpty(), "a map without drums is refused");

    check (DrumMap::fourCC ("MyDA") == 0x4d794441 && DrumMap::fourCC ("abc") == 0, "four-character codes");
    check (DrumMap::juceVST3ClassID (0x41626364, 0x4b697431) == "ABCDEF019182FAEB416263644B697431",
           "JUCE's VST3 class ID is made from the manufacturer and plug-in codes");

    TrackPluginDescriptor au;
    au.componentSubType = DrumMap::fourCC ("Kit1");
    au.componentManufacturer = DrumMap::fourCC ("Abcd");
    check (map->matches (au), "an Audio Unit with the codes matches");
    TrackPluginDescriptor vst3;
    vst3.kind = "VST3";
    vst3.pluginUID = juce::String ("abcdef019182faeb416263644b697431");
    check (map->matches (vst3), "a JUCE VST3 built from the same codes matches");
    TrackPluginDescriptor other;
    other.kind = "VST3";
    other.pluginUID = juce::String ("0123456789ABCDEF0123456789ABCDEF");
    check (! map->matches (other), "another VST3 does not");
    auto named = *map;
    named.vst3ClassID = juce::String ("{01234567-89AB-CDEF-0123-456789ABCDEF}");
    check (named.matches (other), "the vst3ClassID key names any VST3 class");
    std::vector<DrumMap> maps { *map };
    check (DrumMap::find (maps, au) == &maps[0] && DrumMap::find (maps, other) == nullptr, "find picks the matching map");

    const auto others = DrumRollLayout::otherPitchesOf ({ 36, 60, 38, 72 }, map->drums);
    check (others == std::vector<int> { 72, 60 }, "pitches outside the kit, highest first");
    auto noteName = [] (int pitch) { return juce::String (pitch); };
    DrumRollLayout layout (map->drums, {}, others, "Other", noteName);
    check (layout.groups.size() == 4 && layout.rows.size() == 9, "one row per hit, plus the others");
    check (layout.rowOfPitch (36) == 0 && layout.rowOfPitch (37) == 4 && layout.rowOfPitch (60) == 8,
           "rows follow the map's order");
    check (layout.fullName (42).value_or ("") == "HiHat Closed" && layout.hitName (60).value_or ("") == "60",
           "full names join drum and hit");
    check (layout.variation (38, 1) == std::optional<int> (37), "the next variation skips a hit that is none");
    check (! layout.variation (37, 1).has_value(), "the drum's end has no variation");
    check (layout.variation (37, 1, true) == std::optional<int> (42), "crossing drums leads to the next drum's first");
    check (layout.variation (38, -1, true) == std::optional<int> (35), "and backwards to the previous drum's last");
    check (! layout.variation (60, 1, true).has_value(), "a pitch outside the kit has none");

    DrumRollLayout folded (map->drums, { "snare" }, {}, "Other", noteName);
    check (folded.groups.size() == 3 && folded.rows.size() == 5 && folded.groups[1].isFolded
               && folded.rowOfPitch (37) == 2 && folded.rowOfPitch (40) == 2 && folded.rows[2].pitch == 38,
           "a folded drum is one row holding all its notes");
}

/** The chord track's names as notes (the Mac's table). */
void chordTones()
{
    using namespace mydaw;
    std::cout << "ChordTones" << std::endl;
    const std::pair<const char*, const char*> table[] = {
        { "C", "0 4 7" }, { "Cm", "0 3 7" }, { "C-", "0 3 7" }, { "Cmin7", "0 3 7 10" }, { "C7", "0 4 7 10" }, { "Cmaj7", "0 4 7 11" },
        { "CM7", "0 4 7 11" }, { "C△7", "0 4 7 11" }, { "CΔ", "0 4 7 11" }, { "Cm7", "0 3 7 10" }, { "Cmi7", "0 3 7 10" }, { "CmM7", "0 3 7 11" },
        { "Cm(maj7)", "0 3 7 11" }, { "Cm7b5", "0 3 6 10" }, { "Cm7-5", "0 3 6 10" }, { "Cm7(b5)", "0 3 6 10" }, { "Cø", "0 3 6 10" },
        { "Cø7", "0 3 6 10" }, { "Cdim", "0 3 6" }, { "Cdim7", "0 3 6 9" }, { "C°7", "0 3 6 9" }, { "Co7", "0 3 6 9" }, { "Caug", "0 4 8" },
        { "C+", "0 4 8" }, { "C+7", "0 4 8 10" }, { "Caug7", "0 4 8 10" }, { "C7#5", "0 4 8 10" }, { "Csus4", "0 5 7" }, { "Csus2", "0 2 7" },
        { "Csus", "0 5 7" }, { "C7sus4", "0 5 7 10" }, { "C9sus4", "0 2 5 7 10" }, { "C6", "0 4 7 9" }, { "Cm6", "0 3 7 9" }, { "C69", "0 2 4 7 9" },
        { "C6/9", "0 2 4 7 9" }, { "C6(9)", "0 2 4 7 9" }, { "Cadd9", "0 2 4 7" }, { "Cmadd9", "0 2 3 7" }, { "C(9)", "0 2 4 7" },
        { "C(add9)", "0 2 4 7" }, { "C9", "0 2 4 7 10" }, { "Cmaj9", "0 2 4 7 11" }, { "CM9", "0 2 4 7 11" }, { "Cm9", "0 2 3 7 10" },
        { "C7(9)", "0 2 4 7 10" }, { "C7(b9)", "0 1 4 7 10" }, { "C7-9", "0 1 4 7 10" }, { "C7(#9,b13)", "0 3 4 7 8 10" }, { "C7+9", "0 3 4 7 10" },
        { "C7(9,13)", "0 2 4 7 9 10" }, { "C13", "0 2 4 7 9 10" }, { "Cm7(11)", "0 3 5 7 10" }, { "Cm11", "0 2 3 5 7 10" }, { "C7#11", "0 4 6 7 10" },
        { "Cmaj7#11", "0 4 6 7 11" }, { "C7alt", "0 1 3 4 6 8 10" }, { "C5", "0 7" }, { "Comit3", "0 7" }, { "C7(no5)", "0 4 10" },
        { "G/B", "2 7 11" }, { "Am7/G", "0 4 7 9" }, { "F on G", "0 5 7 9" }, { "FonG", "0 5 7 9" }, { "Bb", "2 5 10" }, { "B♭m7", "1 5 8 10" },
        { "F#m7(b5)", "0 4 6 9" }, { "Ｆ＃ｍ７", "1 4 6 9" }, { "Db△7", "0 1 5 8" }, { "am7", "0 4 7 9" }, { "D/F#", "2 6 9" }, { "Gm7/C", "0 2 5 7 10" },
        { "AMaj7", "1 4 8 9" }, { "Esus4", "4 9 11" }, { "Adim", "0 3 9" }, { "Cb", "3 6 11" }, { "C7/b9", "0 1 4 7 10" }, { "N.C.", "-" },
        { "", "-" }, { "verse", "-" }, { "Am7-D7", "-" }, { "A/C#m", "-" }, { "Hello", "-" }, { "Chorus", "-" }, { "Bridge", "-" }, { "Ending", "-" },
        { "C7z", "-" }, { "?", "-" }
    };
    for (const auto& [name, expected] : table)
    {
        const auto tones = ChordName::pitchClasses (juce::String::fromUTF8 (name));
        juce::StringArray got;
        if (tones.has_value())
            for (const int tone : *tones)
                got.add (juce::String (tone));
        check ((tones.has_value() ? got.joinIntoString (" ") : juce::String ("-")) == expected,
               juce::String::fromUTF8 (name) + " is " + got.joinIntoString (" ") + ", expected " + expected);
    }

    auto chord = [] (double start, double length, const char* name)
    {
        ChordEvent c;
        c.startBeat = start;
        c.lengthBeats = length;
        c.name = name;
        return c;
    };
    const ChordTones tones ({ chord (0, 4, "C"), chord (4, 2, "xyz"), chord (8, 4, "G7") });
    check (tones.holds (64, 0, 100) == std::optional<bool> (true) && tones.holds (65, 960, 100) == std::optional<bool> (false),
           "in the chord and outside it");
    check (! tones.holds (65, 5 * 960, 100).has_value() && ! tones.holds (65, 7 * 960, 9999).has_value() && ! tones.holds (65, 12 * 960, 9).has_value(),
           "no answer for an unknown name, between chords and after them");
    check (tones.holds (65, 8 * 960 - 40, 960) == std::optional<bool> (true), "a note played early counts for the next chord");
}

/** Copied points into another place or lane. */
void copiedPoints()
{
    using namespace mydaw;
    using namespace mydaw::NoteEditing;
    std::cout << "Copied points" << std::endl;
    auto clip = midiClip (0, 3840);
    clip.contentOffsetTicks = 960;
    const auto bend = [] (juce::int64 tick, int value, int channel = 0) { return *laneEvent (Lane::pitchBend, tick, value, channel); };
    clip.events = { bend (1000, 1), *laneEvent (controlLane (1), 2000, 9, 0), bend (2000, 2), bend (2050, 3, 1), bend (2100, 4), bend (2201, 5) };
    const auto before = clip.events;
    const std::vector<MIDIChannelEvent> copied { bend (0, 0), bend (100, 8192), bend (200, 16383) };

    const auto pasted = pasteLanePoints (clip, Lane::pitchBend, Lane::pitchBend, copied, 2000);
    check (pasted == std::set<int> { 2, 4, 5 } && clip.events.size() == 7 && clip.events[1].status == 0xB0 && clip.events[3].status == 0xE1,
           "the lane's points they cover are replaced, other controls and channels stay");
    clip.events = before;
    check (pasteLanePoints (clip, Lane::pitchBend, controlLane (11), copied, 2000).size() == 3, "into another lane");
    juce::String values;
    for (const auto& e : clip.events)
        if (laneShows (controlLane (11), e))
            values << e.data2 << " ";
    check (values == "0 64 127 ", "bend becomes 7 bits: " + values);
    check (convertedLaneValue (0, controlLane (1), Lane::pitchBend) == 0 && convertedLaneValue (64, controlLane (1), Lane::pitchBend) == 8192
               && convertedLaneValue (127, controlLane (1), Lane::pitchBend) == 16383 && convertedLaneValue (50, controlLane (1), controlLane (7)) == 50,
           "and a control 14 bits, its middle the centre");
    clip.events = before;
    check (pasteLanePoints (clip, Lane::pitchBend, Lane::pitchBend, copied, 4700).size() == 1, "past the clip's end left out");
    clip.events = before;
    check (pasteLanePoints (clip, Lane::pitchBend, Lane::pitchBend, copied, 4800).empty() && sameEvents (clip.events, before),
           "outside the clip nothing changes");
}

/** Splitting, deleting, cropping and copying a time range. */
void clipRanges()
{
    using namespace mydaw;
    using namespace mydaw::NoteEditing;
    std::cout << "MIDI clip ranges" << std::endl;
    auto first = midiClip (960, 3840);
    first.id = "A";
    first.contentOffsetTicks = 100;
    first.notes = { note (100, 50), note (2000, 50) };
    auto second = midiClip (3000, 4000);
    second.id = "B";
    const std::vector<MIDIClipDocument> clips { first, second };
    auto places = [] (const std::vector<MIDIClipDocument>& list)
    {
        juce::StringArray text;
        for (const auto& c : list)
            text.add ((c.id == "A" || c.id == "B" ? c.id : juce::String ("new")) + " " + juce::String (c.startTick) + "+" + juce::String (c.lengthTicks)
                      + "@" + juce::String (c.contentOffsetTicks));
        return text.joinIntoString (", ");
    };
    auto expect = [&] (const std::vector<MIDIClipDocument>& list, const juce::String& expected, const juce::String& what)
    {
        check (places (list) == expected, what + ": " + places (list) + ", expected " + expected);
    };

    auto split = clips;
    splitAtRange (split, { 1920, 2880 });
    expect (split, "A 960+960@100, new 2880+1920@2020, B 3000+4000@0, new 1920+960@1060", "a split: the left keeps its ID, the piece cut out on top");
    bool notesStay = true;
    for (const auto& c : split)
        if (c.id != "B")
            notesStay = notesStay && c.notes.size() == 2 && timelineTick (c, c.notes[1].startTick) == timelineTick (first, 2000);
    check (notesStay, "every piece's notes stay in place");
    split = clips;
    splitAtRange (split, { 0, 20000 });
    expect (split, places (clips), "a range over whole clips splits nothing");
    split = clips;
    splitAtRange (split, { 965, 4795 });
    expect (split, "A 960+3840@100, new 4795+2205@1795, B 3000+1795@0", "an edge close to a clip's end is that end");

    auto removed = clips;
    removeRange (removed, { 1920, 2880 });
    expect (removed, "A 960+960@100, new 2880+1920@2020, B 3000+4000@0", "a hole");
    removed = clips;
    removeRange (removed, { 0, 3960 });
    expect (removed, "A 3960+840@3100, B 3960+3040@960", "the start");
    removed = clips;
    removeRange (removed, { 0, 5000 });
    expect (removed, "B 5000+2000@2000", "a whole clip");

    auto cropped = clips;
    cropToRange (cropped, { 1920, 2880 });
    expect (cropped, "A 1920+960@1060", "a crop");
    expect (piecesIn (clips, { 3960, 9000 }), "new 3960+840@3100, new 3960+3040@960", "the pieces copied");
    check (piecesIn (clips, { 7000, 9000 }).empty(), "nothing outside the clips");
}

int runMIDITests()
{
    failures = 0;
    timing();
    plan();
    chase();
    repeating();
    routing();
    recording();
    standardMIDIFile();
    noteEditing();
    noteTools();
    lanes();
    writtenMIDIFile();
    sustainToNotes();
    drumMaps();
    chordTones();
    copiedPoints();
    clipRanges();
    std::cout << "  MIDI: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
