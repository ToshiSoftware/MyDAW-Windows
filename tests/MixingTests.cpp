// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the mixer's arithmetic (phase 4): the fader taper and its labels,
// the volume automation scale, and which tracks and FX channels are heard
// with mute and solo (Audibility, the Mac version's audibility()).

#include "../Source/Models/Audibility.h"
#include "../Source/Models/MixerScale.h"
#include "../Source/Models/VolumeAutomation.h"

#include <cmath>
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

bool near (double a, double b, double tolerance = 1.0e-4) { return std::abs (a - b) <= tolerance; }

void mixerScale()
{
    using namespace mydaw;
    std::cout << "MixerScale" << std::endl;
    check (near (MixerScale::fraction (0.0), 0.84), "0 dB sits at 84 %");
    check (near (MixerScale::fraction (6.0), 1.0), "+6 dB at the top");
    check (near (MixerScale::fraction (-96.0), 0.0), "-96 dB at the bottom");
    check (near (MixerScale::fraction (-9.0), (0.551 + 0.68) / 2.0), "between the taper points: linear");
    for (double db : { -60.0, -30.0, -10.0, -3.0, 0.0, 2.5, 6.0 })
        check (near (MixerScale::decibelsForFraction (MixerScale::fraction (db)), db, 1.0e-6), "taper round trip at " + juce::String (db));
    check (MixerScale::gain (-96.0) == 0.0f, "the floor is silence");
    check (near (MixerScale::gainForFraction (MixerScale::fractionForGain (0.5f)), 0.5, 1.0e-5), "gain round trip");

    check (MixerScale::label (1.0f) == "0dB", "label 0dB, got " + MixerScale::label (1.0f));
    check (MixerScale::label (0.0f) == juce::String::fromUTF8 ("-\xe2\x88\x9e"), "label -inf, got " + MixerScale::label (0.0f));
    check (MixerScale::label (MixerScale::gain (1.5)) == "+1.5", "label +1.5, got " + MixerScale::label (MixerScale::gain (1.5)));
    check (MixerScale::label (MixerScale::gain (-3.0)) == "-3.0", "label -3.0, got " + MixerScale::label (MixerScale::gain (-3.0)));

    auto parsed = [] (const char* text) { return MixerScale::parseGain (juce::String::fromUTF8 (text)); };
    check (parsed ("-6") && near (*parsed ("-6"), MixerScale::gain (-6.0), 1.0e-6), "parse -6");
    check (parsed ("+2dB") && near (*parsed ("+2dB"), MixerScale::gain (2.0), 1.0e-6), "parse +2dB");
    check (parsed ("12") && near (*parsed ("12"), MixerGain::maximum, 1.0e-6), "parse caps at +6 dB");
    check (parsed ("-inf") && *parsed ("-inf") == 0.0f, "parse -inf");
    check (parsed ("-\xe2\x88\x9e") && *parsed ("-\xe2\x88\x9e") == 0.0f, "parse -\xe2\x88\x9e");
    check (! parsed ("abc"), "parse rejects text");

    check (MixerScale::panLabel (0.0f) == "<C>", "pan <C>");
    check (MixerScale::panLabel (-0.56f) == "L56", "pan L56, got " + MixerScale::panLabel (-0.56f));
    check (MixerScale::panLabel (0.2f) == "R20", "pan R20, got " + MixerScale::panLabel (0.2f));
    check (MixerScale::parsePan ("L56") && near (*MixerScale::parsePan ("L56"), -0.56), "parse L56");
    check (MixerScale::parsePan ("R20") && near (*MixerScale::parsePan ("R20"), 0.2), "parse R20");
    check (MixerScale::parsePan ("C") && *MixerScale::parsePan ("C") == 0.0f, "parse C");
}

