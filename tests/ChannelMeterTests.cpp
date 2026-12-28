// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the channel meter's measuring (ChannelMeterAnalyzer): the levels of
// known signals, the loudness gate, the spectrum, the holds and the ring
// between the audio thread and the meter.

#include "../Source/Audio/ChannelMeterAnalyzer.h"

#include <iostream>

namespace
{
using namespace mydaw;

int failures = 0;

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

void near (double value, double wanted, double tolerance, const juce::String& what)
{
    check (std::abs (value - wanted) <= tolerance, what + ": " + juce::String (value, 3) + ", expected " + juce::String (wanted, 3));
}

/** A sine fed to the analyzer 30 times a second, as the engine and the thread do. */
struct Signal
{
    double sampleRate, time = 1.0, phase = 0.0;
    ChannelMeterCapture input, output;
    ChannelMeterAnalyzer analyzer { input, output };
    ChannelMeterReading reading;

    explicit Signal (double rate) : sampleRate (rate) { analyzer.restart (rate); analyzer.measure (time); }

    /** The input gets the sine 6 dB louder than the output; the output's right side `right` times the left. */
    void play (double frequency, double decibels, double seconds, double right = 1.0)
    {
        const int frames = (int) (sampleRate / 30.0);
        const double gain = std::pow (10.0, decibels / 20.0);
        std::vector<float> l ((size_t) frames), r (l), l2 (l);
        for (int step = 0; step < (int) std::lround (seconds * 30.0); ++step)
        {
            for (size_t i = 0; i < l.size(); ++i)
            {
                const double s = gain * std::sin (phase);
                phase = std::fmod (phase + juce::MathConstants<double>::twoPi * frequency / sampleRate, juce::MathConstants<double>::twoPi);
                l[i] = (float) s;
                r[i] = (float) (s * right);
                l2[i] = (float) (s * 2.0);
            }
            input.write (l2.data(), l2.data(), frames);
            output.write (l.data(), r.data(), frames);
            step30();
        }
    }

    /** The device stopped: nothing arrives. */
    void wait (double seconds)
    {
        for (int step = 0; step < (int) std::lround (seconds * 30.0); ++step)
            step30();
    }

    void step30()
    {
        time += 1.0 / 30.0;
        analyzer.measure (time);
        analyzer.takeReading (reading);
    }

