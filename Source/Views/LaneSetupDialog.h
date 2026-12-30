// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The dialog of the piano roll's three-line tab (LaneSetupView in
// PianoRollView.swift): which controls have a tab over the lane under the
// notes, the shown ones left and the others right. Changes apply at once. The
// velocity always has its tab and is not listed.

#pragma once

#include "../Models/PianoRollController.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
class LaneSetupDialog : public juce::Component
{
public:
    static void show (juce::Component* parent, PianoRollController& controller);

    explicit LaneSetupDialog (PianoRollController& controller);
    ~LaneSetupDialog() override;

    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    using Lane = NoteEditing::Lane;

    struct LaneList : juce::ListBoxModel
    {
        explicit LaneList (LaneSetupDialog& d) : dialog (d) {}
        LaneSetupDialog& dialog;
        std::vector<Lane> lanes;
        juce::ListBox box;
        std::function<void()> onMove, onSelectionChanged;

        std::set<Lane> selected() const;
        int getNumRows() override { return (int) lanes.size(); }
        void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected) override;
        void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
        void selectedRowsChanged (int) override { onSelectionChanged(); }
        void returnKeyPressed (int) override { onMove(); }
    };

    PianoRollController& controller;
    LaneList shown { *this }, hidden { *this };
    juce::TextEditor search;
    juce::TextButton addButton, removeButton, defaultsButton, closeButton;
    juce::Rectangle<int> shownTitle, hiddenTitle, note;

    void refresh();
    void updateButtons();
    void add();
    void remove();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LaneSetupDialog)
};
} // namespace mydaw
