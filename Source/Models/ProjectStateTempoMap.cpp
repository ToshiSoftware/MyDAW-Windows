// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Tempo and time signature changes within the song (ProjectState+TempoMap.swift;
// the tempo track under the ruler). Every change is one Undo step. What sits on
// the beats moves with them: MIDI, chords, the punch and song range do so by
// themselves, as they are kept in beats; what is kept in seconds is moved here.

#include "ProjectState.h"
#include "../Audio/AudioEngine.h"
#include "../Control/ControlReferences.h"
#include "Localization.h"

#include <algorithm>
#include <cmath>

namespace mydaw
{
namespace
{
void beep()
{
    juce::LookAndFeel::getDefaultLookAndFeel().playAlertSound();
}

std::vector<MeterChange> withoutBar (const std::vector<MeterChange>& meters, juce::int64 bar)
{
    std::vector<MeterChange> result;
    std::copy_if (meters.begin(), meters.end(), std::back_inserter (result), [bar] (const MeterChange& m) { return m.bar != bar; });
    return result;
}
} // namespace

bool ProjectState::canEditTempoMap() const
{
    return ! audioEngine->isPlaying() && ! isRecordingLocked() && ! isEditLocked();
}

juce::int64 ProjectState::playheadTick() const
{
    return doc.tempoMap.tick (currentTime());
}

bool ProjectState::hasTimedContent() const
{
    return ! doc.masterVolumeAutomation.empty()
        || std::any_of (doc.tracks.begin(), doc.tracks.end(), [] (const TrackDocument& t)
                        { return ! t.clips.empty() || ! t.volumeAutomation.empty(); });
}

bool ProjectState::changeTempoMap (const TempoMap& newMap)
{
    const auto old = doc.tempoMap;
    if (! canEditTempoMap() || newMap == old)
        return false;
    beginClipEdit();
    doc.tempoMap = newMap;
    if (newMap.tempos() != old.tempos())
        keepOnBeats (old, newMap);
    endClipEdit();
    return true;
}

void ProjectState::keepOnBeats (const TempoMap& old, const TempoMap& newMap)
{
    auto moved = [&] (double time) { return newMap.seconds (old.ticks (time)); };
    auto movePoints = [&] (std::vector<VolumeAutomationPoint>& points)
    {
        for (auto& point : points)
            point.time = moved (point.time);
    };
    for (auto& t : doc.tracks)
    {
        for (auto& c : t.clips)
        {
            // From here on it is known what it was recorded at.
            if (! c.tempo)
                c.tempo = recordedTempo (c, old);
            c.startTime = std::max (0.0, moved (c.startTime));
        }
        movePoints (t.volumeAutomation);
    }
    movePoints (doc.masterVolumeAutomation);
    keepView (old, newMap);
}

void ProjectState::keepView (const TempoMap& old, const TempoMap& newMap)
{
    audioEngine->setCurrentTime (std::max (0.0, newMap.seconds (old.ticks (audioEngine->currentTime()))));
    setTimelineScrollTime (std::max (0.0, newMap.seconds (old.ticks (doc.timelineScrollTime))));
}

// From a MIDI file ----------------------------------------------------------------

bool ProjectState::areSameTempos (const std::vector<TempoPoint>& a, const std::vector<TempoPoint>& b)
{
    return a.size() == b.size()
        && std::equal (a.begin(), a.end(), b.begin(), [] (const TempoPoint& x, const TempoPoint& y)
                       { return x.tick == y.tick && ! y.isGradual && std::abs (x.bpm - y.bpm) <= 0.005; });
}

void ProjectState::adoptTempoMap (const std::vector<TempoPoint>* tempos, const std::vector<MeterChange>& meters)
{
    const auto map = doc.tempoMap;
    const TempoMap newMap (tempos != nullptr ? *tempos : map.tempos(), ! meters.empty() ? meters : map.meters());
    if (newMap.isConstant() && map.isConstant() && ! hasTimedContent())
    {
        setBPM (newMap.startBPM());
        setMeter (newMap.startMeter());
    }
    else
        changeTempoMap (newMap);
}

// Tempos ----------------------------------------------------------------------------

bool ProjectState::setTempo (double bpm, juce::int64 tick, std::optional<bool> isGradual)
{
    auto tempos = doc.tempoMap.tempos();
    auto it = std::find_if (tempos.begin(), tempos.end(), [tick] (const TempoPoint& p) { return p.tick == tick; });
    if (it != tempos.end())
    {
        it->bpm = TempoMap::clampedBPM (bpm);
        it->isGradual = isGradual.value_or (it->isGradual);
    }
    else
        tempos.push_back ({ tick, bpm, isGradual.value_or (false) });
    return changeTempoMap (TempoMap (std::move (tempos), doc.tempoMap.meters()));
}

TempoMap ProjectState::movedTempo (size_t index, juce::int64 toTick, double bpm, const TempoMap& map)
{
    auto tempos = map.tempos();
    if (index >= tempos.size())
        return map;
    constexpr auto gap = MIDITiming::ticksPerBeat / 4;
    if (index > 0)
    {
        auto tick = std::max (toTick, tempos[index - 1].tick + gap);
        if (index + 1 < tempos.size())
            tick = std::min (tick, tempos[index + 1].tick - gap);
        tempos[index].tick = std::max (tempos[index - 1].tick + 1, tick);
    }
    tempos[index].bpm = TempoMap::clampedBPM (bpm);
    return TempoMap (std::move (tempos), map.meters());
}

void ProjectState::deleteTempo (juce::int64 tick)
{
    if (tick <= 0)
        return;
    auto tempos = doc.tempoMap.tempos();
    std::erase_if (tempos, [tick] (const TempoPoint& p) { return p.tick == tick; });
    changeTempoMap (TempoMap (std::move (tempos), doc.tempoMap.meters()));
}

void ProjectState::setTempoAtPlayhead (double bpm)
{
    if (doc.tempoMap.hasOneTempo() && ! hasTimedContent())
        setBPM (bpm);
    else if (! canEditTempoMap())
        beep();
    else
        setTempo (bpm, doc.tempoMap.tempoPoint (playheadTick()).tick);
}

// Time signatures ---------------------------------------------------------------------

bool ProjectState::setMeterAtBar (MusicalMeter meter, juce::int64 bar)
{
    auto meters = withoutBar (doc.tempoMap.meters(), bar);
    meters.push_back ({ bar, meter });
    return changeTempoMap (TempoMap (doc.tempoMap.tempos(), std::move (meters)));
}

void ProjectState::deleteMeter (juce::int64 bar)
{
    if (bar <= 0)
        return;
    auto meters = doc.tempoMap.meters();
    auto it = std::find_if (meters.begin(), meters.end(), [bar] (const MeterChange& m) { return m.bar == bar; });
    if (it == meters.end())
        return;
    it = meters.erase (it);
    // The way back from it (4/4 after one bar of 7/8) is no change now.
    if (it != meters.end() && it != meters.begin() && it->meter == std::prev (it)->meter)
        meters.erase (it);
    changeTempoMap (TempoMap (doc.tempoMap.tempos(), std::move (meters)));
}

void ProjectState::setMeterAtPlayhead (MusicalMeter meter)
{
    if (doc.tempoMap.meters().size() == 1)
        setMeter (meter);
    else if (! canEditTempoMap())
        beep();
    else
        setMeterAtBar (meter, doc.tempoMap.meterChange (playheadTick()).bar);
}

void ProjectState::setShowsTempoTrack (bool shown)
{
    if (shown == doc.showsTempoTrack)
        return;
    doc.showsTempoTrack = shown;
    sendChangeMessage();
}

// Asking ------------------------------------------------------------------------------

juce::String ProjectState::tempoText (double bpm)
{
    // Up to two decimals, without trailing zeros.
    auto text = juce::String (std::round (bpm * 100.0) / 100.0, 2);
    return text.trimCharactersAtEnd ("0").trimCharactersAtEnd (".");
}

void ProjectState::askTempo (juce::int64 tick, bool isNew)
{
    if (! canEditTempoMap())
        return;
    auto* window = new juce::AlertWindow (isNew ? tr ("Add a Tempo Change") : tr ("Tempo"),
                                          trFormat ("Tempo from %@ on, in BPM (20–400)", { control::Units::bbtText ((double) tick, *this) }),
                                          juce::MessageBoxIconType::NoIcon);
    window->addTextEditor ("bpm", tempoText (doc.tempoMap.bpmAtTick ((double) tick)));
    window->addButton (tr ("OK"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create (
        [weak = juce::WeakReference<ProjectState> (this), window, tick, isNew] (int result)
        {
            auto* self = weak.get();
            if (self == nullptr || result != 1)
                return;
            const auto text = window->getTextEditorContents ("bpm").trim().replaceCharacter (',', '.');
            const double bpm = text.getDoubleValue();
            if (text.isEmpty() || ! text.containsOnly ("0123456789.") || bpm < TempoMap::minimumBPM || bpm > TempoMap::maximumBPM)
            {
                beep();
                return;
            }
            // Within a gradual change the new point carries it on.
            self->setTempo (bpm, tick, isNew ? std::optional<bool> (self->doc.tempoMap.tempoPoint (tick).isGradual) : std::nullopt);
        }), true);
    if (auto* field = window->getTextEditor ("bpm"))
    {
        field->grabKeyboardFocus();
        field->selectAll();
    }
}

void ProjectState::askMeter (juce::int64 bar, bool isNew)
{
    if (! canEditTempoMap())
        return;
    const auto here = doc.tempoMap.bar (bar).meter;
    auto* window = new juce::AlertWindow (isNew ? tr ("Add a Time Signature Change") : tr ("Time Signature"),
                                          trFormat ("Time signature from bar %lld on", { juce::String (bar + 1) }),
                                          juce::MessageBoxIconType::NoIcon);
    juce::StringArray beats;
    for (int i = 1; i <= 16; ++i)
        beats.add (juce::String (i));
    window->addComboBox ("beats", beats, tr ("Beats per bar"));
    window->addComboBox ("unit", { "4", "8" }, tr ("Beat unit"));
    window->getComboBoxComponent ("beats")->setSelectedItemIndex (juce::jlimit (1, 16, here.beatsPerBar) - 1, juce::dontSendNotification);
    window->getComboBoxComponent ("unit")->setSelectedItemIndex (here.beatUnit == 8 ? 1 : 0, juce::dontSendNotification);
    window->addButton (tr ("OK"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    window->addButton (tr ("Cancel"), 0, juce::KeyPress (juce::KeyPress::escapeKey));
    window->enterModalState (true, juce::ModalCallbackFunction::create (
        [weak = juce::WeakReference<ProjectState> (this), window, bar] (int result)
        {
            if (auto* self = weak.get(); self != nullptr && result == 1)
                self->setMeterAtBar ({ window->getComboBoxComponent ("beats")->getText().getIntValue(),
                                       window->getComboBoxComponent ("unit")->getText().getIntValue() }, bar);
        }), true);
}
} // namespace mydaw
