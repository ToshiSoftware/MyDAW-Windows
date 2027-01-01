// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Keeps an instrument with a timeline of its own on the song's tempos and time
// signatures (ARATempoBridge.swift). A singing instrument takes them from an
// ARA plug-in of the same maker: that one runs unseen and unheard as long as
// such an instrument is there, and hands them on by itself.
//
// The instrument makes its singing anew for every song it is sent, even the
// same one, which is heard as a gap. So a song is sent only while nothing
// plays, and only when it or the instruments changed. Message thread.

#pragma once

#include "ARAHost.h"
#include "../Models/TempoMap.h"

#include <map>
#include <optional>
#include <set>
#include <vector>

namespace mydaw
{
/** An instrument and the ARA plug-in it learns the tempos from, by the
    class IDs of their VST3s (TrackPluginDescriptor::pluginUID). */
struct ARATempoPair
{
    juce::String instrument, bridge;
    /** The TCP port on this PC the plug-in reaches the instrument through: one
        for all apps, held by the first that opens the plug-in. */
    unsigned short port;
    static const std::vector<ARATempoPair>& all();
    /** The pair (its place in all()) whose instrument has this name. */
    static std::optional<size_t> ofInstrument (const juce::String& pluginName);
    /** The same by its class ID: also known while the plug-ins are still being
        looked for, as when a project opens with MyDAW. */
    static std::optional<size_t> ofInstrumentUID (const juce::String& pluginUID);
};

/** A song as ARA describes it. Gradual changes become stepsPerBeat points a
    beat, limit at most for each. */
ara::Song araSong (const TempoMap& map, int stepsPerBeat, int limit);

class ARATempoBridge : private juce::Timer
{
public:
    /** The song as it is now, and whether it is playing (or written to a file). */
    ARATempoBridge (std::function<TempoMap()> song, std::function<bool()> isBusy);
    ~ARATempoBridge() override;

    /** All instruments loaded now. */
    void setInstruments (const std::vector<juce::AudioPluginInstance*>& loaded);
    void songChanged();
    /** ARA was turned on or off in the settings. */
    void settingChanged();
    /** The list of installed plug-ins changed. */
    void catalogChanged();
    /** Playback or an export is about to begin: what is still to be sent goes
        now, as nothing is sent until it ends. Then secondsToWait() for it. */
    void sendBeforeStart();
    /** Until the instruments have the song sent last. */
    double secondsToWait() const;
    /** Another app holds the plug-in's port (the instrument's name). */
    std::function<void (const juce::String&)> onPortTaken;

private:
    struct Link
    {
        /** nullptr: the plug-in has failed; not tried again. */
        ara::Document* document = nullptr;
        std::optional<TempoMap> sent;
        double arrives = -1.0e9;   // Time::getMillisecondCounterHiRes
    };
    std::function<TempoMap()> song;
    std::function<bool()> isBusy;
    std::map<size_t, Link> links;                    // by the pair's place in the list
    std::map<const void*, size_t> instruments;
    /** There is an instrument that has not been sent any song yet. */
    bool hasNewInstrument = false;
    /** Since when the port is taken, and whether that was told. */
    std::optional<double> portTakenSince;
    bool portTakenTold = false;
    /** When to look what there is to send. isForced: also the song sent last,
        which a new instrument has not heard. */
    struct Pending
    {
        double time = 0.0;   // Time::getMillisecondCounterHiRes
        bool isForced = false;
    };
    std::vector<Pending> pending;
    /** A plug-in may let messages run while it is called: nothing of this
        begins anew meanwhile. */
    bool isCalling = false;

    bool isNeeded (size_t pair) const;
    bool isPortTaken (size_t pair);
    void openLinks();
    void close (size_t pair);
    void closeUnused();
    void schedule (double delayMs, bool isForced);
    void scheduleConnection();
    void setTimer();
    void timerCallback() override;
    void send (bool isForced);
};
} // namespace mydaw
