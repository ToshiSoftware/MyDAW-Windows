// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Clip selection, time selection, clipboard, group moves, clip commands and
// the undo history (ProjectState+Editing.swift, the clip edit parts of
// ProjectState.swift and ClipAudioProcessing.swift).
//
// The selection is a set of clips per track while the app runs; the file
// keeps only one per track (selectedClipId: the first selected clip in layer
// order), as the Mac version writes it.

#include "ProjectState.h"
#include "PianoRollController.h"
#include "AppSettings.h"
#include "ClipEditing.h"
#include "ClipLayering.h"
#include "MIDITiming.h"
#include "Localization.h"
#include "RecordingFileName.h"
#include "Takes.h"
#include "../Audio/AudioDeviceService.h"
#include "../Audio/AudioEngine.h"

#include <juce_audio_formats/juce_audio_formats.h>

#include <algorithm>
#include <cmath>

namespace mydaw
{
namespace
{
constexpr int chunkFrames = 65536;

std::unique_ptr<juce::AudioFormatReader> openReader (const juce::File& file)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    return std::unique_ptr<juce::AudioFormatReader> (formats.createReaderFor (file));
}

/** ClipAudioProcessing.frameRange: the frames of the file a clip plays. */
std::pair<juce::int64, juce::int64> frameRange (const juce::AudioFormatReader& reader, double sourceStartTime, double duration)
{
    const double rate = reader.sampleRate;
    const auto length = reader.lengthInSamples;
    const auto start = std::min (length, std::max<juce::int64> (0, (juce::int64) (sourceStartTime * rate)));
    const auto end = std::min (length, start + (juce::int64) std::round (duration * rate));
    return { start, std::max (start, end) };
}

/** Largest absolute sample value (all channels) in the range; nullopt when the file cannot be read. */
std::optional<float> peakAmplitude (const juce::File& file, double sourceStartTime, double duration)
{
    auto reader = openReader (file);
    if (reader == nullptr)
        return std::nullopt;
    const auto [start, end] = frameRange (*reader, sourceStartTime, duration);
    const int channels = (int) reader->numChannels;
    juce::AudioBuffer<float> buffer (channels, chunkFrames);
    float peak = 0.0f;
    for (auto position = start; position < end; position += chunkFrames)
    {
        const int frames = (int) std::min<juce::int64> (chunkFrames, end - position);
        reader->read (&buffer, 0, frames, position, true, true);
        for (int c = 0; c < channels; ++c)
            peak = std::max (peak, buffer.getMagnitude (c, 0, frames));
    }
    return peak;
}

/** Runs of silence at least minimumDuration long, in seconds from the range's start:
    every channel's sample at or below thresholdDB. nullopt when the file cannot be read. */
std::optional<std::vector<std::pair<double, double>>> silenceRanges (const juce::File& file, double sourceStartTime, double duration,
                                                                     double thresholdDB, double minimumDuration)
{
    auto reader = openReader (file);
    if (reader == nullptr)
        return std::nullopt;
    const double rate = reader->sampleRate;
    const auto [start, end] = frameRange (*reader, sourceStartTime, duration);
    const float threshold = (float) std::pow (10.0, thresholdDB / 20.0);
    const auto minimumFrames = std::max<juce::int64> (1, (juce::int64) std::round (std::min (minimumDuration * rate, 9.0e18)));
    std::vector<std::pair<double, double>> runs;
    std::optional<juce::int64> runStart;
    auto closeRun = [&] (juce::int64 at)
    {
        if (runStart.has_value() && at - *runStart >= minimumFrames)
            runs.push_back ({ (double) (*runStart - start) / rate, (double) (at - start) / rate });
        runStart.reset();
    };
    const int channels = (int) reader->numChannels;
    juce::AudioBuffer<float> buffer (channels, chunkFrames);
    for (auto position = start; position < end; position += chunkFrames)
    {
        const int frames = (int) std::min<juce::int64> (chunkFrames, end - position);
        reader->read (&buffer, 0, frames, position, true, true);
        for (int f = 0; f < frames; ++f)
        {
            bool silent = true;
            for (int c = 0; c < channels && silent; ++c)
                silent = std::abs (buffer.getSample (c, f)) <= threshold;
            if (silent)
            {
                if (! runStart.has_value())
                    runStart = position + f;
            }
            else if (runStart.has_value())
                closeRun (position + f);
        }
    }
    closeRun (end);
    return runs;
}

std::unique_ptr<juce::AudioFormatWriter> createWavWriter (const juce::File& destination, double rate, int channels, int bits)
{
    destination.deleteFile();
    std::unique_ptr<juce::OutputStream> stream (destination.createOutputStream());
    if (stream == nullptr)
        return nullptr;
    juce::WavAudioFormat wav;
    auto options = juce::AudioFormatWriterOptions()
                       .withSampleRate (rate)
                       .withNumChannels (channels)
                       .withBitsPerSample (bits)
                       .withSampleFormat (bits == 32 ? juce::AudioFormatWriterOptions::SampleFormat::floatingPoint
                                                     : juce::AudioFormatWriterOptions::SampleFormat::integral);
    return wav.createWriterFor (stream, options);
}

/** ClipAudioProcessing.writeReversed: the range reversed, as a 32-bit float WAV. */
juce::Result writeReversed (const juce::File& source, double sourceStartTime, double duration, const juce::File& destination)
{
    auto reader = openReader (source);
    if (reader == nullptr)
        return juce::Result::fail (source.getFileName());
    const auto [start, end] = frameRange (*reader, sourceStartTime, duration);
    const int channels = (int) reader->numChannels;
    auto writer = createWavWriter (destination, reader->sampleRate, channels, 32);
    if (writer == nullptr)
        return juce::Result::fail (destination.getFullPathName());
    juce::AudioBuffer<float> buffer (channels, chunkFrames);
    // From the range's end, each chunk reversed as it is written.
    for (auto chunkEnd = end; chunkEnd > start;)
    {
        const auto chunkStart = std::max (start, chunkEnd - chunkFrames);
        const int frames = (int) (chunkEnd - chunkStart);
        reader->read (&buffer, 0, frames, chunkStart, true, true);
        for (int c = 0; c < channels; ++c)
            std::reverse (buffer.getWritePointer (c), buffer.getWritePointer (c) + frames);
        if (! writer->writeFromAudioSampleBuffer (buffer, 0, frames))
            return juce::Result::fail (destination.getFullPathName());
        chunkEnd = chunkStart;
    }
    return juce::Result::ok();
}

/** True when the file is already 24-bit integer PCM at sampleRate (nullopt: unreadable). */
std::optional<bool> is24BitPCM (const juce::File& file, double sampleRate)
{
    auto reader = openReader (file);
    if (reader == nullptr)
        return std::nullopt;
    return reader->bitsPerSample == 24 && ! reader->usesFloatingPointData && std::abs (reader->sampleRate - sampleRate) <= 0.5;
}

/** ClipAudioProcessing.writeConverted: the whole file as a 24-bit WAV at sampleRate,
    keeping its channels. The rate is changed with a windowed-sinc interpolator. */
juce::Result writeConverted (const juce::File& source, const juce::File& destination, double sampleRate)
{
    auto reader = openReader (source);
    if (reader == nullptr || reader->sampleRate <= 0.0 || reader->numChannels == 0)
        return juce::Result::fail (source.getFileName());
    const int channels = (int) reader->numChannels;
    auto writer = createWavWriter (destination, sampleRate, channels, 24);
    if (writer == nullptr)
        return juce::Result::fail (destination.getFullPathName());

    const auto length = reader->lengthInSamples;
    juce::AudioBuffer<float> input (channels, chunkFrames);
    if (std::abs (reader->sampleRate - sampleRate) <= 0.5)
    {
        for (juce::int64 position = 0; position < length; position += chunkFrames)
        {
            const int frames = (int) std::min<juce::int64> (chunkFrames, length - position);
            reader->read (&input, 0, frames, position, true, true);
            if (! writer->writeFromAudioSampleBuffer (input, 0, frames))
                return juce::Result::fail (destination.getFullPathName());
        }
        return juce::Result::ok();
    }

    const double ratio = reader->sampleRate / sampleRate;   // input samples per output sample
    const auto totalOutput = (juce::int64) std::round ((double) length / ratio);
    // The interpolator delays its output; that many output samples are dropped
    // at the start and the input is followed by silence to push the end out.
    const double latency = juce::WindowedSincInterpolator::getBaseLatency();
    auto skip = (juce::int64) std::round (latency / ratio);
    std::vector<juce::WindowedSincInterpolator> interpolators ((size_t) channels);
    std::vector<std::vector<float>> fifo ((size_t) channels);
    juce::int64 readPosition = 0, written = 0;
    constexpr int outputBlock = 4096;
    juce::AudioBuffer<float> output (channels, outputBlock);
    const int needed = (int) std::ceil (outputBlock * ratio) + 4;

    while (written < totalOutput)
    {
        // Top up the input: file samples, then silence after the end.
        while ((int) fifo[0].size() < needed)
        {
            const int frames = chunkFrames;
            const int fromFile = (int) std::max<juce::int64> (0, std::min<juce::int64> (frames, length - readPosition));
            if (fromFile > 0)
                reader->read (&input, 0, fromFile, readPosition, true, true);
            for (int c = 0; c < channels; ++c)
            {
                auto& f = fifo[(size_t) c];
                f.insert (f.end(), input.getReadPointer (c), input.getReadPointer (c) + fromFile);
                f.insert (f.end(), (size_t) (frames - fromFile), 0.0f);
            }
            readPosition += frames;
        }
        int consumed = 0;
        for (int c = 0; c < channels; ++c)
        {
            auto& f = fifo[(size_t) c];
            consumed = interpolators[(size_t) c].process (ratio, f.data(), output.getWritePointer (c), outputBlock, (int) f.size(), 0);
        }
        for (auto& f : fifo)
            f.erase (f.begin(), f.begin() + consumed);

        int offset = (int) std::min<juce::int64> (skip, outputBlock);
        skip -= offset;
        const int frames = (int) std::min<juce::int64> (outputBlock - offset, totalOutput - written);
        if (frames > 0)
        {
            juce::AudioBuffer<float> slice (output.getArrayOfWritePointers(), channels, offset, frames);
            if (! writer->writeFromAudioSampleBuffer (slice, 0, frames))
                return juce::Result::fail (destination.getFullPathName());
            written += frames;
        }
    }
    return juce::Result::ok();
}

juce::String formatSetting (double value)
{
    return value == std::round (value) ? juce::String ((juce::int64) value) : juce::String (value);
}

std::optional<double> parseSetting (juce::String text)
{
    text = text.trim().replaceCharacter (',', '.');
    if (text.isEmpty() || ! text.containsOnly ("0123456789.-+eE"))
        return std::nullopt;
    const double value = text.getDoubleValue();
    return std::isfinite (value) ? std::optional<double> (value) : std::nullopt;
}
} // namespace

