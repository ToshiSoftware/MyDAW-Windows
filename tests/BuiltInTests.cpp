// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Checks of the built-in effects (phase 6): the binary property list their
// settings are saved in (read as the Mac writes it, written so the Mac reads
// it) and the effects' signal paths.

#include "../Source/Models/BinaryPlist.h"
#include "../Source/Models/ProjectDocument.h"
#include "../Source/BuiltIn/MyChannelStrip.h"
#include "../Source/BuiltIn/MyChorusPan.h"
#include "../Source/BuiltIn/MyDeEsser.h"
#include "../Source/BuiltIn/MyDelay.h"
#include "../Source/BuiltIn/MyMaximizer.h"
#include "../Source/BuiltIn/MyReverb.h"
#include "../Source/BuiltIn/MyTuner.h"

#include <cmath>
#include <iostream>

namespace
{
int failures = 0;

void check (bool condition, const juce::String& what)
{
    if (! condition)
    {
        ++failures;
        std::cout << "  FAIL " << what << std::endl;
    }
}

// Binary property lists ----------------------------------------------------------------

/** A settings dictionary as the Mac writes it: 1-byte ints, 4-byte reals, data. */
juce::MemoryBlock appleStyleState()
{
    // Objects: 0 dict{ 1 "MyReverbParameters": 3 dict, 2 "type": 4 int }
    //          3 dict{ 5 "rt": 6 real32 2.5 }
    juce::MemoryOutputStream out;
    out.write ("bplist00", 8);
    std::vector<juce::uint8> offsets;
    auto mark = [&] { offsets.push_back ((juce::uint8) out.getPosition()); };
    auto put = [&] (int b) { out.writeByte ((char) b); };
    mark(); put (0xD2); out.writeByte (1); out.writeByte (2); out.writeByte (3); out.writeByte (4);
    mark(); put (0x5F); put (0x10); out.writeByte (18); out.write ("MyReverbParameters", 18);
    mark(); put (0x54); out.write ("type", 4);
    mark(); put (0xD1); out.writeByte (5); out.writeByte (6);
    mark(); put (0x12); out.writeByte (0x61); out.writeByte (0x75); out.writeByte (0x66); out.writeByte (0x78);
    mark(); put (0x52); out.write ("rt", 2);
    mark(); put (0x22); out.writeByte (0x40); out.writeByte (0x20); out.writeByte (0); out.writeByte (0);
    const auto table = (juce::uint8) out.getPosition();
    for (auto o : offsets)
        out.writeByte ((char) o);
    for (int i = 0; i < 6; ++i)
        out.writeByte (0);
    out.writeByte (1);   // offset size
    out.writeByte (1);   // ref size
    for (int i = 0; i < 7; ++i) out.writeByte (0);
    out.writeByte ((char) offsets.size());
    for (int i = 0; i < 8; ++i) out.writeByte (0);
    for (int i = 0; i < 7; ++i) out.writeByte (0);
    out.writeByte ((char) table);
    return out.getMemoryBlock();
}

void binaryPlist()
{
    using namespace mydaw;
    std::cout << "BinaryPlist" << std::endl;

    const auto apple = BinaryPlist::read (appleStyleState());
    check (apple.has_value() && apple->getDynamicObject() != nullptr, "a Mac-style dictionary is read");
    if (apple.has_value())
    {
        check ((juce::int64) (*apple)["type"] == 0x61756678, "a 4-byte integer");
        check (std::abs ((double) (*apple)["MyReverbParameters"]["rt"] - 2.5) < 1e-9, "a 4-byte real in a nested dictionary");
    }

    auto* root = new juce::DynamicObject();
    juce::var value (root);
    root->setProperty ("small", 7);
    root->setProperty ("word", 0x4D526576);
    root->setProperty ("big", (juce::int64) 0x123456789A);
    root->setProperty ("negative", -3);
    root->setProperty ("real", 0.125);
    root->setProperty ("yes", true);
    root->setProperty ("ascii", "MyDAW");
    root->setProperty ("unicode", juce::String::fromUTF8 ("\xe3\x83\xaa\xe3\x83\x90\xe3\x83\xbc\xe3\x83\x96 \xf0\x9f\x8e\xb8"));
    root->setProperty ("long", juce::String::repeatedString ("x", 300));
    const char bytes[] = { 0, 1, 2, '\xff' };
    root->setProperty ("data", juce::var (juce::MemoryBlock (bytes, sizeof (bytes))));
    root->setProperty ("empty", juce::var (juce::MemoryBlock()));
    juce::Array<juce::var> list { 1, "two", 3.5 };
    root->setProperty ("list", list);

    const auto written = BinaryPlist::write (value);
    check (written.getSize() > 40 && std::memcmp (written.getData(), "bplist00", 8) == 0, "header");
    const auto back = BinaryPlist::read (written);
    check (back.has_value(), "what is written is read back");
    if (back.has_value())
    {
        const auto& b = *back;
        check ((int) b["small"] == 7 && (juce::int64) b["word"] == 0x4D526576 && (juce::int64) b["big"] == 0x123456789A,
               "integers of each width");
        check ((int) b["negative"] == -3, "a negative integer");
        check (b["real"].isDouble() && (double) b["real"] == 0.125, "a real");
        check (b["yes"].isBool() && (bool) b["yes"], "a boolean");
        check (b["ascii"].toString() == "MyDAW" && b["unicode"].toString() == root->getProperty ("unicode").toString(),
               "ASCII and UTF-16 strings");
        check (b["long"].toString().length() == 300, "a long string (extended count)");
        auto* data = b["data"].getBinaryData();
        check (data != nullptr && data->getSize() == 4 && std::memcmp (data->getData(), bytes, 4) == 0, "data");
        auto* empty = b["empty"].getBinaryData();
        check (empty != nullptr && empty->getSize() == 0, "empty data");
        check (b["list"].size() == 3 && b["list"][1].toString() == "two", "an array");
        if (auto* object = b.getDynamicObject())
            check (object->getProperties().getName (0).toString() == "small", "keys keep their order");
    }

    check (! BinaryPlist::read (juce::MemoryBlock ("bplist00", 8)).has_value(), "too short");
    auto broken = written;
    static_cast<char*> (broken.getData())[broken.getSize() - 1] = (char) 0x7f;   // table offset out of range
    check (! BinaryPlist::read (broken).has_value(), "a bad trailer is refused");
}

// Effects ---------------------------------------------------------------------------------

bool allFinite (const std::vector<float>& v)
{
    for (auto x : v)
        if (! std::isfinite (x))
            return false;
    return true;
}

float peakOf (const std::vector<float>& v, size_t from, size_t to)
{
    float p = 0.0f;
    for (size_t i = from; i < std::min (to, v.size()); ++i)
        p = std::max (p, std::abs (v[i]));
    return p;
}

/** Runs kernel on an impulse (stereo) for seconds; left and right out. */
std::pair<std::vector<float>, std::vector<float>> impulseResponse (mydaw::fx::Kernel& kernel, double rate, double seconds)
{
    const int block = 512;
    kernel.prepare (rate, block);
    const auto total = (size_t) (rate * seconds);
    std::vector<float> left (total, 0.0f), right (total, 0.0f);
    left[0] = right[0] = 1.0f;
    for (size_t at = 0; at < total; at += block)
    {
        const int n = (int) std::min<size_t> (block, total - at);
        kernel.process (left.data() + at, right.data() + at, left.data() + at, right.data() + at, n);
    }
    return { left, right };
}

void reverb()
{
    using namespace mydaw::fx;
    std::cout << "MyReverb" << std::endl;
    ReverbKernel kernel;
    check (kernel.targetValue (ReverbParameter::rt) == 2.0f, "default RT");
    kernel.applyParameter (ReverbParameter::rt, 100.0f);
    check (kernel.targetValue (ReverbParameter::rt) == 60.0f, "RT is clamped");
    kernel.applyParameter (ReverbParameter::rt, 2.0f);

    const auto [left, right] = impulseResponse (kernel, 48000.0, 3.0);
    check (allFinite (left) && allFinite (right), "finite output");
    check (peakOf (left, 2000, 20000) > 1e-3f && peakOf (right, 2000, 20000) > 1e-3f, "a tail on both sides");
    check (peakOf (left, 0, 900) < 1e-6f, "silent during the 20 ms pre-delay");
    check (peakOf (left, 130000, 144000) < peakOf (left, 2000, 20000) * 0.01f, "the tail decays");

    // Mix 0: the input unchanged.
    kernel.applyParameter (ReverbParameter::mix, 0.0f);
    kernel.requestReset();
    const auto [dryLeft, dryRight] = impulseResponse (kernel, 44100.0, 0.5);
    check (std::abs (dryLeft[0] - 1.0f) < 1e-6f && peakOf (dryLeft, 1, dryLeft.size()) < 1e-6f, "mix 0 is dry");

    const auto* hpf = kernel.parameter (ReverbParameter::hpf);
    check (hpf != nullptr && hpf->displayString (0.0f) == "Thru" && hpf->displayString (80.0f) == "80 Hz", "HPF display");
    check (kernel.parameter (ReverbParameter::lpf)->displayString (8000.0f) == "8.00 kHz", "LPF display");
    check (kernel.parameter (ReverbParameter::preDelay)->valueFromString ("35") == 0.035f, "pre-delay parses ms");
    check (kernel.parameter (ReverbParameter::lpf)->valueFromString ("8k") == 8000.0f, "LPF parses k");
}
/** A sine of amplitude a at f Hz, frames long, through kernel (stereo, in blocks of 512). */
std::pair<std::vector<float>, std::vector<float>> run (mydaw::fx::Kernel& kernel, double rate, std::vector<float> left,
                                                       std::vector<float> right)
{
    const int block = 512;
    kernel.prepare (rate, block);
    for (size_t at = 0; at < left.size(); at += block)
    {
        const int n = (int) std::min<size_t> (block, left.size() - at);
        kernel.process (left.data() + at, right.data() + at, left.data() + at, right.data() + at, n);
    }
    return { left, right };
}

std::vector<float> sine (double frequency, double rate, size_t frames, float amplitude)
{
    std::vector<float> v (frames);
    for (size_t i = 0; i < frames; ++i)
        v[i] = amplitude * (float) std::sin (2 * juce::MathConstants<double>::pi * frequency * (double) i / rate);
    return v;
}

void delay()
{
    using namespace mydaw::fx;
    std::cout << "MyDelay" << std::endl;
    DelayKernel kernel;
    const auto [left, right] = impulseResponse (kernel, 48000.0, 1.0);
    check (allFinite (left) && allFinite (right), "finite output");
    check (std::abs (left[12000] - 1.0f) < 1e-4f && std::abs (right[12000] - 1.0f) < 1e-4f, "the first echo at 250 ms");
    check (std::abs (left[24000] - 0.3f) < 1e-3f, "the second at 30 % feedback");
    check (peakOf (left, 1, 11999) < 1e-6f, "nothing before the first echo (mix 100 %)");
    check (kernel.parameter (DelayParameter::time)->displayString (0.25f) == "250 ms", "time display");
    check (kernel.parameter (DelayParameter::mode)->displayString (3.0f) == "Ping-Pong", "mode display");
    check (kernel.parameter (DelayParameter::time)->valueFromString ("1.5 s") == 1.5f, "time parses s");

    // SYNC: a quarter note at 120 BPM is 0.5 s.
    DelayKernel synced;
    synced.applyParameter (DelayParameter::sync, 1.0f);
    check (std::abs (synced.effectiveTime() - 0.5) < 1e-9, "synced to a quarter note at 120 BPM");
    synced.tempo()->update (90.0, 3.0, 4);
    check (std::abs (synced.effectiveTime() - 60.0 / 90.0) < 1e-9, "follows the host tempo");
}

void chorusPan()
{
    using namespace mydaw::fx;
    std::cout << "MyChorusPan" << std::endl;
    for (int mode : { 0, 2, 3 })
    {
        ChorusPanKernel kernel;
        kernel.applyParameter (ChorusPanParameter::mode, (float) mode);
        const auto [left, right] = run (kernel, 44100.0, sine (440, 44100.0, 44100, 0.5f), sine (440, 44100.0, 44100, 0.5f));
        check (allFinite (left) && allFinite (right) && peakOf (left, 4410, 44100) > 0.1f, "mode " + juce::String (mode) + " sounds");
    }
    ChorusPanKernel kernel;
    kernel.applyParameter (ChorusPanParameter::mode, 1.0f);
    check (kernel.targetMode() == ChorusPanMode::chorus, "the removed mode 1 opens as Chorus");
    check (kernel.parameter (ChorusPanParameter::flangerFeedback)->displayString (60.0f) == "+60%", "feedback display");
    check (kernel.parameter (ChorusPanParameter::flangerFeedback)->valueFromString ("+40") == 40.0f, "a plus sign parses");
}

void channelStrip()
{
    using namespace mydaw::fx;
    std::cout << "MyChannelStrip" << std::endl;
    ChannelStripKernel kernel;
    const auto input = sine (1000, 48000.0, 48000, 0.5f);
    const auto [left, right] = run (kernel, 48000.0, input, input);
    check (left == input && right == input, "flat settings are bit-transparent");

    ChannelStripKernel boosted;
    boosted.applyParameter (ChannelStripParameter::band (2, ChannelStripBandField::frequency), 1000.0f);
    boosted.applyParameter (ChannelStripParameter::band (2, ChannelStripBandField::gain), 6.0f);
    const auto [bl, br] = run (boosted, 48000.0, input, input);
    const float gainDb = 20 * std::log10 (peakOf (bl, 24000, 48000) / 0.5f);
    check (std::abs (gainDb - 6.0f) < 0.1f, "a 6 dB bell at the sine gives 6 dB (" + juce::String (gainDb) + ")");

    ChannelStripKernel compressed;
    compressed.applyParameter (ChannelStripParameter::compOn, 1.0f);
    compressed.applyParameter (ChannelStripParameter::compThreshold, -20.0f);
    compressed.applyParameter (ChannelStripParameter::compRatio, 4.0f);
    compressed.applyParameter (ChannelStripParameter::compKnee, 0.0f);
    const auto [cl, cr] = run (compressed, 48000.0, input, input);
    check (peakOf (cl, 24000, 48000) < 0.25f, "the compressor reduces a loud sine");
    check (compressed.takeReadings().reduction < -5.0f, "gain reduction is read out");
    check (kernel.parameter (ChannelStripParameter::band (0, ChannelStripBandField::frequency))->displayString (2500.0f) == "2.50k",
           "frequency display");
}

void maximizer()
{
    using namespace mydaw::fx;
    std::cout << "MyMaximizer" << std::endl;
    const float ceiling = std::pow (10.0f, -0.1f / 20);
    const auto input = sine (100, 48000.0, 96000, 0.9f);
    for (const float mode : { 0.0f, 1.0f })
        for (const float character : { 0.0f, 2.0f, 4.0f, 10.0f })
        {
            const juce::String label = mode < 0.5f ? juce::String ("CLASSIC") : "MODERN, CHAR " + juce::String (character);
            MaximizerKernel kernel;
            kernel.applyParameter (MaximizerParameter::mode, mode);
            kernel.applyParameter (MaximizerParameter::character, character);
            kernel.applyParameter (MaximizerParameter::inputGain, 12.0f);
            kernel.prepare (48000.0, 512);
            check (kernel.latencySamples() == 480, label + ": 10 ms latency at 48 kHz");
            const auto [left, right] = run (kernel, 48000.0, input, input);
            check (allFinite (left) && peakOf (left, 0, left.size()) <= ceiling + 1e-6f, label + ": nothing over the ceiling");
            check (kernel.safetyClips() == 0, label + ": the safety clip is never needed");
            check (peakOf (left, 48000, 96000) > ceiling * 0.95f, label + ": loud");
            check (kernel.history.count() > 0, label + ": history columns are written");
        }

    // A quiet sound passes both modes bit for bit, 10 ms late.
    for (const float mode : { 0.0f, 1.0f })
    {
        MaximizerKernel kernel;
        kernel.applyParameter (MaximizerParameter::mode, mode);
        kernel.applyParameter (MaximizerParameter::upward, 0.0f);
        const auto quiet = sine (440, 48000.0, 24000, 0.1f);
        const auto [left, right] = run (kernel, 48000.0, quiet, quiet);
        bool same = true;
        for (size_t i = 480; i < quiet.size(); ++i)
            same = same && left[i] == quiet[i - 480];
        check (same, juce::String (MaximizerParameter::modeNames[(int) mode]) + ": a quiet sound passes unchanged");
    }

    // MODERN's UPWARD by level.
    const std::pair<float, float> curve[] = { { -40.0f, 1.0f }, { -16.0f, 1.0f }, { -12.0f, 0.82f }, { -9.0f, 0.53f },
                                              { -6.0f, 0.28f }, { -3.0f, 0.11f }, { 0.0f, 0.0f }, { 6.0f, -0.085f },
                                              { 12.0f, -0.097f }, { 30.0f, -0.097f } };
    for (const auto& [level, share] : curve)
        check (std::abs (MaximizerModernUpward::share (level) - share) < 0.005f, "the UPWARD share at " + juce::String (level) + " dBFS");

    // Switching while it plays: no click, and it ends as the other mode alone.
    {
        const auto tone = sine (440, 48000.0, 96000, 0.7f);
        MaximizerKernel modern, switched;
        modern.applyParameter (MaximizerParameter::inputGain, 9.0f);
        switched.applyParameter (MaximizerParameter::inputGain, 9.0f);
        switched.applyParameter (MaximizerParameter::mode, 0.0f);
        const auto [expected, expectedRight] = run (modern, 48000.0, tone, tone);
        switched.prepare (48000.0, 512);
        auto left = tone, right = tone;
        for (size_t at = 0; at < left.size(); at += 512)
        {
            if (at == 512 * 20)
                switched.applyParameter (MaximizerParameter::mode, 1.0f);
            const int n = (int) std::min<size_t> (512, left.size() - at);
            switched.process (left.data() + at, right.data() + at, left.data() + at, right.data() + at, n);
        }
        float step = 0.0f, difference = 0.0f;
        for (size_t i = 2000; i < left.size(); ++i)
            step = std::max (step, std::abs (left[i] - left[i - 1]));
        for (size_t i = left.size() - 4800; i < left.size(); ++i)
            difference = std::max (difference, std::abs (left[i] - expected[i]));
        check (step < 0.085f, "switching CLASSIC to MODERN does not click");
        check (difference < 1e-3f, "after the switch it sounds as MODERN");
    }

    // The parameters, and what settings from before MODERN open as.
    MaximizerKernel kernel;
    const auto* mode = kernel.parameter (MaximizerParameter::mode);
    check (kernel.targetValue (MaximizerParameter::mode) == 1.0f, "a new one starts in MODERN");
    check (kernel.targetValue (MaximizerParameter::character) == 4.0f, "CHAR starts at 4");
    check (mode != nullptr && mode->identifier == "mode" && mode->displayString (1.0f) == "MODERN"
               && mode->valueFromString ("classic") == 0.0f, "MODE's names");
    check (mode != nullptr && mode->valueWhenMissing == 0.0f, "settings without a mode are CLASSIC");
}

void deEsser()
{
    using namespace mydaw::fx;
    std::cout << "MyDeEsser" << std::endl;
    DeEsserKernel kernel;
    kernel.prepare (48000.0, 512);
    check (kernel.latencySamples() == 96, "2 ms latency at 48 kHz");
    const auto low = sine (200, 48000.0, 48000, 0.5f);
    const auto [ll, lr] = run (kernel, 48000.0, low, low);
    check (std::abs (peakOf (ll, 24000, 48000) - 0.5f) < 0.01f, "a low sine passes");
    DeEsserKernel hiss;
    const auto high = sine (9000, 48000.0, 48000, 0.5f);
    const auto [hl, hr] = run (hiss, 48000.0, high, high);
    check (peakOf (hl, 24000, 48000) < 0.4f, "a loud high sine is pressed down");
    const auto readings = hiss.takeReadings();
    check (readings.reductionLeft < -3.0f && readings.sibilanceLeft > 0.3f, "SIB and GR readings");
}

void tuner()
{
    using namespace mydaw::fx;
    std::cout << "MyTuner" << std::endl;
    TunerKernel kernel;
    kernel.isAnalyzing = true;
    const auto input = sine (440, 48000.0, 48000, 0.3f);
    run (kernel, 48000.0, input, input);
    TunerAnalyzer analyzer (kernel);
    const auto update = analyzer.update();
    check (update.kind == TunerAnalyzer::Update::Kind::pitch && std::abs (update.frequency - 440.0) < 0.5,
           "detects 440 Hz (" + juce::String (update.frequency) + ")");
    const auto note = TunerNote::nearest (82.41, 440.0, TunerMode::guitar);
    check (note.has_value() && note->guitarString == 6 && note->name() == "E" && note->octave() == 2, "low E string");
    check (kernel.parameter (TunerParameter::calibration)->clamp (441.3f) == 441.5f, "calibration in 0.5 Hz steps");
}
/** The built-in effect settings a project holds (binary-plist) read as
    dictionaries with their values under "<Name>Parameters". */
void projectStates (const juce::File& file)
{
    juce::StringArray errors;
    const auto doc = mydaw::ProjectDocument::fromJSON (file.loadFileAsString(), errors);
    if (! doc.has_value())
        return;
    int read = 0;
    for (const auto& s : doc->pluginStates)
    {
        if (s.format != "binary-plist")
            continue;
        juce::MemoryOutputStream decoded;
        if (! juce::Base64::convertFromBase64 (decoded, s.stateData))
            continue;
        const auto value = mydaw::BinaryPlist::read (decoded.getMemoryBlock());
        auto* object = value.has_value() ? value->getDynamicObject() : nullptr;
        // Only MyDAW's own effects (manufacturer 'MyDA') keep their values under "<Name>Parameters".
        if (object == nullptr || (juce::int64) object->getProperty ("manufacturer") != 0x4d794441)
            continue;
        bool hasValues = false;
        if (object != nullptr)
            for (const auto& p : object->getProperties())
                if (p.name.toString().endsWith ("Parameters") && p.value.getDynamicObject() != nullptr)
                {
                    hasValues = true;
                    if (juce::SystemStats::getEnvironmentVariable ("MYDAW_DUMP_STATES", {}).isNotEmpty())
                        std::cout << "    " << p.name.toString() << ": " << juce::JSON::toString (p.value, true) << std::endl;
                }
        check (hasValues, "settings of " + s.pluginID + " in " + file.getFileName());
        if (hasValues)
            ++read;
        // Written again, they read back the same.
        if (hasValues)
        {
            const auto again = mydaw::BinaryPlist::read (mydaw::BinaryPlist::write (*value));
            check (again.has_value() && juce::JSON::toString (*again) == juce::JSON::toString (*value),
                   "settings of " + s.pluginID + " survive a write");
        }
    }
    if (read > 0)
        std::cout << "  " << read << " built-in effect settings read from " << file.getFileName() << std::endl;
}
} // namespace

int runBuiltInTests (const juce::Array<juce::File>& files)
{
    failures = 0;
    for (const auto& file : files)
        projectStates (file);
    binaryPlist();
    reverb();
    delay();
    chorusPan();
    channelStrip();
    maximizer();
    deEsser();
    tuner();
    return failures;
}
