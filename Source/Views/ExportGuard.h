// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Keeps the user from freezing MyDAW while a plug-in does not return from an
// offline export (offlineRenderStalled, offlineRenderEnd and showHungExportAlert
// of ProjectState.swift): a control that reaches the engine would wait for that
// plug-in too, perhaps for ever. MyDAW's windows take no clicks and keys then;
// the plug-ins' do, since the plug-in may wait for an answer there.

#pragma once

#include "../Models/ProjectState.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class ExportGuard : private juce::Timer,
                    private juce::KeyListener
{
public:
    /** relaunch: restarts MyDAW; false (with a message) when that failed. */
    ExportGuard (ProjectState& state, juce::Component& mainView, std::function<bool()> relaunch);
    ~ExportGuard() override;

    /** A property of the windows that stay usable, but for MyDAW's shortcuts. */
    static constexpr const char* plugInWindow = "plugInWindow";
    /** A property of the export's dialog: the question to restart goes over it. */
    static constexpr const char* exportDialog = "exportDialog";

private:
    ProjectState& projectState;
    juce::Component& view;
    std::function<bool()> restart;
    std::vector<juce::Component::SafePointer<juce::Component>> blocked;
    std::unique_ptr<juce::AlertWindow> waiting;                 // an export from outside waits for a plug-in
    juce::Component::SafePointer<juce::AlertWindow> question;   // save and restart?
    bool restarting = false;

    void timerCallback() override { update(); }
    // A window that is disabled but active still gets keys (WM_SYSKEYDOWN), and
    // MyDAW's shortcuts also work in a plug-in's window, after the plug-in.
    using juce::KeyListener::keyPressed;
    bool keyPressed (const juce::KeyPress&, juce::Component*) override { return true; }
    void update();
    void blockInput();
    void unblockInput();
    void showWaiting();
    void giveFrontToMain();
    void askToRestart();

    JUCE_DECLARE_WEAK_REFERENCEABLE (ExportGuard)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ExportGuard)
};
} // namespace mydaw
