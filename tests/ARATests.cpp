// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Edits made in ARA plug-ins such as Melodyne, in the project file: written
// and read, the same names as the Mac version, and what is kept of edits this
// PC cannot use. (The plug-in itself is not needed here.)

#include "../Source/Models/ProjectDocument.h"

#include <iostream>

using namespace mydaw;

namespace
{
int failures = 0;

void check (bool ok, const juce::String& what)
{
    if (ok)
        return;
    std::cerr << "  FAIL (ARA): " << what << std::endl;
    ++failures;
}

ClipARAEdit sample (const juce::String& plugin = "celemony.melodyne")
{
    juce::MemoryBlock archive;
    for (int i = 0; i < 5000; ++i)
        archive.append ("abcdefgh" + (i % 7), 1);
    return ClipARAEdit (plugin, "archive.1", "object-1", std::move (archive));
}

void edits()
{
    std::cout << "ClipARAEdit" << std::endl;
    const auto edit = sample();
    // As the Mac version computes them.
    check (edit.id() == "7aca38ac832041b67512", "the ID " + edit.id());
    check (edit.fileName ("Recordings/voice.wav", 4.0, 8.0) == "voice_1a3cfc81fc.wav", "the file name " + edit.fileName ("Recordings/voice.wav", 4.0, 8.0));
    check (edit.fileName ("a.wav", 4.0, 8.0) != edit.fileName ("a.wav", 4.0, 9.0), "a name of its own for each part");
    check (edit == sample() && ! (edit == sample ("another.plugin")), "the same by its content");
    const auto read = ClipARAEdit::fromVar (edit.toVar());
    check (read && *read == edit && read->archive() == edit.archive() && read->objectID() == "object-1", "written and read again");
    auto damaged = edit.toVar().clone();
    damaged.getDynamicObject()->setProperty ("objectID", "object-2");
    check (! ClipARAEdit::fromVar (damaged), "a damaged one is not read");
}

void document()
{
    std::cout << "ARA edits in the project file" << std::endl;
    const auto edit = sample ("someone.else");   // a plug-in this MyDAW does not know
    ProjectDocument d;
    TrackDocument t;
    t.id = "11111111-1111-1111-1111-111111111111";
    for (const auto* id : { "22222222-2222-2222-2222-222222222222", "33333333-3333-3333-3333-333333333333" })
    {
        ClipDocument c;
        c.id = id;
        c.filePath = "Recordings/ARA/a_0123456789.wav";
        c.duration = 6.0;
        c.tempo = ClipTempo();
        c.tempo->tempos = { { 0, 120.0 } };
        c.tempo->ara = edit;
        c.tempo->rendered = ClipTempo::Rendered { "Recordings/a.wav", { "Recordings/a.wav" }, 5.0, 16.0, {}, c.tempo->tempos, 0.0,
                                                  ClipTempo::EditedSound { edit.id(), "Recordings/ARA/a_0123456789.wav" } };
        t.clips.push_back (c);
    }
    d.tracks = { t };
    juce::StringArray errors;
    const auto json = d.toJSON();
    const auto read = ProjectDocument::fromJSON (json, errors);
    check (read && read->tracks[0].clips.size() == 2 && read->tracks[0].clips[0].tempo == t.clips[0].tempo
               && read->tracks[0].clips[1].tempo == t.clips[1].tempo, "written and read again " + errors.joinIntoString (" "));
    check (juce::JSON::parse (json)["araEdits"].size() == 1, "clips with the same edits share them");
    check (d.versionToWrite() == 11, "version 11");
    const auto paths = t.clips[0].filePaths();
    check (std::find (paths.begin(), paths.end(), "Recordings/a.wav") != paths.end(), "the recording is in use");
    for (auto& c : d.tracks[0].clips)
        c.tempo.reset();
    check (d.versionToWrite() < 11 && ! juce::JSON::parse (d.toJSON()).hasProperty ("araEdits"), "nothing of it without edits");
}
} // namespace

int runARATests()
{
    failures = 0;
    edits();
    document();
    std::cout << "  ARA edits: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