void automationScale()
{
    using namespace mydaw;
    namespace S = VolumeAutomationScale;
    std::cout << "VolumeAutomationScale" << std::endl;
    check (near (S::gain (1.0), std::pow (10.0, 12.0 / 20.0), 1.0e-6), "the top is +12 dB");
    check (S::gain (0.0) == 0.0, "the bottom is silence");
    check (near (S::gain (S::unityLevel()), 1.0, 1.0e-6), "unity level is 0 dB");
    check (near (S::gain (S::levelForDB (-24.0)), std::pow (10.0, -24.0 / 20.0), 1.0e-6), "-24 dB round trip");
    check (S::text (S::unityLevel()) == "+0.0 dB" || S::text (S::unityLevel()) == "0.0 dB", "unity text, got " + S::text (S::unityLevel()));
    check (S::text (0.0) == juce::String::fromUTF8 ("-\xe2\x88\x9e dB"), "silence text, got " + S::text (0.0));
    check (S::parse ("-6") && near (S::gain (*S::parse ("-6")), std::pow (10.0, -6.0 / 20.0), 1.0e-6), "parse -6");
    check (S::parse ("-inf") && *S::parse ("-inf") == 0.0, "parse -inf");

    std::vector<VolumeAutomationPoint> points;
    check (near (S::levelAt (3.0, points), S::unityLevel()), "no dots: unity");
    VolumeAutomationPoint a, b;
    a.time = 1.0; a.level = 0.2;
    b.time = 3.0; b.level = 0.6;
    points = { a, b };
    check (near (S::levelAt (0.0, points), 0.2), "held before the first dot");
    check (near (S::levelAt (2.0, points), 0.4), "linear between dots");
    check (near (S::levelAt (9.0, points), 0.6), "held after the last dot");

    // Several dots together.
    const std::vector<VolumeAutomationPoint> line { { "a", 1.0, 0.2, 0.5 }, { "b", 3.0, 0.6, -0.4 }, { "c", 5.0, 0.4, 0.3 }, { "d", 8.0, 0.1, 0.0 } };
    check (near (S::groupTimeOffset (10.0, { "b", "c" }, { &line }, 0.001), 2.999), "stops before the next dot not selected");
    check (near (S::groupTimeOffset (-10.0, { "b", "c" }, { &line }, 0.001), -1.999), "and after the one before");
    check (near (S::groupTimeOffset (-10.0, { "a", "b" }, { &line }, 0.001), -1.0), "and at the start of the song");
    check (near (S::groupTimeOffset (10.0, { "a", "b", "c", "d" }, { &line }, 0.001), 10.0), "free when all are selected");
    const auto copied = S::copies ({ "a", "b", "d" }, line);
    check (copied.size() == 3 && copied[0].curve == 0.5 && copied[1].curve == 0.0 && copied[2].curve == 0.0, "a curve is copied only with the dot it leads to");
    check (copied[0].id != "a" && copied[0].id != copied[1].id && copied[1].level == 0.6, "copies are new dots");
    const std::vector<VolumeAutomationPoint> pasted { { "x", 3.0, 0.9, 0.0 }, { "y", 6.0, 0.8, 0.0 } };
    const auto replaced = S::lineReplacedBy (line, pasted, 0.001);
    check (replaced.size() == 4 && replaced[0].id == "a" && replaced[1].id == "x" && replaced[2].id == "y" && replaced[3].id == "d", "a paste replaces the dots in its time");
    check (near (S::laneY (1.0, 100.0), 6.0) && near (S::laneY (0.0, 100.0), 94.0), "place in the lane");
}

mydaw::TrackDocument makeTrack (const juce::String& id)
{
    mydaw::TrackDocument t;
    t.id = id;
    t.name = id;
    return t;
}

void audibility()
{
    using namespace mydaw;
    std::cout << "Audibility" << std::endl;
    ProjectDocument doc;
    doc.tracks = { makeTrack ("a"), makeTrack ("b"), makeTrack ("c") };
    FXChannelDocument fx;
    fx.id = "fx";
    doc.fxChannels = { fx };
    FXSend send;
    send.fxChannelID = "fx";
    send.level = 1.0f;
    doc.tracks[1].fxSends = { send };

    auto heard = Audibility::of (doc);
    check (heard.tracks.size() == 3 && heard.dryTracks.size() == 3 && heard.fxChannels.count ("fx") == 1, "no solo: everything");

    doc.tracks[0].isMuted = true;
    heard = Audibility::of (doc);
    check (heard.tracks.count ("a") == 0 && heard.dryTracks.count ("a") == 0, "a muted track is silent");
    doc.tracks[0].isMuted = false;

    // Solo on a track: only it, and the FX channels it sends to.
    doc.tracks[1].isSoloed = true;
    heard = Audibility::of (doc);
    check (heard.dryTracks == std::set<juce::String> { "b" }, "track solo: only b dry");
    check (heard.fxChannels.count ("fx") == 1, "track solo: its FX return is heard");
    doc.tracks[1].isSoloed = false;

    doc.tracks[2].isSoloed = true;
    heard = Audibility::of (doc);
    check (heard.fxChannels.empty(), "solo of a track without sends: the FX is silent");
    doc.tracks[2].isSoloed = false;

    // FX solo: only its return; the sending track plays into it, not dry.
    doc.fxChannels[0].isSoloed = true;
    heard = Audibility::of (doc);
    check (heard.dryTracks.empty(), "FX solo: no dry track");
    check (heard.tracks == std::set<juce::String> { "b" }, "FX solo: the sending track feeds it");
    check (heard.fxChannels.count ("fx") == 1, "FX solo: its return");
    doc.tracks[1].fxSends[0].enabled = false;
    heard = Audibility::of (doc);
    check (heard.tracks.empty(), "a disabled send does not feed the soloed FX");
    doc.tracks[1].fxSends[0].enabled = true;
    doc.fxChannels[0].isSoloed = false;

    // A folder's mute and solo reach its tracks.
    TrackFolderDocument folder;
    folder.id = "f";
    doc.folders = { folder };
    doc.tracks[0].folderID = juce::String ("f");
    doc.folders[0].isMuted = true;
    heard = Audibility::of (doc);
    check (heard.tracks.count ("a") == 0, "folder mute");
    doc.folders[0].isMuted = false;
    doc.folders[0].isSoloed = true;
    heard = Audibility::of (doc);
    check (heard.dryTracks == std::set<juce::String> { "a" }, "folder solo");

    doc.fxChannels[0].isMuted = true;
    heard = Audibility::of (doc);
    check (heard.fxChannels.empty(), "a muted FX channel is silent");
}
} // namespace

/** Returns the number of failures. */
int runMixingTests()
{
    failures = 0;
    mixerScale();
    automationScale();
    audibility();
    std::cout << "  mixing: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
