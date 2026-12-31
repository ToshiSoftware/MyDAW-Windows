// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of Strip Silence (SilenceStripping): which parts of a clip stay, what
// is drawn meanwhile, and clips that are cut together. Also which samples the
// waveforms keep.

#include "../Source/Models/ClipLayering.h"
#include "../Source/Models/SilenceStripping.h"
#include "../Source/Models/WaveformSampleWindows.h"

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

/** Values only a damaged project has must not end MyDAW or reach the loudspeakers. */
void damagedProjects()
{
    try
    {
        // Three years long: a value for every block of it would need 300 GB.
        const auto huge = levels (clipOf ("a", 0, 1e8), first).keptPieces ({ -50, 0.3, 0.05, 0.5 });
        check (isAt (huge, { { 0.95, 2.05 }, { 2.95, 3.55 }, { 4.95, 7.05 } }), "a clip far longer than its file");
        check (levels (clipOf ("a", 0, 10, 1e8), first).keptPieces ({ -50, 0.3, 0.05, 0.5 }).empty(), "a clip that starts far past its file");
    }
    catch (const std::exception& e)
    {
        check (false, juce::String ("a clip far longer than its file: ") + e.what());
    }
    // The first clip's file ends after 2 s, the other one's goes on.
    auto both = levels (clipOf ("a", 0, 10, 8), { { 8.5, 9, 0.6 } });
    both.merge (levels (clipOf ("b", 0, 10), { { 5, 6, 0.6 } }));
    check (isAt (both.keptPieces ({ -50, 0.3, 0, 0.5 }), { { 0.5, 1 }, { 5, 6 } }), "a longer file in the group is still heard");

    for (const double midpoint : { -1.0, 0.0, 1.0, 1.5, 1e300 })
        for (const double ramp : { 0.0, 0.001, 0.5, 1.0 })
        {
            const double gain = Fade::value ({ FadeCurve::Kind::bend, midpoint }, ramp);
            check (std::isfinite (gain) && gain >= 0.0 && gain <= 1.0, "a fade of shape " + juce::String (midpoint) + " at " + juce::String (ramp));
        }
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

/** Clips on screen that play different places of one file keep their samples side by side. */
void sampleWindows()
{
    auto window = [] (juce::int64 start, juce::int64 length, bool last = false)
    {
        auto w = std::make_shared<WaveformSampleWindow>();
        w->startFrame = start;
        w->combined.resize ((size_t) length);
        w->reachesFileEnd = last;
        return w;
    };
    auto covered = [] (WaveformSampleWindows& w, juce::int64 start, juce::int64 end, juce::int64 now)
    { return WaveformSampleWindows::covers (w.find (start, end, now), start, end); };

    WaveformSampleWindows w;
    check (w.find (0, 10, 0) == nullptr && ! covered (w, 0, 10, 0), "no samples yet");
    w.add (window (0, 3000), 0);
    w.add (window (9000, 3000, true), 0);
    check (covered (w, 1000, 2000, 1) && covered (w, 10000, 13000, 1) && ! covered (w, 5000, 6000, 1), "two places of a file");
    check (w.find (2900, 9500, 1)->startFrame == 9000, "the one with the most samples");
    w.add (window (0, 4000), 2);
    check (w.size() == 2 && covered (w, 3000, 4000, 2), "a larger one replaces what it holds");

    // Many places on screen at once stay, however much that is; the rest goes.
    WaveformSampleWindows many;
    const juce::int64 length = WaveformSampleWindows::maximumFrames / 4;
    for (int i = 0; i < 8; ++i)
        many.add (window (i * 2 * length, length), 100);
    bool all = true;
    for (int i = 0; i < 8; ++i)
        all = all && covered (many, i * 2 * length, i * 2 * length + 10, 200);
    check (many.size() == 8 && all, "everything on screen is kept");
    const juce::int64 later = 200 + WaveformSampleWindows::inUseTime + 1;
    check (covered (many, 0, 10, later), "one still drawn");
    many.add (window (100 * length, length), later);
    check (many.frames() <= WaveformSampleWindows::maximumFrames && covered (many, 0, 10, later) && covered (many, 100 * length, 100 * length + 10, later), "what is no longer drawn goes");
}
} // namespace

/** Returns the number of failures. */
int runSilenceTests()
{
    failures = 0;
    keptPieces();
    together();
    damagedProjects();
    preview();
    sampleWindows();
    std::cout << "  strip silence: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
