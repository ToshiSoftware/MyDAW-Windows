// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the fades clip edges get by themselves (AutomaticFades), of fades
// lying under other clips, and of the settings in the project file.

#include "../Source/Models/AutomaticFades.h"
#include "../Source/Models/ClipEditing.h"
#include "../Source/Models/ClipLayering.h"
#include "../Source/Models/FolderGroup.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>

namespace
{
using namespace mydaw;
using Clips = std::vector<ClipDocument>;
using Kind = FadeCurve::Kind;

int failures = 0;

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

bool near (double a, double b) { return std::abs (a - b) < 1e-6; }

/** A part of a 10 s recording. */
ClipDocument make (const char* id, double start, double duration, const char* file = "a.wav", double source = 1.0)
{
    ClipDocument c;
    c.id = id;
    c.filePath = file;
    c.startTime = start;
    c.sourceStartTime = source;
    c.duration = duration;
    c.originalDuration = 10.0;
    return c;
}

/** Two tracks, and edits as ProjectState makes them. */
struct Song
{
    ProjectDocument doc;

    explicit Song (Clips first, Clips second = {})
    {
        doc.tracks.resize (2);
        doc.tracks[0].id = "T1";
        doc.tracks[1].id = "T2";
        doc.tracks[0].clips = std::move (first);
        doc.tracks[1].clips = std::move (second);
    }

    Clips& lane (int track = 0) { return doc.tracks[(size_t) track].clips; }

    /** The clips of a track by time. */
    Clips sorted (int track = 0)
    {
        auto clips = lane (track);
        std::sort (clips.begin(), clips.end(), [] (const auto& a, const auto& b) { return a.startTime < b.startTime; });
        return clips;
    }

    ClipDocument& find (const juce::String& id)
    {
        for (auto& t : doc.tracks)
            for (auto& c : t.clips)
                if (c.id == id)
                    return c;
        jassertfalse;
        return doc.tracks[0].clips[0];
    }

    void edit (const std::function<void()>& change, std::vector<std::set<juce::String>> wanted = {}, std::set<juce::String> chosen = {}, bool tempo = false)
    {
        std::map<juce::String, Clips> before;
        for (const auto& t : doc.tracks)
            before[t.id] = t.clips;
        change();
        AutomaticFades::settle (doc, { before, std::move (wanted), std::move (chosen), tempo });
    }

    /** Cuts 2 ... 3 s out of the clip, as Split at Range Edges does; the pieces by time. */
    Clips cutMiddle()
    {
        edit ([this]
        {
            std::set<juce::String> old, made;
            for (const auto& c : lane())
                old.insert (c.id);
            ClipEdit::splitAudio (lane(), { 2.0, 3.0 });
            for (const auto& c : lane())
                if (old.count (c.id) == 0 && c.startTime >= 1.999 && c.startTime + c.duration <= 3.001)
                    made.insert (c.id);
            ClipLayering::raiseClips (lane(), made, {});
        });
        return sorted();
    }

