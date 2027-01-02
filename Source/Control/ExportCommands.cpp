// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Export, recording and audio settings (ExportCommands.swift;
// docs/AI_CONTROL_PLAN §5.11, §5.12). The export runs in the background
// (ProjectState's master export): export.mix starts it and export.status
// follows it.

#include "CommandHelpers.h"

#include "../Audio/AudioDeviceService.h"
#include "../Models/ExportEncoder.h"

namespace mydaw::control
{
namespace
{
struct Job
{
    juce::String path;
    double started = 0.0;      // ms
    double durationSec = 0.0;
    bool cancelled = false;
};

std::optional<Job>& job()
{
    static std::optional<Job> current;
    return current;
}

juce::var jobJSON (ProjectState& state)
{
    const auto& current = job();
    if (! current)
        return obj ({ { "exporting", false } });
    const auto& exportState = state.masterExport();
    const bool running = exportState.exporting;
    auto entry = obj ({ { "exporting", running },
                        { "path", current->path },
                        { "stage", exportState.converting           ? "converting"
                                   : state.isExportCancelling()     ? "cancelling"
                                   : exportState.loadingInstruments ? "loading_instruments"
                                                                    : "capturing" },
                        { "progress", rounded (running ? exportState.progress : (exportState.completed ? 1.0 : exportState.progress), 3) },
                        { "done", ! running },
                        { "mixLengthSec", current->durationSec },
                        { "elapsedSec", rounded ((juce::Time::getMillisecondCounterHiRes() - current->started) / 1000.0, 1) } });
    if (! running && ! exportState.completed)
        set (entry, "error", current->cancelled ? juce::String ("Cancelled.")
                                                : (exportState.error.isNotEmpty() ? exportState.error : juce::String ("The export did not finish.")));
    return entry;
}

bool contains (std::initializer_list<double> values, double value)
{
    return std::any_of (values.begin(), values.end(), [value] (double v) { return std::abs (v - value) < 0.5; });
}
} // namespace

void cancelExportJob (ProjectState& state)
{
    if (job())
        job()->cancelled = true;
    state.cancelMasterExport();
}

void registerExportCommands (CommandRegistry& registry)
{
    registry.add ({ "export.mix",
                    "Exports the master mix to a file in the background, offline (silently and usually much faster than the range plays; real_time: true renders it as it plays, for plug-ins that cannot work offline): it returns at once; follow it with export.status. Range default: punch range if on, else the song flags, else to the end of the last clip. Format wav (16/24-bit) or mp3 (128-320 kbps, 44.1/48 kHz). An existing file needs overwrite: true.",
                    Schema::properties ({
                        { "path", Schema::string ("Output file (absolute; .wav or .mp3). Default: <project folder>/<project>_Master_Mix.<ext>.") },
                        { "start", Schema::position() },
                        { "end", Schema::position() },
                        { "format", Schema::string ("wav (default) or mp3.", { "wav", "mp3" }) },
                        { "sample_rate", Schema::number ("44100, 48000 or 96000 (wav). Default: the project's.") },
                        { "bit_depth", Schema::integer ("16 or 24 (wav, default 24).") },
                        { "mp3_bitrate", Schema::integer ("128, 192, 256 or 320 (default 320).") },
                        { "real_time", Schema::boolean ("Render in real time instead of offline (default false).") },
                        { "overwrite", Schema::boolean ("Replace an existing file.") } }),
                    {}, Attribute::needsProject | Attribute::stoppedOnly | Attribute::longRunning | Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        const auto& params = c.params;
                        if (state.masterExport().exporting)
                            throw ControlError (ControlError::Reason::busy, "An export is running.", {}, "Follow it with export.status.");
                        auto settings = state.document().masterExportSettings.value_or (ExportSettings());
                        const auto pathParam = params.string ("path");
                        juce::String format = "wav";
                        if (auto f = params.string ("format"))
                            format = *f;
                        else if (pathParam && pathParam->endsWithIgnoreCase (".mp3"))
                            format = "mp3";
                        if (format != "wav" && format != "mp3")
                            throw ControlError::invalid ("format", "wav or mp3");
                        if (format == "mp3" && ! ExportEncoder::isMP3Available())
                            throw ControlError (ControlError::Reason::invalidParams, "MP3 export is not available on this PC.", "format");
                        settings.format = format;
                        settings.sampleRate = params.number ("sample_rate").value_or (state.engine().sampleRate());
                        const bool rateOK = format == "mp3" ? contains ({ 44100.0, 48000.0 }, settings.sampleRate)
                                                            : contains ({ 44100.0, 48000.0, 96000.0 }, settings.sampleRate);
                        if (! rateOK)
                            throw ControlError::invalid ("sample_rate", format == "mp3" ? "44100, 48000" : "44100, 48000, 96000");
                        if (auto depth = params.integer ("bit_depth"))
                        {
                            if (*depth != 16 && *depth != 24)
                                throw ControlError::invalid ("bit_depth", "16 or 24");
                            settings.wavBitDepth = *depth;
                        }
                        if (auto bitrate = params.integer ("mp3_bitrate"))
                        {
                            if (*bitrate != 128 && *bitrate != 192 && *bitrate != 256 && *bitrate != 320)
                                throw ControlError::invalid ("mp3_bitrate", "128, 192, 256 or 320");
                            settings.mp3Mode = "constant";
                            settings.mp3Bitrate = *bitrate;
                        }
                        settings.rendersInRealTime = params.boolean ("real_time").value_or (false);
                        const auto range = state.masterExportDefaultRange();
                        const double start = Units::position (params, "start", state).value_or (range.first);
                        const double end = Units::position (params, "end", state).value_or (range.second);
                        if (end - start < 0.1)
                            throw ControlError::invalid ("end", "after 'start' (the mix is empty?)");
                        if (end > ProjectFileLimits::maximumSeconds)
                            throw ControlError::invalid ("end", "within the project's length limit");

                        juce::File file;
                        if (pathParam)
                        {
                            auto path = *pathParam;
                            if (path.startsWith ("~"))
                                path = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getFullPathName() + path.substring (1);
                            if (! juce::File::isAbsolutePath (path))
                                throw ControlError::invalid ("path", "an absolute path");
                            file = juce::File (path);
                            if (! file.getFileExtension().equalsIgnoreCase ("." + format))
                                file = juce::File (file.getFullPathName() + "." + format);
                        }
                        else
                        {
                            const auto base = state.openProjectName().isNotEmpty() ? state.openProjectName() : juce::String ("MyDAW");
                            file = state.masterExportFolder().getChildFile (base + "_Master_Mix." + format);
                        }
                        if (! file.getParentDirectory().isDirectory())
                            throw ControlError (ControlError::Reason::notFound, "No folder " + file.getParentDirectory().getFullPathName() + ".", "path");
                        if (file.exists() && ! params.boolean ("overwrite").value_or (false))
                            throw ControlError (ControlError::Reason::needsConfirmation, file.getFileName() + " already exists.", "path",
                                                "Ask the user, then send again with overwrite: true (or another path).");
                        settings.normalize();
                        job() = Job { file.getFullPathName(), juce::Time::getMillisecondCounterHiRes(), rounded (end - start, 1), false };
                        const auto error = state.controlExportMasterMix (start, end, settings, file);
                        if (error.isNotEmpty())
                        {
                            job().reset();
                            throw ControlError (ControlError::Reason::internalError, error);
                        }
                        return jobJSON (state);
                    } });

