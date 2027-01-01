// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ARATempoBridge.h"
#include "ARAClipHost.h"
#include "ARAWatchdog.h"
#include "../Platform/ProcessUtils.h"

#include <algorithm>
#include <cmath>

namespace mydaw
{
namespace
{
constexpr double openingDelay = 50.0;
/** An instrument connects to the plug-in some time after both are there. */
constexpr double connectionDelays[] = { 500.0, 2000.0 };
constexpr double changeDelay = 300.0, retryDelay = 300.0;
/** How long a song takes to arrive, and the first one. */
constexpr double arrivalDelay = 400.0, firstArrivalDelay = 1000.0;
/** Another project may bring the next instrument in a moment. */
constexpr double closingDelay = 5000.0;

double now() { return juce::Time::getMillisecondCounterHiRes(); }
} // namespace

const std::vector<ARATempoPair>& ARATempoPair::all()
{
    static const std::vector<ARATempoPair> pairs { { "ABCDEF019182FAEB44746E6353565332", "ABCDEF019182FAEB44746E6353563241", 40219 } };
    return pairs;
}

std::optional<size_t> ARATempoPair::ofInstrument (const juce::String& pluginName)
{
    for (size_t i = 0; i < all().size(); ++i)
        if (const auto name = ARAClipHost::nameOfInstalled (all()[i].instrument); name.isNotEmpty() && name == pluginName)
            return i;
    return std::nullopt;
}

std::optional<size_t> ARATempoPair::ofInstrumentUID (const juce::String& pluginUID)
{
    for (size_t i = 0; i < all().size(); ++i)
        if (all()[i].instrument.equalsIgnoreCase (pluginUID))
            return i;
    return std::nullopt;
}

ara::Song araSong (const TempoMap& map, int stepsPerBeat, int limit)
{
    constexpr auto beat = (double) MIDITiming::ticksPerBeat;
    const auto& tempos = map.tempos();
    std::set<double> ticks { 0.0, (double) tempos.back().tick + beat * 4.0 };
    for (size_t i = 0; i < tempos.size(); ++i)
    {
        ticks.insert ((double) tempos[i].tick);
        if (! tempos[i].isGradual || i + 1 == tempos.size())
            continue;
        const auto length = (double) (tempos[i + 1].tick - tempos[i].tick);
        const int steps = std::max (1, (int) std::min ((double) limit, length * stepsPerBeat / beat));
        for (int step = 1; step < steps; ++step)
            ticks.insert ((double) tempos[i].tick + length * step / steps);
    }
    ara::Song song;
    for (const double tick : ticks)
        song.tempos.push_back ({ map.seconds (tick), tick / beat });
    for (const auto& change : map.meters())
        song.bars.push_back ({ (double) map.bar (change.bar).startTick / beat, change.meter.beatsPerBar, change.meter.beatUnit });
    return song;
}

ARATempoBridge::ARATempoBridge (std::function<TempoMap()> songToSend, std::function<bool()> whetherBusy)
    : song (std::move (songToSend)), isBusy (std::move (whetherBusy))
{
}

ARATempoBridge::~ARATempoBridge()
{
    stopTimer();
    for (auto& [pair, link] : links)
        if (link.document != nullptr && ! ara::isBroken (link.document))
            ara::closeDocument (link.document);
}

void ARATempoBridge::setInstruments (const std::vector<juce::AudioPluginInstance*>& loaded)
{
    std::map<const void*, size_t> found;
    for (auto* instance : loaded)
        if (const auto pair = ARATempoPair::ofInstrument (instance->getPluginDescription().name))
            found[instance] = *pair;
    if (found == instruments)
        return;
    const auto old = std::exchange (instruments, std::move (found));
    if (std::any_of (instruments.begin(), instruments.end(), [&] (const auto& entry) { return old.count (entry.first) == 0; }))
        scheduleConnection();   // not at once: the engine is being rebuilt
    else
        schedule (closingDelay, false);
}

void ARATempoBridge::songChanged()
{
    if (links.empty())
        return;
    // While a tempo is dragged, only its last value counts.
    const double latest = now() + changeDelay;
    pending.erase (std::remove_if (pending.begin(), pending.end(), [&] (const Pending& p) { return ! p.isForced && p.time <= latest; }), pending.end());
    schedule (changeDelay, false);
}

void ARATempoBridge::settingChanged()
{
    if (ARAClipHost::isOn())
    {
        if (! instruments.empty())
            scheduleConnection();
        return;
    }
    stopTimer();
    pending.clear();
    if (isCalling)
    {
        schedule (retryDelay, false);   // closed then
        return;
    }
    const juce::ScopedValueSetter<bool> calling (isCalling, true, false);
    for (size_t i = 0; i < ARATempoPair::all().size(); ++i)
        close (i);
}

void ARATempoBridge::catalogChanged()
{
    if (std::any_of (instruments.begin(), instruments.end(), [this] (const auto& entry) { return links.count (entry.second) == 0; }))
        scheduleConnection();
}

bool ARATempoBridge::isNeeded (size_t pair) const
{
    return std::any_of (instruments.begin(), instruments.end(), [pair] (const auto& entry) { return entry.second == pair; });
}

void ARATempoBridge::sendBeforeStart()
{
    if (! ARAClipHost::isOn() || instruments.empty())
        return;
    const auto map = song();
    if (hasNewInstrument || std::any_of (links.begin(), links.end(), [&] (const auto& entry) { return entry.second.document != nullptr && entry.second.sent != map; }))
        send (hasNewInstrument);
}

double ARATempoBridge::secondsToWait() const
{
    double latest = 0.0;
    for (const auto& [pair, link] : links)
        latest = std::max (latest, (link.arrives - now()) * 0.001);
    return latest;
}

bool ARATempoBridge::isPortTaken (size_t pair)
{
    if (! ProcessUtils::isPortHeldByAnotherProcess (ARATempoPair::all()[pair].port))
    {
        portTakenSince.reset();
        portTakenTold = false;
        return false;
    }
    // A MyDAW that restarts itself may still be closing: told a little later.
    if (! portTakenSince.has_value())
        portTakenSince = now();
    if (! portTakenTold && now() - *portTakenSince > 1000.0 && onPortTaken)
    {
        portTakenTold = true;
        onPortTaken (ARAClipHost::nameOfInstalled (ARATempoPair::all()[pair].instrument));
    }
    return true;
}

void ARATempoBridge::openLinks()
{
    const auto& pairs = ARATempoPair::all();
    for (size_t i = 0; i < pairs.size(); ++i)
    {
        const auto name = ARAClipHost::nameOfInstalled (pairs[i].bridge);
        if (name.isEmpty() || ! isNeeded (i) || links.count (i) > 0 || isPortTaken (i))
            continue;
        ARAWatchdog::instance().during (name, [&] { links[i].document = ara::openBridge (ARAClipHost::instanceMaker (name)); });
    }
}

void ARATempoBridge::close (size_t pair)
{
    const auto found = links.find (pair);
    if (found == links.end())
        return;
    // One that failed stays, so that it is not opened again.
    auto* document = found->second.document;
    if (document == nullptr || ara::isBroken (document))
        return;
    bool isClosed = false;
    ARAWatchdog::instance().during (ARAClipHost::nameOfInstalled (ARATempoPair::all()[pair].bridge), [&] { isClosed = ara::closeDocument (document); });
    if (isClosed)
        links.erase (found);
}

void ARATempoBridge::closeUnused()
{
    for (size_t i = 0; i < ARATempoPair::all().size(); ++i)
        if (! isNeeded (i))
            close (i);
}

void ARATempoBridge::schedule (double delayMs, bool isForced)
{
    pending.push_back ({ now() + delayMs, isForced });
    setTimer();
}

void ARATempoBridge::scheduleConnection()
{
    hasNewInstrument = true;
    schedule (openingDelay, false);
    for (const double delay : connectionDelays)
        schedule (delay, true);
}

void ARATempoBridge::setTimer()
{
    stopTimer();
    if (pending.empty())
        return;
    const auto next = std::min_element (pending.begin(), pending.end(), [] (const Pending& a, const Pending& b) { return a.time < b.time; });
    startTimer (std::max (1, (int) std::ceil (next->time - now())));
}

void ARATempoBridge::timerCallback()
{
    if (isCalling)
    {
        startTimer ((int) retryDelay);
        return;
    }
    stopTimer();
    const double time = now() + 1.0;
    bool isDue = false, isForced = false;
    for (const auto& p : pending)
        if (p.time <= time)
        {
            isDue = true;
            isForced = isForced || p.isForced;
        }
    pending.erase (std::remove_if (pending.begin(), pending.end(), [time] (const Pending& p) { return p.time <= time; }), pending.end());
    if (isDue && ARAClipHost::isOn())
    {
        if (isBusy())
            pending.push_back ({ now() + retryDelay, isForced });
        else
            send (isForced);
    }
    else if (isDue && ! links.empty())
        settingChanged();   // turned off while a plug-in was called
    setTimer();
}

void ARATempoBridge::send (bool isForced)
{
    if (isCalling)
        return;
    const juce::ScopedValueSetter<bool> calling (isCalling, true, false);
    closeUnused();
    openLinks();
    const auto map = song();
    for (auto& [pair, link] : links)
    {
        if (link.document == nullptr || (! isForced && link.sent == map))
            continue;
        link.sent = map;
        link.arrives = now() + (hasNewInstrument ? firstArrivalDelay : arrivalDelay);
        auto* document = link.document;
        ARAWatchdog::instance().during (ARAClipHost::nameOfInstalled (ARATempoPair::all()[pair].bridge),
                                        [&] { ara::setSong (document, araSong (map, 4, 1024)); });
    }
    // (The first look comes before the instrument listens.)
    if (isForced)
        hasNewInstrument = false;
}
} // namespace mydaw
