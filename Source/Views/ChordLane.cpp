// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ChordLane.h"
#include "../Models/ClipEditing.h"
#include "../Models/Localization.h"
#include "Theme.h"

namespace mydaw
{
using namespace Theme;

namespace
{
constexpr float edgeWidth = 6.0f;
} // namespace

const juce::Colour ChordLane::boxColour = rgb (0.62, 0.45, 0.95);

ChordLane::ChordLane (ProjectState& state, std::unique_ptr<Host> h) : projectState (state), host (std::move (h))
{
    setRepaintsOnMouseActivity (false);
    setTooltip (tr ("Chord track: double-click the lane to add a chord, double-click a chord to type its name."));
    juce::Desktop::getInstance().addGlobalMouseListener (&globalListener);
}

ChordLane::~ChordLane()
{
    juce::Desktop::getInstance().removeGlobalMouseListener (&globalListener);
}

// Geometry -------------------------------------------------------------------------

juce::Rectangle<float> ChordLane::laneArea() const
{
    return getLocalBounds().toFloat().withTrimmedLeft (headerWidth());
}

float ChordLane::xOfBeat (double beat) const
{
    return headerWidth() + drawable (host->xOfBeat (beat));
}

double ChordLane::beatAtX (float x) const
{
    return host->beatAtX ((double) (x - headerWidth()));
}

juce::Rectangle<float> ChordLane::rectOf (const ChordEvent& chord) const
{
    const float x0 = xOfBeat (chord.startBeat), x1 = xOfBeat (chord.endBeat());
    return { x0, 2.0f, std::max (1.0f, x1 - x0), (float) getHeight() - 5.0f };
}

const ChordEvent* ChordLane::chordAt (juce::Point<float> p) const
{
    const auto& track = projectState.chordTrack();
    if (! track.has_value() || ! laneArea().contains (p))
        return nullptr;
    for (const auto& c : track->chords)
        if (rectOf (c).expanded (1.0f, 2.0f).contains (p))
            return &c;
    return nullptr;
}

ChordLane::DragMode ChordLane::dragModeFor (const ChordEvent& chord, juce::Point<float> p) const
{
    const auto box = rectOf (chord);
    const float edge = std::min (edgeWidth, box.getWidth() / 3.0f);
    if (p.x <= box.getX() + edge)
        return DragMode::resizeStart;
    if (p.x >= box.getRight() - edge)
        return DragMode::resizeEnd;
    return DragMode::move;
}

// Drawing --------------------------------------------------------------------------

void ChordLane::paint (juce::Graphics& g)
{
    const float height = (float) getHeight();

    // Header.
    const auto header = getLocalBounds().withWidth (host->headerWidth());
    g.setColour (rgb (0.15, 0.16, 0.18));
    g.fillRect (header);
    if (host->isOverPianoRoll())
    {
        g.setColour (white (0.85));
        g.setFont (font (9.0f, true));
        g.drawText (tr ("CHORD"), header, juce::Justification::centred);
    }
    else
    {
        g.setColour (boxColour);
        g.setFont (font (10.0f, true));
        g.drawText (juce::String::charToString ((juce::juce_wchar) 0x266B), header.withTrimmedLeft (10).withWidth (14), juce::Justification::centred);
        g.setColour (white (0.85));
        g.setFont (font (11.0f, true));
        g.drawText (tr ("CHORD"), header.withTrimmedLeft (30), juce::Justification::centredLeft);
    }

    // Lane.
    const auto lane = laneArea();
    juce::Graphics::ScopedSaveState saved (g);
    g.reduceClipRegion (lane.getSmallestIntegerContainer());
    g.setColour (rgb (0.10, 0.10, 0.13));
    g.fillRect (lane);

    // Bar lines.
    g.setColour (white (0.08));
    const auto& map = projectState.tempoMap();
    const auto ticksPerBeat = (double) MIDITiming::ticksPerBeat;
    for (auto bar = map.barAtTick ((juce::int64) (std::max (0.0, beatAtX (lane.getX())) * ticksPerBeat));; bar = map.bar (bar.index + 1))
    {
        const float x = xOfBeat ((double) bar.startTick / ticksPerBeat);
        if (x > lane.getRight())
            break;
        if (x >= lane.getX())
            g.fillRect (x, 0.0f, 1.0f, height);
    }

    if (const auto& track = projectState.chordTrack())
    {
        const auto& selected = projectState.selectedChordIDs();
        for (const auto& chord : track->chords)
        {
            const auto box = rectOf (chord);
            if (box.getRight() < lane.getX() || box.getX() > lane.getRight())
                continue;
            const bool isSelected = selected.count (chord.id) > 0;
            g.setColour (boxColour.withAlpha (isSelected ? 0.85f : 0.55f));
            g.fillRoundedRectangle (box, 3.0f);
            g.setColour (isSelected ? juce::Colours::white : boxColour.brighter (0.3f));
            g.drawRoundedRectangle (box, 3.0f, isSelected ? 1.5f : 1.0f);

            if (chord.id == editingID || chord.name.isEmpty() || box.getWidth() <= 8.0f)
                continue;
            const auto f = font (12.0f, true);
            const float textWidth = juce::GlyphArrangement::getStringWidth (f, chord.name);
            juce::Graphics::ScopedSaveState clip (g);
            g.reduceClipRegion (box.reduced (3.0f, 0.0f).getSmallestIntegerContainer());
            // Kept in view while the start of a long chord is scrolled off.
            const float textX = std::max (box.getX() + 5.0f, std::min (lane.getX() + 5.0f, box.getRight() - textWidth - 5.0f));
            g.setColour (juce::Colours::white);
            g.setFont (f);
            g.drawText (chord.name, juce::Rectangle<float> (textX, box.getY(), textWidth + 2.0f, box.getHeight()),
                        juce::Justification::centredLeft, false);
        }
    }

    // The playhead.
    const float x = headerWidth() + drawable (host->playheadX());
    g.setColour (host->playheadColour());
    if (host->isOverPianoRoll())
        g.fillRect (x, 0.0f, 1.0f, height);
    else
        g.fillRect (x - 1.0f, 0.0f, 2.0f, height);
    lastPlayheadX = x;

    // Bottom line.
    g.setColour (white (0.18));
    g.fillRect (0.0f, height - 1.0f, (float) getWidth(), 1.0f);
}

void ChordLane::resized()
{
    projectChanged();
}

void ChordLane::projectChanged()
{
    if (nameField != nullptr)
    {
        if (pendingChord.has_value())
            nameField->setBounds (fieldBounds (*pendingChord));
        else if (const auto& track = projectState.chordTrack())
            if (auto* chord = ChordTrack::find (track->chords, editingID))
                nameField->setBounds (fieldBounds (*chord));
    }
    repaint();
}

// Mouse ----------------------------------------------------------------------------

void ChordLane::mouseMove (const juce::MouseEvent& e)
{
    auto hoverCursor = juce::MouseCursor::NormalCursor;
    if (auto* chord = chordAt (e.position); chord != nullptr && dragModeFor (*chord, e.position) != DragMode::move)
        hoverCursor = juce::MouseCursor::LeftRightResizeCursor;
    setMouseCursor (hoverCursor);
}

void ChordLane::mouseDown (const juce::MouseEvent& e)
{
    if (nameField != nullptr)
        commitName();
    if (e.position.x < headerWidth())
    {
        if (e.mods.isPopupMenu())
        {
            juce::PopupMenu menu;
            menu.addItem (tr ("Hide Chord Track"), [safe = juce::Component::SafePointer<ChordLane> (this)] { if (safe != nullptr) safe->host->hide(); });
            menu.showMenuAsync ({});
        }
        return;
    }
    if (e.mods.isPopupMenu())
    {
        showMenu (e.position);
        return;
    }
    if (e.getNumberOfClicks() >= 2)
        return;   // mouseDoubleClick
    const auto* hit = chordAt (e.position);
    if (hit == nullptr)
    {
        projectState.clearChordSelection();
        return;
    }
    // Delete and the other edit keys then mean the chords, not clips.
    projectState.clearSelection();
    auto selection = projectState.selectedChordIDs();
    if (e.mods.isShiftDown() || e.mods.isCtrlDown())
    {
        if (selection.count (hit->id) > 0)
            selection.erase (hit->id);
        else
            selection.insert (hit->id);
        projectState.setChordSelection (selection);
        return;
    }
    if (selection.count (hit->id) == 0 || selection.size() > 1)
        projectState.setChordSelection ({ hit->id });
    drag = Drag { dragModeFor (*hit, e.position), *hit, e.position.x, false };
}

void ChordLane::mouseDrag (const juce::MouseEvent& e)
{
    if (! drag.has_value() || ! projectState.chordTrack().has_value())
        return;
    const float dx = e.position.x - drag->startX;
    if (! drag->changed && std::abs (dx) < 2.0f)
        return;
    if (! drag->changed)
    {
        drag->changed = true;
        projectState.beginClipEdit();
    }
    const auto& original = drag->original;
    // The dragged edge follows the pointer, whatever the tempo there.
    const auto movedBeat = [&] (double beat) { return projectState.snappedChordBeat (beatAtX (xOfBeat (beat) + dx)); };
    const auto [gapStart, gapEnd] = ChordTrack::gap (projectState.chordTrack()->chords,
                                                     original.startBeat + original.lengthBeats / 2.0, original.id);
    const double minimum = std::min (projectState.chordMinimumLength (original.startBeat), original.lengthBeats);
    auto chord = original;
    switch (drag->mode)
    {
        case DragMode::move:
        {
            double start = movedBeat (original.startBeat);
            start = std::min (std::max (start, gapStart), gapEnd - original.lengthBeats);
            chord.startBeat = std::max (0.0, start);
            break;
        }
        case DragMode::resizeStart:
        {
            double start = movedBeat (original.startBeat);
            start = std::min (std::max (start, gapStart), original.endBeat() - minimum);
            chord.startBeat = std::max (0.0, start);
            chord.lengthBeats = original.endBeat() - chord.startBeat;
            break;
        }
        case DragMode::resizeEnd:
        {
            double end = movedBeat (original.endBeat());
            end = std::max (std::min (end, gapEnd), original.startBeat + minimum);
            chord.lengthBeats = end - original.startBeat;
            break;
        }
    }
    projectState.setChord (chord);
}

void ChordLane::mouseUp (const juce::MouseEvent&)
{
    if (drag.has_value() && drag->changed)
        projectState.endClipEdit (false);
    drag.reset();
}

void ChordLane::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.position.x < headerWidth() || e.mods.isPopupMenu())
        return;
    if (auto* hit = chordAt (e.position))
        startEditing (hit->id);
    else
        startNewChord (beatAtX (e.position.x));
}

