// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the takes of audio tracks (Takes): numbers, R and S, the file
// format and a project saved by an earlier version in between.

#include "../Source/Models/Takes.h"

#include <cmath>
#include <iostream>

namespace
{
using namespace mydaw;

int failures = 0;

const juce::String V ("00000000-0000-4000-8000-00000000000A"), B ("00000000-0000-4000-8000-00000000000B"),
                   T1 ("00000000-0000-4000-8000-0000000000A1"), T2 ("00000000-0000-4000-8000-0000000000A2"),
                   C ("00000000-0000-4000-8000-0000000000C1");

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

/** Track "Vocal" with takes 01 and 02 and one clip in take 01, then track "Bass". */
ProjectDocument project()
{
    auto doc = ProjectDocument::makeDefault();
    doc.tracks.clear();
    TrackDocument vocal, bass;
    vocal.id = V;
    vocal.name = "Vocal";
    vocal.channelMode = "Mono";
    bass.id = B;
    bass.name = "Bass";
    doc.tracks = { vocal, Takes::make (1, vocal), Takes::make (2, vocal), bass };
    doc.tracks[1].id = T1;
    doc.tracks[2].id = T2;
    ClipDocument c;
    c.id = C;
    c.filePath = "Recordings/a.wav";
    c.startTime = 2.0;
    c.duration = 3.0;
    c.originalDuration = 10.0;
    doc.tracks[1].clips = { c };
    return doc;
}

void numbers()
{
    check (Takes::name (1) == "01" && Takes::name (99) == "99", "two digits");
    check (Takes::nextNumber ({}) == 1 && Takes::nextNumber ({ 1, 3 }) == 4, "after the highest");
    check (Takes::nextNumber ({ 1, 3, 99 }) == 2, "the lowest free one once 99 is taken");
    std::set<int> all;
    for (int i = 1; i <= 99; ++i)
        all.insert (i);
    check (! Takes::nextNumber (all).has_value(), "none left");
}

void armAndSolo()
{
    auto doc = project();
    check (Takes::hasTakes (doc, V) && ! Takes::hasTakes (doc, B) && ! Takes::hasTakes (doc, T1), "take mode");
    check (Takes::recordingName (doc, doc.tracks[2]) == "Vocal 02" && Takes::recordingName (doc, doc.tracks[3]) == "Bass", "file names");

    Takes::setArmed (doc, V, T1);
    Takes::setArmed (doc, V, T2);
    check (! doc.tracks[1].isRecordArmed && doc.tracks[2].isRecordArmed && doc.tracks[0].isRecordArmed, "one R per track, the track's with it");
    Takes::setArmed (doc, V, {});
    check (Takes::armedTake (doc, V) == nullptr && ! doc.tracks[0].isRecordArmed, "R off");

    check (&Takes::playedTrack (doc, doc.tracks[0]) == &doc.tracks[0], "the track plays its own clips");
    Takes::setSoloed (doc, V, T1);
    Takes::setSoloed (doc, V, T2);
    check (! doc.tracks[1].isSoloed && Takes::playedTrack (doc, doc.tracks[0]).id == T2 && ! doc.tracks[0].isSoloed, "one S per track");

    check (Takes::hasSound (doc.tracks[1], 4.0, 6.0) && ! Takes::hasSound (doc.tracks[1], 5.0, 6.0), "something to copy");
    doc.tracks[1].clips[0].isMuted = true;
    check (! Takes::hasSound (doc.tracks[1], 4.0, 6.0), "a muted clip does not count");
}

void copiedPieces()
{
    auto doc = project();
    auto& take = doc.tracks[1];
    auto near = [] (double a, double b) { return std::abs (a - b) < 1e-9; };
    // The clip is 2-5 s: silence selected on both sides is not copied.
    auto pieces = Takes::heardPieces (take, 0.0, 9.0);
    check (pieces.size() == 1 && near (pieces[0].startTime, 2.0) && near (pieces[0].duration, 3.0) && pieces[0].filePath == "Recordings/a.wav",
           "only the clip, not the silence around it");
    pieces = Takes::heardPieces (take, 0.0, 4.0);
    check (pieces.size() == 1 && near (pieces[0].startTime, 2.0) && near (pieces[0].duration, 2.0), "cut where the range ends in the clip");

    auto second = take.clips[0];
    second.id = "00000000-0000-4000-8000-0000000000C2";
    second.startTime = 7.0;
    take.clips.push_back (second);
    pieces = Takes::heardPieces (take, 0.0, 12.0);
    check (pieces.size() == 2 && near (pieces[0].startTime, 2.0) && near (pieces[1].startTime, 7.0), "nothing for the gap between two clips");
    check (Takes::heardPieces (take, 5.5, 6.5).empty() && Takes::heardPieces (doc.tracks[2], 0.0, 9.0).empty(), "no clip, no copy");
    take.clips[0].isMuted = true;
    check (Takes::heardPieces (take, 0.0, 6.0).empty(), "a muted clip is not copied");
}

void sourceTake()
{
    auto doc = project();
    auto c = doc.tracks[1].clips[0];
    Takes::updateSourceTake (c, doc.tracks[1], doc.tracks[0]);
    check (c.sourceTakeNumber == 1, "take to track");
    Takes::updateSourceTake (c, doc.tracks[0], doc.tracks[3]);
    check (c.sourceTakeNumber == 1, "track to track keeps it");
    Takes::updateSourceTake (c, doc.tracks[3], doc.tracks[2]);
    check (! c.sourceTakeNumber.has_value(), "none in a take");
}

void files()
{
    auto doc = project();
    Takes::setArmed (doc, V, T2);
    Takes::setSoloed (doc, V, T1);
    doc.tracks[0].areTakesShown = false;

    const auto saved = Takes::forSaving (doc);
    check (saved.tracks[1].name == "Vocal 01" && saved.tracks[1].isMuted && ! saved.tracks[1].isSoloed && ! saved.tracks[2].isRecordArmed,
           "a take in the file: named after its track, muted, no R or S");
    check (saved.tracks[0].armedTakeNumber == 2, "R is saved with the track");

    juce::StringArray errors;
    auto read = ProjectDocument::fromJSON (saved.toJSON(), errors);
    check (read.has_value() && errors.isEmpty(), "reads back: " + errors.joinIntoString ("; "));
    if (! read)
        return;
    Takes::prepareLoaded (*read);
    check (read->tracks.size() == 4 && read->tracks[1].name == "01" && ! read->tracks[1].isMuted, "a take again");
    const auto* armed = Takes::armedTake (*read, V);
    check (armed != nullptr && armed->id == T2 && Takes::soloedTake (*read, V) == nullptr, "R comes back, S does not");
    check (! read->tracks[0].areTakesShown, "hidden stays hidden");

    // MyDAW 5.1 or earlier in between: takes come back as audio tracks,
    // without the fields it does not know.
    auto old = saved;
    for (auto& t : old.tracks)
    {
        if (t.kind == "take")
            t.kind = "audio";
        t.armedTakeNumber.reset();
        t.areTakesShown = true;
    }
    Takes::prepareLoaded (old);
    check (Takes::isTake (old.tracks[1]) && Takes::number (old.tracks[2]) == 2 && old.tracks[3].kind == "audio", "takes again after 5.1");
    check (! old.tracks[0].isRecordArmed && Takes::armedTake (old, V) == nullptr, "no R without a take for it");
    // The track deleted there: its takes stay audio tracks.
    old = saved;
    for (auto& t : old.tracks)
        if (t.kind == "take")
            t.kind = "audio";
    old.tracks.erase (old.tracks.begin());
    Takes::prepareLoaded (old);
    check (old.tracks.size() == 3 && old.tracks[0].kind == "audio" && old.tracks[1].kind == "audio", "takes without their track");
}
} // namespace

/** Returns the number of failures. */
int runTakeTests()
{
    failures = 0;
    numbers();
    armAndSolo();
    copiedPieces();
    sourceTake();
    files();
    std::cout << "  takes: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
