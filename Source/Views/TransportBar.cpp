// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "TransportBar.h"
#include "../Control/ControlCenter.h"
#include "../Models/Localization.h"

namespace mydaw
{
using namespace Theme;

namespace
{
constexpr int buttonWidth = 34, buttonHeight = 28;

void roundedFill (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, float radius = 5.0f)
{
    g.setColour (c);
    g.fillRoundedRectangle (r, radius);
}

/** A plain square button face: background and an icon. */
void iconFace (juce::Graphics& g, juce::Rectangle<float> r, int codepoint, juce::Colour fg, juce::Colour bg, float size = 13.0f)
{
    roundedFill (g, r, bg);
    icon (g, codepoint, r, fg, size);
}

void setUpSlider (juce::Slider& s, juce::Colour tint)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    s.setColour (juce::Slider::trackColourId, tint);
    s.setColour (juce::Slider::backgroundColourId, white (0.15));
    s.setColour (juce::Slider::thumbColourId, juce::Colours::white);
    s.setWantsKeyboardFocus (false);
}

/** The click volume as a vertical fader, popped up from the metronome button. */
class ClickVolumeFader : public juce::Component
{
public:
    explicit ClickVolumeFader (ProjectState& s) : state (s)
    {
        slider.setSliderStyle (juce::Slider::LinearVertical);
        slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        slider.setRange (0.0, 1.0);
        slider.setValue (state.document().metronomeVolume, juce::dontSendNotification);
        slider.setColour (juce::Slider::trackColourId, orange);
        slider.onValueChange = [this]
        {
            state.setMetronomeVolume (slider.getValue());
            repaint();
        };
        addAndMakeVisible (slider);
        setSize (60, 200);
    }

    void paint (juce::Graphics& g) override
    {
        centredText (g, tr ("Click"), { 0.0f, 6.0f, (float) getWidth(), 14.0f }, white (0.6), font (10.0f, true));
        centredText (g, juce::String (juce::roundToInt (state.document().metronomeVolume * 100.0)) + "%",
                     { 0.0f, (float) getHeight() - 20.0f, (float) getWidth(), 14.0f }, juce::Colours::white, font (10.0f));
    }

    void resized() override { slider.setBounds (getLocalBounds().reduced (10, 24)); }

private:
    ProjectState& state;
    juce::Slider slider;
};

/** The recent external commands, popped up from the AI lamp (ControlLogView in the Mac version). */
class RecentCommandsView : public juce::Component
{
public:
    explicit RecentCommandsView (control::ControlActivity& activity)
    {
        for (auto it = activity.entries().rbegin(); it != activity.entries().rend(); ++it)
            entries.push_back (*it);
        model.entries = &entries;   // before setModel: the list counts its rows there
        list.setModel (&model);
        list.setRowHeight (18);
        list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        addAndMakeVisible (list);
        setSize (460, entries.empty() ? 60 : std::min (360, 34 + (int) entries.size() * 18 + 8));
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (juce::Colours::white);
        g.setFont (font (13.0f, true));
        g.drawText (tr ("Recent External Commands"), 10, 6, getWidth() - 20, 20, juce::Justification::centredLeft);
        if (entries.empty())
        {
            g.setColour (white (0.5));
            g.setFont (font (11.0f));
            g.drawText (tr ("No commands yet."), 10, 30, getWidth() - 20, 18, juce::Justification::centredLeft);
        }
    }

    void resized() override { list.setBounds (getLocalBounds().withTrimmedTop (32).reduced (4, 0).withTrimmedBottom (4)); }

private:
    struct Model : public juce::ListBoxModel
    {
        const std::vector<control::ControlActivity::Entry>* entries = nullptr;
        int getNumRows() override { return entries != nullptr ? (int) entries->size() : 0; }
        void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool) override
        {
            if (entries == nullptr || ! juce::isPositiveAndBelow (row, (int) entries->size()))
                return;
            const auto& e = (*entries)[(size_t) row];
            const auto mono = monoFont (11.0f);
            int x = 4;
            g.setFont (mono);
            g.setColour (white (0.5));
            g.drawText (e.date.formatted ("%H:%M:%S"), x, 0, 60, height, juce::Justification::centredLeft);
            x += 62;
            g.setColour (e.ok ? juce::Colour (0xff34c759) : juce::Colour (0xffff3b30));
            g.fillEllipse ((float) x, (float) height / 2.0f - 4.0f, 8.0f, 8.0f);
            x += 14;
            g.setColour (juce::Colours::white);
            g.setFont (monoFont (11.0f, true));
            const int methodWidth = std::min (180, juce::roundToInt (juce::GlyphArrangement::getStringWidth (monoFont (11.0f, true), e.method)) + 8);
            g.drawText (e.method, x, 0, methodWidth, height, juce::Justification::centredLeft, true);
            x += methodWidth;
            g.setFont (mono);
            g.setColour (white (0.5));
            g.drawText (e.detail, x, 0, width - x - 4, height, juce::Justification::centredLeft, true);
        }
    };

    std::vector<control::ControlActivity::Entry> entries;
    Model model;
    juce::ListBox list;
};
} // namespace

