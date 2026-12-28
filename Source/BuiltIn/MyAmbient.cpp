// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MyAmbient.h"

#include <cmath>

namespace mydaw::fx
{
// Parameters --------------------------------------------------------------------------

namespace
{
constexpr double pi = juce::MathConstants<double>::pi;
const char* const ambientTypeNames[ambientTypeCount] = { "BOOTH", "STUDIO", "WOOD", "STONE" };

ParameterList makeAmbientParameters()
{
    using namespace AmbientParameter;
    struct Spec { int address; const char* id; const char* name; float lo, hi, def; };
    const Spec specs[] = {
        { type, "type", "TYPE", 0.0f, (float) (ambientTypeCount - 1), (float) AmbientType::studio },
        { size, "size", "SIZE", 0.0f, 100.0f, 40.0f },
        { mic, "mic", "MIC", 0.0f, 100.0f, 30.0f },
        { decay, "decay", "DECAY", 50.0f, 200.0f, 100.0f },
        { tone, "tone", "TONE", -100.0f, 100.0f, 0.0f },
        { lowCut, "low_cut", "LOW CUT", 20.0f, 500.0f, 120.0f },
        { width, "width", "WIDTH", 0.0f, 100.0f, 100.0f },
        { room, "room", "ROOM", -40.0f, 0.0f, -14.0f },
        { roomOnly, "room_only", "ROOM ONLY", 0.0f, 1.0f, 0.0f },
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
        if (s.address == type)
            p.valueStrings = juce::StringArray (ambientTypeNames, ambientTypeCount);
        const int address = s.address;
        const float lo = s.lo, hi = s.hi, def = s.def;
        p.customClamp = [address, lo, hi, def] (float value)
        {
            if (! std::isfinite (value))
                return def;
            const float inRange = std::min (std::max (value, lo), hi);
            return address == type || address == roomOnly ? std::round (inRange) : inRange;
        };
        const auto clampFn = p.customClamp;
        p.display = [address, clampFn] (float value) -> juce::String
        {
            if (isOff (address, value))
                return "OFF";
            switch (address)
            {
                case type:             return ambientTypeNames[(int) clampFn (value)];
                case size: case mic:   return format ("%.0f", value);
                case decay: case width: return format ("%.0f%%", value);
                case tone:             return std::abs (value) < 0.5f ? juce::String ("0") : format ("%+.0f", value);
                case lowCut:           return format ("%.0f Hz", value);
                case room:             return format ("%.1f dB", value);
                default:               return value >= 0.5f ? "On" : "Off";
            }
        };
        p.parse = [address, lo, hi, clampFn] (const juce::String& string) -> std::optional<float>
        {
            const auto trimmed = string.trim().toLowerCase();
            if (address == type)
                for (int i = 0; i < ambientTypeCount; ++i)
                    if (trimmed.equalsIgnoreCase (ambientTypeNames[i]))
                        return (float) i;
            if (trimmed == "off") return lo;
            if (trimmed == "on") return hi;
            const auto n = splitNumber (trimmed, true);
            return n.has_value() ? std::optional<float> (clampFn (n->number)) : std::nullopt;
        };
        list.push_back (p);
    }
    return list;
}

// The room's fixed tables --------------------------------------------------------------

/** Steps a reflection's place is drawn from. Within a single step they would
    be too even, which thins the sound below one over the step. */
constexpr double spread = 2.5;

struct RoomTables
{
    static constexpr int entries = ambientTypeCount * 2 * AmbientRoom::maximumTaps;
    std::array<double, entries> places, levels;   // 0...1 within a step, -1...1: left then right, for each type
    /** How far two reflections add up (1) or are independent (0), by the time
        between them in steps of 10 us, up to 10 ms. */
    std::array<double, 1001> overlap;

