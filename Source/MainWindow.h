// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The main window: the menu bar and MainDAWView.

#pragma once

#include "Views/MainDAWView.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class MainWindow : public juce::DocumentWindow
{
public:
    MainWindow (AudioDeviceService& audio, ProjectState& state, RecentProjects& recent);
    ~MainWindow() override;

    void closeButtonPressed() override;
    MainDAWView& view() { return *mainView; }

private:
    MainDAWView* mainView = nullptr;   // owned by the window as its content

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
};
} // namespace mydaw
