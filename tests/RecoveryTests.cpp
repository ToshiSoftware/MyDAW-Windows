// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Autosaves (names, which files are deleted, the project one was made from),
// the record of a session and what is offered after an abnormal end; also the
// inputs a track can record from.

#include "../Source/Models/AutosaveFiles.h"
#include "../Source/Models/ProjectDocument.h"
#include "../Source/Models/SessionRecord.h"
#include "../Source/Platform/ProcessUtils.h"

#include <iostream>

namespace
{
using namespace mydaw;
using Choice = RecoveryPlan::Choice;
using Activity = SessionRecord::Activity;
int failures = 0;

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

/** A project folder that goes away with it. */
struct Folder
{
    juce::File file = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("MyDAW-recovery-" + juce::Uuid().toString());
    Folder() { file.createDirectory(); }
    ~Folder() { file.deleteRecursively(); }
};

juce::Time at (int minute, int second = 0) { return juce::Time (2024, 11, 29, 9, minute, second, 0, true); }

juce::String projectText (const juce::String& autosaveOf = {}, const juce::String& clipPath = {})
{
    auto d = ProjectDocument::makeDefault();
    if (autosaveOf.isNotEmpty())
        d.autosaveOf = autosaveOf;
    if (clipPath.isNotEmpty())
    {
        ClipDocument clip;
        clip.id = juce::Uuid().toDashedString().toUpperCase();
        clip.duration = clip.originalDuration = 1.0;
        clip.filePath = clipPath;
        d.tracks[0].clips.push_back (clip);
    }
    return d.toJSON();
}

void names()
{
    const Folder folder;
    const auto song = juce::String::fromUTF8 ("曲");
    check (AutosaveFiles::fileName (song, at (5, 7)) == juce::String::fromUTF8 ("autosave_曲_2024_12_29_09_05_07.mydaw"), "the file name");

    const auto autosaves = AutosaveFiles::folder (folder.file);
    for (int i = 0; i < 7; ++i)
        check (AutosaveFiles::write ("{}", "Song", folder.file, at (i), 5), "written");
    AutosaveFiles::write ("{}", "Song_2", folder.file, at (0), 5);
    const juce::StringArray others { "autosave_Song_2024_12_29_09_05.mydaw", "autosave_Song_2024_13_29_09_05_00.mydaw",
                                     "autosave_Song_2024_12_29_09_00_00.txt", "autosave_Song_2024_12_29_09_00_00 (1).mydaw", "Song.mydaw" };
    for (const auto& name : others)
        autosaves.getChildFile (name).replaceWithText ("{}");
    const auto files = AutosaveFiles::files ("Song", folder.file);
    check (files.size() == 5 && files[0].getFileName().contains ("_09_02_00") && files[4].getFileName().contains ("_09_06_00"), "the oldest go");
    check (AutosaveFiles::files ("Song_2", folder.file).size() == 1, "another project's stay");
    AutosaveFiles::write ("{}", "Song", folder.file, at (7), 5);
    for (const auto& name : others)
        check (autosaves.getChildFile (name).existsAsFile(), "not an autosave of it: " + name);

    // Made on the Mac, whose names can come decomposed (NFD).
    const auto composed = juce::String::fromUTF8 ("\xe3\x81\x8c"), decomposed = juce::String::fromUTF8 ("\xe3\x81\x8b\xe3\x82\x99");
    autosaves.getChildFile ("autosave_" + decomposed + "_2024_12_29_09_00_00.mydaw").replaceWithText ("{}");
    check (AutosaveFiles::files (composed, folder.file).size() == 1 && AutosaveFiles::files (decomposed, folder.file).size() == 1
               && AutosaveFiles::fileName (decomposed, at (0)) == AutosaveFiles::fileName (composed, at (0)), "a decomposed name");

    check (! AutosaveFiles::write ("{}", "Song", folder.file.getChildFile ("gone"), at (0), 5)
               && ! folder.file.getChildFile ("gone").exists(), "a missing project folder is not made");
    // The clock was put back: the new file is not the one that goes.
    check (AutosaveFiles::write ("{}", "Song", folder.file, at (0), 5)
               && autosaves.getChildFile (AutosaveFiles::fileName ("Song", at (0))).existsAsFile(), "the new file stays");
}

void sources()
{
    const Folder folder;
    AutosaveFiles::write (projectText ("Song_2.mydaw"), "Song_2", folder.file, at (3, 4), 5);
    auto source = AutosaveFiles::sourceOf (AutosaveFiles::files ("Song_2", folder.file)[0]);
    check (source.has_value() && source->projectFile == folder.file.getChildFile ("Song_2.mydaw") && source->date == at (3, 4), "the project it is of");

    // Up to 200 bytes of the name are in the file's.
    juce::String longName;
    for (int i = 0; i < 80; ++i)
        longName += juce::String::fromUTF8 ("長");
    check (AutosaveFiles::write (projectText (longName + ".mydaw"), longName, folder.file, at (1), 5), "a long name");
    const auto files = AutosaveFiles::files (longName, folder.file);
    check (files.size() == 1 && files[0].getFileName().getNumBytesAsUTF8() <= 255, "a name that is not too long");
    source = AutosaveFiles::sourceOf (files[0]);
    check (source.has_value() && source->projectFile.getFileNameWithoutExtension() == longName, "the full name");

    const auto autosaves = AutosaveFiles::folder (folder.file);
    const auto damaged = autosaves.getChildFile (AutosaveFiles::fileName ("Song", at (9)));
    damaged.replaceWithText ("{ \"autosaveOf\" : ");
    source = AutosaveFiles::sourceOf (damaged);
    check (source.has_value() && source->projectFile.getFileName() == "Song.mydaw", "a damaged one: by its name");
    damaged.replaceWithText ("{ \"autosaveOf\" : \"..\\\\other.mydaw\" }");
    source = AutosaveFiles::sourceOf (damaged);
    check (source.has_value() && source->projectFile == folder.file.getChildFile ("Song.mydaw"), "never outside the folder");

    const auto outside = folder.file.getChildFile (damaged.getFileName());
    damaged.copyFileTo (outside);
    check (! AutosaveFiles::sourceOf (outside).has_value(), "only in an autosave folder");
    check (! AutosaveFiles::sourceOf (autosaves.getChildFile ("autosave__2024_12_29_09_00_00.mydaw")).has_value(), "not without a name");
    check (! AutosaveFiles::sourceOf (autosaves.getChildFile ("Song.mydaw")).has_value(), "not an ordinary project");
}

void contents()
{
    auto d = ProjectDocument::makeDefault();
    const auto content = d.contentJSON();
    juce::StringArray errors;
    check (! d.toJSON().contains ("autosaveOf"), "only autosaves say what they are of");
    d.autosaveOf = "Song.mydaw";
    const auto read = ProjectDocument::fromJSON (d.toJSON(), errors);
    check (read.has_value() && read->autosaveOf == juce::String ("Song.mydaw"), "autosaveOf is kept");
    d.currentTime = 12.0;
    d.timelineScrollTime = 3.0;
    d.pixelsPerSecond = 200.0;
    d.trackHeightScale = 0.5;
    d.waveformVerticalScale = 4.0;
    d.selectedTrackId = d.tracks[1].id;
    d.tracks[0].selectedClipId = d.tracks[1].id;
    check (d.contentJSON() == content, "the view is no change");
    d.tracks[0].volume = 0.5f;
    check (d.contentJSON() != content, "a fader is one");
}

void inputs()
{
    TrackDocument t;
    const auto has = [&t] (const char* mode, int channel, int device)
    {
        t.channelMode = mode;
        t.inputChannelIndex = channel;
        return t.hasInput (device);
    };
    check (has ("Mono", 0, 2) && has ("Mono", 1, 2) && ! has ("Mono", 2, 2) && ! has ("Mono", 8, 8), "mono");
    check (has ("Stereo", 0, 2) && ! has ("Stereo", 2, 2) && ! has ("Stereo", 2, 3) && has ("Stereo", 2, 4), "stereo");
    check (has ("Stereo", 0, 1) && has ("Mono", 0, 1), "a one-channel device");
}

void sessions()
{
    const Folder folder;
    const auto records = folder.file.getChildFile ("Sessions");
    SessionLog log (records);
    const auto project = folder.file.getChildFile (juce::String::fromUTF8 ("曲.mydaw"));
    log.begin (project, Activity::opening, folder.file.getChildFile ("a.mydaw"));
    const auto own = records.getChildFile (juce::String ((juce::int64) ProcessUtils::currentProcessId()) + ".json");
    check (own.existsAsFile() && ProcessUtils::runningProcessStartTime (ProcessUtils::currentProcessId()) != 0, "recorded");
    check (! log.abandonedRecord().has_value(), "a running MyDAW is not reported");

    // The same process ID, given to another process since.
    auto record = *SessionRecord::fromJSON (own.loadFileAsString());
    check (record.projectFile == project && record.activity == Activity::opening && record.recoveredFrom.has_value(), "read back");
    record.processStart -= 1;
    record.openedAt = at (0);
    records.getChildFile ("1.json").replaceWithText (record.toJSON());
    record.openedAt = at (5);
    record.activity = Activity::recording;
    record.recoveredFrom.reset();
    records.getChildFile ("2.json").replaceWithText (record.toJSON());
    records.getChildFile ("3.json").replaceWithText ("{");
    const auto left = log.abandonedRecord();
    check (left.has_value() && left->activity == Activity::recording && left->openedAt == at (5) && ! left->recoveredFrom.has_value(), "the newest one left");

    log.setActivity (Activity::playing);
    log.setProject (folder.file.getChildFile ("New.mydaw"));
    record = *SessionRecord::fromJSON (own.loadFileAsString());
    check (record.activity == Activity::playing && record.projectName() == "New", "kept up to date");
    log.removeAbandoned();
    check (own.existsAsFile() && ! log.abandonedRecord().has_value(), "answered");
    log.end();
    check (! own.existsAsFile(), "a normal end");
    log.setActivity (Activity::stopped);
    check (! own.existsAsFile(), "nothing after the end");
}

void plans()
{
    const Folder folder;
    const auto project = folder.file.getChildFile ("Song.mydaw");
    const auto recordings = folder.file.getChildFile ("Recordings");
    const auto reports = folder.file.getChildFile ("Reports");
    recordings.createDirectory();
    reports.createDirectory();
    SessionRecord record;
    record.projectFile = project;
    record.openedAt = at (10);

    const auto plan = [&] { return RecoveryPlan (record, { reports, folder.file.getChildFile ("none") }); };
    check (plan().defaultChoice() == Choice::dontOpen && plan().choices().size() == 1, "nothing left");

    project.replaceWithText (projectText ({}, "Recordings/Used_001.wav"));
    project.setLastModificationTime (at (0));
    check (plan().defaultChoice() == Choice::openSaved && plan().choices().size() == 2, "only the project file");

    AutosaveFiles::write (projectText ("Song.mydaw"), "Song", folder.file, at (5), 20);
    check (! plan().autosave.has_value(), "an autosave of an earlier session");
    AutosaveFiles::write (projectText ("Song.mydaw", "Recordings\\Used_002.WAV"), "Song", folder.file, at (15), 20);
    check (plan().defaultChoice() == Choice::restore && plan().choices().size() == 3 && plan().autosave->date == at (15), "restore");
    AutosaveFiles::folder (folder.file).getChildFile (AutosaveFiles::fileName ("Song", at (20))).replaceWithText ("{");
    check (plan().hasUnreadableAutosave && plan().autosave->date == at (15), "past an unreadable one");

    project.setLastModificationTime (at (15, 0) + juce::RelativeTime (0.4));
    check (plan().defaultChoice() == Choice::restore, "within the same second");
    project.setLastModificationTime (at (16));
    check (plan().defaultChoice() == Choice::openSaved && plan().autosave.has_value(), "saved after it");
    project.setLastModificationTime (at (0));

    // Made now, long after the autosaves.
    record.openedAt = at (15);
    for (const auto* name : { "Used_001.wav", "Used_002.wav", "Take_10.wav", "Take_9.wav", "note.txt" })
        recordings.getChildFile (name).replaceWithText ("x");
    recordings.getChildFile ("Unused").createDirectory();
    recordings.getChildFile ("Unused").getChildFile ("Old.wav").replaceWithText ("x");
    check (plan().unusedRecordings == juce::StringArray { "Take_9.wav", "Take_10.wav" }, "recordings no clip uses");

    check (! plan().crashReport.has_value(), "no crash report");
    const auto before = reports.getChildFile ("AppCrash_MyDAW.exe_1"), after = reports.getChildFile ("MyDAW.exe.99.dmp");
    before.replaceWithText ("x");   // a file: JUCE cannot set the date of a folder on Windows
    before.setLastModificationTime (at (1));
    after.replaceWithText ("x");
    after.setLastModificationTime (at (30));
    reports.getChildFile ("AppCrash_Other.exe_1").createDirectory();
    check (plan().crashReport == std::optional<juce::File> (after), "the crash report of that time");
    const auto newest = reports.getChildFile ("AppCrash_MyDAW.exe_2");   // made now
    newest.createDirectory();
    check (plan().crashReport == std::optional<juce::File> (newest), "a report that is a folder, as Windows makes them");

    record.recoveredFrom = AutosaveFiles::files ("Song", folder.file)[0];
    record.openedAt = at (40);
    check (plan().autosave.has_value() && plan().autosave->date == at (5), "the one it was opened with");
    record.activity = Activity::opening;
    check (plan().failedWhileRestoring() && plan().defaultChoice() == Choice::dontOpen, "not again by itself");
}
} // namespace

int runRecoveryTests()
{
    names();
    sources();
    contents();
    inputs();
    sessions();
    plans();
    std::cout << "  autosave and recovery: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
