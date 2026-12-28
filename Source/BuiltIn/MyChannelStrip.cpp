// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyChannelStrip.h"

#include <cmath>

namespace mydaw::fx
{
juce::String channelStripFilterTypeName (ChannelStripFilterType type)
{
    switch (type)
    {
        case ChannelStripFilterType::lowCut:    return "Low Cut";
        case ChannelStripFilterType::lowShelf:  return "Low Shelf";
        case ChannelStripFilterType::bell:      return "Bell";
        case ChannelStripFilterType::highShelf: return "High Shelf";
        case ChannelStripFilterType::highCut:   return "High Cut";
    }
    return {};
}

juce::String channelStripOrderName (ChannelStripOrder order)
{
    return order == ChannelStripOrder::eqFirst ? "EQ > COMP" : "COMP > EQ";
}

// Parameters --------------------------------------------------------------------------

namespace
{
enum class Unit { boolean, indexed, hertz, decibels, ratio, milliseconds, percent, generic };

Unit unitOf (int address)
{
    using namespace ChannelStripParameter;
    if (address < 90)
    {
        switch ((ChannelStripBandField) (address % 10))
        {
            case ChannelStripBandField::on:        return Unit::boolean;
            case ChannelStripBandField::type:
            case ChannelStripBandField::slope:     return Unit::indexed;
            case ChannelStripBandField::frequency: return Unit::hertz;
            case ChannelStripBandField::gain:      return Unit::decibels;
            case ChannelStripBandField::q:         return Unit::generic;
        }
    }
    switch (address)
    {
        case eqOn: case compOn: case compAutoMakeup: case compLink:
        case phaseLeft: case phaseRight: case swap: return Unit::boolean;
        case order: return Unit::indexed;
        case compThreshold: case compKnee: case compMakeup: case outputGain: return Unit::decibels;
        case compRatio: return Unit::ratio;
        case compAttack: case compRelease: return Unit::milliseconds;
        case compMix: case width: return Unit::percent;
        default: return Unit::generic;
    }
}

ParameterList makeChannelStripParameters()
{
    using namespace ChannelStripParameter;
    ParameterList list;
    auto add = [&list] (int address, juce::String id, const char* name, float lo, float hi, float def)
    {
        Parameter p;
        p.address = address;
        p.identifier = id;
        p.displayName = juce::String::fromUTF8 (name);
        p.minimum = lo;
        p.maximum = hi;
        p.defaultValue = def;
        list.push_back (p);
    };

    struct BandDefault { ChannelStripFilterType type; float frequency, q; };
    const BandDefault defaults[] = { { ChannelStripFilterType::lowShelf, 100, 0.71f },
                                     { ChannelStripFilterType::bell, 400, 1 },
                                     { ChannelStripFilterType::bell, 2500, 1 },
                                     { ChannelStripFilterType::highShelf, 8000, 0.71f } };
    for (int b = 0; b < bandCount; ++b)
    {
        const juce::String prefix = "band" + juce::String (b + 1) + "_";
        add (band (b, ChannelStripBandField::on), prefix + "on", "ON", 0, 1, 1);
        add (band (b, ChannelStripBandField::type), prefix + "type", "TYPE", 0, (float) (channelStripFilterTypeCount - 1),
             (float) defaults[b].type);
        add (band (b, ChannelStripBandField::frequency), prefix + "freq", "FREQ", 20, 20000, defaults[b].frequency);
        add (band (b, ChannelStripBandField::gain), prefix + "gain", "GAIN", -18, 18, 0);
        add (band (b, ChannelStripBandField::q), prefix + "q", "Q", 0.1f, 10, defaults[b].q);
        add (band (b, ChannelStripBandField::slope), prefix + "slope", "SLOPE", 0, 1, 0);
    }
    add (eqOn, "eq_on", "EQ", 0, 1, 1);
    add (compOn, "comp_on", "COMP", 0, 1, 0);
    add (compThreshold, "comp_threshold", "THR", -60, 0, -10);
    add (compRatio, "comp_ratio", "RATIO", 1, 20, 2);
    add (compKnee, "comp_knee", "KNEE", 0, 24, 6);
    add (compAttack, "comp_attack", "ATK", 0.1f, 200, 15);
    add (compRelease, "comp_release", "REL", 5, 2000, 120);
    add (compMakeup, "comp_makeup", "MAKE", 0, 24, 0);
    add (compAutoMakeup, "comp_auto_makeup", "AUTO GAIN", 0, 1, 0);
    add (compLink, "comp_link", "STEREO LINK", 0, 1, 1);
    add (compMix, "comp_mix", "MIX", 0, 100, 100);
    add (outputGain, "output_gain", "GAIN", -24, 24, 0);
    add (order, "order", "ORDER", 0, 1, (float) ChannelStripOrder::eqFirst);
    add (phaseLeft, "phase_l", "\xc3\xb8 L", 0, 1, 0);
    add (phaseRight, "phase_r", "\xc3\xb8 R", 0, 1, 0);
    add (swap, "swap_lr", "L\xe2\x87\x84R", 0, 1, 0);
    add (width, "width", "WIDTH", 0, 200, 100);

    for (auto& p : list)
    {
        const int address = p.address;
        const auto unit = unitOf (address);
        if (address < 90 && address % 10 == (int) ChannelStripBandField::type)
            for (int i = 0; i < channelStripFilterTypeCount; ++i)
                p.valueStrings.add (channelStripFilterTypeName ((ChannelStripFilterType) i));
        else if (address < 90 && address % 10 == (int) ChannelStripBandField::slope)
            p.valueStrings = { "12 dB/oct", "24 dB/oct" };
        else if (address == order)
            p.valueStrings = { channelStripOrderName (ChannelStripOrder::eqFirst), channelStripOrderName (ChannelStripOrder::compFirst) };

        const bool stepped = unit == Unit::boolean || unit == Unit::indexed;
        const float lo = p.minimum, hi = p.maximum, def = p.defaultValue;
        p.customClamp = [stepped, lo, hi, def] (float value)
        {
            if (! std::isfinite (value))
                return def;
            const float inRange = std::min (std::max (value, lo), hi);
            return stepped ? std::round (inRange) : inRange;
        };
        const auto strings = p.valueStrings;
        const auto clampFn = p.customClamp;
        p.display = [address, unit, strings, clampFn] (float value) -> juce::String
        {
            if (! strings.isEmpty())
            {
                const int index = (int) clampFn (value);
                return index >= 0 && index < strings.size() ? strings[index] : juce::String();
            }
            switch (unit)
            {
                case Unit::boolean:      return value >= 0.5f ? "On" : "Off";
                case Unit::hertz:
                    return value >= 1000.0f ? format (value >= 10000.0f ? "%.1fk" : "%.2fk", value / 1000.0f)
                                            : format ("%.0f", value);
                case Unit::decibels:
                    return format (address == compThreshold || address == compKnee ? "%.1f" : "%+.1f", value);
                case Unit::ratio:        return format (value >= 10.0f ? "%.0f:1" : "%.1f:1", value);
                case Unit::milliseconds: return format (value < 10.0f ? "%.1f" : "%.0f", value);
                case Unit::percent:
                    if (address == width && value < 0.5f) return "MONO";
                    return format ("%.0f%%", value);
                default:                 return format (value < 10.0f ? "%.2f" : "%.1f", value);
            }
        };
        p.parse = [address, unit, strings, clampFn] (const juce::String& string) -> std::optional<float>
        {
            const auto trimmed = string.trim();
            for (int i = 0; i < strings.size(); ++i)
                if (strings[i].toLowerCase() == trimmed.toLowerCase())
                    return (float) i;
            if (unit == Unit::boolean)
            {
                if (trimmed.toLowerCase() == "on") return 1.0f;
                if (trimmed.toLowerCase() == "off") return 0.0f;
            }
            if (address == width && trimmed.toLowerCase() == "mono")
                return 0.0f;
            const auto n = splitNumber (trimmed, true);
            if (! n.has_value())
                return std::nullopt;
            float value = n->number;
            if (unit == Unit::hertz && n->unit.startsWith ("k"))
                value *= 1000.0f;
            return clampFn (value);
        };
    }
    return list;
}
} // namespace

const ParameterList& ChannelStripParameter::list()
{
    static const ParameterList parameters = makeChannelStripParameters();
    return parameters;
}

bool ChannelStripParameter::isStepped (int address)
{
    const auto u = unitOf (address);
    return u == Unit::boolean || u == Unit::indexed;
}

// EQ ----------------------------------------------------------------------------------

double ChannelStripBiquad::decibels (double frequency, double sampleRate) const
{
    const double w = 2 * juce::MathConstants<double>::pi * frequency / sampleRate;
    const double cos1 = std::cos (w);
    const double cos2 = std::cos (2 * w);
    const double numerator = b0 * b0 + b1 * b1 + b2 * b2 + 2 * (b0 * b1 + b1 * b2) * cos1 + 2 * b0 * b2 * cos2;
    const double denominator = 1 + a1 * a1 + a2 * a2 + 2 * (a1 + a1 * a2) * cos1 + 2 * a2 * cos2;
    return 10 * std::log10 (std::max (numerator, 1e-30) / std::max (denominator, 1e-30));
}

namespace
{
ChannelStripBiquad section (ChannelStripFilterType type, double frequency, double gain, double q, double sampleRate)
{
    const double w0 = 2 * juce::MathConstants<double>::pi * frequency / sampleRate;
    const double cosW = std::cos (w0);
    const double alpha = std::sin (w0) / (2 * q);
    const double a = std::pow (10.0, gain / 40);
    double b0, b1, b2, a0, a1, a2;
    switch (type)
    {
        case ChannelStripFilterType::lowCut:
            b0 = (1 + cosW) / 2; b1 = -(1 + cosW); b2 = (1 + cosW) / 2;
            a0 = 1 + alpha; a1 = -2 * cosW; a2 = 1 - alpha;
            break;
        case ChannelStripFilterType::highCut:
            b0 = (1 - cosW) / 2; b1 = 1 - cosW; b2 = (1 - cosW) / 2;
            a0 = 1 + alpha; a1 = -2 * cosW; a2 = 1 - alpha;
            break;
        case ChannelStripFilterType::bell:
            b0 = 1 + alpha * a; b1 = -2 * cosW; b2 = 1 - alpha * a;
            a0 = 1 + alpha / a; a1 = -2 * cosW; a2 = 1 - alpha / a;
            break;
        case ChannelStripFilterType::lowShelf:
        {
            const double root = 2 * std::sqrt (a) * alpha;
            b0 = a * ((a + 1) - (a - 1) * cosW + root);
            b1 = 2 * a * ((a - 1) - (a + 1) * cosW);
            b2 = a * ((a + 1) - (a - 1) * cosW - root);
            a0 = (a + 1) + (a - 1) * cosW + root;
            a1 = -2 * ((a - 1) + (a + 1) * cosW);
            a2 = (a + 1) + (a - 1) * cosW - root;
            break;
        }
        case ChannelStripFilterType::highShelf:
        default:
        {
            const double root = 2 * std::sqrt (a) * alpha;
            b0 = a * ((a + 1) + (a - 1) * cosW + root);
            b1 = -2 * a * ((a - 1) + (a + 1) * cosW);
            b2 = a * ((a + 1) + (a - 1) * cosW - root);
            a0 = (a + 1) - (a - 1) * cosW + root;
            a1 = 2 * ((a - 1) - (a + 1) * cosW);
            a2 = (a + 1) - (a - 1) * cosW - root;
            break;
        }
    }
    return { b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0 };
}

constexpr double butterworthQ0 = 0.5411961, butterworthQ1 = 1.306563;
} // namespace

ChannelStripFilterDesign::ChannelStripFilterDesign (ChannelStripFilterType type, bool steep, double frequency,
                                                    double gain, double q, double sampleRate)
{
    const double f = std::min (std::max (frequency, 10.0), 0.45 * sampleRate);
    const double qq = std::max (q, 0.05);
    if (isCut (type) && steep)
    {
        const double scale = qq / 0.7071068;
        first = section (type, f, gain, butterworthQ0, sampleRate);
        second = section (type, f, gain, butterworthQ1 * scale, sampleRate);
    }
    else
    {
        first = section (type, f, gain, qq, sampleRate);
        second.reset();
    }
}

double ChannelStripFilterDesign::decibels (double frequency, double sampleRate) const
{
    return first.decibels (frequency, sampleRate) + (second.has_value() ? second->decibels (frequency, sampleRate) : 0.0);
}

namespace
{
struct SectionState
{
    double z1 = 0.0, z2 = 0.0;
    double tick (double x, const ChannelStripBiquad& c) noexcept
    {
        const double y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

/** One filter instance of a band; a band keeps two to crossfade between. */
struct FilterSlot
{
    ChannelStripBandShape shape;
    ChannelStripFilterDesign design { ChannelStripFilterType::bell, false, 1000, 0, 1, 48000 };
    bool hasDesign = false;
    double designedFrequency = 0, designedGain = 0, designedQ = 0;
    SectionState left0, left1, right0, right1;
    bool isRunning = false;

    void clear()
    {
        left0 = left1 = right0 = right1 = SectionState();
        isRunning = false;
    }

    void update (double frequency, double gain, double q, double sampleRate)
    {
        if (hasDesign && designedFrequency == frequency && designedGain == gain && designedQ == q)
            return;
        design = ChannelStripFilterDesign (shape.type, shape.steep, frequency, gain, q, sampleRate);
        hasDesign = true;
        designedFrequency = frequency;
        designedGain = gain;
        designedQ = q;
    }

    void process (float* l, float* r, int count, double gain) noexcept
    {
        if (! shape.isAudible (gain))
        {
            if (isRunning)
                clear();
            return;
        }
        isRunning = true;
        const auto first = design.first;
        if (design.second.has_value())
        {
            const auto second = *design.second;
            for (int i = 0; i < count; ++i)
                l[i] = (float) left1.tick (left0.tick ((double) l[i], first), second);
            if (r != nullptr)
                for (int i = 0; i < count; ++i)
                    r[i] = (float) right1.tick (right0.tick ((double) r[i], first), second);
        }
        else
        {
            for (int i = 0; i < count; ++i)
                l[i] = (float) left0.tick ((double) l[i], first);
            if (r != nullptr)
                for (int i = 0; i < count; ++i)
                    r[i] = (float) right0.tick ((double) r[i], first);
        }
    }
};

inline double approach (double value, double target, double factor, double snap) noexcept
{
    const double moved = value + (target - value) * factor;
    return std::abs (target - moved) < snap ? target : moved;
}
} // namespace

/** One EQ band on the render thread: glides, and crossfades shape changes. */
struct ChannelStripKernel::Band
{
    static constexpr int maximumChunk = 64;
    FilterSlot slots[2];
    FilterSlot* current = &slots[0];
    FilterSlot* next = &slots[1];
    int fadePosition = 0, fadeLength = 480;
    bool isFading = false;
    double sampleRate = 48000.0, glide = 1.0;
    double octaves = std::log2 (1000.0), gain = 0.0, logQ = 0.0;
    float fadeLeft[maximumChunk] {}, fadeRight[maximumChunk] {};

