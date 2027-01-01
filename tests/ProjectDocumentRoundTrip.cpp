// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// .mydaw compatibility test. For every project file given on the command line
// (or every .mydaw in tests/fixtures):
//   1. it parses without errors;
//   2. writing it again keeps every key and value of the original
//      (numbers within a small tolerance; "version" becomes the current one);
//   3. writing it twice gives the same text (the output is stable).
// The default document is checked the same way.
//
// Usage: MyDAWTests [file.mydaw | folder] ...

#include "../Source/Models/Json.h"
#include "../Source/Models/ProjectDocument.h"

#include <juce_core/juce_core.h>

#include <cmath>
#include <iostream>

int runMixingTests();   // MixingTests.cpp
int runPluginTests();   // PluginTests.cpp
int runMIDITests();     // MIDITests.cpp
int runBuiltInTests (const juce::Array<juce::File>& projects);  // BuiltInTests.cpp
int runExportTests();    // ExportTests.cpp
int runLayeringTests();
int runAutomaticFadeTests();
int runSilenceTests();
int runTakeTests();
int runFolderGroupTests();
int runChannelMeterTests();
int runTempoMapTests();
int runClipPitchTests();
int runARATests();
int runRecoveryTests();

namespace
{
int failures = 0;

void fail (const juce::String& where, const juce::String& message)
{
    ++failures;
    std::cout << "  FAIL " << where << ": " << message << std::endl;
}

bool isNumber (const juce::var& v) { return v.isInt() || v.isInt64() || v.isDouble(); }

/** Every value in original must be in written. */
void compare (const juce::var& original, const juce::var& written, const juce::String& path, const juce::String& file)
{
    if (isNumber (original) && isNumber (written))
    {
        const auto a = (double) original;
        const auto b = (double) written;
        if (std::abs (a - b) > 1.0e-6 * juce::jmax (1.0, std::abs (a)))
            fail (file, path + ": " + juce::String (a, 10) + " became " + juce::String (b, 10));
        if ((original.isInt() || original.isInt64()) && written.isDouble())
            fail (file, path + ": an integer became a double");
        return;
    }
    if (auto* object = original.getDynamicObject())
    {
        auto* other = written.getDynamicObject();
        if (other == nullptr)
        {
            fail (file, path + ": object became " + juce::JSON::toString (written, true));
            return;
        }
        for (const auto& property : object->getProperties())
        {
            const auto name = property.name.toString();
            if (path.isEmpty() && name == "version")
                continue;
            if (! other->hasProperty (property.name))
            {
                fail (file, path + "/" + name + ": missing after saving");
                continue;
            }
            compare (property.value, other->getProperty (property.name), path + "/" + name, file);
        }
        return;
    }
    if (auto* array = original.getArray())
    {
        auto* other = written.getArray();
        if (other == nullptr || other->size() != array->size())
        {
            fail (file, path + ": array changed size");
            return;
        }
        for (int i = 0; i < array->size(); ++i)
            compare (array->getReference (i), other->getReference (i), path + "[" + juce::String (i) + "]", file);
        return;
    }
    if (original != written)
        fail (file, path + ": " + original.toString() + " became " + written.toString());
}

void checkText (const juce::String& text, const juce::String& name)
{
    std::cout << name << std::endl;
    juce::StringArray errors;
    const auto doc = mydaw::ProjectDocument::fromJSON (text, errors);
    if (! doc)
    {
        fail (name, "could not be read: " + errors.joinIntoString ("; "));
        return;
    }
    for (const auto& e : errors)
        std::cout << "  note: " << e << std::endl;

    const auto written = doc->toJSON();
    // MYDAW_TEST_DUMP=<folder>: also write the output there, to look at.
    const auto dump = juce::SystemStats::getEnvironmentVariable ("MYDAW_TEST_DUMP", {});
    if (dump.isNotEmpty())
        juce::File (dump).getChildFile (juce::File::createLegalFileName (juce::File (name).getFileName())).replaceWithText (written, false, false, "\n");
    compare (juce::JSON::parse (text), juce::JSON::parse (written), {}, name);

    juce::StringArray errors2;
    const auto again = mydaw::ProjectDocument::fromJSON (written, errors2);
    if (! again)
        fail (name, "the written file could not be read: " + errors2.joinIntoString ("; "));
    else if (again->toJSON() != written)
        fail (name, "writing twice gives different text");

    std::cout << "  " << doc->tracks.size() << " tracks, " << written.length() << " characters written" << std::endl;
}
} // namespace

