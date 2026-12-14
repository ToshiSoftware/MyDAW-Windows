// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyChorusPan.h"

#include <cmath>

namespace mydaw::fx
{
juce::String chorusPanModeName (ChorusPanMode mode)
{
    switch (mode)
    {
        case ChorusPanMode::chorus:  return "Chorus Pedal";
        case ChorusPanMode::flanger: return "Flanger Pedal";
        case ChorusPanMode::autoPan: return "Auto Pan";
    }
    return {};
}

juce::StringArray chorusPanModeValueNames()
{
    juce::StringArray names;
    for (int raw = 0; raw <= (int) ChorusPanMode::autoPan; ++raw)
        names.add (chorusPanModeName (raw == 2 || raw == 3 ? (ChorusPanMode) raw : ChorusPanMode::chorus));
    return names;
}

juce::String chorusPanWaveName (ChorusPanWave wave)
{
    switch (wave)
    {
        case ChorusPanWave::sine:     return "Sine";
        case ChorusPanWave::triangle: return "Triangle";
        case ChorusPanWave::saw:      return "Saw";
        case ChorusPanWave::square:   return "Square";
    }
    return {};
}

// Parameters --------------------------------------------------------------------------

namespace
{
enum class Kind { mode, delay, depth, feedback, wave, speed, percent, toggle, syncNote, syncType };

Kind kindOf (int address)
{
    using namespace ChorusPanParameter;
    switch (address)
    {
        case mode: return Kind::mode;
        case chorusDelay: case flangerDelay: return Kind::delay;
        case chorusDepth: case flangerDepth: return Kind::depth;
        case flangerFeedback: return Kind::feedback;
        case chorusLFOType: case flangerLFOType: case panType: return Kind::wave;
        case chorusSpeed: case flangerSpeed: case panSpeed: return Kind::speed;
        case panSync: return Kind::toggle;
        case panSyncNote: return Kind::syncNote;
        case panSyncType: return Kind::syncType;
        default: return Kind::percent;
    }
}

ParameterList makeChorusPanParameters()
{
    using namespace ChorusPanParameter;
    struct Spec { int address; const char* id; const char* name; float lo, hi, def; };
    const float modeTop = (float) (chorusPanModeValueNames().size() - 1);
    const float waveTop = (float) (chorusPanWaveCount - 1);
    const Spec specs[] = {
        { mode, "mode", "MODE", 0, modeTop, (float) ChorusPanMode::chorus },
        { chorusDelay, "chorus_delay", "DELAY", 3, 30, 8 },
        { chorusDepth, "chorus_depth", "DEPTH", 0, 100, 30 },
        { chorusLFOType, "chorus_lfo_type", "LFO", 0, waveTop, (float) ChorusPanWave::triangle },
        { chorusSpeed, "chorus_speed", "SPEED", 0.05f, 5, 0.6f },
        { chorusLFOWidth, "chorus_lfo_width", "L.WID", 0, 100, 100 },
        { chorusStereoWidth, "chorus_stereo_width", "ST.WID", 0, 100, 100 },
        { chorusMix, "chorus_mix", "MIX", 0, 100, 50 },
        { flangerDelay, "flanger_delay", "DELAY", 0.1f, 10, 2 },
        { flangerDepth, "flanger_depth", "DEPTH", 0, 100, 80 },
        { flangerFeedback, "flanger_feedback", "FDBK", -95, 95, 60 },
        { flangerLFOType, "flanger_lfo_type", "LFO", 0, waveTop, (float) ChorusPanWave::triangle },
        { flangerSpeed, "flanger_speed", "SPEED", 0.02f, 5, 0.2f },
        { flangerLFOWidth, "flanger_lfo_width", "L.WID", 0, 100, 0 },
        { flangerStereoWidth, "flanger_stereo_width", "ST.WID", 0, 100, 100 },
        { flangerMix, "flanger_mix", "MIX", 0, 100, 50 },
        { panType, "pan_type", "PAN", 0, waveTop, (float) ChorusPanWave::sine },
        { panSpeed, "pan_speed", "SPEED", 0.05f, 10, 1 },
        { panWidth, "pan_width", "WIDTH", 0, 100, 100 },
        { panSync, "pan_sync", "SYNC", 0, 1, 0 },
        { panSyncNote, "pan_sync_note", "NOTE", 0, (float) (noteLengthCount - 1), (float) NoteLength::quarter },
        { panSyncType, "pan_sync_type", "TYPE", 0, (float) (noteTypeCount - 1), (float) NoteType::normal },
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
        const auto kind = kindOf (s.address);
        switch (kind)
        {
            case Kind::mode: p.valueStrings = chorusPanModeValueNames(); break;
            case Kind::wave:
                for (int i = 0; i < chorusPanWaveCount; ++i)
                    p.valueStrings.add (chorusPanWaveName ((ChorusPanWave) i));
                break;
            case Kind::toggle: p.valueStrings = { "Off", "On" }; break;
            case Kind::syncNote:
                for (int i = 0; i < noteLengthCount; ++i)
                    p.valueStrings.add (noteLengthName ((NoteLength) i));
                break;
            case Kind::syncType:
                for (int i = 0; i < noteTypeCount; ++i)
                    p.valueStrings.add (noteTypeName ((NoteType) i));
                break;
            default: break;
        }
        const bool indexed = kind == Kind::mode || kind == Kind::wave || kind == Kind::toggle
                          || kind == Kind::syncNote || kind == Kind::syncType;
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
        p.display = [kind, strings, clampFn] (float raw) -> juce::String
        {
            const float value = clampFn (raw);
            switch (kind)
            {
                case Kind::mode: case Kind::wave: case Kind::toggle: case Kind::syncNote: case Kind::syncType:
                    return strings[(int) value];
                case Kind::delay:
                    if (value < 1.0f) return format ("%.2fms", value);
                    if (value < 10.0f) return format ("%.1f ms", value);
                    return format ("%.0f ms", value);
                case Kind::speed:
                    return value < 1.0f ? format ("%.2fHz", value) : format ("%.1fHz", value);
                case Kind::feedback:
                    return std::round (value) == 0.0f ? juce::String ("0%") : format ("%+.0f%%", value);
                default:
                    return format ("%.0f%%", value);
            }
        };
        p.parse = [indexed, strings, clampFn] (const juce::String& string) -> std::optional<float>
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
            const auto n = splitNumber (trimmed, true);
            if (! n.has_value())
                return std::nullopt;
            return clampFn (n->number);
        };
        list.push_back (p);
    }
    return list;
}
} // namespace

