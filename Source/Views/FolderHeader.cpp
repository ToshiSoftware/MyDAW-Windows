// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "FolderHeader.h"
#include "ColourPalette.h"
#include "../Models/Localization.h"

namespace mydaw
{
using namespace Theme;

namespace
{
constexpr int colourBarWidth = 6, toggleWidth = 18;   // ArrangerLayout.folderIndent

void toggleFace (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title, bool isOn, juce::Colour c)
{
    g.setColour (isOn ? c : white (0.08));
    g.fillRoundedRectangle (r, 3.0f);
    centredText (g, title, r, isOn ? juce::Colours::black : c.withAlpha (0.7f), font (11.0f, true));
}
} // namespace

FolderHeader::FolderHeader (ProjectState& state, const juce::String& folderID) : projectState (state), id (folderID)
{
    openButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        auto* f = folder();
        if (f == nullptr)
            return;
        // ▼ open, ▶ closed.
        const auto c = r.getCentre();
        juce::Path p;
        if (f->isOpen)
            p.addTriangle (c.x - 4.0f, c.y - 2.5f, c.x + 4.0f, c.y - 2.5f, c.x, c.y + 3.5f);
        else
            p.addTriangle (c.x - 2.5f, c.y - 4.0f, c.x - 2.5f, c.y + 4.0f, c.x + 3.5f, c.y);
        g.setColour (white (0.75));
        g.fillPath (p);
    };
    openButton.onClick = [this] { projectState.toggleFolderOpen (id); };

    groupButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        if (auto* f = folder())
            toggleFace (g, r, "G", f->isGroup, GroupMark::colour);
    };
    groupButton.onClick = [this] { projectState.confirmToggleGroup (id); };

    muteButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        if (auto* f = folder())
            toggleFace (g, r, "M", f->isMuted, cyan);
    };
    muteButton.onClick = [this] { projectState.toggleFolderMute (id); };
    muteButton.setTooltip (tr ("Mute every track in the folder"));

    soloButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        if (auto* f = folder())
            toggleFace (g, r, "S", f->isSoloed, yellow);
    };
    soloButton.onClick = [this] { projectState.toggleFolderSolo (id); };
    soloButton.setTooltip (tr ("Solo every track in the folder"));

    deleteButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { icon (g, Icons::close, r, white (0.4), 8.0f); };
    deleteButton.onClick = [this] { projectState.confirmDeleteFolder (id); };
    deleteButton.setTooltip (tr ("Delete Folder (its tracks stay)"));

    for (auto* b : { &openButton, &groupButton, &muteButton, &soloButton, &deleteButton })
        addAndMakeVisible (*b);

    nameEditor.setFont (font (13.0f, true));
    nameEditor.setColour (juce::TextEditor::backgroundColourId, black (0.3));
    nameEditor.setColour (juce::TextEditor::textColourId, juce::Colours::white);
    nameEditor.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    nameEditor.onReturnKey = [this] { finishRename (true); };
    nameEditor.onEscapeKey = [this] { finishRename (false); };
    nameEditor.onFocusLost = [this] { finishRename (true); };
    addChildComponent (nameEditor);

    refresh();
}

const TrackFolderDocument* FolderHeader::folder() const
{
    return projectState.folder (id);
}

void FolderHeader::refresh()
{
    auto* f = folder();
    if (f == nullptr)
        return;
    // M and S do nothing on an empty folder.
    const bool isEmpty = projectState.trackIDsIn (id).empty();
    for (auto* b : { &muteButton, &soloButton })
    {
        b->setEnabled (! isEmpty);
        b->setAlpha (isEmpty ? 0.4f : 1.0f);
    }
    const bool canChange = projectState.canChangeTakes();
    groupButton.setEnabled (canChange);
    groupButton.setAlpha (canChange || f->isGroup ? 1.0f : 0.4f);
    groupButton.setTooltip (f->isGroup ? tr ("Group (On): the audio tracks in the folder are edited together")
                                       : tr ("Group: edit the audio tracks in the folder together"));
    openButton.setTooltip (f->isOpen ? tr ("Close Folder") : tr ("Open Folder"));
    resized();
    repaint();
}

