// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "Pictures.h"
#include "../MyReverb.h"

namespace mydaw::fxui
{
// Drawing -------------------------------------------------------------------------------

namespace Draw
{
float textWidth (const juce::String& string, float size, bool bold)
{
    return juce::GlyphArrangement::getStringWidth (font (size, bold), string);
}

void text (juce::Graphics& g, const juce::String& string, float size, juce::Colour colour, juce::Point<float> p,
           juce::Justification anchor, bool bold)
{
    const float w = std::ceil (textWidth (string, size, bold)) + 2, h = std::ceil (size * 1.3f);
    const float x = anchor.testFlags (juce::Justification::left) ? p.x
                  : anchor.testFlags (juce::Justification::right) ? p.x - w : p.x - w / 2;
    const float y = anchor.testFlags (juce::Justification::top) ? p.y
                  : anchor.testFlags (juce::Justification::bottom) ? p.y - h : p.y - h / 2;
    g.setColour (colour);
    g.setFont (font (size, bold));
    g.drawText (string, juce::Rectangle<float> (x, y, w, h),
                anchor.getOnlyHorizontalFlags() | juce::Justification::verticallyCentred, false);
}

void line (juce::Graphics& g, juce::Point<float> from, juce::Point<float> to, juce::Colour colour, float thickness)
{
    g.setColour (colour);
    g.drawLine ({ from, to }, thickness);
}

void dashed (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float on, float off, float thickness)
{
    const float lengths[] = { on, off };
    juce::Path dashes;
    juce::PathStrokeType (thickness).createDashedStroke (dashes, path, lengths, 2);
    g.setColour (colour);
    g.fillPath (dashes);
}

juce::Path lineThrough (const std::vector<juce::Point<float>>& points, bool closed)
{
    juce::Path path;
    for (size_t i = 0; i < points.size(); ++i)
        i == 0 ? path.startNewSubPath (points[i]) : path.lineTo (points[i]);
    if (closed)
        path.closeSubPath();
    return path;
}

void clipToWell (juce::Graphics& g, juce::Rectangle<float> r)
{
    juce::Path shape;
    shape.addRoundedRectangle (r, 2.0f);
    g.reduceClipRegion (shape);
    g.setColour (Palette::well);
    g.fillRect (r);
}
} // namespace Draw

namespace
{
juce::Path straight (juce::Point<float> from, juce::Point<float> to)
{
    return Draw::lineThrough ({ from, to });
}
using J = juce::Justification;
const juce::Colour white = juce::Colours::white;
} // namespace

void DraggedPicture::mouseDown (const juce::MouseEvent& e)
{
    isDragging = false;
    resetting = e.mods.isAltDown();
    if (resetting)
        resetAt (e.position);
}

void DraggedPicture::mouseDrag (const juce::MouseEvent& e)
{
    const auto distance = e.position - e.mouseDownPosition;
    if (resetting || (! isDragging && distance.isOrigin()))
        return;
    if (! isDragging)
    {
        isDragging = true;
        dragBegan (e.mouseDownPosition);
    }
    dragged (distance * (e.mods.isCtrlDown() ? 0.15f : 1.0f));
}

void DraggedPicture::mouseUp (const juce::MouseEvent&)
{
    isDragging = resetting = false;
}

// MyReverb ------------------------------------------------------------------------------

/** Fader travel for each parameter, giving the useful part of each range most of the travel. */
namespace ReverbTaper
{
constexpr double highPassThruZone = 0.04;   // HPF: bottom 4 % is Thru, then 20 Hz to 1 kHz (log)
constexpr double lowPassThruZone = 0.03;    // LPF: 200 Hz to 24 kHz (log); the top 3 % is Thru

double fraction (const fx::Parameter& parameter, float raw)
{
    using namespace fx::ReverbParameter;
    const double value = parameter.clamp (raw);
    switch (parameter.address)
    {
        case hpf:
            if (isHighPassThru ((float) value))
                return 0;
            return highPassThruZone + (1 - highPassThruZone) * std::max (0.0, std::log (std::max (value, 20.0) / 20) / std::log (50.0));
        case lpf:
            if (isLowPassThru ((float) value))
                return 1;
            return (1 - lowPassThruZone) * std::log (value / 200) / std::log (120.0);
        case rt: return std::log (value / 0.1) / std::log (600.0);
        case preDelay: return std::sqrt (value);
        default: return value / 100;
    }
}

float value (const fx::Parameter& parameter, double f)
{
    using namespace fx::ReverbParameter;
    f = juce::jlimit (0.0, 1.0, f);
    double v = 0;
    switch (parameter.address)
    {
        case hpf: v = f < highPassThruZone ? 0 : 20 * std::pow (50.0, (f - highPassThruZone) / (1 - highPassThruZone)); break;
        case lpf: v = f >= 1 - lowPassThruZone ? 24000 : 200 * std::pow (120.0, f / (1 - lowPassThruZone)); break;
        case rt: v = 0.1 * std::pow (600.0, f); break;
        case preDelay: v = f * f; break;
        default: v = f * 100; break;
    }
    return parameter.clamp ((float) v);
}
} // namespace ReverbTaper

namespace
{
namespace RP = fx::ReverbParameter;

namespace ReverbColours
{
const juce::Colour tail = rgb (0.45, 0.75, 0.98), preDelay = rgb (0.98, 0.82, 0.2), filter = rgb (0.45, 0.88, 0.45),
                   width = rgb (0.78, 0.55, 1), label = white.withAlpha (0.45f);
}

/** Dragging sideways moves the parameter found where the drag began. */
class ReverbPicture : public DraggedPicture
{
public:
    explicit ReverbPicture (Editor& e) : editor (e) {}

protected:
    Editor& editor;
    double value (int address) const { return (double) editor.value (address); }
    juce::String shown (int address) const { return editor.parameter (address).displayString (editor.value (address)); }
    virtual int parameterAt (float x) const = 0;
    /** Fader travel for each pixel dragged to the right. */
    virtual double travelPerPixel (int address) const = 0;

private:
    int dragAddress = 0;
    double dragStart = 0;
    void dragBegan (juce::Point<float> p) override
    {
        dragAddress = parameterAt (p.x);
        dragStart = ReverbTaper::fraction (editor.parameter (dragAddress), editor.value (dragAddress));
    }
    void dragged (juce::Point<float> distance) override
    {
        editor.set (dragAddress, ReverbTaper::value (editor.parameter (dragAddress), dragStart + (double) distance.x * travelPerPixel (dragAddress)));
    }
    void resetAt (juce::Point<float> p) override { editor.reset (parameterAt (p.x)); }
};

/** Where things are in the decay graph. The dry sound stays at the left; PD
    moves the whole reverb away from it, on a scale of its own (square law, 0
    to 1 s), as 20 ms could not be seen next to seconds. The tail is linear in
    seconds, on the shortest scale that holds RT. */
struct ReverbDecayScale
{
    static constexpr double floor = -60.0;
    static constexpr float dryX = 8, topMargin = 16, bottomMargin = 12;
    float width, height;
    double preDelay, span;   // seconds that fit right of the reverb's start at a PD of 1 s