    registry.add ({ "export.status",
                    juce::String::fromUTF8 ("The running or last export: stage (loading_instruments, capturing, converting, cancelling, plugin_not_responding), progress 0\xe2\x80\xa6" "1, done, error, file."),
                    {}, {}, Attribute::core, {},
                    [] (Context& c) -> juce::var
                    {
                        auto status = jobJSON (c.state);
                        if (c.state.isExportRenderHung())
                        {
                            set (status, "stage", "plugin_not_responding");
                            set (status, "hint", hungExportHint);
                        }
                        return status;
                    } });

    registry.add ({ "export.cancel", "Stops the running export (the partial file is removed).",
                    {}, {}, 0, {},
                    [] (Context& c) -> juce::var
                    {
                        if (! job() || ! c.state.masterExport().exporting)
                            throw ControlError (ControlError::Reason::invalidParams, "No export is running.");
                        cancelExportJob (c.state);
                        return obj ({ { "cancelled", true } });
                    } });

    registry.add ({ "transport.record",
                    "Starts recording on the armed tracks (track.set_record_arm; take.set_record_arm for a track in take mode) from the playhead, as the Record button (punch and rollback settings apply). Stop with transport.stop.",
                    {}, {}, Attribute::needsProject | Attribute::stoppedOnly | Attribute::destructive,
                    [] (Context&) -> std::optional<juce::String> { return juce::String ("Recording starts at once and writes new takes on the armed tracks."); },
                    [] (Context& c) -> juce::var
                    {
                        auto& state = c.state;
                        juce::StringArray armed;
                        for (const auto& t : state.document().tracks)
                            if (t.isRecordArmed && t.kind != "take")
                                armed.add (t.name);
                        if (armed.isEmpty())
                            throw ControlError (ControlError::Reason::invalidParams, "No track is armed for recording.", {},
                                                "Arm one with track.set_record_arm, or a take with take.set_record_arm.");
                        juce::String error;
                        state.toggleTransport (true, error);
                        if (error.isNotEmpty())
                            throw ControlError (ControlError::Reason::internalError, error);
                        auto result = StateSerializer::transport (state);
                        set (result, "armed", strings (armed));
                        return result;
                    } });

    registry.add ({ "audio.get_devices",
                    "Audio devices: the input and output devices on this PC and the ones in use, sample rate, buffer size, input channels. (Changing them is done by the user in MyDAW's settings.)",
                    {}, {}, 0, {},
                    [] (Context& c) -> juce::var
                    {
                        auto& manager = c.state.deviceService().manager();
                        juce::AudioDeviceManager::AudioDeviceSetup setup;
                        manager.getAudioDeviceSetup (setup);
                        juce::StringArray inputs, outputs;
                        if (auto* type = manager.getCurrentDeviceTypeObject())
                        {
                            inputs = type->getDeviceNames (true);
                            outputs = type->getDeviceNames (false);
                        }
                        auto* device = manager.getCurrentAudioDevice();
                        return obj ({ { "driver", manager.getCurrentAudioDeviceType() },
                                      { "input", setup.inputDeviceName },
                                      { "output", setup.outputDeviceName },
                                      { "inputs", strings (inputs) },
                                      { "outputs", strings (outputs) },
                                      { "sampleRate", c.state.engine().sampleRate() },
                                      { "bufferFrames", device != nullptr ? device->getCurrentBufferSizeSamples() : 0 },
                                      { "inputChannels", c.state.engine().inputChannelCount() } });
                    } });
}
} // namespace mydaw::control