//==============================================================================
// Selection

bool ProjectState::isClipSelected (const juce::String& trackID, const juce::String& clipID) const
{
    auto it = clipSelection.find (trackID);
    return it != clipSelection.end() && it->second.count (clipID) > 0;
}

std::set<juce::String> ProjectState::selectedClipIDs (const juce::String& trackID) const
{
    auto it = clipSelection.find (trackID);
    return it == clipSelection.end() ? std::set<juce::String>() : it->second;
}

bool ProjectState::hasSelection() const
{
    if (timeRange.has_value())
        return true;
    for (const auto& [id, clips] : clipSelection)
        if (! clips.empty())
            return true;
    return false;
}

bool ProjectState::canPaste() const
{
    if (automationClipboard.has_value() && clipboard.empty() && midiClipboard.empty())
        return ! automationPasteTargets().empty();
    return (! clipboard.empty() || ! midiClipboard.empty()) && ! visibleTrackIDs().empty();
}

bool ProjectState::isEditLocked() const
{
    return audioEngine->isRecordPass();
}

void ProjectState::selectClip (const juce::String& trackID, const juce::String& clipID)
{
    // In a group folder, the clips that go with it too.
    clipSelection.clear();
    for (const auto& together : groupClips (trackID, clipID))
        clipSelection[together.trackID] = { together.clipID };
    timeRange.reset();
    automationSelection.clear();
    setMasterAutomationTarget (false);
    doc.selectedTrackId = trackID;
    sendChangeMessage();
}

void ProjectState::toggleClipSelection (const juce::String& trackID, const juce::String& clipID)
{
    if (track (trackID) == nullptr)
        return;
    timeRange.reset();
    automationSelection.clear();
    setMasterAutomationTarget (false);
    const bool isSelected = isClipSelected (trackID, clipID);
    for (const auto& together : groupClips (trackID, clipID))
    {
        if (isSelected)
            clipSelection[together.trackID].erase (together.clipID);
        else
            clipSelection[together.trackID].insert (together.clipID);
    }
    doc.selectedTrackId = trackID;
    sendChangeMessage();
}

void ProjectState::selectAllClips()
{
    timeRange.reset();
    automationSelection.clear();
    for (const auto& id : visibleTrackIDs())
    {
        auto& set = clipSelection[id];
        set.clear();
        for (const auto& c : track (id)->clips)
            set.insert (c.id);
        for (const auto& c : track (id)->midiClips)
            set.insert (c.id);
    }
    sendChangeMessage();
}

void ProjectState::clearSelection()
{
    automationSelection.clear();
    clearClipSelection();
}

/** Clips and the time range only; selected automation dots stay. */
void ProjectState::clearClipSelection (bool keepsTimeRange)
{
    if (! keepsTimeRange)
        timeRange.reset();
    clipSelection.clear();
    sendChangeMessage();
}

bool ProjectState::isInTimeSelection (const juce::String& trackID, double time) const
{
    return timeRange.has_value() && time >= timeRange->start && time <= timeRange->end
        && std::find (timeRange->trackIDs.begin(), timeRange->trackIDs.end(), trackID) != timeRange->trackIDs.end();
}

void ProjectState::clearTimeSelection()
{
    timeRange.reset();
    sendChangeMessage();
}

void ProjectState::loadSelectionFromDocument()
{
    clipSelection.clear();
    automationSelection.clear();
    masterTarget = false;
    timeRange.reset();
    timeAnchor.reset();
    marquee.reset();
    dragPreview.reset();
    for (const auto& t : doc.tracks)
        if (t.selectedClipId.has_value())
            for (const auto& c : t.clips)
                if (c.id == *t.selectedClipId)
                    clipSelection[t.id].insert (c.id);
}

void ProjectState::storeSelectionInDocument()
{
    for (auto& t : doc.tracks)
    {
        t.selectedClipId.reset();
        for (const auto& c : t.clips)
            if (isClipSelected (t.id, c.id))
            {
                t.selectedClipId = c.id;
                break;
            }
    }
}

std::vector<std::pair<juce::String, juce::String>> ProjectState::selectedAudioClips() const
{
    std::vector<std::pair<juce::String, juce::String>> result;
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
            if (isClipSelected (t.id, c.id))
                result.push_back ({ t.id, c.id });
    return result;
}

ClipDocument* ProjectState::clip (const juce::String& trackID, const juce::String& clipID)
{
    if (auto* t = track (trackID))
        for (auto& c : t->clips)
            if (c.id == clipID)
                return &c;
    return nullptr;
}

void ProjectState::clipsChanged()
{
    // Pieces replace the clips they came from: the selection keeps only clips that still exist.
    for (auto it = clipSelection.begin(); it != clipSelection.end();)
    {
        auto* t = track (it->first);
        if (t == nullptr)
        {
            it = clipSelection.erase (it);
            continue;
        }
        std::set<juce::String> existing;
        for (const auto& c : t->clips)
            if (it->second.count (c.id) > 0)
                existing.insert (c.id);
        for (const auto& c : t->midiClips)
            if (it->second.count (c.id) > 0)
                existing.insert (c.id);
        it->second = std::move (existing);
        ++it;
    }
    // An undo or another edit may leave the piano roll's selected notes gone.
    pianoRollController->validateSelection();
    syncEngine();
    sendChangeMessage();
}

//==============================================================================
// Marquee

void ProjectState::beginMarquee (juce::Point<double> point, bool additive)
{
    timeRange.reset();
    marqueeBase = additive ? clipSelection : std::map<juce::String, std::set<juce::String>>();
    automationMarqueeBase = additive ? automationSelection : std::set<juce::String>();
    setMasterAutomationTarget (false);
    if (auto id = trackIDAtY (point.y))
        doc.selectedTrackId = *id;
    marquee = juce::Rectangle<double> (point, point);
    sendChangeMessage();
}

