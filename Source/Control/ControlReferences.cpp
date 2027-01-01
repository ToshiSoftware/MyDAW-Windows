// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ControlReferences.h"

#include "../Audio/ARAClipHost.h"
#include "../Audio/AudioEngine.h"
#include "../BuiltIn/BuiltInCatalog.h"
#include "../Models/MIDITiming.h"
#include "../Models/ProjectState.h"
#include "../Models/Takes.h"

#include <cmath>

namespace mydaw::control
{
namespace Units
{
juce::String meterText (const MusicalMeter& m)
{
    return juce::String (m.beatsPerBar) + "/" + juce::String (m.beatUnit);
}

double secondsOfTicks (double ticks, const ProjectState& state)
{
    return state.tempoMap().seconds (ticks);
}

double ticksOfSeconds (double seconds, const ProjectState& state)
{
    return state.tempoMap().ticks (seconds);
}

static std::optional<juce::int64> wholeNumber (const juce::String& text)
{
    const auto trimmed = text.trim();
    if (trimmed.isEmpty() || ! trimmed.containsOnly ("0123456789-+") || ! trimmed.containsAnyOf ("0123456789"))
        return std::nullopt;
    if (trimmed.length() > 18)   // more digits would overflow
        return std::nullopt;
    return trimmed.getLargeIntValue();
}

/** The last bar a position can name (maximumBar in the Swift source): far
    beyond ProjectFileLimits::maximumSeconds, and its ticks fit in 64 bits. */
constexpr juce::int64 maximumBar = 10000000;

double ticksOfBBT (const juce::String& text, const ProjectState& state, const juce::String& field)
{
    juce::StringArray parts;
    parts.addTokens (text, ":", {});
    for (auto& part : parts)
        part = part.trim();
    const auto bar = parts.isEmpty() ? std::nullopt : wholeNumber (parts[0]);
    if (parts.size() < 1 || parts.size() > 3 || ! bar || *bar < 1 || *bar > maximumBar)
        throw ControlError::invalid (field, "a position like \"5:1:0\" (bar:beat:tick, bar and beat from 1)");
    const auto barHere = state.tempoMap().bar (*bar - 1);
    const auto& m = barHere.meter;
    const auto beat = parts.size() > 1 ? wholeNumber (parts[1]) : std::optional<juce::int64> (1);
    std::optional<double> tick = 0.0;
    if (parts.size() > 2)
        tick = Params::numberFromString (parts[2]);
    const auto ticksPerMeterBeat = MIDITiming::ticksPerMeterBeat (m);
    if (! beat || *beat < 1 || *beat > m.beatsPerBar || ! tick || *tick < 0 || *tick >= (double) ticksPerMeterBeat)
        throw ControlError::invalid (field, "a position like \"5:1:0\": beat 1-" + juce::String (m.beatsPerBar) + " in "
                                                + meterText (m) + ", tick 0-" + juce::String (ticksPerMeterBeat - 1));
    return (double) (barHere.startTick + (*beat - 1) * ticksPerMeterBeat) + *tick;
}

double secondsFrom (const juce::var& value, const ProjectState& state, const juce::String& field)
{
    const double perBeat = (double) MIDITiming::ticksPerBeat;
    double seconds = 0.0;
    if (value.isString())
    {
        const auto text = value.toString();
        if (auto beats = Params::numberFromString (text))
            seconds = secondsOfTicks (*beats * perBeat, state);
        else
            seconds = secondsOfTicks (ticksOfBBT (text, state, field), state);
    }
    else if (Params::isNumber (value))
    {
        seconds = secondsOfTicks ((double) value * perBeat, state);
    }
    else if (auto* object = value.getDynamicObject())
    {
        const auto sec = object->getProperty ("sec");
        const auto beat = object->getProperty ("beat");
        const auto tick = object->getProperty ("tick");
        const auto bbt = object->getProperty ("bbt");
        if (Params::isNumber (sec))
            seconds = (double) sec;
        else if (Params::isNumber (beat))
            seconds = secondsOfTicks ((double) beat * perBeat, state);
        else if (Params::isNumber (tick))
            seconds = secondsOfTicks ((double) tick, state);
        else if (bbt.isString())
            seconds = secondsOfTicks (ticksOfBBT (bbt.toString(), state, field), state);
        else
            throw ControlError::invalid (field, "a position: {\"sec\":...}, {\"beat\":...}, {\"tick\":...} or {\"bbt\":\"bar:beat:tick\"}");
    }
    else
    {
        throw ControlError::invalid (field, "a position (\"bar:beat:tick\", quarter-note beats, or {\"sec\":...})");
    }
    if (! std::isfinite (seconds) || seconds < 0)
        throw ControlError::invalid (field, "a position at or after the start");
    if (seconds > ProjectFileLimits::maximumSeconds)
        throw ControlError::invalid (field, "a position within the project's length limit");
    return seconds;
}

std::optional<double> position (const Params& params, const juce::String& key, const ProjectState& state)
{
    const auto value = params.raw (key);
    if (value.isVoid())
        return std::nullopt;
    return secondsFrom (value, state, key);
}

juce::String bbtText (double ticks, const ProjectState& state)
{
    const auto position = state.tempoMap().position (std::max<juce::int64> (0, (juce::int64) std::floor (ticks)));
    return juce::String (position.bar + 1) + ":" + juce::String (position.beat + 1) + ":" + juce::String (position.tick);
}

juce::var positionJSON (double seconds, const ProjectState& state)
{
    const double ticks = ticksOfSeconds (seconds, state);
    return obj ({ { "sec", rounded (seconds, 3) },
                  { "beat", rounded (ticks / (double) MIDITiming::ticksPerBeat, 3) },
                  { "bbt", bbtText (ticks, state) } });
}

juce::var positionJSONOfTicks (juce::int64 ticks, const ProjectState& state)
{
    return positionJSON (secondsOfTicks ((double) ticks, state), state);
}

double decibels (double gain)
{
    if (gain <= 0)
        return -std::numeric_limits<double>::infinity();
    return rounded (20.0 * std::log10 (gain), 2);
}

float gainOfDecibels (double db)
{
    return std::isinf (db) && db < 0 ? 0.0f : (float) std::pow (10.0, db / 20.0);
}

std::optional<double> decibels (const Params& params, const juce::String& key)
{
    const auto value = params.raw (key);
    if (value.isVoid())
        return std::nullopt;
    if (value.isString())
    {
        const auto text = value.toString().trim().toLowerCase();
        if (text == "-inf" || text == "-infinity" || text == juce::String::fromUTF8 ("-\xe2\x88\x9e"))
            return -std::numeric_limits<double>::infinity();
    }
    std::optional<double> number;
    try
    {
        number = params.number (key);
    }
    catch (const ControlError&)
    {
    }
    if (! number || ! std::isfinite (*number))
        throw ControlError::invalid (key, "a level in dB (a number or \"-inf\")");
    return number;
}
} // namespace Units

// ---------------------------------------------------------------------------

namespace References
{
bool isUUID (const juce::String& text)
{
    if (text.length() != 36)
        return false;
    for (int i = 0; i < 36; ++i)
    {
        const auto ch = text[i];
        if (i == 8 || i == 13 || i == 18 || i == 23)
        {
            if (ch != '-')
                return false;
        }
        else if (! juce::CharacterFunctions::isLetterOrDigit (ch) || juce::String ("0123456789abcdefABCDEF").indexOfChar (ch) < 0)
        {
            return false;
        }
    }
    return true;
}

std::vector<TrackDocument*> arrangerTracks (ProjectState& state)
{
    std::vector<TrackDocument*> result;
    for (const auto& row : state.rows())
        if (! row.isFolder)
            if (auto* t = state.track (row.id); t != nullptr && ! Takes::isTake (*t))
                result.push_back (t);
    return result;
}

std::vector<TrackFolderDocument*> folders (ProjectState& state)
{
    std::vector<TrackFolderDocument*> result;
    for (const auto& row : state.rows())
        if (row.isFolder)
            if (auto* f = state.folder (row.id))
                result.push_back (f);
    return result;
}

std::optional<int> arrangerIndex (const TrackDocument& track, ProjectState& state)
{
    const auto list = arrangerTracks (state);
    for (size_t i = 0; i < list.size(); ++i)
        if (list[i]->id == track.id)
            return (int) i + 1;
    return std::nullopt;
}

static juce::var names (const std::vector<TrackDocument*>& list)
{
    juce::StringArray result;
    for (auto* t : list)
        result.add (t->name);
    return strings (result);
}

TrackDocument& track (const juce::var& value, ProjectState& state, const juce::String& field)
{
    const auto arranger = arrangerTracks (state);
    const auto count = juce::String ((int) arranger.size());
    if (Params::isNumber (value))
    {
        const double number = value;
        const auto index = (juce::int64) number;
        if ((double) index != number || index < 1 || index > (juce::int64) arranger.size())
            throw ControlError (ControlError::Reason::notFound,
                                "No track number " + value.toString() + " (there are " + count + " tracks, numbered from 1).", field);
        return *arranger[(size_t) index - 1];
    }
    if (! value.isString())
        throw ControlError::invalid (field, "a track ID, number (from 1) or name");
    const auto text = value.toString();
    if (isUUID (text))
    {
        for (auto& t : state.document().tracks)
            if (t.id.equalsIgnoreCase (text) && ! Takes::isTake (t))
                return t;
        throw ControlError (ControlError::Reason::notFound, "No track with ID " + text + ".", field);
    }
    if (text.containsOnly ("0123456789") && text.isNotEmpty())
    {
        const auto index = text.getLargeIntValue();
        if (index >= 1 && index <= (juce::int64) arranger.size())
            return *arranger[(size_t) index - 1];
    }
    std::vector<TrackDocument*> matches;
    for (auto& t : state.document().tracks)
        if (t.name == text && ! Takes::isTake (t))
            matches.push_back (&t);
    if (matches.size() == 1)
        return *matches.front();
    if (matches.empty())
        throw ControlError (ControlError::Reason::notFound, "No track named \"" + text + "\".", field, {},
                            obj ({ { "tracks", names (arranger) } }));
    auto candidates = arr();
    for (auto* match : matches)
    {
        const auto index = arrangerIndex (*match, state);
        append (candidates, obj ({ { "id", match->id }, { "index", index ? juce::var (*index) : juce::var() } }));
    }
    throw ControlError (ControlError::Reason::invalidParams,
                        "Several tracks are named \"" + text + "\"; give the ID or number instead.", field, {},
                        obj ({ { "candidates", candidates } }));
}

TrackDocument& track (const Params& params, ProjectState& state, const juce::String& key)
{
    const auto value = params.raw (key);
    if (value.isVoid())
        throw ControlError::missing (key);
    return track (value, state, key);
}

TrackDocument& take (const Params& params, ProjectState& state, const juce::String& key)
{
    if (! params.has (key))
        throw ControlError::missing (key);
    return take (params, key, track (params, state), state);
}

TrackDocument& take (const Params& params, const juce::String& key, const TrackDocument& parent, ProjectState& state)
{
    auto& doc = state.document();
    const auto takes = Takes::indicesOf (doc, parent.id);
    if (takes.empty())
        throw ControlError (ControlError::Reason::invalidParams, "Track \"" + parent.name + "\" is not in take mode.", "track",
                            "take.enable turns it on.");
    const auto number = params.integer (key);
    if (! number)
        throw ControlError::missing (key);
    auto numbers = arr();
    for (const auto index : takes)
    {
        if (Takes::number (doc.tracks[index]) == *number)
            return doc.tracks[index];
        append (numbers, Takes::number (doc.tracks[index]));
    }
    throw ControlError (ControlError::Reason::notFound, "Track \"" + parent.name + "\" has no take " + juce::String (*number) + ".", key, {},
                        obj ({ { "takes", numbers } }));
}

FXChannelDocument& fxChannel (const juce::var& value, ProjectState& state, const juce::String& field)
{
    auto& channels = state.document().fxChannels;
    juce::StringArray channelNames;
    for (const auto& c : channels)
        channelNames.add (c.name);
    if (Params::isNumber (value))
    {
        const auto index = (juce::int64) (double) value;
        if (index < 1 || index > (juce::int64) channels.size())
            throw ControlError (ControlError::Reason::notFound,
                                "No FX channel number " + value.toString() + " (there are " + juce::String ((int) channels.size()) + ").", field);
        return channels[(size_t) index - 1];
    }
    if (! value.isString())
        throw ControlError::invalid (field, "an FX channel ID, number (from 1) or name");
    const auto text = value.toString();
    for (auto& c : channels)
        if (c.id.equalsIgnoreCase (text))
            return c;
    for (auto& c : channels)
        if (c.name == text)
            return c;
    throw ControlError (ControlError::Reason::notFound, "No FX channel \"" + text + "\".", field, {},
                        obj ({ { "fx", strings (channelNames) } }));
}

TrackFolderDocument& folder (const juce::var& value, ProjectState& state, const juce::String& field)
{
    const auto list = folders (state);
    juce::StringArray folderNames;
    for (auto* f : list)
        folderNames.add (f->name);
    if (Params::isNumber (value))
    {
        const auto index = (juce::int64) (double) value;
        if (index < 1 || index > (juce::int64) list.size())
            throw ControlError (ControlError::Reason::notFound,
                                "No folder number " + value.toString() + " (there are " + juce::String ((int) list.size()) + ").", field);
        return *list[(size_t) index - 1];
    }
    if (! value.isString())
        throw ControlError::invalid (field, "a folder ID, number (from 1) or name");
    const auto text = value.toString();
    for (auto* f : list)
        if (f->id.equalsIgnoreCase (text))
            return *f;
    for (auto* f : list)
        if (f->name == text)
            return *f;
    throw ControlError (ControlError::Reason::notFound, "No folder \"" + text + "\".", field, {},
                        obj ({ { "folders", strings (folderNames) } }));
}

TrackDocument& bus (const juce::var& value, ProjectState& state, const juce::String& field)
{
    if (! value.isString())
        throw ControlError::invalid (field, "a bus ID or name");
    const auto text = value.toString();
    const auto list = state.buses();
    for (auto* b : list)
        if (b->id.equalsIgnoreCase (text))
            return *b;
    for (auto* b : list)
        if (b->name == text)
            return *b;
    throw ControlError (ControlError::Reason::notFound, "No bus \"" + text + "\".", field, {},
                        obj ({ { "buses", names (list) } }));
}

TrackPluginDescriptor plugin (const juce::String& text, const std::vector<TrackPluginDescriptor>& list,
                              const juce::String& kindName, const juce::String& field)
{
    for (const auto& p : list)
        if (p.name == text)
            return p;
    const auto lowered = text.toLowerCase();
    std::vector<const TrackPluginDescriptor*> shortMatches, partial;
    for (const auto& p : list)
    {
        if (ProjectState::trackName (p).toLowerCase() == lowered || p.name.toLowerCase() == lowered)
            shortMatches.push_back (&p);
        if (p.name.toLowerCase().contains (lowered))
            partial.push_back (&p);
    }
    if (shortMatches.size() == 1)
        return *shortMatches.front();
    if (partial.size() == 1)
        return *partial.front();
    const auto& candidates = shortMatches.empty() ? partial : shortMatches;
    if (candidates.empty())
        throw ControlError (ControlError::Reason::notFound, "No " + kindName + " named \"" + text + "\".", field,
                            "plugin.list_available lists them.");
    juce::StringArray candidateNames;
    for (size_t i = 0; i < candidates.size() && i < 20; ++i)
        candidateNames.add (candidates[i]->name);
    throw ControlError (ControlError::Reason::invalidParams, "Several " + kindName + "s match \"" + text + "\"; give the full name.",
                        field, {}, obj ({ { "candidates", strings (candidateNames) } }));
}
} // namespace References

// ---------------------------------------------------------------------------

namespace Colors
{
std::optional<ColorDocument> color (const Params& params, const juce::String& key)
{
    const auto value = params.string (key);
    if (! value)
        return std::nullopt;
    const auto text = value->trim().toLowerCase();
    struct Named { const char* name; double r, g, b; };
    static const Named named[] = {
        { "blue", 0.20, 0.60, 1.00 },   { "cyan", 0.35, 0.80, 0.95 },   { "gray", 0.60, 0.62, 0.66 },
        { "green", 0.25, 0.85, 0.60 },  { "orange", 1.00, 0.65, 0.15 }, { "pink", 0.95, 0.50, 0.75 },
        { "purple", 0.70, 0.45, 0.95 }, { "red", 0.90, 0.30, 0.30 },    { "yellow", 0.95, 0.85, 0.25 },
    };
    juce::StringArray namesList;
    for (const auto& n : named)
    {
        if (text == n.name)
            return ColorDocument { n.r, n.g, n.b, 1.0 };
        namesList.add (n.name);
    }
    const auto hex = text.startsWithChar ('#') ? text.substring (1) : text;
    if (hex.length() != 6 || ! hex.containsOnly ("0123456789abcdef"))
        throw ControlError::invalid (key, "\"#RRGGBB\" or one of " + namesList.joinIntoString (", "));
    const int rgb = hex.getHexValue32();
    return ColorDocument { ((rgb >> 16) & 0xFF) / 255.0, ((rgb >> 8) & 0xFF) / 255.0, (rgb & 0xFF) / 255.0, 1.0 };
}
} // namespace Colors

// ---------------------------------------------------------------------------

namespace StateSerializer
{
double pan (double value) { return rounded (value * 100.0, 1); }

juce::var transport (ProjectState& state)
{
    auto& engine = state.engine();
    return obj ({ { "playing", engine.isPlaying() },
                  { "recording", engine.isRecording() || engine.isRecordPass() },
                  { "position", Units::positionJSON (state.currentTime(), state) } });
}

juce::var plugins (const std::vector<TrackPluginDescriptor>& list, bool full)
{
    auto result = arr();
    for (size_t i = 0; i < list.size(); ++i)
    {
        const auto& p = list[i];
        if (! full)
        {
            append (result, p.enabled ? p.name : p.name + " (off)");
            continue;
        }
        append (result, obj ({ { "slot", (int) i + 1 }, { "id", p.id }, { "name", p.name },
                               { "format", p.kind == "VST3" ? "VST3" : (BuiltIn::isBuiltIn (p) ? "built-in" : "AU") },
                               { "enabled", p.enabled } }));
    }
    return result;
}

juce::String outputName (const TrackDocument& t, ProjectState& state)
{
    if (t.outputDestinationID)
        if (auto* destination = state.track (*t.outputDestinationID))
            return destination->name;
    return "MASTER";
}

std::optional<std::pair<double, double>> contentRange (const TrackDocument& t, ProjectState& state)
{
    std::optional<std::pair<double, double>> range;
    auto include = [&range] (double start, double end)
    {
        if (! range)
            range = std::make_pair (start, end);
        else
            range = std::make_pair (std::min (range->first, start), std::max (range->second, end));
    };
    for (const auto& c : t.clips)
        include (c.startTime, c.startTime + c.duration);
    for (const auto& c : t.midiClips)
        include (Units::secondsOfTicks ((double) c.startTick, state), Units::secondsOfTicks ((double) (c.startTick + c.lengthTicks), state));
    return range;
}

juce::var audioClip (const ClipDocument& clip, int index, ProjectState& state)
{
    auto entry = obj ({ { "index", index },
                  { "id", clip.id },
                  { "start", Units::positionJSON (clip.startTime, state) },
                  { "end", Units::positionJSON (clip.startTime + clip.duration, state) },
                  { "lengthSec", rounded (clip.duration, 3) },
                  { "gainDB", clip.gainDB },
                  { "mute", clip.isMuted },
                  { "fadeInSec", clip.fadeInDuration },
                  { "fadeOutSec", clip.fadeOutDuration },
                  { "file", clip.filePath.fromLastOccurrenceOf ("/", false, false).fromLastOccurrenceOf ("\\", false, false) } });
    if (clip.sourceTakeNumber)
        set (entry, "sourceTake", *clip.sourceTakeNumber);
    set (entry, "followsTempo", clip.followsTempo());
    if (clip.isStretched())
        set (entry, "stretched", true);
    if (const auto pitch = clip.pitch())
    {
        set (entry, "pitchSemitones", (double) pitch->cents / 100.0);
        set (entry, "keepsFormants", pitch->keepsFormants);
    }
    // By hand, in a plug-in's window: no command changes that.
    if (const auto edit = clip.araEdit())
        set (entry, "editedWith", ARAPlugin::nameOf (edit->plugin()));
    return entry;
}

juce::var midiClip (const MIDIClipDocument& clip, int index, ProjectState& state)
{
    return obj ({ { "index", index },
                  { "id", clip.id },
                  { "start", Units::positionJSONOfTicks (clip.startTick, state) },
                  { "end", Units::positionJSONOfTicks (clip.startTick + clip.lengthTicks, state) },
                  { "lengthTicks", clip.lengthTicks },
                  { "mute", clip.isMuted },
                  { "notes", (int) clip.notes.size() } });
}

juce::var track (const TrackDocument& t, std::optional<int> index, ProjectState& state, bool full)
{
    auto entry = obj ({ { "id", t.id },
                        { "name", t.name },
                        { "kind", t.kind },
                        { "volumeDB", Units::decibels (t.volume) },
                        { "pan", pan (t.pan) },
                        { "mute", t.isMuted },
                        { "solo", t.isSoloed },
                        { "output", outputName (t, state) } });
    if (index)
        set (entry, "index", *index);
    if (t.kind == "audio")
    {
        set (entry, "channels", t.channelMode == "Mono" ? "mono" : "stereo");
        set (entry, "input", t.inputChannelIndex + 1);
        if (! state.engine().hasInput (t))
            set (entry, "inputMissing", true);
        set (entry, "recordArmed", t.isRecordArmed);
        set (entry, "inputMonitor", t.isInputMonitoring);
        set (entry, "clips", (int) t.clips.size());
        const auto& doc = std::as_const (state).document();
        if (const auto indices = Takes::indicesOf (doc, t.id); ! indices.empty())
        {
            auto numbers = arr();
            for (const auto i : indices)
                append (numbers, Takes::number (doc.tracks[i]));
            auto takes = obj ({ { "numbers", numbers } });
            if (const auto* armed = Takes::armedTake (doc, t.id))
                set (takes, "recordArmed", Takes::number (*armed));
            if (const auto* soloed = Takes::soloedTake (doc, t.id))
                set (takes, "solo", Takes::number (*soloed));
            set (entry, "takes", takes);
        }
    }
    if (t.kind == "instrument")
    {
        set (entry, "instrument", t.instrument ? juce::var (t.instrument->name) : juce::var());
        set (entry, "recordArmed", t.isRecordArmed);
        set (entry, "midiClips", (int) t.midiClips.size());
    }
    if (t.folderID)
        if (auto* f = state.folder (*t.folderID))
        {
            set (entry, "folder", f->name);
            if (f->isGroup && t.kind == "audio")
                set (entry, "group", true);
        }
    if (state.isMutedByFolder (t))
        set (entry, "mutedByFolder", true);
    if (t.isVolumeAutomationEnabled)
        set (entry, "volumeAutomation", true);
    set (entry, "inserts", plugins (t.plugins, full));

    auto sends = obj();
    bool anySend = false;
    for (const auto& send : t.fxSends)
    {
        if (! send.enabled)
            continue;
        for (const auto& channel : state.document().fxChannels)
            if (channel.id == send.fxChannelID)
            {
                set (sends, channel.name, Units::decibels (send.level));
                anySend = true;
            }
    }
    if (anySend)
        set (entry, "sends", sends);

    if (auto range = contentRange (t, state))
        set (entry, "range", obj ({ { "start", Units::positionJSON (range->first, state) },
                                    { "end", Units::positionJSON (range->second, state) } }));
    if (full)
    {
        auto clips = arr();
        for (size_t i = 0; i < t.clips.size(); ++i)
            append (clips, audioClip (t.clips[i], (int) i + 1, state));
        set (entry, "clipList", clips);
        auto midiClips = arr();
        for (size_t i = 0; i < t.midiClips.size(); ++i)
            append (midiClips, midiClip (t.midiClips[i], (int) i + 1, state));
        set (entry, "midiClipList", midiClips);
    }
    return entry;
}

juce::var tempoMap (ProjectState& s)
{
    const auto& map = s.tempoMap();
    auto tempos = arr();
    for (size_t i = 0; i < map.tempos().size(); ++i)
    {
        const auto& point = map.tempos()[i];
        append (tempos, obj ({ { "at", Units::positionJSONOfTicks (point.tick, s) }, { "bpm", point.bpm },
                               { "gradual", point.isGradual && i + 1 < map.tempos().size() } }));
    }
    auto meters = arr();
    for (const auto& change : map.meters())
        append (meters, obj ({ { "bar", change.bar + 1 }, { "meter", Units::meterText (change.meter) } }));
    return obj ({ { "bpm", map.startBPM() }, { "meter", Units::meterText (map.startMeter()) }, { "tempos", tempos }, { "meters", meters } });
}

juce::var state (ProjectState& s, bool full)
{
    auto result = obj ({ { "projectOpen", s.isProjectOpen() }, { "transport", transport (s) } });
    if (! s.isProjectOpen())
        return result;
    const auto& doc = s.document();

    auto project = obj ({ { "name", s.openProjectName() },
                          { "path", s.projectFile().getFullPathName() },
                          { "bpm", doc.tempoMap.startBPM() },
                          { "meter", Units::meterText (doc.tempoMap.startMeter()) },
                          { "sampleRate", s.engine().sampleRate() },
                          { "metronome", doc.metronomeEnabled } });
    // Only when the song has more than the start's; see project.get_tempo_map.
    if (! doc.tempoMap.isConstant())
        set (project, "tempoMap", tempoMap (s));
    auto songRange = obj();
    if (auto start = s.songStartTime())
        set (songRange, "start", Units::positionJSON (*start, s));
    if (auto end = s.songEndTime())
        set (songRange, "end", Units::positionJSON (*end, s));
    set (project, "songRange", songRange);
    set (project, "chords", doc.chordTrack ? chordsJSON (s) : juce::var());
    const auto perBeat = (double) MIDITiming::ticksPerBeat;
    set (project, "punch", obj ({ { "enabled", doc.punchRange.enabled },
                                  { "repeat", doc.punchRange.repeats },
                                  { "start", Units::positionJSONOfTicks ((juce::int64) (doc.punchRange.startBeat * perBeat), s) },
                                  { "end", Units::positionJSONOfTicks ((juce::int64) (doc.punchRange.endBeat * perBeat), s) } }));
    set (result, "project", project);

    auto folderList = arr();
    const auto folderPointers = References::folders (s);
    for (size_t i = 0; i < folderPointers.size(); ++i)
    {
        const auto* f = folderPointers[i];
        append (folderList, obj ({ { "index", (int) i + 1 }, { "id", f->id }, { "name", f->name }, { "group", f->isGroup },
                                   { "open", f->isOpen }, { "mute", f->isMuted }, { "solo", f->isSoloed } }));
    }
    set (result, "folders", folderList);

    auto tracks = arr();
    const auto arranger = References::arrangerTracks (s);
    for (size_t i = 0; i < arranger.size(); ++i)
        append (tracks, track (*arranger[i], (int) i + 1, s, full));
    set (result, "tracks", tracks);

    auto buses = arr();
    for (const auto& t : doc.tracks)
        if (t.kind == "bus")
            append (buses, track (t, std::nullopt, s, full));
    set (result, "buses", buses);

    auto fx = arr();
    for (size_t i = 0; i < doc.fxChannels.size(); ++i)
    {
        const auto& channel = doc.fxChannels[i];
        append (fx, obj ({ { "index", (int) i + 1 }, { "id", channel.id }, { "name", channel.name },
                           { "volumeDB", Units::decibels (channel.volume) }, { "pan", pan (channel.pan) },
                           { "mute", channel.isMuted }, { "solo", channel.isSoloed },
                           { "inserts", plugins (channel.plugins, full) } }));
    }
    set (result, "fx", fx);
    set (result, "master", obj ({ { "volumeDB", Units::decibels (doc.masterVolume) },
                                  { "inserts", plugins (doc.masterPlugins, full) } }));
    return result;
}
} // namespace StateSerializer
} // namespace mydaw::control