void FolderHeader::paint (juce::Graphics& g)
{
    auto* f = folder();
    if (f == nullptr)
        return;
    const auto c = colour (f->color);
    g.fillAll (rgb (0.15, 0.16, 0.19));
    g.fillAll (c.withAlpha (0.10f));
    g.setColour (white (0.08));
    g.drawRect (getLocalBounds(), 1);
    g.setColour (c);
    g.fillRect (colourBarBounds);

    icon (g, Icons::folder, iconBounds.toFloat(), c, 11.0f);
    if (! nameEditor.isVisible())
    {
        g.setColour (juce::Colours::white);
        g.setFont (font (13.0f, true));
        g.drawText (f->name, nameBounds, juce::Justification::centredLeft, true);
    }
}

void FolderHeader::resized()
{
    auto area = getLocalBounds();
    colourBarBounds = area.removeFromLeft (colourBarWidth);
    openButton.setBounds (area.removeFromLeft (toggleWidth).withSizeKeepingCentre (toggleWidth, 20));
    area.removeFromRight (8);
    deleteButton.setBounds (area.removeFromRight (14).withSizeKeepingCentre (14, 18));
    area.removeFromRight (2 + 5);
    soloButton.setBounds (area.removeFromRight (22).withSizeKeepingCentre (22, 20));
    area.removeFromRight (5);
    muteButton.setBounds (area.removeFromRight (22).withSizeKeepingCentre (22, 20));
    area.removeFromRight (5);
    groupButton.setBounds (area.removeFromRight (22).withSizeKeepingCentre (22, 20));
    area.removeFromRight (4);
    iconBounds = area.removeFromLeft (14);
    area.removeFromLeft (5);
    nameBounds = area;
    nameEditor.setBounds (area.withSizeKeepingCentre (area.getWidth(), 18));
}

void FolderHeader::mouseDown (const juce::MouseEvent& e)
{
    reordering = false;
    if (e.mods.isPopupMenu())
    {
        if (hooks.onContextMenu)
            hooks.onContextMenu();
        return;
    }
}

void FolderHeader::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    if (! reordering && e.getDistanceFromDragStart() < 4)
        return;
    reordering = true;
    if (hooks.onReorderDrag)
        hooks.onReorderDrag (e);
}

void FolderHeader::mouseUp (const juce::MouseEvent& e)
{
    if (reordering)
    {
        reordering = false;
        if (hooks.onReorderEnd)
            hooks.onReorderEnd (e);
        return;
    }
    if (e.mods.isPopupMenu())
        return;
    if (colourBarBounds.expanded (2, 0).contains (e.getPosition()))
        if (auto* f = folder())
            ColourPalette::show (localAreaToGlobal (colourBarBounds), f->color,
                                 [weak = juce::WeakReference<ProjectState> (&projectState), folderID = id] (ColorDocument c)
                                 {
                                     if (auto* s = weak.get())
                                         s->setFolderColor (folderID, c);
                                 });
}

void FolderHeader::mouseMove (const juce::MouseEvent& e)
{
    setTooltip (colourBarBounds.expanded (2, 0).contains (e.getPosition()) ? tr ("Change folder color") : juce::String());
}

void FolderHeader::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! nameBounds.contains (e.getPosition()))
        return;
    if (auto* f = folder())
    {
        nameEditor.setText (f->name, juce::dontSendNotification);
        nameEditor.setVisible (true);
        nameEditor.grabKeyboardFocus();
        nameEditor.selectAll();
        repaint();
    }
}

void FolderHeader::finishRename (bool commit)
{
    if (! nameEditor.isVisible())
        return;
    nameEditor.setVisible (false);
    if (commit)
        projectState.renameFolder (id, nameEditor.getText());
    repaint();
}
} // namespace mydaw
