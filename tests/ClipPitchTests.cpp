// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of changing a clip's pitch: the values, the names of the converted
// copies, the conversion itself and the project file. The values marked "Mac"
// were made by the Mac version: a project must find the same copies on both.

#include "../Source/Audio/BasePitch.h"
#include "../Source/Audio/TimeStretch.h"
#include "../Source/Models/ClipPitchEditing.h"
#include "../Source/Models/ProjectDocument.h"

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

void values()
{
    std::cout << "ClipPitch" << std::endl;
    check (! ClipPitch::make (0.0, true) && ! ClipPitch::make (0.4, false), "no change is no ClipPitch");
    check (ClipPitch::make (1300.0, false)->cents == 1200 && ClipPitch::make (-5000.0, false)->cents == -1200, "kept within an octave");
    for (const auto& [cents, keeps, label] : { std::tuple (5, false, "+0.05"), std::tuple (-20, false, "\xe2\x88\x92" "0.2"), std::tuple (100, true, "+1 F"),
                                               std::tuple (305, true, "+3.05 F"), std::tuple (-1200, false, "\xe2\x88\x92" "12"), std::tuple (250, true, "+2.5 F") })
        check (ClipPitch::make (cents, keeps)->label() == juce::String::fromUTF8 (label), juce::String ("Mac: label of ") + juce::String (cents));

    ClipTempo tempo;
    tempo.tempos = { { 0, 120.0 } };
    tempo.origin = -8.0;
    const juce::String a = "Recordings/a.wav";
    const auto name = ClipWarp (tempo, tempo.tempos, 0.0, 5.0).fileName (a, { a }, 16.0, 5.0, ClipPitch::make (18.0, false));
    check (name == "a_4caeb9d81e.wav", "Mac: the copy's name, got " + name);
}

void editor()
{
    std::cout << "ClipPitchEditor" << std::endl;
    ClipPitchEditor one ({ { "x" } }, { std::nullopt });
    check (one.semitones() == 0 && one.cents() == 0 && one.keepsFormants == false, "a clip as it was recorded shows 0");
    one.setSemitones (-2);
    one.setCents (18);
    check (one.changing (std::nullopt)->cents == -182, "semitones and cents together");
    one.setSemitones (12);
    check (one.changing (std::nullopt)->cents == 1200, "no more than 12 semitones in all");
    one.resetToZero();
    check (! one.changing (ClipPitch::make (300.0, false)), "0 goes back to the recording");

    ClipPitchEditor two ({ { "x" }, { "y" } }, { ClipPitch::make (18.0, false), ClipPitch::make (50.0, true) });
    check (two.clipCount() == 2 && two.semitones() == 0 && ! two.cents() && ! two.keepsFormants, "what differs is empty");
    two.setSemitones (2);
    check (two.changing (ClipPitch::make (18.0, false)) == ClipPitch::make (218.0, false)
               && two.changing (ClipPitch::make (50.0, true)) == ClipPitch::make (250.0, true), "and stays as it is in each clip");

    for (const auto& [text, value] : { std::pair ("+3", 3), std::pair ("-12", -12), std::pair ("\xe2\x88\x92" "5", -5),
                                       std::pair ("\xef\xbc\x91\xef\xbc\x92", 12), std::pair (" \xe3\x83\xbc\xef\xbc\x92 ", -2) })
        check (ClipPitchEditor::number (juce::String::fromUTF8 (text)) == value, juce::String ("typed ") + juce::String::fromUTF8 (text));
    check (! ClipPitchEditor::number ("abc") && ! ClipPitchEditor::number (""), "no number");
    for (const auto& [frequency, text] : { std::pair (440.0, "A4 \xc2\xb1" "0"), std::pair (219.0, "A3 \xe2\x88\x92" "8"), std::pair (466.5, "A\xe2\x99\xaf" "4 +1") })
        check (ClipPitchEditor::nameOfFrequency (frequency) == juce::String::fromUTF8 (text), "Mac: name of " + juce::String (frequency) + " Hz");
}

void writeWav (const juce::File& file, const juce::AudioBuffer<float>& audio, double rate)
{
    std::unique_ptr<juce::OutputStream> stream (file.createOutputStream());
    auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (rate).withNumChannels (1).withBitsPerSample (24));
    writer->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
}