void ChordLane::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    if (! host->wheel (e, wheel))
        juce::Component::mouseWheelMove (e, wheel);
}

void ChordLane::globalMouseDown (const juce::MouseEvent& e)
{
    // A click anywhere else drops the chord selection, so Delete then acts on clips again.
    if (e.eventComponent == nullptr || e.eventComponent == this || isParentOf (e.eventComponent))
        return;
    if (getTopLevelComponent() != e.eventComponent->getTopLevelComponent())
        return;
    // The other chord row shows the same chords.
    if (dynamic_cast<ChordLane*> (e.eventComponent) == nullptr && e.eventComponent->findParentComponentOfClass<ChordLane>() == nullptr)
        projectState.clearChordSelection();
    if (nameField != nullptr)
        commitName();
}

void ChordLane::showMenu (juce::Point<float> p)
{
    juce::PopupMenu menu;
    auto* s = &projectState;
    juce::Component::SafePointer<ChordLane> safe (this);
    if (auto* hit = chordAt (p))
    {
        if (projectState.selectedChordIDs().count (hit->id) == 0)
        {
            projectState.clearSelection();
            projectState.setChordSelection ({ hit->id });
        }
        const auto id = hit->id;
        menu.addItem (tr ("Edit Chord Name"), [safe, id] { if (safe != nullptr) safe->startEditing (id); });
        const auto ids = projectState.selectedChordIDs();
        menu.addItem (tr ("Delete Chord"), [s, ids] { s->deleteChords (ids); });
    }
    else
    {
        const double beat = beatAtX (p.x);
        menu.addItem (tr ("Add Chord"), projectState.chordSlot (beat).has_value(), false,
                      [safe, beat] { if (safe != nullptr) safe->startNewChord (beat); });
    }
    menu.addSeparator();
    menu.addItem (tr ("Hide Chord Track"), [safe] { if (safe != nullptr) safe->host->hide(); });
    menu.showMenuAsync ({});
}

