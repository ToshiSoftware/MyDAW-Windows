// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the clip layer order (Bring This Clip to Top) and of the fades
// given to clip edges that newly overlap another clip (ClipLayering).

#include "../Source/Models/ClipEditing.h"
#include "../Source/Models/ClipLayering.h"

#include <cmath>
#include <iostream>

namespace
{
using namespace mydaw;
using Clips = std::vector<ClipDocument>;

int failures = 0;

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

/** A clip of file from start to end on the timeline; origin is where the file's first sample lies. */
ClipDocument make (const char* id, double start, double end, const char* file, double fadeIn = 0.0, double fadeOut = 0.0,
                   double origin = 0.0)
{
    ClipDocument c;
    c.id = id;
    c.filePath = file;
    c.startTime = start;
    c.sourceStartTime = start - origin;
    c.duration = end - start;
    c.originalDuration = 100.0;
    c.fadeInDuration = fadeIn;
    c.fadeOutDuration = fadeOut;
    return c;
}

/** "A-" for a fade needed at the end of A, "+B" at the start of B. */
juce::String need (const Clips& before, const Clips& after)
{
    juce::StringArray result;
    for (const auto& s : ClipLayering::seamsNeedingFade (before, after))
        result.add ((s.atStart ? "+" + s.clipID : s.clipID + "-") + (s.isContinuous ? "=" : ""));
    return result.joinIntoString (" ");
}

void layerOrder()
{
    const std::vector<juce::String> ids { "A", "C", "B", "D" };
    check (ClipLayering::raising ({ "A", "B" }, "A", ids) == std::vector<juce::String> { "C", "D", "B", "A" }, "the clicked clip ends on top");
    check (ClipLayering::raising ({ "A", "B" }, {}, ids) == std::vector<juce::String> { "C", "D", "A", "B" }, "raised clips keep their order");
    Clips clips { make ("A", 0, 8, "f"), make ("B", 8, 20, "f") };
    check (ClipLayering::raiseClips (clips, { "A" }, "A") && clips[0].id == "B" && clips[1].id == "A", "raise A");
    check (! ClipLayering::raiseClips (clips, { "A" }, "A"), "already on top");

    const auto spans = ClipLayering::spans ({ make ("A", 5, 15, "f"), make ("B", 0, 10, "g"), make ("C", 10, 30, "h") });
    check (ClipLayering::hiddenClips (spans, "C") == std::vector<juce::String> { "A" }, "hidden by two clips together");
    check (ClipLayering::hiddenClips (spans, "A").empty(), "nothing below the bottom clip");
}

void newSeams()
{
    const Clips split { make ("A", 0, 8, "f"), make ("B", 8, 20, "f") };
    check (need ({ make ("A", 0, 20, "f") }, split) == "", "a split adds nothing");
    check (need ({ split[1], split[0] }, { split[1], make ("A", 0, 10, "f") }) == "A-=", "A on top, extended");
    check (need (split, { split[0], make ("B", 7, 20, "f") }) == "+B=", "B on top, extended");
    const auto b = make ("B", 8, 20, "g"), c = make ("C", 0, 30, "g"), upper = make ("C", 5, 30, "g");
    check (need ({ make ("A", 0, 10, "f"), b }, { b, make ("A", 0, 10, "f") }) == "A-", "raise A");
    check (need ({ make ("A", 0, 10, "f", 0, 1), b }, { b, make ("A", 0, 10, "f", 0, 1) }) == "", "an existing fade is kept");
    check (need ({ make ("A", 0, 10, "f", 0, 3), b }, { b, make ("A", 0, 10, "f", 0, 3) }) == "+B", "B begins under A's long fade");
    check (need ({ c, make ("A", 0, 20, "f") }, { c, split[0], split[1] }) == "", "split above another clip");
    check (need ({ make ("A", 0, 20, "f"), upper }, { make ("A", 0, 3, "f"), make ("B", 3, 20, "f"), upper }) == "", "split of the lower clip");
    check (need ({ c, make ("A", 5, 20, "f") }, { c, make ("A", 5, 8, "f"), make ("B", 8, 20, "f") }) == "", "a hard cut stays when split elsewhere");
    check (need ({ c, make ("A", 5, 20, "f") }, { c, make ("A", 6, 21, "f", 0, 0, 1) }) == "", "a hard cut stays when moved");
    check (need ({ c, make ("A", 40, 50, "f") }, { c, make ("A", 5, 15, "f", 0, 0, -35) }) == "+A A-", "dropped inside another clip");
    auto muted = c;
    muted.isMuted = true;
    check (need ({}, { muted, make ("A", 5, 20, "f") }) == "", "muted clips do not count");
}

void fades()
{
    const auto a = make ("A", 0, 10, "f"), b = make ("B", 8, 20, "g");
    Clips clips { b, a };
    ClipLayering::addSeamFades ({ a, b }, clips);
    check (clips[1].fadeOutDuration == ClipLayering::seamFadeDuration && clips[0].fadeInDuration == 0.0, "10 ms at the end of A only");
    const auto spans = ClipLayering::spans (clips);
    const auto ga = ClipLayering::gain (spans, "A", 9.995), gb = ClipLayering::gain (spans, "B", 9.995);
    check (std::abs (ga * ga + gb * gb - 1.0) < 1e-6, "equal power in the crossfade");
    check (ClipLayering::gain (spans, "B", 9.0) == 0.0 && ClipLayering::gain (spans, "B", 11.0) == 1.0, "B sounds from 10 s");

    // Pieces of one recording: linear, so the level does not bump.
    Clips pieces { make ("B", 8, 20, "f"), make ("A", 0, 10, "f") };
    ClipLayering::addSeamFades ({ make ("B", 8, 20, "f"), make ("A", 0, 8, "f") }, pieces);
    const auto same = ClipLayering::spans (pieces);
    check (pieces[1].fadeOutDuration > 0.0
               && std::abs (ClipLayering::gain (same, "A", 9.995) + ClipLayering::gain (same, "B", 9.995) - 1.0) < 1e-6,
           "constant level where the audio goes on");
}
} // namespace

/** Returns the number of failures. */
int runLayeringTests()
{
    failures = 0;
    layerOrder();
    newSeams();
    fades();
    std::cout << "  layering: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