TransportBar::TransportBar (ProjectState& state, AudioDeviceService& audioService)
    : projectState (state), audio (audioService)
{
    auto& engine = projectState.engine();

    settingsButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { iconFace (g, r, Icons::settings, white (0.75), white (0.08)); };
    settingsButton.onClick = [this] { if (onShowSettings) onShowSettings(); };
    settingsButton.setTooltip (tr ("Settings"));

    // Undo and redo of clip edits: not while playing or recording.
    undoButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { iconFace (g, r, Icons::undo, white (undoButton.isEnabled() ? 0.75 : 0.3), white (0.08)); };
    undoButton.onClick = [this] { projectState.undo(); };
    undoButton.setTooltip (tr ("Undo Clip Edit"));
    redoButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { iconFace (g, r, Icons::redo, white (redoButton.isEnabled() ? 0.75 : 0.3), white (0.08)); };
    redoButton.onClick = [this] { projectState.redo(); };
    redoButton.setTooltip (tr ("Redo Clip Edit"));

    rewindButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        roundedFill (g, r, white (0.12));
        // |<<
        const auto c = r.getCentre();
        g.setColour (juce::Colours::white);
        g.fillRect (juce::Rectangle<float> (c.x - 7.0f, c.y - 6.0f, 2.0f, 12.0f));
        juce::Path p;
        p.addTriangle (c.x - 5.0f, c.y, c.x + 1.0f, c.y - 6.0f, c.x + 1.0f, c.y + 6.0f);
        p.addTriangle (c.x + 1.0f, c.y, c.x + 7.0f, c.y - 6.0f, c.x + 7.0f, c.y + 6.0f);
        g.fillPath (p);
    };
    rewindButton.onClick = [this] { projectState.rewindToSongStart(); };
    rewindButton.setTooltip (tr ("Rewind to Song Start (on or before it: to 00:00.000)"));

    // Shares the punch's range; one turns the other off.
    repeatButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool isOn = projectState.document().punchRange.repeats;
        // Stays on during a recording, which does not repeat: gray then.
        const bool rests = isOn && projectState.engine().isRecordPass();
        const auto face = r.withSizeKeepingCentre (34.0f, 20.0f);
        roundedFill (g, face, rests ? juce::Colours::grey : isOn ? green : white (0.08), 3.0f);
        // Two arrows that chase each other round.
        const auto c = face.getCentre();
        juce::Path lines, heads;
        for (const float side : { 1.0f, -1.0f })
        {
            const auto at = [&] (float x, float y) { return juce::Point<float> (c.x + side * x, c.y + side * y); };
            lines.startNewSubPath (at (-6.5f, 0.0f));
            lines.lineTo (at (-6.5f, -1.5f));
            lines.quadraticTo (at (-6.5f, -4.0f), at (-4.0f, -4.0f));
            lines.lineTo (at (3.5f, -4.0f));
            heads.addTriangle (at (3.0f, -7.0f), at (3.0f, -1.0f), at (7.0f, -4.0f));
        }
        g.setColour (isOn ? juce::Colours::black : green.withAlpha (0.75f));
        g.strokePath (lines, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved));
        g.fillPath (heads);
    };
    repeatButton.onClick = [this] { projectState.setRepeatEnabled (! projectState.document().punchRange.repeats); };

    playButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool active = projectState.engine().isPlaying();
        roundedFill (g, r, active ? green : green.withAlpha (0.18f));
        g.setColour (green.withAlpha (0.6f));
        g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
        const auto c = r.getCentre();
        g.setColour (active ? juce::Colours::black : green);
        if (active)
        {
            g.fillRect (juce::Rectangle<float> (c.x - 5.0f, c.y - 6.0f, 3.5f, 12.0f));
            g.fillRect (juce::Rectangle<float> (c.x + 1.5f, c.y - 6.0f, 3.5f, 12.0f));
        }
        else
        {
            juce::Path p;
            p.addTriangle (c.x - 4.5f, c.y - 6.5f, c.x - 4.5f, c.y + 6.5f, c.x + 6.5f, c.y);
            g.fillPath (p);
        }
    };
    playButton.onClick = [this] { projectState.toggleTransport (false); };
    playButton.setTooltip (tr ("Start / Pause (Spacebar)"));

    recordButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const auto& doc = projectState.document();
        const bool anyArmed = std::any_of (doc.tracks.begin(), doc.tracks.end(), [] (const TrackDocument& t) { return t.isRecordArmed; });
        const bool isRecording = projectState.engine().isRecording();
        roundedFill (g, r, white (0.08));
        if (isRecording)
        {
            g.setColour (red);
            g.drawRoundedRectangle (r.reduced (0.75f), 5.0f, 1.5f);
        }
        g.setColour (isRecording ? red : (anyArmed ? red.withAlpha (0.8f) : white (0.12)));
        g.fillEllipse (juce::Rectangle<float> (14.0f, 14.0f).withCentre (r.getCentre()));
    };
    recordButton.onClick = [this] { projectState.toggleTransport (true); };

    punchButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        // Fixed from the Record button until stop; an enabled punch blinks
        // while standing by and is lit while recording inside the range.
        const bool isOn = projectState.document().punchRange.enabled;
        auto& e = projectState.engine();
        const bool lit = ! (isOn && e.isRecordPass() && ! e.isPunchRecording()) || blinkLit();
        const auto face = r.withSizeKeepingCentre (34.0f, 20.0f);
        roundedFill (g, face, isOn ? red.withAlpha (lit ? 1.0f : 0.35f) : white (0.08), 3.0f);
        centredText (g, "P", face, isOn ? juce::Colours::black : red.withAlpha (0.75f), font (11.0f, true));
    };
    punchButton.onClick = [this] { projectState.setPunchEnabled (! projectState.document().punchRange.enabled); };

    rollbackButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        // A punch recording ignores rollback (dimmed).
        const bool isOn = projectState.recordRollbackEnabled();
        const auto face = r.withSizeKeepingCentre (34.0f, 20.0f);
        const float alpha = isOn && projectState.document().punchRange.enabled ? 0.45f : 1.0f;
        roundedFill (g, face, (isOn ? red : white (0.08)).withMultipliedAlpha (alpha), 3.0f);
        const auto fg = (isOn ? juce::Colours::black : red.withAlpha (0.75f)).withMultipliedAlpha (alpha);
        centredText (g, juce::String::charToString ((juce::juce_wchar) 0x21BA) + juce::String (projectState.recordRollbackBars()),
                     face, fg, font (11.0f, true));
    };
    rollbackButton.onClick = [this] { projectState.setRecordRollbackEnabled (! projectState.recordRollbackEnabled()); refresh(); };

    // MIDI recording: overdub (keep the notes already there) or replace (remove them in the recorded range).
    midiModeButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool isReplace = projectState.midiRecordMode() == MIDIRecordMode::replace;
        const auto face = r.withSizeKeepingCentre (34.0f, 20.0f);
        roundedFill (g, face, isReplace ? red : white (0.08), 3.0f);
        const auto fg = isReplace ? juce::Colours::black : red.withAlpha (0.75f);
        // Piano keys, then + (overdub) or a swap arrow (replace).
        const auto keys = juce::Rectangle<float> (face.getX() + 5.0f, face.getCentreY() - 5.0f, 12.0f, 10.0f);
        g.setColour (fg);
        g.drawRect (keys, 1.2f);
        for (int i = 1; i < 3; ++i)
            g.fillRect (keys.getX() + keys.getWidth() * (float) i / 3.0f - 1.0f, keys.getY(), 2.0f, keys.getHeight() * 0.6f);
        const auto sign = juce::Rectangle<float> (face.getRight() - 15.0f, face.getY(), 12.0f, face.getHeight());
        centredText (g, juce::String::charToString ((juce::juce_wchar) (isReplace ? 0x21C4 : 0x2B)), sign, fg, font (11.0f, true));
    };
    midiModeButton.onClick = [this]
    {
        projectState.setMIDIRecordMode (projectState.midiRecordMode() == MIDIRecordMode::replace ? MIDIRecordMode::overdub
                                                                                               : MIDIRecordMode::replace);
        refresh();
    };

    metronomeButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool on = projectState.document().metronomeEnabled;
        roundedFill (g, r, on ? orange : white (0.12));
        metronomeSymbol (g, r, on ? juce::Colours::black : juce::Colours::white, 14.0f);
    };
    metronomeButton.onClick = [this] { projectState.setMetronomeEnabled (! projectState.document().metronomeEnabled); };
    metronomeButton.onRightClick = [this] { showClickVolume(); };
    metronomeButton.setTooltip (tr ("Toggle Metronome Click (right-click for click volume)"));

    tunerButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool on = isTunerShown && isTunerShown();
        roundedFill (g, r, on ? cyan : white (0.12));
        // A tuning fork: two prongs on a stem.
        const auto c = r.getCentre();
        juce::Path fork;
        fork.startNewSubPath (c.x - 3.5f, c.y - 8.0f);
        fork.lineTo (c.x - 3.5f, c.y - 1.0f);
        fork.quadraticTo (c.x - 3.5f, c.y + 2.5f, c.x, c.y + 2.5f);
        fork.quadraticTo (c.x + 3.5f, c.y + 2.5f, c.x + 3.5f, c.y - 1.0f);
        fork.lineTo (c.x + 3.5f, c.y - 8.0f);
        fork.startNewSubPath (c.x, c.y + 2.5f);
        fork.lineTo (c.x, c.y + 8.5f);
        g.setColour (on ? juce::Colours::black : juce::Colours::white);
        g.strokePath (fork, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };
    tunerButton.onClick = [this]
    {
        if (onToggleTuner)
            onToggleTuner();
        tunerButton.repaint();
    };
    tunerButton.setTooltip (tr ("Show/Hide Tuner"));

    saveButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { iconFace (g, r, Icons::save, cyan.withAlpha (projectState.engine().isPlaying() ? 0.35f : 0.9f), white (0.08)); };
    saveButton.onClick = [this] { projectState.saveProjectAndShowConfirmation(); };
    saveButton.setTooltip (tr ("Save Project"));

    openButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { iconFace (g, r, Icons::folder, cyan.withAlpha (projectState.engine().isPlaying() ? 0.35f : 0.9f), white (0.08)); };
    openButton.onClick = [this] { projectState.openProjectWithChooser(); };
    openButton.setTooltip (tr ("Open Project"));

    snapButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool on = projectState.snapToGrid();
        roundedFill (g, r, on ? orange : white (0.08));
        // A 3 × 3 grid.
        const auto box = juce::Rectangle<float> (13.0f, 13.0f).withCentre (r.getCentre());
        g.setColour (on ? juce::Colours::black : white (0.75));
        g.drawRect (box, 1.3f);
        for (int i = 1; i < 3; ++i)
        {
            g.drawLine (box.getX() + box.getWidth() * i / 3.0f, box.getY(), box.getX() + box.getWidth() * i / 3.0f, box.getBottom(), 1.0f);
            g.drawLine (box.getX(), box.getY() + box.getHeight() * i / 3.0f, box.getRight(), box.getY() + box.getHeight() * i / 3.0f, 1.0f);
        }
    };
    snapButton.onClick = [this] { projectState.setSnapToGrid (! projectState.snapToGrid()); };

    autoScrollButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        // |-> : the view follows the playhead.
        const bool on = projectState.autoScrollEnabled();
        roundedFill (g, r, on ? orange : white (0.08));
        const auto c = r.getCentre();
        g.setColour (on ? juce::Colours::black : white (0.75));
        g.fillRect (juce::Rectangle<float> (c.x - 7.0f, c.y - 6.0f, 2.0f, 12.0f));
        g.drawArrow ({ c.x - 3.0f, c.y, c.x + 8.0f, c.y }, 2.0f, 8.0f, 7.0f);
    };
    autoScrollButton.onClick = [this] { projectState.setAutoScrollEnabled (! projectState.autoScrollEnabled()); };

    for (auto* b : { &settingsButton, &undoButton, &redoButton, &rewindButton, &repeatButton, &playButton, &recordButton,
                     &punchButton, &rollbackButton, &midiModeButton, &metronomeButton, &tunerButton, &saveButton, &openButton,
                     &snapButton, &autoScrollButton })
        addAndMakeVisible (*b);

    // LCD
    bpmEditor.setFont (monoFont (11.0f, true));
    bpmEditor.setJustification (juce::Justification::centredRight);
    bpmEditor.setInputRestrictions (5, "0123456789.");
    bpmEditor.setColour (juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    bpmEditor.setColour (juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    bpmEditor.setColour (juce::TextEditor::focusedOutlineColourId, white (0.25));
    bpmEditor.setColour (juce::TextEditor::textColourId, juce::Colours::white);
    bpmEditor.setIndents (0, 2);
    bpmEditor.onReturnKey = [this] { commitBPMText(); unfocusAllComponents(); };
    bpmEditor.onFocusLost = [this] { commitBPMText(); };
    // Escape reverts: the text goes back first, so the focus loss commits the current tempo.
    bpmEditor.onEscapeKey = [this]
    {
        bpmEditor.setText (shownBPMText(), juce::dontSendNotification);
        unfocusAllComponents();
    };
    bpmEditor.onTextChange = [this]
    {
        // A song with one tempo and nothing to move follows the typing.
        if (! projectState.tempoMap().hasOneTempo() || projectState.hasTimedContent())
            return;
        const auto value = bpmEditor.getText().getDoubleValue();
        if (bpmEditor.getText().containsOnly ("0123456789.") && value >= 20.0 && value <= 400.0)
            projectState.setBPM (value);
    };
    addAndMakeVisible (bpmEditor);

    for (auto* b : { &beatsUnitButton, &beatUnitButton })
    {
        const bool isBeats = b == &beatsUnitButton;
        b->drawFace = [this, isBeats] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            const auto m = playheadMeter();
            roundedFill (g, r, white (0.08), 3.0f);
            centredText (g, juce::String (isBeats ? m.beatsPerBar : m.beatUnit), r, orange, monoFont (11.0f, true));
        };
        b->onClick = [this, isBeats] { showMeterMenu (isBeats); };
        addAndMakeVisible (*b);
    }

    // Right side
    zoomOutButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { iconFace (g, r, Icons::zoomOut, white (0.7), white (0.08), 11.0f); };
    zoomOutButton.onClick = [this] { projectState.zoomOut(); };
    zoomInButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { iconFace (g, r, Icons::zoomIn, white (0.7), white (0.08), 11.0f); };
    zoomInButton.onClick = [this] { projectState.zoomIn(); };

    setUpSlider (zoomSlider, cyan);
    zoomSlider.setRange (std::log2 (ProjectState::minimumPixelsPerSecond), std::log2 (ProjectState::maximumPixelsPerSecond));
    zoomSlider.onValueChange = [this] { projectState.setPixelsPerSecond (std::pow (2.0, zoomSlider.getValue())); };
    zoomSlider.setTooltip (tr ("Timeline pixels per second"));

    setUpSlider (heightSlider, yellow);
    heightSlider.setRange (ProjectState::minimumTrackHeightScale, ProjectState::maximumTrackHeightScale);
    // Double-click: back to the smallest height that still shows the track buttons.
    heightSlider.setDoubleClickReturnValue (true, ProjectState::controlsTrackHeightScale);
    heightSlider.onValueChange = [this] { projectState.zoomTrackHeightAroundCurrentTrack (heightSlider.getValue()); };
    heightSlider.onDoubleClick = [this] { projectState.zoomTrackHeightAroundCurrentTrack (ProjectState::controlsTrackHeightScale); };
    heightSlider.setTooltip (tr ("Double-click: smallest height with buttons"));

    setUpSlider (waveformSlider, orange);
    waveformSlider.setRange (0.0, std::log2 (ProjectState::maximumWaveformVerticalScale));
    waveformSlider.onValueChange = [this] { projectState.setWaveformVerticalScale (std::pow (2.0, waveformSlider.getValue())); };
    waveformSlider.setTooltip (tr ("Waveform vertical scale"));

    // The time counter: a click switches between beats and time (paint draws it).
    timeButton.onClick = [this] { projectState.setShowsBeats (! projectState.document().showsBeats); };
    timeButton.setTooltip (tr ("Switch Between Beats and Time"));

    // AI lamp: only while external control is on (ControlLampView).
    aiLampButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        auto* center = control::ControlCenter::instance();
        const bool lit = center != nullptr && center->activity().isLit();
        const bool failed = center != nullptr && center->serverError().isNotEmpty();
        roundedFill (g, r, lit ? cyan : white (0.08), 4.0f);
        centredText (g, "AI", r, lit ? juce::Colours::black : (failed ? juce::Colour (0xffff3b30) : cyan), font (10.5f, true));
    };
    aiLampButton.onClick = [this] { showRecentCommands(); };
    aiLampButton.setTooltip (tr ("External control is on. Click to see recent commands."));
    addChildComponent (aiLampButton);

    // Chat (ChatButtonView): orange speech bubbles, a dot while Claude replies.
    chatButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool shown = isChatShown && isChatShown();
        roundedFill (g, r, shown ? orange : white (0.08), 4.0f);
        icon (g, 0xE8F2, r, shown ? juce::Colours::black : orange, 13.0f);
        if (isChatResponding && isChatResponding())
        {
            g.setColour (juce::Colour (0xff34c759));
            g.fillEllipse (r.getRight() - 9.0f, r.getY() + 3.0f, 6.0f, 6.0f);
        }
    };
    chatButton.onClick = [this]
    {
        if (onToggleChat)
            onToggleChat();
        chatButton.repaint();
    };
    chatButton.setTooltip (tr ("Chat with Claude (Ctrl+Shift+C)"));
    addAndMakeVisible (chatButton);

    if (auto* center = control::ControlCenter::instance())
    {
        center->addChangeListener (this);
        center->activity().addChangeListener (this);
        wantsAILamp = center->isEnabled();
    }

    for (juce::Component* c : { (juce::Component*) &zoomOutButton, (juce::Component*) &zoomInButton, (juce::Component*) &zoomSlider,
                                (juce::Component*) &heightSlider, (juce::Component*) &waveformSlider, (juce::Component*) &timeButton })
        addAndMakeVisible (*c);

    projectState.addChangeListener (this);
    engine.addListener (this);
    refresh();
    startTimerHz (30);
}

