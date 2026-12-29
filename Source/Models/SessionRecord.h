// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// What MyDAW notes on disk while a project is open and takes away when it
// quits normally (SessionRecord.swift in the Mac version). A record left
// without its process tells the next launch that MyDAW ended abnormally: a
// crash, a forced quit, a power failure, or Windows shut down without an
// answer to the quit question.

#pragma once

#include <juce_core/juce_core.h>

#include <optional>
#include <vector>

namespace mydaw
{
struct SessionRecord
{
    enum class Activity { opening, stopped, playing, recording };

    juce::int64 processID = 0;
    /** Tells the process from a later one that was given the same ID. */
    juce::int64 processStart = 0;
    juce::File projectFile;
    juce::Time openedAt;
    Activity activity = Activity::stopped;
    /** The autosave the project was opened with. */
    std::optional<juce::File> recoveredFrom;

    juce::String projectName() const { return projectFile.getFileNameWithoutExtension(); }

    juce::String toJSON() const;
    static std::optional<SessionRecord> fromJSON (const juce::String& text);
};

/** Keeps this process's record, in a file of its own: when MyDAW restarts
    itself, two processes run for a moment. */
class SessionLog
{
public:
    explicit SessionLog (juce::File folder = defaultFolder());

    static juce::File defaultFolder();   // %APPDATA%\MyDAW\Sessions

    const std::optional<SessionRecord>& record() const { return current; }

    void begin (const juce::File& projectFile, SessionRecord::Activity activity,
                std::optional<juce::File> recoveredFrom = std::nullopt);
    void setActivity (SessionRecord::Activity activity);
    /** Save As continues the session under the new name. */
    void setProject (const juce::File& projectFile);
    /** The normal end: nothing to report at the next launch. */
    void end();

    /** The newest record whose process has gone. */
    std::optional<SessionRecord> abandonedRecord() const;
    /** Once the user has answered the report. */
    void removeAbandoned();

private:
    juce::File folder, file;
    std::optional<SessionRecord> current;

    void write();
    std::vector<std::pair<juce::File, SessionRecord>> abandoned() const;
};

/** What can be done after an abnormal end, found from the record and the files. */
struct RecoveryPlan
{
    enum class Choice { restore, openSaved, dontOpen };

    struct Autosave { juce::File file; juce::Time date; };

    /** crashReportFolders: where Windows leaves its reports about crashed programs. */
    RecoveryPlan (const SessionRecord& record, const juce::Array<juce::File>& crashReportFolders);
    static juce::Array<juce::File> defaultCrashReportFolders();

    SessionRecord record;
    /** The newest readable autosave of that session, if any. */
    std::optional<Autosave> autosave;
    /** There were newer autosaves that could not be read. */
    bool hasUnreadableAutosave = false;
    /** When the project file was last saved; nullopt when it is gone. */
    std::optional<juce::Time> savedAt;
    /** Recordings made since then that no clip uses. */
    juce::StringArray unusedRecordings;
    std::optional<juce::File> crashReport;

    /** MyDAW ended again while it opened a restored project. */
    bool failedWhileRestoring() const
    {
        return record.activity == SessionRecord::Activity::opening && record.recoveredFrom.has_value();
    }
    std::vector<Choice> choices() const;
    Choice defaultChoice() const;
};
} // namespace mydaw
