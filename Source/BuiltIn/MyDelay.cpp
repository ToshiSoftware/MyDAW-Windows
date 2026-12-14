// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyDelay.h"

#include <cmath>

namespace mydaw::fx
{
juce::String delayModeName (DelayMode mode)
{
    switch (mode)
    {
        case DelayMode::mono:     return "Mono Delay";
        case DelayMode::stereo:   return "Stereo Delay";
        case DelayMode::doubler:  return "Doubler";
        case DelayMode::pingPong: return "Ping-Pong";
    }
    return {};
}

// Parameters --------------------------------------------------------------------------

namespace
{
ParameterList makeDelayParameters()
{
    using namespace DelayParameter;
    struct Spec { int address; const char* id; const char* name; float lo, hi, def; bool indexed; };
    const Spec specs[] = {
        { mode, "mode", "MODE", 0.0f, (float) (delayModeCount - 1), (float) DelayMode::stereo, true },
        { time, "time", "TIME", 0.001f, 10.0f, 0.25f, false },
        { feedback, "feedback", "FEEDBACK", 0.0f, 100.0f, 30.0f, false },
        { width, "width", "WIDTH", 0.0f, 100.0f, 100.0f, false },
        { mix, "mix", "MIX", 0.0f, 100.0f, 100.0f, false },
        { sync, "sync", "SYNC", 0.0f, 1.0f, 0.0f, true },
        { syncNote, "sync_note", "NOTE", 0.0f, (float) (noteLengthCount - 1), (float) NoteLength::quarter, true },
        { syncType, "sync_type", "TYPE", 0.0f, (float) (noteTypeCount - 1), (float) NoteType::normal, true },
    };
    ParameterList list;
    for (const auto& s : specs)
    {
        Parameter p;
        p.address = s.address;
        p.identifier = s.id;
        p.displayName = s.name;
        p.minimum = s.lo;
        p.maximum = s.hi;
        p.defaultValue = s.def;
        if (s.address == mode)
            for (int i = 0; i < delayModeCount; ++i)
                p.valueStrings.add (delayModeName ((DelayMode) i));
        else if (s.address == sync)
            p.valueStrings = { "Off", "On" };
        else if (s.address == syncNote)
            for (int i = 0; i < noteLengthCount; ++i)
                p.valueStrings.add (noteLengthName ((NoteLength) i));
        else if (s.address == syncType)
            for (int i = 0; i < noteTypeCount; ++i)
                p.valueStrings.add (noteTypeName ((NoteType) i));

        const bool indexed = s.indexed;
        const float lo = s.lo, hi = s.hi, def = s.def;
        p.customClamp = [indexed, lo, hi, def] (float value)
        {
            if (! std::isfinite (value))
                return def;
            const float inRange = std::min (std::max (value, lo), hi);
            return indexed ? std::round (inRange) : inRange;
        };
        const auto strings = p.valueStrings;
        const auto clampFn = p.customClamp;
        const int address = s.address;
        p.display = [address, strings, clampFn] (float value) -> juce::String
        {
            switch (address)
            {
                case mode: case sync: case syncNote: case syncType:
                    return strings[(int) clampFn (value)];
                case time:
                    if (value < 0.1f) return format ("%.1f ms", value * 1000.0f);
                    if (value < 1.0f) return format ("%.0f ms", value * 1000.0f);
                    return format ("%.2f s", value);
                default:
                    return format ("%.0f%%", value);
            }
        };
        p.parse = [address, indexed, strings, clampFn] (const juce::String& string) -> std::optional<float>
        {
            const auto trimmed = string.trim();
            if (indexed)
            {
                for (int i = 0; i < strings.size(); ++i)
                    if (strings[i].toLowerCase() == trimmed.toLowerCase())
                        return (float) i;
                const auto n = splitNumber (trimmed);
                if (! n.has_value() || n->unit.isNotEmpty())
                    return std::nullopt;
                return clampFn (n->number);
            }
            const auto n = splitNumber (trimmed);
            if (! n.has_value())
                return std::nullopt;
            float value = n->number;
            if (address == time && ! n->unit.startsWith ("s"))
                value /= 1000.0f;
            return clampFn (value);
        };
        list.push_back (p);
    }
    return list;
}
} // namespace

const ParameterList& DelayParameter::list()
{
    static const ParameterList parameters = makeDelayParameters();
    return parameters;
}

// DelayLine -----------------------------------------------------------------------------

void DelayLine::prepare (int maximum, int fade)
{
    maximumDelay = std::max (maximum, 1);
    size = nextPowerOfTwo (maximumDelay + 2);
    mask = size - 1;
    buffer.assign ((size_t) size, 0.0f);
    fadeLength = std::max (fade, 1);
    reset (1);
}

void DelayLine::reset (int delay)
{
    std::fill (buffer.begin(), buffer.end(), 0.0f);
    writeIndex = 0;
    currentDelay = clampDelay (delay);
    previousDelay = currentDelay;
    fadeRemaining = 0;
}

// Kernel ------------------------------------------------------------------------------

namespace
{
constexpr double timeFadeSeconds = 0.04;
constexpr double modeFadeSeconds = 0.01;
constexpr double smoothingSeconds = 0.02;
constexpr int chunkSize = 32;
constexpr float ceiling = 1.25f;

/** Soft ceiling on what is written into a line. */
inline float limit (float value) noexcept
{
    const float magnitude = std::abs (value);
    if (! (magnitude > 1.0f))
        return value;
    const float knee = ceiling - 1.0f;
    const float limited = 1.0f + knee * std::tanh ((magnitude - 1.0f) / knee);
    return value < 0.0f ? -limited : limited;
}
} // namespace

DelayKernel::DelayKernel() : Kernel (DelayParameter::list()) {}

DelayMode DelayKernel::targetMode() const
{
    const int raw = (int) target (DelayParameter::mode);
    return raw >= 0 && raw < delayModeCount ? (DelayMode) raw : DelayMode::stereo;
}

double DelayKernel::effectiveTime() const
{
    using namespace DelayParameter;
    if (target (sync) < 0.5f)
        return (double) target (time);
    const int noteRaw = (int) target (syncNote);
    const int typeRaw = (int) target (syncType);
    const auto length = noteRaw >= 0 && noteRaw < noteLengthCount ? (NoteLength) noteRaw : NoteLength::quarter;
    const auto type = typeRaw >= 0 && typeRaw < noteTypeCount ? (NoteType) typeRaw : NoteType::normal;
    return std::min (std::max (hostTempo.seconds (length, type), 0.001), 10.0);
}

double DelayKernel::tailTime() const
{
    const auto m = targetMode();
    const double t = effectiveTime() * (m == DelayMode::doubler ? doublerRightRatio : 1.0);
    const double fb = delayModeUsesFeedback (m) ? (double) target (DelayParameter::feedback) / 100 : 0.0;
    if (fb <= 0.001)
        return t;
    if (fb >= 0.999)
        return t + 60;
    const double period = m == DelayMode::pingPong ? 2 * t : t;
    const double repeats = std::ceil (std::log (0.001) / std::log (fb));
    return std::min (t + period * repeats, t + 60);
}

void DelayKernel::prepare (double rate, int)
{
    sampleRate = rate;
    const int maximumDelay = (int) (rate * maximumDelaySeconds);
    const int fade = (int) (rate * timeFadeSeconds);
    left.prepare (maximumDelay, fade);
    right.prepare (maximumDelay, fade);
    smoothing = (float) (1 - std::exp (-1 / (smoothingSeconds * rate)));
    gateStep = (float) (1 / (modeFadeSeconds * rate));
    isPrepared = true;
    reset();
}

void DelayKernel::reset()
{
    using namespace DelayParameter;
    mode = targetMode();
    const auto [leftDelay, rightDelay] = delays (mode);
    left.reset (leftDelay);
    right.reset (rightDelay);
    gate = 1.0f;
    feedback = delayModeUsesFeedback (mode) ? target (DelayParameter::feedback) / 100 : 0.0f;
    width = delayModeUsesWidth (mode) ? target (DelayParameter::width) / 100 : 0.0f;
    mix = target (DelayParameter::mix) / 100;
    takeResetRequest();
}

std::pair<int, int> DelayKernel::delays (DelayMode m) const
{
    const double t = effectiveTime() * sampleRate;
    const int leftDelay = (int) std::round (t);
    const int rightDelay = m == DelayMode::doubler ? (int) std::round (t * doublerRightRatio) : leftDelay;
    return { leftDelay, rightDelay };
}

void DelayKernel::process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                           int frameCount) noexcept
{
    if (! isPrepared || frameCount <= 0)
        return;
    if (takeResetRequest())
        reset();
    meterPeaks.recordInput (inputLeft, inputRight, frameCount);

    for (int offset = 0; offset < frameCount;)
    {
        const int count = std::min (chunkSize, frameCount - offset);
        const auto currentMode = mode;
        const auto wantedMode = targetMode();
        const auto [leftDelay, rightDelay] = delays (currentMode);
        const float feedbackTarget = delayModeUsesFeedback (currentMode) ? target (DelayParameter::feedback) / 100 : 0.0f;
        const float widthTarget = delayModeUsesWidth (currentMode) ? target (DelayParameter::width) / 100 : 0.0f;
        const float mixTarget = target (DelayParameter::mix) / 100;

        for (int frame = offset; frame < offset + count; ++frame)
        {
            feedback += (feedbackTarget - feedback) * smoothing;
            width += (widthTarget - width) * smoothing;
            mix += (mixTarget - mix) * smoothing;
            gate = wantedMode == currentMode ? std::min (1.0f, gate + gateStep) : std::max (0.0f, gate - gateStep);

            const float dryLeft = inputLeft[frame];
            const float dryRight = inputRight[frame];
            const float feedLeft = dryLeft * gate;
            const float feedRight = dryRight * gate;
            const float mono = 0.5f * (feedLeft + feedRight);
            const float readLeft = left.read (leftDelay);
            const float readRight = right.read (rightDelay);
            float wetLeft = readLeft;
            float wetRight = readRight;
            switch (currentMode)
            {
                case DelayMode::mono:
                    left.write (limit (mono + feedback * readLeft));
                    right.write (0.0f);
                    wetRight = readLeft;
                    break;
                case DelayMode::stereo:
                    left.write (limit (feedLeft + feedback * readLeft));
                    right.write (limit (feedRight + feedback * readRight));
                    break;
                case DelayMode::doubler:
                    left.write (mono);
                    right.write (mono);
                    break;
                case DelayMode::pingPong:
                    left.write (limit (mono + feedback * readRight));
                    right.write (limit (feedback * readLeft));
                    break;
            }

            const float mid = 0.5f * (wetLeft + wetRight);
            const float side = 0.5f * (wetLeft - wetRight) * width;
            wetLeft = (mid + side) * gate;
            wetRight = (mid - side) * gate;

            if (outputRight != nullptr)
            {
                outputLeft[frame] = dryLeft + mix * (wetLeft - dryLeft);
                outputRight[frame] = dryRight + mix * (wetRight - dryRight);
            }
            else
            {
                outputLeft[frame] = dryLeft + mix * (0.5f * (wetLeft + wetRight) - dryLeft);
            }
        }
        offset += count;

        if (gate == 0.0f && wantedMode != currentMode)
        {
            mode = wantedMode;
            const auto [newLeft, newRight] = delays (wantedMode);
            left.reset (newLeft);
            right.reset (newRight);
        }
    }
    meterPeaks.recordOutput (outputLeft, outputRight != nullptr ? outputRight : outputLeft, frameCount);
}
} // namespace mydaw::fx
