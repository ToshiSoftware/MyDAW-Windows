// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Application entry point (MyDAWApp.swift).
//
// Command line: MyDAW.exe ["<project>.mydaw"] [--wait-for-pid <pid>]
//  - A .mydaw file is opened at launch (double-click in Explorer). When MyDAW
//    is already running, the file is handed to that instance instead.
//  - --wait-for-pid is used by the restart after a language change: the new
//    process waits for the old one to end first. With --after-hang the old
//    one was given up (ARAWatchdog), which is reported as an abnormal end.
//  - --scan-vst3 <bundle> <output> is the plug-in scanner's child process
//    (PluginCatalog): it reads one bundle, writes what it found and quits.

#include "MainWindow.h"
#include "Audio/AudioDeviceService.h"
#include "Audio/ClipStretching.h"
#include "Audio/PluginCatalog.h"
#include "Audio/TrackRenderer.h"
#include "Views/MyDAWLookAndFeel.h"
#include "Views/StartupSplash.h"
#include "Views/WaveformCache.h"
#include "Models/AppSettings.h"
#include "Models/Localization.h"
#include "Models/ProjectState.h"
#include "Models/RecentProjects.h"
#include "Models/UpdateChecker.h"
#include "Chat/ChatCenter.h"
#include "Control/ControlCenter.h"
#include "Platform/ProcessUtils.h"

#include <juce_gui_extra/juce_gui_extra.h>

namespace
{
juce::StringArray parseCommandLine (const juce::String& commandLine)
{
    juce::StringArray tokens;
    tokens.addTokens (commandLine, true);
    tokens.removeEmptyStrings();
    for (auto& token : tokens)
        token = token.unquoted();
    return tokens;
}

juce::File projectFileIn (const juce::StringArray& tokens)
{
    for (const auto& token : tokens)
        if (token.endsWithIgnoreCase (".mydaw") && juce::File::isAbsolutePath (token))
            return juce::File (token);
    return {};
}
} // namespace