    ReverbDecayScale (float w, float h, double reverbTime, double pd) : width (w), height (h), preDelay (pd), span (65)
    {
        for (double s : { 0.25, 0.5, 1.0, 2.5, 5.0, 10.0, 25.0, 60.0 })
            if (reverbTime <= s * 0.95)
            {
                span = s;
                break;
            }
    }
    /** The reverb's start at a PD of 1 s; drags left of it move PD. */
    float lastStart() const { return std::round (width * 0.3f); }
    float start() const { return dryX + (float) std::sqrt (juce::jlimit (0.0, 1.0, preDelay)) * (lastStart() - dryX); }
    float pixelsPerSecond() const { return (width - lastStart()) / (float) span; }
    float x (double seconds) const { return start() + (float) seconds * pixelsPerSecond(); }
    float y (double decibels) const
    {
        return topMargin + (float) juce::jlimit (0.0, 1.0, decibels / floor) * (height - bottomMargin - topMargin);
    }
    static double decibels (double share) { return share > 0 ? std::max (20 * std::log10 (share), floor) : floor; }
};

/** The dry sound, the gap of PD, and the tail falling 60 dB in RT; MIX sets
    their heights. Dragging sideways moves PD in the left part, else RT. */
class ReverbDecayGraph : public ReverbPicture
{
public:
    using ReverbPicture::ReverbPicture;

