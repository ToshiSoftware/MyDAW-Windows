// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "TrackHeader.h"
#include "ColourPalette.h"
#include "../Audio/AudioEngine.h"
#include "../Audio/PluginCatalog.h"
#include "../Models/Localization.h"
#include "../Models/VolumeAutomation.h"

namespace mydaw
{
using namespace Theme;

namespace
{
constexpr int colourBarWidth = 6;
constexpr int buttonSize = 22, buttonRowHeight = 20;

bool blinkLit() { return (juce::Time::currentTimeMillis() / 500) % 2 == 0; }

juce::Colour unarmedBackground (bool selected) { return selected ? rgb (0.18, 0.20, 0.24) : rgb (0.13, 0.14, 0.16); }
} // namespace

void TrackHeader::paintToggleFace (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title, bool isOn, bool heldByFolder,
                                   juce::Colour c)
{
    const bool lit = isOn || heldByFolder;
    g.setColour (heldByFolder ? juce::Colour::greyLevel (0.55f) : (isOn ? c : white (0.08)));
    g.fillRoundedRectangle (r, 3.0f);
    centredText (g, title, r, lit ? juce::Colours::black : c.withAlpha (0.7f), font (11.0f, true));
}

void TrackHeader::paintRecordFace (juce::Graphics& g, juce::Rectangle<float> r, bool armed, bool recording)
{
    const float redOpacity = armed && ! recording && ! blinkLit() ? 0.35f : 1.0f;
    g.setColour (armed ? red.withAlpha (redOpacity) : white (0.08));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (red.withAlpha (armed ? 1.0f : 0.4f));
    g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
    centredText (g, "R", r, armed ? juce::Colours::white : red.withAlpha (0.7f), font (11.0f, true));
}

void TrackHeader::paintUntintedBase (juce::Graphics& g, juce::Rectangle<float> r) const
{
    if (auto* t = track(); t != nullptr && t->isRecordArmed && t->kind == "audio")
    {
        g.setColour (unarmedBackground (projectState.document().selectedTrackId == id));
        g.fillRoundedRectangle (r, 3.0f);
    }
}

TrackHeader::TrackHeader (ProjectState& state, const juce::String& trackID) : projectState (state), id (trackID)
{
    modeButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        auto* t = track();
        if (t == nullptr)
            return;
        const bool locked = ! modeButton.isEnabled();
        paintUntintedBase (g, r);
        g.setColour (white (locked ? 0.06 : 0.15));
        g.fillRoundedRectangle (r, 3.0f);
        centredText (g, t->channelMode == "Mono" ? tr ("Mono") : tr ("Stereo"), r, white (locked ? 0.35 : 0.8), font (10.0f, true));
    };
    modeButton.onClick = [this] { showModeMenu(); };

    deleteButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { icon (g, Icons::close, r, white (0.4), 8.0f); };
    deleteButton.onClick = [this] { projectState.confirmDeleteTrack (id); };

    armButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        if (auto* t = track())
            paintRecordFace (g, r, t->isRecordArmed, t->isRecordArmed && projectState.engine().isRecording());
    };
    armButton.onClick = [this] { projectState.toggleRecordArm (id); };

    muteButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        if (auto* t = track())
            paintToggleFace (g, r, "M", t->isMuted, projectState.isMutedByFolder (*t), cyan);
    };
    muteButton.onClick = [this] { projectState.toggleMute (id); };

    soloButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        if (auto* t = track())
            paintToggleFace (g, r, "S", t->isSoloed, projectState.isSoloedByFolder (*t), yellow);
    };
    soloButton.onClick = [this] { projectState.toggleSolo (id); };

    monitorButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        auto* t = track();
        if (t == nullptr)
            return;
        const bool hearing = t->isInputMonitoring && t->isRecordArmed;
        g.setColour (hearing ? green : white (0.08));
        g.fillRoundedRectangle (r, 3.0f);
        if (t->isInputMonitoring)
        {
            g.setColour (green);
            g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
        }
        centredText (g, "I", r, hearing ? juce::Colours::black : green.withAlpha (t->isInputMonitoring ? 1.0f : 0.7f), font (11.0f, true));
    };
    monitorButton.onClick = [this] { projectState.toggleInputMonitoring (id); };

    // Volume Automation [A]: the blue line in this track's lane.
    automationButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        if (auto* t = track())
            paintToggleFace (g, r, "A", t->isVolumeAutomationEnabled, false, blueAutomation);
    };
    automationButton.onClick = [this] { projectState.toggleVolumeAutomation (id); };
    automationButton.setTooltip (tr ("Volume Automation"));

    inputButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        auto* t = track();
        if (t == nullptr)
            return;
        paintUntintedBase (g, r);
        g.setColour (white (0.08));
        g.fillRoundedRectangle (r, 3.0f);
        if (t->kind == "instrument")
        {
            const auto c = t->instrument.has_value() ? white (0.85) : white (0.4);
            icon (g, Icons::musicNote, r.withWidth (14.0f).translated (2.0f, 0.0f), c, 8.0f);
            g.setColour (c);
            g.setFont (font (9.0f));
            g.drawText (instrumentLabel(), r.withTrimmedLeft (16.0f).withTrimmedRight (3.0f), juce::Justification::centredLeft, true);
            return;
        }
        const auto name = ProjectState::inputName (*t);
        if (! projectState.engine().hasInput (*t))
        {
            // The audio device does not have this input.
            const juce::Colour missing (0xffff594d);
            icon (g, Icons::warning, r.withWidth (14.0f).translated (2.0f, 0.0f), missing, 9.0f);
            g.setColour (missing);
            g.setFont (font (9.0f, true));
            g.drawFittedText (name, r.withTrimmedLeft (16.0f).withTrimmedRight (3.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.7f);
            return;
        }
        const auto c = white (0.7);
        icon (g, Icons::microphone, r.withWidth (14.0f).translated (2.0f, 0.0f), c, 8.0f);
        g.setColour (c);
        g.setFont (font (9.0f));
        g.drawText (name, r.withTrimmedLeft (16.0f).withTrimmedRight (3.0f), juce::Justification::centredLeft, true);
    };
    inputButton.onClick = [this]
    {
        if (auto* t = track(); t != nullptr && t->kind == "instrument")
            projectState.openInstrumentUI (id);
        else
            showInputMenu();
    };
    instrumentMenuButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        g.setColour (white (0.08));
        g.fillRoundedRectangle (r, 3.0f);
        icon (g, Icons::chevronDown, r, white (0.7), 8.0f);
    };
    instrumentMenuButton.onClick = [this] { showInstrumentMenu(); };
    instrumentMenuButton.setTooltip (tr ("Choose Instrument"));

    takesShownButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        auto* t = track();
        if (t == nullptr)
            return;
        // Down while the takes are shown, right while they are hidden.
        const auto c = r.getCentre();
        juce::Path p;
        if (t->areTakesShown)
            p.addTriangle (c.x - 4.0f, c.y - 3.0f, c.x + 4.0f, c.y - 3.0f, c.x, c.y + 3.0f);
        else
            p.addTriangle (c.x - 3.0f, c.y - 4.0f, c.x + 3.0f, c.y, c.x - 3.0f, c.y + 4.0f);
        g.setColour (white (0.75));
        g.fillPath (p);
    };
    takesShownButton.onClick = [this] { projectState.toggleTakesShown (id); };
    takeModeButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool on = projectState.hasTakes (id);
        g.setColour (on ? orange : white (0.08));
        g.fillRoundedRectangle (r, 3.0f);
        centredText (g, "TAKE", r, on ? juce::Colours::black : white (0.5), font (10.0f, true));
    };
    takeModeButton.onClick = [this] { projectState.confirmTurnOnTakeMode (id); };
    addTakeButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        paintUntintedBase (g, r);
        g.setColour (white (0.12));
        g.fillRoundedRectangle (r, 3.0f);
        icon (g, Icons::add, r, white (0.8), 8.0f);
    };
    addTakeButton.onClick = [this] { projectState.addTake (id); };
    addTakeButton.setTooltip (tr ("Add Take"));

    for (auto* b : { &modeButton, &deleteButton, &armButton, &muteButton, &soloButton, &monitorButton, &automationButton, &inputButton,
                     &instrumentMenuButton, &takesShownButton, &takeModeButton, &addTakeButton })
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