const ParameterList& ChorusPanParameter::list()
{
    static const ParameterList parameters = makeChorusPanParameters();
    return parameters;
}

std::optional<ChorusPanMode> ChorusPanParameter::modeOf (int address)
{
    if (address >= 10 && address < 20) return ChorusPanMode::chorus;
    if (address >= 30 && address < 40) return ChorusPanMode::flanger;
    if (address >= 40 && address < 50) return ChorusPanMode::autoPan;
    return std::nullopt;
}

bool ChorusPanParameter::isLogarithmic (int address)
{
    const auto k = kindOf (address);
    return k == Kind::delay || k == Kind::speed;
}

// LFO -----------------------------------------------------------------------------------

ChorusPanLFO::ChorusPanLFO (double rate, double startSpeed, double smoothingSeconds)
    : speed (startSpeed), speedCoefficient (1 - std::exp (-1 / (smoothingSeconds * rate))), sampleRate (rate)
{
}

float ChorusPanLFO::value (ChorusPanWave wave, double phase) noexcept
{
    const double p = phase - std::floor (phase);
    switch (wave)
    {
        case ChorusPanWave::sine:
            return (float) std::sin (2 * juce::MathConstants<double>::pi * p);
        case ChorusPanWave::triangle:
            if (p < 0.25) return (float) (4 * p);
            if (p < 0.75) return (float) (2 - 4 * p);
            return (float) (4 * p - 4);
        case ChorusPanWave::saw:
            return (float) (2 * p - 1);
        case ChorusPanWave::square:
            return p < 0.5 ? 1.0f : -1.0f;
    }
    return 0.0f;
}

