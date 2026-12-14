// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The tuner opened from the transport bar's tuning-fork button (TunerHost.swift,
// MyTunerEditor.swift, TunerDisplay.swift): MyTuner's editor under a row that
// picks the input channel it listens to, in a window of its own titled
// "Tuner".
//
// The engine feeds MyTuner's kernel from that input in its audio callback
// while the window is shown; the tuner never touches the mix, so it opens
// and closes freely while playing or recording. Calibration, mode and strobe
// and the input channel are the app's settings, not a project's (the tuner is
// a tool for the guitar, not part of a song). Closing the window only hides it.

#pragma once

#include "../Audio/AudioEngine.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class TunerHost
{
public:
    TunerHost (AudioEngine& engine, juce::ApplicationCommandManager& commands, juce::Component& mainView);
    ~TunerHost();

    bool isVisible() const;
    void show();
    void hide();
    /** The window's own close button hid it. */
    std::function<void()> onClose;

    /** Listens to channel (0-based) from now on and remembers it. */
    void select (int channel);
    int channel() const { return inputChannel; }

    AudioEngine& engine;

private:
    class Editor;
    class InputRow;
    class Content;
    class Window;

    juce::ApplicationCommandManager& commands;
    juce::Component& mainView;
    std::unique_ptr<Window> window;
    int inputChannel = 0;

    void restoreParameters();
    void saveParameters();
    friend class Editor;
};
} // namespace mydaw
