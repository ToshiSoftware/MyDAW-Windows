// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "SessionRecord.h"
#include "AutosaveFiles.h"
#include "ProjectDocument.h"
#include "SafeFile.h"
#include "../Platform/ProcessUtils.h"
#include "../Platform/UnicodeText.h"

#include <algorithm>
#include <set>

namespace mydaw
{
namespace
{
constexpr const char* activityNames[] = { "opening", "stopped", "playing", "recording" };

std::optional<ProjectDocument> documentIn (const juce::File& file)
{
    if (! file.existsAsFile())
        return std::nullopt;
    juce::StringArray errors;
    return ProjectDocument::fromJSON (file.loadFileAsString(), errors);
}

/** A file's name as compared on Windows, whatever separators its path has. */
juce::String nameKey (const juce::String& path)
{
    return UnicodeText::precomposed (path.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false)).toLowerCase();
}
} // namespace

//==============================================================================
juce::String SessionRecord::toJSON() const
{
    auto* o = new juce::DynamicObject();
    const juce::var result (o);
    o->setProperty ("processID", processID);
    // As text: a number this large does not survive every JSON reader.
    o->setProperty ("processStart", juce::String (processStart));
    o->setProperty ("projectPath", projectFile.getFullPathName());
    o->setProperty ("openedAt", openedAt.toMilliseconds());
    o->setProperty ("activity", activityNames[(int) activity]);
    if (recoveredFrom.has_value())
        o->setProperty ("recoveredFrom", recoveredFrom->getFullPathName());
    return juce::JSON::toString (result);
}

std::optional<SessionRecord> SessionRecord::fromJSON (const juce::String& text)
{
    const auto root = juce::JSON::parse (text);
    const auto path = root.getProperty ("projectPath", {}).toString();
    if (! juce::File::isAbsolutePath (path))
        return std::nullopt;
    SessionRecord r;
    r.processID = (juce::int64) root.getProperty ("processID", 0);
    r.processStart = root.getProperty ("processStart", {}).toString().getLargeIntValue();
    r.projectFile = juce::File (path);
    r.openedAt = juce::Time ((juce::int64) root.getProperty ("openedAt", 0));
    const auto name = root.getProperty ("activity", {}).toString();
    for (int i = 0; i < (int) std::size (activityNames); ++i)
        if (name == activityNames[i])
            r.activity = (Activity) i;
    const auto autosavePath = root.getProperty ("recoveredFrom", {}).toString();
    if (juce::File::isAbsolutePath (autosavePath))
        r.recoveredFrom = juce::File (autosavePath);
    return r;
}

//==============================================================================
juce::File SessionLog::defaultFolder()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
        .getChildFile ("MyDAW").getChildFile ("Sessions");
}

SessionLog::SessionLog (juce::File recordsFolder)
    : folder (std::move (recordsFolder)),
      file (folder.getChildFile (juce::String ((juce::int64) ProcessUtils::currentProcessId()) + ".json"))
{
}

void SessionLog::begin (const juce::File& projectFile, SessionRecord::Activity activity,
                        std::optional<juce::File> recoveredFrom)
{
    SessionRecord r;
    r.processID = (juce::int64) ProcessUtils::currentProcessId();
    r.processStart = ProcessUtils::runningProcessStartTime (ProcessUtils::currentProcessId());
    r.projectFile = projectFile;
    r.openedAt = juce::Time::getCurrentTime();
    r.activity = activity;
    r.recoveredFrom = std::move (recoveredFrom);
    current = std::move (r);
    write();
}

void SessionLog::setActivity (SessionRecord::Activity activity)
{
    if (! current.has_value() || current->activity == activity)
        return;
    current->activity = activity;
    write();
}

void SessionLog::setProject (const juce::File& projectFile)
{
    if (! current.has_value() || current->projectFile == projectFile)
        return;
    current->projectFile = projectFile;
    write();
}

void SessionLog::end()
{
    if (! current.has_value())
        return;
    current.reset();
    file.deleteFile();
}

void SessionLog::write()
{
    if (! folder.createDirectory() || ! SafeFile::replaceWithText (file, current->toJSON()))
        juce::Logger::writeToLog ("Session not recorded: " + file.getFullPathName());
}

std::vector<std::pair<juce::File, SessionRecord>> SessionLog::abandoned() const
{
    std::vector<std::pair<juce::File, SessionRecord>> result;
    if (! folder.isDirectory())
        return result;
    for (const auto& left : folder.findChildFiles (juce::File::findFiles, false, "*.json"))
        if (auto r = SessionRecord::fromJSON (left.loadFileAsString()))
            if (r->processStart == 0
                || ProcessUtils::runningProcessStartTime ((unsigned long) r->processID) != r->processStart)
                result.emplace_back (left, std::move (*r));
    return result;
}