const TrackDocument* TrackHeader::track() const
{
    return const_cast<ProjectState&> (projectState).track (id);
}

bool TrackHeader::showsControls() const
{
    auto* t = track();
    return t != nullptr && t->trackHeight * projectState.document().trackHeightScale >= ProjectState::controlsRowHeight - 0.5;
}

void TrackHeader::refresh()
{
    auto* t = track();
    if (t == nullptr)
        return;
    const bool locked = projectState.isRecordingLocked();
    modeButton.setEnabled (! (locked && t->isRecordArmed));
    deleteButton.setEnabled (! (locked && t->isRecordArmed));
    // A track in take mode records into its takes only.
    const bool takes = projectState.hasTakes (id);
    armButton.setEnabled (! locked && ! takes);
    armButton.setAlpha ((locked || takes) && ! t->isRecordArmed ? 0.5f : 1.0f);
    // Take mode cannot be turned off.
    takeModeButton.setEnabled (! takes);
    takeModeButton.setTooltip (takes ? tr ("Take Mode (On)") : tr ("Turn On Take Mode"));
    takesShownButton.setTooltip (t->areTakesShown ? tr ("Hide Takes") : tr ("Show Takes"));
    muteButton.setEnabled (! projectState.isMutedByFolder (*t));
    soloButton.setEnabled (! projectState.isSoloedByFolder (*t));
    const bool instrumentTrack = t->kind == "instrument";
    inputButton.setEnabled (instrumentTrack ? t->instrument.has_value() : ! (locked && t->isRecordArmed));
    inputButton.setTooltip (instrumentTrack ? tr ("Show Instrument") : juce::String());
    instrumentMenuButton.setEnabled (projectState.canChangeInstrument());

    armButton.setTooltip (takes ? tr ("Arm a take's R to record")
                                : (t->isRecordArmed ? tr ("Recording Mode (Armed)") : tr ("Playback Mode (Click to Arm Record)")));
    muteButton.setTooltip (projectState.isMutedByFolder (*t) ? tr ("Muted by the folder") : tr ("Mute Track"));
    soloButton.setTooltip (projectState.isSoloedByFolder (*t) ? tr ("Soloed by the folder") : tr ("Solo Track"));
    monitorButton.setTooltip (t->isInputMonitoring ? (t->isRecordArmed ? tr ("Input Monitoring (On)")
                                                                         : tr ("Input Monitoring (active when Record is armed)"))
                                                   : tr ("Input Monitoring (Off)"));
    readoutText = currentReadout();
    resized();
    repaint();
}

juce::String TrackHeader::currentReadout() const
{
    auto* t = track();
    if (t == nullptr || ! t->isVolumeAutomationEnabled)
        return "-- dB";
    return VolumeAutomationScale::text (VolumeAutomationScale::levelAt (projectState.currentTime(), t->volumeAutomation));
}

void TrackHeader::updateMeter (float level)
{
    // The automation gain at the playhead follows the transport.
    if (! readoutBounds.isEmpty())
        if (auto text = currentReadout(); text != readoutText)
        {
            readoutText = text;
            repaint (readoutBounds);
        }

    // Fast attack, exponential release (StereoPeak.falling, factor 0.82).
    float value = std::max (level, meterLevel * 0.82f);
    if (value < 1e-5f)
        value = 0.0f;
    if (value != meterLevel)
    {
        meterLevel = value;
        repaint (meterBounds);
    }
}

void TrackHeader::blink()
{
    if (auto* t = track(); t != nullptr && t->isRecordArmed)
        armButton.repaint();
}