    void move (const juce::String& id, double by) { edit ([&] { find (id).startTime += by; }); }
    void toOtherTrack (const juce::String& id)
    {
        edit ([&]
        {
            const auto c = find (id);
            remove (id);
            lane (1).push_back (c);
        });
    }
    void remove (const juce::String& id)
    {
        lane().erase (std::remove_if (lane().begin(), lane().end(), [&] (const auto& c) { return c.id == id; }), lane().end());
    }
    bool noFades()
    {
        for (const auto& t : doc.tracks)
            for (const auto& c : t.clips)
                if (c.fadeInDuration != 0.0 || c.fadeOutDuration != 0.0)
                    return false;
        return true;
    }
};

bool fades (const ClipDocument& c, double in, double out) { return near (c.fadeInDuration, in) && near (c.fadeOutDuration, out); }
bool isLinear (const FadeCurve& c) { return Fade::equal (c, Fade::linear()); }
bool isEqualPower (const FadeCurve& c) { return Fade::equal (c, Fade::equalPower()); }

void movingACutPiece()
{
    Song song ({ make ("A", 0, 6) });
    const auto p = song.cutMiddle();
    check (p.size() == 3 && song.lane().back().id == p[1].id && song.noFades(), "cut out: three pieces, the middle one on top, no fades");
    const auto left = p[0].id, middle = p[1].id, right = p[2].id;

    song.move (middle, -0.3);
    auto m = song.find (middle);
    check (fades (m, 0.01, 0.01) && isEqualPower (m.fadeInCurve) && isLinear (m.fadeOutCurve), "moved left: a crossfade, and a fade over nothing");
    check (fades (song.find (left), 0, 0) && fades (song.find (right), 0.01, 0) && isLinear (song.find (right).fadeInCurve), "the neighbour it left fades in");

    song.move (middle, 0.8);
    m = song.find (middle);
    check (fades (m, 0.01, 0.01) && isEqualPower (m.fadeInCurve) && isLinear (m.fadeOutCurve), "moved on: its fades stay as they are");
    check (fades (song.find (left), 0, 0.01) && fades (song.find (right), 0.01, 0), "the other neighbour fades out");
    song.toOtherTrack (middle);
    check (isEqualPower (song.find (middle).fadeInCurve), "on another track too");

    Song away ({ make ("A", 0, 6) });
    const auto q = away.cutMiddle();
    away.toOtherTrack (q[1].id);
    check (fades (away.find (q[0].id), 0, 0.01) && fades (away.find (q[1].id), 0.01, 0.01) && fades (away.find (q[2].id), 0.01, 0), "to another track: every cut end");

    Song together ({ make ("A", 0, 6) });
    together.cutMiddle();
    together.edit ([&] { for (auto& c : together.lane()) c.startTime += 1.0; });
    check (together.noFades(), "moved together: nothing");
    together.edit ([&] { for (auto& c : together.lane()) c.startTime *= 1.1; }, {}, {}, true);
    check (together.noFades(), "a new tempo: nothing");
}

void deleting()
{
    Song song ({ make ("A", 0, 6) });
    const auto p = song.cutMiddle();
    song.edit ([&] { song.remove (p[1].id); });
    check (fades (song.find (p[0].id), 0, 0.01) && fades (song.find (p[2].id), 0.01, 0), "deleted: both neighbours");

    Song range ({ make ("A", 0, 6) });
    range.edit ([&] { ClipEdit::removeAudio (range.lane(), 2, 3); });
    const auto r = range.sorted();
    check (r.size() == 2 && fades (r[0], 0, 0.01) && fades (r[1], 0.01, 0), "a range deleted: both cuts");

    Song start ({ make ("A", 0, 2), make ("B", 2, 2, "b.wav", 0) });
    start.edit ([&] { start.remove ("A"); });
    check (start.noFades(), "the start of a recording is no cut");
    Song apart ({ make ("A", 0, 2), make ("B", 3, 2, "b.wav") });
    apart.edit ([&] { apart.remove ("A"); });
    check (apart.noFades(), "a clip that did not touch");
    Song over ({ make ("A", 0, 6), make ("B", 2, 1, "b.wav") });
    over.edit ([&] { over.remove ("B"); });
    check (over.noFades(), "a clip lying on another");

    Song own ({ make ("A", 0, 6) });
    const auto o = own.cutMiddle();
    own.find (o[2].id).fadeInDuration = 0.2;
    own.edit ([&] { own.remove (o[1].id); });
    check (fades (own.find (o[2].id), 0.2, 0), "an own fade is kept");
}

void existingFades()
{
    Song song ({ make ("A", 0, 2), make ("B", 3, 2, "b.wav") });
    song.move ("B", 1.0);
    check (song.noFades(), "a free move adds nothing");
    song.find ("B").fadeInDuration = 0.05;
    song.move ("B", -2.5);
    check (fades (song.find ("B"), 0.05, 0.01) && isLinear (song.find ("B").fadeInCurve), "a fade that was linear stays so in a crossfade");
    song.find ("B").fadeInDuration = song.find ("B").fadeOutDuration = 0.0;
    song.move ("B", 0.1);
    check (fades (song.find ("B"), 0, 0), "a hard cut that was there stays");

    Song wanted ({ make ("A", 0, 4) });
    wanted.edit ([&] { wanted.lane().push_back (make ("B", 2, 1, "b.wav")); }, { { "A", "B" } });
    check (wanted.noFades(), "wanted cuts");
    Song chosen ({ make ("A", 0, 6) });
    const auto p = chosen.cutMiddle();
    chosen.edit ([&] { chosen.remove (p[1].id); }, {}, { p[0].id, p[2].id });
    check (chosen.noFades(), "fades chosen in the edit itself");
}

void settings()
{
    Song song ({ make ("A", 0, 6) });
    song.doc.fadeSettings.inDuration = 0.03;
    song.doc.fadeSettings.outDuration = 0.05;
    song.doc.fadeSettings.inCurve = { Kind::bend, 0.8 };
    song.doc.fadeSettings.outCurve = Fade::equalPower();
    const auto p = song.cutMiddle();
    song.edit ([&] { song.find (p[2].id).fadeOutDuration = 0.2; });
    check (fades (song.find (p[2].id), 0, 0.2) && isLinear (song.find (p[2].id).fadeOutCurve), "a fade made by hand does not take them");
    song.move (p[1].id, -0.3);
    const auto m = song.find (p[1].id);
    check (fades (m, 0.03, 0.05) && Fade::equal (m.fadeInCurve, { Kind::bend, 0.8 }) && isEqualPower (m.fadeOutCurve), "length and shape");

    juce::StringArray errors;
    ProjectDocument saved;
    saved.fadeSettings = song.doc.fadeSettings;
    const auto read = ProjectDocument::fromJSON (saved.toJSON(), errors);
    check (read.has_value() && near (read->fadeSettings.inDuration, 0.03) && near (read->fadeSettings.outDuration, 0.05)
               && Fade::equal (read->fadeSettings.inCurve, { Kind::bend, 0.8 }) && isEqualPower (read->fadeSettings.outCurve), "saved and read");
    check (! ProjectDocument().toJSON().contains ("fadeSettings"), "the defaults are not saved");

    Song off ({ make ("A", 0, 6) });
    off.doc.fadeSettings.inDuration = off.doc.fadeSettings.outDuration = 0.0;
    const auto q = off.cutMiddle();
    off.move (q[1].id, -0.3);
    off.edit ([&] { off.remove (q[1].id); });
    check (off.noFades(), "0 ms: none");
}

void coveredFades()
{
    auto low = make ("L", 2.0, 0.3);
    low.fadeInDuration = low.fadeOutDuration = 0.05;
    auto covered = [&] (const Clips& clips, bool atStart) { return ClipLayering::isFadeCovered (ClipLayering::spans (clips), "L", atStart, 0.05); };
    check (covered ({ low, make ("U", 2.2, 0.4) }, false) && ! covered ({ low, make ("U", 2.2, 0.4) }, true), "wholly covered");
    check (covered ({ low, make ("U", 2.25, 0.4) }, false), "exactly covered");
    check (! covered ({ low, make ("U", 2.27, 0.4) }, false), "partly covered");
    check (! covered ({ make ("U", 2.2, 0.4), low }, false), "on top");
    check (covered ({ low, make ("U", 2.27, 0.4), make ("V", 2.24, 0.035) }, false), "by two together");
    check (! covered ({ low, make ("U", 2.27, 0.4), make ("V", 2.24, 0.02) }, false), "a gap between two");
    const auto ranges = ClipLayering::coveredRanges (ClipLayering::spans ({ low, make ("U", 2.2, 0.4) }), "L");
    check (ranges.size() == 1 && near (ranges[0].first, 0.2) && ranges[0].second >= 0.3 - 1e-6, "covered part, from the clip's start");

    // The fade can be edited while part of it shows beside the upper clip.
    auto locked = [&] (const Clips& clips, bool atStart, double length) { return ClipLayering::isFadeLocked (ClipLayering::spans (clips), "L", atStart, length); };
    auto handle = [&] (const Clips& clips, bool atStart) { return ClipLayering::curveHandleProgress (ClipLayering::spans (clips), "L", atStart, 0.05); };
    check (! locked ({ low, make ("U", 2.27, 0.4) }, false, 0.05) && locked ({ low, make ("U", 2.2, 0.4) }, false, 0.05), "locked only when wholly covered");
    check (! locked ({ low, make ("U", 1.8, 0.22) }, true, 0.05) && locked ({ low, make ("U", 1.8, 0.25) }, true, 0.05), "at the start too");
    check (locked ({ low, make ("U", 2.27, 0.4) }, false, 0.0) && ! locked ({ low }, false, 0.0), "no fade: locked under a clip only");
    check (near (handle ({ low }, true), 0.5) && near (handle ({ low, make ("U", 1.8, 0.22) }, true), 0.5), "handle halfway where that shows");
    check (near (handle ({ low, make ("U", 1.8, 0.23) }, true), 0.8), "handle in the part that shows, at the start");
    check (near (handle ({ low, make ("U", 2.26, 0.4) }, false), 0.9), "handle in the part that shows, at the end");
    check (near (handle ({ low, make ("U", 2.02, 0.02) }, true), 0.2), "handle in the longer of two parts");
}

/** As if the clip played a copy with another pitch; 0: its recording again. */
void setPitch (ClipDocument& c, double cents)
{
    if (! c.tempo)
        c.tempo = ClipTempo {};
    c.tempo->pitch = ClipPitch::make (cents, false);
    c.filePath = cents == 0.0 ? juce::String ("a.wav") : "a" + juce::String (cents) + ".wav";
}

void gainSeams()
{
    auto spot = [] (const ClipDocument& c, double start, double end) { return near (c.startTime, start) && near (c.startTime + c.duration, end) && near (c.sourceStartTime, start + 1.0); };
    for (const bool isOnTop : { true, false })
    {
        const juce::String what = isOnTop ? " (on top)" : " (below)";
        Song song ({ make ("A", 0, 6) });
        const auto p = song.cutMiddle();
        const auto left = p[0].id, middle = p[1].id, right = p[2].id;
        if (! isOnTop)
            ClipLayering::raiseClips (song.lane(), { left, right }, {});
        auto gain = [&] (double db) { song.edit ([&] { song.find (middle).gainDB = db; }); };
        auto isCrossed = [&]
        {
            const auto &l = song.find (left), &m = song.find (middle), &r = song.find (right);
            return spot (l, 0, 2.01) && spot (m, 2, 3) && spot (r, 2.99, 6)
                && (isOnTop ? fades (l, 0, 0) && fades (m, 0.01, 0.01) && fades (r, 0, 0) && isLinear (m.fadeInCurve) && isLinear (m.fadeOutCurve)
                            : fades (l, 0, 0.01) && fades (m, 0, 0) && fades (r, 0.01, 0) && isLinear (l.fadeOutCurve) && isLinear (r.fadeInCurve));
        };
        auto isPlain = [&] { return song.noFades() && spot (song.find (left), 0, 2) && spot (song.find (middle), 2, 3) && spot (song.find (right), 3, 6); };
        gain (-6);
        check (isCrossed(), "gain: a linear crossfade" + what);
        // The same sound in both: the level goes from one to the other without a bump or a gap.
        const auto spans = ClipLayering::spans (song.lane());
        const double low = std::pow (10.0, -6.0 / 20.0);
        bool isSmooth = true;
        double last = 1.0;
        for (double t = 1.95; t < 2.5; t += 0.0007)
        {
            double level = 0.0;
            for (const auto& c : song.lane())
                level += ClipLayering::gain (spans, c.id, t) * ClipEdit::linearGain (c.gainDB);
            isSmooth = isSmooth && level <= last + 1e-9 && last - level < 0.05 && level >= low - 1e-9;
            last = level;
        }
        check (isSmooth && near (last, low), "gain: no bump and no gap" + what);
        gain (-12);
        check (isCrossed(), "another gain: drawn out once" + what);
        gain (0);
        check (isPlain(), "gain put back: as before" + what);
        gain (-std::numeric_limits<double>::infinity());
        check (isCrossed(), "gain: silent" + what);
        // With the pitch: crossed until both are back.
        song.edit ([&] { setPitch (song.find (middle), 100); });
        gain (0);
        check (spot (song.find (left), 0, 2.01) && ! song.noFades(), "gain back, the pitch is not" + what);
        song.edit ([&] { setPitch (song.find (middle), 0); });
        check (isPlain(), "gain and pitch back" + what);
    }

    Song shaped ({ make ("A", 0, 6) });
    shaped.doc.fadeSettings.inCurve = shaped.doc.fadeSettings.outCurve = Fade::equalPower();
    auto p = shaped.cutMiddle();
    shaped.edit ([&] { shaped.find (p[1].id).gainDB = -6; });
    check (isEqualPower (shaped.find (p[1].id).fadeInCurve), "gain: the shape in the settings");

    Song off ({ make ("A", 0, 6) });
    off.doc.fadeSettings.inDuration = off.doc.fadeSettings.outDuration = 0.0;
    p = off.cutMiddle();
    off.edit ([&] { off.find (p[1].id).gainDB = -6; });
    check (off.noFades() && spot (off.find (p[0].id), 0, 2), "gain, 0 ms: nothing");

    Song all ({ make ("A", 0, 6) });
    all.cutMiddle();
    all.edit ([&] { for (auto& c : all.lane()) c.gainDB = -6; });
    check (all.noFades(), "gain: all pieces alike, nothing");
}

void pitchSeams()
{
    auto spot = [] (const ClipDocument& c, double start, double end) { return near (c.startTime, start) && near (c.startTime + c.duration, end) && near (c.sourceStartTime, start + 1.0); };
    for (const bool isOnTop : { true, false })
    {
        const juce::String what = isOnTop ? " (on top)" : " (below)";
        Song song ({ make ("A", 0, 6) });
        const auto p = song.cutMiddle();
        const auto left = p[0].id, middle = p[1].id, right = p[2].id;
        if (! isOnTop)
            ClipLayering::raiseClips (song.lane(), { left, right }, {});
        song.edit ([&] { setPitch (song.find (middle), 100); });
        check (spot (song.find (left), 0, 2.01) && spot (song.find (middle), 2, 3) && spot (song.find (right), 2.99, 6), "pitch: the neighbours are drawn out" + what);
        if (isOnTop)
            check (fades (song.find (left), 0, 0) && fades (song.find (middle), 0.01, 0.01) && fades (song.find (right), 0, 0)
                       && isEqualPower (song.find (middle).fadeInCurve) && isEqualPower (song.find (middle).fadeOutCurve), "pitch: the upper clip crosses them" + what);
        else
            check (fades (song.find (left), 0, 0.01) && fades (song.find (middle), 0, 0) && fades (song.find (right), 0.01, 0)
                       && isEqualPower (song.find (left).fadeOutCurve) && isEqualPower (song.find (right).fadeInCurve), "pitch: the neighbours cross it" + what);
        // Nowhere silent: the power stays the same through both seams.
        const auto spans = ClipLayering::spans (song.lane());
        bool isEven = true;
        for (double t = 1.95; t < 3.05; t += 0.0007)
        {
            double power = 0.0;
            for (const auto& c : song.lane())
                power += std::pow (ClipLayering::gain (spans, c.id, t), 2.0);
            isEven = isEven && std::abs (power - 1.0) < 1e-6;
        }
        check (isEven, "pitch: no gap" + what);
        const auto crossed = song.lane();
        song.edit ([&] { setPitch (song.find (middle), 200); });
        check (spot (song.find (left), 0, 2.01) && spot (song.find (right), 2.99, 6), "another pitch: drawn out once" + what);
        song.edit ([&] { setPitch (song.find (middle), 0); });
        check (song.noFades() && spot (song.find (left), 0, 2) && spot (song.find (middle), 2, 3) && spot (song.find (right), 3, 6), "pitch put back: as before" + what);
    }

    Song own ({ make ("A", 0, 6) });
    auto p = own.cutMiddle();
    own.find (p[0].id).fadeOutDuration = 0.2;
    own.edit ([&] { setPitch (own.find (p[1].id), 100); });
    check (fades (own.find (p[0].id), 0, 0.2) && spot (own.find (p[0].id), 0, 2) && fades (own.find (p[1].id), 0.01, 0.01), "pitch: a fade set by hand stays");

    Song brief ({ make ("A", 0, 6) });
    brief.doc.fadeSettings.inDuration = brief.doc.fadeSettings.outDuration = 0.8;
    p = brief.cutMiddle();
    brief.edit ([&] { setPitch (brief.find (p[1].id), 100); });
    check (fades (brief.find (p[1].id), 0.5, 0.5) && spot (brief.find (p[0].id), 0, 2.5) && spot (brief.find (p[2].id), 2.5, 6), "pitch: long fades in a short clip");
    brief.edit ([&] { setPitch (brief.find (p[1].id), 0); });
    check (brief.noFades() && spot (brief.find (p[0].id), 0, 2) && spot (brief.find (p[2].id), 3, 6), "pitch put back: long fades too");

    Song off ({ make ("A", 0, 6) });
    off.doc.fadeSettings.inDuration = off.doc.fadeSettings.outDuration = 0.0;
    p = off.cutMiddle();
    off.edit ([&] { setPitch (off.find (p[1].id), 100); });
    check (off.noFades() && spot (off.find (p[0].id), 0, 2), "pitch, 0 ms: nothing");

    // A group: the same clips on two tracks.
    const Clips pieces { make ("L", 0, 2), make ("R", 3, 3, "a.wav", 4.0), make ("M", 2, 1, "a.wav", 3.0) };
    auto named = [&] (const char* suffix) { auto clips = pieces; for (auto& c : clips) c.id += suffix; return clips; };
    for (const bool isPlugin : { false, true })
    {
        const juce::String what = isPlugin ? " (one track only)" : " (both tracks)";
        Song group (named ("1"), named ("2"));
        TrackFolderDocument folder;
        folder.id = "F";
        folder.isGroup = true;
        group.doc.folders.push_back (folder);
        for (auto& t : group.doc.tracks)
            t.folderID = "F";
        check (FolderGroup::clips (group.doc, { "T1", "L1" }).size() == 2, "the test's group");
        auto change = [&] (double cents)
        {
            group.edit ([&] { setPitch (group.find ("M1"), cents); if (! isPlugin) setPitch (group.find ("M2"), cents); });
        };
        change (100);
        bool isAlike = true;
        for (const char* n : { "1", "2" })
            isAlike = isAlike && spot (group.find (juce::String ("L") + n), 0, 2.01) && spot (group.find (juce::String ("R") + n), 2.99, 6);
        check (isAlike && fades (group.find ("M1"), 0.01, 0.01) && near (group.find ("M2").fadeInDuration, isPlugin ? 0.0 : 0.01), "group: drawn out alike" + what);
        if (isPlugin)
        {
            group.edit ([&] { setPitch (group.find ("M2"), 100); });
            check (fades (group.find ("M2"), 0.01, 0.01) && spot (group.find ("L2"), 0, 2.01), "group: the other track too");
            change (0);
            check (fades (group.find ("M1"), 0, 0) && fades (group.find ("M2"), 0.01, 0.01) && spot (group.find ("L1"), 0, 2.01) && spot (group.find ("L2"), 0, 2.01), "group: still crossed on the other");
            group.edit ([&] { setPitch (group.find ("M2"), 0); });
            check (group.noFades() && spot (group.find ("L1"), 0, 2) && spot (group.find ("L2"), 0, 2) && spot (group.find ("R1"), 3, 6), "group: put back at last");
            continue;
        }
        change (0);
        check (group.noFades() && spot (group.find ("L1"), 0, 2) && spot (group.find ("L2"), 0, 2) && spot (group.find ("R2"), 3, 6), "group: put back" + what);
    }
}

/** Short ranges cut out of a clip, near its ends too: no sound may be lost. */
void shortCuts()
{
    const double shortest = ClipEdit::minimumDuration;
    for (const double length : { 0.0001, 0.0002, 0.0005, 0.001, 0.005, 0.01, 0.015, 0.02, 0.1 })
        for (const double start : { 1.0, 1.00005, 1.0001, 1.01, 2.0, 4.99, 4.9999 })
        {
            const auto original = make ("a", 1.0, 4.0);
            Clips clips { original };
            ClipEdit::splitAudio (clips, { start, start + length });
            std::sort (clips.begin(), clips.end(), [] (const auto& a, const auto& b) { return a.startTime < b.startTime; });
            const auto what = " (" + juce::String (length, 4) + " s at " + juce::String (start, 5) + ")";
            double time = original.startTime, source = original.sourceStartTime;
            bool joined = true, longEnough = true;
            for (const auto& c : clips)
            {
                joined = joined && std::abs (c.startTime - time) < 1e-9 && std::abs (c.sourceStartTime - source) < 1e-9;
                longEnough = longEnough && c.duration >= shortest - 1e-9;
                time += c.duration;
                source += c.duration;
            }
            check (joined && longEnough && std::abs (time - 5.0) < 1e-9, "nothing lost" + what);
            if (start >= 1.0 + shortest && start + length <= 5.0 - shortest)
                check (clips.size() == 3 && std::abs (clips[1].startTime - start) < 1e-9 && std::abs (clips[1].duration - length) < 1e-6, "the range cut out" + what);
        }

    Clips clips { make ("a", 1.0, 4.0) };
    check (! ClipEdit::splitClip (clips, "a", 1.00005).has_value() && ClipEdit::splitClip (clips, "a", 1.0002).has_value() && clips.size() == 2, "split near the start");
    clips = { make ("a", 1.0, 4.0) };
    ClipEdit::splitAudio (clips, { 2.0, 2.00005 });
    check (clips.size() == 2, "too short a range is not cut out");
}
} // namespace

/** Returns the number of failures. */
int runAutomaticFadeTests()
{
    failures = 0;
    movingACutPiece();
    deleting();
    existingFades();
    settings();
    coveredFades();
    gainSeams();
    pitchSeams();
    shortCuts();
    std::cout << "  automatic fades: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