TransportBar::~TransportBar()
{
    if (auto* center = control::ControlCenter::instance())
    {
        center->activity().removeChangeListener (this);
        center->removeChangeListener (this);
    }
    projectState.engine().removeListener (this);
    projectState.removeChangeListener (this);
}

void TransportBar::changeListenerCallback (juce::ChangeBroadcaster* source)
{
    if (auto* center = control::ControlCenter::instance())
        if (source == center || source == &center->activity())
        {
            // Only the lamp (a command redraws nothing else).
            if (wantsAILamp != center->isEnabled())
            {
                wantsAILamp = center->isEnabled();
                resized();
                repaint();
            }
            aiLampButton.repaint();
            return;
        }
    refresh();
}

void TransportBar::showRecentCommands()
{
    auto* center = control::ControlCenter::instance();
    if (center == nullptr)
        return;
    juce::CallOutBox::launchAsynchronously (std::make_unique<RecentCommandsView> (center->activity()),
                                            aiLampButton.getScreenBounds(), nullptr);
}

bool TransportBar::blinkLit()
{
    // Every blinking view switches together, on the clock's half seconds.
    return (juce::Time::currentTimeMillis() / 500) % 2 == 0;
}

void TransportBar::refresh()
{
    const auto& doc = projectState.document();
    auto& e = projectState.engine();
    const bool running = e.isPlaying();

    settingsButton.setEnabled (! running);
    saveButton.setEnabled (! running);
    openButton.setEnabled (! running);
    punchButton.setEnabled (! e.isRecordPass());
    repeatButton.setEnabled (! e.isRecordPass());
    rollbackButton.setEnabled (! running);
    midiModeButton.setEnabled (! e.isRecordPass());
    midiModeButton.setTooltip (projectState.midiRecordMode() == MIDIRecordMode::replace
                                   ? tr ("MIDI Recording: Replace (notes in the recorded range are removed)")
                                   : tr ("MIDI Recording: Overdub (notes already there are kept)"));
    undoButton.setEnabled (projectState.canUndo());
    redoButton.setEnabled (projectState.canRedo());

    const bool anyArmed = std::any_of (doc.tracks.begin(), doc.tracks.end(), [] (const TrackDocument& t) { return t.isRecordArmed; });
    recordButton.setTooltip (anyArmed ? tr ("Record Armed Tracks (R)") : tr ("No Tracks Armed for Recording"));
    punchButton.setTooltip (doc.punchRange.enabled ? tr ("Disable Punch In/Out") : tr ("Enable Punch In/Out"));
    repeatButton.setTooltip (doc.punchRange.repeats ? tr ("Disable Repeat") : tr ("Repeat the Range on Playback"));
    rollbackButton.setTooltip (trFormat (projectState.recordRollbackEnabled() ? "Disable Rollback Recording (%lld bars)"
                                                                             : "Enable Rollback Recording (%lld bars)",
                                         { juce::String (projectState.recordRollbackBars()) }));
    snapButton.setTooltip (projectState.snapToGrid() ? tr ("Disable Beat Snap") : tr ("Enable Beat Snap"));
    autoScrollButton.setTooltip (projectState.autoScrollEnabled() ? tr ("Disable Auto-Scroll") : tr ("Enable Auto-Scroll"));

    if (! bpmEditor.hasKeyboardFocus (true))
        bpmEditor.setText (shownBPMText(), juce::dontSendNotification);

    zoomSlider.setValue (std::log2 (doc.pixelsPerSecond), juce::dontSendNotification);
    heightSlider.setValue (doc.trackHeightScale, juce::dontSendNotification);
    waveformSlider.setValue (std::log2 (std::max (1.0, doc.waveformVerticalScale)), juce::dontSendNotification);
    repaint();
}

