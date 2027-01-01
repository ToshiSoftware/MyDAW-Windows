// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Hosts VST3 plug-ins that support ARA (ARAHost.h / .mm on the Mac, which
// hosts Audio Units): a document with recordings (sources), one set of edits
// per clip (modifications), rendering them, and the plug-in's window.
// Everything on the message thread, except render, renderEditor and the
// plug-in's own reading of recordings.
//
// JUCE creates the VST3; it is bound to the ARA document through the
// component's IPlugInEntryPoint2 before anything else is set. (JUCE's own ARA
// hosting, JUCE_PLUGINHOST_ARA, is not used: it needs the whole ARA library.)
//
// What can go wrong: a plug-in that threw an exception is not called any more
// (isBroken). Calls then do nothing and return null or false.

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <functional>
#include <memory>

namespace mydaw::ara
{
struct Document;
struct Source;
struct Modification;
struct Renderer;
struct Track;
struct Region;
struct Editor;

/** Makes one more instance of the plug-in; nullptr when it cannot be had. */
using MakeInstance = std::function<std::unique_ptr<juce::AudioPluginInstance>()>;

/** nullptr when the plug-in is not there, does not support ARA 2 or failed. */
Document* openDocument (MakeInstance makeInstance);
/** Removes what is still in it, renderers included. False when the plug-in has
    failed: the document is then still there and may still read recordings. */
bool closeDocument (Document*);
/** A document for a plug-in that only hands the song on to an instrument
    (ARATempoBridge): with one second of silence and an instance bound to it,
    which is never rendered. */
Document* openBridge (MakeInstance makeInstance);
/** The format the plug-in saves edits in, and whether it reads another one. */
juce::String archiveID (const Document*);
bool canRead (const Document*, const juce::String& archiveID);
/** Whether its license allows editing now. Without one Melodyne reports no
    error anywhere and renders edits wrongly. */
bool isLicensed (Document*);
/** For a plug-in that hangs in render: not called any more either. */
void abandon (Document*);
bool isBroken (const Document*);
/** Delivers what the plug-in has to report (the end of an analysis). */
void poll (Document*);

/** Without a file (juce::File()) it is silent. */
Source* addSource (Document*, const juce::File& recording, const juce::String& objectID, juce::int64 frames, double sampleRate, int channels);
void startAnalysis (Source*);
/** 0…1 while it runs, 1 when there is nothing (more) to analyse. */
double analysisProgress (Source*);

Modification* addModification (Source*, const juce::String& name, const juce::String& objectID);
/** The name its edits are stored under. */
juce::String objectID (const Modification*);
void removeModification (Modification*);

/** The state of a source's analysis or of one clip's edits. savedID: the
    object ID it was stored under. Edits can only be restored once their source
    is analysed. */
bool storeSource (Source*, juce::MemoryBlock& stored);
bool restoreSource (Source*, const juce::MemoryBlock& stored, const juce::String& archiveID, const juce::String& savedID);
bool storeModification (Modification*, juce::MemoryBlock& stored);
bool restoreModification (Modification*, const juce::MemoryBlock& stored, const juce::String& archiveID, const juce::String& savedID);

/** Renders a part of a recording (in seconds) with its edits, at the
    recording's own rate and channels. It goes with its modification. */
Renderer* makeRenderer (Modification*, double start, double duration);
/** Any thread. False when the plug-in failed or write returned false. */
bool render (Renderer*, juce::int64 frames, const std::function<bool (const float* const* channels, int frames)>& write);

// The plug-in's window ------------------------------------------------------------

/** What its own transport buttons ask for; called from any thread. */
struct Transport
{
    void (*play)() = nullptr;
    void (*stop)() = nullptr;
    void (*locate) (double seconds) = nullptr;
};
void setTransport (Transport);
/** Whether the message thread is in a call to a plug-in; any thread. */
bool isInCall();

/** Whether the sound of the edits has changed since the last time. */
bool takeChange (Modification*);
/** Whether they leave the recording as it is. */
bool isUnedited (Modification*);

/** Tempos as points the time runs straight between (two or more), and the
    bars, in quarter notes. */
struct Song
{
    struct TempoPoint { double seconds, quarters; };
    struct Bar { double quarters; int numerator, denominator; };
    std::vector<TempoPoint> tempos;
    std::vector<Bar> bars;
};
void setSong (Document*, const Song&);

Track* addTrack (Document*, const juce::String& name);
/** Once its regions are gone. */
void removeTrack (Track*);

/** Start and length in the recording, then in the song, in seconds. */
struct Place
{
    double recordedStart = 0.0, recordedDuration = 0.0, start = 0.0, duration = 0.0;
    bool operator== (const Place&) const = default;
};
/** Puts a clip on the track, or changes its place when region is not null. It
    goes with its modification. */
Region* placeRegion (Region*, Modification*, Track*, const Place&, const juce::String& name);

/** nullptr when the plug-in has no window. */
Editor* openEditor (Document*, double sampleRate);
juce::AudioProcessorEditor* view (Editor*);
/** Shows a clip of the track, whose held notes are heard from then on.
    nullptr: before the track is removed. */
void show (Editor*, Track*, Region*);
/** Before its document. renderEditor may still be called with it: the small
    structure stays for good. */
void closeEditor (Editor*);
/** Audio thread. Adds the sound of a held note while the transport stands;
    position: of the transport, in frames. */
void renderEditor (Editor*, int frames, bool isPlaying, juce::int64 position, float* left, float* right) noexcept;
} // namespace mydaw::ara
