// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the tempo map, of clips following the tempo and of the stretching
// itself. The numbers marked "Mac" were computed by the Mac's TempoMap.swift
// and ClipTempo.swift: a project must play at the same places on both.

#include "../Source/Audio/TimeStretch.h"
#include "../Source/Models/NoteEditing.h"
#include "../Source/Models/ProjectDocument.h"
#include "../Source/Models/StandardMIDIFile.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <iostream>

namespace
{
using namespace mydaw;
int failures = 0;

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

bool near (double a, double b, double tolerance = 1.0e-9) { return std::abs (a - b) <= tolerance; }

/** 120, from bar 2 on 100 slowing down to 60 at beat 12; one bar of 7/8 as the third. */
TempoMap song()
{
    return TempoMap ({ { 0, 120.0 }, { 3840, 100.0, true }, { 11520, 60.0 } }, { { 0, { 4, 4 } }, { 2, { 7, 8 } }, { 3, { 4, 4 } } });
}

void places()
{
    std::cout << "TempoMap" << std::endl;
    const auto map = song();
    const std::tuple<juce::int64, double, double> mac[] = { { 0, 0.0, 120.0 }, { 3840, 2.0, 100.0 }, { 5000, 2.747825172791099, 93.95833333333333 },
                                                            { 7680, 4.677722615770517, 80.0 }, { 11520, 8.12990748519189, 60.0 }, { 15000, 11.75490748519189, 60.0 } };
    for (const auto& [tick, seconds, bpm] : mac)
    {
        check (near (map.seconds (tick), seconds) && near (map.bpmAtTick ((double) tick), bpm), "Mac: seconds and tempo at tick " + juce::String (tick));
        check (map.tick (map.seconds (tick)) == tick, "and back to tick " + juce::String (tick));
    }
    for (const auto& [seconds, ticks] : { std::pair (1.0, 1920.0), std::pair (3.3, 5811.294007789746), std::pair (7.7, 11099.806915871615), std::pair (12.0, 15235.288814215786) })
        check (near (map.ticks (seconds), ticks, 1.0e-6), "Mac: ticks at " + juce::String (seconds) + " s");
    // tick, bar, beat, tick in the beat, nearest line of a quarter grid, nearest beat
    for (const auto& [tick, bar, beat, rest, line, nearest] : { std::tuple (7680, 2, 0, 0, 7680, 7680), std::tuple (11039, 2, 6, 479, 11040, 11040),
                                                                std::tuple (11040, 3, 0, 0, 11040, 11040), std::tuple (11999, 3, 0, 959, 12000, 12000),
                                                                std::tuple (20000, 5, 1, 320, 19680, 19680) })
    {
        const auto p = map.position (tick);
        check (p.bar == bar && p.beat == beat && p.tick == rest && map.nearestGridLine (tick, 960) == line && map.nearestBeat (tick) == nearest,
               "Mac: bar, beat and grid at tick " + juce::String (tick));
    }
    const TempoMap straight;
    for (const auto& [swing, late] : { std::pair (0, 480), std::pair (33, 640), std::pair (20, 576), std::pair (50, 720) })
        check (straight.nearestGridLine (960 + 480, 480, swing) == 960 + late, "the off-beat eighth with swing " + juce::String (swing));
    bool isSteady = true;
    for (juce::int64 tick = 0; tick < 8 * 960; tick += 7)
    {
        const auto line = straight.nearestGridLine (tick, 240, 24);
        isSteady = isSteady && straight.nearestGridLine (line, 240, 24) == line
                && straight.nearestGridLine (tick, 240, 0) == straight.nearestGridLine (tick, 240);
    }
    check (isSteady, "a swung line stays where it is; no swing is the plain grid");
    const TempoMap sevenEight ({ { 0, 120.0 } }, { { 0, { 7, 8 } } });
    check (sevenEight.nearestGridLine (6 * 480 + 5, 480, 33) == 6 * 480 && sevenEight.nearestGridLine (8 * 480, 480, 50) == 7 * 480 + 720,
           "7/8: the last eighth is straight, the pairs begin with the bar");
    const TempoMap shortBars ({ { 0, 400.0 } }, { { 0, { 1, 8 } } });
    const auto last = shortBars.barAtTick (MIDITiming::maximumTicks);
    check (shortBars.bar (last.index + 1).startTick > last.startTick, "the bars go on as far as there are ticks");
    check (near (map.secondsAtBeat (4.0), 2.0) && near (map.beat (2.0), 4.0), "beats");
    check (! map.isConstant() && TempoMap().isConstant() && TempoMap (90.0).hasOneTempo(), "one tempo or more");

    const auto play = map.playPosition (map.seconds ((juce::int64) 11039));
    check (near (play.beat, 11039.0 / 960.0, 1.0e-6) && near (play.downbeat, 8.0) && play.meter == MusicalMeter { 7, 8 }, "the plug-ins' position in the 7/8 bar");

    int beats = 0;
    for (auto beat = map.beatAtOrAfter (0); beat.tick < 11040; beat = map.beatAfter (beat))
        ++beats;
    check (beats == 4 + 4 + 7, "every beat once, got " + juce::String (beats));
    check (NoteEditing::duplicateOffset (7680, 7680 + 3360, map, 240) == 3360, "a copy of the 7/8 bar goes one such bar on");
}

void document()
{
    std::cout << "The tempo map in the project file" << std::endl;
    auto doc = ProjectDocument::makeDefault();
    juce::StringArray errors;
    check ((int) juce::JSON::parse (doc.toJSON())["version"] == 8, "a song with one tempo stays version 8");
    doc.tempoMap = song();
    const auto read = ProjectDocument::fromJSON (doc.toJSON(), errors);
    check (read.has_value() && read->tempoMap == doc.tempoMap, "the tempo map is read again");
    check ((int) juce::JSON::parse (doc.toJSON())["version"] == 9, "and makes it version 9");

    // A stretched copy whose note makes no sense is left out, as on the Mac.
    TrackDocument track;
    track.id = juce::Uuid().toDashedString().toUpperCase();
    auto copyIsRead = [&] (std::vector<juce::String> together, double offset)
    {
        ClipDocument clip;
        clip.id = juce::Uuid().toDashedString().toUpperCase();
        clip.filePath = "Recordings/Stretched/A_0123456789.wav";
        clip.duration = clip.originalDuration = 2.0;
        clip.tempo = ClipTempo();
        clip.tempo->tempos = { { 0, 120.0 } };
        clip.tempo->rendered = ClipTempo::Rendered { "Recordings/A.wav", std::move (together), {}, 2.0, {}, { { 0, 100.0 } }, offset };
        track.clips = { clip };
        auto withClip = doc;
        withClip.tracks = { track };
        const auto again = ProjectDocument::fromJSON (withClip.toJSON(), errors);
        return again.has_value() && again->tracks.size() == 1 && again->tracks[0].clips.size() == 1 && again->tracks[0].clips[0].tempo.has_value();
    };
    const juce::String a = "Recordings/A.wav", b = "Recordings/B.wav";
    check (copyIsRead ({ a }, 0.0) && copyIsRead ({ a, b }, 960.0), "a clip with a stretched copy");
    check (! copyIsRead ({ b, "Recordings/C.wav" }, 0.0), "a copy made without its recording");
    check (! copyIsRead ({ a, a }, 0.0), "a recording named twice");
    check (! copyIsRead ({ a }, 1.0e15), "a place no song has");
}

void midiFile()
{
    std::cout << "The tempo map in a MIDI file" << std::endl;
    MIDIClipDocument clip;
    clip.lengthTicks = 20000;
    for (const int beat : { 0, 4, 8, 12, 16 })
    {
        MIDINote note;
        note.startTick = beat * 960;
        note.lengthTicks = 480;
        clip.notes.push_back (note);
    }
    StandardMIDIFile::OutputTrack track;
    track.name = "T";
    track.add (clip, 0);
    const auto map = song();
    juce::String error;
    const auto file = StandardMIDIFile::read (StandardMIDIFile::write (track, 1, map), error);
    check (file.has_value() && file->tracks.size() == 1, "it reads again: " + error);
    if (! file.has_value() || file->tracks.empty())
        return;
    check (file->meters == map.meters(), "with its time signatures");
    // A gradual change is written in steps: the notes still sound at their times.
    const TempoMap readMap (file->tempos, file->meters);
    double worst = 0.0;
    for (const auto& note : file->tracks[0].notes)
        worst = std::max (worst, std::abs (readMap.seconds (note.startTick) - map.seconds (note.startTick)));
    check (file->tracks[0].notes.size() == 5 && worst < 0.0005, "notes stay in time, off by " + juce::String (worst * 1000.0, 3) + " ms");

    // A gradual change over a length no song has must not fill the memory.
    clip.notes.clear();
    clip.lengthTicks = (juce::int64) 1 << 40;
    StandardMIDIFile::OutputTrack endless;
    endless.add (clip, 0);
    const TempoMap slow ({ { 0, 100.0, true }, { (juce::int64) 1 << 40, 60.0 } }, {});
    check (StandardMIDIFile::write (endless, 1, slow).getSize() < 2000000, "an endless gradual change stays small");
}

void warp()
{
    std::cout << "ClipTempo" << std::endl;
    ClipTempo tempo;
    tempo.tempos = { { 0, 120.0 } };
    tempo.origin = 0.5;
    const ClipWarp curve (tempo, song().tempos(), 0.0);
    for (const auto& [recorded, heard] : { std::pair (0.0, 0.0), std::pair (1.0, 1.0), std::pair (3.0, 3.450227153973299), std::pair (6.0, 8.62990748519189) })
        check (near (curve.heardTime (recorded), heard) && near (curve.recordingTime (heard), recorded, 1.0e-6), "Mac: heard time of " + juce::String (recorded) + " s");
    const auto vocal = juce::String::fromUTF8 ("Recordings/Vocal_\xe3\x82\xac_001.wav");
    const auto name = curve.fileName (vocal, { vocal, "Recordings/B.wav" }, 6.0);
    check (name == juce::String::fromUTF8 ("Vocal_\xe3\x82\xac_001_d058d751c9.wav"), "Mac: the copy's name, got " + name);
    check (! curve.isUnchanged (6.0) && curve.isUnchanged (1.0) && ClipWarp (tempo, tempo.tempos, 960.0).isUnchanged (100.0), "whether anything changes");
}

void stretching()
{
    std::cout << "TimeStretch" << std::endl;
    constexpr double rate = 48000.0, duration = 6.0;
    const juce::TemporaryFile original (".wav"), copy (".wav");
    juce::WavAudioFormat wav;
    juce::AudioBuffer<float> audio (1, (int) (duration * rate));
    audio.clear();
    // A click on every beat at 120 BPM.
    juce::Random random (1);
    for (double beat = 0.0; beat < duration - 0.01; beat += 0.5)
        for (int i = 0; i < 480; ++i)
            audio.setSample (0, (int) (beat * rate) + i, 0.5f * (random.nextFloat() * 2.0f - 1.0f) * std::exp (-(float) i / 100.0f));
    {
        std::unique_ptr<juce::OutputStream> stream (original.getFile().createOutputStream());
        auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24));
        writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
    }
    ClipTempo tempo;
    tempo.tempos = { { 0, 120.0 } };
    const StretchJob job { { original.getFile() }, { copy.getFile() }, ClipWarp (tempo, song().tempos(), 0.0), duration };
    double done = 0.0;
    const auto result = renderStretched (job, [&done] (double seconds) { done += seconds; return true; });
    check (result.wasOk(), "it is written: " + result.getErrorMessage());
    check (near (done, duration, 0.1), "all progress is told, " + juce::String (done));
    const std::unique_ptr<juce::AudioFormatReader> reader (wav.createReaderFor (copy.getFile().createInputStream().release(), true));
    if (reader == nullptr)
    {
        check (false, "it reads again");
        return;
    }
    const auto heard = job.warp.heardTime (duration);
    check (near ((double) reader->lengthInSamples / rate, heard, 0.01) && reader->bitsPerSample == 32 && reader->usesFloatingPointData, "its length and format");
    juce::AudioBuffer<float> made (1, (int) reader->lengthInSamples);
    reader->read (&made, 0, made.getNumSamples(), 0, true, false);
    // Each click is the loudest place near where its beat is heard.
    double worst = 0.0;
    for (double beat = 0.5; beat < duration - 0.01; beat += 0.5)
    {
        const int centre = (int) (job.warp.heardTime (beat) * rate), reach = 9600;
        double best = -1.0;
        int at = 0;
        for (int start = std::max (0, centre - reach); start < std::min (made.getNumSamples() - 240, centre + reach); start += 24)
        {
            double energy = 0.0;
            for (int i = 0; i < 240; i += 2)
                energy += juce::square ((double) made.getSample (0, start + i));
            if (energy > best)
            {
                best = energy;
                at = start;
            }
        }
        worst = std::max (worst, std::abs (at - centre) / rate);
    }
    check (worst < 0.015, "the clicks are on their beats, off by " + juce::String (worst * 1000.0, 1) + " ms");

    const auto go = [] (double) { return true; };
    const auto written = copy.getFile().getLastModificationTime();
    const auto size = copy.getFile().getSize();
    check (renderStretched (job, go).wasOk() && copy.getFile().getSize() == size && copy.getFile().getLastModificationTime() == written,
           "a copy that is there stays: it may be playing");

    copy.getFile().deleteFile();
    check (renderStretched ({ {}, {}, job.warp, duration }, go).failed(), "nothing to stretch");
    check (renderStretched ({ { original.getFile().getSiblingFile ("missing.wav") }, { copy.getFile() }, job.warp, duration }, go).failed()
           && ! copy.getFile().exists(), "a recording that is gone");
    check (renderStretched ({ { original.getFile() }, { copy.getFile() }, job.warp, 1.0e12 }, go).failed()
           && ! copy.getFile().exists(), "more than the disk holds");
    const auto tooLong = renderStretched ({ { original.getFile() }, { copy.getFile() }, job.warp, 30000.0 }, go);
    check (tooLong.failed() && tooLong.getErrorMessage().contains ("4 GB") && ! copy.getFile().exists(), "more than a WAV file holds: " + tooLong.getErrorMessage());
    // From one end of the tempos to the other, 20 times slower and faster,
    // also with less in the file than the project says.
    for (const auto& [from, to] : { std::pair (400.0, 20.0), std::pair (20.0, 400.0) })
    {
        ClipTempo recorded;
        recorded.tempos = { { 0, from } };
        const ClipWarp warp (recorded, { { 0, to } }, 0.0);
        const auto extreme = renderStretched ({ { original.getFile() }, { copy.getFile() }, warp, 7.0 }, go);
        const std::unique_ptr<juce::AudioFormatReader> made20 (wav.createReaderFor (copy.getFile().createInputStream().release(), true));
        check (extreme.wasOk() && made20 != nullptr && near ((double) made20->lengthInSamples / rate, 7.0 * from / to, 0.01),
               juce::String (from) + " to " + juce::String (to) + " BPM " + extreme.getErrorMessage());
        copy.getFile().deleteFile();
    }
    {
        const juce::TemporaryFile odd (".wav");
        {
            std::unique_ptr<juce::OutputStream> stream (odd.getFile().createOutputStream());
            auto writer = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (8.0).withNumChannels (1).withBitsPerSample (24));
            writer->writeFromAudioSampleBuffer (audio, 0, 48);
        }
        check (renderStretched ({ { odd.getFile() }, { copy.getFile() }, job.warp, duration }, go).failed(), "a sample rate of 8 Hz");
    }

    copy.getFile().deleteFile();
    check (renderStretched (job, [] (double) { return false; }).failed() && ! copy.getFile().exists(), "stopped, nothing is left");
}
} // namespace

int runTempoMapTests()
{
    failures = 0;
    places();
    document();
    midiFile();
    warp();
    stretching();
    std::cout << "  tempo map: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
