// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of group folders (FolderGroup): which rows and clips go together,
// clips of the same length, handle drags, gains, pasting and the file format.

#include "../Source/Models/AutomaticFades.h"
#include "../Source/Models/ClipEditing.h"
#include "../Source/Models/FolderGroup.h"
#include "../Source/Models/Takes.h"

#include <cmath>
#include <iostream>

namespace
{
using namespace mydaw;

int failures = 0;

const juce::String F ("00000000-0000-4000-8000-0000000000F1"), A ("00000000-0000-4000-8000-00000000000A"),
                   B ("00000000-0000-4000-8000-00000000000B"), C ("00000000-0000-4000-8000-00000000000C");

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

bool near (double a, double b) { return std::abs (a - b) < 1e-9; }

ClipDocument clipAt (const juce::String& id, double start, double duration, double source = 1.0, double original = 20.0)
{
    ClipDocument c;
    c.id = id;
    c.filePath = "Recordings/" + id + ".wav";
    c.startTime = start;
    c.duration = duration;
    c.sourceStartTime = source;
    c.originalDuration = original;
    return c;
}

/** Group folder "Drums" with Kick and Snare (takes 1 and 2 each when wanted), then the track Bass outside it. */
ProjectDocument project (bool withTakes)
{
    auto doc = ProjectDocument::makeDefault();
    doc.tracks.clear();
    TrackFolderDocument folder;
    folder.id = F;
    folder.name = "Drums";
    folder.isGroup = true;
    folder.position = 0;
    doc.folders = { folder };
    for (const auto& [id, name] : { std::make_pair (A, "Kick"), std::make_pair (B, "Snare"), std::make_pair (C, "Bass") })
    {
        TrackDocument t;
        t.id = id;
        t.name = name;
        if (id != C)
            t.folderID = F;
        doc.tracks.push_back (t);
        if (withTakes && id != C)
            for (int number : { 1, 2 })
                doc.tracks.push_back (Takes::make (number, t));
    }
    return doc;
}

TrackDocument& lane (ProjectDocument& doc, const juce::String& id) { return *FolderGroup::track (doc, id); }

void rowsAndClips()
{
    auto doc = project (true);
    check (FolderGroup::lanes (doc, A) == std::vector<juce::String> { A, B }, "both tracks go together");
    check (FolderGroup::lanes (doc, C) == std::vector<juce::String> { C }, "a track outside is alone");
    const auto a2 = FolderGroup::take (doc, A, 2)->id, b2 = FolderGroup::take (doc, B, 2)->id;
    check (FolderGroup::lanes (doc, b2) == std::vector<juce::String> { a2, b2 }, "the takes with the same number");

    lane (doc, A).clips = { clipAt ("a1", 1, 2), clipAt ("a2", 1, 2), clipAt ("a3", 5, 1) };
    lane (doc, B).clips = { clipAt ("b1", 1.0004, 2), clipAt ("b2", 1, 2.0005), clipAt ("b3", 5.01, 1) };
    check (FolderGroup::clips (doc, { A, "a2" }) == std::vector<FolderGroup::ClipRef> { { A, "a2" }, { B, "b2" } }, "the same rank at one place");
    check (FolderGroup::clips (doc, { B, "b1" }) == std::vector<FolderGroup::ClipRef> { { B, "b1" }, { A, "a1" } }, "itself first");
    check (FolderGroup::clips (doc, { A, "a3" }).size() == 1, "10 ms apart is another place");
    check (FolderGroup::clipSets (doc, { { A, "a1" }, { B, "b1" }, { B, "b3" } }).size() == 2, "sets");
    doc.folders[0].isGroup = false;
    check (FolderGroup::clips (doc, { A, "a2" }).size() == 1 && FolderGroup::lanes (doc, A).size() == 1, "nothing without the group");
}

void lengths()
{
    const auto spans = FolderGroup::overlappingSpans ({ clipAt ("3", 5, 1), clipAt ("1", 0, 2), clipAt ("2", 1, 3), clipAt ("4", 6, 1) });
    check (spans.size() == 3 && near (spans[0].first, 0) && near (spans[0].second, 4) && near (spans[2].first, 6), "spans; touching clips are apart");
    check (FolderGroup::areAligned ({ { clipAt ("1", 0, 2) }, {}, { clipAt ("2", 0.0005, 2) } }), "aligned, empty tracks left out");
    check (! FolderGroup::areAligned ({ { clipAt ("1", 0, 2) }, { clipAt ("2", 0, 2.1) } }), "not aligned");

    auto doc = project (true);
    const auto a1 = FolderGroup::take (doc, A, 1)->id, b1 = FolderGroup::take (doc, B, 1)->id;
    lane (doc, a1).clips = { clipAt ("a", 2, 3, 0.5) };
    lane (doc, b1).clips = { clipAt ("b", 2.01, 3.02, 0) };
    FolderGroup::matchRecordedClips (doc, { { A, { a1, "a" } }, { B, { b1, "b" } } });
    const auto &ca = lane (doc, a1).clips[0], &cb = lane (doc, b1).clips[0];
    check (near (ca.startTime, 2.01) && near (cb.startTime, 2.01) && near (ca.duration, 2.99) && near (cb.duration, 2.99)
               && near (ca.sourceStartTime, 0.51) && near (cb.sourceStartTime, 0), "recorded clips are cut to what they share");
    lane (doc, b1).clips = { clipAt ("b", 2, 1, 0) };
    FolderGroup::matchRecordedClips (doc, { { A, { a1, "a" } }, { B, { b1, "b" } } });
    check (near (lane (doc, b1).clips[0].duration, 1) && near (lane (doc, a1).clips[0].duration, 2.99), "one much shorter is left");
}

void handles()
{
    auto doc = project (false);
    lane (doc, A).clips = { clipAt ("a", 2, 3, 1.0, 5.0) };   // 1 s before it, 1 s after it
    lane (doc, B).clips = { clipAt ("b", 2, 3, 0.4, 3.9) };   // 0.4 s before it, 0.5 s after it
    lane (doc, A).clips[0].gainDB = -3;
    lane (doc, B).clips[0].gainDB = -9;
    const FolderGroup::HandleEdit edit (doc, FolderGroup::clips (doc, { A, "a" }));
    const auto &a = lane (doc, A).clips[0], &b = lane (doc, B).clips[0];
    edit.trimStart (doc, 0);
    check (near (a.startTime, 1.6) && near (b.startTime, 1.6) && near (b.sourceStartTime, 0) && near (a.sourceStartTime, 0.6), "start stops at the first file's limit");
    edit.trimStart (doc, 2);
    edit.trimEnd (doc, 9);
    check (near (a.duration, 3.5) && near (b.duration, 3.5) && near (a.startTime, 2), "end stops at the first file's limit");
    edit.trimEnd (doc, 0);
    check (near (a.duration, ClipEdit::minimumDuration) && near (b.duration, ClipEdit::minimumDuration), "the shortest clip stays");
    edit.trimEnd (doc, 5);
    edit.setGain (doc, 36);
    check (near (a.gainDB, 36) && near (b.gainDB, 30), "the difference stays");
    edit.setGain (doc, -100);
    check (ClipEdit::isSilentGain (a.gainDB) && ClipEdit::isSilentGain (b.gainDB), "down to silence");
    edit.setGain (doc, -3);
    check (near (a.gainDB, -3) && near (b.gainDB, -9), "and back");
    edit.setFade (doc, true, 0.5);
    edit.setCurve (doc, true, { FadeCurve::Kind::bend, 0.3 });
    check (near (b.fadeInDuration, 0.5) && b.fadeInCurve.kind == FadeCurve::Kind::bend && near (b.fadeInCurve.midpoint, 0.3), "fades alike");
}

void joinedEdges()
{
    auto doc = project (false);
    auto piece = [] (const char* id, const char* file, double start, double duration, double source)
    {
        auto c = clipAt (id, start, duration, source, 10.0);
        c.filePath = file;
        return c;
    };
    // Both tracks split at 3 s; 1 s of the recording before the first piece, 2 s after the second.
    lane (doc, A).clips = { piece ("a1", "a", 1, 2, 1), piece ("a2", "a", 3, 5, 3) };
    lane (doc, B).clips = { piece ("b2", "b", 3, 5, 3.5), piece ("b1", "b", 1, 2, 1.5) };
    auto whole = doc;
    using Refs = std::vector<FolderGroup::ClipRef>;
    auto joined = [&doc] (const juce::String& id, bool atStart) { return FolderGroup::joinedClips (doc, { A, id }, atStart); };
    check (joined ("a1", false) == Refs { { A, "a2" }, { B, "b2" } } && joined ("a2", true) == Refs { { A, "a1" }, { B, "b1" } }, "joined: the other pieces");
    check (joined ("a1", true).empty() && joined ("a2", false).empty(), "joined: nothing at the far edges");

    auto at = [&doc] (double cut)
    {
        for (const auto* track : { &A, &B })
            for (const auto& c : lane (doc, *track).clips)
            {
                const double origin = *track == A ? 0.0 : -0.5;
                const bool isFirst = c.id.endsWithChar ('1');
                if (! near (c.startTime, isFirst ? 1 : cut) || ! near (c.startTime + c.duration, isFirst ? cut : 8) || ! near (c.startTime - c.sourceStartTime, origin))
                    return false;
            }
        return true;
    };
    for (const bool fromFirst : { true, false })
    {
        doc = whole;
        const FolderGroup::ClipRef dragged { A, fromFirst ? "a1" : "a2" };
        const FolderGroup::HandleEdit edit (doc, FolderGroup::clips (doc, dragged), FolderGroup::joinedClips (doc, dragged, ! fromFirst));
        auto drag = [&] (double time) { fromFirst ? edit.trimEnd (doc, time) : edit.trimStart (doc, time); };
        check (edit.hasNeighbours() && edit.clipIDs().size() == 4, "joined: all four are edited");
        drag (4.5);
        check (at (4.5), "joined: later");
        drag (1.7);
        check (at (1.7), "joined: earlier");
        std::map<juce::String, std::vector<ClipDocument>> before;
        for (const auto& t : whole.tracks)
            before[t.id] = t.clips;
        AutomaticFades::settle (doc, { before, {}, edit.clipIDs(), false });
        check (at (1.7) && lane (doc, A).clips[0].fadeOutDuration == 0.0 && lane (doc, A).clips[1].fadeInDuration == 0.0, "joined: no fade at the cut");
        drag (0);
        check (at (1 + ClipEdit::minimumDuration), "joined: stops at the shortest first piece");
        drag (20);
        check (at (8 - ClipEdit::minimumDuration), "joined: stops at the shortest second piece");
        drag (3);
        check (ClipEdit::sameClips (lane (doc, A).clips, lane (whole, A).clips), "joined: back where it was");
    }

    auto alone = [&] (const std::function<void()>& change, const juce::String& what)
    {
        doc = whole;
        change();
        check (joined ("a1", false).empty() && joined ("a2", true).empty(), "not joined: " + what);
    };
    alone ([&] { lane (doc, A).clips[1].fadeInDuration = 0.01; }, "a fade");
    alone ([&] { lane (doc, B).clips[1].fadeOutDuration = 0.01; }, "a fade on the other track");
    alone ([&] { lane (doc, A).clips[1].gainDB = -6; }, "another gain");
    alone ([&] { lane (doc, A).clips[1].filePath = "c"; }, "another recording");
    alone ([&] { lane (doc, A).clips[1].sourceStartTime = 3.1; }, "another place of the recording");
    alone ([&] { lane (doc, A).clips[0].duration = 2.01; }, "overlapping");
    doc = whole;
    lane (doc, A).clips[0].fadeInDuration = lane (doc, A).clips[1].fadeOutDuration = 0.5;
    lane (doc, A).clips[1].isMuted = true;
    check (joined ("a1", false).size() == 2, "joined: fades at the far edges and muting do not matter");
}

void gainsAndSilences()
{
    auto a = clipAt ("a", 0, 1), b = clipAt ("b", 0, 1);
    a.gainDB = 0;
    b.gainDB = -6;
    FolderGroup::normalizeGains ({ &a, &b }, { 0.5, 0.25 });
    check (std::abs (a.gainDB - 6.0206) < 1e-3 && std::abs (b.gainDB - 0.0206) < 1e-3, "the loudest to full scale, the balance stays");
    b.gainDB = -std::numeric_limits<double>::infinity();
    FolderGroup::normalizeGains ({ &a, &b }, { 0.5, 1.0 });
    check (ClipEdit::isSilentGain (b.gainDB) && std::abs (a.gainDB - 6.0206) < 1e-3, "a silenced one stays silent");
    FolderGroup::normalizeGains ({ &a, &b }, { 0.0, 0.0 });
    check (std::abs (a.gainDB - 6.0206) < 1e-3, "nothing to hear: unchanged");
}

void seams()
{
    auto doc = project (false);
    lane (doc, A).clips = { clipAt ("a1", 0, 4) };
    lane (doc, B).clips = { clipAt ("b1", 0, 4) };
    std::map<juce::String, std::vector<ClipDocument>> before { { A, lane (doc, A).clips }, { B, lane (doc, B).clips } };
    // On Kick the upper clip plays the same samples at its start, on Snare others.
    auto upperA = clipAt ("a2", 2, 4, 3.0), upperB = clipAt ("b2", 2, 4, 9.0);
    upperA.filePath = lane (doc, A).clips[0].filePath;
    upperB.filePath = lane (doc, B).clips[0].filePath;
    lane (doc, A).clips.push_back (upperA);
    lane (doc, B).clips.push_back (upperB);
    AutomaticFades::settle (doc, { before, {}, {}, false });
    const auto &a = lane (doc, A).clips[1], &b = lane (doc, B).clips[1];
    check (near (a.fadeInDuration, 0.01) && near (b.fadeInDuration, 0.01), "a fade on both");
    check (a.fadeInCurve.kind == FadeCurve::Kind::equalPower && b.fadeInCurve.kind == FadeCurve::Kind::equalPower, "the same curve on both");
}

void pasting()
{
    auto doc = project (true);
    const auto take = [&] (const juce::String& id, int number) { return FolderGroup::take (doc, id, number)->id; };
    const auto a1 = FolderGroup::place (doc, lane (doc, take (A, 1))), b1 = FolderGroup::place (doc, lane (doc, take (B, 1)));
    check (a1.has_value() && a1->trackID == A && a1->takeNumber == 1 && ! FolderGroup::place (doc, lane (doc, C)).has_value(), "places");
    check (FolderGroup::isPasteBlocked (doc, a1, lane (doc, C)) && ! FolderGroup::isPasteBlocked (doc, a1, lane (doc, B)), "inside the group only");
    const auto onTake2 = FolderGroup::pasteLanes (doc, { a1, b1 }, lane (doc, take (B, 2)));
    check (onTake2.at (0) == take (A, 2) && onTake2.at (1) == take (B, 2), "to the current row of the own track");
    const auto onTrack = FolderGroup::pasteLanes (doc, { a1, b1 }, lane (doc, B));
    check (onTrack.at (0) == A && onTrack.at (1) == B, "to the tracks themselves");
    doc.folders[0].isGroup = false;
    check (! FolderGroup::isPasteBlocked (doc, a1, lane (doc, C)), "free once the group is off");
}

void file()
{
    auto doc = project (true);
    juce::StringArray errors;
    auto loaded = ProjectDocument::fromJSON (Takes::forSaving (doc).toJSON(), errors);
    check (loaded.has_value() && loaded->folders.size() == 1 && loaded->folders[0].isGroup, "saved and read");
    if (loaded.has_value())
    {
        Takes::prepareLoaded (*loaded);
        FolderGroup::validate (*loaded);
        check (loaded->folders[0].isGroup, "still a group");
        loaded->tracks.erase (loaded->tracks.begin() + 2);
        FolderGroup::validate (*loaded);
        check (! loaded->folders[0].isGroup, "different takes: an ordinary folder");
    }
    const auto old = Takes::forSaving (doc).toJSON().replace ("\"isGroup\"", "\"other\"");
    loaded = ProjectDocument::fromJSON (old, errors);
    check (loaded.has_value() && ! loaded->folders[0].isGroup, "a file from before 5.4");
}
} // namespace

int runFolderGroupTests()
{
    rowsAndClips();
    lengths();
    handles();
    joinedEdges();
    gainsAndSilences();
    seams();
    pasting();
    file();
    std::cout << "  group folders: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