void ProjectState::updateMarquee (juce::Point<double> start, juce::Point<double> current)
{
    const auto rect = juce::Rectangle<double> (start, current);
    marquee = rect;
    const double pps = std::max (0.001, doc.pixelsPerSecond);
    const double startTime = rect.getX() / pps;
    const double endTime = rect.getRight() / pps;
    automationSelection = automationMarqueeBase;
    // The dots of one track only: the first one with dots, seen from where the drag began.
    auto lanes = visibleTrackIDs();
    if (current.y < start.y)
        std::reverse (lanes.begin(), lanes.end());
    auto selected = marqueeBase;
    for (const auto& id : lanes)
    {
        const auto* t = track (id);
        const double top = rowTop (id);
        const double bottom = top + rowHeight ({ false, id });
        // The automation dots in it too.
        addToAutomationSelection (id, automationPointsIn (id, rect.translated (0.0, -top), bottom - top));
        if (rect.getY() < bottom && rect.getBottom() > top)
            for (const auto& c : t->clips)
                if (c.startTime < endTime && c.startTime + c.duration > startTime)
                    // In a group folder with the clips that go with it.
                    for (const auto& together : groupClips (id, c.id))
                        selected[together.trackID].insert (together.clipID);
    }
    for (const auto& id : lanes)
        clipSelection[id] = selected[id];
    sendChangeMessage();
}

void ProjectState::endMarquee()
{
    marquee.reset();
    marqueeBase.clear();
    sendChangeMessage();
}

//==============================================================================
// Time selection

void ProjectState::beginTimeSelection (double time, double contentY)
{
    const auto index = trackIndexNearestY (contentY);
    if (! index.has_value())
        return;
    clipSelection.clear();
    automationSelection.clear();
    setMasterAutomationTarget (false);
    timeAnchor = std::make_pair (snappedTimelineTime (time), *index);
    timeRange.reset();
    doc.selectedTrackId = visibleTrackIDs()[(size_t) *index];
    sendChangeMessage();
}

void ProjectState::updateTimeSelection (double time, double contentY)
{
    const auto index = trackIndexNearestY (contentY);
    if (! timeAnchor.has_value() || ! index.has_value())
        return;
    const double current = snappedTimelineTime (time);
    const double start = std::min (timeAnchor->first, current);
    const double end = std::max (timeAnchor->first, current);
    const auto lanes = visibleTrackIDs();
    const int anchorIndex = timeAnchor->second;
    if (anchorIndex < 0 || anchorIndex >= (int) lanes.size() || *index >= (int) lanes.size())
        return;
    std::vector<juce::String> selected;
    if (end - start >= 0.01)
    {
        // A range stays within one take (number), and one over tracks leaves
        // out the takes between them.
        if (const auto& anchorID = lanes[(size_t) anchorIndex]; Takes::isTake (*track (anchorID)))
            selected.push_back (anchorID);
        else
            for (int i = std::min (anchorIndex, *index); i <= std::max (anchorIndex, *index); ++i)
                if (! Takes::isTake (*track (lanes[(size_t) i])))
                    selected.push_back (lanes[(size_t) i]);
        // In a group folder the range covers every audio track of it, or the
        // take with the same number on each.
        std::set<juce::String> covered;
        for (const auto& id : selected)
            for (const auto& lane : groupLanes (id))
                covered.insert (lane);
        TimeSelection selection { start, end, {} };
        for (const auto& t : doc.tracks)
            if (covered.count (t.id) > 0)
                selection.trackIDs.push_back (t.id);
        timeRange = selection;
    }
    else
        timeRange.reset();
    // The dots in the range too: the way to select dots lying over clips. Of one
    // track only: the first one with dots, seen from where the drag began.
    automationSelection.clear();
    if (timeRange.has_value())
    {
        auto ids = selected;
        if (*index < anchorIndex)
            std::reverse (ids.begin(), ids.end());
        for (const auto& id : ids)
        {
            std::vector<juce::String> found;
            if (isVolumeAutomationEnabled (id))
                for (const auto& p : *volumeAutomation (id))
                    if (p.time >= start && p.time <= end)
                        found.push_back (p.id);
            addToAutomationSelection (id, found);
        }
    }
    sendChangeMessage();
}

void ProjectState::endTimeSelection()
{
    timeAnchor.reset();
}

void ProjectState::editTimeSelection (const std::function<void (std::vector<ClipDocument>&, const TimeSelection&)>& edit)
{
    if (isEditLocked() || ! timeRange.has_value())
        return;
    const auto selection = *timeRange;
    beginClipEdit();
    for (auto& t : doc.tracks)
        if (std::find (selection.trackIDs.begin(), selection.trackIDs.end(), t.id) != selection.trackIDs.end())
            edit (t.clips, selection);
    endClipEdit();
}

void ProjectState::deleteTimeSelection()
{
    editTimeSelection ([] (std::vector<ClipDocument>& clips, const TimeSelection& s) { ClipEdit::removeAudio (clips, s.start, s.end); });
}

void ProjectState::cropToTimeSelection()
{
    editTimeSelection ([] (std::vector<ClipDocument>& clips, const TimeSelection& s) { ClipEdit::cropAudio (clips, s.start, s.end); });
}

void ProjectState::splitAtTimeSelection()
{
    editTimeSelection ([] (std::vector<ClipDocument>& clips, const TimeSelection& s) { ClipEdit::splitAudio (clips, { s.start, s.end }); });
}

//==============================================================================
// Selected clips

void ProjectState::deleteSelectedClips()
{
    if (isEditLocked() || ! hasSelection())
        return;
    beginClipEdit();
    for (auto& t : doc.tracks)
    {
        const auto selected = selectedClipIDs (t.id);
        t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(),
                                       [&] (const ClipDocument& c) { return selected.count (c.id) > 0; }),
                       t.clips.end());
    }
    removeSelectedMIDIClips();
    endClipEdit();
}

void ProjectState::deleteSelectedClip()
{
    if (isEditLocked())
        return;
    if (timeRange.has_value())
        deleteTimeSelection();
    else
        deleteSelectedClips();
}

void ProjectState::deleteSelection()
{
    if (isEditLocked())
        return;
    if (! automationSelectionOwner().has_value())
    {
        deleteSelectedClip();
        return;
    }
    if (! hasSelection())
    {
        deleteSelectedAutomationPoints();
        return;
    }
    // Clips and dots in one undo step: deleting the clips ends the edit.
    beginClipEdit();
    removeSelectedAutomationPoints();
    deleteSelectedClip();
    automationChanged();
}

void ProjectState::splitSelectionAtPlayhead()
{
    if (isEditLocked())
        return;
    if (timeRange.has_value())
    {
        splitAtTimeSelection();
        return;
    }
    const auto midi = selectedMIDIClips();
    if (! midi.empty())
        splitMIDIClipsAt (midi, playheadTick());
    // The menu command on any selected clip acts on the whole selection.
    const auto selected = selectedAudioClips();
    if (! selected.empty())
        splitMenuTargets (selected.front().first, selected.front().second);
}

void ProjectState::duplicateSelectedClips()
{
    if (isEditLocked())
        return;
    const auto selected = selectedAudioClips();
    const auto midi = selectedMIDIClips();
    if (selected.empty() && midi.empty())
        return;
    double blockStart = std::numeric_limits<double>::max();
    for (const auto& [trackID, clipID] : selected)
        blockStart = std::min (blockStart, clip (trackID, clipID)->startTime);
    for (const auto& [trackID, clipID] : midi)
        blockStart = std::min (blockStart, doc.tempoMap.seconds (midiClip (trackID, clipID)->startTick));
    const double offset = currentTime() - blockStart;
    const auto tickOffset = playheadTick() - doc.tempoMap.tick (blockStart);
    std::vector<std::pair<juce::String, MIDIClipDocument>> midiCopies;
    for (const auto& [trackID, clipID] : midi)
    {
        auto copy = *midiClip (trackID, clipID);
        copy.id = ClipEdit::newID();
        copy.startTick = std::max<juce::int64> (0, copy.startTick + tickOffset);
        midiCopies.push_back ({ trackID, copy });
    }
    beginClipEdit();
    clipSelection.clear();
    timeRange.reset();
    for (const auto& [trackID, clipID] : selected)
    {
        auto copy = ClipEdit::duplicate (*clip (trackID, clipID), std::max (0.0, clip (trackID, clipID)->startTime + offset));
        track (trackID)->clips.push_back (copy);
        clipSelection[trackID].insert (copy.id);
    }
    for (auto& [trackID, copy] : midiCopies)
    {
        track (trackID)->midiClips.push_back (copy);
        clipSelection[trackID].insert (copy.id);
    }
    endClipEdit();
}