// Name editing ---------------------------------------------------------------------

void ChordLane::startNewChord (double beat)
{
    const auto slot = projectState.chordSlot (beat);
    if (! slot.has_value())
        return;
    ChordEvent chord;
    chord.id = ClipEdit::newID();
    chord.startBeat = slot->first;
    chord.lengthBeats = slot->second;
    pendingChord = chord;
    editingID.clear();
    projectState.clearChordSelection();
    projectState.clearSelection();
    showField (chord);
}

void ChordLane::startEditing (const juce::String& id)
{
    const auto& track = projectState.chordTrack();
    if (! track.has_value())
        return;
    auto* chord = ChordTrack::find (track->chords, id);
    if (chord == nullptr)
        return;
    pendingChord.reset();
    editingID = id;
    showField (*chord);
}

juce::Rectangle<int> ChordLane::fieldBounds (const ChordEvent& chord) const
{
    const auto box = rectOf (chord);
    return juce::Rectangle<float> (box.getX() + 2.0f, box.getY() + 1.0f, std::max (60.0f, box.getWidth() - 4.0f), box.getHeight() - 2.0f)
        .getSmallestIntegerContainer();
}

void ChordLane::showField (const ChordEvent& chord)
{
    removeField();
    nameField = std::make_unique<juce::TextEditor>();
    nameField->setFont (font (12.0f, true));
    nameField->setText (chord.name, false);
    nameField->setTextToShowWhenEmpty (juce::String::fromUTF8 ("C, Am7, G/B…"), white (0.35));
    nameField->setColour (juce::TextEditor::backgroundColourId, rgb (0.1, 0.1, 0.1));
    nameField->setColour (juce::TextEditor::textColourId, juce::Colours::white);
    nameField->setColour (juce::TextEditor::outlineColourId, white (0.4));
    nameField->setColour (juce::TextEditor::focusedOutlineColourId, white (0.6));
    nameField->setIndents (3, 1);
    nameField->setTabKeyUsedAsCharacter (false);
    nameField->addListener (this);
    addAndMakeVisible (*nameField);
    nameField->setBounds (fieldBounds (chord));
    nameField->selectAll();
    nameField->grabKeyboardFocus();
    repaint();
}

