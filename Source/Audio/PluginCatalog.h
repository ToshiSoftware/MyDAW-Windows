// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The VST3 effects that can be inserted (the discovery part of
// PluginManager.swift).
//
// Loading a plug-in runs its code, and a broken one can crash or hang the
// process that loads it. As on the Mac, every bundle is therefore read in a
// short-lived child process (MyDAW.exe --scan-vst3 <bundle> <output file>),
// and what it found is cached per bundle in %APPDATA%\MyDAW\vst3-scan-cache.json
// until the bundle changes. A child that crashes, or takes more than 60 s
// (often a licence window waiting for an answer), is stopped and counts as
// "no plug-ins", cached as well, so it is not tried again at every start.
// The scan runs in the background from the start of MyDAW.
//
// Searched: %CommonProgramFiles%\VST3 and %LOCALAPPDATA%\Programs\Common\VST3,
// with their sub-folders. The classes of category "Audio Module Class" are
// listed: effects in available(), instruments (sub-category "Instrument") in
// instruments(). The built-in effects (BuiltIn/BuiltInCatalog.h) are listed
// with the effects from the start.

#pragma once

#include "../Models/ProjectDocument.h"

#include <juce_events/juce_events.h>

#include <optional>

namespace mydaw
{
class PluginCatalog : public juce::ChangeBroadcaster,
                      private juce::Thread,
                      private juce::AsyncUpdater
{
public:
    /** Starts the scan. */
    PluginCatalog();
    ~PluginCatalog() override;

    /** The effects, sorted by name (message thread; only the built-in ones until the scan ends). */
    const std::vector<TrackPluginDescriptor>& available() const { return plugins; }
    /** The VST3 instruments, sorted by name (empty until the scan ends). */
    const std::vector<TrackPluginDescriptor>& instruments() const { return instrumentList; }
    /** A descriptor of an instrument (componentType 'aumu', as an AU instrument on the Mac). */
    static bool isInstrument (const TrackPluginDescriptor& descriptor);
    /** For an AU instrument of MyDAW's own manufacturer code (a Mac project),
        the class ID of the VST3 built from the same codes; nullopt otherwise. */
    static std::optional<juce::String> ownInstrumentUID (const TrackPluginDescriptor& descriptor);
    /** The reverse: for the class ID of a VST3 built from MyDAW's own
        manufacturer code, the AU subtype it stands for; nullopt otherwise.
        Such an instrument is listed (and saved) as that AU, the way the Mac
        version saves it, so a project made here opens on the Mac too. */
    static std::optional<juce::int64> ownInstrumentSubType (const juce::String& pluginUID);
    bool isScanning() const { return scanning; }
    /** Goes up each time the list changes (to retry plug-ins that could not be loaded). */
    int generation() const { return listGeneration; }
    /** Called (message thread) when the list has changed. */
    std::function<void()> onListChanged;

    /** The module a descriptor's plug-in is in: its bundleURL when that
        exists, else the bundle where a plug-in with its pluginUID was found
        (a project from the Mac or another PC). Empty when not installed. */
    juce::File locate (const TrackPluginDescriptor& descriptor) const;

    /** "VST: name" ("AU: name" for Audio Units), as in the insert menu. */
    static juce::String menuDisplayName (const TrackPluginDescriptor& descriptor);
    /** Whether the plug-in is on this PC: for a VST3, its bundle exists; built-in effects always are. */
    static bool isInstalled (const TrackPluginDescriptor& descriptor);
    /** A new insert of the same plug-in (a new ID, the rest kept; for an AU
        the PC-specific bundle and class ID are left out, as the Mac writes it). */
    static TrackPluginDescriptor newInstance (const TrackPluginDescriptor& descriptor);

    /** The child process's work: when the command line holds --scan-vst3,
        starts reading that bundle and returns true; finished is called on
        the message thread once what it holds is written. */
    static bool runScanChildIfRequested (const juce::StringArray& arguments, std::function<void()> finished);
    static bool isScanChild (const juce::StringArray& arguments);

    /** The file inside a bundle that holds the code (the bundle itself for a single-file plug-in). */
    static juce::File moduleFile (const juce::File& bundle);

private:
    struct Scanned
    {
        juce::String uid, name, vendor, version;
        bool instrument = false;
    };

    std::vector<TrackPluginDescriptor> plugins, instrumentList;   // message thread
    bool scanning = true;
    int listGeneration = 0;

    juce::CriticalSection lock;
    std::vector<TrackPluginDescriptor> found, foundInstruments;   // from the scan thread

    static void sortByName (std::vector<TrackPluginDescriptor>& list);
    static Scanned scanned (const juce::var& item);

    void run() override;
    void handleAsyncUpdate() override;

    /** list plus the built-in effects, sorted by name. */
    static std::vector<TrackPluginDescriptor> withBuiltIns (std::vector<TrackPluginDescriptor> list);
    static std::vector<juce::File> findBundles();
    /** Runs the child for one bundle; nullopt when MyDAW is quitting. */
    std::optional<std::vector<Scanned>> scanInChild (const juce::File& bundle);
    static std::vector<Scanned> scanModule (const juce::File& bundle);
    static juce::File cacheFile();
};
} // namespace mydaw