void ProjectState::toggleMuteSelectedClips()
{
    if (isEditLocked())
        return;
    const auto selected = selectedAudioClips();
    const auto midi = selectedMIDIClips();
    if (selected.empty() && midi.empty())
        return;
    const bool mute = std::any_of (selected.begin(), selected.end(),
                                   [this] (const auto& s) { return ! clip (s.first, s.second)->isMuted; })
                   || std::any_of (midi.begin(), midi.end(),
                                   [this] (const auto& s) { return ! midiClip (s.first, s.second)->isMuted; });
    // As in the clip menu: audio clips switched at once, no undo step.
    for (const auto& [trackID, clipID] : selected)
        clip (trackID, clipID)->isMuted = mute;
    // MIDI clips as in their menu: one undo step.
    if (! midi.empty())
    {
        beginClipEdit();
        for (const auto& [trackID, clipID] : midi)
            midiClip (trackID, clipID)->isMuted = mute;
        endClipEdit();
        return;
    }
    clipsChanged();
}

//==============================================================================
// Clipboard

void ProjectState::copySelection()
{
    if (copiesAutomationPoints())
    {
        copySelectedAutomationPoints();
        return;
    }
    struct Copied { int trackIndex; ClipDocument clip; };
    std::vector<Copied> copied;
    double origin = 0.0;
    const auto lanes = visibleTrackIDs();
    auto laneIndex = [&] (const juce::String& id)
    {
        auto it = std::find (lanes.begin(), lanes.end(), id);
        return it == lanes.end() ? -1 : (int) (it - lanes.begin());
    };
    if (timeRange.has_value())
    {
        for (const auto& t : doc.tracks)
        {
            if (std::find (timeRange->trackIDs.begin(), timeRange->trackIDs.end(), t.id) == timeRange->trackIDs.end())
                continue;
            const int index = laneIndex (t.id);
            if (index < 0)
                continue;
            for (auto& p : ClipEdit::clipPieces (t.clips, timeRange->start, timeRange->end))
                copied.push_back ({ index, p });
        }
        origin = timeRange->start;
    }
    else
    {
        for (int i = 0; i < (int) lanes.size(); ++i)
            for (const auto& c : track (lanes[(size_t) i])->clips)
                if (isClipSelected (lanes[(size_t) i], c.id))
                    copied.push_back ({ i, c });
        origin = std::numeric_limits<double>::max();
        for (const auto& c : copied)
            origin = std::min (origin, c.clip.startTime);
    }
    // MIDI clips are copied as clips only (a time range takes audio).
    if (timeRange.has_value())
        midiClipboard.clear();
    else
        copySelectedMIDIClips();
    if (copied.empty())
    {
        if (! midiClipboard.empty())
        {
            clipboard.clear();
            double midiStart = std::numeric_limits<double>::max();
            int midiTop = std::numeric_limits<int>::max();
            for (const auto& [trackID, clipID] : selectedMIDIClips())
                if (const int index = laneIndex (trackID); index >= 0)
                {
                    midiStart = std::min (midiStart, doc.tempoMap.seconds (midiClip (trackID, clipID)->startTick));
                    midiTop = std::min (midiTop, index);
                }
            copyAutomationPointsWithClips (midiStart, midiTop);
        }
        sendChangeMessage();
        return;
    }
    int topIndex = std::numeric_limits<int>::max();
    for (const auto& c : copied)
        topIndex = std::min (topIndex, c.trackIndex);
    const auto folder = projectOpen ? projectFolder() : juce::File();
    clipboard.clear();
    for (const auto& c : copied)
    {
        ClipboardClip item;
        item.clip = c.clip;
        // The full path, so a paste after the project moved still finds the file.
        item.clip.changeFilePaths ([&] (const juce::String& path) { return resolvePath (path, folder).getFullPathName(); });
        if (! item.clip.tempo)
            item.clip.tempo = recordedTempo (c.clip, doc.tempoMap);
        if (const auto* source = track (lanes[(size_t) c.trackIndex]); Takes::isTake (*source))
            item.clip.sourceTakeNumber = Takes::number (*source);
        item.groupPlace = FolderGroup::place (doc, *track (lanes[(size_t) c.trackIndex]));
        item.timeOffset = c.clip.startTime - origin;
        item.trackOffset = c.trackIndex - topIndex;
        clipboard.push_back (item);
    }
    copyAutomationPointsWithClips (origin, topIndex);
    sendChangeMessage();
}

void ProjectState::cutSelection()
{
    if (isEditLocked())
        return;
    copySelection();
    deleteSelection();
}

int ProjectState::pasteBaseIndex (const std::vector<juce::String>& lanes) const
{
    // The current track, or when it is hidden in a closed folder, the first track shown below it.
    if (auto it = std::find (lanes.begin(), lanes.end(), doc.selectedTrackId.value_or (juce::String())); it != lanes.end())
        return (int) (it - lanes.begin());
    if (! doc.selectedTrackId.has_value())
        return 0;
    const auto all = rows();
    auto current = std::find_if (all.begin(), all.end(), [&] (const Row& r) { return r.id == *doc.selectedTrackId; });
    if (current == all.end())
        return 0;
    std::set<juce::String> below;
    for (auto r = current; r != all.end(); ++r)
        if (! r->isFolder)
            below.insert (r->id);
    auto first = std::find_if (lanes.begin(), lanes.end(), [&] (const juce::String& id) { return below.count (id) > 0; });
    return first != lanes.end() ? (int) (first - lanes.begin()) : std::max (0, (int) lanes.size() - 1);
}

void ProjectState::paste()
{
    if (isEditLocked() || ! canPaste())
        return;
    if (clipboard.empty() && midiClipboard.empty())
    {
        pasteAutomationPoints();
        return;
    }
    const auto lanes = visibleTrackIDs();
    const int baseIndex = pasteBaseIndex (lanes);
    const double pasteTime = currentTime();
    const auto folder = projectOpen ? projectFolder() : juce::File();
    // Clips copied from a group folder go back to their own tracks in it, in
    // the current row, and are not pasted elsewhere.
    const auto base = *track (lanes[(size_t) baseIndex]);
    std::vector<std::optional<FolderGroup::ClipboardPlace>> places;
    std::vector<bool> blocked;
    for (const auto& item : clipboard)
    {
        places.push_back (item.groupPlace);
        blocked.push_back (FolderGroup::isPasteBlocked (doc, item.groupPlace, base));
    }
    if (! blocked.empty() && std::all_of (blocked.begin(), blocked.end(), [] (bool b) { return b; }) && midiClipboard.empty())
    {
        juce::LookAndFeel::getDefaultLookAndFeel().playAlertSound();
        return;
    }
    const auto inGroup = FolderGroup::pasteLanes (doc, places, base);
    beginClipEdit();
    clipSelection.clear();
    timeRange.reset();
    automationSelection.clear();
    for (size_t i = 0; i < clipboard.size(); ++i)
    {
        if (blocked[i])
            continue;
        const auto& item = clipboard[i];
        const auto own = inGroup.find (i);
        const auto trackID = own != inGroup.end() ? own->second
                                                  : lanes[(size_t) std::min ((int) lanes.size() - 1, baseIndex + item.trackOffset)];
        auto* t = track (trackID);
        // Audio clips land only on audio tracks and takes.
        if (t == nullptr || ! Takes::holdsAudioClips (*t))
            continue;
        ClipDocument c;
        c.id = ClipEdit::newID();
        c.filePath = item.clip.filePath;
        c.tempo = item.clip.tempo;
        c.changeFilePaths ([&] (const juce::String& path) { return relativePath (juce::File (path), folder); });
        c.originalDuration = item.clip.originalDuration;
        const double start = pasteTime + item.timeOffset;
        ClipEdit::setTrim (c, start, item.clip.sourceStartTime, item.clip.duration);
        ClipEdit::setGainDB (c, item.clip.gainDB);
        c.isMuted = item.clip.isMuted;
        ClipEdit::setFadeIn (c, item.clip.fadeInDuration);
        ClipEdit::setFadeOut (c, item.clip.fadeOutDuration);
        c.fadeInCurve = item.clip.fadeInCurve;
        c.fadeOutCurve = item.clip.fadeOutCurve;
        if (! Takes::isTake (*t))
            c.sourceTakeNumber = item.clip.sourceTakeNumber;
        t->clips.push_back (c);
        clipSelection[trackID].insert (c.id);
    }
    pasteMIDIClipboard (lanes, baseIndex);
    // Dots copied along with the clips, at the same distance from them.
    const auto pastedPoints = insertCopiedAutomationPoints();
    endClipEdit();
    if (! pastedPoints.empty())
    {
        automationSelection = pastedPoints;
        automationChanged();
    }
}

