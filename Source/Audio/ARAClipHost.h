// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Writes recordings with the edits made to them in ARA plug-ins such as
// Melodyne (ARAClipHost.swift, ARAPluginCatalog.swift). Everything on the
// message thread; the rendering itself on a thread of its own.

#pragma once

#include "ARAHost.h"
#include "../Models/ClipARAEdit.h"

#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace mydaw
{
class PluginCatalog;

/** The ARA plug-ins MyDAW edits clips with: those tested with it. To be listed,
    one must leave a sound without edits as it is, report changes, save and
    restore the edits of one clip, and render them to a file. Where plug-ins
    differ, they are asked (ARAHost), not told by name. */
struct ARAPlugin
{
    /** In project files; never to be changed. */
    juce::String id;
    /** The VST3's name, also in the menus. */
    juce::String name;

    bool operator== (const ARAPlugin&) const = default;

    static const std::vector<ARAPlugin>& all();
    static const ARAPlugin* find (const juce::String& id);
    /** Its name, or the ID of one this version does not know. */
    static juce::String nameOf (const juce::String& id);
};

/** A part of a recording to write with the edits of an ARA plug-in. */
struct ARARenderJob
{
    juce::File original;
    ClipARAEdit edit;
    /** In seconds. */
    double start = 0.0, duration = 0.0;
    juce::File destination;
};

class ARAError : public std::exception
{
public:
    explicit ARAError (juce::String textToShow) : message (std::move (textToShow)) {}
    const char* what() const noexcept override { return message.toRawUTF8(); }
    const juce::String message;

    static ARAError notAvailable (const juce::String& plugin);
    static ARAError notLicensed (const juce::String& plugin);
    static ARAError failed (const juce::String& plugin);
    static ARAError stopped (const juce::String& plugin);
};

/** An ARA plug-in with the recordings it was given. They stay there until the
    project is closed, so each is analysed once. */
class ARADocument
{
public:
    /** Throws an ARAError. */
    ARADocument (const ARAPlugin& plugin, ara::MakeInstance makeInstance);

    const ARAPlugin plugin;
    ara::Document* const host;
    const juce::String archiveID;

    bool isBroken() const { return ara::isBroken (host); }
    /** Asked each time: a license can end or come back while MyDAW runs. */
    bool isLicensed() const { return ara::isLicensed (host); }
    bool canRead (const ClipARAEdit& edit) const { return ara::canRead (host, edit.archiveID()); }

    /** Adds the recording if need be and starts its analysis, or takes up the
        one saved in folder. Throws an ARAError. */
    void prepare (const juce::File& recording, const juce::File& folder);
    void poll() { ara::poll (host); }
    double progress (const juce::File& recording) const;
    /** Once the recording is analysed. Without the file it is analysed again next time. */
    void saveAnalysis (const juce::File& recording, const juce::File& folder);

    // Edits shown in the plug-in's window
    ara::Modification* addModification (const juce::File& recording);
    void remove (ara::Modification* modification) { ara::removeModification (modification); }
    /** The plug-in's present state of a clip. The name it is stored under is
        part of it: two clips with the same changes can have different states. */
    std::optional<ClipARAEdit> edit (ara::Modification* modification) const;
    bool restore (const ClipARAEdit& edit, ara::Modification* modification);

    /** A renderer for a part of an analysed recording with those edits, for as
        long as body runs; the recording's sample rate and channels go to it. Throws. */
    void withRenderer (const ARARenderJob& job, const std::function<void (ara::Renderer*, double sampleRate, int channels)>& body);

    /** False when the plug-in failed: this must then be kept. */
    bool close();

private:
    struct Source
    {
        ara::Source* host = nullptr;
        juce::String objectID;
        juce::int64 frames = 0;
        double sampleRate = 0.0;
        int channels = 0;
        /** Its analysis was restored from a file, or saved to one. */
        bool isSaved = false;
    };
    std::map<juce::String, Source> sources;   // by the recording's path

    juce::File analysisFile (const juce::File& recording, const juce::File& folder) const;
};

namespace ARAClipHost
{
/** Where the plug-ins are looked up; nullptr when MyDAW ends. */
void setCatalog (PluginCatalog* catalog);
bool isInstalled (const ARAPlugin& plugin);
/** The name of the installed VST3 with that class ID, instruments included;
    empty without it. */
juce::String nameOfInstalled (const juce::String& pluginUID);
/** Makes instances of any VST3 by its name. */
ara::MakeInstance instanceMaker (const juce::String& name);

/** Whether those edits can be rendered on this PC. Opens the plug-in the first
    time, which takes a moment. */
bool canUse (const ClipARAEdit& edit);
/** For the plug-in's window. Throws an ARAError. */
ARADocument& editableDocument (const ARAPlugin& plugin);

/** Whether clips are edited with ARA plug-ins at all. When not, none is opened:
    edited clips play the sound they have. */
bool isOn();
void setOn (bool on);

/** With the project. */
void closeAll();

/** Runs isDone until it returns true; throws when the user cancels. */
using Wait = std::function<void (const std::function<double()>& progress, const std::function<bool()>& isDone)>;
/** Writes the files, one after another. Throws an ARAError, or what wait throws. */
void render (const std::vector<ARARenderJob>& jobs, const Wait& wait);

/** Seconds without progress after which a plug-in is given up, and those a
    cancelled rendering has to end. */
extern double patience, cancelPatience;
} // namespace ARAClipHost
} // namespace mydaw
