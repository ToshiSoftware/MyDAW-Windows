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
        { mode, "mode", "MODE", 0, 1, 1 },
        { inputGain, "input_gain", "INPUT", -12, 24, 0 },
        { upward, "upward", "UPWARD", 0, 9, 2 },
        { threshold, "threshold", "THRESH", -30, 0, -0.1f },
        { character, "character", "CHAR", 0, 10, 4 },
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
                case mode:    return modeNames[value >= 0.5f ? 1 : 0];
                case character: return format ("%.1f", value);
                case attack:  return format ("%.1f ms", value);
                case release: return format ("%.0f ms", value);
                case inputGain:
                case upward:  return format ("%+.1f dB", value);
                default:      return format ("%.1f dB", value);
            }
        };
        if (address == mode)
        {
            p.valueStrings = { modeNames[0], modeNames[1] };
            p.valueWhenMissing = 0.0f;   // projects saved before MODERN existed keep their sound
        }
        const Parameter copy = p;
        p.parse = [copy] (const juce::String& string) -> std::optional<float>
        {
            if (const int named = copy.valueStrings.indexOf (string.trim(), true); named >= 0)
                return (float) named;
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

// MODERN: sliding maximum ------------------------------------------------------------------

void MaximizerSlidingMaximum::prepare (int maximum)
{
    values.assign ((size_t) maximum + 2, 0.0f);
    times.assign ((size_t) maximum + 2, 0);
    window = maximum;
    reset();
}

void MaximizerSlidingMaximum::restart (int newWindow) noexcept
{
    reset();
    window = std::min (newWindow, (int) values.size() - 2);
}

float MaximizerSlidingMaximum::push (float value) noexcept
{
    const int size = (int) values.size();
    if (count > 0 && times[(size_t) head] < time - window)
    {
        head = head + 1 == size ? 0 : head + 1;
        count -= 1;
    }
    while (count > 0)
    {
        int last = head + count - 1;
        if (last >= size)
            last -= size;
        if (! (values[(size_t) last] <= value))
            break;
        count -= 1;
    }
    int s = head + count;
    if (s >= size)
        s -= size;
    values[(size_t) s] = value;
    times[(size_t) s] = time;
    count += 1;
    time += 1;
    return values[(size_t) head];
}

// MODERN: upward ---------------------------------------------------------------------------

namespace
{
/** The share of the lifted sound by level, joined by a smooth curve. */
constexpr double curveLevels[] = { -16, -14, -12, -9, -6, -3, 0, 3, 6, 12 };
constexpr double curveShares[] = { 1, 0.95, 0.82, 0.53, 0.28, 0.11, 0, -0.055, -0.085, -0.097 };
constexpr int curvePoints = (int) std::size (curveLevels);
constexpr int stepsPerDecibel = 8;
constexpr int curveSteps = 28 * stepsPerDecibel;
using ShareTable = std::array<float, (size_t) curveSteps + 2>;

/** A monotone cubic through the curve points (Fritsch-Carlson). */
ShareTable makeShareTable()
{
    const auto& x = curveLevels;
    const auto& y = curveShares;
    double slopes[curvePoints - 1], tangents[curvePoints] = {};
    for (int i = 0; i < curvePoints - 1; ++i)
        slopes[i] = (y[i + 1] - y[i]) / (x[i + 1] - x[i]);
    for (int i = 1; i < curvePoints - 1; ++i)
        // Harmonic mean: no overshoot between the points.
        tangents[i] = 2 * slopes[i - 1] * slopes[i] / (slopes[i - 1] + slopes[i]);
    tangents[curvePoints - 1] = slopes[curvePoints - 2];
    ShareTable table {};
    for (int step = 0; step < (int) table.size(); ++step)
    {
        const double level = std::min (-16 + (double) step / stepsPerDecibel, 12.0);
        int i = 0;
        while (i < curvePoints - 2 && level > x[i + 1])
            ++i;
        const double width = x[i + 1] - x[i];
        const double t = (level - x[i]) / width;
        const double t2 = t * t, t3 = t2 * t;
        table[(size_t) step] = (float) (y[i] * (2 * t3 - 3 * t2 + 1) + width * tangents[i] * (t3 - 2 * t2 + t)
                                        + y[i + 1] * (3 * t2 - 2 * t3) + width * tangents[i + 1] * (t3 - t2));
    }
    return table;
}

const ShareTable shareTable = makeShareTable();

float smoothingFor (double seconds, double sampleRate)
{
    return (float) (1 - std::exp (-1 / (seconds * sampleRate)));
}
} // namespace

void MaximizerModernUpward::prepare (double sampleRate, int lookAheadFrames)
{
    lookAhead = lookAheadFrames;
    delayLeft.assign ((size_t) lookAhead + 1, 0.0f);
    delayRight.assign ((size_t) lookAhead + 1, 0.0f);
    peaks.prepare (lookAhead);
    heldPeaks.prepare (std::max (lookAhead, (int) std::round (holdSeconds * sampleRate)));
    attack = smoothingFor (attackSeconds, sampleRate);
    fastRelease = smoothingFor (fastReleaseSeconds, sampleRate);
    charge = (float) (1 / (chargeSeconds * sampleRate));
    slowRelease = smoothingFor (slowReleaseSeconds, sampleRate);
    liftSmoothing = smoothingFor (0.02, sampleRate);
    reset (0);
}

void MaximizerModernUpward::reset (float amount) noexcept
{
    std::fill (delayLeft.begin(), delayLeft.end(), 0.0f);
    std::fill (delayRight.begin(), delayRight.end(), 0.0f);
    index = 0;
    lift = liftFor (amount);
    gain = 1;
    resetDetector();
}

void MaximizerModernUpward::resetDetector() noexcept
{
    peaks.reset();
    heldPeaks.reset();
    lastPeak = -1;
    lastHeldPeak = -1;
    dip = 0;
    heldDip = 0;
    slow = 0;
    fast = 0;
}

float MaximizerModernUpward::liftFor (float decibels) noexcept
{
    return decibels <= 0 ? 0.0f : std::pow (10.0f, decibels / 20) - 1;
}

float MaximizerModernUpward::dipFor (float peak) noexcept
{
    return 1 - share (peak > 1e-9f ? 20 * std::log10 (peak) : -180.0f);
}

float MaximizerModernUpward::share (float decibels) noexcept
{
    // Written so that NaN takes the first way out.
    if (! (decibels > -16))
        return 1;
    if (decibels >= 12)
        return lowestShare;
    const float position = (decibels + 16) * (float) stepsPerDecibel;
    const int s = (int) position;
    const float fraction = position - (float) s;
    return shareTable[(size_t) s] + (shareTable[(size_t) s + 1] - shareTable[(size_t) s]) * fraction;
}

void MaximizerModernUpward::process (float& left, float& right, float liftTarget) noexcept
{
    const float level = std::max (std::abs (left), std::abs (right));
    const int readIndex = index == lookAhead ? 0 : index + 1;
    delayLeft[(size_t) index] = left;
    delayRight[(size_t) index] = right;
    index = readIndex;
    left = delayLeft[(size_t) readIndex];
    right = delayRight[(size_t) readIndex];

    if (lift != liftTarget)
    {
        if (lift == 0)
            resetDetector();
        lift += (liftTarget - lift) * liftSmoothing;
        if (std::abs (liftTarget - lift) < 1e-5f)
            lift = liftTarget;
    }
    // Off: nothing to compute, and the samples pass unchanged.
    if (lift == 0)
    {
        gain = 1;
        return;
    }

    const float peak = peaks.push (level);
    if (peak != lastPeak)
    {
        lastPeak = peak;
        dip = dipFor (peak);
    }
    const float heldPeak = heldPeaks.push (level);
    if (heldPeak != lastHeldPeak)
    {
        lastHeldPeak = heldPeak;
        heldDip = heldPeak == peak ? dip : dipFor (heldPeak);
    }
    const float rest = std::max (dip - slow, 0.0f);
    if (heldDip > slow)
        slow = std::min (heldDip, slow + heldDip * charge);
    else
        slow += (heldDip - slow) * slowRelease;
    if (rest > fast)
        fast += (rest - fast) * attack;
    else if (rest > 0)
        fast = rest;
    else
        fast -= fast * fastRelease;
    gain = 1 + lift * (1 - std::min (1 - lowestShare, slow + fast));
    left *= gain;
    right *= gain;
}

// MODERN: limiter --------------------------------------------------------------------------

namespace
{
constexpr float characters[] = { 0, 0.5f, 1, 1.5f, 2, 3, 4, 5, 6, 8, 10 };
constexpr MaximizerModernLimiter::Shape shapes[] = {
    { 0, 0, 0 },
    { 0.09f, 0.0035f, 0 },
    { 0.2f, 0.015f, 0 },
    { 0.4f, 0.04f, 0 },
    { 0.6f, 0.085f, 0 },
    { 1.15f, 0.14f, 0 },
    { 1.72f, 0.18f, 0.067f },
    { 2.4f, 0.18f, 0.175f },
    { 3.15f, 0.18f, 0.283f },
    { 4.9f, 0.12f, 0.646f },
    { 6.8f, 0.05f, 0.926f },
};
static_assert (std::size (characters) == std::size (shapes));
} // namespace

MaximizerModernLimiter::Shape MaximizerModernLimiter::shapeFor (float value) noexcept
{
    if (! (value > 0))
        return shapes[0];
    for (size_t i = 1; i < std::size (characters); ++i)
        if (value <= characters[i])
        {
            const float t = (value - characters[i - 1]) / (characters[i] - characters[i - 1]);
            const auto& a = shapes[i - 1];
            const auto& b = shapes[i];
            return { a.window + (b.window - a.window) * t, a.middle + (b.middle - a.middle) * t,
                     a.slow + (b.slow - a.slow) * t };
        }
    return shapes[std::size (shapes) - 1];
}

void MaximizerModernLimiter::prepare (double rate, int lookAheadFrames)
{
    sampleRate = rate;
    lookAhead = lookAheadFrames;
    size = lookAhead + 1;
    delayLeft.assign ((size_t) size, 0.0f);
    delayRight.assign ((size_t) size, 0.0f);
    delayCeiling.assign ((size_t) size, 1.0f);
    neededRing.assign ((size_t) size, 0.0f);
    heldRing.assign ((size_t) size, 0.0f);
    firstRing.assign ((size_t) size, 0.0);
    secondRing.assign ((size_t) size, 0.0);
    peaks.prepare (lookAhead);
    middleDecay = (float) std::exp (-1 / (middleSeconds * sampleRate));
    offsetDecay = (float) std::exp (-1 / (0.003 * sampleRate));
    holdSkip = (int) std::round (holdSkipSeconds * sampleRate);
    longestHold = (int) std::round (longestHoldSeconds * sampleRate);
    // The old window may be longer than the new rings.
    window = 0;
    firstLength = 0;
    secondLength = 0;
    character = -1;
    reset();
}

void MaximizerModernLimiter::reset() noexcept
{
    std::fill (delayLeft.begin(), delayLeft.end(), 0.0f);
    std::fill (delayRight.begin(), delayRight.end(), 0.0f);
    std::fill (delayCeiling.begin(), delayCeiling.end(), 1.0f);
    std::fill (neededRing.begin(), neededRing.end(), 0.0f);
    std::fill (heldRing.begin(), heldRing.end(), 0.0f);
    std::fill (firstRing.begin(), firstRing.end(), 0.0);
    std::fill (secondRing.begin(), secondRing.end(), 0.0);
    index = 0;
    firstSum = 0;
    secondSum = 0;
    peaks.restart (window);
    middleTail = 0;
    slowTail = 0;
    runSign = 0;
    runLength = 0;
    runPeak = 0;
    heldReduction = 0;
    heldLength = 0;
    holdFrames = 0;
    offset = 0;
    lastSmoothed = 0;
    gain = 1;
}

void MaximizerModernLimiter::setCharacter (float value) noexcept
{
    if (value == character)
        return;
    character = value;
    shape = shapeFor (value);
    const double slowSeconds = 0.105 + 0.025 * (double) std::min (std::max ((value - 4) / 6, 0.0f), 1.0f);
    slowDecay = (float) std::exp (-1 / (slowSeconds * sampleRate));
    const int frames = std::min ((int) std::round ((double) shape.window / 1000 * sampleRate), lookAhead);
    if (frames == window)
        return;
    window = frames;
    firstLength = frames / 2;
    secondLength = frames - firstLength;
    // The look-ahead window again: the frames now lookAhead ... lookAhead - W back.
    peaks.restart (window);
    for (int back = window; back >= 1; --back)
        peaks.push (heldRing[(size_t) slot (back + lookAhead - window)]);
    rebuildSums (false);
    offset += lastSmoothed - smoothed();
}

float MaximizerModernLimiter::smoothed() const noexcept
{
    const float value = (float) (secondSum / (double) (secondLength + 1));
    return value > 1e-6f ? value : 0.0f;
}

/** The means' sums from the rings, up to the current frame or the last. */
void MaximizerModernLimiter::rebuildSums (bool includingCurrent) noexcept
{
    const int newest = includingCurrent ? 0 : 1;
    firstSum = 0;
    secondSum = 0;
    for (int back = 0; back <= firstLength; ++back)
        firstSum += firstRing[(size_t) slot (std::min (back + newest, lookAhead))];
    for (int back = 0; back <= secondLength; ++back)
        secondSum += secondRing[(size_t) slot (std::min (back + newest, lookAhead))];
}

void MaximizerModernLimiter::process (float& left, float& right, float ceiling, float threshold) noexcept
{
    const float sample = std::abs (left) >= std::abs (right) ? left : right;
    const float peak = std::abs (sample);
    // A hair under the ceiling, so rounding cannot push a peak over it.
    const float limit = ceiling * MaximizerLimiter::margin;
    float needed = 0.0f;
    if (peak > limit || (peak > threshold && threshold < limit))
    {
        const float x = 20 * std::log10 (peak);
        needed = std::max (0.0f, x - 20 * std::log10 (limit));
        if (threshold < limit)
            needed = std::max (needed, x - MaximizerLimiter::curve (x, 20 * std::log10 (threshold), 20 * std::log10 (ceiling)));
    }
    delayLeft[(size_t) index] = left;
    delayRight[(size_t) index] = right;
    delayCeiling[(size_t) index] = ceiling;
    neededRing[(size_t) index] = needed;
    heldRing[(size_t) index] = character > 0 ? bassHold (needed, sample) : needed;

    // Look-ahead: the maximum over the W + 1 frames from the output frame on.
    const float ahead = peaks.push (heldRing[(size_t) slot (lookAhead - window)]);

    // Tails: the two parts add up, and only count above what is needed.
    middleTail = std::max (middleTail * middleDecay, std::min (shape.middle * ahead / 12, 1 - shape.slow) * ahead);
    slowTail = std::max (slowTail * slowDecay, shape.slow * ahead);
    if (middleTail < 1e-4f)
        middleTail = 0;
    if (slowTail < 1e-4f)
        slowTail = 0;
    const double wanted = (double) std::max (ahead, middleTail + slowTail);

    // Two means. The frames leaving are read before the new ones are written:
    // at the full length they share a slot.
    firstSum -= firstRing[(size_t) (firstLength == lookAhead ? index : slot (firstLength + 1))];
    firstRing[(size_t) index] = wanted;
    firstSum += wanted;
    const double half = firstSum / (double) (firstLength + 1);
    secondSum -= secondRing[(size_t) (secondLength == lookAhead ? index : slot (secondLength + 1))];
    secondRing[(size_t) index] = half;
    secondSum += half;
    // Clear the running sums' rounding drift once per ring.
    if (index == 0)
        rebuildSums (true);

    const int readIndex = index == lookAhead ? 0 : index + 1;
    lastSmoothed = smoothed();
    float reduction = lastSmoothed;
    if (offset != 0)
    {
        offset = std::abs (offset) < 1e-4f ? 0.0f : offset * offsetDecay;
        reduction = std::max (0.0f, reduction + offset);
    }
    reduction = std::max (reduction, neededRing[(size_t) readIndex]);
    gain = reduction == 0 ? 1.0f : std::exp (reduction * -ln10Over20);

    index = readIndex;
    const float clip = delayCeiling[(size_t) readIndex];
    left = delayLeft[(size_t) readIndex] * gain;
    right = delayRight[(size_t) readIndex] * gain;
    if (std::abs (left) > clip)
    {
        left = left > 0 ? clip : -clip;
        safetyClips += 1;
    }
    if (std::abs (right) > clip)
    {
        right = right > 0 ? clip : -clip;
        safetyClips += 1;
    }
}

/** Keeps a half wave's largest reduction until the next one takes over, for
    about as long as the half wave was over. Short (high) waves are not held,
    so they release at full speed. */
float MaximizerModernLimiter::bassHold (float needed, float sample) noexcept
{
    if (! (needed > 0 || holdFrames > 0))
    {
        runLength = 0;
        heldReduction = 0;
        return 0;
    }
    if (needed > 0)
    {
        const float sign = sample > 0 ? 1.0f : -1.0f;
        if (sign != runSign || runLength == 0)
        {
            runSign = sign;
            runLength = 0;
            runPeak = 0;
        }
        runLength += 1;
        runPeak = std::max (runPeak, needed);
        if (needed >= heldReduction || holdFrames == 0)
        {
            heldReduction = runPeak;
            heldLength = runLength;
            holdFrames = 1;
        }
        // Nearly as high as the one being held: it carries the hold on.
        if (runPeak >= heldReduction * 0.7f)
        {
            heldLength = std::max (heldLength, runLength);
            holdFrames = std::max (holdFrames, 1 + std::min (std::max (heldLength - holdSkip, 0), longestHold));
        }
    }
    else
    {
        runLength = 0;
    }
    holdFrames -= 1;
    // Fades in over CHARACTER 0 ... 1: 0 is a plain clip.
    return needed + (std::max (needed, heldReduction) - needed) * std::min (character, 1.0f);
}

// Kernel ------------------------------------------------------------------------------

namespace
{
constexpr double glideSeconds = 0.02;
constexpr double fadeSeconds = 0.01;
/** How long a chain runs unheard before it is faded in. */
constexpr double warmUpSeconds = 0.02;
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
    // MODERN's two look-aheads add up to the same latency.
    const int upwardAhead = std::max (0, std::min ((int) std::round (MaximizerModernUpward::lookAheadSeconds * rate),
                                                   limiter.lookAhead - 1));
    modernUpward.prepare (rate, upwardAhead);
    modernLimiter.prepare (rate, limiter.lookAhead - upwardAhead);
    warmUpFrames = (int) (warmUpSeconds * rate);
    fadeStep = (float) (1 / (fadeSeconds * rate));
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
    resetChain (false);
    resetChain (true);
    isModern = target (mode) >= 0.5f;
    isSwitching = false;
    switchMix = 0;
    inputGain = linear (target (MaximizerParameter::inputGain));
    threshold = linear (target (MaximizerParameter::threshold));
    ceiling = linear (target (outputLevel));
    column.reset (MaximizerHistory::columnFrames (sampleRate));
    takeResetRequest();
}

void MaximizerKernel::resetChain (bool modern) noexcept
{
    if (modern)
    {
        modernLimiter.setCharacter (target (MaximizerParameter::character));
        modernUpward.reset (target (MaximizerParameter::upward));
        modernLimiter.reset();
    }
    else
    {
        upward.reset();
        limiter.reset();
    }
}

MaximizerKernel::ChainReading MaximizerKernel::runChain (bool modern, float& left, float& right, float amount,
                                                         float modernLift, bool runsUpward) noexcept
{
    float boost = 0.0f;
    if (modern)
    {
        modernUpward.process (left, right, modernLift);
        if (modernUpward.gain > 1)
            boost = 20 * std::log10 (modernUpward.gain);
        modernLimiter.process (left, right, ceiling, threshold);
        return { modernLimiter.gain, boost };
    }
    if (runsUpward)
    {
        const float g = upward.gain (std::max (std::abs (left), std::abs (right)), amount);
        left *= g;
        right *= g;
        boost = upward.boost;
    }
    limiter.process (left, right, ceiling, threshold);
    return { limiter.gain, boost };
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
    modernLimiter.setCharacter (target (character));
    const bool wantsModern = target (mode) >= 0.5f;
    if (wantsModern != isModern && ! isSwitching)
    {
        isSwitching = true;
        warmUpLeft = warmUpFrames;
        switchMix = 0;
        resetChain (wantsModern);
    }
    else if (wantsModern == isModern && isSwitching && switchMix == 0)
    {
        // Switched back before anything was heard.
        isSwitching = false;
    }
    const float modernLift = MaximizerModernUpward::liftFor (amount);
    const bool runsUpward = ! this->upward.isIdle (amount) || (isSwitching && ! isModern);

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

        // UPWARD and the limiter, CLASSIC or MODERN.
        ceiling += (ceilingTarget - ceiling) * smoothing;
        threshold += (thresholdTarget - threshold) * smoothing;
        ChainReading reading;
        if (isSwitching)
        {
            float newLeft = left, newRight = right;
            const auto oldReading = runChain (isModern, left, right, amount, modernLift, runsUpward);
            const auto newReading = runChain (! isModern, newLeft, newRight, amount, modernLift, runsUpward);
            if (warmUpLeft > 0)
                warmUpLeft -= 1;
            else
                switchMix = std::min (1.0f, switchMix + fadeStep);
            left += (newLeft - left) * switchMix;
            right += (newRight - right) * switchMix;
            reading.gain = oldReading.gain + (newReading.gain - oldReading.gain) * switchMix;
            reading.boost = oldReading.boost + (newReading.boost - oldReading.boost) * switchMix;
            if (switchMix == 1)
            {
                isSwitching = false;
                switchMix = 0;
                isModern = ! isModern;
            }
        }
        else
        {
            reading = runChain (isModern, left, right, amount, modernLift, runsUpward);
        }

        outputLeft[frame] = left;
        if (outputRight != nullptr)
            outputRight[frame] = right;

        lowestGain = std::min (lowestGain, reading.gain);
        boostSum += reading.boost;
        if (column.add (std::max (std::abs (left), std::abs (right)), reading.gain, reading.boost, false, finished))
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
