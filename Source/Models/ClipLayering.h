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

#include <map>
#include <optional>
#include <set>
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
    /** MIDI clips for the layer-order rules only (in ticks, without fades):
        overlapping MIDI clips all sound. */
    std::vector<ClipLayerSpan> spans (const std::vector<MIDIClipDocument>& clips);

    /** Final envelope of a clip at time t: own fades times every upper clip's pass-through. */
    double gain (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, double t);

    /** Splits a clip into plain / hidden / shaped pieces. */
    std::vector<Segment> segments (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID);

    /** True when the clip's edge (start or end) lies under an upper clip. */
    bool isEdgeCovered (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart);

    /** The parts of the clip that lie under upper clips, whatever their fades,
        in seconds from the clip's start. */
    std::vector<std::pair<double, double>> coveredRanges (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID);

    /** True when the clip's whole fade at one end lies under upper clips, one or several together. */
    bool isFadeCovered (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart, double duration);

    /** True when the clip's fade at one end cannot be edited: its edge lies under an
        upper clip, and no part of the fade shows beside that clip. What shows is
        heard with the clip's own fade. */
    bool isFadeLocked (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart, double duration);

    /** Where on a fade its curve handle goes, as fade progress (0 = silent end,
        1 = full level): halfway, or in the middle of the longest part that shows
        when the halfway point lies under an upper clip. */
    double curveHandleProgress (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart, double duration);

    /** The fade shape to draw for a clip edge, with .auto resolved. */
    FadeCurve resolvedCurve (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID, bool atStart);

    //==========================================================================
    // Layer order

    /** ids (bottom to top) with targets moved above all others. They keep their
        order among themselves, except that primary ends on top. */
    std::vector<juce::String> raising (const std::set<juce::String>& targets, const juce::String& primary,
                                       const std::vector<juce::String>& ids);

    /** Puts the clips above all others on their track (raising). False when nothing changes. */
    bool raiseClips (std::vector<ClipDocument>& clips, const std::set<juce::String>& targets, const juce::String& primary);
    bool raiseClips (std::vector<MIDIClipDocument>& clips, const std::set<juce::String>& targets, const juce::String& primary);

    /** The number shown on each clip: its place in the track's layer order,
        counted through all clips of the track whether they overlap or not. 1 is
        the bottom one; a clip in a higher layer has a higher number. */
    std::map<juce::String, int> layerNumbers (const std::vector<ClipLayerSpan>& spans);

    /** The clips lying wholly under other clips and beneath clipID somewhere,
        topmost first: they cannot be clicked. Muted clips are drawn too, so they
        hide what is below them. */
    std::vector<juce::String> hiddenClips (const std::vector<ClipLayerSpan>& spans, const juce::String& clipID);

    //==========================================================================
    // Seams

    /** An audible clip edge inside another clip: without a fade it can click. */
    struct Seam
    {
        juce::String clipID;
        bool atStart = false;
        juce::String partnerID;
        /** The edge lies under the partner's fade, rather than on top of it. */
        bool partnerIsAbove = false;
        juce::String file, partnerFile;
        /** The edge's place in the clip's file and in the partner's. */
        double filePosition = 0.0, partnerFilePosition = 0.0;
        /** Both clips play the same samples here, so the change is inaudible and
            an equal-power crossfade would only add a bump. */
        bool isContinuous = false;

        /** The same seam before and after an edit: the same pair of clips, or
            (after a split, which makes new clips) the same pair of audio places. */
        bool matches (const Seam& other) const;
    };

    /** The audible clip edges that lie inside another unmuted clip, in layer
        order. An edge where the next piece begins in the same layer (a split) is
        none: the sound goes on there. An edge under the full level of an upper
        clip is silent and counts only for the clips in moved: those get their
        fades wherever the edge lands, the clips left in place do not. */
    std::vector<Seam> seams (const std::vector<ClipDocument>& clips, const std::set<juce::String>& moved = {});

    /** The seams of after that before did not have and whose edge has no fade. A
        seam that was there keeps its hard cut: it may be wanted. So does one
        between clips of a wanted set. */
    std::vector<Seam> seamsNeedingFade (const std::vector<ClipDocument>& before, const std::vector<ClipDocument>& after,
                                        const std::vector<std::set<juce::String>>& wanted = {},
                                        const std::set<juce::String>& moved = {});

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