ChorusPanCornerSmoother::ChorusPanCornerSmoother (double sampleRate, double seconds)
    : coefficient ((float) (1 - std::exp (-1 / (seconds * sampleRate)))),
      squareCoefficient ((float) (1 - std::exp (-1 / (squareSeconds * sampleRate))))
{
}

// Kernel ------------------------------------------------------------------------------

namespace
{
constexpr double smoothingSeconds = 0.02;
constexpr double speedSmoothingSeconds = 0.05;
constexpr double modeFadeSeconds = 0.01;
constexpr double delayCornerSeconds = 0.002;
constexpr double panCornerSeconds = 0.005;
constexpr float minimumDelaySamples = 3.0f;
const float squareRootTwo = std::sqrt (2.0f);

/** delay samples back from the next write, 4-point Hermite. */
inline float readLine (const float* line, int mask, int writeIndex, float delay) noexcept
{
    const float position = (float) writeIndex - delay;
    const int whole = (int) std::floor (position);
    const float fraction = position - (float) whole;
    const float y0 = line[(whole - 1) & mask];
    const float y1 = line[whole & mask];
    const float y2 = line[(whole + 1) & mask];
    const float y3 = line[(whole + 2) & mask];
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2 * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * fraction + c2) * fraction + c1) * fraction + y1;
}

inline float limit (float value) noexcept
{
    const float magnitude = std::abs (value);
    if (! (magnitude > 1.0f))
        return value;
    const float knee = 0.25f;
    const float limited = 1.0f + knee * std::tanh ((magnitude - 1.0f) / knee);
    return value < 0.0f ? -limited : limited;
}
} // namespace

ChorusPanKernel::ChorusPanKernel() : Kernel (ChorusPanParameter::list()) {}

ChorusPanMode ChorusPanKernel::targetMode() const
{
    const int raw = (int) target (ChorusPanParameter::mode);
    return raw == 2 || raw == 3 ? (ChorusPanMode) raw : ChorusPanMode::chorus;
}

ChorusPanWave ChorusPanKernel::wave (int address) const
{
    const int raw = (int) target (address);
    return raw >= 0 && raw < chorusPanWaveCount ? (ChorusPanWave) raw : ChorusPanWave::triangle;
}

double ChorusPanKernel::tailTime() const
{
    const auto m = targetMode();
    if (m == ChorusPanMode::autoPan)
        return 0.0;
    const auto s = settings (m);
    const double longest = (double) (s.delaySamples * (1 + s.depth)) / sampleRate;
    const double gain = (double) std::abs (s.feedback);
    if (gain <= 0.001)
        return longest;
    return longest + longest * std::log (0.001) / std::log (gain);
}

std::pair<double, ChorusPanWave> ChorusPanKernel::lamp() const
{
    const int raw = (int) lampWave.load (std::memory_order_relaxed);
    return { (double) lampPhase.load (std::memory_order_relaxed),
             raw >= 0 && raw < chorusPanWaveCount ? (ChorusPanWave) raw : ChorusPanWave::sine };
}

