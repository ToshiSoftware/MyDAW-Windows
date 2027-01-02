// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "PluginWindow.h"
#include "ExportGuard.h"
#include "../Audio/ARAClipEditor.h"
#include "../Audio/AudioEngine.h"
#include "../Audio/InstrumentHost.h"
#include "../Audio/PluginGuard.h"
#include "../BuiltIn/BuiltInProcessor.h"
#include "../Platform/ProcessUtils.h"

namespace mydaw
{
class PluginWindows::Window : public juce::DocumentWindow
{
public:
    Window (const juce::String& title, Loaded loaded, bool genericOnly,
            std::function<void (juce::Point<int>)> onHide)
        : DocumentWindow (title, juce::Colour (0xff2a2a2a), DocumentWindow::closeButton),
          slot (std::move (loaded.owner)), hidden (std::move (onHide))
    {
        getProperties().set (ExportGuard::plugInWindow, true);
        auto& plugin = *loaded.plugin;
        if (! genericOnly)
            editor.reset (guardedPluginCall ("createEditor", (juce::AudioProcessorEditor*) nullptr,
                                             [&] { return plugin.hasEditor() ? plugin.createEditor() : nullptr; }));
        isGeneric = editor == nullptr;
        if (isGeneric)
        {
            editor = std::make_unique<juce::GenericAudioProcessorEditor> (plugin);
            editor->setSize (std::max (360, editor->getWidth()), juce::jlimit (120, 600, editor->getHeight()));
        }
        setUsingNativeTitleBar (true);
        setContentNonOwned (editor.get(), true);
        setResizable (isGeneric || editor->isResizable(), false);
    }

    ~Window() override
    {
        // The editor goes before the plug-in it shows.
        clearContentComponent();
        editor.reset();
    }

    const void* owner() const { return slot.get(); }

    void closeButtonPressed() override
    {
        if (hidden)
            hidden (getPosition());
        setVisible (false);
    }

private:
    std::shared_ptr<void> slot;                  // the slot, kept alive while its editor is
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    bool isGeneric = false;
    std::function<void (juce::Point<int>)> hidden;
};

PluginWindows::PluginWindows (ProjectState& s, juce::ApplicationCommandManager& c, juce::Component& view)
    : state (s), commands (c), mainView (view)
{
    state.addChangeListener (this);
    state.onOpenPluginUI = [this] (const juce::String& id) { open (id); };
    state.onClosePluginUI = [this] (const juce::String& id)
    {
        auto found = windows.find (id);
        if (found != windows.end() && found->second != nullptr && found->second->isVisible())
            found->second->closeButtonPressed();
    };
    state.isPluginUIOpen = [this] (const juce::String& id)
    {
        auto found = windows.find (id);
        return found != windows.end() && found->second != nullptr && found->second->isVisible();
    };
    // At once, not when the change is announced.
    state.engine().onPluginsReleased = [this] { changeListenerCallback (nullptr); };
    // The window of an ARA plug-in is handled alike.
    ARAClipEditor::instance().onWindowMade = [this] (juce::DocumentWindow& window, bool isFirst)
    {
        window.addKeyListener (commands.getKeyMappings());
        if (isFirst)
            window.centreAroundComponent (&mainView, window.getWidth(), window.getHeight());
        if (auto* top = mainView.getTopLevelComponent())
            ProcessUtils::setOwnerWindow (window.getWindowHandle(), top->getWindowHandle());
    };
}

PluginWindows::~PluginWindows()
{
    ARAClipEditor::instance().onWindowMade = nullptr;
    state.engine().onPluginsReleased = nullptr;
    state.onOpenPluginUI = nullptr;
    state.onClosePluginUI = nullptr;
    state.isPluginUIOpen = nullptr;
    state.removeChangeListener (this);
    windows.clear();
}

const TrackPluginDescriptor* PluginWindows::descriptor (const juce::String& pluginID) const
{
    auto find = [&] (const std::vector<TrackPluginDescriptor>& list) -> const TrackPluginDescriptor*
    {
        for (const auto& p : list)
            if (p.id == pluginID)
                return &p;
        return nullptr;
    };
    const auto& d = state.document();
    for (const auto& t : d.tracks)
    {
        if (auto* p = find (t.plugins))
            return p;
        if (t.instrument.has_value() && t.instrument->id == pluginID)
            return &*t.instrument;
    }
    for (const auto& f : d.fxChannels)
        if (auto* p = find (f.plugins))
            return p;
    return find (d.masterPlugins);
}

juce::String PluginWindows::channelName (const juce::String& pluginID) const
{
    // The track, FX channel or MASTER the plug-in is on (AU contextName on the Mac).
    auto has = [&] (const std::vector<TrackPluginDescriptor>& list)
    {
        return std::any_of (list.begin(), list.end(), [&] (const auto& p) { return p.id == pluginID; });
    };
    const auto& d = state.document();
    for (const auto& t : d.tracks)
        if (has (t.plugins) || (t.instrument.has_value() && t.instrument->id == pluginID))
            return t.name;
    for (const auto& f : d.fxChannels)
        if (has (f.plugins))
            return f.name;
    return "MASTER";
}

PluginWindows::Loaded PluginWindows::loaded (const juce::String& pluginID) const
{
    if (auto slot = state.engine().pluginSlot (pluginID))
        return { slot, &slot->plugin() };
    if (auto instrument = state.engine().instrumentSlotForPlugin (pluginID))
        return { instrument, &instrument->plugin() };
    return {};
}

void PluginWindows::nameChannel (const juce::String& pluginID, juce::AudioPluginInstance& plugin) const
{
    if (auto* builtIn = dynamic_cast<BuiltInProcessor*> (&plugin))
        builtIn->setChannelName (channelName (pluginID));
}

void PluginWindows::open (const juce::String& pluginID)
{
    const auto* d = descriptor (pluginID);
    auto slot = loaded (pluginID);
    if (d == nullptr || slot.plugin == nullptr || d->compatibility.ui == "disabled")
        return;

    nameChannel (pluginID, *slot.plugin);
    auto& window = windows[pluginID];
    if (window != nullptr && window->owner() != slot.owner.get())
        window.reset();   // the plug-in was loaded anew
    if (window == nullptr)
    {
        window = std::make_unique<Window> (d->name, slot, d->compatibility.ui == "genericOnly",
                                           [this, pluginID] (juce::Point<int> p) { positions[pluginID] = p; });
        window->addKeyListener (commands.getKeyMappings());
        if (auto it = positions.find (pluginID); it != positions.end())
            window->setTopLeftPosition (it->second);
        else
            window->centreAroundComponent (&mainView, window->getWidth(), window->getHeight());
    }
    window->setVisible (true);
    if (auto* top = mainView.getTopLevelComponent())
        ProcessUtils::setOwnerWindow (window->getWindowHandle(), top->getWindowHandle());
    window->toFront (true);
}

void PluginWindows::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // Windows of plug-ins that were removed (or loaded anew) close.
    for (auto it = windows.begin(); it != windows.end();)
    {
        const auto slot = loaded (it->first);
        if (slot.owner.get() != it->second->owner())
        {
            if (it->second->isVisible())
                positions[it->first] = it->second->getPosition();
            it = windows.erase (it);
        }
        else
        {
            nameChannel (it->first, *slot.plugin);   // a renamed track
            ++it;
        }
    }
}
} // namespace mydaw
