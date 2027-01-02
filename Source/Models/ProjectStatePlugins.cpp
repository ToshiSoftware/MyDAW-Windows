// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Inserts (ProjectState.swift: insertPlugin, removePlugin, togglePlugin,
// dropPlugin, openPluginUI) and the plug-in settings in the document
// (AudioEngineManager.capturePluginStates / copyPluginStates).
//
// The Mac version saves the settings of the plug-ins it has loaded only. Here
// a plug-in that is not loaded (not installed on this PC, or an Audio Unit
// from the Mac) keeps the settings the file had, so opening and saving a
// project on another computer does not lose them.

#include "ProjectState.h"
#include "../Audio/AudioEngine.h"

namespace mydaw
{
std::vector<TrackPluginDescriptor>* ProjectState::pluginList (const PluginChain& chain)
{
    switch (chain.kind)
    {
        case PluginChain::Kind::track:  if (auto* t = track (chain.id)) return &t->plugins; break;
        case PluginChain::Kind::fx:     if (auto* f = fxChannel (chain.id)) return &f->plugins; break;
        case PluginChain::Kind::master: return &doc.masterPlugins;
    }
    return nullptr;
}

const std::vector<TrackPluginDescriptor>* ProjectState::plugins (const PluginChain& chain) const
{
    return const_cast<ProjectState*> (this)->pluginList (chain);
}

std::optional<ProjectState::PluginChain> ProjectState::chainContaining (const juce::String& pluginID) const
{
    auto has = [&pluginID] (const std::vector<TrackPluginDescriptor>& list)
    {
        return std::any_of (list.begin(), list.end(), [&] (const auto& p) { return p.id == pluginID; });
    };
    for (const auto& t : doc.tracks)
        if (has (t.plugins))
            return PluginChain { PluginChain::Kind::track, t.id };
    for (const auto& f : doc.fxChannels)
        if (has (f.plugins))
            return PluginChain { PluginChain::Kind::fx, f.id };
    if (has (doc.masterPlugins))
        return PluginChain { PluginChain::Kind::master, {} };
    return std::nullopt;
}

bool ProjectState::canEditPlugins() const
{
    return ! audioEngine->isPlaying() && ! audioEngine->isRecording();
}

void ProjectState::insertPlugin (const TrackPluginDescriptor& available, const PluginChain& chain)
{
    auto* list = pluginList (chain);
    if (! canEditPlugins() || list == nullptr)
        return;
    list->push_back (PluginCatalog::newInstance (available));
    syncEngine();
    sendChangeMessage();
}

void ProjectState::removePlugin (const juce::String& pluginID)
{
    const auto chain = chainContaining (pluginID);
    if (! canEditPlugins() || ! chain.has_value())
        return;
    auto* list = pluginList (*chain);
    list->erase (std::remove_if (list->begin(), list->end(), [&] (const auto& p) { return p.id == pluginID; }), list->end());
    auto& states = doc.pluginStates;
    states.erase (std::remove_if (states.begin(), states.end(), [&] (const auto& s) { return s.pluginID == pluginID; }), states.end());
    syncEngine();
    sendChangeMessage();
}

void ProjectState::togglePlugin (const juce::String& pluginID)
{
    const auto chain = chainContaining (pluginID);
    if (! chain.has_value())
        return;
    for (auto& p : *pluginList (*chain))
        if (p.id == pluginID)
        {
            p.enabled = ! p.enabled;
            audioEngine->setPluginEnabled (pluginID, p.enabled);
        }
    sendChangeMessage();
}

void ProjectState::dropPlugin (const juce::String& pluginID, const juce::String& beforePluginID, const PluginChain& chain)
{
    const auto source = chainContaining (pluginID);
    auto* target = pluginList (chain);
    if (! canEditPlugins() || ! source.has_value() || target == nullptr)
        return;
    auto indexOf = [] (const std::vector<TrackPluginDescriptor>& list, const juce::String& id)
    {
        for (size_t i = 0; i < list.size(); ++i)
            if (list[i].id == id)
                return (std::ptrdiff_t) i;
        return (std::ptrdiff_t) -1;
    };
    auto insertionPoint = [&] (const std::vector<TrackPluginDescriptor>& list)
    {
        const auto at = beforePluginID.isEmpty() ? -1 : indexOf (list, beforePluginID);
        return at < 0 ? list.end() : list.begin() + at;
    };

    if (*source == chain)
    {
        if (pluginID == beforePluginID)
            return;
        const auto from = indexOf (*target, pluginID);
        if (from < 0)
            return;
        auto plugin = (*target)[(size_t) from];
        target->erase (target->begin() + from);
        target->insert (insertionPoint (*target), plugin);
    }
    else
    {
        const auto& sourceList = *pluginList (*source);
        const auto from = indexOf (sourceList, pluginID);
        if (from < 0)
            return;
        auto copy = PluginCatalog::newInstance (sourceList[(size_t) from]);
        // The copy is loaded with the original's current settings.
        std::optional<PluginStateDocument> state = audioEngine->capturePluginState (pluginID);
        if (! state.has_value())
            for (const auto& s : doc.pluginStates)
                if (s.pluginID == pluginID)
                    state = s;
        if (state.has_value())
        {
            state->pluginID = copy.id;
            doc.pluginStates.push_back (*state);
        }
        target->insert (insertionPoint (*target), copy);
    }
    syncEngine();
    sendChangeMessage();
}

bool ProjectState::isPluginUnavailable (const juce::String& pluginID) const
{
    return audioEngine->isPluginUnavailable (pluginID);
}

void ProjectState::openPluginUI (const juce::String& pluginID)
{
    if (audioEngine->pluginInstance (pluginID) != nullptr && onOpenPluginUI)
        onOpenPluginUI (pluginID);
}

void ProjectState::capturePluginStates()
{
    doc.pluginStates = currentPluginStates();
}

std::vector<PluginStateDocument> ProjectState::currentPluginStates() const
{
    std::set<juce::String> inUse;
    auto note = [&inUse] (const std::vector<TrackPluginDescriptor>& list)
    {
        for (const auto& p : list)
            inUse.insert (p.id);
    };
    for (const auto& t : doc.tracks)
    {
        note (t.plugins);
        if (t.instrument.has_value())
            inUse.insert (t.instrument->id);
    }
    for (const auto& f : doc.fxChannels)
        note (f.plugins);
    note (doc.masterPlugins);

    std::vector<PluginStateDocument> states;
    std::set<juce::String> done;
    const bool mayHang = exportCancelled || exportStallSeconds() > exportStallLimit;
    if (mayHang && exportPluginStates.has_value())
    {
        for (const auto& s : *exportPluginStates)
            if (inUse.count (s.pluginID) != 0 && done.insert (s.pluginID).second)
                states.push_back (s);
    }
    else
    {
        for (const auto& id : inUse)
            if (auto live = audioEngine->capturePluginState (id))
            {
                states.push_back (*live);
                done.insert (id);
            }
    }
    // Plug-ins not loaded here keep what the file had.
    for (const auto& s : doc.pluginStates)
        if (inUse.count (s.pluginID) != 0 && done.insert (s.pluginID).second)
            states.push_back (s);
    return states;
}
} // namespace mydaw