void ChorusPanKernel::prepare (double rate, int)
{
    sampleRate = rate;
    const int needed = (int) (maximumDelaySeconds * rate) + 8;
    size = nextPowerOfTwo (needed);
    mask = size - 1;
    left.assign ((size_t) size, 0.0f);
    right.assign ((size_t) size, 0.0f);
    smoothing = (float) (1 - std::exp (-1 / (smoothingSeconds * rate)));
    gateStep = (float) (1 / (modeFadeSeconds * rate));
    modulationLFO = ChorusPanLFO (rate, 1, speedSmoothingSeconds);
    panLFO = ChorusPanLFO (rate, 1, speedSmoothingSeconds);
    cornerLeft = ChorusPanCornerSmoother (rate, delayCornerSeconds);
    cornerRight = ChorusPanCornerSmoother (rate, delayCornerSeconds);
    panCorner = ChorusPanCornerSmoother (rate, panCornerSeconds);
    isPrepared = true;
    reset();
}

void ChorusPanKernel::reset()
{
    mode = targetMode();
    gate = 1.0f;
    modulationLFO.reset (1);
    panLFO.reset (1);
    enter (settings (mode));
    takeResetRequest();
}

void ChorusPanKernel::enter (const Settings& s)
{
    std::fill (left.begin(), left.end(), 0.0f);
    std::fill (right.begin(), right.end(), 0.0f);
    writeIndex = 0;
    modulationLFO.jump (s.speed);
    panLFO.jump (s.speed);
    cornerLeft.reset (ChorusPanLFO::value (s.wave, modulationLFO.phase));
    cornerRight.reset (ChorusPanLFO::value (s.wave, modulationLFO.phase + 0.5 * (double) s.lfoWidth));
    panCorner.reset (ChorusPanLFO::value (s.wave, panLFO.phase));
    delayGlide = s.delaySamples;
    delaySamples = s.delaySamples;
    depth = s.depth;
    feedback = s.feedback;
    lfoWidth = s.lfoWidth;
    stereoWidth = s.stereoWidth;
    mix = s.mix;
    panWidth = s.panWidth;
}

double ChorusPanKernel::panSpeed() const
{
    using namespace ChorusPanParameter;
    if (target (panSync) < 0.5f)
        return (double) target (ChorusPanParameter::panSpeed);
    return 1 / hostTempo.seconds (noteLengthFrom (target (panSyncNote)), noteTypeFrom (target (panSyncType)));
}

void ChorusPanKernel::lockPanLFOToSong()
{
    using namespace ChorusPanParameter;
    if (mode != ChorusPanMode::autoPan || target (panSync) < 0.5f || hostTempo.renderCount() == lockedRenderCount)
        return;
    lockedRenderCount = hostTempo.renderCount();
    const auto phase = hostTempo.cyclePhase (noteLengthFrom (target (panSyncNote)), noteTypeFrom (target (panSyncType)));
    if (! phase.has_value())
        return;
    panLFO.lock (*phase, panSpeed());
}

ChorusPanKernel::Settings ChorusPanKernel::settings (ChorusPanMode m) const
{
    using namespace ChorusPanParameter;
    Settings s;
    switch (m)
    {
        case ChorusPanMode::chorus:
            s.delaySamples = samples (target (chorusDelay));
            s.depth = target (chorusDepth) / 100;
            s.wave = wave (chorusLFOType);
            s.speed = (double) target (chorusSpeed);
            s.lfoWidth = target (chorusLFOWidth) / 100;
            s.stereoWidth = target (chorusStereoWidth) / 100;
            s.mix = target (chorusMix) / 100;
            break;
        case ChorusPanMode::flanger:
            s.delaySamples = samples (target (flangerDelay));
            s.depth = target (flangerDepth) / 100;
            s.feedback = target (flangerFeedback) / 100;
            s.wave = wave (flangerLFOType);
            s.speed = (double) target (flangerSpeed);
            s.lfoWidth = target (flangerLFOWidth) / 100;
            s.stereoWidth = target (flangerStereoWidth) / 100;
            s.mix = target (flangerMix) / 100;
            break;
        case ChorusPanMode::autoPan:
            s.wave = wave (panType);
            s.speed = panSpeed();
            s.panWidth = target (ChorusPanParameter::panWidth) / 100;
            break;
    }
    return s;
}

