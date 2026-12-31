// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ClipLayering.h"

#include <algorithm>
#include <cmath>

namespace mydaw
{
namespace Fade
{
bool equal (const FadeCurve& a, const FadeCurve& b)
{
    return a.kind == b.kind && (a.kind != FadeCurve::Kind::bend || a.midpoint == b.midpoint);
}

FadeCurve resolved (const FadeCurve& curve, bool crossfade)
{
    if (curve.kind == FadeCurve::Kind::automatic)
        return crossfade ? equalPower() : linear();
    return curve;
}

double midpointGain (const FadeCurve& curve)
{
    switch (curve.kind)
    {
        case FadeCurve::Kind::automatic:  return 0.5;
        case FadeCurve::Kind::equalPower: return std::sin (juce::MathConstants<double>::pi / 4.0);
        case FadeCurve::Kind::bend:       return curve.midpoint;
    }
    return 0.5;
}

FadeCurve withMidpoint (double midpoint)
{
    const auto v = juce::jlimit (minimumMidpoint, maximumMidpoint, midpoint);
    if (std::abs (v - midpointGain (equalPower())) < 0.02)
        return equalPower();
    if (std::abs (v - 0.5) < 0.02)
        return linear();
    return { FadeCurve::Kind::bend, v };
}

double value (const FadeCurve& curve, double ramp)
{
    const auto r = juce::jlimit (0.0, 1.0, ramp);
    switch (curve.kind)
    {
        case FadeCurve::Kind::automatic:  return r;
        case FadeCurve::Kind::equalPower: return std::sin (r * juce::MathConstants<double>::pi / 2.0);
        case FadeCurve::Kind::bend:
        {
            // r^p passes through (0.5, midpoint).
            // Out of range (a damaged project) it would be no number, or endlessly loud.
            const auto exponent = std::log (juce::jlimit (minimumMidpoint, maximumMidpoint, curve.midpoint)) / std::log (0.5);
            return std::pow (r, exponent);
        }
    }
    return r;
}
} // namespace Fade

namespace ClipLayering
{
namespace
{
double clamp01 (double v) { return juce::jlimit (0.0, 1.0, v); }

double fadeInRamp (const ClipLayerSpan& s, double t)
{
    return s.fadeIn > 0.0 ? clamp01 ((t - s.start) / s.fadeIn) : 1.0;
}

double fadeOutRamp (const ClipLayerSpan& s, double t)
{
    return s.fadeOut > 0.0 ? clamp01 ((s.end - t) / s.fadeOut) : 1.0;
}

int indexOf (const std::vector<ClipLayerSpan>& spans, const juce::String& id)
{
    for (size_t i = 0; i < spans.size(); ++i)
        if (spans[i].id == id)
            return (int) i;
    return -1;
}

/** True when the fade crosses audio of a lower clip rather than silence. */
bool isCrossfade (const std::vector<ClipLayerSpan>& spans, int index, bool atStart)
{
    const auto& s = spans[(size_t) index];
    const auto from = atStart ? s.start : s.end - s.fadeOut;
    const auto to = atStart ? s.start + s.fadeIn : s.end;
    for (int i = 0; i < index; ++i)
    {
        const auto& lower = spans[(size_t) i];
        if (! lower.isMuted && lower.start < std::max (to, from + 1e-6) && lower.end > from)
            return true;
    }
    return false;
}

FadeCurve curve (const std::vector<ClipLayerSpan>& spans, int index, bool atStart)
{
    const auto& s = spans[(size_t) index];
    return Fade::resolved (atStart ? s.fadeInCurve : s.fadeOutCurve, isCrossfade (spans, index, atStart));
}

/** Gain a lower clip keeps under an upper clip's fade: the curve mirrored in time. */
double complement (double ramp, const FadeCurve& c) { return Fade::value (c, 1.0 - ramp); }

double ownGain (const std::vector<ClipLayerSpan>& spans, int index, double t)
{
    const auto& s = spans[(size_t) index];
    const auto in = Fade::value (curve (spans, index, true), fadeInRamp (s, t));
    const auto out = Fade::value (curve (spans, index, false), fadeOutRamp (s, t));
    return std::min (in, out);
}

double mask (const std::vector<ClipLayerSpan>& spans, int upperIndex, double t)
{
    const auto& upper = spans[(size_t) upperIndex];
    if (upper.isMuted || t < upper.start || t >= upper.end)
        return 1.0;
    const auto throughIn = complement (fadeInRamp (upper, t), curve (spans, upperIndex, true));
    const auto throughOut = complement (fadeOutRamp (upper, t), curve (spans, upperIndex, false));
    return std::max (throughIn, throughOut);
}
} // namespace

double playableDuration (const ClipDocument& clip)
{
    const auto available = clip.originalDuration > 0.0
                               ? std::min (clip.duration, std::max (0.0, clip.originalDuration - clip.sourceStartTime))
                               : clip.duration;
    return std::max (0.0, available);
}

std::vector<ClipLayerSpan> spans (const std::vector<ClipDocument>& clips)
{
    std::vector<ClipLayerSpan> result;
    result.reserve (clips.size());
    for (const auto& clip : clips)
        result.push_back ({ clip.id, clip.startTime, clip.startTime + playableDuration (clip),
                            clip.fadeInDuration, clip.fadeOutDuration, clip.isMuted,
                            clip.fadeInCurve, clip.fadeOutCurve });
    return result;
}

std::vector<ClipLayerSpan> spans (const std::vector<MIDIClipDocument>& clips)
{
    std::vector<ClipLayerSpan> result;
    result.reserve (clips.size());
    for (const auto& clip : clips)
    {
        ClipLayerSpan span;
        span.id = clip.id;
        span.start = (double) clip.startTick;
        span.end = (double) (clip.startTick + clip.lengthTicks);
        span.isMuted = clip.isMuted;
        result.push_back (std::move (span));
    }
    return result;
}

double gain (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, double t)
{
    const auto index = indexOf (spans, clipID);
    if (index < 0)
        return 1.0;
    const auto& s = spans[(size_t) index];
    if (t < s.start || t >= s.end)
        return 0.0;
    auto v = ownGain (spans, index, t);
    for (int upper = index + 1; upper < (int) spans.size() && v != 0.0; ++upper)
        v *= mask (spans, upper, t);
    return v;
}

std::vector<Segment> segments (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID)
{
    const auto index = indexOf (spans, clipID);
    if (index < 0)
        return {};
    const auto& s = spans[(size_t) index];
    if (! (s.end > s.start))
        return {};

    std::vector<const ClipLayerSpan*> uppers;
    for (size_t i = (size_t) index + 1; i < spans.size(); ++i)
        if (! spans[i].isMuted && spans[i].start < s.end && spans[i].end > s.start)
            uppers.push_back (&spans[i]);

    std::vector<double> cuts { s.start + s.fadeIn, s.end - s.fadeOut };
    for (auto* u : uppers)
    {
        cuts.push_back (u->start);
        cuts.push_back (u->start + u->fadeIn);
        cuts.push_back (u->end - u->fadeOut);
        cuts.push_back (u->end);
    }
    std::vector<double> points { s.start, s.end };
    for (auto c : cuts)
        if (c > s.start && c < s.end)
            points.push_back (c);
    std::sort (points.begin(), points.end());
    points.erase (std::unique (points.begin(), points.end()), points.end());

    std::vector<Segment> result;
    for (size_t i = 0; i + 1 < points.size(); ++i)
    {
        const auto a = points[i];
        const auto b = points[i + 1];
        if (! (b - a > 1e-9))
            continue;
        SegmentKind kind;
        const auto hidden = std::any_of (uppers.begin(), uppers.end(), [&] (auto* u)
                                         { return u->start + u->fadeIn <= a && b <= u->end - u->fadeOut; });
        const auto clear = std::all_of (uppers.begin(), uppers.end(), [&] (auto* u)
                                        { return u->end <= a || u->start >= b; });
        if (hidden)
            kind = SegmentKind::hidden;
        else if (clear && a >= s.start + s.fadeIn && b <= s.end - s.fadeOut)
            kind = SegmentKind::plain;
        else
            kind = SegmentKind::shaped;

        if (! result.empty() && result.back().kind == kind && std::abs (result.back().end - a) < 1e-9)
            result.back().end = b;
        else
            result.push_back ({ a, b, kind });
    }
    return result;
}

bool isEdgeCovered (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart)
{
    const auto index = indexOf (spans, clipID);
    if (index < 0)
        return false;
    const auto& s = spans[(size_t) index];
    const auto edge = atStart ? s.start : s.end;
    for (size_t i = (size_t) index + 1; i < spans.size(); ++i)
        if (! spans[i].isMuted && spans[i].start <= edge && edge <= spans[i].end)
            return true;
    return false;
}

std::vector<std::pair<double, double>> coveredRanges (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID)
{
    const auto index = indexOf (spans, clipID);
    if (index < 0)
        return {};
    const auto& s = spans[(size_t) index];
    std::vector<std::pair<double, double>> result;
    for (size_t i = (size_t) index + 1; i < spans.size(); ++i)
    {
        const double start = std::max (s.start, spans[i].start), end = std::min (s.end, spans[i].end);
        if (! spans[i].isMuted && start < end)
            result.push_back ({ start - s.start, end - s.start });
    }
    return result;
}

bool isFadeCovered (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart, double duration)
{
    const auto index = indexOf (spans, clipID);
    if (index < 0 || ! (duration > 0.0))
        return false;
    constexpr double tolerance = 1e-6;
    const double length = spans[(size_t) index].end - spans[(size_t) index].start;
    const double end = atStart ? std::min (length, duration) : length;
    double reached = atStart ? 0.0 : std::max (0.0, length - duration);
    auto ranges = coveredRanges (spans, clipID);
    std::sort (ranges.begin(), ranges.end());
    for (const auto& range : ranges)
    {
        if (range.first > reached + tolerance)
            break;
        reached = std::max (reached, range.second);
    }
    return reached >= end - tolerance;
}

bool isFadeLocked (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart, double duration)
{
    return isEdgeCovered (spans, clipID, atStart) && (duration <= 0.0 || isFadeCovered (spans, clipID, atStart, duration));
}

double curveHandleProgress (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart, double duration)
{
    const auto index = indexOf (spans, clipID);
    if (index < 0 || ! (duration > 0.0))
        return 0.5;
    const double length = spans[(size_t) index].end - spans[(size_t) index].start;
    // In fade progress, from the clip's edge inwards.
    auto covered = coveredRanges (spans, clipID);
    for (auto& range : covered)
        range = atStart ? std::make_pair (range.first / duration, range.second / duration)
                        : std::make_pair ((length - range.second) / duration, (length - range.first) / duration);
    std::sort (covered.begin(), covered.end());
    if (std::none_of (covered.begin(), covered.end(), [] (const auto& range) { return range.first < 0.5 && range.second > 0.5; }))
        return 0.5;
    covered.push_back ({ 1.0, 1.0 });
    std::pair<double, double> best { 0.5, 0.5 };
    double reached = 0.0;
    for (const auto& range : covered)
    {
        const double end = std::min (1.0, range.first);
        if (end - reached > best.second - best.first)
            best = { reached, end };
        reached = std::max (reached, range.second);
    }
    return (best.first + best.second) / 2.0;
}

FadeCurve resolvedCurve (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart)
{
    const auto index = indexOf (spans, clipID);
    return index < 0 ? Fade::linear() : curve (spans, index, atStart);
}

//==============================================================================
std::vector<juce::String> raising (const std::set<juce::String>& targets, const juce::String& primary,
                                   const std::vector<juce::String>& ids)
{
    std::vector<juce::String> result, raised;
    for (const auto& id : ids)
        (targets.count (id) > 0 ? raised : result).push_back (id);
    if (auto it = std::find (raised.begin(), raised.end(), primary); it != raised.end())
        std::rotate (it, it + 1, raised.end());
    result.insert (result.end(), raised.begin(), raised.end());
    return result;
}

namespace
{
template <typename Clip>
bool raise (std::vector<Clip>& clips, const std::set<juce::String>& targets, const juce::String& primary)
{
    std::vector<juce::String> ids;
    for (const auto& c : clips)
        ids.push_back (c.id);
    const auto order = raising (targets, primary, ids);
    if (order == ids)
        return false;
    std::vector<Clip> reordered;
    reordered.reserve (clips.size());
    for (const auto& id : order)
        reordered.push_back (*std::find_if (clips.begin(), clips.end(), [&] (const Clip& c) { return c.id == id; }));
    clips = std::move (reordered);
    return true;
}
} // namespace

bool raiseClips (std::vector<ClipDocument>& clips, const std::set<juce::String>& targets, const juce::String& primary)
{
    return raise (clips, targets, primary);
}

bool raiseClips (std::vector<MIDIClipDocument>& clips, const std::set<juce::String>& targets, const juce::String& primary)
{
    return raise (clips, targets, primary);
}

std::map<juce::String, int> layerNumbers (const std::vector<ClipLayerSpan>& spans)
{
    std::map<juce::String, int> result;
    for (size_t i = 0; i < spans.size(); ++i)
        result[spans[i].id] = (int) i + 1;
    return result;
}

std::vector<juce::String> hiddenClips (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID)
{
    std::vector<juce::String> result;
    const auto top = indexOf (spans, clipID);
    for (int i = top - 1; i >= 0; --i)
    {
        const auto& s = spans[(size_t) i];
        if (! (s.start < spans[(size_t) top].end && s.end > spans[(size_t) top].start))
            continue;
        std::vector<const ClipLayerSpan*> uppers;
        for (size_t u = (size_t) i + 1; u < spans.size(); ++u)
            uppers.push_back (&spans[u]);
        std::sort (uppers.begin(), uppers.end(), [] (auto* a, auto* b) { return a->start < b->start; });
        auto covered = s.start;
        for (auto* u : uppers)
            if (u->start <= covered + 1e-6)
                covered = std::max (covered, u->end);
        if (covered >= s.end - 1e-6)
            result.push_back (s.id);
    }
    return result;
}

//==============================================================================
bool Seam::matches (const Seam& other) const
{
    if (atStart != other.atStart || partnerIsAbove != other.partnerIsAbove)
        return false;
    if (clipID == other.clipID && partnerID == other.partnerID)
        return true;
    return file == other.file && partnerFile == other.partnerFile
        && std::abs (filePosition - other.filePosition) < 1e-4
        && std::abs (partnerFilePosition - other.partnerFilePosition) < 1e-4;
}

std::vector<Seam> seams (const std::vector<ClipDocument>& clips, const std::set<juce::String>& moved)
{
    const auto all = spans (clips);
    const auto count = (int) all.size();
    constexpr double tolerance = 1e-6;
    auto origin = [] (const ClipDocument& c) { return c.startTime - c.sourceStartTime; };
    std::vector<Seam> result;
    for (int index = 0; index < count; ++index)
    {
        const auto& s = all[(size_t) index];
        if (s.isMuted || ! (s.end > s.start))
            continue;
        for (const bool atStart : { true, false })
        {
            const auto edge = atStart ? s.start : s.end;
            std::vector<int> spanning;
            for (int i = 0; i < count; ++i)
                if (i != index && ! all[(size_t) i].isMuted
                    && all[(size_t) i].start < edge - tolerance && all[(size_t) i].end > edge + tolerance)
                    spanning.push_back (i);
            // Under the full level of an upper clip the edge is silent.
            if (spanning.empty()
                || (moved.count (s.id) == 0
                    && ! std::all_of (spanning.begin(), spanning.end(),
                                      [&] (int i) { return i < index || mask (all, i, edge) > 1e-6; })))
                continue;
            bool continues = false;
            for (int other = 0; other < count && ! continues; ++other)
            {
                const auto& o = all[(size_t) other];
                continues = other != index && ! o.isMuted && std::abs ((atStart ? o.end : o.start) - edge) < tolerance
                         && std::all_of (spanning.begin(), spanning.end(), [&] (int i) { return (i < index) == (i < other); });
            }
            if (continues)
                continue;
            const auto partner = spanning.back();
            const auto& clip = clips[(size_t) index];
            const auto& other = clips[(size_t) partner];
            Seam seam;
            seam.clipID = clip.id;
            seam.atStart = atStart;
            seam.partnerID = other.id;
            seam.partnerIsAbove = partner > index;
            seam.file = clip.filePath;
            seam.partnerFile = other.filePath;
            seam.filePosition = edge - origin (clip);
            seam.partnerFilePosition = edge - origin (other);
            seam.isContinuous = partner < index && clip.filePath == other.filePath
                             && std::abs (origin (clip) - origin (other)) < 1e-5 && clip.gainDB == other.gainDB;
            result.push_back (std::move (seam));
        }
    }
    return result;
}

std::vector<Seam> seamsNeedingFade (const std::vector<ClipDocument>& before, const std::vector<ClipDocument>& after,
                                    const std::vector<std::set<juce::String>>& wanted, const std::set<juce::String>& moved)
{
    auto known = seams (before, moved);
    for (const auto& ids : wanted)
    {
        std::vector<ClipDocument> set;
        std::copy_if (after.begin(), after.end(), std::back_inserter (set), [&] (const ClipDocument& c) { return ids.count (c.id) != 0; });
        const auto kept = seams (set, moved);
        known.insert (known.end(), kept.begin(), kept.end());
    }
    auto result = seams (after, moved);
    result.erase (std::remove_if (result.begin(), result.end(), [&] (const Seam& seam)
    {
        auto it = std::find_if (after.begin(), after.end(), [&] (const ClipDocument& c) { return c.id == seam.clipID; });
        return it == after.end() || (seam.atStart ? it->fadeInDuration : it->fadeOutDuration) > 0.0
            || std::any_of (known.begin(), known.end(), [&] (const Seam& k) { return k.matches (seam); });
    }), result.end());
    return result;
}

//==============================================================================
std::optional<Envelope> Envelope::make (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID)
{
    const auto index = indexOf (spans, clipID);
    if (index < 0)
        return std::nullopt;
    Envelope e;
    e.own = spans[(size_t) index];
    e.fadeInCurve = curve (spans, index, true);
    e.fadeOutCurve = curve (spans, index, false);
    for (int i = index + 1; i < (int) spans.size(); ++i)
    {
        const auto& u = spans[(size_t) i];
        if (! u.isMuted && u.start < e.own.end && u.end > e.own.start)
            e.uppers.push_back ({ u, curve (spans, i, true), curve (spans, i, false) });
    }
    e.pieces = segments (spans, clipID);
    return e;
}

bool Envelope::hasShape() const
{
    return std::any_of (pieces.begin(), pieces.end(), [] (const Segment& s) { return s.kind != SegmentKind::plain; });
}

double Envelope::gain (double t) const
{
    if (t < own.start || t >= own.end || pieces.empty())
        return 0.0;
    int low = 0;
    int high = (int) pieces.size() - 1;
    while (low < high)
    {
        const auto middle = (low + high + 1) / 2;
        if (pieces[(size_t) middle].start <= t)
            low = middle;
        else
            high = middle - 1;
    }
    switch (pieces[(size_t) low].kind)
    {
        case SegmentKind::plain:  return 1.0;
        case SegmentKind::hidden: return 0.0;
        case SegmentKind::shaped: break;
    }
    auto v = std::min (Fade::value (fadeInCurve, fadeInRamp (own, t)), Fade::value (fadeOutCurve, fadeOutRamp (own, t)));
    for (const auto& u : uppers)
    {
        if (t < u.span.start || t >= u.span.end)
            continue;
        v *= std::max (complement (fadeInRamp (u.span, t), u.fadeInCurve),
                       complement (fadeOutRamp (u.span, t), u.fadeOutCurve));
        if (v == 0.0)
            break;
    }
    return v;
}
} // namespace ClipLayering
} // namespace mydaw
