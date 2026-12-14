// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The start screen (ProjectSelectionView.swift): New Project, Open Project
// and the list of recent projects.

#pragma once

#include "../Models/ProjectState.h"
#include "../Models/RecentProjects.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class ProjectSelectionView : public juce::Component,
                             private juce::ListBoxModel,
                             private juce::ChangeListener
{
public:
    ProjectSelectionView (ProjectState& state, RecentProjects& recent);
    ~ProjectSelectionView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    class BigButton;
    class RecentRow;

    ProjectState& projectState;
    RecentProjects& recentProjects;
    std::unique_ptr<BigButton> newButton, openButton;
    juce::ListBox list;
    juce::Rectangle<int> listFrame;

    int getNumRows() override;
    void paintListBoxItem (int, juce::Graphics&, int, int, bool) override {}
    juce::Component* refreshComponentForRow (int row, bool selected, juce::Component* existing) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ProjectSelectionView)
};
} // namespace mydaw