    RoomTables()
    {
        fill (places, 11);
        fill (levels, 5023);
        for (auto& level : levels)
            level = level * 2 - 1;
        for (size_t step = 0; step < overlap.size(); ++step)
        {
            double sum = 0;
            for (int index = 0; index < 400; ++index)
                sum += std::cos (2 * pi * 200 * std::pow (30.0, ((double) index + 0.5) / 400) * (double) step * 1e-5);
            overlap[step] = sum / 400;
        }
    }
    static void fill (std::array<double, entries>& values, juce::uint32 seed)
    {
        juce::uint32 state = seed;
        for (auto& value : values)
        {
            for (int i = 0; i < 3; ++i)
                state = state * 1664525u + 1013904223u;
            value = (double) (state >> 8) / (double) (1 << 24);
        }
    }
};

const RoomTables& tables()
{
    static const RoomTables t;
    return t;
}

/** Mean over 200 Hz to 6 kHz (equal steps of pitch), where most sources lie. */
template <typename Value>
double mean (Value&& value) noexcept
{
    double sum = 0;
    for (int step = 0; step < 12; ++step)
        sum += value (200 * std::pow (30.0, ((double) step + 0.5) / 12));
    return sum / 12;
}

constexpr double ambientChangeSeconds = 0.04;
constexpr double ambientGlideSeconds = 0.02;
constexpr double ambientFadeSeconds = 0.01;
/** Input below this (-180 dB) counts as silence. */
constexpr float ambientSilence = 1e-9f;

/** Mixes the lines without changing their energy. */
inline void hadamard (std::array<float, AmbientRoom::lines>& v) noexcept
{
    for (int pass = 0; pass < 3; ++pass)
    {
        std::array<float, AmbientRoom::lines> r;
        for (size_t i = 0; i < 4; ++i)
        {
            r[i] = v[2 * i] + v[2 * i + 1];
            r[i + 4] = v[2 * i] - v[2 * i + 1];
        }
        v = r;
    }
    for (auto& x : v)
        x *= 0.35355339f;
}

inline void flushTiny (float& x) noexcept
{
    if (x < 1e-20f && x > -1e-20f)
        x = 0.0f;
}
} // namespace

const ParameterList& AmbientParameter::list()
{
    static const ParameterList parameters = makeAmbientParameters();
    return parameters;
}

AmbientCharacter AmbientCharacter::of (AmbientType type)
{
    switch (type)
    {
        case AmbientType::booth: return { 16, -15, 1, { 6000, 4000, 2800 }, 0.45, 0.35, 0.6 };
        case AmbientType::wood:  return { 24, -9, 1.2, { 7000, 5000, 3500 }, 1.35, 0.35, 1.1 };
        case AmbientType::stone: return { 24, -5, 1, { 16000, 13000, 10000 }, 2.1, 0.7, 1.35 };
        case AmbientType::studio: break;
    }
    return { 24, -10, 1, { 10000, 7500, 5500 }, 1, 0.5, 1 };
}

// Room ------------------------------------------------------------------------------------

const std::array<double, AmbientRoom::lines> AmbientRoom::lineSeconds { 0.0131, 0.0163, 0.0197, 0.0223,
                                                                        0.0269, 0.0299, 0.0337, 0.0371 };

double AmbientRoom::lineScale (double size) noexcept { return std::pow (5.0, size - 0.5); }
void AmbientRoom::prepareTables() { tables(); }

AmbientRoom::AmbientRoom (const Settings& s, double rate) noexcept
    : settings (s), character (AmbientCharacter::of (s.type)), sampleRate (rate)
{
    // SIZE: walls about 2 x 2.5 m to 12 x 18 m. A close microphone hears the
    // first reflection late after the source, a distant one soon after it and
    // the rest closer together.
    first = std::max (earliest, 3 * std::pow (4.0, s.size) * (1.3 - 0.6 * s.mic) / 1000);
    last = 15 * std::pow (80.0 / 15, s.size) / 1000;
    reverbTime = 0.12 * std::pow (5.0, s.size) * character.tailLength * s.decay;
    tailShare = std::min (0.75, (0.15 + 0.4 * s.mic) * character.tailShare);
    skew = character.skew * (0.9 + 0.3 * s.mic);

    const std::array<double, 3> weights { std::sqrt (weight (0)), std::sqrt (weight (1)), std::sqrt (weight (2)) };
    const double left = reflectedEnergy (0, weights), right = reflectedEnergy (1, weights);
    scaleLeft = std::sqrt ((1 - tailShare) / left);
    scaleRight = std::sqrt ((1 - tailShare) / right);
    tailFeed = std::sqrt (tailShare / (1 - tailShare) / tailEnergy());
}

AmbientTap AmbientRoom::tap (int side, int index) const noexcept
{
    const auto entry = (size_t) (((int) settings.type * 2 + side) * maximumTaps + index);
    double position = ((double) index + 0.5 + spread * (tables().places[entry] - 0.5)) / (double) character.taps;
    // Folded back at the ends.
    position = std::abs (position);
    if (position > 1)
        position = 2 - position;
    // The first few come from the near side, then the sides mix.
    const bool isNear = index < 3 || index % 2 == 0;
    const double decibels = character.slope * position + 2 * tables().levels[entry] - (isNear ? 0 : 2);
    return { first + (last - first) * std::pow (position, skew),
             std::pow (10.0, decibels / 20) * (side == 0 ? scaleLeft : scaleRight),
             isNear, std::min (2, (int) (position * 3)) };
}

/** One-pole coefficient of a third's low-pass. */
double AmbientRoom::coefficient (int band) const noexcept
{
    const double cutoff = character.cutoffs[(size_t) band] * std::pow (2.0, 1.5 * settings.tone);
    return 1 - std::exp (-2 * pi * std::min (cutoff, sampleRate * 0.45) / sampleRate);
}

int AmbientRoom::lineDelay (int line) const noexcept
{
    return (int) std::round (lineSeconds[(size_t) line] * lineScale (settings.size) * sampleRate);
}

/** RT at low frequencies, a shorter time in the treble. */
AmbientRoom::Loop AmbientRoom::loop (int line) const noexcept
{
    const double passes = (double) lineDelay (line) / sampleRate / reverbTime;
    const double ratio = std::min (std::max (character.trebleRatio * std::pow (2.0, 0.7 * settings.tone), 0.15), 0.95);
    const double gain = std::pow (10.0, -3 * passes);
    const double treble = std::pow (10.0, -3 * passes / ratio);
    return { gain, (gain - treble) / (gain + treble) };
}

double AmbientRoom::onePolePower (double pole, double frequency) const noexcept
{
    return (1 - pole) * (1 - pole) / (1 - 2 * pole * std::cos (2 * pi * frequency / sampleRate) + pole * pole);
}

double AmbientRoom::weight (int band) const noexcept
{
    const double pole = 1 - coefficient (band);
    return mean ([&] (double frequency) { return onePolePower (pole, frequency); });
}

/** The energy of one side's reflections together, over the same range as
    mean. Close ones add up, so counting each alone is up to 3 dB off. */
double AmbientRoom::reflectedEnergy (int side, const std::array<double, 3>& weights) const noexcept
{
    std::array<double, maximumTaps> levels {}, times {};
    double energy = 0;
    for (int index = 0; index < character.taps; ++index)
    {
        const auto t = tap (side, index);
        const double one = t.gain * weights[(size_t) t.band];
        levels[(size_t) index] = one;
        times[(size_t) index] = t.time;
        energy += one * one;
        for (int other = 0; other < index; ++other)
        {
            const int step = (int) (std::abs (t.time - times[(size_t) other]) * 1e5);
            if (step <= 1000)
                energy += 2 * one * levels[(size_t) other] * tables().overlap[(size_t) step];
        }
    }
    return energy;
}

/** The tail's energy for one unit fed to each side. */
double AmbientRoom::tailEnergy() const noexcept
{
    std::array<Loop, lines> loops;
    for (int line = 0; line < lines; ++line)
        loops[(size_t) line] = loop (line);
    return mean ([&] (double frequency)
    {
        double kept = 0;
        for (const auto& l : loops)
            kept += l.gain * l.gain * onePolePower (l.pole, frequency);
        kept /= (double) lines;
        return kept / (1 - kept);
    });
}

std::pair<double, double> AmbientRoom::floorPlan (double size) noexcept
{
    return { 2 * std::pow (6.0, size), 2.5 * std::pow (7.2, size) };
}

double AmbientRoom::tailLevel (double seconds) const noexcept
{
    const double step = (last - first) / (double) character.taps;
    const double density = tailShare * std::log (1e6) / reverbTime * step;
    return 10 * std::log10 (density) - 60 * (seconds - first) / reverbTime;
}

// Kernel ------------------------------------------------------------------------------

AmbientKernel::AmbientKernel() : Kernel (AmbientParameter::list()), room ({}, 48000.0)
{
    AmbientRoom::prepareTables();
    feed.jump (true);
}

void AmbientKernel::Ring::prepare (int frames)
{
    int size = 1;
    while (size < frames + 2 * chunkSize)
        size <<= 1;
    mask = size - 1;
    memory.assign ((size_t) (size + chunkSize), 0.0f);
}

AmbientRoom::Settings AmbientKernel::roomSettings() const noexcept
{
    namespace P = AmbientParameter;
    AmbientRoom::Settings s;
    s.type = (AmbientType) juce::jlimit (0, ambientTypeCount - 1, (int) target (P::type));
    s.size = (double) target (P::size) / 100;
    s.mic = (double) target (P::mic) / 100;
    s.decay = (double) target (P::decay) / 100;
    s.tone = (double) target (P::tone) / 100;
    return s;
}

double AmbientKernel::tailTime() const
{
    const AmbientRoom r (roomSettings(), sampleRate);
    return r.last + r.reverbTime;
}

void AmbientKernel::prepare (double rate, int)
{
    sampleRate = rate;
    for (auto& ring : inputRings)
        ring.prepare ((int) (AmbientRoom::latest * rate));
    for (size_t line = 0; line < lineRings.size(); ++line)
        lineRings[line].prepare ((int) (AmbientRoom::lineSeconds[line] * AmbientRoom::lineScale (1) * rate) + 1);
    constexpr double milliseconds[] = { 0.77, 2.35, 0.93, 2.11 };
    for (size_t i = 0; i < diffusers.size(); ++i)
        diffusers[i].prepare ((int) std::round (milliseconds[i] / 1000 * rate));
    fadeLength = std::max (1, (int) (ambientChangeSeconds * rate));
    smoothing = Glide::coefficient (ambientGlideSeconds, rate);
    chunkSmoothing = Glide::coefficient (ambientGlideSeconds, rate / (double) chunkSize);
    fadeStep = (float) (1 / (ambientFadeSeconds * rate));
    isPrepared = true;
    reset();
}

/** Empties the room and jumps every smoothed value to its target. */
void AmbientKernel::reset()
{
    clearRoom();
    fadeLeft = 0;
    take (AmbientRoom (roomSettings(), sampleRate));
    lowCut.jump (lowCutTarget());
    level.jump (levelTarget());
    width.jump ((double) target (AmbientParameter::width) / 100);
    roomOnly.jump (target (AmbientParameter::roomOnly) >= 0.5f);
    feed.jump (true);
    takeResetRequest();
}

void AmbientKernel::clearRoom() noexcept
{
    for (auto& ring : inputRings)
        ring.clear();
    for (auto& ring : lineRings)
        ring.clear();
    for (auto& diffuser : diffusers)
        diffuser.clear();
    lowCuts = {};
    std::fill (&bandStates[0][0], &bandStates[0][0] + 6, 0.0f);
    lineStates.fill (0.0f);
    silentFrames = 0;
    isEmpty = true;
}

/** Makes newRoom the current set. */
void AmbientKernel::take (const AmbientRoom& newRoom) noexcept
{
    room = newRoom;
    currentSet = 1 - currentSet;
    auto& set = sets[(size_t) currentSet];
    set.count = room.character.taps;
    for (int side = 0; side < 2; ++side)
        for (int index = 0; index < set.count; ++index)
        {
            const auto t = room.tap (side, index);
            set.taps[(size_t) side][(size_t) index] = { (int) std::ceil (t.time * sampleRate), (float) t.gain, t.isNear, t.band };
        }
    for (int band = 0; band < 3; ++band)
        bandCoefficients[(size_t) band] = (float) room.coefficient (band);
    for (int line = 0; line < AmbientRoom::lines; ++line)
    {
        const auto l = room.loop (line);
        set.lineDelays[(size_t) line] = room.lineDelay (line);
        set.lineGains[(size_t) line] = (float) l.gain;
        poles[(size_t) line] = (float) l.pole;
    }
    set.tailFeed = (float) room.tailFeed;
}

double AmbientKernel::levelTarget() const noexcept
{
    const float value = target (AmbientParameter::room);
    return AmbientParameter::isOff (AmbientParameter::room, value) ? 0.0 : std::pow (10.0, (double) value / 20);
}

/** Off, only what cannot be heard is cut. */
double AmbientKernel::lowCutTarget() const noexcept
{
    const float value = target (AmbientParameter::lowCut);
    return AmbientParameter::isOff (AmbientParameter::lowCut, value) ? 4.0 : (double) value;
}

void AmbientKernel::process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                             int frameCount) noexcept
{
    if (! isPrepared || frameCount <= 0)
        return;
    if (takeResetRequest())
        reset();
    // Before processing: output may be the same memory as input.
    meterPeaks.recordInput (inputLeft, inputRight, frameCount);
    for (int start = 0; start < frameCount; start += chunkSize)
        processChunk (inputLeft + start, inputRight + start, outputLeft + start,
                      outputRight != nullptr ? outputRight + start : nullptr, std::min (chunkSize, frameCount - start));
    meterPeaks.recordOutput (outputLeft, outputRight != nullptr ? outputRight : outputLeft, frameCount);
}