//==============================================================================
// Clip menu

std::vector<std::pair<juce::String, juce::String>> ProjectState::menuTargets (const juce::String& trackID, const juce::String& clipID) const
{
    if (const_cast<ProjectState*> (this)->clip (trackID, clipID) == nullptr)
        return {};
    if (! isClipSelected (trackID, clipID))
        return { { trackID, clipID } };
    return selectedAudioClips();
}

std::vector<std::pair<juce::String, juce::String>> ProjectState::splittableMenuTargets (const juce::String& trackID, const juce::String& clipID) const
{
    const double time = currentTime();
    std::vector<std::pair<juce::String, juce::String>> result;
    for (const auto& target : menuTargets (trackID, clipID))
    {
        const auto* c = const_cast<ProjectState*> (this)->clip (target.first, target.second);
        const double offset = time - c->startTime;
        if (offset > ClipEdit::minimumDuration && offset < c->duration - ClipEdit::minimumDuration)
            result.push_back (target);
    }
    return result;
}

void ProjectState::selectForMenu (const juce::String& trackID, const juce::String& clipID)
{
    if (track (trackID) != nullptr && ! isClipSelected (trackID, clipID))
        selectClip (trackID, clipID);
}

void ProjectState::editMenuTargets (const juce::String& trackID, const juce::String& clipID,
                                    const std::function<void (const juce::String&, ClipDocument&)>& edit)
{
    if (isEditLocked())
        return;
    selectForMenu (trackID, clipID);
    const auto targets = menuTargets (trackID, clipID);
    const auto folder = projectOpen ? projectFolder() : juce::File();
    beginClipEdit();
    for (const auto& [t, c] : targets)
        if (auto* target = clip (t, c); target != nullptr && resolvePath (target->filePath, folder).existsAsFile())
            edit (t, *target);
    endClipEdit();
}

void ProjectState::toggleMuteMenuTargets (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked())
        return;
    selectForMenu (trackID, clipID);
    const auto targets = menuTargets (trackID, clipID);
    const bool mute = std::any_of (targets.begin(), targets.end(),
                                   [this] (const auto& s) { return ! clip (s.first, s.second)->isMuted; });
    for (const auto& [t, c] : targets)
        clip (t, c)->isMuted = mute;
    clipsChanged();
}

void ProjectState::duplicateMenuTargets (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked())
        return;
    selectForMenu (trackID, clipID);
    const auto targets = menuTargets (trackID, clipID);
    if (targets.empty())
        return;
    double blockStart = std::numeric_limits<double>::max();
    for (const auto& [t, c] : targets)
        blockStart = std::min (blockStart, clip (t, c)->startTime);
    const double offset = currentTime() - blockStart;
    beginClipEdit();
    clipSelection.clear();
    timeRange.reset();
    for (const auto& [t, c] : targets)
    {
        auto copy = ClipEdit::duplicate (*clip (t, c), clip (t, c)->startTime + offset);
        track (t)->clips.push_back (copy);
        clipSelection[t].insert (copy.id);
    }
    endClipEdit();
}

void ProjectState::splitMenuTargets (const juce::String& trackID, const juce::String& clipID)
{
    if (audioEngine->isPlaying() || isEditLocked())
        return;
    selectForMenu (trackID, clipID);
    const auto targets = splittableMenuTargets (trackID, clipID);
    if (targets.empty())
        return;
    const double time = currentTime();
    beginClipEdit();
    // Both halves stay selected.
    for (const auto& [t, c] : targets)
        if (auto rightID = ClipEdit::splitClip (track (t)->clips, c, time))
            clipSelection[t].insert (*rightID);
    endClipEdit();
}

std::function<juce::String (const juce::String&)> ProjectState::clickedClips (const juce::String& trackID, const juce::String& clipID) const
{
    std::map<juce::String, juce::String> byTrack;
    for (const auto& together : groupClips (trackID, clipID))
        byTrack[together.trackID] = together.clipID;
    return [byTrack, clipID] (const juce::String& id)
    {
        const auto it = byTrack.find (id);
        return it != byTrack.end() ? it->second : clipID;
    };
}

bool ProjectState::canBringMenuTargetsToTop (const juce::String& trackID, const juce::String& clipID) const
{
    std::map<juce::String, std::set<juce::String>> byTrack;
    for (const auto& [t, c] : menuTargets (trackID, clipID))
        byTrack[t].insert (c);
    const auto clicked = clickedClips (trackID, clipID);
    for (const auto& t : doc.tracks)
        if (auto it = byTrack.find (t.id); it != byTrack.end())
            if (auto clips = t.clips; ClipLayering::raiseClips (clips, it->second, clicked (t.id)))
                return true;
    return false;
}

void ProjectState::bringMenuTargetsToTop (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked())
        return;
    selectForMenu (trackID, clipID);
    if (! canBringMenuTargetsToTop (trackID, clipID))
        return;
    std::map<juce::String, std::set<juce::String>> byTrack;
    for (const auto& [t, c] : menuTargets (trackID, clipID))
        byTrack[t].insert (c);
    const auto clicked = clickedClips (trackID, clipID);
    beginClipEdit();
    for (const auto& [t, ids] : byTrack)
        ClipLayering::raiseClips (track (t)->clips, ids, clicked (t));
    endClipEdit();
}

void ProjectState::bringHiddenClipToTop (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked() || clip (trackID, clipID) == nullptr)
        return;
    selectClip (trackID, clipID);
    bringMenuTargetsToTop (trackID, clipID);
}

void ProjectState::deleteMenuTargets (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked())
        return;
    selectForMenu (trackID, clipID);
    const auto targets = menuTargets (trackID, clipID);
    beginClipEdit();
    for (const auto& [t, c] : targets)
    {
        auto& clips = track (t)->clips;
        clips.erase (std::remove_if (clips.begin(), clips.end(), [&] (const ClipDocument& x) { return x.id == c; }), clips.end());
    }
    endClipEdit();
}

void ProjectState::normalizeClips (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked())
        return;
    selectForMenu (trackID, clipID);
    std::vector<FolderGroup::ClipRef> targets;
    for (const auto& [t, c] : menuTargets (trackID, clipID))
        targets.push_back ({ t, c });
    const auto sets = FolderGroup::clipSets (doc, targets);
    beginClipEdit();
    for (const auto& set : sets)
        normalizeClips (set);
    endClipEdit();
}

void ProjectState::normalizeClips (const std::vector<FolderGroup::ClipRef>& refs)
{
    const auto folder = projectOpen ? projectFolder() : juce::File();
    std::vector<ClipDocument*> clips;
    std::vector<double> peaks;
    for (const auto& ref : refs)
    {
        auto* c = clip (ref.trackID, ref.clipID);
        if (c == nullptr || ! resolvePath (c->filePath, folder).existsAsFile())
            continue;
        // The whole recording, also the parts hidden by trimming.
        const auto peak = peakAmplitude (resolvePath (c->filePath, folder), 0.0,
                                         std::max (c->originalDuration, c->sourceStartTime + c->duration));
        if (! peak.has_value())
            return;   // one that cannot be read leaves the set as it is
        clips.push_back (c);
        peaks.push_back ((double) *peak);
    }
    FolderGroup::normalizeGains (clips, peaks);
}

void ProjectState::reverseClips (const juce::String& trackID, const juce::String& clipID)
{
    juce::StringArray failed;
    editMenuTargets (trackID, clipID, [this, &failed] (const juce::String& t, ClipDocument& c)
    {
        const auto result = reverseClip (t, c);
        if (result.failed())
            failed.addIfNotAlreadyThere (result.getErrorMessage());
    });
    if (! failed.isEmpty())
        presentError (tr ("Some clips could not be reversed.") + "\n\n" + failed.joinIntoString ("\n"));
}

