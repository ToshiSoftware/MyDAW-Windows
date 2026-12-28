// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The mixer under the arranger (MixerView.swift): a strip per track, the
// FX channels after them and the master on the right. Every strip has three
// stacked sections (INSERT, SEND, controls) whose heights are shared,
// draggable and remembered; the bar on top resizes the mixer, ▼/▲ folds it
// down to its title row.
//
// A line in a folder's colour marks where its tracks start, and the same line
// in the FX colour where the FX strips start: clicking either opens the colour
// palette. Clicking a track strip makes it current (its name black on white);
// Shift- or Ctrl-click adds it to the channels operated together.
//
// The INSERT (POST on the master) lists insert, switch, open, remove and
// drag plug-ins; the OUTPUT box always says MASTER (destinations come in
// phase 7).
//
// The bar-graph button beside M and S (beside "STEREO OUT" on the master)
// opens the channel meter of that strip (ChannelMeterWindow.h).
//
// The title row's second tab shows the piano roll in place of the strips.

#pragma once

#include "../Audio/AudioEngine.h"
#include "../Models/ProjectState.h"
#include "ChannelMeterWindow.h"
#include "MixerControls.h"
#include "PianoRollView.h"
#include "Theme.h"

#include <functional>

namespace mydaw
{
class MixerView : public juce::Component,
                  public juce::DragAndDropContainer,   // inserts dragged between strips
                  private juce::ChangeListener,
                  private AudioEngine::Listener,
                  private juce::ScrollBar::Listener
{
public:
    static constexpr int stripWidth = 92;
    static constexpr int groupLineWidth = 6;
    /** Smallest distance from the divider above the controls to the bottom edge. */
    static constexpr int minControlHeight = 240;
    static constexpr int resizeBarHeight = 5;
    static constexpr int titleHeight = 22;
    static constexpr int scrollBarHeight = 20;
    static constexpr int dividerHeight = 5;    // 3 px bar, 1 px either side
    static constexpr int collapsedHeight = 1 + titleHeight;
    /** Resize bar, title row, the two section dividers, the group bar and the scroll bar. */
    static constexpr int chromeHeight = resizeBarHeight + titleHeight + 2 * dividerHeight + groupLineWidth + scrollBarHeight;

    MixerView (ProjectState& state, ChannelMeterHost& channelMeter);
    ~MixerView() override;

    /** The height the mixer wants (folded: just its title row). */
    int preferredHeight() const;
    /** How much taller the mixer may get before the tracks above reach their minimum. */
    std::function<int()> growthLimit;
    /** The mixer wants another height (resized, folded or unfolded). */
    std::function<void()> onHeightChanged;

    /** "Show in Mixer": unfolds the mixer and scrolls the track's strip (or
        the folder's line) to the left edge. */
    void showInMixer (const juce::String& rowID);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    class PluginList;
    class MeterButton;
    class Strip;
    class TrackStrip;
    class FXStrip;
    class MasterStrip;
    class EdgeLine;
    class ResizeBar;
    class Divider;

    struct Item
    {
        enum class Kind { track, folderEdge, busEdge, fxEdge, fx } kind;
        juce::String id;
        std::unique_ptr<juce::Component> component;
    };

    ProjectState& projectState;
    ChannelMeterHost& channelMeter;
    double mixerHeight = 460.0, pluginSectionHeight = 110.0, sendSectionHeight = 80.0;
    bool collapsed = false;

    Theme::FlatButton foldButton, mixerTab, pianoRollTab, addBusButton, addFXButton;
    std::unique_ptr<PianoRollView> pianoRollView;
    ProjectState::BottomPanel shownPanel = ProjectState::BottomPanel::mixer;
    std::unique_ptr<ResizeBar> resizeBar;
    juce::Component stripsViewport, stripsContent;
    std::vector<Item> items;
    juce::String structureKey;
    std::unique_ptr<MasterStrip> masterStrip;
    juce::ScrollBar scrollBar { false };
    juce::Rectangle<int> titleBounds, scrollRowBounds, masterSeparator;

    // Drags of the resize bar and the section dividers.
    double dragStartHeight = 0.0, dragGrowthLimit = 0.0, dragStartSection = 0.0;

    int minimumMixerHeight() const;
    double maxTopHeight() const;
    void setCollapsed (bool shouldCollapse);
    bool showsPianoRoll() const { return projectState.bottomPanel() == ProjectState::BottomPanel::pianoRoll; }
    void saveLayout();

    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void transportStateChanged() override {}
    void metersChanged() override;
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;

    juce::String makeStructureKey() const;
    void rebuildItems();
    void refreshStrips();
    void layoutStrips();
    void scrollTo (double x);
    void showBackgroundMenu();

    // Called by the strips.
    void beginSectionDrag (bool sendDivider);
    void dragSection (bool sendDivider, double delta);
    void endSectionDrag() { saveLayout(); }
    std::pair<double, double> clampTop (double plugin, double send) const;

    friend class PluginList;
    friend class Strip;
    friend class TrackStrip;
    friend class FXStrip;
    friend class MasterStrip;
    friend class ResizeBar;
    friend class Divider;

    JUCE_DECLARE_NON_COPYABLE (MixerView)
};
} // namespace mydaw
