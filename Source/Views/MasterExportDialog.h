// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// File > Export Master Mix… (MasterExportDialog in MainDAWView.swift): file
// name, folder, format and range; the progress of the capture and the
// conversion while it runs.

#pragma once

#include "../Models/ProjectState.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class MasterExportDialog : public juce::Component
{
public:
    static void show (juce::Component* parent, ProjectState& state);

    explicit MasterExportDialog (ProjectState& state);
    ~MasterExportDialog() override;

    void resized() override;
    void paint (juce::Graphics& g) override;

private:
    ProjectState& projectState;
    const bool mp3Available;

    /** One line, shortened in the middle when too long (truncationMode(.middle)). */
    struct PathLabel : public juce::Component, public juce::SettableTooltipClient
    {
        juce::String path;
        void paint (juce::Graphics& g) override;
    };

    juce::TextEditor nameEditor, startEditor, endEditor;
    PathLabel folderLabel;
    juce::TextButton changeFolderButton, cancelButton, exportButton;
    juce::ComboBox renderingBox, formatBox, rateBox, bitDepthBox, modeBox, bitrateBox, qualityBox;
    double progressValue = 0.0;
    juce::ProgressBar progressBar { progressValue };

    struct Caption
    {
        juce::String text;
        juce::Rectangle<int> bounds;
        int style = 0;   // 0 label, 1 title, 2 note, 3 divider, 4 error, 5 success, 6 extension
    };
    std::vector<Caption> captions;

    void refresh();
    void fillChoices();
    void settingsChanged();
    void startExport();
    void close();
    class Window;
    bool closing = false;      // Cancel was pressed: closes once the export has ended
    void cancelOrClose();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MasterExportDialog)
};
} // namespace mydaw
