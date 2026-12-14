// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the MIDI model (phase 7): ticks and seconds, what an instrument
// track's clips play (MIDIPlaybackPlan), the chase before playing from a
// position, mute / solo through output routing, the piano roll's note edits
// and drum maps.

#include "../Source/Models/Audibility.h"
#include "../Source/Models/DrumMap.h"
#include "../Source/Models/NoteEditing.h"
#include "../Source/Models/MIDIPlaybackPlan.h"
#include "../Source/Models/MIDIRecording.h"
#include "../Source/Models/StandardMIDIFile.h"
#include "../Source/Models/MIDITiming.h"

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
    check (MIDITiming::seconds (960, 120.0) == 0.5, "a beat at 120 BPM is 0.5 s");
    check (MIDITiming::ticks (0.5, 120.0) == 960, "0.5 s at 120 BPM is 960 ticks");
    check (MIDITiming::ticks (1.0e300, 120.0) == MIDITiming::maximumTicks, "huge times are clamped");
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

    const auto p = MIDIPlaybackPlan::make (track, 120.0, 48000.0);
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
    check (MIDIPlaybackPlan::make (mutedClip, 120.0, 48000.0).messages.empty(), "a muted clip plays nothing");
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
    const double bpm = 120.0;   // a beat is 0.5 s, a 4/4 bar 2 s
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

    MIDIRecordingTake recording ("track", "take", 4 * 960);
    auto& clip = track.midiClips[1];
    recording.receive (clip, 0x90 | 62u << 8 | 100u << 16, 1.0, 2.0, 100.0, bpm);   // before the range: ignored
    recording.receive (clip, 0x90 | 60u << 8 | 100u << 16, 2.5, 2.0, 100.0, bpm);   // beat 2 of bar 2
    check (clip.notes.size() == 1 && clip.notes[0].startTick == 960, "a key is a note from its position in the clip");
    recording.grow (clip, 6.5, bpm);
    check (clip.notes[0].lengthTicks == 8 * 960, "a held note grows to the playhead");
    check (clip.lengthTicks == 3 * 4 * 960, "the clip stays a bar past the playhead");
    recording.receive (clip, 0x80 | 60u << 8, 3.0, 2.0, 100.0, bpm);
    check (clip.notes[0].lengthTicks == 960, "the release ends the note");
    check (MIDIRecordingTake::finish (track, "take", 4 * 960, MIDIRecordMode::replace, 2.0, 4.0, bpm),
           "a take with notes is kept");
    check (track.midiClips[1].lengthTicks == 4 * 960, "the clip ends on the bar after its last note");
    check (track.midiClips[0].notes.size() == 1 && track.midiClips[0].notes[0].startTick == 0,
           "replace removes older notes in the recorded range only");

    MIDIRecordingTake empty ("track", "take", 4 * 960);
    track.midiClips[1].notes.clear();
    check (! MIDIRecordingTake::finish (track, "take", 4 * 960, MIDIRecordMode::overdub, 2.0, 4.0, bpm)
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
    check (file->tempo.has_value() && std::abs (*file->tempo - 120.0) < 1.0e-9, "the tempo is read");
    check (file->meter.has_value() && file->meter->beatsPerBar == 3 && file->meter->beatUnit == 4, "the meter is read");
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
    check (nearestStep (130, 240) == 240 && nearestStep (110, 240) == 0 && stepAtOrBefore (470, 240) == 240,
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
    quantize (clip, { 0 }, 240, true, false, false);
    check (clip.notes[0].startTick == 240 - 960 + 960 && clip.notes[0].lengthTicks == 90,
           "a start moves to the grid, its end stays");
    quantize (clip, { 1 }, 240, false, false, true);
    check (clip.notes[1].startTick == 480 && clip.notes[1].lengthTicks == 100, "keeping the length moves the whole note");
    quantize (clip, { 2 }, 240, true, true, false);
    check (clip.notes[2].startTick == 240 && clip.notes[2].lengthTicks == 240, "a note squeezed to nothing keeps one step");

    const std::vector<MIDINote> before { note (0, 10), note (0, 10), note (20, 10) };
    const std::vector<MIDINote> after { note (0, 10), note (20, 10), note (40, 10) };
    const auto changed = changedNotes (before, after);
    check (changed.size() == 1 && changed[0].startTick == 40, "only added or changed notes count");

    MIDIClipDocument fit;
    fit.startTick = 3840;
    fit.lengthTicks = 3840;
    fit.contentOffsetTicks = 0;
    fitClip (fit, { note (-100, 50), note (3700, 100) }, 3840);
    check (fit.startTick == 0 && fit.contentOffsetTicks == -3840 && fit.lengthTicks == 7680,
           "the clip widens to the bar before a note before it");
    MIDIClipDocument longer;
    longer.startTick = 0;
    longer.lengthTicks = 3840;
    fitClip (longer, { note (3800, 100) }, 3840);
    check (longer.startTick == 0 && longer.lengthTicks == 7680, "and to the bar after a note past its end");

    const auto bend = laneEvent (Lane::pitchBend, 10, 16383, 2);
    check (bend.has_value() && bend->status == 0xE2 && bend->data1 == 0x7F && bend->data2 == 0x7F
               && laneValue (Lane::pitchBend, *bend) == 16383 && laneShows (Lane::pitchBend, *bend),
           "a pitch bend event round-trips its 14-bit value");
    const auto modulation = laneEvent (Lane::modulation, 0, 200, 0);
    check (modulation.has_value() && modulation->data1 == 1 && modulation->data2 == 127
               && ! laneShows (Lane::aftertouch, *modulation),
           "modulation is CC1, clamped to 127");
    const auto pressure = laneEvent (Lane::aftertouch, 0, 64, 0);
    check (pressure.has_value() && pressure->status == 0xD0 && laneValue (Lane::aftertouch, *pressure) == 64,
           "aftertouch is channel pressure");
    MIDIChannelEvent volume;
    volume.status = 0xB0;
    volume.data1 = 7;
    check (! laneShows (Lane::modulation, volume) && ! laneEvent (Lane::velocity, 0, 1, 0).has_value()
               && laneRestingValue (Lane::pitchBend) == 8192,
           "other controllers are not on the modulation lane; velocity makes no events");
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

int runMIDITests()
{
    failures = 0;
    timing();
    plan();
    chase();
    routing();
    recording();
    standardMIDIFile();
    noteEditing();
    drumMaps();
    std::cout << "  MIDI: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
