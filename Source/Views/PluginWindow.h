// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The plug-in windows (AudioEngineManager.openPluginUI / configurePluginWindow).
//
// One window per plug-in, titled with its name: the plug-in's own editor, or
// a generic one (a slider per parameter) when it has none or its
// compatibility profile says genericOnly; "disabled" opens nothing. Closing
// hides the window, and the next open shows the same one where it was. The
// windows belong to the main window (they stay in front of it and are
// minimised with it, as the Mac floats them while MyDAW is active), and the
// transport keys (Space, R, ←) work while one is in front. A window goes when
// its plug-in is removed. A built-in effect's editor shows the channel it is on.
// Instruments open the same way (by their descriptor's ID).

#pragma once

#include "../Audio/PluginHost.h"
#include "../Models/ProjectState.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <map>

namespace mydaw
{
class PluginWindows : private juce::ChangeListener
{
public:
    PluginWindows (ProjectState& state, juce::ApplicationCommandManager& commands, juce::Component& mainView);
    ~PluginWindows() override;

    void open (const juce::String& pluginID);

private:
    class Window;
    /** The loaded effect or instrument (and the slot that owns it). */
    struct Loaded
    {
        std::shared_ptr<void> owner;
        juce::AudioPluginInstance* plugin = nullptr;
    };
    Loaded loaded (const juce::String& pluginID) const;

    ProjectState& state;
    juce::ApplicationCommandManager& commands;
    juce::Component& mainView;
    std::map<juce::String, std::unique_ptr<Window>> windows;
    std::map<juce::String, juce::Point<int>> positions;   // where each plug-in's window was

    const TrackPluginDescriptor* descriptor (const juce::String& pluginID) const;
    juce::String channelName (const juce::String& pluginID) const;
    /** Tells a built-in effect the channel it is on (its editor shows it). */
    void nameChannel (const juce::String& pluginID, juce::AudioPluginInstance& plugin) const;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
};
} // namespace mydaw