void TrackHeader::paint (juce::Graphics& g)
{
    auto* t = track();
    if (t == nullptr)
        return;
    const bool selected = projectState.document().selectedTrackId == id;

    // An armed track (standing by to record) is tinted red.
    g.fillAll (t->isRecordArmed ? (selected ? rgb (0.30, 0.15, 0.17) : rgb (0.24, 0.11, 0.12))
                                : unarmedBackground (selected));
    g.setColour (white (0.08));
    g.drawRect (getLocalBounds(), 1);

    g.setColour (colour (t->color));
    g.fillRect (0, 0, colourBarWidth, getHeight());

    if (! groupMarkBounds.isEmpty())
        GroupMark::paint (g, groupMarkBounds);

    // Name: the current track's is shown reversed.
    if (! nameEditor.isVisible())
    {
        const auto f = font (13.0f, true);
        const int width = std::min (nameBounds.getWidth(), (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, t->name)) + 10);
        auto r = nameBounds.withWidth (width).translated (-4, 0);
        if (selected)
        {
            g.setColour (juce::Colours::white);
            g.fillRoundedRectangle (r.toFloat(), 3.0f);
        }
        g.setColour (selected ? juce::Colours::black : juce::Colours::white);
        g.setFont (f);
        g.drawText (t->name, r.reduced (4, 0), juce::Justification::centredLeft, true);
    }

    // Meter: "OUT" (or "REC IN") and the level above a green / yellow / red bar.
    if (showsControls() && ! meterBounds.isEmpty())
    {
        // In a low row the bar gets thinner, then the label goes: the bar never covers the label.
        const auto m = meterBounds.toFloat();
        const bool labelled = m.getHeight() >= 12.0f;
        const float barHeight = std::min (7.0f, labelled ? m.getHeight() - 9.0f : m.getHeight());
        const bool armed = t->isRecordArmed && t->kind == "audio";
        const float level = std::max (0.0f, meterLevel);
        const double db = level > 0.001f ? 20.0 * std::log10 (level) : -60.0;
        g.setFont (font (7.0f, true));
        g.setColour (armed ? red : white (0.4));
        if (labelled)
            g.drawText (armed ? "REC IN" : "OUT", m.withHeight (9.0f), juce::Justification::left);
        g.setColour (db >= -6.0 ? red : (db >= -12.0 ? yellow : green));
        // Segoe UI (not the monospaced face) has the infinity glyph and stays legible at this size.
        g.setFont (font (8.0f, true));
        if (labelled)
            g.drawText (level > 0.001f ? juce::String::formatted ("%+.0fdB", db) : juce::String::fromUTF8 ("-\xe2\x88\x9e" "dB"),
                        m.withHeight (9.0f).expanded (0.0f, 1.0f), juce::Justification::right, false);

        const auto bar = juce::Rectangle<float> (m.getX(), m.getBottom() - barHeight, m.getWidth(), barHeight);
        g.setColour (black (0.7));
        g.fillRoundedRectangle (bar, 2.0f);
        const float fraction = meterFraction (db);
        const float yellowStart = meterFraction (-12.0), redStart = meterFraction (-6.0);
        const struct { float start, end; juce::Colour c; } segments[] = {
            { 0.0f, yellowStart, green }, { yellowStart, redStart, yellow }, { redStart, 1.0f, red }
        };
        const float usable = bar.getWidth() - 2.0f;   // two 1 pt gaps
        float x = bar.getX();
        for (const auto& s : segments)
        {
            const float width = usable * (s.end - s.start);
            const float active = std::min (s.end - s.start, std::max (0.0f, fraction - s.start)) / (s.end - s.start);
            g.setColour (s.c.withAlpha (0.18f));
            g.fillRect (x, bar.getY(), width, bar.getHeight());
            if (active > 0.0f)
            {
                g.setColour (s.c);
                g.fillRect (x, bar.getY(), width * active, bar.getHeight());
            }
            x += width + 1.0f;
        }
    }

    // The automation gain at the playhead (VolumeAutomationReadout).
    if (showsControls() && ! readoutBounds.isEmpty())
    {
        const auto r = readoutBounds.toFloat();
        g.setColour (black (0.3));
        g.fillRoundedRectangle (r, 3.0f);
        // Segoe UI has the infinity glyph; the monospaced face may not.
        centredText (g, readoutText, r, t->isVolumeAutomationEnabled ? blueAutomation : white (0.3), font (9.0f, true));
    }

    // Resize handle (opaque, so a meter cut off at the bottom stays hidden).
    g.setColour (juce::Colour::greyLevel (0.29f));
    g.fillRect (0, getHeight() - 4, getWidth(), 4);
}

