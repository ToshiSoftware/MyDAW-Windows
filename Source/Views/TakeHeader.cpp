// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "TakeHeader.h"
#include "TrackHeader.h"
#include "../Audio/AudioEngine.h"
#include "../Models/Localization.h"

namespace mydaw
{
using namespace Theme;

namespace
{
constexpr int colourBarWidth = 6;
}

TakeHeader::TakeHeader (ProjectState& state, const juce::String& takeID) : projectState (state), id (takeID)
{
    armButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        if (auto* t = take())
            TrackHeader::paintRecordFace (g, r, t->isRecordArmed, t->isRecordArmed && projectState.engine().isRecording());
    };
    armButton.onClick = [this] { projectState.toggleTakeRecordArm (id); };
    armButton.setTooltip (tr ("Record into This Take"));

    soloButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        if (auto* t = take())
            TrackHeader::paintToggleFace (g, r, "S", t->isSoloed, false, yellow);
    };
    soloButton.onClick = [this] { projectState.toggleTakeSolo (id); };
    soloButton.setTooltip (tr ("Play This Take Instead of the Track"));

    copyButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool canCopy = copyButton.isEnabled();
        g.setColour (white (canCopy ? 0.2 : 0.08));
        g.fillRoundedRectangle (r, 3.0f);
        // An arrow up.
        const auto c = r.getCentre();
        juce::Path arrow;
        arrow.startNewSubPath (c.x, c.y + 4.0f);
        arrow.lineTo (c.x, c.y - 4.0f);
        arrow.startNewSubPath (c.x - 3.5f, c.y - 0.5f);
        arrow.lineTo (c.x, c.y - 4.0f);
        arrow.lineTo (c.x + 3.5f, c.y - 0.5f);
        g.setColour (white (canCopy ? 0.9 : 0.25));
        g.strokePath (arrow, juce::PathStrokeType (1.6f));
    };
    copyButton.onClick = [this] { projectState.copySelectedRangeToTrack (id); };
    copyButton.setTooltip (tr ("Copy the Selected Range to the Track"));

    deleteButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { icon (g, Icons::close, r, white (deleteButton.isEnabled() ? 0.4 : 0.15), 8.0f); };
    deleteButton.onClick = [this] { projectState.confirmDeleteTake (id); };
    deleteButton.setTooltip (tr ("Delete Take"));

    for (auto* b : { &armButton, &soloButton, &copyButton, &deleteButton })
        addAndMakeVisible (*b);
    refresh();
}

const TrackDocument* TakeHeader::take() const
{
    return const_cast<ProjectState&> (projectState).track (id);
}

juce::String TakeHeader::title() const
{
    auto* t = take();
    return t != nullptr ? "TAKE " + t->name : juce::String();
}

void TakeHeader::refresh()
{
    auto* t = take();
    if (t == nullptr)
        return;
    const bool locked = projectState.isRecordingLocked();
    armButton.setEnabled (! locked);
    armButton.setAlpha (locked && ! t->isRecordArmed ? 0.5f : 1.0f);
    copyButton.setEnabled (projectState.canCopyToTrack (id));
    deleteButton.setEnabled (projectState.canDeleteTake (id));
    resized();
    repaint();
}

void TakeHeader::blink()
{
    if (auto* t = take(); t != nullptr && t->isRecordArmed)
        armButton.repaint();
}

void TakeHeader::paint (juce::Graphics& g)
{
    auto* t = take();
    if (t == nullptr)
        return;
    const bool selected = projectState.document().selectedTrackId == id;

    // Tinted red while armed, as a track's header.
    g.fillAll (t->isRecordArmed ? (selected ? rgb (0.30, 0.15, 0.17) : rgb (0.24, 0.11, 0.12))
                                : (selected ? rgb (0.18, 0.20, 0.24) : rgb (0.11, 0.12, 0.14)));
    g.setColour (white (0.08));
    g.drawRect (getLocalBounds(), 1);
    g.setColour (colour (t->color).withMultipliedAlpha (0.6f));
    g.fillRect (0, 0, colourBarWidth, getHeight());

    if (! groupMarkBounds.isEmpty())
        GroupMark::paint (g, groupMarkBounds);
    if (selected)
    {
        g.setColour (juce::Colours::white);
        g.fillRoundedRectangle (nameBounds.expanded (4, 0).withSizeKeepingCentre (nameBounds.getWidth() + 8, 16).toFloat(), 3.0f);
    }
    centredText (g, title(), nameBounds.toFloat(), selected ? juce::Colours::black : juce::Colours::white, font (12.0f));

    g.setColour (juce::Colour::greyLevel (0.29f));
    g.fillRect (0, getHeight() - 4, getWidth(), 4);
}

void TakeHeader::resized()
{
    // One line of 20, 3 below the top.
    auto row = getLocalBounds().withTrimmedLeft (colourBarWidth).reduced (8, 0).withTrimmedTop (3).withHeight (20);
    deleteButton.setBounds (row.removeFromRight (12).withSizeKeepingCentre (12, 16));
    groupMarkBounds = {};
    if (projectState.groupFolderOf (id) != nullptr)
    {
        groupMarkBounds = row.removeFromLeft (GroupMark::size);
        row.removeFromLeft (GroupMark::gap);
    }
    nameBounds = row.removeFromLeft ((int) std::ceil (juce::GlyphArrangement::getStringWidth (font (12.0f), title())));
    row.removeFromLeft (6);
    for (auto* b : { &armButton, &soloButton })
    {
        b->setBounds (row.removeFromLeft (22));
        row.removeFromLeft (6);
    }
    copyButton.setBounds (row.removeFromLeft (20).withSizeKeepingCentre (20, 18));
}

void TakeHeader::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
    {
        projectState.selectTrack (id);
        if (hooks.onContextMenu)
            hooks.onContextMenu();
        return;
    }
    if (isResizeHandle (e.getPosition()))
    {
        if (auto* t = take())
            resizeStartHeight = std::max (t->trackHeight, ProjectState::minimumRowHeight / std::max (projectState.document().trackHeightScale, 0.01));
        return;
    }
    projectState.selectTrack (id);
}

void TakeHeader::mouseDrag (const juce::MouseEvent& e)
{
    if (! resizeStartHeight.has_value())
        return;
    // As a track's header.
    const double scale = std::max (projectState.document().trackHeightScale, 0.01);
    projectState.setTrackHeight (id, *resizeStartHeight + e.getDistanceFromDragStartY() / scale);
}

void TakeHeader::mouseUp (const juce::MouseEvent&)
{
    resizeStartHeight.reset();
}

void TakeHeader::mouseMove (const juce::MouseEvent& e)
{
    const bool resize = isResizeHandle (e.getPosition());
    setMouseCursor (resize ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    setTooltip (resize ? tr ("Resize track height") : juce::String());
}
} // namespace mydaw
