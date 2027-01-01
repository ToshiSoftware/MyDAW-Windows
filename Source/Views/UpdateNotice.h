// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Notices over the main window: the launch-time "new version" one (UpdateChecker), in place of the Mac
// version's sheet on the main window: a panel laid over the top centre of the
// main window, not modal, so the rest of MyDAW, quitting included, keeps
// working while it is up. A modal alert raised while MyDAW was behind another
// app sat unseen and blocked everything on the Mac (2026-12-19).

#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>

namespace mydaw
{
class UpdateNotice : public juce::Component,
                     private juce::ComponentListener
{
public:
    /** Adds the panel to parent (on top) and keeps it centred at its top. The
        panel deletes itself when a button closes it or parent goes away.
        onDownload / onReleaseNotes run on their buttons; Download Page and
        Later close the panel, Release Notes keeps it. */
    static void show (juce::Component& parent, const juce::String& title, const juce::String& message,
                      std::function<void()> onDownload, std::function<void()> onReleaseNotes);

    /** The same with only an OK button. */
    static void show (juce::Component& parent, const juce::String& title, const juce::String& message);

    ~UpdateNotice() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    UpdateNotice (juce::Component& parent, const juce::String& title, const juce::String& message,
                  std::function<void()> onDownload, std::function<void()> onReleaseNotes);

    void place();
    void close();
    void componentMovedOrResized (juce::Component&, bool wasMoved, bool wasResized) override;
    void componentBeingDeleted (juce::Component&) override;

    juce::Component* parentComponent;
    juce::String title, message;
    juce::TextButton downloadButton, notesButton, laterButton;
    std::function<void()> onDownload, onReleaseNotes;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (UpdateNotice)
};
} // namespace mydaw