std::optional<SessionRecord> SessionLog::abandonedRecord() const
{
    std::optional<SessionRecord> newest;
    for (auto& [left, r] : abandoned())
        if (! newest.has_value() || r.openedAt > newest->openedAt)
            newest = r;
    return newest;
}

void SessionLog::removeAbandoned()
{
    for (auto& [left, r] : abandoned())
        if (! (current.has_value() && left == file))
            left.deleteFile();
}

//==============================================================================
juce::Array<juce::File> RecoveryPlan::defaultCrashReportFolders()
{
    juce::Array<juce::File> result;
   #if JUCE_WINDOWS
    const auto local = juce::File::getSpecialLocation (juce::File::windowsLocalAppData);
    result.add (local.getChildFile ("CrashDumps"));   // only when the user has turned local dumps on
    for (const auto& base : { local, juce::File::getSpecialLocation (juce::File::commonApplicationDataDirectory) })
        for (const auto* name : { "ReportArchive", "ReportQueue" })
            result.add (base.getChildFile ("Microsoft").getChildFile ("Windows").getChildFile ("WER").getChildFile (name));
   #endif
    return result;
}

RecoveryPlan::RecoveryPlan (const SessionRecord& left, const juce::Array<juce::File>& crashReportFolders)
    : record (left)
{
    const auto projectFolder = record.projectFile.getParentDirectory();
    std::vector<ProjectDocument> documents;

    // Older autosaves belong to work the user has since saved or dropped,
    // except the one this session was opened with.
    const auto files = AutosaveFiles::files (record.projectName(), projectFolder);
    for (int i = files.size(); --i >= 0;)
    {
        const auto date = AutosaveFiles::dateOf (files[i]);
        const bool isOfSession = date.has_value() && *date >= record.openedAt - juce::RelativeTime (1.0);
        if (! isOfSession && ! (record.recoveredFrom.has_value() && files[i] == *record.recoveredFrom))
            continue;
        if (auto document = documentIn (files[i]))
        {
            autosave = Autosave { files[i], date.value_or (files[i].getLastModificationTime()) };
            documents.push_back (std::move (*document));
            break;
        }
        hasUnreadableAutosave = true;
    }
    if (record.projectFile.existsAsFile())
        savedAt = record.projectFile.getLastModificationTime();
    if (auto document = documentIn (record.projectFile))
        documents.push_back (std::move (*document));

    std::set<juce::String> used;
    for (const auto& document : documents)
        for (const auto& track : document.tracks)
            for (const auto& clip : track.clips)
                for (const auto& path : clip.filePaths())
                    used.insert (nameKey (path));
    const auto since = autosave.has_value() ? autosave->date : record.openedAt;
    const auto recordings = projectFolder.getChildFile ("Recordings");
    if (recordings.isDirectory())
        for (const auto& recording : recordings.findChildFiles (juce::File::findFiles, false, "*.wav"))
            if (recording.getCreationTime() >= since && used.count (nameKey (recording.getFileName())) == 0)
                unusedRecordings.add (recording.getFileName());
    unusedRecordings.sortNatural();

    juce::Time newest = record.openedAt;
    for (const auto& reports : crashReportFolders)
        if (reports.isDirectory())
            for (const auto& report : reports.findChildFiles (juce::File::findFilesAndDirectories, false, "*MyDAW.exe*"))
                if (report.getLastModificationTime() >= newest)
                {
                    newest = report.getLastModificationTime();
                    crashReport = report;
                }
}

std::vector<RecoveryPlan::Choice> RecoveryPlan::choices() const
{
    std::vector<Choice> result;
    if (autosave.has_value())
        result.push_back (Choice::restore);
    if (savedAt.has_value())
        result.push_back (Choice::openSaved);
    result.push_back (Choice::dontOpen);
    return result;
}

RecoveryPlan::Choice RecoveryPlan::defaultChoice() const
{
    if (failedWhileRestoring())
        return Choice::dontOpen;
    if (! autosave.has_value())
        return savedAt.has_value() ? Choice::openSaved : Choice::dontOpen;
    // File names hold whole seconds: one of the same second is not older.
    if (savedAt.has_value() && *savedAt >= autosave->date + juce::RelativeTime (1.0))
        return Choice::openSaved;
    return Choice::restore;
}
} // namespace mydaw