    void prepare (double rate, int chunk, double glideSeconds, double fadeSeconds)
    {
        sampleRate = rate;
        glide = 1 - std::exp (-(double) chunk / (glideSeconds * rate));
        fadeLength = std::max (1, (int) (fadeSeconds * rate));
    }

    void reset (const ChannelStripBandShape& shape, double frequency, double newGain, double q)
    {
        octaves = std::log2 (frequency);
        gain = newGain;
        logQ = std::log (q);
        isFading = false;
        current->shape = shape;
        current->hasDesign = false;
        current->clear();
        next->clear();
        current->update (frequency, newGain, q, sampleRate);
    }

    void clearState()
    {
        current->clear();
        next->clear();
        if (isFading)
        {
            std::swap (current, next);
            isFading = false;
        }
    }

    bool isActive() const
    {
        return isFading ? (current->shape.isAudible (gain) || next->shape.isAudible (gain)) : current->shape.isAudible (gain);
    }

    void process (float* left, float* right, int count, const ChannelStripBandShape& shape, double frequency,
                  double targetGain, double q) noexcept
    {
        octaves = approach (octaves, std::log2 (frequency), glide, 1e-4);
        gain = approach (gain, targetGain, glide, 1e-3);
        logQ = approach (logQ, std::log (q), glide, 1e-4);

        if (! isFading && shape != current->shape)
        {
            next->shape = shape;
            next->hasDesign = false;
            next->clear();
            fadePosition = 0;
            isFading = true;
        }

        const double frequencyNow = std::exp2 (octaves);
        const double qNow = std::exp (logQ);
        const double gainNow = gain;
        if (current->shape.isAudible (gainNow))
            current->update (frequencyNow, gainNow, qNow, sampleRate);
        if (! isFading)
        {
            current->process (left, right, count, gainNow);
            return;
        }

        if (next->shape.isAudible (gainNow))
            next->update (frequencyNow, gainNow, qNow, sampleRate);
        std::memcpy (fadeLeft, left, (size_t) count * sizeof (float));
        if (right != nullptr)
            std::memcpy (fadeRight, right, (size_t) count * sizeof (float));
        current->process (fadeLeft, right == nullptr ? nullptr : fadeRight, count, gainNow);
        next->process (left, right, count, gainNow);
        const float step = 1 / (float) fadeLength;
        float weight = (float) fadePosition * step;
        for (int i = 0; i < count; ++i)
        {
            const float w = std::min (weight, 1.0f);
            left[i] = fadeLeft[i] + w * (left[i] - fadeLeft[i]);
            if (right != nullptr)
                right[i] = fadeRight[i] + w * (right[i] - fadeRight[i]);
            weight += step;
        }
        fadePosition += count;
        if (fadePosition >= fadeLength)
        {
            current->clear();
            std::swap (current, next);
            isFading = false;
        }
    }
};

// Compressor ----------------------------------------------------------------------------

struct ChannelStripKernel::Compressor
{
    double sampleRate = 48000.0;
    float smoothing = 0, fadeStep = 0;
    float attackSeconds = 0, attackCoefficient = 0, releaseSeconds = 0, releaseCoefficient = 0;
    float envelopeLeft = 0, envelopeRight = 0, amount = 0, mix = 1, makeup = 0;
    float deepestReduction = 0, detectorPeak = 0;