void ChorusPanKernel::process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                               int frameCount) noexcept
{
    if (! isPrepared || frameCount <= 0)
        return;
    if (takeResetRequest())
        reset();
    meterPeaks.recordInput (inputLeft, inputRight, frameCount);

    const auto wantedMode = targetMode();
    auto wanted = settings (mode);
    lockPanLFOToSong();
    float* l = left.data();
    float* r = right.data();

    for (int frame = 0; frame < frameCount; ++frame)
    {
        if (wantedMode == mode)
        {
            gate = std::min (1.0f, gate + gateStep);
        }
        else
        {
            gate = std::max (0.0f, gate - gateStep);
            if (gate == 0.0f)
            {
                mode = wantedMode;
                wanted = settings (mode);
                enter (wanted);
            }
        }
        delayGlide += (wanted.delaySamples - delayGlide) * smoothing;
        delaySamples += (delayGlide - delaySamples) * smoothing;
        depth += (wanted.depth - depth) * smoothing;
        feedback += (wanted.feedback - feedback) * smoothing;
        lfoWidth += (wanted.lfoWidth - lfoWidth) * smoothing;
        stereoWidth += (wanted.stereoWidth - stereoWidth) * smoothing;
        mix += (wanted.mix - mix) * smoothing;
        panWidth += (wanted.panWidth - panWidth) * smoothing;

        const float dryLeft = inputLeft[frame];
        const float dryRight = inputRight[frame];
        float effectLeft, effectRight;
        if (mode == ChorusPanMode::autoPan)
        {
            panLFO.advance (wanted.speed);
            const float position = panWidth * panCorner.process (ChorusPanLFO::value (wanted.wave, panLFO.phase), wanted.wave);
            const float angle = juce::MathConstants<float>::pi / 4 * (1 + position);
            effectLeft = dryLeft * squareRootTwo * std::cos (angle);
            effectRight = dryRight * squareRootTwo * std::sin (angle);
        }
        else
        {
            modulationLFO.advance (wanted.speed);
            const float lfoLeft = cornerLeft.process (ChorusPanLFO::value (wanted.wave, modulationLFO.phase), wanted.wave);
            const float lfoRight = cornerRight.process (
                ChorusPanLFO::value (wanted.wave, modulationLFO.phase + 0.5 * (double) lfoWidth), wanted.wave);
            const float delayLeft = std::max (minimumDelaySamples, delaySamples * (1 + depth * lfoLeft));
            const float delayRight = std::max (minimumDelaySamples, delaySamples * (1 + depth * lfoRight));
            const float wetLeft = readLine (l, mask, writeIndex, delayLeft);
            const float wetRight = readLine (r, mask, writeIndex, delayRight);
            l[writeIndex] = limit (gate * dryLeft + feedback * wetLeft);
            r[writeIndex] = limit (gate * dryRight + feedback * wetRight);
            const float mid = 0.5f * (wetLeft + wetRight);
            const float side = 0.5f * (wetLeft - wetRight) * stereoWidth;
            effectLeft = dryLeft + mix * (mid + side - dryLeft);
            effectRight = dryRight + mix * (mid - side - dryRight);
            writeIndex = (writeIndex + 1) & mask;
        }
        effectLeft = dryLeft + gate * (effectLeft - dryLeft);
        effectRight = dryRight + gate * (effectRight - dryRight);
        if (outputRight != nullptr)
        {
            outputLeft[frame] = effectLeft;
            outputRight[frame] = effectRight;
        }
        else
        {
            outputLeft[frame] = 0.5f * (effectLeft + effectRight);
        }
    }

    lampPhase.store ((float) (mode == ChorusPanMode::autoPan ? panLFO.phase : modulationLFO.phase), std::memory_order_relaxed);
    lampWave.store ((float) (int) wanted.wave, std::memory_order_relaxed);
    meterPeaks.recordOutput (outputLeft, outputRight != nullptr ? outputRight : outputLeft, frameCount);
}
} // namespace mydaw::fx