class MyDAWApplication : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }

    bool moreThanOneInstanceAllowed() override
    {
        const auto arguments = getCommandLineParameterArray();
        // The plug-in scanner runs beside MyDAW.
        if (mydaw::PluginCatalog::isScanChild (arguments))
            return true;
        // After a restart, let the old instance finish quitting so this one
        // does not hand its command line over to it.
        const auto index = arguments.indexOf ("--wait-for-pid");
        if (index >= 0 && index + 1 < arguments.size())
            mydaw::ProcessUtils::waitForProcessExit ((unsigned long) arguments[index + 1].getLargeIntValue(), 15000);
        return false;
    }

    void initialise (const juce::String& commandLine) override
    {
        // MyDAW.exe --scan-vst3 <bundle> <output>: read one plug-in bundle and quit.
        if (mydaw::PluginCatalog::runScanChildIfRequested (getCommandLineParameterArray(), [] { quit(); }))
        {
            scanChild = true;
            return;
        }

        settings = std::make_unique<mydaw::AppSettings>();
        mydaw::Localization::initialise();

        lookAndFeel = std::make_unique<mydaw::MyDAWLookAndFeel>();
        // A font with Japanese glyphs that is on every Windows 10 / 11.
        juce::LookAndFeel::getDefaultLookAndFeel().setDefaultSansSerifTypefaceName ("Yu Gothic UI");
        // Grey scroll bars, as in the track list (JUCE's own colour is cyan).
        juce::LookAndFeel::getDefaultLookAndFeel().setColour (juce::ScrollBar::thumbColourId, juce::Colours::white.withAlpha (0.35f));

        // Something on screen at once: opening the audio device can take many
        // seconds with some ASIO drivers. (The plug-in scan runs in the background.)
        auto splash = std::make_unique<mydaw::StartupSplash>();

        audio = std::make_unique<mydaw::AudioDeviceService>();
        recentProjects = std::make_unique<mydaw::RecentProjects>();
        projectState = std::make_unique<mydaw::ProjectState> (*audio, *recentProjects);
        // External control (AI): listens only when turned on in Settings. Before
        // the main window, whose transport bar shows its lamp.
        controlCenter = std::make_unique<mydaw::control::ControlCenter> (*projectState);
        // The built-in chat (runs the user's Claude Code when a message is sent).
        chatCenter = std::make_unique<mydaw::ChatCenter> (*projectState);
        mainWindow = std::make_unique<mydaw::MainWindow> (*audio, *projectState, *recentProjects);
        splash = nullptr;

        if (audio->startupError().isNotEmpty())
            mydaw::ProjectState::presentError (mydaw::trFormat ("The audio settings could not be applied: %@", { audio->startupError() }));

        // After an abnormal end its report comes first, then this file.
        const auto arguments = parseCommandLine (commandLine);
        projectState->reportAbnormalEndOrOpen (projectFileIn (arguments),
                                               arguments.contains ("--wait-for-pid") && ! arguments.contains ("--after-hang"));

        mydaw::UpdateChecker::checkAtLaunchIfDue (mainWindow->getContentComponent());
    }

    void shutdown() override
    {
        if (scanChild)
            return;
        // First: the user has decided about saving, so a plug-in that crashes
        // while it is released is nothing to report at the next launch.
        if (projectState != nullptr)
            projectState->endSession();
        // No more commands and no Claude Code, then the views, then the rest.
        if (controlCenter != nullptr)
            controlCenter->shutdown();
        if (chatCenter != nullptr)
            chatCenter->shutdown();
        if (projectState != nullptr && ! projectState->endExportForQuit())
        {
            // A plug-in hangs in the export's thread, which uses the engine:
            // nothing of it can be taken down any more. The process ends with it.
            audio->manager().closeAudioDevice();
            settings->saveNow();
            mydaw::ProcessUtils::exitNow();
        }
        mainWindow = nullptr;
        chatCenter = nullptr;
        controlCenter = nullptr;
        projectState = nullptr;   // stops the engine
        mydaw::TrackStreamer::instance().shutdown();
        mydaw::WaveformCache::instance().shutdown();
        recentProjects = nullptr;
        audio = nullptr;
        if (settings != nullptr)
            settings->saveNow();
        settings = nullptr;
       #if ! JUCE_DEBUG
        // As the Mac version (applicationWillTerminate): plug-ins keep threads
        // of their own that can outlive their instances, and tearing down the
        // statics those threads still use crashes the quit now and then.
        // Everything MyDAW must write is written by now.
        mydaw::ProcessUtils::exitNow();
       #endif
    }

    void systemRequestedQuit() override
    {
        if (projectState == nullptr)
        {
            quit();
            return;
        }
        if (quitQuestionShown)
            return;
        quitQuestionShown = true;
        askToQuitOnceMouseReleased();
    }

    /** A double-click on the title-bar icon closes the window while the button
        is still down, and its release never reaches MyDAW: the question then
        took the next mouse move for a drag and followed the cursor. It waits
        for the release, and reading the buttons from the system clears that
        stale state. */
    void askToQuitOnceMouseReleased()
    {
        // Nor while an edit waits for stretched recordings: saved then, it
        // would be half done.
        if (juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown()
            || mydaw::ClipStretcher::isRunning())
        {
            juce::Timer::callAfterDelay (20, [this] { askToQuitOnceMouseReleased(); });
            return;
        }
        if (projectState == nullptr)
        {
            quitQuestionShown = false;
            return;
        }
        projectState->confirmQuit ([this] (bool proceed)
        {
            quitQuestionShown = false;
            if (proceed)
                quit();
        });
    }

    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        if (mainWindow == nullptr)
            return;
        if (mydaw::ClipStretcher::isRunning())   // the edit that waits for it must not see another project
        {
            juce::Timer::callAfterDelay (100, [this, commandLine] { anotherInstanceStarted (commandLine); });
            return;
        }
        mainWindow->toFront (true);
        const auto file = projectFileIn (parseCommandLine (commandLine));
        if (file != juce::File())
            projectState->openProjectFile (file);
    }

private:
    std::unique_ptr<mydaw::MyDAWLookAndFeel> lookAndFeel;   // outlives every window
    std::unique_ptr<mydaw::AppSettings> settings;
    std::unique_ptr<mydaw::AudioDeviceService> audio;
    std::unique_ptr<mydaw::RecentProjects> recentProjects;
    std::unique_ptr<mydaw::ProjectState> projectState;
    std::unique_ptr<mydaw::MainWindow> mainWindow;
    std::unique_ptr<mydaw::control::ControlCenter> controlCenter;
    std::unique_ptr<mydaw::ChatCenter> chatCenter;
    bool quitQuestionShown = false;
    bool scanChild = false;
};

START_JUCE_APPLICATION (MyDAWApplication)
