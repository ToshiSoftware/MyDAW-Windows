// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The shared part of MyDAW's built-in effects (MyPlugInCore on the Mac:
// MyFXParameter.swift, MyFXRendering.swift, MyFXTempo.swift,
// MyFXMeterPeaks.swift).
//
// An effect is a Kernel: its DSP, independent of any plug-in API. The
// parameter targets are set from any thread (atomics; the render thread sees
// the old or the new value) and the kernel glides to them itself. A
// parameter's address is its Audio Unit parameter address on the Mac and its
// identifier the key in the saved settings: neither may ever change.

#pragma once

#include <juce_core/juce_core.h>

#include <atomic>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace mydaw::fx
{
/** A four-character code ("MRev") as an OSType. */
constexpr juce::uint32 fourCC (const char* code)
{
    return ((juce::uint32) (unsigned char) code[0] << 24) | ((juce::uint32) (unsigned char) code[1] << 16)
         | ((juce::uint32) (unsigned char) code[2] << 8) | (juce::uint32) (unsigned char) code[3];
}

/** printf-style formatting (the Mac's String(format:)); %% for a percent sign. */
juce::String format (const char* pattern, double value);

/** One parameter of an effect. */
struct Parameter
{
    int address = 0;
    juce::String identifier;      // key in saved state; never change it
    juce::String displayName;     // label on the fader ("HPF")
    float minimum = 0.0f, maximum = 1.0f, defaultValue = 0.0f;
    juce::StringArray valueStrings;   // names of an indexed parameter's values
    std::function<juce::String (float)> display;
    std::function<std::optional<float> (const juce::String&)> parse;
    /** Replaces the plain clamp to the range (e.g. rounding to steps). */
    std::function<float (float)> customClamp;
    /** For a parameter added later: its value when saved settings do not have
        it, so old projects keep their sound. Nothing: the value stays as it is. */
    std::optional<float> valueWhenMissing;

    /** The range, and the default for a value that is not finite. */
    float clamp (float value) const;
    float plainClamp (float value) const;
    juce::String displayString (float value) const { return display ? display (value) : juce::String (value); }
    std::optional<float> valueFromString (const juce::String& text) const { return parse ? parse (text) : std::nullopt; }
};

using ParameterList = std::vector<Parameter>;

/** The number at the start of text ("12.5 ms" → 12.5, unit "ms"); nullopt
    when there is none (Float(prefix) on the Mac: "0123456789.-"). */
struct NumberAndUnit
{
    float number = 0.0f;
    juce::String unit;   // trimmed, lower case
};
std::optional<NumberAndUnit> splitNumber (const juce::String& text, bool allowPlus = false);

/** Absolute input and output peaks since they were last taken. */
struct Peaks
{
    float inputLeft = 0.0f, inputRight = 0.0f, outputLeft = 0.0f, outputRight = 0.0f;
};

/** Written on the render thread and taken by the editor's timer. */
class MeterPeaks
{
public:
    void recordInput (const float* left, const float* right, int count) noexcept { record (left, right, count, 0); }
    void recordOutput (const float* left, const float* right, int count) noexcept { record (left, right, count, 2); }
    Peaks take() noexcept;

private:
    std::atomic<float> peaks[4] { 0.0f, 0.0f, 0.0f, 0.0f };
    void record (const float* left, const float* right, int count, int slot) noexcept;
};

// Tempo -------------------------------------------------------------------------------

/** Note lengths a tempo-synced control can choose, shortest first (saved values). */
enum class NoteLength { sixtyFourth = 0, thirtySecond, sixteenth, eighth, quarter, half, oneBar, twoBars, fourBars };
constexpr int noteLengthCount = 9;
/** Normal, triplet (2/3 of the length) or dotted (1.5 times) (saved values). */
enum class NoteType { normal = 0, triplet, dotted };
constexpr int noteTypeCount = 3;

juce::String noteLengthName (NoteLength length);
juce::String noteTypeName (NoteType type);     // "Normal", "Triplet", "Dotted"
juce::String noteTypeSuffix (NoteType type);   // "", "T", "D"
double noteTypeFactor (NoteType type);
double quarterNotes (NoteLength length, double beatsPerBar);
NoteLength noteLengthFrom (float value);
NoteType noteTypeFrom (float value);
/** "1/8T" */
juce::String noteValueString (NoteLength length, NoteType type);
/** "1/8", "1/8T", "1/8 D", "1/8.", "2 bars", "1BarT"; nullopt when unknown. */
std::optional<std::pair<NoteLength, NoteType>> parseNoteValue (const juce::String& text);

/** The host's tempo for a kernel, taken at the start of each render and read
    from any thread. Without a host tempo it stays at 120 BPM in 4/4. While
    the transport moves it also holds the song position at the start of the
    current render, in quarter notes. */
class Tempo
{
public:
    static constexpr double defaultBeatsPerMinute = 120.0;

    double beatsPerMinute() const noexcept { return bpm.load (std::memory_order_relaxed); }
    double beatsPerBar() const noexcept { return barQuarters.load (std::memory_order_relaxed); }
    double beatPosition() const noexcept { return position.load (std::memory_order_relaxed); }
    bool isMoving() const noexcept { return moving.load (std::memory_order_relaxed); }
    /** Render thread only: counts renders. */
    int renderCount() const noexcept { return renders; }

    /** Render thread. 3/4 makes a bar 3 quarter notes, 6/8 makes it 3. */
    void update (double beatsPerMinute, double numerator, int denominator) noexcept;
    /** Render thread, once per render after update. */
    void updatePosition (std::optional<double> beatPosition) noexcept;

    double quarterNotes (NoteLength length, NoteType type) const noexcept;
    /** Where a cycle of length / type stands at the render's start (0 ..< 1); nullopt while stopped. */
    std::optional<double> cyclePhase (NoteLength length, NoteType type) const noexcept;
    double seconds (NoteLength length, NoteType type) const noexcept;

private:
    std::atomic<double> bpm { defaultBeatsPerMinute }, barQuarters { 4.0 }, position { 0.0 };
    std::atomic<bool> moving { false };
    int renders = 0;
};

// Smoothing (MyFXGlide.swift) -----------------------------------------------------------

/** A value that follows its target with a one-pole glide and settles on it
    exactly. Double, because a float glide stalls short of its target: near 1
    the last steps round to nothing. */
struct Glide
{
    double value = 0.0;

    /** Coefficient per sample for a time constant (0 s = at once). */
    static double coefficient (double seconds, double sampleRate) noexcept
    {
        return seconds > 0 ? 1 - std::exp (-1 / (seconds * sampleRate)) : 1.0;
    }
    void jump (double target) noexcept { value = target; }
    void step (double target, double c) noexcept
    {
        if (value == target)
            return;
        value += (target - value) * c;
        if (std::abs (target - value) < 1e-6)
            value = target;
    }
};

/** A 0 ... 1 mix that moves in equal steps (switch crossfades). */
struct Fade
{
    float value = 0.0f;

    void jump (bool isOn) noexcept { value = isOn ? 1.0f : 0.0f; }
    void step (bool isOn, float amount) noexcept
    {
        if (isOn)
        {
            if (value < 1)
                value = std::min (1.0f, value + amount);
        }
        else if (value > 0)
        {
            value = std::max (0.0f, value - amount);
        }
    }
};

// Kernel ------------------------------------------------------------------------------

/** The DSP side of an effect. prepare runs while not rendering; process on
    the render thread; the rest from any thread. */
class Kernel
{
public:
    explicit Kernel (const ParameterList& parameters);
    virtual ~Kernel() = default;

    const ParameterList& parameters() const { return parameterList; }
    const Parameter* parameter (int address) const;

    virtual void prepare (double sampleRate, int maximumFrames) = 0;
    /** Processes frames (at most the prepared maximum); output may be the
        same memory as input. outputRight nullptr: mono (inputRight == inputLeft). */
    virtual void process (const float* inputLeft, const float* inputRight, float* outputLeft, float* outputRight,
                          int frames) noexcept = 0;
    virtual double tailTime() const = 0;
    /** How many samples the output lags the input; valid after prepare. */
    virtual int latencySamples() const { return 0; }
    /** Where the processor puts the host's tempo (nullptr: nothing is synced). */
    virtual Tempo* tempo() { return nullptr; }

    /** Clears the audio state at the start of the next process. */
    void requestReset() noexcept { resetRequests.fetch_add (1); }
    /** A parameter change (clamped). */
    virtual void applyParameter (int address, float value) noexcept;
    /** The current target of a parameter. */
    float targetValue (int address) const noexcept;
    Peaks takeMeterPeaks() noexcept { return meterPeaks.take(); }

protected:
    float target (int address) const noexcept { return targetValue (address); }
    void setTarget (int address, float value) noexcept;
    /** True (once) when a reset was requested since the last call. */
    bool takeResetRequest() noexcept;

    MeterPeaks meterPeaks;

private:
    const ParameterList& parameterList;
    std::vector<int> indexOfAddress;
    std::unique_ptr<std::atomic<float>[]> targets;
    std::atomic<int> resetRequests { 0 };
    int handledResets = 0;
};

/** Copies unless the two are the same memory. */
inline void copySamples (const float* source, float* destination, int count) noexcept
{
    if (destination != source)
        std::memmove (destination, source, (size_t) count * sizeof (float));
}

inline int nextPowerOfTwo (int value)
{
    int size = 1;
    while (size < value)
        size <<= 1;
    return size;
}
} // namespace mydaw::fx