    void paint (juce::Graphics& g) override
    {
        const double reverbTime = value (RP::rt), mix = value (RP::mix) / 100;
        const auto s = scale();
        const float bottom = s.y (ReverbDecayScale::floor), start = s.start();
        Draw::clipToWell (g, getLocalBounds().toFloat());
        for (const double decibels : { -20.0, -40.0, -60.0 })
        {
            const float y = s.y (decibels);
            Draw::line (g, { 0, y }, { s.width, y }, white.withAlpha (0.1f));
            Draw::text (g, juce::String ((int) decibels), 7, ReverbColours::label, { s.width - 2, y - 1 }, J::bottomRight);
        }
        const double step = s.span > 60 ? 15 : s.span / 5;
        for (double tick = step; tick < (double) ((s.width - 10 - start) / s.pixelsPerSecond()); tick += step)
        {
            const float x = s.x (tick);
            Draw::line (g, { x, ReverbDecayScale::topMargin }, { x, bottom }, white.withAlpha (0.07f));
            Draw::text (g, fx::format (tick < 1 && s.span < 2 ? "%.2gs" : "%.3gs", tick), 7, ReverbColours::label,
                        { x, s.height - 1 }, J::centredBottom);
        }

        // The tail: a filled slope with uneven bars, like a level display.
        const double wet = ReverbDecayScale::decibels (mix);
        if (mix > 0)
        {
            // Below full MIX the slope reaches the floor before RT.
            const double crossing = reverbTime * (1 - wet / ReverbDecayScale::floor);
            g.setColour (ReverbColours::tail.withAlpha (0.18f));
            g.fillPath (Draw::lineThrough ({ { start, bottom }, { start, s.y (wet) }, { s.x (crossing), bottom } }, true));
            juce::uint32 noise = 7;
            for (float x = start + 1.5f; x < s.x (crossing); x += 3)
            {
                noise = noise * 1664525u + 1013904223u;
                const double dip = (double) (noise >> 24) / 255 * 9;
                const double level = wet + ReverbDecayScale::floor * (double) ((x - start) / s.pixelsPerSecond()) / reverbTime - dip;
                if (level > ReverbDecayScale::floor)
                    Draw::line (g, { x, bottom }, { x, s.y (level) }, ReverbColours::tail.withAlpha (0.5f), 1.5f);
            }
            Draw::line (g, { start, s.y (wet) }, { s.x (crossing), bottom }, ReverbColours::tail, 1.6f);
        }

        // The dry sound: an outline when MIX leaves none of it.
        constexpr float dryX = ReverbDecayScale::dryX;
        juce::Path outline;
        outline.addRectangle (dryX - 2, s.y (0), 4, bottom - s.y (0));
        Draw::dashed (g, outline, white.withAlpha (0.35f), 2, 2);
        if (mix < 1)
        {
            const float top = s.y (ReverbDecayScale::decibels (1 - mix));
            g.setColour (white.withAlpha (0.9f));
            g.fillRect (juce::Rectangle<float> (dryX - 2, top, 4, bottom - top));
        }

        // PD between the two, RT where the tail has fallen 60 dB.
        const float bracket = ReverbDecayScale::topMargin - 4, end = s.x (reverbTime);
        Draw::dashed (g, straight ({ start, bracket - 3 }, { start, bottom }), ReverbColours::preDelay.withAlpha (0.5f), 2, 3);
        Draw::line (g, { dryX, bracket }, { start, bracket }, ReverbColours::preDelay, 1.5f);
        Draw::text (g, "PD " + shown (RP::preDelay), 8, ReverbColours::preDelay, { 4, 1 }, J::topLeft);
        Draw::line (g, { start, bracket }, { end, bracket }, ReverbColours::tail, 1.5f);
        Draw::dashed (g, straight ({ end, bracket - 3 }, { end, bottom }), ReverbColours::tail.withAlpha (0.5f), 2, 3);
        Draw::text (g, "RT " + shown (RP::rt), 8, ReverbColours::tail, { std::max (start + 4, 60.0f), 1 }, J::topLeft);
    }

private:
    ReverbDecayScale scale() const { return { (float) getWidth(), (float) getHeight(), value (RP::rt), value (RP::preDelay) }; }
    int parameterAt (float x) const override { return x < scale().lastStart() ? RP::preDelay : RP::rt; }
    double travelPerPixel (int address) const override
    {
        // PD: the reverb follows the pointer (same square law).
        const auto s = scale();
        return 1 / (double) std::max (address == RP::preDelay ? s.lastStart() - ReverbDecayScale::dryX : s.width, 1.0f);
    }
};

/** The filters' response, 20 Hz to 20 kHz, 0 to -30 dB, with the cutoffs in use. */
class ReverbFilterGraph : public ReverbPicture
{
public:
    using ReverbPicture::ReverbPicture;