    double spectrumAt (double frequency) const { return valueAt (reading.spectrum, frequency); }
    double holdAt (double frequency) const { return valueAt (reading.holds, frequency); }
    static double valueAt (const std::vector<double>& values, double frequency)
    {
        const double fraction = std::log (frequency / 20.0) / std::log (1000.0);
        return values[(size_t) std::lround (fraction * (double) (values.size() - 1))];
    }
};

void levels (double sampleRate)
{
    const auto at = " at " + juce::String (sampleRate) + " Hz";
    Signal s (sampleRate);
    s.play (997.0, -18.0, 5.0);
    const auto& out = s.reading.output;
    near (out.peak.left, -18.0, 0.05, "peak" + at);
    near (out.peakMax, -18.0, 0.05, "peak maximum" + at);
    near (out.rms.right, -21.01, 0.05, "RMS" + at);
    near (out.vu.left, 0.0, 0.1, "VU" + at);
    // Both sides of a sine at 1 kHz read its peak level in LUFS.
    near (out.momentary, -18.0, 0.1, "momentary" + at);
    near (out.shortTerm, -18.0, 0.1, "short-term" + at);
    near (out.integrated, -18.0, 0.1, "integrated" + at);
    near (s.reading.input.peak.left, -11.98, 0.05, "the input is measured apart" + at);

    // One side only: the other stays dark, loudness 3 dB lower.
    Signal one (sampleRate);
    one.play (997.0, -18.0, 2.0, 0.0);
    check (one.reading.output.peak.right <= ChannelLevels::floor && one.reading.output.rms.right <= ChannelLevels::floor, "silent side" + at);
    near (one.reading.output.momentary, -21.01, 0.1, "one side's loudness" + at);

    // Stopped: the bars fall, the maximum stays until it is reset.
    s.wait (6.0);
    check (s.reading.output.peak.left < -100.0 && s.reading.output.rms.left < -100.0, "the meters fall when nothing arrives" + at);
    near (s.reading.output.peakMax, -18.0, 0.05, "the maximum stays" + at);
    s.analyzer.resetOutput();
    s.step30();
    check (s.reading.output.peakMax < -90.0 && s.reading.input.peakMax > -13.0, "reset clears one column" + at);
}

/** A sine reads its own level anywhere on the axis. */
void spectrum (double sampleRate)
{
    for (const double f : { 31.5, 63.0, 100.0, 440.0, 1000.0, 1700.0, 3000.0, 8000.0, 15000.0 })
    {
        Signal s (sampleRate);
        s.play (f, -20.0, 1.0);
        const auto what = juce::String (f) + " Hz of " + juce::String (sampleRate);
        near (s.spectrumAt (f), -20.0, 0.5, "spectrum " + what);
        check (f > 9000.0 || s.spectrumAt (f * 2.0) < -70.0, "nothing an octave above " + what + ": " + juce::String (s.spectrumAt (f * 2.0)));
        check (f < 45.0 || s.spectrumAt (f / 2.0) < -70.0, "nothing an octave below " + what + ": " + juce::String (s.spectrumAt (f / 2.0)));
    }
    // Sides in opposite phase do not cancel.
    Signal s (sampleRate);
    s.play (1000.0, -20.0, 1.0, -1.0);
    near (s.spectrumAt (1000.0), -20.0, 0.5, "opposite phase");
}

void holds()
{
    Signal s (48000.0);
    s.play (1000.0, -20.0, 1.0);
    s.wait (2.0);
    check (s.spectrumAt (1000.0) < -60.0, "the curve falls");
    near (s.holdAt (1000.0), -20.0, 0.5, "the peak curve stays 3 seconds");
    s.wait (6.0);
    check (s.holdAt (1000.0) < -40.0, "then it falls");
    s.analyzer.setHoldsForever (true);
    s.play (1000.0, -20.0, 1.0);
    s.wait (12.0);
    near (s.holdAt (1000.0), -20.0, 0.5, "forever");
    s.analyzer.resetHolds();
    s.step30();
    check (s.holdAt (1000.0) < -60.0, "a click resets it");
    s.analyzer.setSource (ChannelMeterSource::input);
    s.play (1000.0, -20.0, 1.0);
    near (s.spectrumAt (1000.0), -13.98, 0.5, "the graph shows the input");
}

/** EBU Tech 3341, test 3: the quiet parts are gated out. */
void gate()
{
    Signal s (48000.0);
    s.play (1000.0, -36.0, 10.0);
    s.play (1000.0, -23.0, 60.0);
    s.play (1000.0, -36.0, 10.0);
    near (s.reading.output.integrated, -23.0, 0.15, "gated loudness");
}

void ring()
{
    ChannelMeterCapture c;
    std::vector<float> l (1000), r (1000), outLeft, outRight;
    std::int64_t position = 0;
    float next = 0.0f;
    auto write = [&]
    {
        for (size_t i = 0; i < l.size(); ++i)
        {
            l[i] = next;
            r[i] = -next;
            next += 1.0f;
        }
        c.write (l.data(), r.data(), 1000);
    };
    write();
    write();
    c.read (position, outLeft, outRight);
    check (outLeft.size() == 2000 && outLeft[1999] == 1999.0f && outRight[7] == -7.0f && position == 2000, "ring: all frames in order");
    c.read (position, outLeft, outRight);
    check (outLeft.empty(), "ring: nothing new");
    for (int i = 0; i < 300; ++i)
        write();
    c.read (position, outLeft, outRight);
    check (outLeft.size() == ChannelMeterCapture::capacity / 2 && outLeft.back() == next - 1.0f && outLeft.front() == next - (float) outLeft.size(),
           "ring: a slow reader goes on with the newest half");
}
} // namespace

/** Returns the number of failures. */
int runChannelMeterTests()
{
    failures = 0;
    ring();
    for (const double rate : { 44100.0, 48000.0, 96000.0, 192000.0 })
        levels (rate);
    spectrum (48000.0);
    spectrum (96000.0);
    holds();
    gate();
    std::cout << "  channel meter: " << (failures == 0 ? "OK" : juce::String (failures) + " failure(s)") << std::endl;
    return failures;
}
