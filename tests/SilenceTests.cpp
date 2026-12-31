// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of Strip Silence (SilenceStripping): which parts of a clip stay, what
// is drawn meanwhile, and clips that are cut together.

#include "../Source/Models/ClipLayering.h"
#include "../Source/Models/SilenceStripping.h"

#include <cmath>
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

struct Sound
{
    double start, end, level;
};

constexpr int blockSize = 64;
constexpr double rate = 48000.0;

/** The peaks of a 10 s file with these sounds over a noise floor of -66 dB. */
std::vector<std::vector<juce::int16>> file (const std::vector<Sound>& sounds)
{
    std::vector<juce::int16> peaks;
    for (int block = 0; block < 7500; ++block)
    {
        const double time = (block + 0.5) * blockSize / rate;
        double level = 0.0005;
        for (const auto& s : sounds)
            if (time >= s.start && time < s.end)
                level = s.level;
        peaks.push_back ((juce::int16) std::floor (-level * 32767.0));
        peaks.push_back ((juce::int16) std::ceil (level * 32767.0));
    }
    return { peaks };
}

ClipDocument clipOf (const char* id, double start, double duration, double source = 0.0)
{
    ClipDocument c;
    c.id = id;
    c.startTime = start;
    c.duration = duration;
    c.sourceStartTime = source;
    c.originalDuration = 10.0;
    return c;
}

const std::vector<Sound> first { { 1, 2, 0.6 }, { 3, 3.5, 0.05 }, { 5, 6, 0.6 }, { 6.2, 7, 0.6 } }, second { { 1.5, 2.5, 0.6 }, { 5, 7, 0.6 } };

ClipLevels levels (const ClipDocument& c, const std::vector<Sound>& sounds) { return *ClipLevels::make (c, file (sounds), blockSize, rate); }

bool isAt (const std::vector<KeptPiece>& pieces, const std::vector<std::pair<double, double>>& expected)
{
    if (pieces.size() != expected.size())
        return false;
    for (size_t i = 0; i < pieces.size(); ++i)
        if (std::abs (pieces[i].start - expected[i].first) > 0.004 || std::abs (pieces[i].end - expected[i].second) > 0.004)
            return false;
    return true;
}

void keptPieces()
{
    const auto whole = levels (clipOf ("a", 0, 10), first);
    check (isAt (whole.keptPieces ({ -50, 0.3, 0.05, 0.5 }), { { 0.95, 2.05 }, { 2.95, 3.55 }, { 4.95, 7.05 } }), "the fades lie outside the sound");
    check (whole.keptPieces ({ -20, 0.3, 0.05, 0.5 }).size() == 2, "a higher threshold takes the quiet sound");
    check (whole.keptPieces ({ -20, 0.1, 0.05, 0.5 }).size() == 3, "a shorter silence splits more");
    check (whole.keptPieces ({ -20, 0.1, 0.12, 0.5 }).size() == 2, "fades that would fill the gap keep it");
    check (whole.keptPieces ({ 0, 0.3, 0.05, 0.5 }).empty(), "all silent");

    const auto part = levels (clipOf ("a", 0, 4, 1.5), first).keptPieces ({ -50, 0.3, 0.02, 0.5 });
    check (isAt (part, { { 0, 0.52 }, { 1.48, 2.02 }, { 3.48, 4 } }) && ! part[0].isCutAtStart && part[0].isCutAtEnd && ! part[2].isCutAtEnd, "the clip's own ends stay");
    auto quiet = clipOf ("a", 0, 10);
    quiet.gainDB = -30.0;
    check (levels (quiet, first).keptPieces ({ -50, 0.3, 0.02, 0.5 }).size() == 2, "the level includes the clip's gain");
    check (levels (clipOf ("a", 0, 20), { { 1, 2, 0.6 } }).keptPieces ({ -50, 0.3, 0, 0.5 }).size() == 1, "past the file's end is silence");
    const auto tick = levels (clipOf ("a", 0, 10), { { 4, 4.002, 0.6 } }).keptPieces ({ -50, 0.3, 0, 0.5 });
    check (tick.size() == 1 && tick[0].end - tick[0].start > 0.02, "a short sound is widened to a clip's least length");
    check (! ClipLevels::make (clipOf ("a", 0, 10), {}, blockSize, rate).has_value(), "no peaks yet");
}

void together()
{
    auto both = levels (clipOf ("a", 0, 10), first);
    both.merge (levels (clipOf ("b", 0, 10), second));
    check (isAt (both.keptPieces ({ -50, 0.3, 0, 0.5 }), { { 1, 2.5 }, { 3, 3.5 }, { 5, 7 } }), "silent only where both are");
}

void preview()
{
    ProjectDocument doc;
    doc.tracks.resize (1);
    doc.tracks[0].id = "T";
    auto c = clipOf ("a", 2, 4, 1.5);
    c.fadeInDuration = 0.1;
    c.fadeOutDuration = 0.2;
    doc.tracks[0].clips = { c };
    SilencePreview p (doc, { { { { "T", "a" } }, levels (c, first) } }, { -50, 0.3, 0.02, 0.3 });
    check (p.pieceCount() == 3 && p.clipCount() == 1 && p.changesAnything() && ! p.isAllSilent() && std::abs (p.removedDuration() - 2.42) < 0.02, "counts");
    const auto* cuts = p.cutsOf ("a");
    check (cuts != nullptr && p.cutsOf ("b") == nullptr, "cuts by clip");
    check (cuts->pieces[0].fadeIn == 0.1 && cuts->pieces[0].fadeOut == 0.02 && cuts->pieces[2].fadeOut == 0.2
               && Fade::equal (cuts->pieces[0].fadeOutCurve, { FadeCurve::Kind::bend, 0.3 }), "own fades at own ends");
    check (! cuts->gain (1.0).has_value() && cuts->gain (0.3) == 1.0 && std::abs (*cuts->gain (cuts->pieces[0].end - 0.01) - 0.3) < 1e-6, "gain");
    p.setSettings (doc, { -90, 5, 0.02, 0.5 });
    check (! p.changesAnything() && p.pieceCount() == 1, "nothing to remove");
    check (p.isCurrent (doc), "current");
    doc.tracks[0].clips[0].gainDB = 1.0;
    check (! p.isCurrent (doc), "changed meanwhile");
}
} // namespace

/** Returns the number of failures. */
int runSilenceTests()
{
    failures = 0;
    keptPieces();
    together();
    preview();
    std::cout << "  strip silence: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