void ChordLane::removeField()
{
    if (nameField == nullptr)
        return;
    auto field = std::move (nameField);
    field->removeListener (this);
    removeChildComponent (field.get());
}

void ChordLane::textEditorFocusLost (juce::TextEditor&)
{
    // Tab (moves the focus on) and a click elsewhere confirm.
    juce::Component::SafePointer<ChordLane> safe (this);
    juce::MessageManager::callAsync ([safe] { if (safe != nullptr && safe->nameField != nullptr) safe->commitName(); });
}

void ChordLane::commitName()
{
    if (nameField == nullptr)
        return;
    const auto name = nameField->getText().trim();
    removeField();
    if (pendingChord.has_value())
    {
        const auto pending = *pendingChord;
        pendingChord.reset();
        // Nothing typed: no chord.
        if (name.isNotEmpty())
            if (auto created = projectState.addChord (pending.startBeat, name))
                projectState.setChordSelection ({ created->id });
        repaint();
        return;
    }
    const auto id = editingID;
    editingID.clear();
    // An empty name keeps the old one.
    if (id.isNotEmpty() && name.isNotEmpty())
        projectState.renameChord (id, name);
    repaint();
}

void ChordLane::cancelName()
{
    removeField();
    pendingChord.reset();
    editingID.clear();
    repaint();
}
} // namespace mydaw