void AmbientKernel::processChunk (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                                  int count) noexcept
{
    const double wantedLevel = levelTarget();
    const double wantedWidth = (double) target (AmbientParameter::width) / 100;
    const bool isRoomOnly = target (AmbientParameter::roomOnly) >= 0.5f;

    bool isSilent = true;
    for (int i = 0; i < count && isSilent; ++i)
        isSilent = ! (std::abs (inputLeft[i]) > ambientSilence || std::abs (inputRight[i]) > ambientSilence);
    silentFrames = isSilent ? silentFrames + count : 0;

    // ROOM off: the room is not needed.
    const bool isUnheard = level.value == 0 && wantedLevel == 0;
    if (isUnheard)
    {
        if (! isEmpty)
            clearRoom();
        feed.jump (false);
    }
    const bool hasRoom = ! isUnheard && ! (isEmpty && isSilent);
    if (hasRoom)
    {
        renderRoom (inputLeft, inputRight, count);
        // 120 dB below its start: gone.
        if ((double) silentFrames > (room.last + 2 * room.reverbTime + 0.1) * sampleRate)
            clearRoom();
    }
    else if (fadeLeft > 0 || room.settings != roomSettings())
    {
        // Nothing rings: change at once.
        fadeLeft = 0;
        take (AmbientRoom (roomSettings(), sampleRate));
    }

    for (int i = 0; i < count; ++i)
    {
        float outLeft = inputLeft[i];
        float outRight = inputRight[i];
        level.step (wantedLevel, smoothing);
        width.step (wantedWidth, smoothing);
        roomOnly.step (isRoomOnly, fadeStep);
        if (roomOnly.value > 0)
        {
            outLeft *= 1 - roomOnly.value;
            outRight *= 1 - roomOnly.value;
        }
        if (hasRoom)
        {
            const float gain = (float) level.value;
            const float mid = 0.5f * (wet[0][i] + wet[1][i]);
            const float side = 0.5f * (wet[0][i] - wet[1][i]) * (float) width.value;
            outLeft += (mid + side) * gain;
            outRight += (mid - side) * gain;
        }
        outputLeft[i] = outLeft;
        if (outputRight != nullptr)
            outputRight[i] = outRight;
    }
}

