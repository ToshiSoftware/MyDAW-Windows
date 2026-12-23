// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Finds the Claude Code CLI the user installed (ClaudeLocator.swift; MyDAW
// does not ship it). Used by the chat and by the settings' registration
// command. A Windows app gets the user's environment as it is, so there is no
// login-shell environment to read as on the Mac.

#pragma once

#include <juce_core/juce_core.h>

namespace mydaw
{
namespace ClaudeLocator
{
    /** claude.exe: the native installer's place, the folders on PATH, npm's
        global folder, else the newest copy inside a VS Code or Cursor
        extension. Empty when none is found. */
    juce::File executable();

    /** For a command line typed in PowerShell: the text quoted when it needs it. */
    juce::String quoted (const juce::String& text);
}
} // namespace mydaw
