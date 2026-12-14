// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Clip overlaps and fade curves (ClipLayering.swift), shared by playback and
// drawing. Where clips overlap the upper (later) clip plays and the lower one
// is silenced; across the upper clip's fades the lower clip gets the
// complementary fade, so the upper clip's fade handles act as crossfades.
// Nothing is stored: everything follows from the clip positions.

#pragma once

#include "ProjectDocument.h"

#include <optional>
#include <vector>

namespace mydaw
{
namespace Fade
{
    constexpr double minimumMidpoint = 0.05;   // FadeCurve.midpointRange
    constexpr double maximumMidpoint = 0.95;

    inline FadeCurve linear() { return { FadeCurve::Kind::bend, 0.5 }; }
    inline FadeCurve equalPower() { return { FadeCurve::Kind::equalPower, 0.5 }; }
    bool equal (const FadeCurve& a, const FadeCurve& b);

    /** .auto made concrete: equal power across a crossfade, linear against silence. */
    FadeCurve resolved (const FadeCurve& curve, bool crossfade);

    /** Gain at the fade's halfway point. */
    double midpointGain (const FadeCurve& curve);

    /** The curve with the given halfway gain, snapping to linear and equal power near them. */
    FadeCurve withMidpoint (double midpoint);

    /** Gain for fade progress ramp (0 = silent end, 1 = full level). */
    double value (const FadeCurve& curve, double ramp);
}

/** Timeline extent of one clip, in layer order (later clips are on top). */
struct ClipLayerSpan
{
    juce::String id;
    double start = 0.0;
    double end = 0.0;
    double fadeIn = 0.0;
    double fadeOut = 0.0;
    bool isMuted = false;
    FadeCurve fadeInCurve;
    FadeCurve fadeOutCurve;
};

namespace ClipLayering
{
    enum class SegmentKind { plain, hidden, shaped };

    struct Segment
    {
        double start = 0.0;
        double end = 0.0;
        SegmentKind kind = SegmentKind::plain;
    };

    /** The playable length of a clip: its duration, limited by what the file holds after the source start. */
    double playableDuration (const ClipDocument& clip);

    std::vector<ClipLayerSpan> spans (const std::vector<ClipDocument>& clips);

    /** Final envelope of a clip at time t: own fades times every upper clip's pass-through. */
    double gain (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, double t);

    /** Splits a clip into plain / hidden / shaped pieces. */
    std::vector<Segment> segments (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID);

    /** True when the clip's edge lies under an upper clip (its fade handle is locked). */
    bool isEdgeCovered (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart);

    /** The fade shape to draw for a clip edge, with .auto resolved. */
    FadeCurve resolvedCurve (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart);

    /** gain() prepared once for one clip, for evaluating per peak or per sample. */
    class Envelope
    {
    public:
        /** nullopt when the clip is not in spans. */
        static std::optional<Envelope> make (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID);

        /** False when the clip plays at unity throughout. */
        bool hasShape() const;

        /** The same value as ClipLayering::gain. */
        double gain (double t) const;

        const ClipLayerSpan& span() const { return own; }

    private:
        struct UpperMask
        {
            ClipLayerSpan span;
            FadeCurve fadeInCurve, fadeOutCurve;
        };

        ClipLayerSpan own;
        FadeCurve fadeInCurve, fadeOutCurve;
        std::vector<UpperMask> uppers;
        std::vector<Segment> pieces;
    };
}
} // namespace mydaw