juce::Result ProjectState::reverseClip (const juce::String& trackID, ClipDocument& c)
{
    const auto folder = projectOpen ? projectFolder() : juce::File();
    const auto recordings = takesFolder();
    auto* owner = track (trackID);
    const auto destination = RecordingFileName::nextFile (recordings, "Reverse_" + RecordingFileName::cleanTrackName (owner != nullptr ? Takes::recordingName (doc, *owner) : juce::String()));
    recordings.createDirectory();
    const auto result = writeReversed (resolvePath (c.filePath, folder), c.sourceStartTime, c.duration, destination);
    if (result.failed())
    {
        destination.deleteFile();
        return result;
    }
    // The original file stays, so Undo simply points the clip back at it.
    const auto fadeIn = std::make_pair (c.fadeInDuration, c.fadeInCurve);
    const auto fadeOut = std::make_pair (c.fadeOutDuration, c.fadeOutCurve);
    ClipEdit::setTrim (c, c.startTime, 0.0, c.duration);
    c.filePath = relativePath (destination, folder);
    if (auto reader = openReader (destination); reader != nullptr && reader->sampleRate > 0.0)
        c.originalDuration = (double) reader->lengthInSamples / reader->sampleRate;
    // The new file is at the tempo it was made at.
    const bool follows = c.followsTempo();
    c.tempo = recordedTempo (c, doc.tempoMap);
    c.tempo->follows = follows;
    ClipEdit::setFadeIn (c, fadeOut.first);
    c.fadeInCurve = fadeOut.second;
    ClipEdit::setFadeOut (c, fadeIn.first);
    c.fadeOutCurve = fadeIn.second;
    return juce::Result::ok();
}