    void paint (juce::Graphics& g) override
    {
        const float w = (float) getWidth(), h = (float) getHeight();
        const double highPass = value (RP::hpf), lowPass = value (RP::lpf);
        const bool cutsLow = ! RP::isHighPassThru ((float) highPass), cutsHigh = ! RP::isLowPassThru ((float) lowPass);
        Draw::clipToWell (g, getLocalBounds().toFloat());
        for (const auto& [frequency, name] : { std::pair { 100.0, "100" }, { 1000.0, "1k" }, { 10000.0, "10k" } })
        {
            const float x = xOf (frequency);
            Draw::line (g, { x, 0 }, { x, h }, white.withAlpha (0.1f));
            Draw::text (g, name, 7, ReverbColours::label, { x + 2, h - 1 }, J::bottomLeft);
        }
        // The kernel's 3rd-order Butterworth HPF and LPF; Thru adds nothing.
        auto point = [&] (float x) -> juce::Point<float>
        {
            const double frequency = 20 * std::pow (1000.0, (double) (x / w));
            double decibels = 0;
            if (cutsLow)
                decibels -= 10 * std::log10 (1 + std::pow (highPass / frequency, 6));
            if (cutsHigh)
                decibels -= 10 * std::log10 (1 + std::pow (frequency / lowPass, 6));
            return { x, topMargin + (float) juce::jlimit (0.0, 1.0, decibels / -30) * (h - topMargin) };
        };
        std::vector<juce::Point<float>> points;
        for (float x = 0; x <= w; x += 1)
            points.push_back (point (x));
        const auto curve = Draw::lineThrough (points);
        points.push_back ({ w, h });
        points.push_back ({ 0, h });
        g.setColour (ReverbColours::filter.withAlpha (0.18f));
        g.fillPath (Draw::lineThrough (points, true));
        g.setColour (ReverbColours::filter);
        g.strokePath (curve, juce::PathStrokeType (1.6f));
        g.setColour (white.withAlpha (0.9f));
        for (const auto& [isUsed, cutoff] : { std::pair { cutsLow, highPass }, { cutsHigh, lowPass } })
            if (isUsed && cutoff <= 20000)
                g.fillEllipse (juce::Rectangle<float> (5, 5).withCentre (point (xOf (cutoff))));

        // Each cutoff in use beside its dot; LPF one line lower when the two would run into each other.
        constexpr float top = topMargin + 9;
        float highEnd = 0;
        if (cutsLow)
        {
            const float width = Draw::textWidth (shown (RP::hpf), 8);
            const float x = std::min (std::max (xOf (highPass) + 5, 3.0f), w - width - 3);
            Draw::text (g, shown (RP::hpf), 8, white.withAlpha (0.9f), { x, top }, J::topLeft);
            highEnd = x + width;
        }
        if (cutsHigh)
        {
            const float width = Draw::textWidth (shown (RP::lpf), 8);
            const float x = std::min (std::max (xOf (lowPass) - 5, width + 3), w - 3);
            Draw::text (g, shown (RP::lpf), 8, white.withAlpha (0.9f), { x, x - width < highEnd + 5 ? top + 11 : top }, J::topRight);
        }
        Draw::text (g, "FILTER", 7.5f, ReverbColours::filter, { 4, 1 }, J::topLeft);
    }

private:
    static constexpr float topMargin = 13;
    float xOf (double frequency) const { return (float) getWidth() * (float) (std::log (frequency / 20) / std::log (1000.0)); }
    /** The filter whose cutoff is nearer to x; Thru lies at the edge. */
    int parameterAt (float x) const override
    {
        const float high = xOf (std::max (value (RP::hpf), 20.0)), low = std::min (xOf (value (RP::lpf)), (float) getWidth());
        return x < (high + low) / 2 ? RP::hpf : RP::lpf;
    }
    /** Makes the cutoff follow the pointer on the faders' tapers. */
    double travelPerPixel (int address) const override
    {
        const auto& p = editor.parameter (address);
        return (ReverbTaper::fraction (p, 1000) - ReverbTaper::fraction (p, 500)) / (double) (xOf (1000) - xOf (500));
    }
};

/** The reverb as a fan in front of the listener: a thin line in the middle at
    0 % (mono), from speaker to speaker at 100 %. */
class ReverbWidthPicture : public ReverbPicture
{
public:
    using ReverbPicture::ReverbPicture;

