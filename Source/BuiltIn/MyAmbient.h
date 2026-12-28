// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyAmbient (AmbientKernel.swift, AmbientRoom.swift, AmbientParameter.swift):
//
//     input ─┬──────────────────────────────────────────────────── + ─ output
//            └─ LOW CUT ─ early reflections ─ diffusers ─┬─ + ─ WIDTH ─ ROOM ─┘
//                                                        └─ tail ─┘
//
// The dry sound is never touched and nothing is delayed (no latency). The room
// is an AmbientRoom: up to 24 taps for each output in three groups, each with
// a wall's low-pass; two short all-pass diffusers for each side; and an 8-line
// feedback delay network fed by the diffused reflections. A changed setting
// crossfades every tap and delay line from the old place to the new one
// (40 ms): no clicks, no bent pitch. With ROOM off, or after the room has died
// away in silence, nothing is computed.

#pragma once

#include "MyFX.h"

#include <array>

namespace mydaw::fx
{
/** The kinds of room. The value is saved in projects. */
enum class AmbientType : int { booth = 0, studio = 1, wood = 2, stone = 3 };
constexpr int ambientTypeCount = 4;

namespace AmbientParameter
{
enum : int { type = 0, size = 1, mic = 2, decay = 10, tone = 11, lowCut = 12, width = 13, room = 20, roomOnly = 21 };
const ParameterList& list();
/** ROOM and LOW CUT are off at the bottom of their ranges. */
inline bool isOff (int address, float value)
{
    return (address == room && value <= -40.0f) || (address == lowCut && value <= 20.0f);
}
} // namespace AmbientParameter

/** What sets one kind of room apart. */
struct AmbientCharacter
{
    int taps;                       // early reflections for each output
    double slope;                   // level of the last reflection against the first, dB
    double skew;                    // above 1 they crowd toward the start
    std::array<double, 3> cutoffs;  // low-passes of the first, middle and last third
    double tailLength, trebleRatio, tailShare;
    static AmbientCharacter of (AmbientType type);
};

/** One early reflection on one output. */
struct AmbientTap
{
    double time;    // seconds after the dry sound
    double gain;
    bool isNear;    // from the input on the same side, or the opposite one
    int band;       // which third, for the wall's low-pass
};

/** A room worked out from the settings: the kernel plays it and the editor
    draws it. Plain numbers only, so the audio thread can make one.

    Against comb filtering the reflections are many and weak, at irregular
    times that differ between left and right, and never within 3 ms of the dry
    sound. They all have the same sign, as from real walls. */
class AmbientRoom
{
public:
    struct Settings
    {
        AmbientType type = AmbientType::studio;
        double size = 0.4, mic = 0.3, decay = 1.0, tone = 0.0;   // 0...1, 0...1, factor, -1...1
        bool operator== (const Settings& o) const noexcept
        {
            return type == o.type && size == o.size && mic == o.mic && decay == o.decay && tone == o.tone;
        }
        bool operator!= (const Settings& o) const noexcept { return ! (*this == o); }
    };

    static constexpr int maximumTaps = 24;
    static constexpr int lines = 8;
    static constexpr double earliest = 0.003;
    static constexpr double latest = 0.085;   // longest reflection of any setting, for the memory
    static const std::array<double, lines> lineSeconds;   // at SIZE 50
    static double lineScale (double size) noexcept;
    /** Makes the fixed tables, so the audio thread never has to. */
    static void prepareTables();

    AmbientRoom (const Settings& settings, double sampleRate) noexcept;

    Settings settings;
    AmbientCharacter character;
    double sampleRate;
    double first, last;     // the reflections, seconds
    double reverbTime;      // seconds for the tail to fall 60 dB
    double tailShare;       // the tail's part of the energy
    double tailFeed = 0.0;  // what feeds the tail, from the early reflections as heard

    AmbientTap tap (int side, int index) const noexcept;
    double coefficient (int band) const noexcept;
    int lineDelay (int line) const noexcept;
    struct Loop { double gain, pole; };
    Loop loop (int line) const noexcept;

    // For the editor.
    /** Width and depth of the floor in metres, roughly. */
    static std::pair<double, double> floorPlan (double size) noexcept;
    /** The tail's level that long after the dry sound, in dB, as the energy in
        one step between reflections (to draw beside them). */
    double tailLevel (double seconds) const noexcept;

private:
    double skew;
    double scaleLeft = 1.0, scaleRight = 1.0;   // make each side's reflections carry 1 - tailShare
    double weight (int band) const noexcept;
    double reflectedEnergy (int side, const std::array<double, 3>& weights) const noexcept;
    double tailEnergy() const noexcept;
    double onePolePower (double pole, double frequency) const noexcept;
};

class AmbientKernel : public Kernel
{
public:
    static constexpr int chunkSize = 32;