namespace
{
/** The Strip Silence settings dialog; asks again (after a beep) until the values are valid. */
void askStripSilenceSettings (juce::String threshold, juce::String minimum, juce::String fade,
                              std::function<void (double thresholdDB, double minimumDuration, double fadeSeconds)> done)
{
    auto* window = new juce::AlertWindow (tr ("Strip Silence"),
                                          tr ("Removes parts where every sample stays at or below the silence level for at least the given length, such as the unrecorded parts of stems from another DAW. The clips are split there and the silent pieces are deleted."),
                                          juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("threshold", threshold, tr ("Silence level:") + " (" + tr ("dB or lower") + ")");
    window->addTextEditor ("minimum", minimum, tr ("Minimum silence length:") + " (" + tr ("seconds") + ")");
    window->addTextEditor ("fade", fade, tr ("Fade in/out:") + " (" + tr ("ms") + ")");
    window->addButton (tr ("Strip Silence"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([window, done] (int result)
    {
        if (result != 1)
            return;
        const auto t = window->getTextEditorContents ("threshold");
        const auto m = window->getTextEditorContents ("minimum");
        const auto f = window->getTextEditorContents ("fade");
        const auto thresholdDB = parseSetting (t);
        const auto minimumDuration = parseSetting (m);
        const auto fadeMs = parseSetting (f);
        if (! thresholdDB || *thresholdDB < -144.0 || *thresholdDB > 0.0
            || ! minimumDuration || *minimumDuration < 0.01
            || ! fadeMs || *fadeMs < 0.0 || *fadeMs > 10000.0)
        {
            juce::LookAndFeel::getDefaultLookAndFeel().playAlertSound();
            juce::MessageManager::callAsync ([t, m, f, done] { askStripSilenceSettings (t, m, f, done); });
            return;
        }
        auto& props = AppSettings::get().properties();
        props.setValue (AppSettings::stripSilenceThresholdKey, *thresholdDB);
        props.setValue (AppSettings::stripSilenceMinimumKey, *minimumDuration);
        props.setValue (AppSettings::stripSilenceFadeKey, *fadeMs);
        done (*thresholdDB, *minimumDuration, *fadeMs / 1000.0);
    }), true);
    // As in the NSAlert, the first field takes the keys, its text selected.
    if (auto* first = window->getTextEditor ("threshold"))
    {
        first->grabKeyboardFocus();
        first->selectAll();
    }
}
} // namespace

void ProjectState::stripSilenceClips (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked())
        return;
    selectForMenu (trackID, clipID);
    const auto folder = projectOpen ? projectFolder() : juce::File();
    std::vector<std::pair<juce::String, juce::String>> targets;
    for (const auto& target : menuTargets (trackID, clipID))
        if (resolvePath (clip (target.first, target.second)->filePath, folder).existsAsFile())
            targets.push_back (target);
    if (targets.empty())
        return;
    auto& props = AppSettings::get().properties();
    askStripSilenceSettings (formatSetting (props.getDoubleValue (AppSettings::stripSilenceThresholdKey, -72.0)),
                             formatSetting (props.getDoubleValue (AppSettings::stripSilenceMinimumKey, 1.0)),
                             formatSetting (props.getDoubleValue (AppSettings::stripSilenceFadeKey, 10.0)),
                             [weak = juce::WeakReference<ProjectState> (this), targets] (double threshold, double minimum, double fade)
                             {
                                 if (auto* self = weak.get())
                                     self->finishStripSilence (targets, threshold, minimum, fade);
                             });
}

void ProjectState::finishStripSilence (std::vector<std::pair<juce::String, juce::String>> targets,
                                       double thresholdDB, double minimumDuration, double fadeDuration)
{
    if (isEditLocked())
        return;
    std::vector<FolderGroup::ClipRef> refs;
    for (const auto& [t, c] : targets)
        if (clip (t, c) != nullptr)   // the dialog was open: the clip may be gone
            refs.push_back ({ t, c });
    const auto sets = FolderGroup::clipSets (doc, refs);
    beginClipEdit();
    for (const auto& set : sets)
        stripSilence (set, thresholdDB, minimumDuration, fadeDuration);
    endClipEdit();
}

void ProjectState::stripSilence (const std::vector<FolderGroup::ClipRef>& set, double thresholdDB, double minimumDuration, double fadeDuration)
{
    const auto folder = projectOpen ? projectFolder() : juce::File();
    // Clips that go together are cut alike, where all of them are silent.
    std::vector<std::vector<FolderGroup::Range>> found;
    std::vector<double> durations;
    for (const auto& ref : set)
    {
        const auto& c = *clip (ref.trackID, ref.clipID);
        const auto file = resolvePath (c.filePath, folder);
        if (! file.existsAsFile())
            continue;
        const auto silences = silenceRanges (file, c.sourceStartTime, c.duration, thresholdDB, minimumDuration);
        if (! silences.has_value())
            return;
        found.push_back (*silences);
        durations.push_back (c.duration);
    }
    if (found.empty())
        return;
    const double length = clip (set.front().trackID, set.front().clipID)->duration;
    const auto silences = set.size() == 1 ? found.front() : FolderGroup::commonSilences (found, durations, length, minimumDuration);
    if (silences.empty())
        return;
    for (const auto& ref : set)
    {
        const auto pieces = ClipEdit::stripSilencePieces (*clip (ref.trackID, ref.clipID), silences, fadeDuration, minimumDuration, length);
        ClipEdit::replaceClip (track (ref.trackID)->clips, ref.clipID, pieces);
        for (const auto& p : pieces)
            clipSelection[ref.trackID].insert (p.id);
    }
}

//==============================================================================
// Files

namespace
{
/** The file inside the recordings folder: itself when already there, else a copy "Import_NNN.wav". */
juce::Result managedRecordingFile (const juce::File& source, const juce::File& recordings, juce::File& result)
{
    if (source.isAChildOf (recordings))
    {
        result = source;
        return juce::Result::ok();
    }
    if (! recordings.createDirectory())
        return juce::Result::fail (recordings.getFullPathName());
    const auto destination = RecordingFileName::nextFile (recordings, "Import");
    if (! source.copyFileTo (destination))
        return juce::Result::fail (destination.getFullPathName());
    result = destination;
    return juce::Result::ok();
}
} // namespace

void ProjectState::importAudioFile (const juce::File& file, const juce::String& trackID)
{
    auto* t = track (trackID);
    if (audioEngine->isPlaying() || isEditLocked() || t == nullptr || ! Takes::holdsAudioClips (*t))
        return;
    juce::String clipID;
    const auto result = importAudioClip (file, trackID, currentTime(), clipID);
    if (result.failed())
    {
        presentError (trFormat ("Could not read the WAV file.\n\n%@", { result.getErrorMessage() }));
        return;
    }
    selectClip (trackID, clipID);
    clipsChanged();
}

juce::Result ProjectState::importAudioClip (const juce::File& file, const juce::String& trackID, double startTime, juce::String& clipID)
{
    if (track (trackID) == nullptr)
        return juce::Result::fail ("No such track.");
    const auto recordings = takesFolder();
    const double rate = audio.currentSampleRate();
    // Files at another sample rate or bit depth are converted to a 24-bit WAV
    // at the current rate as they are copied in.
    const auto ready = is24BitPCM (file, rate);
    if (! ready.has_value())
        return juce::Result::fail (file.getFileName());
    juce::File managed;
    juce::Result result = juce::Result::ok();
    if (*ready)
        result = managedRecordingFile (file, recordings, managed);
    else if (! recordings.createDirectory())
        result = juce::Result::fail (recordings.getFullPathName());
    else
    {
        managed = RecordingFileName::nextFile (recordings, "Import");
        result = writeConverted (file, managed, rate);
        if (result.failed())
            managed.deleteFile();
    }
    if (result.failed())
        return result;

    auto reader = openReader (managed);
    const double length = reader != nullptr && reader->sampleRate > 0.0 ? (double) reader->lengthInSamples / reader->sampleRate : 0.0;
    reader.reset();
    // One undo step, so undo takes the imported clip away again.
    recordClipEdit();
    ClipDocument c;
    c.id = ClipEdit::newID();
    c.startTime = std::max (0.0, startTime);
    c.duration = std::max (ClipEdit::minimumDuration, length);
    c.originalDuration = length;
    c.filePath = relativePath (managed, projectOpen ? projectFolder() : juce::File());
    track (trackID)->clips.push_back (c);
    clipID = c.id;
    clipsChanged();
    return juce::Result::ok();
}

void ProjectState::locateClipFile (const juce::String& trackID, const juce::String& clipID)
{
    if (audioEngine->isPlaying() || isEditLocked() || clip (trackID, clipID) == nullptr)
        return;
    chooser = std::make_unique<juce::FileChooser> (tr ("Choose Recording File"), takesFolder(), "*.wav", true);
    const auto flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles;
    chooser->launchAsync (flags, [weak = juce::WeakReference<ProjectState> (this), trackID, clipID] (const juce::FileChooser& fc)
    { ClipStretcher::whenIdle ([weak, trackID, clipID, source = fc.getResult()]
    {
        auto* self = weak.get();
        if (self == nullptr || source == juce::File())
            return;
        auto* target = self->clip (trackID, clipID);
        if (target == nullptr || self->audioEngine->isPlaying() || self->isEditLocked())
            return;
        auto reader = openReader (source);
        if (reader == nullptr)
        {
            presentError (trFormat ("Could not read the recording file.\n\n%@", { source.getFileName() }));
            return;
        }
        const double rate = reader->sampleRate;
        reader.reset();
        const double expected = self->audio.currentSampleRate();
        if (std::abs (rate - expected) > 0.5)
        {
            presentError (trFormat ("This recording file cannot be used.\n\nSample rate: %lld Hz (required: %lld Hz)",
                                    { juce::String (juce::roundToInt (rate)), juce::String (juce::roundToInt (expected)) }));
            return;
        }
        juce::File managed;
        if (auto result = managedRecordingFile (source, self->takesFolder(), managed); result.failed())
        {
            presentError (trFormat ("Could not read the recording file.\n\n%@", { result.getErrorMessage() }));
            return;
        }
        const auto folder = self->projectOpen ? self->projectFolder() : juce::File();
        // Every clip of the missing file (by its name) now plays the chosen one.
        const auto originalName = resolvePath (target->filePath, folder).getFileName();
        const auto newPath = relativePath (managed, folder);
        for (auto& t : self->doc.tracks)
            for (auto& c : t.clips)
                if (resolvePath (c.filePath, folder).getFileName() == originalName)
                {
                    c.filePath = newPath;
                    // A stretched copy's tempo says nothing about another file.
                    if (c.isStretched())
                        c.tempo.reset();
                }
        self->refreshClipMetadata();
        self->clipsChanged();
    }); });
}

//==============================================================================
// Group drag

void ProjectState::beginGroupDrag()
{
    groupDragStarts.clear();
    dragCopyIDs.clear();
    for (const auto& t : doc.tracks)
        for (const auto& c : t.clips)
            if (isClipSelected (t.id, c.id))
                groupDragStarts[c.id] = c.startTime;
}

void ProjectState::duplicateSelectedClipsInPlace()
{
    // A copy of each selected clip stays where it is, just below the original.
    for (auto& t : doc.tracks)
    {
        std::vector<ClipDocument> rebuilt;
        for (const auto& c : t.clips)
        {
            if (isClipSelected (t.id, c.id))
            {
                rebuilt.push_back (ClipEdit::duplicate (c, c.startTime));
                dragCopyIDs.insert (rebuilt.back().id);
            }
            rebuilt.push_back (c);
        }
        t.clips = std::move (rebuilt);
    }
}

void ProjectState::updateGroupDrag (double delta)
{
    double earliest = 0.0;
    if (! groupDragStarts.empty())
    {
        earliest = std::numeric_limits<double>::max();
        for (const auto& [id, start] : groupDragStarts)
            earliest = std::min (earliest, start);
    }
    const double clamped = std::max (-earliest, delta);
    for (auto& t : doc.tracks)
        for (auto& c : t.clips)
            if (auto it = groupDragStarts.find (c.id); it != groupDragStarts.end())
                c.startTime = it->second + clamped;
    sendChangeMessage();
}

bool ProjectState::isSelectionFixedToLanes() const
{
    return std::any_of (doc.tracks.begin(), doc.tracks.end(), [&] (const TrackDocument& t)
    {
        return FolderGroup::folderOf (doc, t) != nullptr
            && std::any_of (t.clips.begin(), t.clips.end(), [&] (const ClipDocument& c) { return isClipSelected (t.id, c.id); });
    });
}

bool ProjectState::canMoveSelectedClips (int trackDelta) const
{
    if (trackDelta != 0 && isSelectionFixedToLanes())
        return false;
    const auto lanes = visibleTrackIDs();
    for (int i = 0; i < (int) lanes.size(); ++i)
    {
        const auto* lane = const_cast<ProjectState*> (this)->track (lanes[(size_t) i]);
        if (std::none_of (lane->clips.begin(), lane->clips.end(),
                          [&] (const ClipDocument& c) { return isClipSelected (lane->id, c.id); }))
            continue;
        const int destination = i + trackDelta;
        if (destination < 0 || destination >= (int) lanes.size())
            return false;
        auto* t = const_cast<ProjectState*> (this)->track (lanes[(size_t) destination]);
        if (t == nullptr || ! Takes::holdsAudioClips (*t))
            return false;
    }
    return true;
}

void ProjectState::endGroupDrag (int trackDelta)
{
    const auto starts = std::move (groupDragStarts);
    groupDragStarts.clear();
    const auto copies = std::move (dragCopyIDs);
    dragCopyIDs.clear();
    if (trackDelta == 0 || ! canMoveSelectedClips (trackDelta))
    {
        // A copy exactly under its original would only be hidden there.
        bool isMoved = false;
        for (const auto& t : doc.tracks)
            for (const auto& c : t.clips)
                if (auto it = starts.find (c.id); it != starts.end() && it->second != c.startTime)
                    isMoved = true;
        if (! isMoved && ! copies.empty())
            for (auto& t : doc.tracks)
                t.clips.erase (std::remove_if (t.clips.begin(), t.clips.end(),
                                               [&] (const ClipDocument& c) { return copies.count (c.id) > 0; }), t.clips.end());
        return;
    }
    struct Move { juce::String clipID, from, to; };
    std::vector<Move> moves;
    const auto lanes = visibleTrackIDs();
    for (int i = 0; i < (int) lanes.size(); ++i)
    {
        // In layer order, so the moved clips keep their order on top of the destination.
        for (const auto& c : track (lanes[(size_t) i])->clips)
            if (isClipSelected (lanes[(size_t) i], c.id))
            {
                const int destination = i + trackDelta;
                if (destination < 0 || destination >= (int) lanes.size())
                    return;
                moves.push_back ({ c.id, lanes[(size_t) i], lanes[(size_t) destination] });
            }
    }
    // All removed first, then added: a clip moving down never meets its own track's moves twice.
    std::vector<std::pair<juce::String, ClipDocument>> removed;
    for (const auto& m : moves)
    {
        auto& clips = track (m.from)->clips;
        auto it = std::find_if (clips.begin(), clips.end(), [&] (const ClipDocument& c) { return c.id == m.clipID; });
        if (it == clips.end())
            continue;
        removed.push_back ({ m.to, *it });
        Takes::updateSourceTake (removed.back().second, *track (m.from), *track (m.to));
        clips.erase (it);
        clipSelection[m.from].erase (m.clipID);
    }
    for (auto& [to, c] : removed)
    {
        track (to)->clips.push_back (c);
        clipSelection[to].insert (c.id);
    }
    if (! moves.empty())
        doc.selectedTrackId = moves.front().to;
}

void ProjectState::beginClipDragPreview()
{
    ClipDragPreview preview;
    for (const auto& [id, start] : groupDragStarts)
        preview.clipIDs.insert (id);
    dragPreview = preview;
}

void ProjectState::updateClipDragPreview (double verticalOffset, int trackDelta)
{
    if (! dragPreview.has_value())
        return;
    // Clips in a group folder are not lifted out of their lanes.
    dragPreview->verticalOffset = isSelectionFixedToLanes() ? 0.0 : verticalOffset;
    dragPreview->trackDelta = canMoveSelectedClips (trackDelta) ? trackDelta : 0;
    sendChangeMessage();
}

void ProjectState::endClipDragPreview()
{
    dragPreview.reset();
    sendChangeMessage();
}

std::vector<ClipDocument> ProjectState::layeringClips (const TrackDocument& t) const
{
    if (! dragPreview.has_value() || dragPreview->trackDelta == 0)
        return t.clips;
    const auto lanes = visibleTrackIDs();
    auto it = std::find (lanes.begin(), lanes.end(), t.id);
    if (it == lanes.end())
        return t.clips;
    std::vector<ClipDocument> clips;
    for (const auto& c : t.clips)
        if (dragPreview->clipIDs.count (c.id) == 0)
            clips.push_back (c);
    const int sourceIndex = (int) (it - lanes.begin()) - dragPreview->trackDelta;
    if (sourceIndex >= 0 && sourceIndex < (int) lanes.size())
        for (const auto& c : const_cast<ProjectState*> (this)->track (lanes[(size_t) sourceIndex])->clips)
            if (dragPreview->clipIDs.count (c.id) > 0)
                clips.push_back (c);
    return clips;
}

//==============================================================================
// Undo / redo

ProjectState::EditSnapshot ProjectState::makeSnapshot() const
{
    EditSnapshot s;
    for (const auto& t : doc.tracks)
    {
        s.clips[t.id] = t.clips;
        s.selection[t.id] = selectedClipIDs (t.id);
        s.midiClips[t.id] = t.midiClips;
        s.automation[t.id] = t.volumeAutomation;
    }
    s.masterAutomation = doc.masterVolumeAutomation;
    if (doc.chordTrack.has_value())
        s.chords = doc.chordTrack->chords;
    s.tempoMap = doc.tempoMap;
    return s;
}

bool ProjectState::sameContent (const EditSnapshot& a, const EditSnapshot& b)
{
    auto sameMaps = [] (const auto& x, const auto& y, auto same)
    {
        if (x.size() != y.size())
            return false;
        for (const auto& [key, value] : x)
        {
            auto it = y.find (key);
            if (it == y.end() || ! same (value, it->second))
                return false;
        }
        return true;
    };
    return sameMaps (a.clips, b.clips, ClipEdit::sameClips)
        && sameMaps (a.midiClips, b.midiClips, ClipEdit::sameMIDIClips)
        && sameMaps (a.automation, b.automation, ClipEdit::sameAutomation)
        && ClipEdit::sameAutomation (a.masterAutomation, b.masterAutomation)
        && a.chords == b.chords;
}

void ProjectState::restoreSnapshot (const EditSnapshot& s)
{
    if (s.restoresTempoMap)
    {
        const auto old = doc.tempoMap;
        doc.tempoMap = s.tempoMap;
        keepView (old, s.tempoMap);
    }
    // A track added after the snapshot keeps what it has (adding tracks is not undone).
    for (auto& t : doc.tracks)
    {
        auto clips = s.clips.find (t.id);
        if (clips == s.clips.end())
            continue;
        t.clips = clips->second;
        if (auto a = s.automation.find (t.id); a != s.automation.end())
            t.volumeAutomation = a->second;
        else
            t.volumeAutomation.clear();
        // Edits never reach a track hidden in a closed folder.
        auto sel = s.selection.find (t.id);
        clipSelection[t.id] = isTrackVisible (t) && sel != s.selection.end() ? sel->second : std::set<juce::String>();
        if (auto m = s.midiClips.find (t.id); m != s.midiClips.end())
            t.midiClips = m->second;
    }
    doc.masterVolumeAutomation = s.masterAutomation;
    // Adding or removing the chord track is not undone, only its chords.
    if (doc.chordTrack.has_value() && s.chords.has_value())
    {
        doc.chordTrack->chords = *s.chords;
        for (auto it = chordSelection.begin(); it != chordSelection.end();)
            it = ChordTrack::find (*s.chords, *it) == nullptr ? chordSelection.erase (it) : std::next (it);
    }
    timeRange.reset();
    restoreMissingStretchedFiles();
    clipsChanged();
}

void ProjectState::beginClipEdit()
{
    if (activeEdit.has_value())
        return;
    noteRecordedTempos();
    activeEdit = makeSnapshot();
}

void ProjectState::endClipEdit (bool syncEngineAfter)
{
    endClipEdit (syncEngineAfter, {});
}

void ProjectState::endClipEdit (bool syncEngineAfter, const std::vector<std::set<juce::String>>& wantedSeams)
{
    if (clipEditHoldDepth > 0 && activeEdit.has_value())
    {
        // Inside a batch: its one undo step stays open.
        if (syncEngineAfter)
            clipsChanged();
        else
            sendChangeMessage();
        return;
    }
    if (activeEdit.has_value())
    {
        auto snapshot = std::move (*activeEdit);
        activeEdit.reset();
        StretchResult stretched;
        try
        {
            stretched = refreshStretchedClips();
        }
        catch (const std::exception& e)   // out of memory, say
        {
            stretched = { false, false, false, e.what() };
        }
        snapshot.restoresTempoMap = ! (snapshot.tempoMap == doc.tempoMap);
        if (! stretched.ok)
        {
            // Taken back as a whole: the clips would be off the beat.
            ++takenBackEdits;
            restoreSnapshot (snapshot);
            if (! stretched.cancelled)
                presentError (trFormat ("The recordings could not be fitted to the tempo, so the change was taken back.\n\n%@", { stretched.error }));
            return;
        }
        syncEngineAfter = syncEngineAfter || stretched.changed;
        // Clips that newly overlap get a short crossfade, in the same undo step.
        FolderGroup::addSeamFades (snapshot.clips, doc, wantedSeams);
        // A press on a handle without moving it changes nothing: no undo step.
        if (snapshot.restoresTempoMap || ! sameContent (snapshot, makeSnapshot()))
        {
            undoStack.push_back (std::move (snapshot));
            redoStack.clear();
        }
    }
    if (syncEngineAfter)
        clipsChanged();
    else
        sendChangeMessage();
}

void ProjectState::recordClipEdit()
{
    if (clipEditHoldDepth > 0 && activeEdit.has_value())
        return;   // the batch's undo step holds it
    undoStack.push_back (makeSnapshot());
    redoStack.clear();
}

void ProjectState::resetHistory()
{
    undoStack.clear();
    redoStack.clear();
    activeEdit.reset();
    groupDragStarts.clear();
    dragCopyIDs.clear();
    chordSelection.clear();
}

bool ProjectState::canUndo() const
{
    return ! undoStack.empty() && ! audioEngine->isPlaying() && ! isRecordingLocked();
}

bool ProjectState::canRedo() const
{
    return ! redoStack.empty() && ! audioEngine->isPlaying() && ! isRecordingLocked();
}

void ProjectState::undo()
{
    // Not until the takes are in: the snapshot has no take yet.
    if (! canUndo())
        return;
    auto snapshot = std::move (undoStack.back());
    undoStack.pop_back();
    redoStack.push_back (makeSnapshot());
    redoStack.back().restoresTempoMap = snapshot.restoresTempoMap;
    restoreSnapshot (snapshot);
}

void ProjectState::redo()
{
    if (! canRedo())
        return;
    auto snapshot = std::move (redoStack.back());
    redoStack.pop_back();
    undoStack.push_back (makeSnapshot());
    undoStack.back().restoresTempoMap = snapshot.restoresTempoMap;
    restoreSnapshot (snapshot);
}
} // namespace mydaw