    void paint (juce::Graphics& g) override
    {
        const float w = (float) getWidth(), h = (float) getHeight();
        Draw::clipToWell (g, getLocalBounds().toFloat());
        const juce::Point<float> listener (w / 2, h - 7);
        const float radius = std::min (h - 22, w / 2 - 12);
        const float half = juce::degreesToRadians ((float) (4 + 56 * juce::jlimit (0.0, 1.0, value (RP::width) / 100)));
        auto arc = [&] (juce::Path& path, float r, bool starts)
        {
            path.addCentredArc (listener.x, listener.y, r, r, 0, -half, half, starts);
        };
        juce::Path fan;
        fan.startNewSubPath (listener);
        arc (fan, radius, false);
        fan.closeSubPath();
        g.setColour (ReverbColours::width.withAlpha (0.14f));
        g.fillPath (fan);
        for (int i = 0; i < 4; ++i)
        {
            juce::Path wave;
            arc (wave, radius * (0.55f + 0.15f * (float) i), true);
            g.setColour (ReverbColours::width.withAlpha (0.9f - 0.18f * (float) i));
            g.strokePath (wave, juce::PathStrokeType (2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        for (const auto& [name, degrees] : { std::pair { "L", -60.0f }, { "R", 60.0f } })
            Draw::text (g, name, 9, white.withAlpha (0.7f), listener.getPointOnCircumference (radius + 10, juce::degreesToRadians (degrees)),
                        J::centred);
        g.setColour (white.withAlpha (0.85f));
        g.fillEllipse (juce::Rectangle<float> (7, 7).withCentre (listener));
        Draw::text (g, "WIDTH", 7.5f, ReverbColours::width, { 4, 1 }, J::topLeft);
    }

private:
    int parameterAt (float) const override { return RP::width; }
    double travelPerPixel (int) const override { return 1.0 / std::max (getWidth(), 1); }
};
} // namespace

ReverbPictures::ReverbPictures (Editor& e)
    : decay (std::make_unique<ReverbDecayGraph> (e)), filter (std::make_unique<ReverbFilterGraph> (e)),
      width (std::make_unique<ReverbWidthPicture> (e))
{
    decay->setTooltip ("The dry sound, the pre-delay and the reverb's fall by 60 dB; drag sideways for PD (left) or RT (right)");
    filter->setTooltip ("What HPF and LPF leave of the reverb; drag sideways for HPF (left) or LPF (right)");
    width->setTooltip ("How far the reverb spreads between the speakers; drag sideways for WIDTH");
    for (auto* p : { decay.get(), filter.get(), width.get() })
        addAndMakeVisible (*p);
}

ReverbPictures::~ReverbPictures() = default;

void ReverbPictures::paint (juce::Graphics& g) { drawStrip (g, getLocalBounds().toFloat()); }

void ReverbPictures::resized()
{
    auto area = getLocalBounds().reduced (3);
    decay->setBounds (area.removeFromTop (104));
    area.removeFromTop (3);
    width->setBounds (area.removeFromRight (110));
    area.removeFromRight (3);
    filter->setBounds (area);
}

// MyDelay -------------------------------------------------------------------------------

namespace DelayPattern
{
double decibels (double level) { return level > 0 ? std::max (20 * std::log10 (level), floor) : floor; }

double span (double time)
{
    for (const double s : { 0.005, 0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 20.0 })
        if (s >= time * 4.3)
            return s;
    return 50;
}

std::vector<DelayEcho> echoes (fx::DelayMode mode, double time, double feedback, double width, double end)
{
    using Source = DelayEcho::Source;
    // WIDTH moves this much of each echo to the other side.
    const double near = (1 + width) / 2, far = (1 - width) / 2;
    std::vector<DelayEcho> list;
    if (mode == fx::DelayMode::doubler)
    {
        for (const auto& echo : { DelayEcho { time, Source::both, near, far },
                                  DelayEcho { time * fx::DelayKernel::doublerRightRatio, Source::both, far, near } })
            if (echo.time <= end)
                list.push_back (echo);
        return list;
    }
    double level = 1;
    for (int number = 1; (double) number * time <= end && decibels (level) > floor; ++number, level *= feedback)
    {
        const double now = (double) number * time;
        if (mode == fx::DelayMode::mono)
            list.push_back ({ now, Source::both, level, level });
        else if (mode == fx::DelayMode::stereo)
        {
            list.push_back ({ now, Source::left, level * near, level * far });
            list.push_back ({ now, Source::right, level * far, level * near });
        }
        else   // ping-pong
        {
            const bool isLeft = number % 2 == 1;
            list.push_back ({ now, Source::both, level * (isLeft ? near : far), level * (isLeft ? far : near) });
        }
    }
    return list;
}
} // namespace DelayPattern

DelayPicture::DelayPicture (Editor& e, const fx::DelayKernel& k) : editor (e), kernel (k)
{
    setTooltip ("The echoes of a short sound on the left and right outputs; white is the dry sound");
    startTimer (250);
}

void DelayPicture::timerCallback()
{
    if (isShowing() && kernel.effectiveTime() != shownTime)
        repaint();
}

void DelayPicture::paint (juce::Graphics& g)
{
    namespace P = fx::DelayParameter;
    using Source = DelayEcho::Source;
    static const juce::Colour leftColour = rgb (0.45, 0.75, 0.98), rightColour = rgb (1, 0.62, 0.3), bothColour = rgb (0.45, 0.88, 0.45);
    constexpr float start = 20, headerHeight = 13, footer = 11, laneGap = 5;

    drawStrip (g, getLocalBounds().toFloat());
    g.setOrigin (3, 3);
    const float w = (float) getWidth() - 6, h = (float) getHeight() - 6;
    Draw::clipToWell (g, { w, h });

    const auto mode = (fx::DelayMode) juce::jlimit (0, fx::delayModeCount - 1, (int) editor.value (P::mode));
    const double time = shownTime = kernel.effectiveTime();
    const double width = (double) editor.value (P::width) / 100, mix = (double) editor.value (P::mix) / 100;
    const double span = DelayPattern::span (time);
    auto x = [&] (double seconds) { return start + (float) (seconds / span) * (w - start - 4); };
    const float lane = (h - headerHeight - footer - laneGap) / 2;
    const float bases[] = { headerHeight + lane, headerHeight + 2 * lane + laneGap };

    for (int step = 1; step < 5; ++step)
    {
        const double seconds = span * step / 5;
        g.setColour (white.withAlpha (0.09f));
        g.fillRect (juce::Rectangle<float> (x (seconds), headerHeight, 1, bases[1] - headerHeight));
        Draw::text (g, span <= 1 ? fx::format ("%.3gms", seconds * 1000) : fx::format ("%.3gs", seconds), 7, white.withAlpha (0.45f),
                    { x (seconds), h - 1 }, J::centredBottom);
    }
    for (int side = 0; side < 2; ++side)
    {
        g.setColour (white.withAlpha (0.2f));
        g.fillRect (juce::Rectangle<float> (0, bases[side], w, 1));
        Draw::text (g, side == 0 ? "L" : "R", 9, white.withAlpha (0.7f), { 8, bases[side] - lane / 2 }, J::centred);
    }

    auto bar = [&] (float centre, float base, double level)
    {
        const float height = lane * (float) (1 - DelayPattern::decibels (level) / DelayPattern::floor);
        return juce::Rectangle<float> (centre - 2, base - height, 4, height);
    };
    // The dry sound: an outline when MIX leaves none of it.
    for (const float base : bases)
    {
        juce::Path outline;
        outline.addRectangle (bar (x (0), base, 1));
        Draw::dashed (g, outline, white.withAlpha (0.35f), 2, 2);
        g.setColour (white.withAlpha (0.9f));
        g.fillRect (bar (x (0), base, 1 - mix));
    }
    for (const auto& echo : DelayPattern::echoes (mode, time, (double) editor.value (P::feedback) / 100, width, span))
    {
        // Both inputs' echoes come at the same time: side by side when they share a lane.
        const float shift = width < 1 ? 2.5f : 0;
        const float offset = echo.source == Source::left ? -shift : (echo.source == Source::right ? shift : 0);
        g.setColour (echo.source == Source::left ? leftColour : (echo.source == Source::right ? rightColour : bothColour));
        g.fillRect (bar (x (echo.time) + offset, bases[0], echo.left * mix));
        g.fillRect (bar (x (echo.time) + offset, bases[1], echo.right * mix));
    }

    // The delay times, and which input each colour stands for.
    const auto& parameter = editor.parameter (P::time);
    const auto name = parameter.displayString ((float) time);
    Draw::text (g, mode == fx::DelayMode::doubler
                       ? "L " + name + "   R " + parameter.displayString ((float) (time * fx::DelayKernel::doublerRightRatio))
                       : "TIME " + name,
                8, white.withAlpha (0.75f), { 4, 1 }, J::topLeft);
    float right = w - 4;
    auto legend = [&] (const juce::String& label, juce::Colour colour)
    {
        Draw::text (g, label, 7.5f, colour, { right, 1 }, J::topRight);
        right -= Draw::textWidth (label, 7.5f) + 4;
        g.setColour (colour);
        g.fillRect (juce::Rectangle<float> (right - 4, 4, 5, 5));
        right -= 12;
    };
    if (mode == fx::DelayMode::stereo)
    {
        legend ("R IN", rightColour);
        legend ("L IN", leftColour);
    }
    else
    {
        legend ("L+R IN", bothColour);
    }
}
} // namespace mydaw::fxui
