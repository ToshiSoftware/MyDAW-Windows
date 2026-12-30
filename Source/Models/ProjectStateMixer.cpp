// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The mixer part of ProjectState: FX channels and sends (ProjectState.swift),
// operating several channels together (ProjectState+MixerGroup.swift) and the
// volume automation line ([A], ProjectState+VolumeAutomation.swift).
//
// Mixer values are not undo steps (as on the Mac); the automation dots are,
// together with the clips.

#include "ProjectState.h"
#include "Takes.h"
#include "../Audio/AudioEngine.h"
#include "ClipEditing.h"
#include "Localization.h"
#include "MIDITiming.h"
#include "MixerScale.h"
#include "VolumeAutomation.h"

namespace mydaw
{
namespace
{
/** SwiftUI's .purple in the dark appearance (FXChannel's default colour). */
const ColorDocument defaultFXColor { 0.749, 0.353, 0.949, 1.0 };

/** A dot may not reach its neighbour: the line stays a function of time. */
constexpr double minimumPointSpacing = 0.001;

juce::String newID()
{
    return juce::Uuid().toDashedString().toUpperCase();
}

/** Fader level in dB, -∞ counted as the fader's floor so a change from or to the bottom stays finite. */
double groupDecibels (float gain)
{
    return std::max (MixerScale::floorDecibels, MixerScale::decibels (gain));
}

float groupGain (double decibels)
{
    return std::min (MixerGain::maximum, MixerScale::gain (decibels));
}

/** A follower's new level. One at -∞ stays there unless the operated channel
    started at -∞ too, so a channel that was off (a send above all) is not
    turned on at an inaudible level. */
std::optional<float> followerGain (double base, double delta, double operatedBase)
{
    if (base <= MixerScale::floorDecibels && operatedBase > MixerScale::floorDecibels)
        return std::nullopt;
    return groupGain (base + delta);
}

/** Swift's Int(String): optional sign and digits only. */
std::optional<juce::int64> parseInteger (const juce::String& text)
{
    auto digits = text.startsWithChar ('+') || text.startsWithChar ('-') ? text.substring (1) : text;
    if (digits.isEmpty() || ! digits.containsOnly ("0123456789") || digits.length() > 18)
        return std::nullopt;
    const auto value = digits.getLargeIntValue();
    return text.startsWithChar ('-') ? -value : value;
}
} // namespace

// FX channels and sends ------------------------------------------------------------

FXChannelDocument* ProjectState::fxChannel (const juce::String& id)
{
    for (auto& fx : doc.fxChannels)
        if (fx.id == id)
            return &fx;
    return nullptr;
}

void ProjectState::addFXChannel()
{
    // One past the highest default-named channel, so a name freed by a removal
    // is not given out again next to a channel that kept it. Capped so a
    // renamed "FX 9223372036854775807" cannot overflow.
    juce::int64 highest = 0;
    bool any = false;
    for (const auto& fx : doc.fxChannels)
        if (fx.name.startsWith ("FX "))
            if (const auto n = parseInteger (fx.name.substring (3)))
            {
                highest = any ? std::max (highest, *n) : *n;
                any = true;
            }
    const auto number = std::min<juce::int64> (any ? highest : 0, 999999) + 1;

    FXChannelDocument channel;
    channel.id = newID();
    channel.name = "FX " + juce::String (number);
    // The FX channels share one colour, set from the line before them in the mixer.
    channel.color = doc.fxChannels.empty() ? defaultFXColor : doc.fxChannels.front().color;
    doc.fxChannels.push_back (channel);
    syncEngine();
    sendChangeMessage();
}

void ProjectState::renameFXChannel (const juce::String& id, const juce::String& name)
{
    const auto trimmed = name.trim();
    auto* fx = fxChannel (id);
    if (trimmed.isEmpty() || fx == nullptr)
        return;
    fx->name = trimmed;
    sendChangeMessage();
}

void ProjectState::confirmRemoveFXChannel (const juce::String& id)
{
    auto* fx = fxChannel (id);
    if (fx == nullptr)
        return;
    confirmDeletion (fx->name, tr ("The FX channel's plug-ins and every track's send to it will be removed. This cannot be undone."),
                     [weak = juce::WeakReference<ProjectState> (this), id]
                     {
                         if (auto* self = weak.get())
                             self->removeFXChannel (id);
                     });
}

void ProjectState::removeFXChannel (const juce::String& id)
{
    auto& list = doc.fxChannels;
    list.erase (std::remove_if (list.begin(), list.end(), [&] (const FXChannelDocument& f) { return f.id == id; }), list.end());
    for (auto& t : doc.tracks)
        t.fxSends.erase (std::remove_if (t.fxSends.begin(), t.fxSends.end(),
                                         [&] (const FXSend& s) { return s.fxChannelID == id; }),
                         t.fxSends.end());
    syncEngine();
    sendChangeMessage();
}

void ProjectState::toggleFXMute (const juce::String& id)
{
    if (auto* fx = fxChannel (id))
    {
        fx->isMuted = ! fx->isMuted;
        updateMixerAfterControlChange();
    }
}

void ProjectState::toggleFXSolo (const juce::String& id)
{
    if (auto* fx = fxChannel (id))
    {
        fx->isSoloed = ! fx->isSoloed;
        updateMixerAfterControlChange();
    }
}

void ProjectState::setFXVolume (const juce::String& id, float volume)
{
    if (auto* fx = fxChannel (id))
    {
        fx->volume = juce::jlimit (0.0f, MixerGain::maximum, volume);
        syncMixer();
        sendChangeMessage();
    }
}

void ProjectState::setFXPan (const juce::String& id, float pan)
{
    if (auto* fx = fxChannel (id))
    {
        fx->pan = juce::jlimit (-1.0f, 1.0f, pan);
        syncMixer();
        sendChangeMessage();
    }
}

void ProjectState::setFXColor (ColorDocument color)
{
    for (auto& fx : doc.fxChannels)
        fx.color = color;
    sendChangeMessage();
}

void ProjectState::setMasterVolume (float volume)
{
    doc.masterVolume = juce::jlimit (0.0f, MixerGain::maximum, volume);
    audioEngine->setMasterVolume (doc.masterVolume);
    sendChangeMessage();
}

float ProjectState::sendLevel (const TrackDocument& t, const juce::String& fxChannelID) const
{
    for (const auto& s : t.fxSends)
        if (s.fxChannelID == fxChannelID)
            return s.level;
    return 0.0f;
}

void ProjectState::setSend (const juce::String& trackID, const juce::String& fxChannelID, float level)
{
    auto* t = track (trackID);
    if (t == nullptr)
        return;
    level = juce::jlimit (0.0f, MixerGain::maximum, level);
    auto it = std::find_if (t->fxSends.begin(), t->fxSends.end(), [&] (const FXSend& s) { return s.fxChannelID == fxChannelID; });
    if (it != t->fxSends.end())
    {
        it->level = level;
        it->enabled = level > 0.0f;
        // Sends are always wired, so a level change is only a value (which
        // also decides which tracks an FX solo keeps).
        syncMixer();
    }
    else if (level > 0.0f)
    {
        FXSend send;
        send.id = newID();
        send.fxChannelID = fxChannelID;
        send.level = level;
        send.enabled = true;
        t->fxSends.push_back (send);
        syncEngine();
    }
    sendChangeMessage();
}

// Operating several channels together ------------------------------------------------

const std::set<juce::String>& ProjectState::mixerGroupTrackIDs() const
{
    // Selecting another track drops the group (TrackSelection in ProjectState.swift).
    if (mixerGroupSelection != doc.selectedTrackId)
    {
        mixerGroup.clear();
        mixerGroupSelection = doc.selectedTrackId;
    }
    return mixerGroup;
}

bool ProjectState::isMixerTarget (const juce::String& trackID) const
{
    return (doc.selectedTrackId.has_value() && *doc.selectedTrackId == trackID) || mixerGroupTrackIDs().count (trackID) != 0;
}

void ProjectState::clickMixerChannel (const juce::String& trackID, bool addToGroup)
{
    if (! addToGroup || ! doc.selectedTrackId.has_value())
    {
        doc.selectedTrackId = trackID;
        mixerGroupTrackIDs();   // follows the new selection: empty
        mixerGroup.clear();
        sendChangeMessage();
        return;
    }
    if (trackID == *doc.selectedTrackId)
        return;
    mixerGroupTrackIDs();
    if (mixerGroup.erase (trackID) == 0)
        mixerGroup.insert (trackID);
    sendChangeMessage();
}

std::vector<TrackDocument*> ProjectState::mixerFollowers (const TrackDocument& t)
{
    std::vector<TrackDocument*> result;
    if (! isMixerTarget (t.id))
        return result;
    for (auto& other : doc.tracks)
        if (other.id != t.id && ! Takes::isTake (other) && isMixerTarget (other.id))
            result.push_back (&other);
    return result;
}

void ProjectState::endMixerGroupEdit()
{
    mixerGroupEdit.reset();
}

const ProjectState::MixerGroupEdit& ProjectState::groupEdit (int control, const juce::String& fxChannelID, const TrackDocument& t,
                                                             const std::function<double (const TrackDocument&)>& value)
{
    if (mixerGroupEdit.has_value() && mixerGroupEdit->control == control && mixerGroupEdit->fxChannelID == fxChannelID
        && mixerGroupEdit->trackID == t.id)
        return *mixerGroupEdit;
    MixerGroupEdit edit;
    edit.control = control;
    edit.fxChannelID = fxChannelID;
    edit.trackID = t.id;
    edit.base = value (t);
    for (auto* other : mixerFollowers (t))
        edit.others.emplace (other->id, value (*other));
    mixerGroupEdit = std::move (edit);
    return *mixerGroupEdit;
}

void ProjectState::setMixerVolume (const juce::String& trackID, float volume)
{
    auto* t = track (trackID);
    if (t == nullptr)
        return;
    volume = juce::jlimit (0.0f, MixerGain::maximum, volume);
    const auto edit = groupEdit (0, {}, *t, [] (const TrackDocument& x) { return groupDecibels (x.volume); });
    t->volume = volume;
    const double delta = groupDecibels (volume) - edit.base;
    for (auto& other : doc.tracks)
    {
        auto base = edit.others.find (other.id);
        if (base == edit.others.end())
            continue;
        if (const auto gain = followerGain (base->second, delta, edit.base))
            other.volume = *gain;
    }
    syncMixer();
    sendChangeMessage();
}

void ProjectState::setMixerPan (const juce::String& trackID, float pan)
{
    auto* t = track (trackID);
    if (t == nullptr)
        return;
    pan = juce::jlimit (-1.0f, 1.0f, pan);
    const auto edit = groupEdit (1, {}, *t, [] (const TrackDocument& x) { return (double) x.pan; });
    t->pan = pan;
    const double delta = (double) pan - edit.base;
    for (auto& other : doc.tracks)
        if (auto base = edit.others.find (other.id); base != edit.others.end())
            other.pan = (float) juce::jlimit (-1.0, 1.0, base->second + delta);
    syncMixer();
    sendChangeMessage();
}

void ProjectState::setMixerSend (const juce::String& trackID, const juce::String& fxChannelID, float level)
{
    auto* t = track (trackID);
    if (t == nullptr)
        return;
    const auto edit = groupEdit (2, fxChannelID, *t, [this, fxChannelID] (const TrackDocument& x)
                                 { return groupDecibels (sendLevel (x, fxChannelID)); });
    setSend (trackID, fxChannelID, level);
    const double delta = groupDecibels (level) - edit.base;
    for (const auto& [otherID, base] : edit.others)
        if (const auto gain = followerGain (base, delta, edit.base))
            setSend (otherID, fxChannelID, *gain);
}

void ProjectState::toggleMixerMute (const juce::String& trackID)
{
    auto* t = track (trackID);
    if (t == nullptr || isMutedByFolder (*t))
        return;
    t->isMuted = ! t->isMuted;
    for (auto* other : mixerFollowers (*t))
        if (! isMutedByFolder (*other))
            other->isMuted = t->isMuted;
    updateMixerAfterControlChange();
}

void ProjectState::toggleMixerSolo (const juce::String& trackID)
{
    auto* t = track (trackID);
    if (t == nullptr || isSoloedByFolder (*t))
        return;
    t->isSoloed = ! t->isSoloed;
    for (auto* other : mixerFollowers (*t))
        if (! isSoloedByFolder (*other))
            other->isSoloed = t->isSoloed;
    updateMixerAfterControlChange();
}

void ProjectState::updateMixerAfterControlChange()
{
    syncMixer();
    sendChangeMessage();
}

// Volume automation --------------------------------------------------------------------

std::vector<VolumeAutomationPoint>* ProjectState::volumeAutomationPoints (const juce::String& ownerID)
{
    if (ownerID == masterAutomationID)
        return &doc.masterVolumeAutomation;
    if (auto* t = track (ownerID))
        return &t->volumeAutomation;
    return nullptr;
}

const std::vector<VolumeAutomationPoint>* ProjectState::volumeAutomation (const juce::String& ownerID) const
{
    return const_cast<ProjectState*> (this)->volumeAutomationPoints (ownerID);
}

bool ProjectState::isVolumeAutomationEnabled (const juce::String& ownerID) const
{
    if (ownerID == masterAutomationID)
        return doc.isMasterVolumeAutomationEnabled;
    for (const auto& t : doc.tracks)
        if (t.id == ownerID)
            return t.isVolumeAutomationEnabled;
    return false;
}

void ProjectState::automationChanged()
{
    audioEngine->updateVolumeAutomation (doc);
    sendChangeMessage();
}

void ProjectState::toggleVolumeAutomation (const juce::String& ownerID)
{
    if (ownerID == masterAutomationID)
    {
        doc.isMasterVolumeAutomationEnabled = ! doc.isMasterVolumeAutomationEnabled;
        if (! doc.isMasterVolumeAutomationEnabled)
            masterTarget = false;
    }
    else if (auto* t = track (ownerID))
        t->isVolumeAutomationEnabled = ! t->isVolumeAutomationEnabled;
    else
        return;
    if (! isVolumeAutomationEnabled (ownerID))
        for (const auto& p : *volumeAutomation (ownerID))
            automationSelection.erase (p.id);
    automationChanged();
}

// Selected dots ------------------------------------------------------------------------

namespace
{
bool anySelected (const std::vector<VolumeAutomationPoint>& points, const std::set<juce::String>& ids)
{
    return std::any_of (points.begin(), points.end(), [&] (const VolumeAutomationPoint& p) { return ids.count (p.id) > 0; });
}
} // namespace

std::vector<juce::String> ProjectState::shownAutomationOwners() const
{
    std::vector<juce::String> owners;
    for (const auto& id : visibleTrackIDs())
        if (isVolumeAutomationEnabled (id))
            owners.push_back (id);
    if (doc.isMasterVolumeAutomationEnabled)
        owners.push_back (masterAutomationID);
    return owners;
}

std::optional<juce::String> ProjectState::automationSelectionOwner() const
{
    for (const auto& id : shownAutomationOwners())
        if (anySelected (*volumeAutomation (id), automationSelection))
            return id;
    return std::nullopt;
}

void ProjectState::addToAutomationSelection (const juce::String& ownerID, const std::vector<juce::String>& pointIDs)
{
    if (pointIDs.empty())
        return;
    const auto owner = automationSelectionOwner();
    if (owner.has_value() && *owner != ownerID)
        return;
    if (! owner.has_value())
        automationSelection.clear();   // dots out of view
    automationSelection.insert (pointIDs.begin(), pointIDs.end());
}

void ProjectState::selectAutomationPoint (const juce::String& ownerID, const juce::String& pointID, bool toggle)
{
    if (toggle)
        if (const auto owner = automationSelectionOwner(); owner.has_value() && *owner != ownerID)
            return;
    clearClipSelection (toggle);
    if (ownerID == masterAutomationID)
        setMasterAutomationTarget (true);
    else
        selectTrack (ownerID);
    if (! toggle)
        automationSelection = { pointID };
    else if (automationSelection.erase (pointID) == 0)
        addToAutomationSelection (ownerID, { pointID });
    sendChangeMessage();
}

void ProjectState::setMasterAutomationTarget (bool isTarget)
{
    const bool before = isMasterAutomationTarget();
    masterTarget = isTarget;
    masterTargetCurrentTrack = doc.selectedTrackId;
    if (before != isTarget)
        sendChangeMessage();
}

std::vector<juce::String> ProjectState::automationPointsIn (const juce::String& ownerID, juce::Rectangle<double> rect, double laneHeight) const
{
    std::vector<juce::String> ids;
    if (! isVolumeAutomationEnabled (ownerID))
        return ids;
    for (const auto& p : *volumeAutomation (ownerID))
    {
        const double x = p.time * doc.pixelsPerSecond, y = VolumeAutomationScale::laneY (p.level, laneHeight);
        if (x >= rect.getX() && x <= rect.getRight() && y >= rect.getY() && y <= rect.getBottom())
            ids.push_back (p.id);
    }
    return ids;
}

void ProjectState::beginMasterAutomationMarquee (bool additive)
{
    if (! additive)
        clearSelection();
    automationMarqueeBase = automationSelection;
    setMasterAutomationTarget (true);
}

void ProjectState::updateMasterAutomationMarquee (juce::Rectangle<double> rect, double laneHeight)
{
    automationSelection = automationMarqueeBase;
    addToAutomationSelection (masterAutomationID, automationPointsIn (masterAutomationID, rect, laneHeight));
    sendChangeMessage();
}

void ProjectState::beginAutomationDrag (bool keepsTimeRange)
{
    clearClipSelection (keepsTimeRange);
    automationDragStarts.clear();
    for (const auto& id : shownAutomationOwners())
        if (const auto& points = *volumeAutomation (id); anySelected (points, automationSelection))
            automationDragStarts.push_back ({ id, points });
}

void ProjectState::dragAutomationSelection (const juce::String& draggedID, double timeOffset, double levelOffset)
{
    std::vector<const std::vector<VolumeAutomationPoint>*> lines;
    for (const auto& start : automationDragStarts)
        lines.push_back (&start.second);
    const double offset = VolumeAutomationScale::groupTimeOffset (timeOffset, automationSelection, lines, minimumPointSpacing);
    for (const auto& [ownerID, start] : automationDragStarts)
    {
        auto* points = volumeAutomationPoints (ownerID);
        if (points == nullptr)
            continue;
        *points = start;
        for (auto& p : *points)
        {
            if (automationSelection.count (p.id) == 0)
                continue;
            p.time = std::max (0.0, p.time + offset);
            if (p.level > 0.0 || p.id == draggedID)
                p.level = VolumeAutomationScale::clamped (p.level + levelOffset);
        }
    }
    automationChanged();
}

void ProjectState::endAutomationDrag()
{
    automationDragStarts.clear();
}

bool ProjectState::deleteSelectedAutomationPoints()
{
    std::vector<juce::String> owners;
    for (const auto& id : shownAutomationOwners())
        if (anySelected (*volumeAutomation (id), automationSelection))
            owners.push_back (id);
    if (owners.empty() || isEditLocked())
        return false;
    beginClipEdit();
    removeSelectedAutomationPoints();
    endClipEdit();
    automationChanged();
    return true;
}

void ProjectState::removeSelectedAutomationPoints()
{
    for (const auto& id : shownAutomationOwners())
    {
        auto& points = *volumeAutomationPoints (id);
        points.erase (std::remove_if (points.begin(), points.end(),
                                      [&] (const VolumeAutomationPoint& p) { return automationSelection.count (p.id) > 0; }),
                      points.end());
    }
    automationSelection.clear();
}

// Copying dots (Ctrl+C / Ctrl+X / Ctrl+V) ------------------------------------------------

bool ProjectState::copiesAutomationPoints() const
{
    // With clips, or audio in the time range, the dots are copied along with them.
    if (automationSelection.empty())
        return false;
    for (const auto& [id, clips] : clipSelection)
        if (! clips.empty())
            return false;
    if (! timeRange.has_value())
        return true;
    for (const auto& t : doc.tracks)
        if (std::find (timeRange->trackIDs.begin(), timeRange->trackIDs.end(), t.id) != timeRange->trackIDs.end())
            for (const auto& c : t.clips)
                if (c.startTime < timeRange->end && c.startTime + c.duration > timeRange->start)
                    return false;
    return true;
}

std::vector<juce::String> ProjectState::automationPasteLanes() const
{
    std::vector<juce::String> lanes;
    for (const auto& id : visibleTrackIDs())
        for (const auto& t : doc.tracks)
            if (t.id == id && ! Takes::isTake (t))
                lanes.push_back (id);
    return lanes;
}

void ProjectState::copySelectedAutomationPoints()
{
    const auto lanes = automationPasteLanes();
    AutomationClipboard copied;
    std::optional<int> top;
    for (int i = 0; i < (int) lanes.size(); ++i)
    {
        if (! isVolumeAutomationEnabled (lanes[(size_t) i]))
            continue;
        auto points = VolumeAutomationScale::copies (automationSelection, *volumeAutomation (lanes[(size_t) i]));
        if (points.empty())
            continue;
        if (! top.has_value())
            top = i;
        copied.lines.push_back ({ i - *top, std::move (points) });
    }
    if (doc.isMasterVolumeAutomationEnabled)
        if (auto points = VolumeAutomationScale::copies (automationSelection, doc.masterVolumeAutomation); ! points.empty())
            copied.lines.push_back ({ std::nullopt, std::move (points) });
    if (copied.lines.empty())
        return;
    copied.origin = std::numeric_limits<double>::max();
    for (const auto& line : copied.lines)
        copied.origin = std::min (copied.origin, line.points.front().time);
    // The top line copied becomes the one a paste starts on, so that pasting at once puts the dots back on their own lines.
    if (top.has_value())
        selectTrack (lanes[(size_t) *top]);
    else
        setMasterAutomationTarget (true);
    clipboard.clear();
    midiClipboard.clear();
    automationClipboard = std::move (copied);
    sendChangeMessage();
}

void ProjectState::copyAutomationPointsWithClips (double origin, int topIndex)
{
    automationClipboard.reset();
    const auto owner = automationSelectionOwner();
    if (! owner.has_value())
        return;
    AutomationLine line;
    line.points = VolumeAutomationScale::copies (automationSelection, *volumeAutomation (*owner));
    // A dot before the first clip, or on a track above it, begins the block.
    const double timeShift = std::max (0.0, origin - line.points.front().time);
    int trackShift = 0;
    if (*owner != masterAutomationID)
    {
        const auto lanes = visibleTrackIDs();
        const int index = (int) (std::find (lanes.begin(), lanes.end(), *owner) - lanes.begin());
        trackShift = std::max (0, topIndex - index);
        line.trackOffset = index - (topIndex - trackShift);
    }
    for (auto& item : clipboard)
    {
        item.timeOffset += timeShift;
        item.trackOffset += trackShift;
    }
    const auto tickShift = doc.tempoMap.tick (origin) - doc.tempoMap.tick (origin - timeShift);
    for (auto& item : midiClipboard)
    {
        item.tickOffset += tickShift;
        item.trackOffset += trackShift;
    }
    automationClipboard = AutomationClipboard { origin - timeShift, { std::move (line) } };
}

std::vector<std::pair<juce::String, const ProjectState::AutomationLine*>> ProjectState::automationPasteTargets() const
{
    std::vector<std::pair<juce::String, const AutomationLine*>> targets;
    if (! automationClipboard.has_value())
        return targets;
    if (! clipboard.empty() || ! midiClipboard.empty())
    {
        // Along with clips: on the track their part of the block lands on (a take's line is its track's).
        const auto rowsShown = visibleTrackIDs();
        for (const auto& line : automationClipboard->lines)
        {
            juce::String ownerID = masterAutomationID;
            if (line.trackOffset.has_value())
            {
                if (rowsShown.empty())
                    continue;
                ownerID = rowsShown[(size_t) std::min ((int) rowsShown.size() - 1, pasteBaseIndex (rowsShown) + *line.trackOffset)];
                for (const auto& t : doc.tracks)
                    if (t.id == ownerID && Takes::isTake (t))
                        if (const auto* parent = Takes::parentOf (doc, t))
                        {
                            ownerID = parent->id;
                            break;
                        }
            }
            if (isVolumeAutomationEnabled (ownerID))
                targets.push_back ({ ownerID, &line });
        }
        return targets;
    }
    const auto lanes = automationPasteLanes();
    auto currentID = doc.selectedTrackId.value_or (juce::String());
    for (const auto& t : doc.tracks)
        if (t.id == currentID && Takes::isTake (t))
            if (const auto* parent = Takes::parentOf (doc, t))
            {
                currentID = parent->id;
                break;
            }
    const auto current = std::find (lanes.begin(), lanes.end(), currentID);
    const bool toMaster = isMasterAutomationTarget();
    const auto& lines = automationClipboard->lines;
    for (const auto& line : lines)
    {
        juce::String ownerID;
        if (lines.size() == 1 ? toMaster : ! line.trackOffset.has_value())
            ownerID = masterAutomationID;
        else
        {
            const int index = (int) (current - lanes.begin()) + line.trackOffset.value_or (0);
            if (current == lanes.end() || toMaster || index >= (int) lanes.size())
                continue;
            ownerID = lanes[(size_t) index];
        }
        if (isVolumeAutomationEnabled (ownerID))
            targets.push_back ({ ownerID, &line });
    }
    return targets;
}

void ProjectState::pasteAutomationPoints()
{
    if (isEditLocked() || automationPasteTargets().empty())
        return;
    beginClipEdit();
    auto pasted = insertCopiedAutomationPoints();
    endClipEdit();
    clearClipSelection();
    automationSelection = std::move (pasted);
    automationChanged();
}

std::set<juce::String> ProjectState::insertCopiedAutomationPoints()
{
    std::set<juce::String> pasted;
    if (! automationClipboard.has_value())
        return pasted;
    const double offset = currentTime() - automationClipboard->origin;
    for (const auto& [ownerID, line] : automationPasteTargets())
    {
        std::vector<VolumeAutomationPoint> points;
        for (const auto& p : line->points)
        {
            points.push_back ({ ClipEdit::newID(), p.time + offset, p.level, p.curve });
            pasted.insert (points.back().id);
        }
        auto& target = *volumeAutomationPoints (ownerID);
        target = VolumeAutomationScale::lineReplacedBy (target, points, minimumPointSpacing);
    }
    return pasted;
}

std::optional<juce::String> ProjectState::addVolumeAutomationPoint (const juce::String& ownerID, double time)
{
    auto* points = volumeAutomationPoints (ownerID);
    if (points == nullptr)
        return std::nullopt;
    for (const auto& p : *points)
        if (std::abs (p.time - time) < minimumPointSpacing)
            return std::nullopt;
    VolumeAutomationPoint point;
    point.id = newID();
    point.time = time;
    point.level = VolumeAutomationScale::levelAt (time, *points);
    auto at = std::find_if (points->begin(), points->end(), [&] (const VolumeAutomationPoint& p) { return p.time > time; });
    const auto index = (size_t) (at - points->begin());
    // Inside a curved segment: both halves keep the curve's shape.
    if (index > 0 && index < points->size() && (*points)[index - 1].curve != 0.0)
    {
        auto& before = (*points)[index - 1];
        const double span = (*points)[index].time - before.time;
        if (span > 0.0)
        {
            const auto [first, second] = VolumeAutomationScale::splitCurve (before.curve, (time - before.time) / span);
            before.curve = first;
            point.curve = second;
        }
    }
    points->insert (points->begin() + (std::ptrdiff_t) index, point);
    automationChanged();
    return point.id;
}

void ProjectState::setVolumeAutomationCurve (const juce::String& ownerID, const juce::String& pointID, double curve)
{
    auto* points = volumeAutomationPoints (ownerID);
    if (points == nullptr)
        return;
    auto it = std::find_if (points->begin(), points->end(), [&] (const VolumeAutomationPoint& p) { return p.id == pointID; });
    if (it == points->end())
        return;
    curve = VolumeAutomationScale::clampedCurve (curve);
    if (it->curve == curve)
        return;
    it->curve = curve;
    automationChanged();
}

void ProjectState::straightenVolumeAutomationCurve (const juce::String& ownerID, const juce::String& pointID)
{
    beginClipEdit();
    setVolumeAutomationCurve (ownerID, pointID, 0.0);
    endClipEdit();
}

void ProjectState::moveVolumeAutomationPoint (const juce::String& ownerID, const juce::String& pointID, double time, double level)
{
    auto* points = volumeAutomationPoints (ownerID);
    if (points == nullptr)
        return;
    auto it = std::find_if (points->begin(), points->end(), [&] (const VolumeAutomationPoint& p) { return p.id == pointID; });
    if (it == points->end())
        return;
    const auto index = (size_t) (it - points->begin());
    double earliest = 0.0, latest = std::numeric_limits<double>::infinity();
    if (index > 0)
        earliest = (*points)[index - 1].time + minimumPointSpacing;
    if (index + 1 < points->size())
        latest = (*points)[index + 1].time - minimumPointSpacing;
    auto point = *it;
    point.time = std::min (latest, std::max (earliest, time));
    point.level = VolumeAutomationScale::clamped (level);
    if (point.time == it->time && point.level == it->level)
        return;
    *it = point;
    automationChanged();
}

void ProjectState::deleteVolumeAutomationPoint (const juce::String& ownerID, const juce::String& pointID)
{
    auto* points = volumeAutomationPoints (ownerID);
    if (points == nullptr)
        return;
    beginClipEdit();
    points->erase (std::remove_if (points->begin(), points->end(), [&] (const VolumeAutomationPoint& p) { return p.id == pointID; }),
                   points->end());
    endClipEdit();
    automationChanged();
}

namespace
{
void askAutomationLevel (const juce::String& text, std::function<void (double level)> done)
{
    auto* window = new juce::AlertWindow (tr ("Automation Gain"), tr ("Enter a level in dB, from +12 down to -inf."),
                                          juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("level", text);
    window->addButton (tr ("OK"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create ([window, done] (int result)
    {
        if (result != 1)
            return;
        const auto entered = window->getTextEditorContents ("level");
        const auto level = VolumeAutomationScale::parse (entered);
        if (! level.has_value())
        {
            // As the NSAlert loop: a beep, and the question again.
            juce::LookAndFeel::getDefaultLookAndFeel().playAlertSound();
            juce::MessageManager::callAsync ([entered, done] { askAutomationLevel (entered, done); });
            return;
        }
        done (*level);
    }), true);
    if (auto* field = window->getTextEditor ("level"))
    {
        field->grabKeyboardFocus();
        field->selectAll();
    }
}
} // namespace

void ProjectState::enterVolumeAutomationLevel (const juce::String& ownerID, const juce::String& pointID)
{
    auto* points = volumeAutomationPoints (ownerID);
    if (points == nullptr)
        return;
    auto it = std::find_if (points->begin(), points->end(), [&] (const VolumeAutomationPoint& p) { return p.id == pointID; });
    if (it == points->end())
        return;
    const double time = it->time;
    // The number alone, ready to overtype.
    const auto text = VolumeAutomationScale::text (it->level).replace (" dB", "");
    askAutomationLevel (text, [weak = juce::WeakReference<ProjectState> (this), ownerID, pointID, time] (double level)
    {
        if (auto* self = weak.get())
        {
            self->beginClipEdit();
            self->moveVolumeAutomationPoint (ownerID, pointID, time, level);
            self->endClipEdit();
        }
    });
}
} // namespace mydaw
