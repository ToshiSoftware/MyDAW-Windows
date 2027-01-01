// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// What goes on in the window of an ARA plug-in, whose events do not pass
// through JUCE. Kept free of JUCE headers so <windows.h> can be included in
// the .cpp.

#pragma once

#include <functional>

namespace mydaw::PluginWindowActivity
{
/** Counts the clicks and keys in that window (an HWND) and those in it or
    opened by it; nullptr: none any more. Message thread. */
void watch (void* window);
/** Ctrl+Z (false) and Ctrl+Shift+Z or Ctrl+Y (true) in that window: taken from
    the plug-in, whose windows let no key through to MyDAW, and not counted.
    Called within its message loop: act later. */
void setUndoKeys (std::function<void (bool isRedo)> handler);
/** So far, in every window watched. */
int actions();
/** Whether a drag is not over for the plug-in, a menu is open, a window is being moved, or a dialog of the
    plug-in's own waits for an answer. */
bool isBusy (void* window);
}