void TrackHeader::resized()
{
    auto* t = track();
    if (t == nullptr)
        return;
    auto area = getLocalBounds().withTrimmedLeft (colourBarWidth).reduced (8, 6);

    auto nameRow = area.removeFromTop (16);
    deleteButton.setBounds (nameRow.removeFromRight (12).withSizeKeepingCentre (12, 16));
    nameRow.removeFromRight (6);
    const int modeWidth = t->kind == "audio"
        ? juce::roundToInt (juce::GlyphArrangement::getStringWidth (font (10.0f, true), t->channelMode == "Mono" ? tr ("Mono") : tr ("Stereo"))) + 8
        : 0;
    modeButton.setVisible (t->kind == "audio");
    modeButton.setBounds (nameRow.removeFromRight (modeWidth).withSizeKeepingCentre (modeWidth, 16));
    // Take mode, before Mono / Stereo (an instrument track has no takes).
    const bool audio = t->kind == "audio", takes = audio && projectState.hasTakes (id);
    takesShownButton.setVisible (takes);
    takeModeButton.setVisible (audio);
    addTakeButton.setVisible (takes);
    if (audio)
    {
        nameRow.removeFromRight (6);
        if (takes)
        {
            addTakeButton.setBounds (nameRow.removeFromRight (16).withSizeKeepingCentre (16, 16));
            nameRow.removeFromRight (3);
        }
        const int takeWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font (10.0f, true), "TAKE")) + 8;
        takeModeButton.setBounds (nameRow.removeFromRight (takeWidth).withSizeKeepingCentre (takeWidth, 16));
        if (takes)
        {
            nameRow.removeFromRight (3);
            takesShownButton.setBounds (nameRow.removeFromRight (16).withSizeKeepingCentre (16, 16));
        }
    }
    nameRow.removeFromRight (6);
    groupMarkBounds = {};
    if (projectState.groupFolderOf (id) != nullptr)
    {
        groupMarkBounds = nameRow.removeFromLeft (GroupMark::size);
        nameRow.removeFromLeft (GroupMark::gap);
    }
    nameBounds = nameRow;
    nameEditor.setBounds (nameRow.translated (-4, 0).withWidth (nameRow.getWidth() + 4));

    const bool controls = showsControls();
    for (auto* b : { &armButton, &muteButton, &soloButton, &monitorButton, &automationButton, &inputButton })
        b->setVisible (controls);
    monitorButton.setVisible (controls && t->kind == "audio");
    instrumentMenuButton.setVisible (controls && t->kind == "instrument");
    if (! controls)
    {
        meterBounds = readoutBounds = {};
        return;
    }
    area.removeFromTop (5);
    auto buttons = area.removeFromTop (22);
    auto place = [&] (juce::Component& c)
    {
        c.setBounds (buttons.removeFromLeft (buttonSize).withSizeKeepingCentre (buttonSize, buttonRowHeight));
        buttons.removeFromLeft (5);
    };
    place (armButton);
    place (muteButton);
    place (soloButton);
    if (t->kind == "audio")
        place (monitorButton);
    place (automationButton);
    readoutBounds = buttons.removeFromLeft (54).withSizeKeepingCentre (54, buttonRowHeight);
    buttons.removeFromLeft (5);
    if (t->kind == "instrument")
    {
        instrumentMenuButton.setBounds (buttons.removeFromRight (16).withSizeKeepingCentre (16, 18));
        buttons.removeFromRight (2);
    }
    // The width first: removeFromRight runs before the arguments of what follows it.
    const int inputWidth = std::min (110, buttons.getWidth());
    inputButton.setBounds (buttons.removeFromRight (inputWidth).withSizeKeepingCentre (inputWidth, 18));
    area.removeFromTop (5);
    // What is left above the resize handle, up to the full meter (label over bar).
    meterBounds = area.withHeight (juce::jlimit (0, 18, getHeight() - 4 - area.getY()));
}

void TrackHeader::mouseDown (const juce::MouseEvent& e)
{
    reordering = false;
    if (e.mods.isPopupMenu())
    {
        // The header menu makes the track the current one.
        projectState.selectTrack (id);
        if (hooks.onContextMenu)
            hooks.onContextMenu();
        return;
    }
    if (isResizeHandle (e.getPosition()))
    {
        if (auto* t = track())
            resizeStartHeight = std::max (t->trackHeight, ProjectState::minimumRowHeight / std::max (projectState.document().trackHeightScale, 0.01));
        return;
    }
    projectState.selectTrack (id);
}

