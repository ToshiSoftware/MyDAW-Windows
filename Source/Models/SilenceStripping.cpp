// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "SilenceStripping.h"
#include "ClipEditing.h"
#include "ClipLayering.h"

#include <algorithm>
#include <cmath>

namespace mydaw
{
FadeCurve SilenceSettings::curve() const { return Fade::withMidpoint (midpoint); }

// ClipLevels ---------------------------------------------------------------------------

std::optional<ClipLevels> ClipLevels::make (const ClipDocument& clip, const std::vector<std::vector<juce::int16>>& channels,
                                            int samplesPerBlock, double sampleRate)
{
    const bool hasBlocks = std::any_of (channels.begin(), channels.end(), [] (const auto& c) { return ! c.empty(); });
    if (! hasBlocks || ! (sampleRate > 0.0) || ! (clip.duration > 0.0))
        return std::nullopt;
    ClipLevels levels;
    levels.step = samplesPerBlock / sampleRate;
    levels.length = clip.duration;
    const auto first = (size_t) std::max (0.0, clip.sourceStartTime / levels.step);
    levels.offset = (double) first * levels.step - clip.sourceStartTime;
    const float gain = (float) ClipEdit::linearGain (clip.gainDB);
    size_t blocks = 0;
    for (const auto& channel : channels)
        blocks = std::max (blocks, channel.size() / 2);
    // Past the end of the file: silent. One block stands for all of it: a damaged
    // project can hold a clip of years, too long for a value per block.
    levels.values.assign (std::min (levels.blockCount(), (blocks > first ? blocks - first : 0) + 1), 0.0f);
    for (const auto& channel : channels)
        for (size_t i = 0; i < levels.values.size() && (first + i) * 2 + 1 < channel.size(); ++i)
        {
            const int low = channel[(first + i) * 2], high = channel[(first + i) * 2 + 1];
            levels.values[i] = std::max (levels.values[i], (float) std::max (-low, high) / 32767.0f * gain);
        }
    return levels;
}

size_t ClipLevels::blockCount() const { return (size_t) std::max (0.0, std::ceil ((length - offset) / step)); }

void ClipLevels::merge (const ClipLevels& other)
{
    // The other file may go on after this one's end; again a silent block for the rest.
    const double otherEnd = other.offset + (double) other.values.size() * other.step;
    const auto needed = std::min (blockCount(), (size_t) std::max (0.0, std::ceil ((otherEnd - offset) / step)) + 1);
    if (needed > values.size())
        values.resize (needed, 0.0f);
    for (size_t i = 0; i < values.size(); ++i)
    {
        const double start = offset + (double) i * step;
        const double first = std::max (0.0, std::floor ((start - other.offset) / other.step));
        const double last = std::min ((double) other.values.size(), std::ceil ((start + step - other.offset) / other.step));
        for (double place = first; place < last; place += 1.0)
            values[i] = std::max (values[i], other.values[(size_t) place]);
    }
}

std::vector<KeptPiece> ClipLevels::keptPieces (const SilenceSettings& settings) const
{
    const float threshold = (float) std::pow (10.0, settings.thresholdDB / 20.0);
    // Clips are at least 20 ms long, so a shorter sound is widened.
    constexpr double shortest = 0.0205;
    const double fade = std::max (0.0, settings.fade);
    std::vector<KeptPiece> pieces;
    std::optional<double> soundStart = 0.0;
    for (size_t index = 0; index < values.size();)
    {
        if (values[index] > threshold)
        {
            ++index;
            continue;
        }
        const size_t first = index;
        while (index < values.size() && values[index] <= threshold)
            ++index;
        const bool isAtStart = first == 0, isAtEnd = index == values.size();
        if (isAtStart && isAtEnd)
            return {};
        const double start = std::max (0.0, offset + (double) first * step);
        const double end = isAtEnd ? length : offset + (double) index * step;
        const double fades = isAtStart || isAtEnd ? fade : 2.0 * fade;
        if (end - start < settings.minimumSilence - step / 2.0 || end - start <= fades + shortest)
            continue;
        if (! isAtStart && soundStart.has_value())
            pieces.push_back ({ *soundStart, start + fade, *soundStart > 0.0, true });
        if (isAtEnd)
            soundStart.reset();
        else
            soundStart = end - fade;
    }
    if (soundStart.has_value())
        pieces.push_back ({ *soundStart, length, *soundStart > 0.0, false });
    for (auto& piece : pieces)
    {
        const double missing = shortest - (piece.end - piece.start);
        if (! (missing > 0.0))
            continue;
        // Only cut ends can go outwards.
        if (piece.isCutAtStart && piece.isCutAtEnd)
        {
            piece.start = std::max (0.0, piece.start - missing / 2.0);
            piece.end = std::min (length, piece.start + shortest);
        }
        else if (piece.isCutAtStart)
            piece.start = std::max (0.0, piece.start - missing);
        else if (piece.isCutAtEnd)
            piece.end = std::min (length, piece.end + missing);
    }
    return pieces;
}

// SilenceCuts --------------------------------------------------------------------------

SilenceCuts SilenceCuts::make (const std::vector<KeptPiece>& kept, const ClipDocument& clip, const SilenceSettings& settings)
{
    SilenceCuts result;
    result.thresholdDB = settings.thresholdDB;
    for (const auto& k : kept)
    {
        Piece p;
        p.start = k.start;
        // A group's clips may differ in length by a hair.
        p.end = k.isCutAtEnd ? k.end : clip.duration;
        const double length = p.end - p.start;
        p.fadeIn = std::min (length, k.isCutAtStart ? settings.fade : clip.fadeInDuration);
        p.fadeOut = std::min (length, k.isCutAtEnd ? settings.fade : clip.fadeOutDuration);
        p.fadeInCurve = k.isCutAtStart ? settings.curve() : clip.fadeInCurve;
        p.fadeOutCurve = k.isCutAtEnd ? settings.curve() : clip.fadeOutCurve;
        result.pieces.push_back (p);
    }
    return result;
}

std::optional<double> SilenceCuts::gain (double time) const
{
    const auto it = std::partition_point (pieces.begin(), pieces.end(), [time] (const Piece& p) { return p.end <= time; });
    if (it == pieces.end() || it->start > time)
        return std::nullopt;
    const double in = it->fadeIn > 0.0 ? Fade::value (it->fadeInCurve, (time - it->start) / it->fadeIn) : 1.0;
    const double out = it->fadeOut > 0.0 ? Fade::value (it->fadeOutCurve, (it->end - time) / it->fadeOut) : 1.0;
    return std::min (in, out);
}

// SilencePreview -----------------------------------------------------------------------

SilencePreview::SilencePreview (const ProjectDocument& doc, std::vector<Target> targets, const SilenceSettings& settings)
    : list (std::move (targets))
{
    for (const auto& target : list)
        for (const auto& ref : target.members)
            if (const auto* c = FolderGroup::clip (doc, ref))
                places[ref.clipID] = placeOf (*c);
    setSettings (doc, settings);
}

SilencePreview::Place SilencePreview::placeOf (const ClipDocument& c)
{
    return { c.startTime, c.sourceStartTime, c.duration, c.gainDB };
}

void SilencePreview::setSettings (const ProjectDocument& doc, const SilenceSettings& settings)
{
    current = settings;
    kept.clear();
    cuts.clear();
    for (const auto& target : list)
    {
        kept.push_back (target.levels.keptPieces (settings));
        for (const auto& ref : target.members)
            if (const auto* c = FolderGroup::clip (doc, ref))
                cuts[ref.clipID] = SilenceCuts::make (kept.back(), *c, settings);
    }
}

const SilenceCuts* SilencePreview::cutsOf (const juce::String& clipID) const
{
    const auto it = cuts.find (clipID);
    return it != cuts.end() ? &it->second : nullptr;
}

bool SilencePreview::isCurrent (const ProjectDocument& doc) const
{
    for (const auto& target : list)
        for (const auto& ref : target.members)
        {
            const auto* c = FolderGroup::clip (doc, ref);
            const auto place = places.find (ref.clipID);
            if (c == nullptr || place == places.end() || place->second != placeOf (*c))
                return false;
        }
    return true;
}

bool SilencePreview::changesAnything() const
{
    return std::any_of (kept.begin(), kept.end(), [] (const auto& pieces)
                        { return pieces.size() != 1 || pieces[0].isCutAtStart || pieces[0].isCutAtEnd; });
}

bool SilencePreview::isAllSilent() const
{
    return std::all_of (kept.begin(), kept.end(), [] (const auto& pieces) { return pieces.empty(); });
}

int SilencePreview::pieceCount() const
{
    int count = 0;
    for (size_t i = 0; i < list.size(); ++i)
        count += (int) (list[i].members.size() * kept[i].size());
    return count;
}

double SilencePreview::removedDuration() const
{
    double removed = 0.0;
    for (size_t i = 0; i < list.size(); ++i)
    {
        removed += list[i].levels.length;
        for (const auto& piece : kept[i])
            removed -= piece.end - piece.start;
    }
    return removed;
}
} // namespace mydaw
