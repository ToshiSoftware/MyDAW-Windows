// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Analysis, view and MIDI file export (AnalyzeViewCommands.swift;
// docs/AI_CONTROL_PLAN §5.6, §5.13, §5.14). The analysis runs on the message
// thread here (handlers are synchronous); a song takes about a second.

#include "AudioAnalysis.h"
#include "CommandHelpers.h"
#include "../Models/PianoRollController.h"
#include "../Models/StandardMIDIFile.h"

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
                    "Writes a MIDI clip (what it plays: notes and controller events inside the clip) to a Standard MIDI File (format 0, with the project's tempos and time signatures there). By default the file starts at the clip's start; with keep_position it starts at the song's start.",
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
                        StandardMIDIFile::OutputTrack output;
                        output.name = track->name;
                        const auto origin = c.params.boolean ("keep_position").value_or (false) ? (juce::int64) 0 : clip->startTick;
                        output.add (*clip, origin);
                        const auto data = StandardMIDIFile::write (output, 0, state.tempoMap(), origin);
                        if (! file.getParentDirectory().createDirectory() || ! file.replaceWithData (data.getData(), data.getSize()))
                            throw ControlError (ControlError::Reason::invalidParams, "Could not write " + file.getFullPathName() + ".", "path");
                        return obj ({ { "path", file.getFullPathName() }, { "notes", output.noteCount }, { "bytes", (int) data.getSize() } });
                    } });
}
} // namespace mydaw::control
