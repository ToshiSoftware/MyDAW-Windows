// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ProjectDocument.h"
#include "Json.h"
#include "VolumeAutomation.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace mydaw
{
using json::Reader;

//==============================================================================
double ProjectFileLimits::seconds (double value)
{
    return std::isfinite (value) ? std::min (std::max (value, 0.0), maximumSeconds) : 0.0;
}

double ProjectFileLimits::beats (double value)
{
    return std::isfinite (value) ? std::min (std::max (value, 0.0), maximumBeats) : 0.0;
}

std::optional<double> ProjectFileLimits::sampleRate (std::optional<double> value)
{
    if (value && std::isfinite (*value) && *value >= 1000.0 && *value <= 1000000.0)
        return value;
    return std::nullopt;
}

void ExportSettings::normalize()
{
    const std::vector<double> rates = format == "mp3" ? std::vector<double> { 44100.0, 48000.0 }
                                                      : std::vector<double> { 44100.0, 48000.0, 96000.0 };
    if (std::find (rates.begin(), rates.end(), sampleRate) == rates.end())
    {
        auto best = 48000.0;
        auto bestDistance = std::numeric_limits<double>::max();
        for (auto r : rates)
            if (std::abs (r - sampleRate) < bestDistance)
            {
                best = r;
                bestDistance = std::abs (r - sampleRate);
            }
        sampleRate = best;
    }
    if (wavBitDepth != 16 && wavBitDepth != 24)
        wavBitDepth = 24;
    if (mp3Bitrate != 128 && mp3Bitrate != 192 && mp3Bitrate != 256 && mp3Bitrate != 320)
        mp3Bitrate = 320;
}

ColorDocument defaultTrackColor (int index)
{
    static const ColorDocument colors[] = {
        { 0.20, 0.60, 1.00, 1.0 },   // Azure
        { 0.25, 0.85, 0.60, 1.0 },   // Emerald
        { 1.00, 0.65, 0.15, 1.0 },   // Amber
        { 0.90, 0.35, 0.45, 1.0 },   // Coral
        { 0.70, 0.45, 0.95, 1.0 },   // Purple
        { 0.35, 0.80, 0.95, 1.0 },   // Cyan
    };
    const auto count = (int) std::size (colors);
    return colors[((index % count) + count) % count];
}

//==============================================================================
// Decoding
//==============================================================================
namespace
{
constexpr juce::int64 maximumTicks = (juce::int64) 1 << 45;   // MIDITiming.maximumTicks

juce::int64 clampTicks (juce::int64 ticks)
{
    return std::max (-maximumTicks, std::min (maximumTicks, ticks));
}

int clampByte (juce::int64 v)   // UInt8(clamping:)
{
    return (int) std::max<juce::int64> (0, std::min<juce::int64> (255, v));
}

ColorDocument readColor (const Reader& r, const juce::var& v)
{
    ColorDocument c;
    c.red = r.requireDouble (v, "red");
    c.green = r.requireDouble (v, "green");
    c.blue = r.requireDouble (v, "blue");
    c.opacity = r.requireDouble (v, "opacity");
    return c;
}

std::vector<VolumeAutomationPoint> readAutomation (const Reader& r, const juce::Array<juce::var>& items)
{
    std::vector<VolumeAutomationPoint> points;
    for (int i = 0; i < items.size(); ++i)
    {
        const auto rr = r.child ("[" + juce::String (i) + "]");
        VolumeAutomationPoint p;
        p.id = rr.requireUuid (items[i], "id");
        p.time = ProjectFileLimits::seconds (rr.requireDouble (items[i], "time"));
        p.level = rr.requireDouble (items[i], "level");
        // Files from before curves have none: straight lines.
        p.curve = VolumeAutomationScale::clampedCurve (rr.optionalDouble (items[i], "curve").value_or (0.0));
        points.push_back (p);
    }
    // In time order, whatever an edited file says.
    std::stable_sort (points.begin(), points.end(),
                      [] (const auto& a, const auto& b) { return a.time < b.time; });
    return points;
}

std::optional<juce::int64> readUInt32 (const Reader& r, const juce::var& v, const char* key)
{
    auto value = r.optionalInt (v, key);
    if (value && (*value < 0 || *value > 0xffffffffLL))
    {
        r.fail ("Out of range for UInt32: " + juce::String (key));
        return std::nullopt;
    }
    return value;
}

TrackPluginDescriptor readPlugin (const Reader& r, const juce::var& v)
{
    TrackPluginDescriptor d;
    if (! r.isObject (v))
    {
        r.fail ("Expected a plug-in object");
        return d;
    }
    d.id = r.optionalUuid (v, "id").value_or (json::newUuid());
    d.name = r.optionalString (v, "name").value_or ("Audio Unit");
    const auto kind = r.optionalString (v, "kind").value_or ("AU");
    // An unknown kind is read as VST3, as TrackPluginKind(rawValue:) ?? .vst3.
    d.kind = (kind == "AU" || kind == "VST3") ? kind : juce::String ("VST3");
    d.bundleURL = r.optionalString (v, "bundleURL");
    d.componentType = readUInt32 (r, v, "componentType").value_or (0);
    d.componentSubType = readUInt32 (r, v, "componentSubType").value_or (0);
    d.componentManufacturer = readUInt32 (r, v, "componentManufacturer").value_or (0);
    d.componentFlags = readUInt32 (r, v, "componentFlags").value_or (0);
    d.pluginUID = r.optionalString (v, "pluginUID");
    d.version = r.optionalString (v, "version");
    d.enabled = r.optionalBool (v, "enabled").value_or (true);
    if (auto c = r.optionalObject (v, "compatibility"))
    {
        const auto cr = r.child ("compatibility");
        d.compatibility.ui = cr.requireString (*c, "ui");
        static const juce::StringArray uiValues { "automatic", "custom", "customMainThread", "genericOnly", "disabled" };
        if (! uiValues.contains (d.compatibility.ui))
            cr.fail ("Unknown plug-in UI compatibility: " + d.compatibility.ui);
        d.compatibility.requestTimeoutMs = cr.requireInt (*c, "requestTimeoutMs");
        d.compatibility.notes = cr.optionalString (*c, "notes");
    }
    return d;
}

std::vector<TrackPluginDescriptor> readPlugins (const Reader& r, const juce::Array<juce::var>& items)
{
    std::vector<TrackPluginDescriptor> plugins;
    for (int i = 0; i < items.size(); ++i)
        plugins.push_back (readPlugin (r.child ("[" + juce::String (i) + "]"), items[i]));
    return plugins;
}

/** Swift reads fade curves with try?: anything unreadable is .auto. */
FadeCurve readFadeCurve (const juce::var& v)
{
    FadeCurve curve;
    auto* o = v.getDynamicObject();
    if (o == nullptr || o->getProperties().size() != 1)
        return curve;
    const auto key = o->getProperties().getName (0).toString();
    const auto value = o->getProperties().getValueAt (0);
    if (key == "auto" && value.getDynamicObject() != nullptr)
        return curve;
    if (key == "equalPower" && value.getDynamicObject() != nullptr)
    {
        curve.kind = FadeCurve::Kind::equalPower;
        return curve;
    }
    if (key == "bend")
    {
        const auto m = Reader::get (value, "midpoint");
        if (m.isDouble() || m.isInt() || m.isInt64())
        {
            curve.kind = FadeCurve::Kind::bend;
            curve.midpoint = (double) m;
        }
    }
    return curve;
}

/** Swift reads the settings with try?: anything unreadable is the defaults. */
ClipFadeSettings readFadeSettings (const juce::var& v)
{
    ClipFadeSettings settings;
    const auto in = Reader::get (v, "inDuration"), out = Reader::get (v, "outDuration");
    auto isNumber = [] (const juce::var& n) { return n.isDouble() || n.isInt() || n.isInt64(); };
    if (! isNumber (in) || ! isNumber (out))
        return settings;
    auto limited = [] (double seconds)
    {
        return std::isfinite (seconds) ? juce::jlimit (0.0, ClipFadeSettings::maximumDuration, seconds) : ClipFadeSettings::defaultDuration;
    };
    settings.inDuration = limited ((double) in);
    settings.outDuration = limited ((double) out);
    settings.inCurve = readFadeCurve (Reader::get (v, "inCurve"));
    settings.outCurve = readFadeCurve (Reader::get (v, "outCurve"));
    return settings;
}

/** The list of tempos under "tempos". */
std::vector<TempoPoint> readTempos (const Reader& r, const juce::var& v)
{
    std::vector<TempoPoint> points;
    const auto items = r.requireArray (v, "tempos");
    for (const auto& item : items)
        points.push_back (TempoPoint (r.requireInt (item, "tick"), r.requireDouble (item, "bpm"),
                                      r.optionalBool (item, "isGradual").value_or (false)));
    return points;
}

std::optional<MusicalMeter> readMeter (const Reader& r, const juce::var& v)
{
    MusicalMeter m;
    m.beatsPerBar = (int) juce::jlimit<juce::int64> (0, 1000, r.requireInt (v, "beatsPerBar"));
    m.beatUnit = (int) juce::jlimit<juce::int64> (0, 1000, r.requireInt (v, "beatUnit"));
    // An edited file can hold a time signature MyDAW cannot select.
    return m.isSelectable() ? std::optional<MusicalMeter> (m) : std::nullopt;
}

/** try?: damaged changes do not keep the project from opening. */
std::optional<TempoMap> readTempoMap (const juce::var& v)
{
    if (v.getDynamicObject() == nullptr)
        return std::nullopt;
    juce::StringArray errors;
    const Reader r (errors);
    auto tempos = readTempos (r, v);
    std::vector<MeterChange> meters;
    const auto items = r.requireArray (v, "meters");
    for (const auto& item : items)
        if (const auto meter = readMeter (r, r.requireObject (item, "meter")))
            meters.push_back (MeterChange (r.requireInt (item, "bar"), *meter));
    if (r.hasFailed())
        return std::nullopt;
    return TempoMap (std::move (tempos), std::move (meters));
}

/** No change of pitch when an edited file makes no sense. */
std::optional<ClipPitch> readClipPitch (const juce::var& v)
{
    const auto cents = v.getProperty ("cents", {}), keeps = v.getProperty ("keepsFormants", {});
    const bool isNumber = cents.isInt() || cents.isInt64() || cents.isDouble();
    return ClipPitch::make (isNumber ? (double) cents : 0.0, keeps.isBool() && (bool) keeps);
}

/** The project's edits made in ARA plug-ins, by the ID clips refer to them with. */
using ARAEdits = std::map<juce::String, ClipARAEdit>;

ARAEdits readARAEdits (const juce::var& v)
{
    ARAEdits edits;
    if (const auto* items = v.getArray())
        for (const auto& item : *items)   // a damaged entry does not take the others with it
            if (const auto edit = ClipARAEdit::fromVar (item))
                edits.emplace (edit->id(), *edit);
    return edits;
}

/** Nothing when it is damaged or an edited file makes no sense. */
std::optional<ClipTempo> readClipTempo (const juce::var& v, const ARAEdits& araEdits)
{
    if (v.getDynamicObject() == nullptr)
        return std::nullopt;
    juce::StringArray errors;
    const Reader r (errors);
    ClipTempo t;
    t.tempos = readTempos (r, v);
    t.origin = r.requireDouble (v, "origin");
    t.follows = r.optionalBool (v, "follows").value_or (true);
    t.pitch = readClipPitch (v["pitch"]);
    if (const auto id = r.optionalString (v, "ara"))
        if (const auto edit = araEdits.find (*id); edit != araEdits.end())
            t.ara = edit->second;
    if (const auto rendered = r.optionalObject (v, "rendered"))
    {
        ClipTempo::Rendered c;
        c.original = r.requireString (*rendered, "original");
        if (const auto together = r.optionalArray (*rendered, "together"))
        {
            for (const auto& path : *together)
            {
                if (! path.isString())
                    return std::nullopt;
                c.together.push_back (path.toString());
            }
        }
        else
            c.together = { c.original };
        c.start = r.optionalDouble (*rendered, "start");
        c.duration = r.requireDouble (*rendered, "duration");
        c.pitch = readClipPitch ((*rendered)["pitch"]);
        c.tempos = readTempos (r, *rendered);
        c.offset = r.requireDouble (*rendered, "offset");
        const auto editID = r.optionalString (*rendered, "ara"), editedFile = r.optionalString (*rendered, "araFile");
        if (editID && editedFile)
            c.ara = ClipTempo::EditedSound { *editID, *editedFile };
        const std::set<juce::String> different (c.together.begin(), c.together.end());
        if (c.tempos.empty() || different.count (c.original) == 0 || different.size() != c.together.size()
            || ! (std::abs (c.offset) < (double) MIDITiming::maximumTicks) || ! (c.duration > 0.0 && c.duration < 1e7)
            || ! (c.start.value_or (0.0) >= 0.0 && c.start.value_or (0.0) < 1e7))
            return std::nullopt;
        t.rendered = std::move (c);
    }
    if (r.hasFailed() || t.tempos.empty() || ! std::isfinite (t.origin) || std::abs (t.origin) >= 1e7)
        return std::nullopt;
    return t;
}

ClipDocument readClip (const Reader& r, const juce::var& v, const ARAEdits& araEdits)
{
    ClipDocument c;
    c.id = r.requireUuid (v, "id");
    c.startTime = ProjectFileLimits::seconds (r.requireDouble (v, "startTime"));
    c.sourceStartTime = ProjectFileLimits::seconds (r.optionalDouble (v, "sourceStartTime").value_or (0.0));
    c.duration = ProjectFileLimits::seconds (r.requireDouble (v, "duration"));
    c.originalDuration = ProjectFileLimits::seconds (r.optionalDouble (v, "originalDuration").value_or (c.duration));
    c.gainDB = std::min (ClipDocument::maximumGainDB, std::max (-144.0, r.optionalDouble (v, "gainDB").value_or (0.0)));
    c.isMuted = r.optionalBool (v, "isMuted").value_or (false);
    c.fadeInDuration = std::max (0.0, r.optionalDouble (v, "fadeInDuration").value_or (0.0));
    c.fadeOutDuration = std::max (0.0, r.optionalDouble (v, "fadeOutDuration").value_or (0.0));
    c.fadeInCurve = readFadeCurve (Reader::get (v, "fadeInCurve"));
    c.fadeOutCurve = readFadeCurve (Reader::get (v, "fadeOutCurve"));
    if (const auto take = Reader::get (v, "sourceTakeNumber"); take.isInt() || take.isInt64())   // try?
        c.sourceTakeNumber = (int) take;
    c.tempo = readClipTempo (Reader::get (v, "tempo"), araEdits);
    c.filePath = r.requireString (v, "filePath");
    return c;
}

MIDINote readNote (const Reader& r, const juce::var& v, int index)
{
    MIDINote n;
    auto* a = v.getArray();
    if (a == nullptr || a->size() < 4)
    {
        r.fail ("Expected a note array: notes[" + juce::String (index) + "]");
        return n;
    }
    auto at = [&] (int i) { return r.asInt (a->getReference (i), "notes[" + juce::String (index) + "]").value_or (0); };
    const auto start = at (0);
    const auto length = at (1);
    const auto pitch = at (2);
    const auto velocity = at (3);
    const auto channel = a->size() > 4 ? at (4) : 0;
    const auto muted = a->size() > 5 ? at (5) : 0;
    n.startTick = clampTicks (std::max<juce::int64> (0, start));
    n.lengthTicks = clampTicks (std::max<juce::int64> (1, length));
    n.pitch = std::min (127, clampByte (pitch));
    n.velocity = std::max (1, std::min (127, clampByte (velocity)));
    n.channel = std::min (15, clampByte (channel));
    n.isMuted = muted != 0;
    return n;
}

MIDIChannelEvent readEvent (const Reader& r, const juce::var& v, int index)
{
    MIDIChannelEvent e;
    auto* a = v.getArray();
    if (a == nullptr || a->size() < 3)
    {
        r.fail ("Expected an event array: events[" + juce::String (index) + "]");
        return e;
    }
    auto at = [&] (int i) { return r.asInt (a->getReference (i), "events[" + juce::String (index) + "]").value_or (0); };
    e.tick = clampTicks (std::max<juce::int64> (0, at (0)));
    e.status = clampByte (at (1));
    e.data1 = clampByte (at (2)) & 0x7f;
    e.data2 = (a->size() > 3 ? clampByte (at (3)) : 0) & 0x7f;
    return e;
}

MIDIClipDocument readMIDIClip (const Reader& r, const juce::var& v)
{
    MIDIClipDocument c;
    c.id = r.requireUuid (v, "id");
    c.startTick = r.requireInt (v, "startTick");
    c.lengthTicks = r.requireInt (v, "lengthTicks");
    c.contentOffsetTicks = r.optionalInt (v, "contentOffsetTicks").value_or (0);
    c.isMuted = r.optionalBool (v, "isMuted").value_or (false);
    if (auto notes = r.optionalArray (v, "notes"))
        for (int i = 0; i < notes->size(); ++i)
            c.notes.push_back (readNote (r, notes->getReference (i), i));
    if (auto events = r.optionalArray (v, "events"))
        for (int i = 0; i < events->size(); ++i)
            c.events.push_back (readEvent (r, events->getReference (i), i));
    return c;
}

ExportSettings readExportSettings (const Reader& r, const juce::var& v)
{
    ExportSettings s;
    s.format = r.optionalString (v, "format").value_or (s.format);
    if (s.format != "wav" && s.format != "mp3")
        r.fail ("Unknown export format: " + s.format);
    s.sampleRate = r.optionalDouble (v, "sampleRate").value_or (s.sampleRate);
    s.wavBitDepth = r.optionalInt (v, "wavBitDepth").value_or (s.wavBitDepth);
    s.mp3Mode = r.optionalString (v, "mp3Mode").value_or (s.mp3Mode);
    if (s.mp3Mode != "constant" && s.mp3Mode != "variable")
        r.fail ("Unknown MP3 mode: " + s.mp3Mode);
    s.mp3Bitrate = r.optionalInt (v, "mp3Bitrate").value_or (s.mp3Bitrate);
    s.mp3VBRQuality = r.optionalInt (v, "mp3VBRQuality").value_or (s.mp3VBRQuality);
    if (s.mp3VBRQuality != 0 && s.mp3VBRQuality != 2 && s.mp3VBRQuality != 4)
        r.fail ("Unknown MP3 VBR quality: " + juce::String (s.mp3VBRQuality));
    s.rendersInRealTime = r.optionalBool (v, "rendersInRealTime").value_or (s.rendersInRealTime);
    s.normalize();
    return s;
}

TrackDocument readTrack (const Reader& r, const juce::var& v, const ARAEdits& araEdits)
{
    TrackDocument t;
    t.id = r.requireUuid (v, "id");
    // A kind from a newer MyDAW is read as audio rather than failing (try?).
    {
        const auto kind = Reader::get (v, "kind");
        static const juce::StringArray kinds { "audio", "instrument", "instrumentOutput", "bus", "take" };
        t.kind = (kind.isString() && kinds.contains (kind.toString())) ? kind.toString() : juce::String ("audio");
    }
    t.name = r.requireString (v, "name");
    t.channelMode = r.optionalString (v, "channelMode").value_or ("Stereo");
    if (t.channelMode != "Mono" && t.channelMode != "Stereo")
        r.fail ("Unknown channel mode: " + t.channelMode);
    // Used as an index into the input's channels on the audio thread.
    t.inputChannelIndex = juce::jlimit<juce::int64> (0, ProjectFileLimits::maximumInputChannel, r.optionalInt (v, "inputChannelIndex").value_or (0));
    t.isRecordArmed = r.optionalBool (v, "isRecordArmed").value_or (false);
    t.isMuted = r.optionalBool (v, "isMuted").value_or (false);
    t.isSoloed = r.optionalBool (v, "isSoloed").value_or (false);
    t.isInputMonitoring = r.optionalBool (v, "isInputMonitoring").value_or (false);
    t.volume = (float) r.optionalDouble (v, "volume").value_or (1.0);
    t.pan = (float) r.optionalDouble (v, "pan").value_or (0.0);
    t.trackHeight = r.optionalDouble (v, "trackHeight").value_or (TrackDocument::defaultTrackHeight);
    t.color = readColor (r.child ("color"), r.requireObject (v, "color"));
    t.folderID = r.optionalUuid (v, "folderID");
    t.selectedClipId = r.optionalUuid (v, "selectedClipId");
    if (auto clips = r.optionalArray (v, "clips"))
        for (int i = 0; i < clips->size(); ++i)
            t.clips.push_back (readClip (r.child ("clips[" + juce::String (i) + "]"), clips->getReference (i), araEdits));
    if (auto plugins = r.optionalArray (v, "plugins"))
        t.plugins = readPlugins (r.child ("plugins"), *plugins);
    if (auto sends = r.optionalArray (v, "fxSends"))
        for (int i = 0; i < sends->size(); ++i)
        {
            const auto sr = r.child ("fxSends[" + juce::String (i) + "]");
            const auto& s = sends->getReference (i);
            FXSend send;
            send.id = sr.requireUuid (s, "id");
            send.fxChannelID = sr.requireUuid (s, "fxChannelID");
            send.level = (float) sr.requireDouble (s, "level");
            send.enabled = sr.requireBool (s, "enabled");
            t.fxSends.push_back (send);
        }
    if (auto instrument = r.optionalObject (v, "instrument"))
        t.instrument = readPlugin (r.child ("instrument"), *instrument);
    if (auto clips = r.optionalArray (v, "midiClips"))
        for (int i = 0; i < clips->size(); ++i)
            t.midiClips.push_back (readMIDIClip (r.child ("midiClips[" + juce::String (i) + "]"), clips->getReference (i)));
    t.parentTrackID = r.optionalUuid (v, "parentTrackID");
    t.outputBus = r.optionalInt (v, "outputBus").value_or (0);
    t.outputDestinationID = r.optionalUuid (v, "outputDestinationID");
    t.areOutputChannelsHidden = r.optionalBool (v, "areOutputChannelsHidden").value_or (false);
    t.isVolumeAutomationEnabled = r.optionalBool (v, "isVolumeAutomationEnabled").value_or (false);
    if (auto points = r.optionalArray (v, "volumeAutomation"))
        t.volumeAutomation = readAutomation (r.child ("volumeAutomation"), *points);
    t.areTakesShown = r.optionalBool (v, "areTakesShown").value_or (false);
    if (const auto take = r.optionalInt (v, "armedTakeNumber"))
        t.armedTakeNumber = (int) *take;
    return t;
}

TrackFolderDocument readFolder (const Reader& r, const juce::var& v)
{
    TrackFolderDocument f;
    f.id = r.requireUuid (v, "id");
    f.name = r.optionalString (v, "name").value_or ("Folder");
    if (auto c = r.optionalObject (v, "color"))
        f.color = readColor (r.child ("color"), *c);
    f.isOpen = r.optionalBool (v, "isOpen").value_or (true);
    f.isMuted = r.optionalBool (v, "isMuted").value_or (false);
    f.isSoloed = r.optionalBool (v, "isSoloed").value_or (false);
    f.isGroup = r.optionalBool (v, "isGroup").value_or (false);
    f.position = r.optionalInt (v, "position").value_or (std::numeric_limits<juce::int64>::max());
    return f;
}

FXChannelDocument readFXChannel (const Reader& r, const juce::var& v)
{
    FXChannelDocument c;
    c.id = r.requireUuid (v, "id");
    c.name = r.requireString (v, "name");
    c.volume = (float) r.requireDouble (v, "volume");
    c.pan = (float) r.requireDouble (v, "pan");
    // Projects saved before FX mute / solo existed have neither key.
    c.isMuted = r.optionalBool (v, "isMuted").value_or (false);
    c.isSoloed = r.optionalBool (v, "isSoloed").value_or (false);
    c.color = readColor (r.child ("color"), r.requireObject (v, "color"));
    c.plugins = readPlugins (r.child ("plugins"), r.requireArray (v, "plugins"));
    return c;
}

PluginStateDocument readPluginState (const Reader& r, const juce::var& v)
{
    PluginStateDocument s;
    s.pluginID = r.requireUuid (v, "pluginID");
    s.stateData = r.requireString (v, "stateData");
    {
        juce::MemoryOutputStream decoded;
        if (! juce::Base64::convertFromBase64 (decoded, s.stateData))
            r.fail ("Invalid base64 data: stateData");
    }
    s.format = r.requireString (v, "format");
    return s;
}

template <typename T, typename F>
std::vector<T> readList (const Reader& r, const juce::var& root, const char* key, F readOne)
{
    std::vector<T> items;
    if (auto array = r.optionalArray (root, key))
        for (int i = 0; i < array->size(); ++i)
            items.push_back (readOne (r.child (juce::String (key) + "[" + juce::String (i) + "]"), array->getReference (i)));
    return items;
}
} // namespace

std::optional<ProjectDocument> ProjectDocument::fromJSON (const juce::String& text, juce::StringArray& errors)
{
    if (json::isNestedTooDeeply (text))
    {
        errors.add ("The file is damaged.");
        return std::nullopt;
    }
    juce::var root;
    const auto parseResult = juce::JSON::parse (text, root);
    if (parseResult.failed())
    {
        errors.add (parseResult.getErrorMessage());
        return std::nullopt;
    }
    if (root.getDynamicObject() == nullptr)
    {
        errors.add ("The file is not a MyDAW project.");
        return std::nullopt;
    }

    const Reader r (errors);
    ProjectDocument d;
    d.version = (int) r.optionalInt (root, "version").value_or (1);
    d.pixelsPerSecond = r.optionalDouble (root, "pixelsPerSecond").value_or (80.0);
    d.selectedTrackId = r.optionalUuid (root, "selectedTrackId");
    d.currentTime = ProjectFileLimits::seconds (r.optionalDouble (root, "currentTime").value_or (0.0));
    d.timelineScrollTime = ProjectFileLimits::seconds (r.optionalDouble (root, "timelineScrollTime").value_or (0.0));
    d.showsBeats = r.optionalBool (root, "showsBeats").value_or (true);
    {
        const double bpm = r.optionalDouble (root, "bpm").value_or (120.0);
        // Projects from before V4.1 have none: they were all in 4/4.
        MusicalMeter meter;
        if (auto m = r.optionalObject (root, "meter"))
            meter = readMeter (r.child ("meter"), *m).value_or (MusicalMeter());
        d.tempoMap = readTempoMap (Reader::get (root, "tempoMap")).value_or (TempoMap (bpm, meter));
    }
    d.showsTempoTrack = r.optionalBool (root, "showsTempoTrack").value_or (! d.tempoMap.isConstant());
    d.metronomeEnabled = r.optionalBool (root, "metronomeEnabled").value_or (false);
    d.metronomeTimingOffsetMs = r.optionalDouble (root, "metronomeTimingOffsetMs").value_or (0.0);
    d.metronomeVolume = r.optionalDouble (root, "metronomeVolume").value_or (1.0);
    d.masterVolume = (float) r.optionalDouble (root, "masterVolume").value_or (1.0);
    d.isMasterVolumeAutomationEnabled = r.optionalBool (root, "isMasterVolumeAutomationEnabled").value_or (false);
    if (auto points = r.optionalArray (root, "masterVolumeAutomation"))
        d.masterVolumeAutomation = readAutomation (r.child ("masterVolumeAutomation"), *points);
    d.manualRecordingCompensationMs = r.optionalDouble (root, "manualRecordingCompensationMs").value_or (0.0);
    d.waveformVerticalScale = r.optionalDouble (root, "waveformVerticalScale").value_or (1.0);
    d.trackHeightScale = r.optionalDouble (root, "trackHeightScale").value_or (1.0);
    const auto araEdits = readARAEdits (Reader::get (root, "araEdits"));
    d.tracks = readList<TrackDocument> (r, root, "tracks", [&] (const Reader& tr, const juce::var& item) { return readTrack (tr, item, araEdits); });
    d.folders = readList<TrackFolderDocument> (r, root, "folders", readFolder);
    d.fxChannels = readList<FXChannelDocument> (r, root, "fxChannels", readFXChannel);
    if (auto plugins = r.optionalArray (root, "masterPlugins"))
        d.masterPlugins = readPlugins (r.child ("masterPlugins"), *plugins);
    d.pluginStates = readList<PluginStateDocument> (r, root, "pluginStates", readPluginState);
    if (auto punch = r.optionalObject (root, "punchRange"))
    {
        const auto pr = r.child ("punchRange");
        d.punchRange.startBeat = ProjectFileLimits::beats (pr.requireDouble (*punch, "startBeat"));
        d.punchRange.endBeat = ProjectFileLimits::beats (pr.requireDouble (*punch, "endBeat"));
        d.punchRange.enabled = pr.requireBool (*punch, "enabled");
        d.punchRange.repeats = pr.optionalBool (*punch, "repeats").value_or (false) && ! d.punchRange.enabled;
    }
    if (auto song = r.optionalObject (root, "songRange"))
    {
        const auto sr = r.child ("songRange");
        d.songRange.startBeat = sr.optionalDouble (*song, "startBeat");
        d.songRange.endBeat = sr.optionalDouble (*song, "endBeat");
        for (auto* beat : { &d.songRange.startBeat, &d.songRange.endBeat })
            if (beat->has_value())
                *beat = ProjectFileLimits::beats (**beat);
    }
    if (auto chordTrack = r.optionalObject (root, "chordTrack"))
    {
        // In time order and without overlaps, whatever an edited file says.
        const auto cr = r.child ("chordTrack");
        ChordTrackDocument track;
        if (auto chords = cr.optionalArray (*chordTrack, "chords"))
        {
            for (int i = 0; i < chords->size(); ++i)
            {
                const auto rr = cr.child ("chords").child ("[" + juce::String (i) + "]");
                ChordEvent c;
                c.id = rr.requireUuid ((*chords)[i], "id");
                c.startBeat = ProjectFileLimits::beats (rr.requireDouble ((*chords)[i], "startBeat"));
                c.lengthBeats = ProjectFileLimits::beats (rr.requireDouble ((*chords)[i], "lengthBeats"));
                c.name = rr.requireString ((*chords)[i], "name");
                track.chords.push_back (c);
            }
        }
        track.chords = ChordTrack::normalized (track.chords);
        d.chordTrack = track;
    }
    d.showsChordTrack = d.chordTrack && r.optionalBool (root, "showsChordTrack").value_or (true);
    d.masterExportFileName = r.optionalString (root, "masterExportFileName");
    if (auto settings = r.optionalObject (root, "masterExportSettings"))
        d.masterExportSettings = readExportSettings (r.child ("masterExportSettings"), *settings);
    d.masterExportFolderPath = r.optionalString (root, "masterExportFolderPath");
    d.sampleRate = ProjectFileLimits::sampleRate (r.optionalDouble (root, "sampleRate"));
    d.fadeSettings = readFadeSettings (Reader::get (root, "fadeSettings"));
    d.autosaveOf = r.optionalString (root, "autosaveOf");

    if (r.hasFailed())
        return std::nullopt;
    return d;
}

//==============================================================================
// Encoding
//==============================================================================
namespace
{
using json::set;

juce::var floatVar (float f) { return json::fromFloat (f); }

juce::var colorVar (const ColorDocument& c)
{
    auto o = json::object();
    set (o, "red", c.red);
    set (o, "green", c.green);
    set (o, "blue", c.blue);
    set (o, "opacity", c.opacity);
    return o;
}

juce::var automationVar (const std::vector<VolumeAutomationPoint>& points)
{
    juce::Array<juce::var> items;
    for (const auto& p : points)
    {
        auto o = json::object();
        set (o, "id", p.id);
        set (o, "time", p.time);
        set (o, "level", p.level);
        if (p.curve != 0.0)
            set (o, "curve", p.curve);
        items.add (o);
    }
    return items;
}

juce::var pluginVar (const TrackPluginDescriptor& d)
{
    auto o = json::object();
    set (o, "id", d.id);
    set (o, "name", d.name);
    set (o, "kind", d.kind);
    if (d.bundleURL) set (o, "bundleURL", *d.bundleURL);
    set (o, "componentType", json::integer (d.componentType));
    set (o, "componentSubType", json::integer (d.componentSubType));
    set (o, "componentManufacturer", json::integer (d.componentManufacturer));
    set (o, "componentFlags", json::integer (d.componentFlags));
    if (d.pluginUID) set (o, "pluginUID", *d.pluginUID);
    if (d.version) set (o, "version", *d.version);
    set (o, "enabled", d.enabled);
    auto c = json::object();
    set (c, "ui", d.compatibility.ui);
    set (c, "requestTimeoutMs", json::integer (d.compatibility.requestTimeoutMs));
    if (d.compatibility.notes) set (c, "notes", *d.compatibility.notes);
    set (o, "compatibility", c);
    return o;
}

juce::var pluginsVar (const std::vector<TrackPluginDescriptor>& plugins)
{
    juce::Array<juce::var> items;
    for (const auto& p : plugins)
        items.add (pluginVar (p));
    return items;
}

juce::var fadeCurveVar (const FadeCurve& c)
{
    auto o = json::object();
    switch (c.kind)
    {
        case FadeCurve::Kind::automatic:  set (o, "auto", json::object()); break;
        case FadeCurve::Kind::equalPower: set (o, "equalPower", json::object()); break;
        case FadeCurve::Kind::bend:
        {
            auto b = json::object();
            set (b, "midpoint", c.midpoint);
            set (o, "bend", b);
            break;
        }
    }
    return o;
}

juce::var temposVar (const std::vector<TempoPoint>& points)
{
    juce::Array<juce::var> items;
    for (const auto& p : points)
    {
        auto o = json::object();
        set (o, "tick", json::integer (p.tick));
        set (o, "bpm", p.bpm);
        set (o, "isGradual", p.isGradual);
        items.add (o);
    }
    return items;
}

juce::var meterVar (const MusicalMeter& meter)
{
    auto o = json::object();
    set (o, "beatsPerBar", json::integer (meter.beatsPerBar));
    set (o, "beatUnit", json::integer (meter.beatUnit));
    return o;
}

juce::var clipPitchVar (const ClipPitch& pitch)
{
    auto o = json::object();
    set (o, "cents", json::integer (pitch.cents));
    set (o, "keepsFormants", pitch.keepsFormants);
    return o;
}

juce::var clipTempoVar (const ClipTempo& t)
{
    auto o = json::object();
    set (o, "tempos", temposVar (t.tempos));
    set (o, "origin", t.origin);
    if (! t.follows) set (o, "follows", false);
    if (t.pitch) set (o, "pitch", clipPitchVar (*t.pitch));
    if (t.ara) set (o, "ara", t.ara->id());
    if (t.rendered)
    {
        auto c = json::object();
        set (c, "original", t.rendered->original);
        if (t.rendered->together.size() > 1)
        {
            juce::Array<juce::var> paths;
            for (const auto& path : t.rendered->together)
                paths.add (path);
            set (c, "together", paths);
        }
        if (t.rendered->start) set (c, "start", *t.rendered->start);
        set (c, "duration", t.rendered->duration);
        if (t.rendered->pitch) set (c, "pitch", clipPitchVar (*t.rendered->pitch));
        set (c, "tempos", temposVar (t.rendered->tempos));
        set (c, "offset", t.rendered->offset);
        if (t.rendered->ara)
        {
            set (c, "ara", t.rendered->ara->editID);
            set (c, "araFile", t.rendered->ara->file);
        }
        set (o, "rendered", c);
    }
    return o;
}

juce::var clipVar (const ClipDocument& c)
{
    auto o = json::object();
    set (o, "id", c.id);
    set (o, "startTime", c.startTime);
    set (o, "sourceStartTime", c.sourceStartTime);
    set (o, "duration", c.duration);
    set (o, "originalDuration", c.originalDuration);
    // JSON has no -inf: silence is saved as -144 dB and read back as -inf.
    set (o, "gainDB", std::isfinite (c.gainDB) ? std::min (ClipDocument::maximumGainDB, std::max (-144.0, c.gainDB)) : -144.0);
    set (o, "isMuted", c.isMuted);
    set (o, "fadeInDuration", std::max (0.0, c.fadeInDuration));
    set (o, "fadeOutDuration", std::max (0.0, c.fadeOutDuration));
    set (o, "fadeInCurve", fadeCurveVar (c.fadeInCurve));
    set (o, "fadeOutCurve", fadeCurveVar (c.fadeOutCurve));
    if (c.sourceTakeNumber) set (o, "sourceTakeNumber", json::integer (*c.sourceTakeNumber));
    if (c.tempo) set (o, "tempo", clipTempoVar (*c.tempo));
    set (o, "filePath", c.filePath);
    return o;
}

juce::var midiClipVar (const MIDIClipDocument& c)
{
    auto o = json::object();
    set (o, "id", c.id);
    set (o, "startTick", json::integer (c.startTick));
    set (o, "lengthTicks", json::integer (c.lengthTicks));
    set (o, "contentOffsetTicks", json::integer (c.contentOffsetTicks));
    set (o, "isMuted", c.isMuted);
    juce::Array<juce::var> notes;
    for (const auto& n : c.notes)
        notes.add (juce::Array<juce::var> { json::integer (n.startTick), json::integer (n.lengthTicks),
                                            n.pitch, n.velocity, n.channel, n.isMuted ? 1 : 0 });
    set (o, "notes", notes);
    juce::Array<juce::var> events;
    for (const auto& e : c.events)
        events.add (juce::Array<juce::var> { json::integer (e.tick), e.status, e.data1, e.data2 });
    set (o, "events", events);
    return o;
}

juce::var exportSettingsVar (const ExportSettings& s)
{
    auto o = json::object();
    set (o, "format", s.format);
    set (o, "sampleRate", s.sampleRate);
    set (o, "wavBitDepth", json::integer (s.wavBitDepth));
    set (o, "mp3Mode", s.mp3Mode);
    set (o, "mp3Bitrate", json::integer (s.mp3Bitrate));
    set (o, "mp3VBRQuality", json::integer (s.mp3VBRQuality));
    if (s.rendersInRealTime)   // left out, it is false (also on the Mac)
        set (o, "rendersInRealTime", true);
    return o;
}

juce::var trackVar (const TrackDocument& t)
{
    auto o = json::object();
    set (o, "id", t.id);
    set (o, "kind", t.kind);
    set (o, "name", t.name);
    set (o, "channelMode", t.channelMode);
    set (o, "inputChannelIndex", json::integer (t.inputChannelIndex));
    set (o, "isRecordArmed", t.isRecordArmed);
    set (o, "isMuted", t.isMuted);
    set (o, "isSoloed", t.isSoloed);
    set (o, "isInputMonitoring", t.isInputMonitoring);
    set (o, "volume", floatVar (t.volume));
    set (o, "pan", floatVar (t.pan));
    set (o, "trackHeight", t.trackHeight);
    set (o, "color", colorVar (t.color));
    if (t.folderID) set (o, "folderID", *t.folderID);
    if (t.selectedClipId) set (o, "selectedClipId", *t.selectedClipId);
    juce::Array<juce::var> clips;
    for (const auto& c : t.clips)
        clips.add (clipVar (c));
    set (o, "clips", clips);
    set (o, "plugins", pluginsVar (t.plugins));
    juce::Array<juce::var> sends;
    for (const auto& s : t.fxSends)
    {
        auto so = json::object();
        set (so, "id", s.id);
        set (so, "fxChannelID", s.fxChannelID);
        set (so, "level", floatVar (s.level));
        set (so, "enabled", s.enabled);
        sends.add (so);
    }
    set (o, "fxSends", sends);
    if (t.instrument) set (o, "instrument", pluginVar (*t.instrument));
    juce::Array<juce::var> midiClips;
    for (const auto& c : t.midiClips)
        midiClips.add (midiClipVar (c));
    set (o, "midiClips", midiClips);
    if (t.parentTrackID) set (o, "parentTrackID", *t.parentTrackID);
    set (o, "outputBus", json::integer (t.outputBus));
    if (t.outputDestinationID) set (o, "outputDestinationID", *t.outputDestinationID);
    set (o, "areOutputChannelsHidden", t.areOutputChannelsHidden);
    set (o, "isVolumeAutomationEnabled", t.isVolumeAutomationEnabled);
    set (o, "volumeAutomation", automationVar (t.volumeAutomation));
    set (o, "areTakesShown", t.areTakesShown);
    if (t.armedTakeNumber) set (o, "armedTakeNumber", json::integer (*t.armedTakeNumber));
    return o;
}
} // namespace

std::vector<juce::String> ClipDocument::filePaths() const
{
    std::vector<juce::String> paths { filePath };
    if (playsCopy())
    {
        paths.push_back (tempo->rendered->original);
        paths.insert (paths.end(), tempo->rendered->together.begin(), tempo->rendered->together.end());
        if (tempo->rendered->ara)
            paths.push_back (tempo->rendered->ara->file);
    }
    return paths;
}

void ClipDocument::changeFilePaths (const std::function<juce::String (const juce::String&)>& change)
{
    filePath = change (filePath);
    if (! playsCopy())
        return;
    tempo->rendered->original = change (tempo->rendered->original);
    for (auto& path : tempo->rendered->together)
        path = change (path);
    if (tempo->rendered->ara)
        tempo->rendered->ara->file = change (tempo->rendered->ara->file);
}

int ProjectDocument::versionToWrite() const
{
    // Only what older versions cannot read makes it a newer file.
    int version = tempoMap.isConstant() ? 8 : 9;
    for (const auto& track : tracks)
        for (const auto& clip : track.clips)
        {
            if (clip.araEdit())
                return currentVersion;
            if (clip.pitch() || (clip.playsCopy() && clip.tempo->rendered->start))
                version = 10;
            else if (clip.playsCopy() || ! clip.followsTempo())
                version = std::max (version, 9);
        }
    return version;
}

juce::var ProjectDocument::toVar() const
{
    auto o = json::object();
    set (o, "version", json::integer (versionToWrite()));
    set (o, "pixelsPerSecond", pixelsPerSecond);
    if (selectedTrackId) set (o, "selectedTrackId", *selectedTrackId);
    set (o, "currentTime", currentTime);
    set (o, "timelineScrollTime", timelineScrollTime);
    set (o, "showsBeats", showsBeats);
    set (o, "bpm", tempoMap.startBPM());
    set (o, "meter", meterVar (tempoMap.startMeter()));
    if (! tempoMap.isConstant())
    {
        juce::Array<juce::var> meters;
        for (const auto& change : tempoMap.meters())
        {
            auto item = json::object();
            set (item, "bar", json::integer (change.bar));
            set (item, "meter", meterVar (change.meter));
            meters.add (item);
        }
        auto map = json::object();
        set (map, "tempos", temposVar (tempoMap.tempos()));
        set (map, "meters", meters);
        set (o, "tempoMap", map);
    }
    if (showsTempoTrack || ! tempoMap.isConstant())
        set (o, "showsTempoTrack", showsTempoTrack);
    set (o, "metronomeEnabled", metronomeEnabled);
    set (o, "metronomeTimingOffsetMs", metronomeTimingOffsetMs);
    set (o, "metronomeVolume", metronomeVolume);
    set (o, "masterVolume", floatVar (masterVolume));
    set (o, "isMasterVolumeAutomationEnabled", isMasterVolumeAutomationEnabled);
    set (o, "masterVolumeAutomation", automationVar (masterVolumeAutomation));
    set (o, "manualRecordingCompensationMs", manualRecordingCompensationMs);
    set (o, "waveformVerticalScale", waveformVerticalScale);
    set (o, "trackHeightScale", trackHeightScale);

    juce::Array<juce::var> trackItems;
    for (const auto& t : tracks)
        trackItems.add (trackVar (t));
    set (o, "tracks", trackItems);

    juce::Array<juce::var> folderItems;
    for (const auto& f : folders)
    {
        auto fo = json::object();
        set (fo, "id", f.id);
        set (fo, "name", f.name);
        set (fo, "color", colorVar (f.color));
        set (fo, "isOpen", f.isOpen);
        set (fo, "isMuted", f.isMuted);
        set (fo, "isSoloed", f.isSoloed);
        set (fo, "isGroup", f.isGroup);
        set (fo, "position", json::integer (f.position));
        folderItems.add (fo);
    }
    set (o, "folders", folderItems);

    juce::Array<juce::var> fxItems;
    for (const auto& c : fxChannels)
    {
        auto co = json::object();
        set (co, "id", c.id);
        set (co, "name", c.name);
        set (co, "volume", floatVar (c.volume));
        set (co, "pan", floatVar (c.pan));
        set (co, "isMuted", c.isMuted);
        set (co, "isSoloed", c.isSoloed);
        set (co, "color", colorVar (c.color));
        set (co, "plugins", pluginsVar (c.plugins));
        fxItems.add (co);
    }
    set (o, "fxChannels", fxItems);
    set (o, "masterPlugins", pluginsVar (masterPlugins));

    juce::Array<juce::var> stateItems;
    for (const auto& s : pluginStates)
    {
        auto so = json::object();
        set (so, "pluginID", s.pluginID);
        set (so, "stateData", s.stateData);
        set (so, "format", s.format);
        stateItems.add (so);
    }
    set (o, "pluginStates", stateItems);

    {
        auto p = json::object();
        set (p, "startBeat", punchRange.startBeat);
        set (p, "endBeat", punchRange.endBeat);
        set (p, "enabled", punchRange.enabled);
        set (p, "repeats", punchRange.repeats);
        set (o, "punchRange", p);
    }
    {
        auto s = json::object();
        if (songRange.startBeat) set (s, "startBeat", *songRange.startBeat);
        if (songRange.endBeat) set (s, "endBeat", *songRange.endBeat);
        set (o, "songRange", s);
    }
    if (chordTrack)
    {
        juce::Array<juce::var> chordItems;
        for (const auto& c : chordTrack->chords)
        {
            auto co = json::object();
            set (co, "id", c.id);
            set (co, "startBeat", c.startBeat);
            set (co, "lengthBeats", c.lengthBeats);
            set (co, "name", c.name);
            chordItems.add (co);
        }
        auto ct = json::object();
        set (ct, "chords", chordItems);
        set (o, "chordTrack", ct);
        if (! showsChordTrack)
            set (o, "showsChordTrack", false);
    }
    if (masterExportFileName) set (o, "masterExportFileName", *masterExportFileName);
    if (masterExportSettings) set (o, "masterExportSettings", exportSettingsVar (*masterExportSettings));
    if (masterExportFolderPath) set (o, "masterExportFolderPath", *masterExportFolderPath);
    if (sampleRate) set (o, "sampleRate", *sampleRate);
    if (! fadeSettings.isDefault())
    {
        auto fades = json::object();
        set (fades, "inDuration", fadeSettings.inDuration);
        set (fades, "outDuration", fadeSettings.outDuration);
        set (fades, "inCurve", fadeCurveVar (fadeSettings.inCurve));
        set (fades, "outCurve", fadeCurveVar (fadeSettings.outCurve));
        set (o, "fadeSettings", fades);
    }
    ARAEdits araEdits;   // once each, by ID
    for (const auto& track : tracks)
        for (const auto& clip : track.clips)
            if (const auto edit = clip.araEdit())
                araEdits.emplace (edit->id(), *edit);
    if (! araEdits.empty())
    {
        juce::Array<juce::var> items;
        for (const auto& [id, edit] : araEdits)
            items.add (edit.toVar());
        set (o, "araEdits", items);
    }
    if (autosaveOf) set (o, "autosaveOf", *autosaveOf);
    return o;
}

juce::String ProjectDocument::toJSON() const
{
    return json::write (toVar());
}

juce::String ProjectDocument::contentJSON() const
{
    auto content = *this;
    content.pixelsPerSecond = 0.0;
    content.selectedTrackId.reset();
    content.currentTime = 0.0;
    content.timelineScrollTime = 0.0;
    content.waveformVerticalScale = 0.0;
    content.trackHeightScale = 0.0;
    content.autosaveOf.reset();
    for (auto& track : content.tracks)
        track.selectedClipId.reset();
    return content.toJSON();
}

ProjectDocument ProjectDocument::makeDefault()
{
    ProjectDocument d;
    for (int i = 0; i < 2; ++i)
    {
        TrackDocument t;
        t.id = json::newUuid();
        t.name = "Audio " + juce::String (i + 1);
        t.isRecordArmed = (i == 0);
        t.color = defaultTrackColor (i);
        d.tracks.push_back (t);
    }
    // Each new track becomes the current one, so the last one is selected.
    d.selectedTrackId = d.tracks.back().id;
    return d;
}

} // namespace mydaw
