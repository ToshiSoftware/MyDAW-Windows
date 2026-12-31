// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Process helpers for relaunching MyDAW (after a language change).
// Kept free of JUCE headers so <windows.h> can be included in the .cpp.

#pragma once

namespace mydaw::ProcessUtils
{
/** This process's ID. */
unsigned long currentProcessId();

/** When a process that is still running started (100 ns units since 1601), 0
    when there is no such process or it is another user's. */
long long runningProcessStartTime (unsigned long processId);

/** Waits until the process with the given ID has exited, at most timeoutMs.
    Returns at once when there is no such process. */
void waitForProcessExit (unsigned long processId, unsigned long timeoutMs);

/** No "missing DLL" or critical-error boxes for this process (the plug-in
    scanner: a broken plug-in must fail, not wait for a click). */
void suppressErrorDialogs();

/** Ends this process at once with code 0: no static destructors and no
    DLL_PROCESS_DETACH. Everything must be saved and closed before. */
void exitNow();

/** COM for the calling thread (single-threaded apartment), as plug-ins expect. */
void initialiseCom();

/** Makes window (an HWND) an owned window of owner: it stays in front of
    the owner and is minimised with it (the plug-in windows). */
void setOwnerWindow (void* window, void* owner);

/** The key that types character on the current keyboard layout: the character it
    types without Shift (which is its juce::KeyPress key code), and whether Shift
    is needed. On a Japanese keyboard, "=" is Shift and the "-" key. */
struct CharacterKey { int code = 0; bool shift = false; };
CharacterKey keyForCharacter (wchar_t character);
}
