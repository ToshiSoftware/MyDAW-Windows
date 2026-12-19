// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "UpdateChecker.h"
#include "../AppInfo.h"
#include "AppSettings.h"
#include "Localization.h"
#include "../Views/UpdateNotice.h"

#include <atomic>
#include <thread>

namespace mydaw::UpdateChecker
{
namespace
{
constexpr const char* latestReleaseApi = "https://api.github.com/repos/ToshiSoftware/MyDAW-Windows/releases/latest";
constexpr const char* releasesPage = "https://github.com/ToshiSoftware/MyDAW-Windows/releases";
constexpr const char* releaseNotesJapanese = "https://github.com/ToshiSoftware/MyDAW-Windows/blob/main/ReleaseNotes_jp.md";
constexpr const char* releaseNotesEnglish = "https://github.com/ToshiSoftware/MyDAW-Windows/blob/main/ReleaseNotes_en.md";
constexpr const char* testVersionArgument = "-UpdateCheckTestVersion";
constexpr juce::int64 checkIntervalMs = 24 * 60 * 60 * 1000;
constexpr int launchDelayMs = 5000;      // lets the start screen and the plug-in scan come up first
constexpr int retryMs = 2000;

std::atomic<bool> checking { false };

struct Release
{
    bool ok = false;
    juce::String tag, pageUrl, error;
};

juce::String testVersion()
{
    const auto arguments = juce::JUCEApplication::getCommandLineParameterArray();
    const auto index = arguments.indexOf (testVersionArgument, true);
    if (index >= 0 && index + 1 < arguments.size())
        return arguments[index + 1].unquoted();
    return AppSettings::get().properties().getValue (AppSettings::updateCheckTestVersionKey);
}

juce::String currentVersion()
{
    const auto test = testVersion();
    return test.isNotEmpty() ? test : juce::String (AppInfo::version);
}

juce::String withoutV (const juce::String& version)
{
    return version.startsWithChar ('v') ? version.substring (1) : version;
}

/** Runs on a worker thread. */
Release fetchLatestRelease (const juce::String& userAgent)
{
    Release release;
    int status = 0;
    const auto options = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                             .withExtraHeaders ("Accept: application/vnd.github+json\r\nUser-Agent: " + userAgent)
                             .withConnectionTimeoutMs (15000)
                             .withStatusCode (&status);
    auto stream = juce::URL (latestReleaseApi).createInputStream (options);
    if (stream == nullptr)
    {
        release.error = "No connection";
        return release;
    }
    const auto text = stream->readEntireStreamAsString();
    if (status != 200)
    {
        release.error = "HTTP " + juce::String (status);
        return release;
    }
    const auto json = juce::JSON::parse (text);
    release.tag = json.getProperty ("tag_name", {}).toString();
    release.pageUrl = json.getProperty ("html_url", {}).toString();
    release.ok = release.tag.isNotEmpty();
    if (! release.ok)
        release.error = "Unexpected reply";
    if (release.pageUrl.isEmpty())
        release.pageUrl = releasesPage;
    return release;
}

/** Fetches on a worker thread and calls done on the message thread, unless
    a check is already running. */
void fetchThen (std::function<void (const Release&)> done)
{
    if (checking.exchange (true))
        return;
    const auto userAgent = "MyDAW-Windows/" + currentVersion();
    std::thread ([userAgent, done]
    {
        auto release = fetchLatestRelease (userAgent);
        juce::MessageManager::callAsync ([release, done]
        {
            checking = false;
            done (release);
        });
    }).detach();
}

void openUrl (const juce::String& url)
{
    juce::URL (url).launchInDefaultBrowser();
}

juce::MessageBoxOptions baseOptions (juce::Component* parent)
{
    auto options = juce::MessageBoxOptions().withTitle ("MyDAW");
    if (parent != nullptr)
        options = options.withAssociatedComponent (parent);
    return options;
}

juce::String releaseNotesUrl()
{
    return Localization::current() == AppLanguage::japanese ? releaseNotesJapanese : releaseNotesEnglish;
}

juce::String newVersionMessage (const Release& release)
{
    return trFormat ("Latest version: %@\nYour version: %@", { withoutV (release.tag), currentVersion() })
         + "\n\n"
         + tr ("Download the installer (Setup.exe) from the release page and run it. It replaces your MyDAW with the new version; your projects and settings are kept.");
}

/** The menu command's notice: an alert, as the user has just asked. */
void showNewVersion (juce::Component::SafePointer<juce::Component> parent, Release release)
{
    const auto message = newVersionMessage (release);
    const auto options = baseOptions (parent.getComponent())
                             .withIconType (juce::MessageBoxIconType::InfoIcon)
                             .withTitle (tr ("A new version of MyDAW is available."))
                             .withMessage (message)
                             .withButton (tr ("Open Download Page"))
                             .withButton (tr ("Release Notes"))
                             .withButton (tr ("Later"));
    juce::AlertWindow::showAsync (options, [parent, release] (int result)
    {
        // Buttons: 1 = first, 2 = second, 0 = last.
        if (result == 1)
        {
            openUrl (release.pageUrl);
        }
        else if (result == 2)
        {
            // Keep the notice up, so the download page can still be opened after reading.
            openUrl (releaseNotesUrl());
            showNewVersion (parent, release);
        }
    });
}

void showResult (juce::Component::SafePointer<juce::Component> parent, const Release& release)
{
    if (isNewer (release.tag, currentVersion()))
    {
        showNewVersion (parent, release);
        return;
    }
    const auto options = baseOptions (parent.getComponent())
                             .withIconType (juce::MessageBoxIconType::InfoIcon)
                             .withTitle (tr ("You are using the latest version."))
                             .withMessage (trFormat ("MyDAW %@ is the latest version.", { currentVersion() }))
                             .withButton (tr ("OK"));
    juce::AlertWindow::showAsync (options, nullptr);
}

void showFailure (juce::Component::SafePointer<juce::Component> parent, const Release& release)
{
    const auto options = baseOptions (parent.getComponent())
                             .withIconType (juce::MessageBoxIconType::WarningIcon)
                             .withTitle (tr ("Could not check for updates."))
                             .withMessage (tr ("Check your internet connection and try again, or look at the release page.")
                                           + "\n\n" + release.error)
                             .withButton (tr ("OK"))
                             .withButton (tr ("Open Release Page"));
    juce::AlertWindow::showAsync (options, [] (int result)
    {
        if (result == 0)   // the last button
            openUrl (releasesPage);
    });
}

void recordCheck()
{
    AppSettings::get().properties().setValue (AppSettings::updateCheckLastDateKey, juce::Time::currentTimeMillis());
}

/** The launch notice, once MyDAW is the foreground app and no dialog is up,
    so it is seen and does not land on top of something else. */
void showLaunchNoticeWhenReady (juce::Component::SafePointer<juce::Component> parent, Release release)
{
    if (parent == nullptr)
        return;
    if (! juce::Process::isForegroundProcess() || juce::Component::getCurrentlyModalComponent() != nullptr)
    {
        juce::Timer::callAfterDelay (retryMs, [parent, release] { showLaunchNoticeWhenReady (parent, release); });
        return;
    }
    UpdateNotice::show (*parent, tr ("A new version of MyDAW is available."), newVersionMessage (release),
                        [release] { openUrl (release.pageUrl); },
                        [] { openUrl (releaseNotesUrl()); });
}

/** "4.1.20261218.2156" → release {4, 1} and build "20261218.2156". */
void splitVersion (const juce::String& version, juce::Array<int>& releaseParts, juce::String& build)
{
    auto pieces = juce::StringArray::fromTokens (withoutV (version.trim()), ".", "");
    pieces.removeEmptyStrings();
    const int n = pieces.size();
    if (n >= 3 && pieces[n - 2].length() == 8 && pieces[n - 1].length() == 4
        && pieces[n - 2].containsOnly ("0123456789") && pieces[n - 1].containsOnly ("0123456789"))
    {
        build = pieces[n - 2] + "." + pieces[n - 1];   // fixed width: compares as text
        pieces.removeRange (n - 2, 2);
    }
    for (const auto& piece : pieces)
    {
        if (! piece.containsOnly ("0123456789"))
            break;
        releaseParts.add (piece.getIntValue());
    }
}
} // namespace

bool isNewer (const juce::String& latest, const juce::String& current)
{
    juce::Array<int> a, b;
    juce::String buildA, buildB;
    splitVersion (latest, a, buildA);
    splitVersion (current, b, buildB);
    if (a.isEmpty())
        return false;
    for (int i = 0; i < juce::jmax (a.size(), b.size()); ++i)
    {
        const int x = i < a.size() ? a[i] : 0;
        const int y = i < b.size() ? b[i] : 0;
        if (x != y)
            return x > y;
    }
    return buildA.compare (buildB) > 0;
}

void checkForUpdates (juce::Component* parentComponent)
{
    juce::Component::SafePointer<juce::Component> parent (parentComponent);
    fetchThen ([parent] (const Release& release)
    {
        if (! release.ok)
        {
            showFailure (parent, release);
            return;
        }
        recordCheck();
        showResult (parent, release);
    });
}

void checkAtLaunchIfDue (juce::Component* parentComponent)
{
    if (testVersion().isEmpty())
    {
        const auto last = AppSettings::get().properties().getValue (AppSettings::updateCheckLastDateKey).getLargeIntValue();
        if (last > 0 && juce::Time::currentTimeMillis() - last < checkIntervalMs)
            return;
    }
    juce::Component::SafePointer<juce::Component> parent (parentComponent);
    juce::Timer::callAfterDelay (launchDelayMs, [parent]
    {
        fetchThen ([parent] (const Release& release)
        {
            // A failed check (offline) is tried again at the next launch.
            if (! release.ok)
                return;
            recordCheck();
            if (isNewer (release.tag, currentVersion()))
                showLaunchNoticeWhenReady (parent, release);
        });
    });
}
} // namespace mydaw::UpdateChecker
