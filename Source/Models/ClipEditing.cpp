// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ClipEditing.h"

#include <algorithm>
#include <cmath>

namespace mydaw
{
namespace ClipEdit
{
juce::String newID()
{
    return juce::Uuid().toDashedString().toUpperCase();
}

void setTrim (ClipDocument& clip, double startTime, double sourceStartTime, double duration)
{
    clip.startTime = std::max (0.0, startTime);
    clip.sourceStartTime = std::max (0.0, sourceStartTime);
    clip.duration = std::max (minimumDuration, duration);
}

void setGainDB (ClipDocument& clip, double gainDB)
{
    if (std::isnan (gainDB))
        clip.gainDB = 0.0;
    else
        clip.gainDB = gainDB <= silenceGainDB ? -std::numeric_limits<double>::infinity()
                                              : std::min (ClipDocument::maximumGainDB, gainDB);
}

bool isSilentGain (double gainDB)
{
    // A file stores silence as -144 dB; the Mac version reads it back as -inf.
    return ! std::isfinite (gainDB) || gainDB <= -144.0;
}

double linearGain (double gainDB)
{
    return isSilentGain (gainDB) ? 0.0 : std::pow (10.0, gainDB / 20.0);
}

namespace
{
double clampedFade (const ClipDocument& clip, double seconds)
{
    return std::min (std::max (0.0, std::isfinite (seconds) ? seconds : 0.0), clip.duration);
}
} // namespace

void setFadeIn (ClipDocument& clip, double seconds)  { clip.fadeInDuration = clampedFade (clip, seconds); }
void setFadeOut (ClipDocument& clip, double seconds) { clip.fadeOutDuration = clampedFade (clip, seconds); }

std::optional<ClipDocument> piece (const ClipDocument& clip, double timelineStart, double timelineEnd)
{
    const double clipEnd = clip.startTime + clip.duration;
    const double start = std::max (clip.startTime, timelineStart);
    const double end = std::min (clipEnd, timelineEnd);
    if (end - start < minimumDuration)
        return std::nullopt;
    ClipDocument copy;
    copy.id = newID();
    copy.filePath = clip.filePath;
    copy.originalDuration = clip.originalDuration;
    setTrim (copy, start, clip.sourceStartTime + (start - clip.startTime), end - start);
    copy.gainDB = clip.gainDB;
    copy.isMuted = clip.isMuted;
    copy.sourceTakeNumber = clip.sourceTakeNumber;
    copy.tempo = clip.tempo;
    if (start == clip.startTime)
    {
        setFadeIn (copy, clip.fadeInDuration);
        copy.fadeInCurve = clip.fadeInCurve;
    }
    if (end == clipEnd)
    {
        setFadeOut (copy, clip.fadeOutDuration);
        copy.fadeOutCurve = clip.fadeOutCurve;
    }
    return copy;
}

ClipDocument duplicate (const ClipDocument& clip, double newStartTime)
{
    ClipDocument copy;
    copy.id = newID();
    copy.filePath = clip.filePath;
    copy.originalDuration = clip.originalDuration;
    setTrim (copy, newStartTime, clip.sourceStartTime, clip.duration);
    copy.gainDB = clip.gainDB;
    copy.isMuted = clip.isMuted;
    copy.sourceTakeNumber = clip.sourceTakeNumber;
    copy.tempo = clip.tempo;
    setFadeIn (copy, clip.fadeInDuration);
    setFadeOut (copy, clip.fadeOutDuration);
    copy.fadeInCurve = clip.fadeInCurve;
    copy.fadeOutCurve = clip.fadeOutCurve;
    return copy;
}

std::optional<juce::String> splitClip (std::vector<ClipDocument>& clips, const juce::String& clipID, double timelineTime)
{
    auto it = std::find_if (clips.begin(), clips.end(), [&] (const ClipDocument& c) { return c.id == clipID; });
    if (it == clips.end())
        return std::nullopt;
    auto& source = *it;
    const double splitOffset = timelineTime - source.startTime;
    if (! (splitOffset > minimumDuration && splitOffset < source.duration - minimumDuration))
        return std::nullopt;

    // As the Mac version builds it: a new clip that takes the gain, the fade
    // out and its curve; the left half keeps the rest and loses its fade out.
    ClipDocument right;
    right.id = newID();
    right.filePath = source.filePath;
    right.originalDuration = source.originalDuration;
    setTrim (right, timelineTime, source.sourceStartTime + splitOffset, source.duration - splitOffset);
    setGainDB (right, source.gainDB);
    setFadeOut (right, source.fadeOutDuration);
    right.fadeOutCurve = source.fadeOutCurve;
    right.sourceTakeNumber = source.sourceTakeNumber;
    right.tempo = source.tempo;
    setTrim (source, source.startTime, source.sourceStartTime, splitOffset);
    setFadeOut (source, 0.0);
    const auto rightID = right.id;
    clips.insert (it + 1, right);
    return rightID;
}

std::vector<ClipDocument> clipPieces (const std::vector<ClipDocument>& clips, double start, double end)
{
    std::vector<ClipDocument> result;
    for (const auto& c : clips)
        if (auto p = piece (c, start, end))
            result.push_back (*p);
    return result;
}

namespace
{
/** AudioTrack.rebuildClips: each clip matching overlapping replaced by its pieces, in layer order. */
template <typename Pieces, typename Overlapping>
bool rebuildClips (std::vector<ClipDocument>& clips, Pieces pieces, Overlapping overlapping)
{
    bool changed = false;
    std::vector<ClipDocument> rebuilt;
    for (const auto& clip : clips)
    {
        const double clipEnd = clip.startTime + clip.duration;
        if (overlapping (clip, clipEnd))
        {
            changed = true;
            for (auto& p : pieces (clip, clipEnd))
                rebuilt.push_back (std::move (p));
        }
        else
            rebuilt.push_back (clip);
    }
    if (changed)
        clips = std::move (rebuilt);
    return changed;
}

void appendPiece (std::vector<ClipDocument>& out, std::optional<ClipDocument> p)
{
    if (p.has_value())
        out.push_back (std::move (*p));
}
} // namespace

bool removeAudio (std::vector<ClipDocument>& clips, double start, double end)
{
    return rebuildClips (clips,
        [&] (const ClipDocument& clip, double clipEnd)
        {
            std::vector<ClipDocument> out;
            appendPiece (out, piece (clip, clip.startTime, start));
            appendPiece (out, piece (clip, end, clipEnd));
            return out;
        },
        [&] (const ClipDocument& clip, double clipEnd) { return clip.startTime < end && clipEnd > start; });
}

bool cropAudio (std::vector<ClipDocument>& clips, double start, double end)
{
    return rebuildClips (clips,
        [&] (const ClipDocument& clip, double)
        {
            std::vector<ClipDocument> out;
            appendPiece (out, piece (clip, start, end));
            return out;
        },
        [&] (const ClipDocument& clip, double clipEnd) { return clip.startTime < start || clipEnd > end; });
}

bool splitAudio (std::vector<ClipDocument>& clips, std::vector<double> times)
{
    std::sort (times.begin(), times.end());
    auto cuts = [&] (const ClipDocument& clip, double clipEnd)
    {
        std::vector<double> result;
        for (double t : times)
            if (t > clip.startTime + minimumDuration && t < clipEnd - minimumDuration)
                result.push_back (t);
        return result;
    };
    return rebuildClips (clips,
        [&] (const ClipDocument& clip, double clipEnd)
        {
            std::vector<double> edges { clip.startTime };
            for (double t : cuts (clip, clipEnd))
                edges.push_back (t);
            edges.push_back (clipEnd);
            std::vector<ClipDocument> out;
            for (size_t i = 0; i + 1 < edges.size(); ++i)
                appendPiece (out, piece (clip, edges[i], edges[i + 1]));
            return out;
        },
        [&] (const ClipDocument& clip, double clipEnd) { return ! cuts (clip, clipEnd).empty(); });
}

void replaceClip (std::vector<ClipDocument>& clips, const juce::String& clipID, const std::vector<ClipDocument>& pieces)
{
    auto it = std::find_if (clips.begin(), clips.end(), [&] (const ClipDocument& c) { return c.id == clipID; });
    if (it == clips.end())
        return;
    const auto index = it - clips.begin();
    clips.erase (it);
    clips.insert (clips.begin() + index, pieces.begin(), pieces.end());
}

juce::String duplicateName (const juce::String& name, const std::set<juce::String>& taken)
{
    auto base = name;
    juce::int64 number = 2;
    const int space = name.lastIndexOfChar (' ');
    if (space >= 0)
    {
        const auto digits = name.substring (space + 1);
        if (digits.isNotEmpty() && digits.containsOnly ("0123456789"))
        {
            // Below 1,000,000 (leading zeros allowed, as Swift's Int() reads them).
            if (digits.trimCharactersAtStart ("0").length() <= 6)
            {
                base = name.substring (0, space);
                number = digits.getLargeIntValue() + 1;
            }
        }
    }
    while (taken.count (base + " " + juce::String (number)) > 0)
        ++number;
    return base + " " + juce::String (number);
}

std::vector<ClipDocument> stripSilencePieces (const ClipDocument& clip, const std::vector<std::pair<double, double>>& silences,
                                              double fadeDuration, double minimumSilence, std::optional<double> givenLength)
{
    const double length = givenLength.value_or (clip.duration);
    // The fades lie outside the detected sound, reaching into the silence.
    // Each silence is at least the minimum length, so at most half of it on
    // each side keeps neighbouring pieces apart.
    const double fade = std::min (fadeDuration, minimumSilence / 2.0);
    const double clipEnd = clip.startTime + clip.duration;
    std::vector<std::pair<double, double>> sound;
    double soundStart = 0.0;
    for (const auto& [silenceStart, silenceEnd] : silences)
    {
        if (silenceStart > soundStart)
            sound.push_back ({ soundStart, silenceStart });
        soundStart = silenceEnd;
    }
    if (soundStart < length)
        sound.push_back ({ soundStart, length });

    std::vector<ClipDocument> pieces;
    for (const auto& [rangeStart, rangeEnd] : sound)
    {
        const double start = rangeStart > 0.0 ? clip.startTime + std::max (0.0, rangeStart - fade) : clip.startTime;
        const double end = rangeEnd < length ? std::min (clipEnd, clip.startTime + rangeEnd + fade) : clipEnd;
        auto p = piece (clip, start, end);
        if (! p.has_value())
            continue;
        // Edges shared with the original clip keep its fades.
        const double pieceFade = std::min (fade, p->duration / 2.0);
        if (start > clip.startTime)
            setFadeIn (*p, pieceFade);
        if (end < clipEnd)
            setFadeOut (*p, pieceFade);
        pieces.push_back (*p);
    }
    return pieces;
}

bool sameCurve (const FadeCurve& a, const FadeCurve& b)
{
    return a.kind == b.kind && (a.kind != FadeCurve::Kind::bend || a.midpoint == b.midpoint);
}

bool sameClip (const ClipDocument& a, const ClipDocument& b)
{
    auto sameGain = [] (double x, double y) { return x == y || (isSilentGain (x) && isSilentGain (y)); };
    return a.id == b.id && a.startTime == b.startTime && a.sourceStartTime == b.sourceStartTime
        && a.duration == b.duration && a.originalDuration == b.originalDuration && sameGain (a.gainDB, b.gainDB)
        && a.isMuted == b.isMuted && a.fadeInDuration == b.fadeInDuration && a.fadeOutDuration == b.fadeOutDuration
        && sameCurve (a.fadeInCurve, b.fadeInCurve) && sameCurve (a.fadeOutCurve, b.fadeOutCurve)
        && a.sourceTakeNumber == b.sourceTakeNumber && a.tempo == b.tempo && a.filePath == b.filePath;
}

bool sameClips (const std::vector<ClipDocument>& a, const std::vector<ClipDocument>& b)
{
    return a.size() == b.size() && std::equal (a.begin(), a.end(), b.begin(), sameClip);
}

bool sameMIDIClips (const std::vector<MIDIClipDocument>& a, const std::vector<MIDIClipDocument>& b)
{
    auto sameNote = [] (const MIDINote& x, const MIDINote& y)
    {
        return x.startTick == y.startTick && x.lengthTicks == y.lengthTicks && x.pitch == y.pitch
            && x.velocity == y.velocity && x.channel == y.channel && x.isMuted == y.isMuted;
    };
    auto sameEvent = [] (const MIDIChannelEvent& x, const MIDIChannelEvent& y)
    {
        return x.tick == y.tick && x.status == y.status && x.data1 == y.data1 && x.data2 == y.data2;
    };
    auto sameMIDIClip = [&] (const MIDIClipDocument& x, const MIDIClipDocument& y)
    {
        return x.id == y.id && x.startTick == y.startTick && x.lengthTicks == y.lengthTicks
            && x.contentOffsetTicks == y.contentOffsetTicks && x.isMuted == y.isMuted
            && x.notes.size() == y.notes.size() && std::equal (x.notes.begin(), x.notes.end(), y.notes.begin(), sameNote)
            && x.events.size() == y.events.size() && std::equal (x.events.begin(), x.events.end(), y.events.begin(), sameEvent);
    };
    return a.size() == b.size() && std::equal (a.begin(), a.end(), b.begin(), sameMIDIClip);
}

bool sameAutomation (const std::vector<VolumeAutomationPoint>& a, const std::vector<VolumeAutomationPoint>& b)
{
    return a.size() == b.size()
        && std::equal (a.begin(), a.end(), b.begin(), [] (const VolumeAutomationPoint& x, const VolumeAutomationPoint& y)
                       { return x.id == y.id && x.time == y.time && x.level == y.level && x.curve == y.curve; });
}
} // namespace ClipEdit
} // namespace mydaw