void AmbientKernel::renderRoom (const float* inputLeft, const float* inputRight, int count) noexcept
{
    isEmpty = false;
    // The latest settings are taken up when the last change has faded.
    if (fadeLeft == 0)
    {
        const auto wanted = roomSettings();
        if (wanted != room.settings)
        {
            take (AmbientRoom (wanted, sampleRate));
            fadeLeft = fadeLength;
        }
    }
    lowCut.step (lowCutTarget(), chunkSmoothing);
    const double g = std::tan (pi * lowCut.value / sampleRate);
    const double scale = 1 / (1 + 1.4142135623730951 * g + g * g);
    for (int i = 0; i < count; ++i)
    {
        feed.step (true, fadeStep);
        inputRings[0].write (lowCuts[0].process (inputLeft[i] * feed.value, g, scale), time + i);
        inputRings[1].write (lowCuts[1].process (inputRight[i] * feed.value, g, scale), time + i);
    }

    auto& now = sets[(size_t) currentSet];
    auto& before = sets[(size_t) (1 - currentSet)];
    readSet (now, count);
    if (fadeLeft > 0)
        readSet (before, count);

    const float fadeScale = 1 / (float) fadeLength;
    Lanes open;
    for (size_t line = 0; line < open.size(); ++line)
        open[line] = 1 - poles[line];

    for (int i = 0; i < count; ++i)
    {
        // The old set's share.
        const float old = fadeLeft > 0 ? (float) fadeLeft * fadeScale : 0.0f;
        float early[2];
        for (int side = 0; side < 2; ++side)
        {
            float sum = 0;
            for (int band = 0; band < 3; ++band)
            {
                float x = now.sums[side][band][i];
                if (old > 0)
                    x += (before.sums[side][band][i] - x) * old;
                float& state = bandStates[side][band];
                state += (x - state) * bandCoefficients[(size_t) band];
                sum += state;
            }
            early[side] = diffusers[(size_t) (2 * side + 1)].process (diffusers[(size_t) (2 * side)].process (sum));
        }
        float tailFeed = now.tailFeed;
        for (size_t line = 0; line < lineStates.size(); ++line)
        {
            float x = now.reads[i][line];
            if (old > 0)
                x += (before.reads[i][line] - x) * old;
            lineStates[line] = x * open[line] + lineStates[line] * poles[line];
        }
        if (old > 0)
        {
            tailFeed += (before.tailFeed - tailFeed) * old;
            fadeLeft -= 1;
        }

        // Even lines left, odd lines right, with alternating signs.
        Lanes tail = lineStates;
        wet[0][i] = early[0] + (tail[0] - tail[2] + tail[4] - tail[6]);
        wet[1][i] = early[1] + (tail[1] - tail[3] + tail[5] - tail[7]);
        const float fed[2] = { 0.5f * tailFeed * early[0], 0.5f * tailFeed * early[1] };
        hadamard (tail);
        for (size_t line = 0; line < tail.size(); ++line)
            lineRings[line].write (tail[line] + fed[line & 1], time + i);
    }
    time = (time + count) & 0x3fffffff;

    for (auto& filter : lowCuts)
        filter.flush();
    for (auto& side : bandStates)
        for (auto& state : side)
            flushTiny (state);
    for (auto& state : lineStates)
        flushTiny (state);
}

/** Adds up a set's reflections by side and band, and reads its lines. */
void AmbientKernel::readSet (TapSet& set, int count) noexcept
{
    std::fill (&set.sums[0][0][0], &set.sums[0][0][0] + 6 * chunkSize, 0.0f);
    for (int side = 0; side < 2; ++side)
        for (int index = 0; index < set.count; ++index)
        {
            const auto& slot = set.taps[(size_t) side][(size_t) index];
            const float* source = inputRings[(size_t) (slot.isNear ? side : 1 - side)].read (time, slot.delay);
            float* sum = set.sums[side][slot.band];
            const float gain = slot.gain;
            for (int i = 0; i < count; ++i)
                sum[i] += gain * source[i];
        }
    for (size_t line = 0; line < lineRings.size(); ++line)
    {
        const float* source = lineRings[line].read (time, set.lineDelays[line]);
        const float gain = set.lineGains[line];
        for (int i = 0; i < count; ++i)
            set.reads[i][line] = gain * source[i];
    }
}
} // namespace mydaw::fx
