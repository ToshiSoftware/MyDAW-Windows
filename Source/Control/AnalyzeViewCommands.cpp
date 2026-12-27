// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Analysis, view and MIDI file export (AnalyzeViewCommands.swift;
// docs/AI_CONTROL_PLAN §5.6, §5.13, §5.14). The analysis runs on the message
// thread here (handlers are synchronous); a song takes about a second.

#include "AudioAnalysis.h"
#include "CommandHelpers.h"
#include "../Models/NoteEditing.h"
#include "../Models/PianoRollController.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <cmath>

namespace mydaw::control
{
namespace
{
juce::File fileFrom (const juce::String& text, const juce::String& field)
{
    auto path = text.trim();
    if (path.startsWith ("~"))
        path = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName() + path.substring (1);
    if (! juce::File::isAbsolutePath (path))
        throw ControlError::invalid (field, "an absolute path");
    return juce::File (path);
}

AudioAnalysis analyzeOrThrow (const juce::File& file, double start, std::optional<double> duration, const juce::String& field)
{
    juce::String error;
    auto result = AudioAnalysis::analyze (file, start, duration, error);
    if (! result)
        throw ControlError (ControlError::Reason::invalidParams, error, field);
    return *result;
}

void writeVariableLength (juce::MemoryOutputStream& out, juce::int64 value)
{
    value = std::max ((juce::int64) 0, value);
    std::vector<juce::uint8> bytes { (juce::uint8) (value & 0x7F) };
    value >>= 7;
    while (value > 0)
    {
        bytes.insert (bytes.begin(), (juce::uint8) ((value & 0x7F) | 0x80));
        value >>= 7;
    }
    out.write (bytes.data(), bytes.size());
}

struct SMF
{
    juce::MemoryBlock data;
    int notes = 0;
};

/** Format 0, one track: what the clip plays, from offset ticks (MIDIClip export in the Mac version). */
SMF smfData (const MIDIClipDocument& clip, const juce::String& name, juce::int64 offset, double bpm, const MusicalMeter& meter)
{
    struct Event
    {
        juce::int64 tick;
        int order;   // at one tick, note-offs before the rest
        std::vector<juce::uint8> bytes;
    };
    std::vector<Event> events;
    const auto visibleStart = clip.contentOffsetTicks, visibleEnd = clip.contentOffsetTicks + clip.lengthTicks;
    auto toFile = [&] (juce::int64 contentTick) { return NoteEditing::timelineTick (clip, contentTick) - clip.startTick + offset; };
    SMF smf;
    for (const auto& note : clip.notes)
    {
        if (note.isMuted || note.startTick < visibleStart || note.startTick >= visibleEnd)
            continue;
        ++smf.notes;
        const auto on = toFile (note.startTick);
        const auto off = std::min (toFile (note.startTick + note.lengthTicks), toFile (visibleEnd));
        const auto channel = (juce::uint8) (note.channel & 0x0F);
        events.push_back ({ on, 1, { (juce::uint8) (0x90 | channel), (juce::uint8) note.pitch, (juce::uint8) note.velocity } });
        events.push_back ({ std::max (on + 1, off), 0, { (juce::uint8) (0x80 | channel), (juce::uint8) note.pitch, 0x40 } });
    }
    for (const auto& event : clip.events)
    {
        if (event.tick < visibleStart || event.tick >= visibleEnd)
            continue;
        const int high = event.status & 0xF0;
        const bool twoBytes = high == 0xC0 || high == 0xD0;
        std::vector<juce::uint8> bytes { (juce::uint8) event.status, (juce::uint8) event.data1 };
        if (! twoBytes)
            bytes.push_back ((juce::uint8) event.data2);
        events.push_back ({ toFile (event.tick), 2, bytes });
    }
    std::stable_sort (events.begin(), events.end(), [] (const Event& a, const Event& b)
                      { return a.tick != b.tick ? a.tick < b.tick : a.order < b.order; });

    juce::MemoryOutputStream track;
    const auto title = name.toUTF8();
    const auto titleLength = std::min ((int) std::strlen (title.getAddress()), 120);
    track.write ("\x00\xFF\x03", 3);
    writeVariableLength (track, titleLength);
    track.write (title.getAddress(), (size_t) titleLength);
    const auto tempo = (int) std::round (60000000.0 / juce::jlimit (20.0, 400.0, bpm));
    const juce::uint8 tempoBytes[] = { 0x00, 0xFF, 0x51, 0x03, (juce::uint8) ((tempo >> 16) & 0xFF),
                                       (juce::uint8) ((tempo >> 8) & 0xFF), (juce::uint8) (tempo & 0xFF) };
    track.write (tempoBytes, sizeof (tempoBytes));
    const juce::uint8 meterBytes[] = { 0x00, 0xFF, 0x58, 0x04, (juce::uint8) meter.beatsPerBar,
                                       (juce::uint8) (meter.beatUnit == 8 ? 3 : 2), 24, 8 };
    track.write (meterBytes, sizeof (meterBytes));
    juce::int64 last = 0;
    for (const auto& event : events)
    {
        writeVariableLength (track, event.tick - last);
        track.write (event.bytes.data(), event.bytes.size());
        last = event.tick;
    }
    track.write ("\x00\xFF\x2F\x00", 4);

    juce::MemoryOutputStream out (smf.data, false);
    out.write ("MThd", 4);
    const juce::uint8 header[] = { 0, 0, 0, 6, 0, 0, 0, 1 };
    out.write (header, sizeof (header));
    const int division = (int) MIDITiming::ticksPerBeat;
    out.writeByte ((char) (division >> 8));
    out.writeByte ((char) (division & 0xFF));
    out.write ("MTrk", 4);
    const auto length = (juce::uint32) track.getDataSize();
    const juce::uint8 lengthBytes[] = { (juce::uint8) (length >> 24), (juce::uint8) (length >> 16),
                                        (juce::uint8) (length >> 8), (juce::uint8) length };
    out.write (lengthBytes, sizeof (lengthBytes));
    out.write (track.getData(), track.getDataSize());
    out.flush();
    return smf;
}

juce::DocumentWindow* mainWindow()
{
    auto& desktop = juce::Desktop::getInstance();
    juce::DocumentWindow* fallback = nullptr;
    for (int i = 0; i < desktop.getNumComponents(); ++i)
        if (auto* window = dynamic_cast<juce::DocumentWindow*> (desktop.getComponent (i)))
        {
            if (! window->isVisible())
                continue;
            if (window->getName().contains ("MyDAW"))
                return window;
            if (fallback == nullptr)
                fallback = window;
        }
    return fallback;
}
} // namespace

void registerAnalyzeViewCommands (CommandRegistry& registry)
{
    // analyze.* ----------------------------------------------------------------------

    registry.add ({ "analyze.file",
                    "Measures an audio file (e.g. one written by export.mix): length, sample peak (dBFS), RMS, integrated loudness (LUFS), short-term maximum, loudness range, silences. Optional start / length in seconds.",
                    Schema::properties ({
                        { "path", Schema::string ("Absolute path of the audio file.") },
                        { "start_sec", Schema::number ("Start in the file (seconds).") },
                        { "length_sec", Schema::number ("Length to measure (seconds).") } }),
                    { "path" }, Attribute::longRunning, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto file = fileFrom (c.params.requiredString ("path"), "path");
                        if (! file.existsAsFile())
                            throw ControlError (ControlError::Reason::notFound, "No file at " + file.getFullPathName() + ".", "path");
                        const auto result = analyzeOrThrow (file, c.params.number ("start_sec").value_or (0.0),
                                                            c.params.number ("length_sec"), "path");
                        auto json = result.json();
                        set (json, "path", file.getFullPathName());
                        return json;
                    } });