void TransportBar::timerCallback()
{
    // The time counter and the blinking punch button.
    repaint (timeBounds);
    // Tempo and time signature follow the playhead where they change.
    if (const auto text = shownBPMText(); ! bpmEditor.hasKeyboardFocus (true) && bpmEditor.getText() != text)
        bpmEditor.setText (text, juce::dontSendNotification);
    if (const auto meter = playheadMeter(); ! (meter == shownMeter))
    {
        shownMeter = meter;
        beatsUnitButton.repaint();
        beatUnitButton.repaint();
    }
    if (projectState.document().punchRange.enabled && projectState.engine().isRecordPass())
        punchButton.repaint();
    recordButton.repaint();
    playButton.repaint();
}

void TransportBar::commitBPMText()
{
    // Untouched: the text may be rounded, the tempo is not.
    const auto text = bpmEditor.getText().trim();
    if (text == shownBPMText())
        return;
    if (const double value = text.getDoubleValue(); value > 0.0)
        projectState.setTempoAtPlayhead (TempoMap::clampedBPM (value));
    bpmEditor.setText (shownBPMText(), juce::dontSendNotification);
}

juce::String TransportBar::shownBPMText() const
{
    const double bpm = projectState.tempoMap().bpmAt (projectState.currentTime());
    return juce::approximatelyEqual (bpm, std::round (bpm)) ? juce::String (juce::roundToInt (bpm)) : juce::String (bpm, 1);
}

