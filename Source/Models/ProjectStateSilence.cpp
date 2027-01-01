// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Strip Silence and the settings of the automatic fades (the ProjectState parts
// of SilenceStripping.swift and ProjectState.swift).

#include "ProjectState.h"
#include "AppSettings.h"
#include "ClipEditing.h"
#include "ClipLayering.h"
#include "../Views/WaveformCache.h"

#include <cmath>

namespace mydaw
{
namespace
{
/** nullopt while the waveform is being read, and without a file. */
std::optional<ClipLevels> levelsOf (const ClipDocument& c, const juce::File& file)
{
    const auto peaks = WaveformCache::instance().peaks (file);
    if (peaks == nullptr)
        return std::nullopt;
    return ClipLevels::make (c, peaks->fine.channels, WaveformPeaks::fineSamplesPerPeak, peaks->sampleRate);
}
} // namespace

bool ProjectState::canStripSilence (const juce::String& trackID, const juce::String& clipID) const
{
    if (isEditLocked())
        return false;
    const auto folder = projectOpen ? projectFolder() : juce::File();
    for (const auto& [t, c] : menuTargets (trackID, clipID))
        if (const auto* found = FolderGroup::clip (doc, { t, c }))
            if (WaveformCache::instance().peaks (resolvePath (found->filePath, folder)) != nullptr)
                return true;
    return false;
}

SilenceSettings ProjectState::rememberedSilenceSettings()
{
    const auto& properties = AppSettings::get().properties();
    auto read = [&] (const char* key, double low, double high, double fallback, double scale = 1.0)
    {
        if (! properties.containsKey (key))
            return fallback;
        const double value = properties.getDoubleValue (key);
        return std::isfinite (value) ? juce::jlimit (low, high, value * scale) : fallback;
    };
    SilenceSettings s;
    s.thresholdDB = read (AppSettings::stripSilenceThresholdKey, SilenceSettings::lowestThreshold, SilenceSettings::highestThreshold, s.thresholdDB);
    s.minimumSilence = read (AppSettings::stripSilenceMinimumKey, SilenceSettings::shortestSilence, SilenceSettings::longestSilence, s.minimumSilence);
    s.fade = read (AppSettings::stripSilenceFadeKey, 0.0, SilenceSettings::longestFade, s.fade, 0.001);
    s.midpoint = read (AppSettings::stripSilenceMidpointKey, Fade::minimumMidpoint, Fade::maximumMidpoint, s.midpoint);
    return s;
}

void ProjectState::showStripSilence (const juce::String& trackID, const juce::String& clipID)
{
    if (isEditLocked())
        return;
    cancelStripSilence();
    closeClipPitch();
    selectForMenu (trackID, clipID);
    const auto folder = projectOpen ? projectFolder() : juce::File();
    std::vector<FolderGroup::ClipRef> refs;
    for (const auto& [t, c] : menuTargets (trackID, clipID))
        if (resolvePath (clip (t, c)->filePath, folder).existsAsFile())
            refs.push_back ({ t, c });
    std::vector<SilencePreview::Target> targets;
    for (const auto& set : FolderGroup::clipSets (doc, refs))
    {
        std::optional<ClipLevels> merged;
        bool complete = true;
        for (const auto& ref : set)
        {
            const auto* c = clip (ref.trackID, ref.clipID);
            const auto levels = levelsOf (*c, resolvePath (c->filePath, folder));
            if (! levels.has_value())
            {
                complete = false;
                break;
            }
            if (merged.has_value())
                merged->merge (*levels);
            else
                merged = levels;
        }
        if (complete && merged.has_value())
            targets.push_back ({ set, std::move (*merged) });
    }
    if (targets.empty())
        return;
    preview.emplace (doc, std::move (targets), rememberedSilenceSettings());
    ++previewSerial;
    sendChangeMessage();
}

void ProjectState::setSilenceSettings (const SilenceSettings& settings)
{
    if (! preview.has_value() || settings == preview->settings())
        return;
    preview->setSettings (doc, settings);
    sendChangeMessage();
}

void ProjectState::cancelStripSilence()
{
    if (! preview.has_value())
        return;
    preview.reset();
    sendChangeMessage();
}

void ProjectState::applyStripSilence()
{
    if (! preview.has_value())
        return;
    const auto confirmed = std::move (*preview);
    cancelStripSilence();
    if (isEditLocked() || ! confirmed.isCurrent (doc) || ! confirmed.changesAnything() || confirmed.isAllSilent())
        return;
    const auto& settings = confirmed.settings();
    auto& properties = AppSettings::get().properties();
    properties.setValue (AppSettings::stripSilenceThresholdKey, settings.thresholdDB);
    properties.setValue (AppSettings::stripSilenceMinimumKey, settings.minimumSilence);
    properties.setValue (AppSettings::stripSilenceFadeKey, settings.fade * 1000.0);
    properties.setValue (AppSettings::stripSilenceMidpointKey, settings.midpoint);

    beginClipEdit();
    std::set<juce::String> made;
    for (const auto& target : confirmed.targets())
        for (const auto& ref : target.members)
        {
            const auto* cuts = confirmed.cutsOf (ref.clipID);
            if (cuts == nullptr)
                continue;
            const auto source = *clip (ref.trackID, ref.clipID);
            std::vector<ClipDocument> pieces;
            for (const auto& part : cuts->pieces)
            {
                auto piece = ClipEdit::piece (source, source.startTime + part.start, source.startTime + part.end);
                if (! piece.has_value())
                    continue;
                ClipEdit::setFadeIn (*piece, part.fadeIn);
                ClipEdit::setFadeOut (*piece, part.fadeOut);
                piece->fadeInCurve = part.fadeInCurve;
                piece->fadeOutCurve = part.fadeOutCurve;
                made.insert (piece->id);
                pieces.push_back (std::move (*piece));
            }
            ClipEdit::replaceClip (track (ref.trackID)->clips, ref.clipID, pieces);
            clipSelection[ref.trackID].erase (ref.clipID);
            for (const auto& piece : pieces)
                clipSelection[ref.trackID].insert (piece.id);
        }
    // Their fades were chosen here, also when that is none.
    endClipEdit (true, {}, made);
}

void ProjectState::setFadeSettings (const ClipFadeSettings& settings)
{
    doc.fadeSettings = settings;
    sendChangeMessage();
}

void ProjectState::markClipsTrimmed()
{
    if (clipHandleEdit.has_value())
        trimmedClips = clipHandleEdit->clipIDs();
}
} // namespace mydaw