    void prepare (double rate, double smoothingSeconds, double fadeSeconds)
    {
        sampleRate = rate;
        smoothing = (float) (1 - std::exp (-1 / (smoothingSeconds * rate)));
        fadeStep = (float) (1 / (fadeSeconds * rate));
        attackSeconds = attackCoefficient = releaseSeconds = releaseCoefficient = 0;
    }

    void reset (const CompressorSettings& s)
    {
        clearState();
        amount = s.isOn ? 1.0f : 0.0f;
        mix = s.mix;
        makeup = s.makeup;
    }

    void clearState() { envelopeLeft = envelopeRight = 0; }

    void process (float* left, float* right, int count, const CompressorSettings& s) noexcept
    {
        if (! s.isOn && amount == 0)
        {
            float peak = 0;
            for (int i = 0; i < count; ++i) peak = std::max (peak, std::abs (left[i]));
            if (right != nullptr)
                for (int i = 0; i < count; ++i) peak = std::max (peak, std::abs (right[i]));
            detectorPeak = peak;
            deepestReduction = 0;
            return;
        }
        if (attackSeconds != s.attackSeconds)
        {
            attackSeconds = s.attackSeconds;
            attackCoefficient = (float) std::exp (-1 / ((double) s.attackSeconds * sampleRate));
        }
        if (releaseSeconds != s.releaseSeconds)
        {
            releaseSeconds = s.releaseSeconds;
            releaseCoefficient = (float) std::exp (-1 / ((double) s.releaseSeconds * sampleRate));
        }
        const float threshold = s.threshold, ratio = s.ratio, knee = s.knee;
        const float attackC = attackCoefficient, releaseC = releaseCoefficient;
        const bool linked = s.isLinked || right == nullptr;
        const float fadeTarget = s.isOn ? 1.0f : 0.0f;
        float peak = 0, deepest = 0;

        auto follow = [&] (float envelope, float level)
        {
            const float x = 20 * std::log10 (std::max (level, 1e-6f));
            const float reduction = ChannelStripCompressorCurve::output (x, threshold, ratio, knee) - x;
            const float coefficient = reduction < envelope ? attackC : releaseC;
            return reduction + coefficient * (envelope - reduction);
        };

        for (int i = 0; i < count; ++i)
        {
            amount = fadeTarget > amount ? std::min (fadeTarget, amount + fadeStep) : std::max (fadeTarget, amount - fadeStep);
            mix += (s.mix - mix) * smoothing;
            makeup += (s.makeup - makeup) * smoothing;
            const float dryLeft = left[i];
            const float dryRight = right != nullptr ? right[i] : dryLeft;
            const float levelLeft = std::abs (dryLeft);
            const float levelRight = std::abs (dryRight);
            peak = std::max (peak, std::max (levelLeft, levelRight));
            if (linked)
            {
                envelopeLeft = follow (envelopeLeft, std::max (levelLeft, levelRight));
                envelopeRight = envelopeLeft;
            }
            else
            {
                envelopeLeft = follow (envelopeLeft, levelLeft);
                envelopeRight = follow (envelopeRight, levelRight);
            }
            deepest = std::min (deepest, std::min (envelopeLeft, envelopeRight) * amount);
            const float wet = amount * mix;
            const float gainLeft = std::pow (10.0f, (envelopeLeft + makeup) / 20);
            left[i] = dryLeft + wet * (dryLeft * gainLeft - dryLeft);
            if (right != nullptr)
            {
                const float gainRight = linked ? gainLeft : std::pow (10.0f, (envelopeRight + makeup) / 20);
                right[i] = dryRight + wet * (dryRight * gainRight - dryRight);
            }
        }
        if (amount == 0)
            envelopeLeft = envelopeRight = 0;
        detectorPeak = peak;
        deepestReduction = deepest;
    }
};

// Analysis ring -------------------------------------------------------------------------

void ChannelStripAnalysisRing::write (const float* left, const float* right, int count) noexcept
{
    int position = writePosition.load (std::memory_order_relaxed);
    for (int i = 0; i < count; ++i)
    {
        samples[(size_t) position] = right != nullptr ? 0.5f * (left[i] + right[i]) : left[i];
        position = (position + 1) & (capacity - 1);
    }
    writePosition.store (position, std::memory_order_release);
}

void ChannelStripAnalysisRing::copyLatest (float* destination, int count) const noexcept
{
    const int end = writePosition.load (std::memory_order_acquire);
    for (int i = 0; i < count; ++i)
        destination[i] = samples[(size_t) ((end - count + i) & (capacity - 1))];
}

// Stereo --------------------------------------------------------------------------------

/** Mono has only the left channel's polarity. */
ChannelStripStereo::Matrix ChannelStripStereo::matrixFor (const ChannelStripStereoSettings& settings, bool isStereo) noexcept
{
    const double left = settings.invertsLeft ? -1 : 1;
    if (! isStereo)
        return { left, 0, 0, 1 };
    const double right = settings.invertsRight ? -1 : 1;
    const double same = (1 + (double) settings.width) / 2, other = (1 - (double) settings.width) / 2;
    if (settings.swaps)
        return { other * left, same * right, same * left, other * right };
    return { same * left, other * right, other * left, same * right };
}

void ChannelStripStereo::process (float* left, float* right, int count, const ChannelStripStereoSettings& settings,
                                  double smoothing) noexcept
{
    const auto target = matrixFor (settings, right != nullptr);
    if (jumps)
    {
        matrix = target;
        jumps = false;
    }
    if (matrix == Matrix() && target == Matrix())
        return;
    auto m = matrix;
    const bool glides = ! (m == target);
    for (int i = 0; i < count; ++i)
    {
        if (glides)
        {
            m.ll += (target.ll - m.ll) * smoothing;
            m.lr += (target.lr - m.lr) * smoothing;
            m.rl += (target.rl - m.rl) * smoothing;
            m.rr += (target.rr - m.rr) * smoothing;
        }
        const double l = left[i];
        if (right != nullptr)
        {
            const double r = right[i];
            left[i] = (float) (m.ll * l + m.lr * r);
            right[i] = (float) (m.rl * l + m.rr * r);
        }
        else
        {
            left[i] = (float) (m.ll * l);
        }
    }
    // Settle exactly, so the identity stops costing anything.
    if (glides && std::max ({ std::abs (m.ll - target.ll), std::abs (m.lr - target.lr), std::abs (m.rl - target.rl),
                              std::abs (m.rr - target.rr) }) < 1e-6)
        m = target;
    matrix = m;
}

// Kernel ------------------------------------------------------------------------------

namespace
{
constexpr int chunkSize = 16;
constexpr double glideSeconds = 0.02;
constexpr double fadeSeconds = 0.01;

inline float linear (float decibels) { return std::pow (10.0f, decibels / 20); }
} // namespace

ChannelStripKernel::ChannelStripKernel() : Kernel (ChannelStripParameter::list())
{
    for (int i = 0; i < ChannelStripParameter::bandCount; ++i)
        bands.push_back (std::make_unique<Band>());
    compressor = std::make_unique<Compressor>();
}

ChannelStripKernel::~ChannelStripKernel() = default;

ChannelStripOrder ChannelStripKernel::targetOrder() const
{
    return (int) target (ChannelStripParameter::order) == 1 ? ChannelStripOrder::compFirst : ChannelStripOrder::eqFirst;
}

ChannelStripReadings ChannelStripKernel::takeReadings() noexcept
{
    ChannelStripReadings r;
    r.reduction = readReduction.exchange (0.0f);
    r.detector = readDetector.exchange (0.0f);
    r.activeBands = readActive.load();
    return r;
}

void ChannelStripKernel::prepare (double rate, int)
{
    sampleRate = rate;
    for (auto& band : bands)
        band->prepare (rate, chunkSize, glideSeconds, fadeSeconds);
    compressor->prepare (rate, glideSeconds, fadeSeconds);
    smoothing = 1 - std::exp (-1 / (glideSeconds * rate));
    gateStep = (float) (1 / (fadeSeconds * rate));
    isPrepared = true;
    reset();
}

void ChannelStripKernel::reset()
{
    for (int i = 0; i < (int) bands.size(); ++i)
    {
        const auto s = bandTargets (i);
        bands[(size_t) i]->reset (s.shape, s.frequency, s.gain, s.q);
    }
    compressor->reset (compressorSettings());
    stereo.reset();
    order = targetOrder();
    gate = 1.0f;
    outputGain = (double) linear (target (ChannelStripParameter::outputGain));
    takeResetRequest();
}

ChannelStripKernel::BandSettings ChannelStripKernel::bandTargets (int index) const
{
    using namespace ChannelStripParameter;
    BandSettings s;
    const int typeRaw = (int) target (band (index, ChannelStripBandField::type));
    s.shape.isOn = target (eqOn) >= 0.5f && target (band (index, ChannelStripBandField::on)) >= 0.5f;
    s.shape.type = typeRaw >= 0 && typeRaw < channelStripFilterTypeCount ? (ChannelStripFilterType) typeRaw
                                                                          : ChannelStripFilterType::bell;
    s.shape.steep = target (band (index, ChannelStripBandField::slope)) >= 0.5f;
    s.frequency = (double) target (band (index, ChannelStripBandField::frequency));
    s.gain = (double) target (band (index, ChannelStripBandField::gain));
    s.q = (double) target (band (index, ChannelStripBandField::q));
    return s;
}

ChannelStripKernel::CompressorSettings ChannelStripKernel::compressorSettings() const
{
    using namespace ChannelStripParameter;
    CompressorSettings s;
    s.threshold = target (compThreshold);
    s.ratio = target (compRatio);
    const float autoGain = target (compAutoMakeup) >= 0.5f ? ChannelStripCompressorCurve::autoMakeup (s.threshold, s.ratio) : 0.0f;
    s.isOn = target (compOn) >= 0.5f;
    s.knee = target (compKnee);
    s.attackSeconds = target (compAttack) / 1000;
    s.releaseSeconds = target (compRelease) / 1000;
    s.makeup = target (compMakeup) + autoGain;
    s.isLinked = target (compLink) >= 0.5f;
    s.mix = target (compMix) / 100;
    return s;
}

ChannelStripStereoSettings ChannelStripKernel::stereoSettings() const
{
    using namespace ChannelStripParameter;
    ChannelStripStereoSettings s;
    s.invertsLeft = target (phaseLeft) >= 0.5f;
    s.invertsRight = target (phaseRight) >= 0.5f;
    s.swaps = target (swap) >= 0.5f;
    s.width = target (width) / 100;
    return s;
}

void ChannelStripKernel::applyOutput (float* left, float* right, int count, double gainTarget,
                                      ChannelStripOrder wantedOrder) noexcept
{
    const float gateTarget = wantedOrder == order ? 1.0f : 0.0f;
    if (outputGain == 1.0 && gainTarget == 1.0 && gate == 1.0f && gateTarget == 1.0f)
        return;
    for (int i = 0; i < count; ++i)
    {
        outputGain += (gainTarget - outputGain) * smoothing;
        gate = gateTarget > gate ? std::min (1.0f, gate + gateStep) : std::max (0.0f, gate - gateStep);
        const float level = (float) outputGain * gate;
        left[i] *= level;
        if (right != nullptr)
            right[i] *= level;
    }
    if (std::abs (gainTarget - outputGain) < 1e-6)
        outputGain = gainTarget;
}

void ChannelStripKernel::process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                                  int frameCount) noexcept
{
    if (! isPrepared || frameCount <= 0)
        return;
    if (takeResetRequest())
        reset();
    meterPeaks.recordInput (inputLeft, inputRight, frameCount);
    copySamples (inputLeft, outputLeft, frameCount);
    if (outputRight != nullptr)
        copySamples (inputRight, outputRight, frameCount);

    const auto wantedOrder = targetOrder();
    for (int i = 0; i < (int) bandSettings.size(); ++i)
        bandSettings[(size_t) i] = bandTargets (i);
    const auto settings = compressorSettings();
    const auto stereoTargets = stereoSettings();
    const double gainTarget = (double) linear (target (ChannelStripParameter::outputGain));
    const bool analysing = isAnalysing.load (std::memory_order_relaxed);
    float deepest = readReduction.load (std::memory_order_relaxed);
    float detector = readDetector.load (std::memory_order_relaxed);

    for (int offset = 0; offset < frameCount;)
    {
        const int count = std::min (chunkSize, frameCount - offset);
        float* left = outputLeft + offset;
        float* right = outputRight != nullptr ? outputRight + offset : nullptr;

        if (order == ChannelStripOrder::compFirst)
            compressor->process (left, right, count, settings);
        for (size_t index = 0; index < bands.size(); ++index)
        {
            const auto& s = bandSettings[index];
            bands[index]->process (left, right, count, s.shape, s.frequency, s.gain, s.q);
        }
        if (analysing)
            analysis.write (left, right, count);
        if (order == ChannelStripOrder::eqFirst)
            compressor->process (left, right, count, settings);
        deepest = std::min (deepest, compressor->deepestReduction);
        detector = std::max (detector, compressor->detectorPeak);

        stereo.process (left, right, count, stereoTargets, smoothing);
        applyOutput (left, right, count, gainTarget, wantedOrder);
        offset += count;

        if (gate == 0.0f && wantedOrder != order)
        {
            order = wantedOrder;
            compressor->clearState();
            for (auto& band : bands)
                band->clearState();
        }
    }

    int active = 0;
    for (size_t index = 0; index < bands.size(); ++index)
        if (bands[index]->isActive())
            active |= 1 << index;
    readReduction.store (deepest, std::memory_order_relaxed);
    readDetector.store (detector, std::memory_order_relaxed);
    readActive.store (active, std::memory_order_relaxed);
    meterPeaks.recordOutput (outputLeft, outputRight != nullptr ? outputRight : outputLeft, frameCount);
}
} // namespace mydaw::fx