MusicalMeter TransportBar::playheadMeter() const
{
    const auto& map = projectState.tempoMap();
    return map.meterAtTick (map.tick (projectState.currentTime()));
}

void TransportBar::showClickVolume()
{
    auto content = std::make_unique<ClickVolumeFader> (projectState);
    juce::CallOutBox::launchAsynchronously (std::move (content), metronomeButton.getScreenBounds(), nullptr);
}

void TransportBar::showMeterMenu (bool beatsPerBar)
{
    juce::PopupMenu menu;
    const auto meter = playheadMeter();
    if (beatsPerBar)
    {
        for (int i = 1; i <= 16; ++i)
            menu.addItem (juce::PopupMenu::Item (juce::String (i)).setTicked (i == meter.beatsPerBar).setAction ([this, i]
            {
                auto m = playheadMeter();
                m.beatsPerBar = i;
                projectState.setMeterAtPlayhead (m);
            }));
    }
    else
    {
        for (int unit : { 4, 8 })
            menu.addItem (juce::PopupMenu::Item (juce::String (unit)).setTicked (unit == meter.beatUnit).setAction ([this, unit]
            {
                auto m = playheadMeter();
                m.beatUnit = unit;
                projectState.setMeterAtPlayhead (m);
            }));
    }
    auto& target = beatsPerBar ? beatsUnitButton : beatUnitButton;
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target));
}