    registry.add ({ "analyze.clip",
                    "Measures the audio an audio clip plays (its part of the file, before clip gain and fades): peak, RMS, loudness, silences (positions in seconds from the clip's start).",
                    Schema::properties ({ { "clip", clipSchema() }, { "track", Schema::track() }, { "take", takeSchema() } }),
                    { "clip" }, Attribute::needsProject | Attribute::longRunning, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto ref = audioClipRef (c.params, state);
                        auto* track = state.track (ref.first);
                        auto* clip = track != nullptr ? findByID (track->clips, ref.second) : nullptr;
                        if (clip == nullptr)
                            throw ControlError (ControlError::Reason::notFound, "No such clip.", "clip");
                        const auto file = ProjectState::resolvePath (clip->filePath, state.projectFolder());
                        if (! file.existsAsFile())
                            throw ControlError (ControlError::Reason::notFound, "The clip's file is missing.");
                        const auto result = analyzeOrThrow (file, clip->sourceStartTime, clip->duration, "clip");
                        auto json = result.json();
                        auto silences = arr();
                        for (size_t i = 0; i < result.silences.size() && i < 50; ++i)
                            append (silences, obj ({
                                { "startSec", std::round ((result.silences[i].first - clip->sourceStartTime) * 100.0) / 100.0 },
                                { "endSec", std::round ((result.silences[i].second - clip->sourceStartTime) * 100.0) / 100.0 } }));
                        set (json, "silences", silences);
                        set (json, "clip", clipJSON (*clip, *track, state));
                        set (json, "clipGainDB", clip->gainDB);
                        return json;
                    } });

    // view.* -------------------------------------------------------------------------

    registry.add ({ "view.open_piano_roll", "Opens a MIDI clip in the piano roll (the bottom panel), as a double-click does.",
                    Schema::properties ({ { "clip", midiClipSchema() }, { "track", Schema::track() } }),
                    { "clip" }, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto ref = midiClipRef (c.params, state);
                        state.openPianoRoll (ref.first, ref.second);
                        auto* track = state.track (ref.first);
                        auto* clip = track != nullptr ? findByID (track->midiClips, ref.second) : nullptr;
                        if (clip == nullptr)
                            throw ControlError (ControlError::Reason::notFound, "No such MIDI clip.", "clip");
                        return obj ({ { "opened", midiClipJSON (*clip, *track, state) } });
                    } });

    registry.add ({ "view.show_panel", "Shows the mixer or the piano roll in the bottom panel.",
                    Schema::properties ({ { "panel", Schema::string ("mixer or piano_roll.", { "mixer", "piano_roll" }) } }),
                    { "panel" }, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto panel = c.params.requiredString ("panel");
                        if (panel == "mixer")
                            state.setBottomPanel (ProjectState::BottomPanel::mixer);
                        else if (panel == "piano_roll")
                        {
                            if (state.pianoRoll().clip() == nullptr)
                                throw ControlError (ControlError::Reason::invalidParams, "No clip is open in the piano roll.", {},
                                                    "Use view.open_piano_roll.");
                            state.setBottomPanel (ProjectState::BottomPanel::pianoRoll);
                        }
                        else
                            throw ControlError::invalid ("panel", "mixer or piano_roll");
                        if (state.onBottomPanelOpenRequest)
                            state.onBottomPanelOpenRequest();
                        return obj ({ { "panel", state.bottomPanel() == ProjectState::BottomPanel::mixer ? "mixer" : "pianoRoll" } });
                    } });

    registry.add ({ "view.zoom", "Sets the arranger's horizontal zoom in pixels per second.",
                    Schema::properties ({ { "pixels_per_second", Schema::number ("Zoom (pixels per second).") } }),
                    { "pixels_per_second" }, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        const auto value = c.params.number ("pixels_per_second");
                        if (! value || *value <= 0)
                            throw ControlError::invalid ("pixels_per_second", "a positive number");
                        c.state.setPixelsPerSecond (juce::jlimit (ProjectState::minimumPixelsPerSecond,
                                                                  ProjectState::maximumPixelsPerSecond, *value));
                        return obj ({ { "pixelsPerSecond", c.state.document().pixelsPerSecond } });
                    } });

    registry.add ({ "view.screenshot",
                    "Saves a PNG of MyDAW's main window (as MyDAW draws it) so the AI can look at the screen. Returns the file path.",
                    Schema::properties ({ { "path", Schema::string ("Where to save (default: a temporary file).") } }),
                    {}, 0, {},
                    [] (Context& c) -> juce::var
                    {
                        auto* window = mainWindow();
                        if (window == nullptr)
                            throw ControlError (ControlError::Reason::notFound, "MyDAW's window is not on screen.");
                        auto image = window->createComponentSnapshot (window->getLocalBounds(), true,
                                                                      (float) window->getDesktopScaleFactor());
                        if (! image.isValid())
                            throw ControlError (ControlError::Reason::internalError, "Could not make the image.");
                        auto file = c.params.has ("path")
                                        ? fileFrom (c.params.requiredString ("path"), "path")
                                        : juce::File::getSpecialLocation (juce::File::tempDirectory)
                                              .getChildFile ("MyDAW-screen-" + juce::String (juce::Time::currentTimeMillis() / 1000) + ".png");
                        juce::MemoryOutputStream png;
                        juce::PNGImageFormat format;
                        if (! format.writeImageToStream (image, png))
                            throw ControlError (ControlError::Reason::internalError, "Could not make the image.");
                        if (! file.getParentDirectory().createDirectory() || ! file.replaceWithData (png.getData(), png.getDataSize()))
                            throw ControlError (ControlError::Reason::invalidParams, "Could not write " + file.getFullPathName() + ".", "path");
                        return obj ({ { "path", file.getFullPathName() }, { "width", image.getWidth() }, { "height", image.getHeight() } });
                    } });

    // midiclip.export_smf ------------------------------------------------------------

    registry.add ({ "midiclip.export_smf",
                    "Writes a MIDI clip (what it plays: notes and controller events inside the clip) to a Standard MIDI File (format 0, the project's tempo and time signature). By default the file starts at the clip's start; with keep_position it starts at the song's start.",
                    Schema::properties ({
                        { "clip", midiClipSchema() }, { "track", Schema::track() },
                        { "path", Schema::string ("Output .mid file (absolute).") },
                        { "keep_position", Schema::boolean ("Keep the clip's place on the timeline.") },
                        { "overwrite", Schema::boolean ("Replace an existing file.") } }),
                    { "clip", "path" }, Attribute::needsProject, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto ref = midiClipRef (c.params, state);
                        auto* track = state.track (ref.first);
                        auto* clip = track != nullptr ? findByID (track->midiClips, ref.second) : nullptr;
                        if (clip == nullptr)
                            throw ControlError (ControlError::Reason::notFound, "No such MIDI clip.", "clip");
                        auto file = fileFrom (c.params.requiredString ("path"), "path");
                        const auto extension = file.getFileExtension().toLowerCase();
                        if (extension != ".mid" && extension != ".midi")
                            file = juce::File (file.getFullPathName() + ".mid");
                        if (file.exists() && ! c.params.boolean ("overwrite").value_or (false))
                            throw ControlError (ControlError::Reason::needsConfirmation, file.getFileName() + " already exists.", "path",
                                                "Ask the user, then send again with overwrite: true.");
                        const auto offset = c.params.boolean ("keep_position").value_or (false) ? clip->startTick : (juce::int64) 0;
                        const auto smf = smfData (*clip, track->name, offset, Units::bpm (state), Units::meter (state));
                        if (! file.getParentDirectory().createDirectory() || ! file.replaceWithData (smf.data.getData(), smf.data.getSize()))
                            throw ControlError (ControlError::Reason::invalidParams, "Could not write " + file.getFullPathName() + ".", "path");
                        return obj ({ { "path", file.getFullPathName() }, { "notes", smf.notes }, { "bytes", (int) smf.data.getSize() } });
                    } });
}
} // namespace mydaw::control
