// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// A folder's row in the track list (FolderHeaderView.swift): colour bar (click
// for the palette), open / close, folder icon and name (double-click to
// rename), G (group), M / S for every track inside, and delete (its tracks stay). Its
// height is fixed. Clicking it does not make it the current track; dragging
// it (handled by the arranger) moves it with its tracks.

#pragma once

#include "../Models/ProjectState.h"
#include "Theme.h"

namespace mydaw
{
/** What a track or folder header hands to the arranger: drags that reorder
    the rows and the right-click menu. */
struct RowHeaderHooks
{
    std::function<void (const juce::MouseEvent&)> onReorderDrag;
    std::function<void (const juce::MouseEvent&)> onReorderEnd;
    std::function<void()> onContextMenu;
};

/** The square before the name of an audio track or a take in a group folder, in
    the colour of the folder's [G]. */
struct GroupMark
{
    static constexpr int size = 9, gap = 6;
    static inline const juce::Colour colour = Theme::green;
    static void paint (juce::Graphics& g, juce::Rectangle<int> bounds)
    {
        g.setColour (colour);
        g.fillRoundedRectangle (bounds.withSizeKeepingCentre (size, size).toFloat(), 2.0f);
    }
};

class FolderHeader : public juce::Component, public juce::SettableTooltipClient
{
public:
    FolderHeader (ProjectState& state, const juce::String& folderID);

    const juce::String& folderID() const { return id; }
    RowHeaderHooks hooks;

    void refresh();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    ProjectState& projectState;
    const juce::String id;
    Theme::FlatButton openButton, groupButton, muteButton, soloButton, deleteButton;
    juce::TextEditor nameEditor;
    juce::Rectangle<int> colourBarBounds, iconBounds, nameBounds;
    bool reordering = false;

    const TrackFolderDocument* folder() const;
    void finishRename (bool commit);

    JUCE_DECLARE_NON_COPYABLE (FolderHeader)
};
} // namespace mydaw