    AmbientKernel();
    void prepare (double sampleRate, int maximumFrames) override;
    void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                  int frames) noexcept override;
    /** The last reflection and the tail's fall by 60 dB. */
    double tailTime() const override;

    /** The room's settings as the parameters stand. */
    AmbientRoom::Settings roomSettings() const noexcept;
    void reset();
    /** Whether the room's memory is empty (tests). */
    bool isRoomEmpty() const noexcept { return isEmpty; }

private:
    using Lanes = std::array<float, AmbientRoom::lines>;

    /** A ring whose first chunk is repeated after its end, so a chunk can
        always be read in one piece. */
    struct Ring
    {
        std::vector<float> memory { 0.0f };
        int mask = 0;
        void prepare (int frames);
        void clear() noexcept { std::fill (memory.begin(), memory.end(), 0.0f); }
        void write (float value, int position) noexcept
        {
            const int index = position & mask;
            memory[(size_t) index] = value;
            if (index < chunkSize)
                memory[(size_t) (mask + 1 + index)] = value;
        }
        const float* read (int position, int delay) const noexcept { return memory.data() + ((position - delay) & mask); }
    };
    /** Smears each reflection over a few ms, as an uneven wall does. */
    struct Diffuser
    {
        std::vector<float> memory { 0.0f };
        size_t index = 0;
        void prepare (int frames) { memory.assign ((size_t) std::max (1, frames), 0.0f); index = 0; }
        void clear() noexcept { std::fill (memory.begin(), memory.end(), 0.0f); }
        float process (float input) noexcept
        {
            constexpr float gain = 0.5f;
            const float delayed = memory[index];
            const float fed = input + gain * delayed;
            memory[index] = fed;
            index = index + 1 == memory.size() ? 0 : index + 1;
            return delayed - gain * fed;
        }
    };
    /** 2nd-order Butterworth high-pass (TPT state variable filter). */
    struct LowCut
    {
        double state1 = 0, state2 = 0;
        float process (float input, double g, double scale) noexcept
        {
            const double high = ((double) input - (1.4142135623730951 + g) * state1 - state2) * scale;
            const double band = g * high + state1;
            state1 = g * high + band;
            const double low = g * band + state2;
            state2 = g * band + low;
            return (float) high;
        }
        void flush() noexcept
        {
            if (std::abs (state1) < 1e-20) state1 = 0;
            if (std::abs (state2) < 1e-20) state2 = 0;
        }
    };
    /** One of the two rooms of a crossfade: the one now, the one before. */
    struct TapSet
    {
        int count = 0;
        struct Slot { int delay = 0; float gain = 0; bool isNear = true; int band = 0; };
        std::array<std::array<Slot, AmbientRoom::maximumTaps>, 2> taps;
        std::array<int, AmbientRoom::lines> lineDelays {};
        Lanes lineGains {};
        float tailFeed = 0;
        // What the chunk being computed reads through it.
        float sums[2][3][chunkSize] {};
        Lanes reads[chunkSize] {};
    };

    double sampleRate = 48000.0;
    bool isPrepared = false;
    std::array<TapSet, 2> sets;
    int currentSet = 0, fadeLeft = 0, fadeLength = 1;
    AmbientRoom room;
    float wet[2][chunkSize] {};
    std::array<Ring, 2> inputRings;
    std::array<Ring, AmbientRoom::lines> lineRings;
    int time = 0;
    std::array<float, 3> bandCoefficients {};
    float bandStates[2][3] {};
    Lanes poles {}, lineStates {};
    std::array<Diffuser, 4> diffusers;
    std::array<LowCut, 2> lowCuts;
    Glide lowCut, level, width;
    Fade roomOnly;
    /** Lets the input into a room that was switched off: begun in the middle
        of a sound, every reflection would start with a click. */
    Fade feed;
    double smoothing = 0, chunkSmoothing = 0;
    float fadeStep = 0;
    juce::int64 silentFrames = 0;
    bool isEmpty = true;   // all room memory is zero and stays so until there is input

    void clearRoom() noexcept;
    void take (const AmbientRoom& newRoom) noexcept;
    double levelTarget() const noexcept;
    double lowCutTarget() const noexcept;
    void processChunk (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight, int count) noexcept;
    void renderRoom (const float* inputLeft, const float* inputRight, int count) noexcept;
    void readSet (TapSet& set, int count) noexcept;
};
} // namespace mydaw::fx