int main (int argc, char* argv[])
{
    juce::Array<juce::File> files;
    auto addPath = [&files] (const juce::File& f)
    {
        if (f.isDirectory())
            files.addArray (f.findChildFiles (juce::File::findFiles, true, "*.mydaw"));
        else
            files.add (f);
    };
    for (int i = 1; i < argc; ++i)
        addPath (juce::File::getCurrentWorkingDirectory().getChildFile (juce::String::fromUTF8 (argv[i])));
#ifdef MYDAW_TEST_FIXTURES
    if (argc <= 1)
        addPath (juce::File (juce::String::fromUTF8 (MYDAW_TEST_FIXTURES)));
#endif

    checkText (mydaw::ProjectDocument::makeDefault().toJSON(), "(default document)");
    for (const auto& file : files)
        checkText (file.loadFileAsString(), file.getFullPathName());

    {
        juce::StringArray errors;
        const auto deep = "{\"x\":" + juce::String::repeatedString ("[", 200000) + juce::String::repeatedString ("]", 200000) + "}";
        if (mydaw::ProjectDocument::fromJSON (deep, errors) || errors.isEmpty())
            fail ("(deep file)", "arrays nested too deeply are not refused");
        if (mydaw::json::isNestedTooDeeply ("{\"a\":\"" + juce::String::repeatedString ("[", 300) + "\\\"[\",\"b\":[1]}"))
            fail ("(brackets in a string)", "taken for nesting");
    }

    {
        // Values no project has: read into the limits, saved, and read again.
        using namespace mydaw;
        auto extreme = ProjectDocument::makeDefault();
        for (const double value : { 1e300, -1e300, 2e8 })
        {
            const double limit = value > 0 ? 1e8 : 0.0;
            extreme.punchRange.startBeat = extreme.punchRange.endBeat = value;
            extreme.songRange.startBeat = 4.0;
            extreme.songRange.endBeat = value;
            VolumeAutomationPoint point;
            point.id = juce::Uuid().toDashedString().toUpperCase();
            point.time = value;
            extreme.masterVolumeAutomation = { point };
            ChordEvent chord;
            chord.id = point.id;
            chord.name = "C";
            chord.startBeat = 8.0;
            chord.lengthBeats = std::abs (value);
            extreme.chordTrack = ChordTrackDocument { { chord } };
            juce::StringArray errors;
            const auto read = ProjectDocument::fromJSON (extreme.toJSON(), errors);
            if (! read || read->punchRange.startBeat != limit || read->punchRange.endBeat != limit
                || read->songRange.startBeat != 4.0 || read->songRange.endBeat != limit
                || read->masterVolumeAutomation.size() != 1 || read->masterVolumeAutomation.front().time != limit
                || ! read->chordTrack || read->chordTrack->chords.size() != 1 || read->chordTrack->chords.front().lengthBeats != 1e8
                || ! ProjectDocument::fromJSON (read->toJSON(), errors))
                fail ("(extreme values)", "not kept within the limits: " + juce::String (value));
        }
    }

    failures += runMixingTests();
    failures += runPluginTests();
    failures += runMIDITests();
    failures += runBuiltInTests (files);
    failures += runExportTests();
    failures += runLayeringTests();
    failures += runAutomaticFadeTests();
    failures += runSilenceTests();
    failures += runTakeTests();
    failures += runFolderGroupTests();
    failures += runChannelMeterTests();
    failures += runRecoveryTests();
    failures += runTempoMapTests();
    failures += runClipPitchTests();
    failures += runARATests();
    std::cout << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << " - " << files.size() << " file(s)" << std::endl;
    return failures == 0 ? 0 : 1;
}