void TrackHeader::mouseDrag (const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu())
        return;
    if (resizeStartHeight.has_value())
    {
        // The row is drawn at trackHeight × scale: undo the scale to keep the edge under the pointer.
        const double scale = std::max (projectState.document().trackHeightScale, 0.01);
        projectState.setTrackHeight (id, *resizeStartHeight + e.getDistanceFromDragStartY() / scale);
        return;
    }
    // Elsewhere a drag (from 4 px) moves the track in the order.
    if (! reordering && e.getDistanceFromDragStart() < 4)
        return;
    reordering = true;
    if (hooks.onReorderDrag)
        hooks.onReorderDrag (e);
}

void TrackHeader::mouseUp (const juce::MouseEvent& e)
{
    resizeStartHeight.reset();
    if (reordering)
    {
        reordering = false;
        if (hooks.onReorderEnd)
            hooks.onReorderEnd (e);
        return;
    }
    if (! e.mods.isPopupMenu() && ! e.mouseWasDraggedSinceMouseDown() && colourBarArea().contains (e.getPosition()))
        if (auto* t = track())
            ColourPalette::show (localAreaToGlobal (colourBarArea()), t->color,
                                 [weak = juce::WeakReference<ProjectState> (&projectState), trackID = id] (ColorDocument c)
                                 {
                                     if (auto* s = weak.get())
                                         s->setTrackColor (trackID, c);
                                 });
}

void TrackHeader::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.getPosition();
    setMouseCursor (isResizeHandle (p) ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    setTooltip (isResizeHandle (p) ? tr ("Resize track height")
                                   : (colourBarArea().contains (p) ? tr ("Change track color")
                                      : (readoutBounds.contains (p) ? tr ("Automation gain at the playhead") : juce::String())));
}

void TrackHeader::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! nameBounds.expanded (4, 2).contains (e.getPosition()))
        return;
    if (auto* t = track())
    {
        nameEditor.setText (t->name, juce::dontSendNotification);
        nameEditor.setVisible (true);
        nameEditor.grabKeyboardFocus();
        nameEditor.selectAll();
        repaint();
    }
}

void TrackHeader::finishRename (bool commit)
{
    if (! nameEditor.isVisible())
        return;
    nameEditor.setVisible (false);
    if (commit)
        projectState.renameTrack (id, nameEditor.getText());
    repaint();
}

void TrackHeader::showModeMenu()
{
    juce::PopupMenu menu;
    menu.addItem (tr ("Mono"), [this] { projectState.setChannelMode (id, false); });
    menu.addItem (tr ("Stereo"), [this] { projectState.setChannelMode (id, true); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&modeButton));
}

void TrackHeader::showInputMenu()
{
    auto* t = track();
    if (t == nullptr)
        return;
    juce::PopupMenu menu;
    for (const auto& o : projectState.inputOptions (t->channelMode != "Mono"))
    {
        const int channel = o.channel;
        menu.addItem (juce::PopupMenu::Item (o.name).setTicked (channel == t->inputChannelIndex)
                          .setAction ([this, channel] { projectState.setInputChannel (id, channel); }));
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&inputButton));
}
juce::String TrackHeader::instrumentLabel() const
{
    auto* t = track();
    if (t == nullptr || ! t->instrument.has_value())
        return tr ("No Instrument");
    const auto name = ProjectState::trackName (*t->instrument);
    return const_cast<ProjectState&> (projectState).isPluginUnavailable (t->instrument->id)
        ? trFormat ("%@ (unavailable)", { name }) : name;
}

void TrackHeader::showInstrumentMenu()
{
    auto* t = track();
    if (t == nullptr || ! projectState.canChangeInstrument())
        return;
    juce::PopupMenu menu;
    auto* s = &projectState;
    const auto trackID = id;
    for (const auto& instrument : projectState.pluginCatalog().instruments())
        menu.addItem (instrument.name, [s, trackID, instrument] { s->setInstrument (trackID, instrument); });
    if (t->instrument.has_value())
    {
        menu.addSeparator();
        menu.addItem (tr ("No Instrument"), [s, trackID] { s->setInstrument (trackID, std::nullopt); });
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&instrumentMenuButton));
}
} // namespace mydaw