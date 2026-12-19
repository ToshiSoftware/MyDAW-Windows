// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Help > Check for Updates… (the Mac version's UpdateChecker.swift): asks
// GitHub for the latest published release of MyDAW for Windows and, when it
// is newer than the running app, offers its release page and the release
// notes (ReleaseNotes_jp.md / ReleaseNotes_en.md, in the GUI language).
// Release tags are "v" + AppInfo::version (e.g. v4.1.20261218.2156, made by
// scripts/make-release.ps1). Nothing is downloaded or installed here: the
// user runs the new Setup.exe from the page.
//
// MyDAW also checks by itself once a day at launch and speaks up only when
// there is a newer version (no "latest" or error messages then). That notice
// is UpdateNotice, a panel inside the main window that is not modal, shown
// only while MyDAW is the foreground app: a modal alert raised behind another
// app sat unseen and blocked everything, quitting included (seen on the Mac,
// 2026-12-19).
//
// Testing: a stand-in for the app's own version, with which the launch check
// runs at every launch:
//   MyDAW.exe -UpdateCheckTestVersion 4.0
// (quit MyDAW first: a second instance hands its command line over), or the
// setting UpdateCheckTestVersion in %APPDATA%\MyDAW\MyDAW.settings.

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw::UpdateChecker
{
/** The menu command: always reports the outcome. */
void checkForUpdates (juce::Component* parent);

/** Called once after the main window is up: checks when the last check is a
    day old or more, and shows a notice only for a newer version. */
void checkAtLaunchIfDue (juce::Component* parent);

/** True when latest is a later version than current. Versions are
    <release>.<YYYYMMDD>.<HHMM> (the release part may have two or three
    numbers, e.g. 4.1 or 4.0.2) with an optional leading "v"; the release
    parts are compared first, missing ones counting as 0, then the build time. */
bool isNewer (const juce::String& latest, const juce::String& current);
}