/** Wide enough for the longest rate, so that the bar does not move with it. */
static int rateBadgeWidth()
{
    static const int width = juce::GlyphArrangement::getStringWidthInt (font (10.0f, true), "176.4 kHz") + 8;
    return width;
}

juce::String TransportBar::timeText() const
{
    const double time = std::max (0.0, projectState.currentTime());
    const auto& doc = projectState.document();
    if (doc.showsBeats)
    {
        // The nearest tick, so a playhead on a beat never shows the one before.
        const auto& map = projectState.tempoMap();
        const auto position = map.position (map.tick (time));
        return juce::String::formatted ("%03d:%02d", (int) position.bar + 1, (int) position.beat + 1);
    }
    const int totalSeconds = (int) time;
    const int minutes = totalSeconds / 60;
    const int ms = (int) ((time - std::floor (time)) * 1000.0);
    return juce::String::formatted ("%02d:%02d:%02d.%03d", minutes / 60, minutes % 60, totalSeconds % 60, ms);
}

void TransportBar::paint (juce::Graphics& g)
{
    g.fillAll (transportBackground);
    g.setColour (white (0.08));
    g.drawRect (getLocalBounds(), 1);

    // LCD
    const auto lcd = lcdBounds.toFloat();
    g.setColour (lcdBackground);
    g.fillRoundedRectangle (lcd, 6.0f);
    g.setColour (white (0.12));
    g.drawRoundedRectangle (lcd.reduced (0.25f), 6.0f, 0.5f);

    auto label = [&] (const juce::String& text, int x)
    {
        g.setColour (white (0.4));
        g.setFont (font (8.0f, true));
        g.drawText (text, x, lcdBounds.getY() + 5, 80, 10, juce::Justification::left);
    };
    label (tr ("TIME"), timeBounds.getX());
    g.setColour (projectState.engine().isRecording() ? red : cyan);
    g.setFont (monoFont (17.0f, true));
    g.drawText (timeText(), timeBounds, juce::Justification::centredLeft, false);

    const int dividerX = timeBounds.getRight() + 8;
    g.setColour (white (0.15));
    g.fillRect (dividerX, lcdBounds.getCentreY() - 12, 1, 24);

    label (tr ("TEMPO"), bpmEditor.getX());
    g.setColour (orange);
    g.setFont (font (9.0f, true));
    g.drawText (tr ("BPM"), bpmEditor.getRight() + 3, bpmEditor.getY(), 30, bpmEditor.getHeight(), juce::Justification::centredLeft);

    if (beatsUnitButton.isVisible())
    {
        label (tr ("METER"), beatsUnitButton.getX());
        g.setColour (white (0.5));
        g.setFont (monoFont (11.0f, true));
        g.drawText ("/", beatsUnitButton.getRight(), beatsUnitButton.getY(), beatUnitButton.getX() - beatsUnitButton.getRight(),
                    beatsUnitButton.getHeight(), juce::Justification::centred);
    }

    if (showsFormatText)
    {
        const int formatX = beatUnitButton.getRight() + 16;
        label (tr ("FORMAT"), formatX);
        g.setColour (orange);
        g.setFont (monoFont (11.0f, true));
        const int formatY = beatsUnitButton.getY();
        g.drawText ("24-bit WAV", formatX, formatY, 80, 16, juce::Justification::centredLeft);
        const auto rateText = sampleRateLabel (audio.currentSampleRate());
        const auto badge = juce::Rectangle<float> ((float) formatX + 82.0f, (float) formatY + 1.0f, (float) rateBadgeWidth(), 14.0f);
        g.setColour (white (0.15));
        g.fillRoundedRectangle (badge, 3.0f);
        centredText (g, rateText, badge, juce::Colours::white, font (10.0f, true));
    }

    // Right side labels and icons.
    auto valueText = [&] (const juce::String& text, juce::Rectangle<int> r)
    {
        g.setColour (white (0.7));
        g.setFont (monoFont (9.0f, true));
        g.drawText (text, r, juce::Justification::centredRight);
    };
    const auto& doc = projectState.document();
    icon (g, Icons::timeline, zoomIconBounds.toFloat(), white (0.6), 10.0f);
    // Five digits when zoomed in all the way: they reach into the gap after the slider.
    valueText (juce::String (juce::roundToInt (doc.pixelsPerSecond)), zoomValueBounds.withTrimmedLeft (-5));
    icon (g, Icons::rows, heightIconBounds.toFloat(), white (0.6), 10.0f);
    valueText (juce::String::charToString ((juce::juce_wchar) 0xD7) + juce::String (doc.trackHeightScale, 1), heightValueBounds);
    icon (g, Icons::waveform, waveformIconBounds.toFloat(), white (0.6), 10.0f);
    const double w = doc.waveformVerticalScale;
    valueText (juce::String::charToString ((juce::juce_wchar) 0xD7) + (w < 10.0 ? juce::String (w, 1) : juce::String (juce::roundToInt (w))),
               waveformValueBounds);
}

