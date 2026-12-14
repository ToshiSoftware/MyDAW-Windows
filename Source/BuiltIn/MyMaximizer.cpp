// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyMaximizer.h"

#include <cmath>

namespace mydaw::fx
{
// Parameters --------------------------------------------------------------------------

namespace
{
ParameterList makeMaximizerParameters()
{
    using namespace MaximizerParameter;
    struct Spec { int address; const char* id; const char* name; float lo, hi, def; };
    const Spec specs[] = {
        { inputGain, "input_gain", "INPUT", -12, 24, 0 },
        { upward, "upward", "UPWARD", 0, 9, 2 },
        { threshold, "threshold", "THRESH", -30, 0, -0.1f },
        { attack, "attack", "ATTACK", 0, 10, 0 },
        { release, "release", "RELEASE", 10, 500, 50 },
        { outputLevel, "output_level", "OUTPUT", -12, 0, -0.1f },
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
        const int address = s.address;
        p.display = [address] (float value) -> juce::String
        {
            switch (address)
            {
                case attack:  return format ("%.1f ms", value);
                case release: return format ("%.0f ms", value);
                case inputGain:
                case upward:  return format ("%+.1f dB", value);
                default:      return format ("%.1f dB", value);
            }
        };
        const Parameter copy = p;
        p.parse = [copy] (const juce::String& string) -> std::optional<float>
        {
            const auto n = splitNumber (string, true);
            if (! n.has_value())
                return std::nullopt;
            return copy.clamp (n->number);
        };
        list.push_back (p);
    }
    return list;
}

inline float linear (float decibels) { return std::pow (10.0f, decibels / 20); }
const float ln10Over20 = (float) (2.302585092994046 / 20);
} // namespace

const ParameterList& MaximizerParameter::list()
{
    static const ParameterList parameters = makeMaximizerParameters();
    return parameters;
}

// History -------------------------------------------------------------------------------

int MaximizerHistory::columnFrames (double sampleRate)
{
    return std::max (1, (int) std::round (sampleRate * spans[0] / (double) viewColumns));
}

void MaximizerHistoryRing::write (const MaximizerColumn& column) noexcept
{
    const int n = written.load (std::memory_order_relaxed);
    const size_t base = (size_t) ((n % MaximizerHistory::capacity) * 4);
    values[base].store (column.peak, std::memory_order_relaxed);
    values[base + 1].store (column.reduction, std::memory_order_relaxed);
    values[base + 2].store (column.boost, std::memory_order_relaxed);
    values[base + 3].store (column.isBypassed ? 1.0f : 0.0f, std::memory_order_relaxed);
    written.store (n + 1, std::memory_order_release);
}

std::pair<std::vector<MaximizerColumn>, int> MaximizerHistoryRing::read (int since) const
{
    const int n = written.load (std::memory_order_acquire);
    const int first = std::max (since, n - MaximizerHistory::capacity + 1);
    std::vector<MaximizerColumn> columns;
    if (first >= n)
        return { columns, n };
    columns.reserve ((size_t) (n - first));
    for (int index = first; index < n; ++index)
    {
        const size_t base = (size_t) ((index % MaximizerHistory::capacity) * 4);
        columns.push_back ({ values[base].load (std::memory_order_relaxed), values[base + 1].load (std::memory_order_relaxed),
                             values[base + 2].load (std::memory_order_relaxed), values[base + 3].load (std::memory_order_relaxed) >= 0.5f });
    }
    return { columns, n };
}

// Limiter -------------------------------------------------------------------------------

int MaximizerLimiter::lookAheadFrames (double sampleRate)
{
    return std::max (1, (int) std::round (lookAheadSeconds * sampleRate));
}

float MaximizerLimiter::curve (float x, float thresholdIn, float ceiling)
{
    const float threshold = std::min (thresholdIn, ceiling);
    if (! (x > threshold))
        return x;
    const float gap = ceiling - threshold;
    if (! (gap > 1e-3f))
        return ceiling;
    return threshold + gap * (1 - std::exp (-(x - threshold) / gap));
}

void MaximizerLimiter::prepare (double rate)
{
    sampleRate = rate;
    lookAhead = lookAheadFrames (rate);
    size = lookAhead + 1;
    delayLeft.assign ((size_t) size, 0.0f);
    delayRight.assign ((size_t) size, 0.0f);
    delayCeiling.assign ((size_t) size, 1.0f);
    wantedRing.assign ((size_t) size, 1.0f);
    releasedRing.assign ((size_t) size, 1.0);
    dequeValues.assign ((size_t) size, 1.0f);
    dequeTimes.assign ((size_t) size, 0);
    releaseMilliseconds = -1.0f;
    attack = std::min (attack, lookAhead);
    reset();
}

void MaximizerLimiter::reset()
{
    std::fill (delayLeft.begin(), delayLeft.end(), 0.0f);
    std::fill (delayRight.begin(), delayRight.end(), 0.0f);
    std::fill (delayCeiling.begin(), delayCeiling.end(), 1.0f);
    std::fill (wantedRing.begin(), wantedRing.end(), 1.0f);
    std::fill (releasedRing.begin(), releasedRing.end(), 1.0);
    index = 0;
    time = 0;
    dequeHead = 0;
    dequeCount = 0;
    released = 1.0f;
    smoothSum = (double) (attack + 1);
    gain = 1.0f;
}

void MaximizerLimiter::setRelease (float milliseconds)
{
    if (milliseconds == releaseMilliseconds)
        return;
    releaseMilliseconds = milliseconds;
    releaseCoefficient = (float) (1 - std::exp (-1 / ((double) std::max (milliseconds, 0.01f) / 1000 * sampleRate)));
}

void MaximizerLimiter::setAttack (float milliseconds)
{
    const int frames = std::min (std::max ((int) std::round ((double) milliseconds / 1000 * sampleRate), 0), lookAhead);
    if (frames == attack)
        return;
    attack = frames;
    dequeHead = 0;
    dequeCount = 0;
    const int last = time - 1;
    const int first = std::max (0, last - lookAhead);
    const int end = last - lookAhead + attack;
    if (end >= first)
        for (int frameTime = first; frameTime <= end; ++frameTime)
            push (wantedRing[(size_t) (frameTime % size)], frameTime);
    smoothSum = 0;
    for (int back = 0; back <= attack; ++back)
        smoothSum += releasedRing[(size_t) slot (last - back, size)];
}

void MaximizerLimiter::push (float value, int frameTime) noexcept
{
    while (dequeCount > 0)
    {
        const int lastSlot = (dequeHead + dequeCount - 1) % size;
        if (! (dequeValues[(size_t) lastSlot] >= value))
            break;
        dequeCount -= 1;
    }
    const int s = (dequeHead + dequeCount) % size;
    dequeValues[(size_t) s] = value;
    dequeTimes[(size_t) s] = frameTime;
    dequeCount += 1;
}

void MaximizerLimiter::process (float& left, float& right, float ceiling, float threshold) noexcept
{
    const float peak = std::max (std::abs (left), std::abs (right));
    const float limit = ceiling * margin;
    float wanted = 1.0f;
    if (peak > threshold && threshold < limit)
    {
        const float x = 20 * std::log10 (peak);
        const float y = curve (x, 20 * std::log10 (threshold), 20 * std::log10 (ceiling));
        wanted = std::min (std::exp ((y - x) * ln10Over20), limit / peak);
    }
    else if (peak > limit)
    {
        wanted = limit / peak;
    }

    const int readIndex = index + 1 == size ? 0 : index + 1;
    delayLeft[(size_t) index] = left;
    delayRight[(size_t) index] = right;
    delayCeiling[(size_t) index] = ceiling;
    wantedRing[(size_t) index] = wanted;

    if (dequeCount > 0 && dequeTimes[(size_t) dequeHead] < time - lookAhead)
    {
        dequeHead = dequeHead + 1 == size ? 0 : dequeHead + 1;
        dequeCount -= 1;
    }
    const int entering = time - lookAhead + attack;
    if (entering >= 0)
        push (wantedRing[(size_t) (entering % size)], entering);
    const float hold = dequeCount > 0 ? dequeValues[(size_t) dequeHead] : 1.0f;

    if (hold < released)
    {
        released = hold;
    }
    else if (released < hold)
    {
        released += (hold - released) * releaseCoefficient;
        if (hold - released < 1e-6f)
            released = hold;
    }

    smoothSum -= releasedRing[(size_t) slot (time - attack - 1, size)];
    releasedRing[(size_t) index] = (double) released;
    smoothSum += (double) released;
    if (index == 0)
    {
        smoothSum = 0;
        for (int back = 0; back <= attack; ++back)
            smoothSum += releasedRing[(size_t) slot (-back, size)];
    }
    gain = std::min (1.0f, (float) (smoothSum / (double) (attack + 1)));

    index = readIndex;
    time += 1;
    const float clip = delayCeiling[(size_t) readIndex];
    float outLeft = delayLeft[(size_t) readIndex] * gain;
    float outRight = delayRight[(size_t) readIndex] * gain;
    if (std::abs (outLeft) > clip)
    {
        outLeft = outLeft > 0 ? clip : -clip;
        safetyClips += 1;
    }
    if (std::abs (outRight) > clip)
    {
        outRight = outRight > 0 ? clip : -clip;
        safetyClips += 1;
    }
    left = outLeft;
    right = outRight;
}

// Upward --------------------------------------------------------------------------------

void MaximizerUpward::prepare (double rate)
{
    sampleRate = rate;
    detectorFall = (float) std::exp (-1 / (detectorFallSeconds * rate));
    attackMs = -1.0f;
    releaseMs = -1.0f;
    setTimes (0, 50);
    reset();
}

void MaximizerUpward::setTimes (float attackMilliseconds, float releaseMilliseconds)
{
    if (attackMilliseconds != attackMs)
    {
        attackMs = attackMilliseconds;
        attackCoefficient = attackMilliseconds <= 0 ? 1.0f
                                                    : (float) (1 - std::exp (-1 / ((double) attackMilliseconds / 1000 * sampleRate)));
    }
    if (releaseMilliseconds != releaseMs)
    {
        releaseMs = releaseMilliseconds;
        const double seconds = (double) std::max (releaseMilliseconds, 0.01f) / 1000 * releaseFactor;
        releaseCoefficient = (float) (1 - std::exp (-1 / (seconds * sampleRate)));
    }
}

float MaximizerUpward::gain (float level, float amount) noexcept
{
    envelope = std::max (level, envelope * detectorFall);
    const float decibels = envelope > 1e-9f ? 20 * std::log10 (envelope) : -180.0f;
    if (decibels >= silence || boost > amount)
    {
        const float wanted = std::min (std::max (threshold - decibels, 0.0f), amount);
        boost += (wanted - boost) * (wanted < boost ? attackCoefficient : releaseCoefficient);
        if (wanted == 0 && boost < 1e-4f)
            boost = 0;
    }
    return boost == 0 ? 1.0f : std::exp (boost * ln10Over20);
}

// Kernel ------------------------------------------------------------------------------

namespace
{
constexpr double glideSeconds = 0.02;
} // namespace

void MaximizerKernel::ColumnBuilder::reset (int newLength)
{
    length = newLength;
    frames = 0;
    peak = 0;
    lowestGain = 1;
    boostSum = 0;
    bypassedFrames = 0;
}

bool MaximizerKernel::ColumnBuilder::add (float framePeak, float g, float boost, bool bypassed,
                                          MaximizerColumn& finished) noexcept
{
    peak = std::max (peak, framePeak);
    lowestGain = std::min (lowestGain, g);
    boostSum += boost;
    if (bypassed)
        bypassedFrames += 1;
    frames += 1;
    if (frames < length)
        return false;
    finished.peak = peak;
    finished.reduction = lowestGain < 1 ? 20 * std::log10 (lowestGain) : 0.0f;
    finished.boost = boostSum / (float) frames;
    finished.isBypassed = bypassedFrames * 2 > frames;
    reset (length);
    return true;
}

MaximizerKernel::MaximizerKernel() : Kernel (MaximizerParameter::list()) {}

MaximizerReadings MaximizerKernel::takeReadings() noexcept
{
    const float frames = readFrames.exchange (0.0f);
    MaximizerReadings r;
    r.reduction = readReduction.exchange (0.0f);
    const float sum = readBoostSum.exchange (0.0f);
    r.boost = frames > 0 ? sum / frames : 0.0f;
    return r;
}

void MaximizerKernel::prepare (double rate, int)
{
    sampleRate = rate;
    upward.prepare (rate);
    limiter.prepare (rate);
    smoothing = (float) (1 - std::exp (-1 / (glideSeconds * rate)));
    isPrepared = true;
    reset();
}

void MaximizerKernel::reset()
{
    using namespace MaximizerParameter;
    limiter.setAttack (target (attack));
    limiter.setRelease (target (release));
    upward.setTimes (target (attack), target (release));
    upward.reset();
    limiter.reset();
    inputGain = linear (target (MaximizerParameter::inputGain));
    threshold = linear (target (MaximizerParameter::threshold));
    ceiling = linear (target (outputLevel));
    column.reset (MaximizerHistory::columnFrames (sampleRate));
    takeResetRequest();
}

void MaximizerKernel::process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                               int frameCount) noexcept
{
    using namespace MaximizerParameter;
    if (! isPrepared || frameCount <= 0)
        return;
    if (takeResetRequest())
        reset();
    meterPeaks.recordInput (inputLeft, inputRight, frameCount);

    const float gainTarget = linear (target (MaximizerParameter::inputGain));
    const float thresholdTarget = linear (target (MaximizerParameter::threshold));
    const float ceilingTarget = linear (target (outputLevel));
    const float amount = target (MaximizerParameter::upward);
    limiter.setAttack (target (attack));
    limiter.setRelease (target (release));
    this->upward.setTimes (target (attack), target (release));
    const bool runsUpward = ! this->upward.isIdle (amount);

    float lowestGain = 1.0f, boostSum = 0.0f;
    MaximizerColumn finished;
    for (int frame = 0; frame < frameCount; ++frame)
    {
        const float inLeft = inputLeft[frame];
        const float inRight = inputRight[frame];
        if (inputGain != gainTarget)
        {
            inputGain += (gainTarget - inputGain) * smoothing;
            if (std::abs (gainTarget - inputGain) < 1e-6f)
                inputGain = gainTarget;
        }
        float left = inLeft * inputGain;
        float right = inRight * inputGain;

        float boost = 0.0f;
        if (runsUpward)
        {
            const float g = this->upward.gain (std::max (std::abs (left), std::abs (right)), amount);
            left *= g;
            right *= g;
            boost = this->upward.boost;
        }

        ceiling += (ceilingTarget - ceiling) * smoothing;
        threshold += (thresholdTarget - threshold) * smoothing;
        limiter.process (left, right, ceiling, threshold);
        const float g = limiter.gain;

        outputLeft[frame] = left;
        if (outputRight != nullptr)
            outputRight[frame] = right;

        lowestGain = std::min (lowestGain, g);
        boostSum += boost;
        if (column.add (std::max (std::abs (left), std::abs (right)), g, boost, false, finished))
            history.write (finished);
    }

    if (lowestGain < 1.0f)
        readReduction.store (std::min (readReduction.load (std::memory_order_relaxed), 20 * std::log10 (lowestGain)),
                             std::memory_order_relaxed);
    readBoostSum.store (readBoostSum.load (std::memory_order_relaxed) + boostSum, std::memory_order_relaxed);
    readFrames.store (readFrames.load (std::memory_order_relaxed) + (float) frameCount, std::memory_order_relaxed);
    meterPeaks.recordOutput (outputLeft, outputRight != nullptr ? outputRight : outputLeft, frameCount);
}
} // namespace mydaw::fx
