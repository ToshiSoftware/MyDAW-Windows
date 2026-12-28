// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The header of a take (TakeHeaderView.swift), below its track and indented
// like a track in a folder: colour, number, R, S, copy (up arrow) and delete
// button in one line, so all of it shows at the smallest row height. What a
// take has no control for is its track's.

#pragma once

#include "../Models/ProjectState.h"
#include "FolderHeader.h"
#include "Theme.h"

namespace mydaw
{
class TakeHeader : public juce::Component, public juce::SettableTooltipClient
{
public:
    TakeHeader (ProjectState& state, const juce::String& takeID);

    const juce::String& takeID() const { return id; }
    RowHeaderHooks hooks;   // the context menu; a take is not dragged on its own

    /** Reads the take again. */
    void refresh();
    /** Repaints what blinks (R while armed and standing by). */
    void blink();

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

private:
    ProjectState& projectState;
    const juce::String id;
    Theme::FlatButton armButton, soloButton, copyButton, deleteButton;
    std::optional<double> resizeStartHeight;
    juce::Rectangle<int> nameBounds, groupMarkBounds;   // the mark: empty outside a group folder

    const TrackDocument* take() const;
    juce::String title() const;
    bool isResizeHandle (juce::Point<int> p) const { return p.y >= getHeight() - 4; }

    JUCE_DECLARE_NON_COPYABLE (TakeHeader)
};
} // namespace mydaw