void TransportBar::resized()
{
    const int y = (getHeight() - buttonHeight) / 2;
    int x = 14;
    auto place = [&] (juce::Component& c, int width, int height = buttonHeight)
    {
        c.setBounds (x, (getHeight() - height) / 2, width, height);
        x += width + 4;
    };
    place (settingsButton, buttonWidth);
    place (undoButton, buttonWidth);
    place (redoButton, buttonWidth);
    place (rewindButton, buttonWidth);
    place (repeatButton, buttonWidth);
    place (playButton, 40);
    place (recordButton, buttonWidth);
    place (punchButton, buttonWidth);
    place (rollbackButton, buttonWidth);
    place (midiModeButton, buttonWidth);
    place (metronomeButton, buttonWidth);
    place (tunerButton, buttonWidth);
    place (saveButton, buttonWidth);
    place (openButton, buttonWidth);
    place (snapButton, buttonWidth);
    place (autoScrollButton, buttonWidth);
    x += 8;   // 12 between the groups

    // What fits: in a narrow window the sliders get shorter (down to 40), then
    // these go one by one: the waveform, track height and zoom sliders, the
    // format, the meter, the zoom buttons, the AI lamp. The
    // chat button always stays.
    const int timeWidth = juce::roundToInt (juce::GlyphArrangement::getStringWidth (monoFont (17.0f, true), "00:00:00.000")) + 4;
    bool showsWaveform = true, showsHeight = true, showsZoom = true, showsFormat = true, showsMeter = true,
         showsZoomButtons = true, showsLamp = wantsAILamp;
    const int gap = 12;
    auto lcdWidth = [&]
    {
        return 14 + timeWidth + 17 + 38 + 3 + 26 + (showsMeter ? 16 + 22 + 9 + 22 : 0) + (showsFormat ? 16 + 82 + rateBadgeWidth() : 0) + 14;
    };
    auto rightWidth = [&] (int zoomLength, int otherLength)
    {
        return (showsZoomButtons ? 24 + 2 + 24 + gap : 0)
             + (showsZoom ? 14 + 5 + zoomLength + 5 + 28 + gap : 0)
             + (showsHeight ? 14 + 4 + otherLength + 4 + 28 + (showsWaveform ? 4 : gap) : 0)
             + (showsWaveform ? 14 + 4 + otherLength + 4 + 30 + gap : 0)
             + (showsLamp ? 28 + gap : 0)
             + 34;
    };
    const int fullZoomLength = 90, fullOtherLength = 70, shortestLength = 40;
    auto spare = [&] (int zoomLength, int otherLength)
    {
        return getWidth() - 14 - x - lcdWidth() - gap - rightWidth (zoomLength, otherLength);
    };
    for (bool* part : { &showsWaveform, &showsHeight, &showsZoom, &showsFormat, &showsMeter, &showsZoomButtons, &showsLamp })
    {
        if (spare (shortestLength, shortestLength) >= 0)
            break;
        *part = false;
    }
    // The room left over the shortest sliders is shared in proportion to their full lengths.
    const int stretch = (showsZoom ? fullZoomLength - shortestLength : 0)
                      + ((showsHeight ? 1 : 0) + (showsWaveform ? 1 : 0)) * (fullOtherLength - shortestLength);
    const double share = stretch > 0 ? juce::jlimit (0.0, 1.0, spare (shortestLength, shortestLength) / (double) stretch) : 0.0;
    const int zoomLength = shortestLength + (int) (share * (fullZoomLength - shortestLength));
    const int otherLength = shortestLength + (int) (share * (fullOtherLength - shortestLength));

    // LCD: time | tempo  meter  format
    const int lcdHeight = 46;
    const int lcdY = (getHeight() - lcdHeight) / 2;
    timeBounds = { x + 14, lcdY + 15, timeWidth, 24 };
    timeButton.setBounds (timeBounds.withTop (lcdY + 3).expanded (4, 0));
    const int valueY = lcdY + 18;
    bpmEditor.setBounds (timeBounds.getRight() + 17, valueY, 38, 18);
    beatsUnitButton.setBounds (bpmEditor.getRight() + 3 + 26 + 16, valueY + 1, 22, 16);
    beatUnitButton.setBounds (beatsUnitButton.getRight() + 9, valueY + 1, 22, 16);
    beatsUnitButton.setVisible (showsMeter);
    beatUnitButton.setVisible (showsMeter);
    showsFormatText = showsFormat;
    lcdBounds = { x, lcdY, lcdWidth(), lcdHeight };
    x = lcdBounds.getRight() + gap;

    // Right side, pinned to the right edge; at the smallest window width the
    // chat button takes some of the margins.
    const int rightLength = rightWidth (zoomLength, otherLength);
    int rx = std::max (x, getWidth() - 14 - rightLength);
    rx = std::max (lcdBounds.getRight() + 2, std::min (rx, getWidth() - 4 - rightLength));
    auto placeRight = [&] (juce::Component& c, bool isShown, int width, int height, int space)
    {
        c.setVisible (isShown);
        if (! isShown)
            return;
        c.setBounds (rx, (getHeight() - height) / 2, width, height);
        rx += width + space;
    };
    // An icon, its slider and the value; nothing (empty bounds) without room.
    auto placeSlider = [&] (juce::Slider& slider, bool isShown, juce::Rectangle<int>& iconBounds, juce::Rectangle<int>& valueBounds,
                            int inner, int length, int valueWidth, int space)
    {
        slider.setVisible (isShown);
        iconBounds = valueBounds = {};
        if (! isShown)
            return;
        iconBounds = { rx, y, 14, buttonHeight };
        rx += 14 + inner;
        slider.setBounds (rx, (getHeight() - 20) / 2, length, 20);
        rx += length + inner;
        valueBounds = { rx, y, valueWidth, buttonHeight };
        rx += valueWidth + space;
    };
    placeRight (zoomOutButton, showsZoomButtons, 24, 24, 2);
    placeRight (zoomInButton, showsZoomButtons, 24, 24, gap);
    placeSlider (zoomSlider, showsZoom, zoomIconBounds, zoomValueBounds, 5, zoomLength, 28, gap);
    placeSlider (heightSlider, showsHeight, heightIconBounds, heightValueBounds, 4, otherLength, 28, showsWaveform ? 4 : gap);
    placeSlider (waveformSlider, showsWaveform, waveformIconBounds, waveformValueBounds, 4, otherLength, 30, gap);
    placeRight (aiLampButton, showsLamp, 28, 24, gap);
    placeRight (chatButton, true, 34, 24, 0);
}
} // namespace mydaw
