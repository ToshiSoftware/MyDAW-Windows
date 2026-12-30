// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "LaneSetupDialog.h"
#include "Theme.h"
#include "../Models/Localization.h"

namespace mydaw
{
using namespace Theme;

std::set<NoteEditing::Lane> LaneSetupDialog::LaneList::selected() const
{
    std::set<Lane> result;
    const auto rows = box.getSelectedRows();
    for (int i = 0; i < (int) lanes.size(); ++i)
        if (rows.contains (i))
            result.insert (lanes[(size_t) i]);
    return result;
}

void LaneSetupDialog::LaneList::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool isSelected)
{
    if (row < 0 || row >= (int) lanes.size())
        return;
    if (isSelected)
        g.fillAll (juce::Colour (0xff0a5fc4));
    const auto lane = lanes[(size_t) row];
    g.setColour (white (isSelected ? 0.8 : 0.55));
    g.setFont (monoFont (11.0f));
    g.drawText (NoteEditing::controlNumberText (lane), 8, 0, 52, height, juce::Justification::centredLeft, false);
    g.setColour (white (0.92));
    g.setFont (font (12.0f));
    const auto mark = dialog.controller.usedLanes().count (lane) > 0 ? juce::String::fromUTF8 ("\xef\xbc\x8a") : juce::String();
    g.drawText (mark + PianoRollController::laneTitle (lane), 64, 0, width - 70, height, juce::Justification::centredLeft, true);
}

void LaneSetupDialog::LaneList::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    if (! box.isRowSelected (row))
        box.selectRow (row);
    onMove();
}

LaneSetupDialog::LaneSetupDialog (PianoRollController& c) : controller (c)
{
    for (auto* list : { &shown, &hidden })
    {
        list->box.setModel (list);
        list->box.setRowHeight (24);
        list->box.setMultipleSelectionEnabled (true);
        list->box.setColour (juce::ListBox::backgroundColourId, lanesBackground);
        list->box.setColour (juce::ListBox::outlineColourId, white (0.2));
        list->box.setOutlineThickness (1);
        list->onSelectionChanged = [this] { updateButtons(); };
        addAndMakeVisible (list->box);
    }
    shown.onMove = [this] { remove(); };
    hidden.onMove = [this] { add(); };

    search.setFont (font (12.0f));
    search.setTextToShowWhenEmpty (tr ("Search"), white (0.4));
    search.setColour (juce::TextEditor::backgroundColourId, white (0.08));
    search.setColour (juce::TextEditor::outlineColourId, white (0.2));
    search.onTextChange = [this] { refresh(); };
    // Escape empties the field first, then closes the dialog.
    search.onEscapeKey = [this]
    {
        if (search.isEmpty())
            closeButton.onClick();
        else
            search.setText ({});
    };
    addAndMakeVisible (search);

    addButton.setButtonText (tr ("<< Add"));
    addButton.onClick = [this] { add(); };
    removeButton.setButtonText (tr ("Remove >>"));
    removeButton.onClick = [this] { remove(); };
    defaultsButton.setButtonText (tr ("Restore Defaults"));
    defaultsButton.onClick = [this]
    {
        controller.setShownLanes (NoteEditing::defaultLanes());
        refresh();
    };
    closeButton.setButtonText (tr ("Close"));
    closeButton.addShortcut (juce::KeyPress (juce::KeyPress::returnKey));
    closeButton.onClick = [this]
    {
        if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
            window->exitModalState (0);
    };
    for (auto* b : { &addButton, &removeButton, &defaultsButton, &closeButton })
        addAndMakeVisible (*b);
    setSize (760, 540);
    refresh();
}

LaneSetupDialog::~LaneSetupDialog()
{
    for (auto* list : { &shown, &hidden })
        list->box.setModel (nullptr);
}

void LaneSetupDialog::refresh()
{
    const auto text = search.getText().trim();
    shown.lanes.clear();
    hidden.lanes.clear();
    for (const auto lane : NoteEditing::allLanes())
    {
        if (controller.shownLanes().count (lane) > 0)
        {
            if (lane != Lane::velocity)
                shown.lanes.push_back (lane);
        }
        // By name or number.
        else if (text.isEmpty() || PianoRollController::laneTitle (lane).containsIgnoreCase (text)
                 || NoteEditing::controlNumberText (lane).containsIgnoreCase (text))
            hidden.lanes.push_back (lane);
    }
    for (auto* list : { &shown, &hidden })
    {
        list->box.deselectAllRows();
        list->box.updateContent();
        list->box.repaint();
    }
    updateButtons();
}

void LaneSetupDialog::updateButtons()
{
    addButton.setEnabled (hidden.box.getNumSelectedRows() > 0);
    removeButton.setEnabled (shown.box.getNumSelectedRows() > 0);
}

void LaneSetupDialog::add()
{
    auto lanes = hidden.selected();
    if (lanes.empty())
        return;
    lanes.insert (controller.shownLanes().begin(), controller.shownLanes().end());
    controller.setShownLanes (std::move (lanes));
    refresh();
}

void LaneSetupDialog::remove()
{
    const auto removed = shown.selected();
    if (removed.empty())
        return;
    std::set<Lane> lanes;
    for (const auto lane : controller.shownLanes())
        if (removed.count (lane) == 0)
            lanes.insert (lane);
    controller.setShownLanes (std::move (lanes));
    refresh();
}

void LaneSetupDialog::paint (juce::Graphics& g)
{
    g.fillAll (windowBackground);
    g.setColour (white (0.92));
    g.setFont (font (12.0f, true));
    g.drawText (tr ("Always Shown"), shownTitle, juce::Justification::centredLeft, false);
    g.drawText (tr ("Can Be Added"), hiddenTitle, juce::Justification::centredLeft, false);
    g.setColour (white (0.6));
    g.setFont (font (11.0f));
    g.drawFittedText (tr ("Double-click a control to move it. Removing a control does not delete its data. ＊ This track has data for it, so its tab is shown even when not chosen."),
                      note, juce::Justification::topLeft, 3, 1.0f);
}

void LaneSetupDialog::resized()
{
    auto area = getLocalBounds().reduced (16);
    auto buttons = area.removeFromBottom (28);
    defaultsButton.setBounds (buttons.removeFromLeft (150));
    closeButton.setBounds (buttons.removeFromRight (100));
    area.removeFromBottom (10);
    note = area.removeFromBottom (44);
    area.removeFromBottom (8);

    const int listWidth = (area.getWidth() - 120) / 2;
    auto left = area.removeFromLeft (listWidth);
    auto right = area.removeFromRight (listWidth);
    shownTitle = left.removeFromTop (22);
    shown.box.setBounds (left);
    search.setBounds (right.removeFromTop (26));
    right.removeFromTop (6);
    hiddenTitle = right.removeFromTop (22);
    hidden.box.setBounds (right);
    auto middle = area.reduced (10, 0).withTrimmedTop (60);
    addButton.setBounds (middle.removeFromTop (28));
    middle.removeFromTop (10);
    removeButton.setBounds (middle.removeFromTop (28));
}

void LaneSetupDialog::show (juce::Component* parent, PianoRollController& controller)
{
    controller.refreshUsedLanes();
    juce::DialogWindow::LaunchOptions options;
    options.content.setOwned (new LaneSetupDialog (controller));
    options.dialogTitle = tr ("Controls Under the Piano Roll");
    options.dialogBackgroundColour = windowBackground;
    options.componentToCentreAround = parent;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.escapeKeyTriggersCloseButton = true;
    options.launchAsync();
}
} // namespace mydaw