void conversion()
{
    std::cout << "Pitch conversion" << std::endl;
    constexpr double rate = 48000.0;
    const juce::TemporaryFile original (".wav"), copy (".wav");
    juce::AudioBuffer<float> audio (1, (int) (12.0 * rate));
    for (int i = 0; i < audio.getNumSamples(); ++i)
    {
        float v = 0.0f;
        for (int h = 1; h <= 5; ++h)
            v += (float) std::sin (juce::MathConstants<double>::twoPi * 220.0 * h * i / rate) / (float) h;
        audio.setSample (0, i, 0.2f * v);
    }
    writeWav (original.getFile(), audio, rate);
    const auto before = BasePitch::steadyPitch (original.getFile(), 2.0, 1.0);
    check (before && near (*before, 220.0, 0.3), "the pitch of the recording");

    ClipTempo tempo;
    tempo.tempos = { { 0, 120.0 } };
    for (const auto& [cents, keeps] : { std::pair (18, false), std::pair (-300, true), std::pair (1200, false) })
    {
        copy.getFile().deleteFile();   // a copy that is there is kept
        // Seconds 3 to 9 of it, at its own tempo.
        const StretchJob job { { original.getFile() }, { copy.getFile() }, ClipWarp (tempo, tempo.tempos, 0.0, 3.0), 6.0, 3.0, ClipPitch::make (cents, keeps) };
        const auto result = renderStretched (job, [] (double) { return true; });
        check (result.wasOk(), "it is written: " + result.getErrorMessage());
        const std::unique_ptr<juce::AudioFormatReader> reader (juce::WavAudioFormat().createReaderFor (copy.getFile().createInputStream().release(), true));
        check (reader != nullptr && near ((double) reader->lengthInSamples, 6.0 * rate, 1.0), "as long as the part, " + juce::String (cents));
        const auto after = BasePitch::steadyPitch (copy.getFile(), 2.0, 1.0);
        const double heard = after ? 1200.0 * std::log2 (*after / 220.0) : 0.0;
        check (after && near (heard, cents, 2.0), juce::String (cents) + " cents, heard " + juce::String (heard, 2));
    }
}

void document()
{
    std::cout << "Pitch in the project file" << std::endl;
    ProjectDocument d;
    TrackDocument t;
    t.id = "11111111-1111-1111-1111-111111111111";
    t.kind = "audio";
    ClipDocument c;
    c.id = "22222222-2222-2222-2222-222222222222";
    c.filePath = "Recordings/Stretched/a_4caeb9d81e.wav";
    c.duration = 6.0;
    c.tempo = ClipTempo();
    c.tempo->tempos = { { 0, 120.0 } };
    c.tempo->pitch = ClipPitch::make (18.0, true);
    c.tempo->rendered = ClipTempo::Rendered { "Recordings/a.wav", { "Recordings/a.wav" }, 5.0, 16.0, c.tempo->pitch, c.tempo->tempos, 0.0 };
    t.clips = { c };
    d.tracks = { t };
    d.punchRange.repeats = true;
    juce::StringArray errors;
    const auto read = ProjectDocument::fromJSON (d.toJSON(), errors);
    check (read && read->tracks.size() == 1 && read->tracks[0].clips.size() == 1 && read->tracks[0].clips[0].tempo == c.tempo, "written and read again " + errors.joinIntoString (" "));
    check (d.versionToWrite() == 10, "version 10 with a changed pitch");
    d.tracks[0].clips[0].tempo->pitch.reset();
    d.tracks[0].clips[0].tempo->rendered.reset();
    check (d.versionToWrite() < 10, "an older version without");
    check (read && read->punchRange.repeats && ! read->punchRange.enabled, "the repeat of the range");
    d.punchRange.enabled = true;
    const auto both = ProjectDocument::fromJSON (d.toJSON(), errors);
    check (both && both->punchRange.enabled && ! both->punchRange.repeats, "never together with the punch");
}
} // namespace

int runClipPitchTests()
{
    failures = 0;
    values();
    editor();
    conversion();
    document();
    std::cout << "  clip pitch: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
