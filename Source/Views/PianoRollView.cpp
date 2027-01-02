// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "PianoRollView.h"
#include "LaneSetupDialog.h"
#include "Theme.h"
#include "../Audio/AudioEngine.h"
#include "../Models/AppSettings.h"
#include "../Models/ChordTones.h"
#include "../Models/Localization.h"
#include "../Models/MIDITiming.h"
#include "../Models/SnapIndicator.h"

#include <cmath>

namespace mydaw
{
using namespace Theme;
using NoteEditing::Lane;

namespace
{
juce::Colour laneColour (Lane lane)
{
    switch (lane)
    {
        case Lane::velocity:
        case Lane::pitchBend:  return orange;
        case Lane::aftertouch: return green;
        default: break;
    }
    return NoteEditing::laneIsSwitch (lane) ? purple : teal;
}

juce::String noteName (int pitch) { return PianoRollController::noteName (pitch); }

bool isBlackKey (int pitch)
{
    const int k = pitch % 12;
    return k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
}

juce::Colour velocityColour (int velocity, bool muted)
{
    if (muted)
        return juce::Colour::greyLevel (0.45f);
    const float amount = (float) velocity / 127.0f;
    return juce::Colour::fromHSV (0.33f * (1.0f - amount), 0.7f, 0.85f, 1.0f);
}

juce::Font uiFont (float size, bool bold = false)
{
    return juce::Font (juce::FontOptions (uiTypeface, size * textScale, juce::Font::plain).withStyle (bold ? "Bold" : "Semibold"));
}

/** A timer running a function (the playhead, the velocity dot's repeats). */
struct FunctionTimer : juce::Timer
{
    std::function<void()> callback;
    void timerCallback() override
    {
        if (callback)
            callback();
    }
};

/** A pull-down styled for the dark inspector. */
void styleCombo (juce::ComboBox& box)
{
    box.setColour (juce::ComboBox::backgroundColourId, white (0.10));
    box.setColour (juce::ComboBox::textColourId, white (0.9));
    box.setColour (juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);
    box.setColour (juce::ComboBox::arrowColourId, white (0.7));
    box.setWantsKeyboardFocus (false);
}

/** A slider with its number in a field beside it. */
void styleSlider (juce::Slider& s)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    s.setScrollWheelEnabled (false);   // the wheel scrolls the inspector
    s.setColour (juce::Slider::backgroundColourId, white (0.18));
    s.setColour (juce::Slider::trackColourId, accent);
    s.setColour (juce::Slider::thumbColourId, white (0.9));
    s.setWantsKeyboardFocus (false);
    s.setMouseClickGrabsKeyboardFocus (false);
}

void styleButton (juce::TextButton& b)
{
    b.setColour (juce::TextButton::buttonColourId, white (0.14));
    b.setColour (juce::ComboBox::outlineColourId, juce::Colours::transparentBlack);   // the look and feel's outline
    b.setColour (juce::TextButton::textColourOffId, white (0.9));
    b.setWantsKeyboardFocus (false);
    b.setMouseClickGrabsKeyboardFocus (false);
}
} // namespace

// MARK: - NumberField

/** A number typed in and confirmed with Return (or by leaving the field).
    Values outside the range go to its nearest end; text that is no number
    goes back to the value. */
class NumberField : public juce::TextEditor
{
public:
    NumberField (int minimum, int maximum, bool isSigned, std::function<int()> get, std::function<void (int)> set)
        : low (minimum), high (maximum), signedValue (isSigned), getter (std::move (get)), setter (std::move (set))
    {
        setJustification (juce::Justification::centredRight);
        setFont (monoFont (11.0f, true));
        setColour (juce::TextEditor::backgroundColourId, white (0.10));
        setColour (juce::TextEditor::textColourId, white (0.92));
        setColour (juce::TextEditor::outlineColourId, white (0.18));
        setColour (juce::TextEditor::focusedOutlineColourId, cyan.withAlpha (0.7f));
        setSelectAllWhenFocused (true);
        setIndents (4, 2);
        onReturnKey = [this] { commit(); };
        onFocusLost = [this] { commit(); };
        onEscapeKey = [this] { show(); giveAwayKeyboardFocus(); };
        show();
    }

    void show()
    {
        if (! hasKeyboardFocus (true))
            setText (formatted (getter()), false);
    }

private:
    int low, high;
    bool signedValue;
    std::function<int()> getter;
    std::function<void (int)> setter;

    juce::String formatted (int value) const { return (signedValue && value > 0 ? "+" : "") + juce::String (value); }

    void commit()
    {
        const auto digits = getText().trim().removeCharacters ("+");
        if (digits.isNotEmpty() && digits.containsOnly ("-0123456789"))
            setter (juce::jlimit (low, high, digits.getIntValue()));
        setText (formatted (getter()), false);
    }
};

// MARK: - Inspector

class PianoRollView::Inspector : public juce::Component
{
public:
    explicit Inspector (PianoRollController& c) : controller (c)
    {
        auto addCombo = [this] (juce::ComboBox& box)
        {
            styleCombo (box);
            addAndMakeVisible (box);
        };
        for (auto* box : { &division, &fixedDivision })
        {
            for (const int d : PianoRollController::divisions)
                box->addItem ("1/" + juce::String (d), d);
            addCombo (*box);
        }
        for (auto* box : { &triplet, &fixedTriplet })
        {
            box->addItem (tr ("Straight"), 1);
            box->addItem (tr ("Triplet"), 2);
            addCombo (*box);
        }
        division.onChange = [this] { controller.gridDivision = division.getSelectedId(); controller.changed(); };
        triplet.onChange = [this] { controller.isTripletGrid = triplet.getSelectedId() == 2; controller.changed(); };
        fixedDivision.onChange = [this] { controller.fixedLengthDivision = fixedDivision.getSelectedId(); };
        fixedTriplet.onChange = [this] { controller.fixedLengthIsTriplet = fixedTriplet.getSelectedId() == 2; };

        auto field = [this] (int lo, int hi, bool isSigned, int& value)
        {
            auto f = std::make_unique<NumberField> (lo, hi, isSigned, [&value] { return value; }, [this, &value] (int v) { value = v; showSliders(); });
            addAndMakeVisible (*f);
            fields.push_back (std::move (f));
            return fields.back().get();
        };
        defaultVelocity = field (1, 127, false, controller.defaultVelocity);
        quantizeStrength = field (1, 100, false, controller.quantizeStrength);
        quantizeSwing = field (0, PianoRollController::maximumQuantizeSwing, false, controller.quantizeSwing);
        fixedVelocity = field (1, 127, false, controller.fixedVelocity);
        velocityScale = field (1, 400, false, controller.velocityScalePercent);
        velocityOffset = field (-127, 127, true, controller.velocityOffset);
        transpose = field (-48, 48, true, controller.transposeSemitones);
        swingVelocityDown = field (0, 127, false, controller.swingVelocityDown);
        swingVelocityUp = field (0, 127, false, controller.swingVelocityUp);
        swingStartEarlier = field (0, 128, false, controller.swingStartEarlier);
        swingStartLater = field (0, 128, false, controller.swingStartLater);
        auto slider = [this] (juce::Slider& s, int lo, int hi, int& value, NumberField* number)
        {
            styleSlider (s);
            s.setRange (lo, hi, 1.0);
            s.onValueChange = [&s, &value, number] { value = juce::roundToInt (s.getValue()); number->show(); };
            addAndMakeVisible (s);
            sliders.push_back ({ &s, &value });
        };
        slider (velocitySlider, 1, 127, controller.defaultVelocity, defaultVelocity);
        slider (strengthSlider, 1, 100, controller.quantizeStrength, quantizeStrength);
        slider (swingSlider, 0, PianoRollController::maximumQuantizeSwing, controller.quantizeSwing, quantizeSwing);
        const auto swingHelp = tr ("Delays every second grid line (0: straight, 33: triplet feel, 50: dotted)");
        quantizeSwing->setTooltip (swingHelp);
        swingSlider.setTooltip (swingHelp);
        swingStartEarlier->setTooltip (tr ("In 1/128 of a bar"));
        swingStartLater->setTooltip (tr ("In 1/128 of a bar"));

        auto button = [this] (const juce::String& text, std::function<void()> action)
        {
            auto b = std::make_unique<juce::TextButton> (text);
            styleButton (*b);
            b->onClick = std::move (action);
            addAndMakeVisible (*b);
            buttons.push_back (std::move (b));
            return buttons.back().get();
        };
        fixedLength = button (tr ("Fixed Length"), [this] { controller.applyFixedLength(); });
        removeOverlaps = button (tr ("Remove Overlaps"), [this] { controller.removeOverlaps(); });
        legatoButton = button (tr ("Legato"), [this] { controller.applyLegato(); });
        legatoButton->setTooltip (tr ("Ends each selected note where the next one starts"));
        fixedButton = button (tr ("Fixed"), [this] { controller.applyFixedVelocity(); });
        scaleButton = button (tr ("Scale"), [this] { controller.applyVelocityScale(); });
        offsetButton = button (tr ("Offset"), [this] { controller.applyVelocityOffset(); });
        transposeButton = button (tr ("Apply Transpose"), [this] { controller.transposeSelection (controller.transposeSemitones); });
        octaveDown = button ("-12", [this] { controller.transposeSelection (-12); });
        octaveUp = button ("+12", [this] { controller.transposeSelection (12); });
        swingButton = button (tr ("Apply Swing"), [this] { controller.applySwing(); });
        refresh();
    }

    int preferredHeight() const { return contentHeight; }

    void refresh()
    {
        division.setSelectedId (controller.gridDivision, juce::dontSendNotification);
        triplet.setSelectedId (controller.isTripletGrid ? 2 : 1, juce::dontSendNotification);
        fixedDivision.setSelectedId (controller.fixedLengthDivision, juce::dontSendNotification);
        fixedTriplet.setSelectedId (controller.fixedLengthIsTriplet ? 2 : 1, juce::dontSendNotification);
        for (auto& f : fields)
            f->show();
        showSliders();
        // Everything below the default velocity changes the selected notes (nothing without a selection).
        const bool enabled = controller.hasSelection();
        for (auto& b : buttons)
            b->setEnabled (enabled);
        const bool drums = controller.drumKit() != nullptr;
        if (drums != showsDrums || swingSlider.isVisible() == controller.isTripletGrid)
        {
            showsDrums = drums;
            resized();
        }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (rgb (0.13, 0.14, 0.16));
        if (auto* t = controller.track())
        {
            g.setColour (colour (t->color));
            g.fillRect (10, 12, 4, 16);
            g.setColour (white (0.9));
            g.setFont (uiFont (11.0f, true));
            g.drawText (t->name, 19, 10, getWidth() - 29, 20, juce::Justification::centredLeft, true);
        }
        for (const auto& [text, r, isSection] : labels)
        {
            g.setColour (white (isSection ? 0.85 : 0.7));
            g.setFont (uiFont (isSection ? 11.0f : 10.0f, isSection));
            g.drawFittedText (text, r, juce::Justification::centredLeft, 1, 0.7f);   // long ones a little narrower
        }
        g.setColour (white (0.15));
        for (const int y : dividers)
            g.fillRect (10, y, getWidth() - 20, 1);
    }

    void resized() override
    {
        labels.clear();
        dividers.clear();
        const int left = 10, width = getWidth() - 20;
        int y = 36;
        auto section = [&] (const juce::String& text)
        {
            labels.push_back ({ text, { left, y, width, 16 }, true });
            y += 20;
        };
        auto caption = [&] (const juce::String& text)
        {
            labels.push_back ({ text, { left, y, width, 14 }, false });
            y += 16;
        };
        auto divider = [&]
        {
            y += 2;
            dividers.push_back (y);
            y += 8;
        };
        auto pair = [&] (juce::Component& a, juce::Component& b)
        {
            a.setBounds (left, y, 60, 22);
            b.setBounds (left + 64, y, width - 64, 22);
            y += 28;
        };
        auto valueRow = [&] (juce::Component& field, juce::Component& b, const juce::String& suffix)
        {
            field.setBounds (left, y, 48, 22);
            if (suffix.isNotEmpty())
                labels.push_back ({ suffix, { left + 50, y, 12, 22 }, false });
            b.setBounds (left + 64, y, width - 64, 22);
            y += 28;
        };
        auto rangeRow = [&] (const juce::String& text, juce::Component& down, juce::Component& up)
        {
            caption (text);
            labels.push_back ({ juce::String::fromUTF8 ("\xe2\x88\x92"), { left, y, 10, 22 }, false });
            down.setBounds (left + 10, y, 46, 22);
            labels.push_back ({ juce::String::fromUTF8 ("\xe3\x80\x9c"), { left + 58, y, 14, 22 }, false });
            labels.push_back ({ "+", { left + 74, y, 10, 22 }, false });
            up.setBounds (left + 84, y, 46, 22);
            y += 28;
        };

        auto sliderRow = [&] (juce::Slider& s, juce::Component& field, const juce::String& suffix)
        {
            // The number lines up whether or not a unit follows it.
            const int number = left + width - 54;
            s.setBounds (left - 4, y, number - left + 2, 22);
            field.setBounds (number, y, 40, 22);
            if (suffix.isNotEmpty())
                labels.push_back ({ suffix, { number + 42, y, 12, 22 }, false });
            y += 28;
        };

        section (tr ("Default Values"));
        caption (tr ("Velocity"));
        sliderRow (velocitySlider, *defaultVelocity, {});
        caption (tr ("Note Length / Quantize"));
        pair (division, triplet);
        caption (tr ("Quantize Strength"));
        sliderRow (strengthSlider, *quantizeStrength, "%");
        // The triplet grid has no swing.
        swingSlider.setVisible (! controller.isTripletGrid);
        quantizeSwing->setVisible (! controller.isTripletGrid);
        if (! controller.isTripletGrid)
        {
            caption (tr ("Quantize Swing"));
            sliderRow (swingSlider, *quantizeSwing, "%");
        }

        divider();
        section (tr ("Note Length Adjustment"));
        pair (fixedDivision, fixedTriplet);
        fixedLength->setBounds (left, y, (width - 4) / 2, 24);
        removeOverlaps->setBounds (left + (width + 4) / 2, y, (width - 4) / 2, 24);
        y += 28;
        legatoButton->setBounds (left, y, width, 24);
        y += 30;

        divider();
        section (tr ("Velocity Adjustment"));
        valueRow (*fixedVelocity, *fixedButton, {});
        valueRow (*velocityScale, *scaleButton, "%");
        valueRow (*velocityOffset, *offsetButton, {});

        // On a drum kit a pitch is a kind of hit, so there is nothing to transpose.
        for (auto* c : std::initializer_list<juce::Component*> { transpose, transposeButton, octaveDown, octaveUp })
            c->setVisible (! showsDrums);
        if (! showsDrums)
        {
            divider();
            section (tr ("Transpose"));
            valueRow (*transpose, *transposeButton, {});
            divider();
            section (tr ("Octave Shift"));
            octaveDown->setBounds (left, y, (width - 4) / 2, 24);
            octaveUp->setBounds (left + (width + 4) / 2, y, (width - 4) / 2, 24);
            y += 30;
        }

        divider();
        section (tr ("Swing Adjustment"));
        rangeRow (tr ("Velocity"), *swingVelocityDown, *swingVelocityUp);
        rangeRow (tr ("Start"), *swingStartEarlier, *swingStartLater);
        swingButton->setBounds (left, y, width, 24);
        y += 34;
        contentHeight = y;
    }

private:
    PianoRollController& controller;
    juce::ComboBox division, triplet, fixedDivision, fixedTriplet;
    juce::Slider velocitySlider, strengthSlider, swingSlider;
    std::vector<std::pair<juce::Slider*, int*>> sliders;   // with their values
    std::vector<std::unique_ptr<NumberField>> fields;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
    NumberField *defaultVelocity = nullptr, *quantizeStrength = nullptr, *quantizeSwing = nullptr, *fixedVelocity = nullptr, *velocityScale = nullptr, *velocityOffset = nullptr,
                *transpose = nullptr, *swingVelocityDown = nullptr, *swingVelocityUp = nullptr,
                *swingStartEarlier = nullptr, *swingStartLater = nullptr;
    juce::TextButton *fixedLength = nullptr, *removeOverlaps = nullptr, *legatoButton = nullptr, *fixedButton = nullptr, *scaleButton = nullptr,
                     *offsetButton = nullptr, *transposeButton = nullptr, *octaveDown = nullptr, *octaveUp = nullptr,
                     *swingButton = nullptr;
    struct Label
    {
        juce::String text;
        juce::Rectangle<int> bounds;
        bool isSection;
    };
    std::vector<Label> labels;
    std::vector<int> dividers;
    bool showsDrums = false;
    int contentHeight = 600;

    void showSliders()
    {
        for (auto& [s, value] : sliders)
            s->setValue (*value, juce::dontSendNotification);
    }
};

// MARK: - Toolbar

class PianoRollView::Toolbar : public juce::Component
{
public:
    Toolbar (ProjectState& state, PianoRollController& c) : projectState (state), controller (c)
    {
        const std::pair<PianoRollController::Tool, juce::String> tools[] = {
            { PianoRollController::Tool::arrow, tr ("Arrow Tool") },
            { PianoRollController::Tool::pencil, tr ("Pencil Tool") },
            { PianoRollController::Tool::eraser, tr ("Eraser Tool") },
        };
        for (const auto& [tool, help] : tools)
        {
            auto& b = toolButtons.emplace_back (std::make_unique<FlatButton>());
            const auto t = tool;
            b->drawFace = [this, t] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
            {
                const bool on = controller.tool == t;
                g.setColour (on ? accent : white (0.08));
                g.fillRoundedRectangle (r, 3.0f);
                const auto c = on ? juce::Colours::white : white (0.6);
                if (t == PianoRollController::Tool::arrow)
                    paintArrow (g, r.withSizeKeepingCentre (10.0f, 13.0f), c);
                else
                    icon (g, t == PianoRollController::Tool::pencil ? 0xE70F : 0xE75C, r, c, 12.0f);
            };
            b->onClick = [this, t] { controller.tool = t; controller.changed(); };
            b->setTooltip (help);
            addAndMakeVisible (*b);
        }

        quantizeButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            const bool can = controller.canQuantize();
            g.setColour (can ? orange : white (0.12));
            g.fillRoundedRectangle (r, 3.0f);
            centredText (g, "Qtz", r, can ? juce::Colours::black : white (0.35), uiFont (11.0f, true));
        };
        quantizeButton.onClick = [this] { controller.quantize(); };
        quantizeButton.setTooltip (tr ("Quantize the selected notes (Q)"));
        addAndMakeVisible (quantizeButton);

        const juce::String modeLabels[] = { "|" + juce::String::fromUTF8 ("\xe2\x86\x90"), juce::String::fromUTF8 ("\xe2\x86\x92") + "|",
                                            "|" + juce::String::fromUTF8 ("\xe2\x86\x90") + "|" };
        const juce::String modeHelp[] = { tr ("Quantize Note Starts"), tr ("Quantize Note Ends"),
                                          tr ("Quantize Note Starts, Keeping Their Length") };
        for (int i = 0; i < 3; ++i)
        {
            auto& b = modeButtons[i];
            const auto label = modeLabels[i];
            b.drawFace = [this, i, label] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
            {
                const bool on = i == 0 ? controller.quantizesStart() : i == 1 ? controller.quantizesEnd() : controller.quantizeKeepsLength();
                g.setColour (on ? cyan.withAlpha (0.85f) : white (0.08));
                g.fillRoundedRectangle (r, 3.0f);
                centredText (g, label, r, on ? juce::Colours::black : white (0.6), monoFont (10.0f, true));
            };
            b.onClick = [this, i]
            {
                if (i == 0)
                    controller.toggleQuantizeStart();
                else if (i == 1)
                    controller.toggleQuantizeEnd();
                else
                    controller.toggleQuantizeKeepsLength();
            };
            b.setTooltip (modeHelp[i]);
            addAndMakeVisible (b);
        }

        auditionButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            const bool on = controller.auditionsNotes;
            g.setColour (on ? orange : white (0.08));
            g.fillRoundedRectangle (r, 3.0f);
            icon (g, on ? 0xE767 : 0xE74F, r, on ? juce::Colours::black : white (0.6), 12.0f);
        };
        auditionButton.onClick = [this]
        {
            controller.auditionsNotes = ! controller.auditionsNotes;
            controller.changed();
        };
        addAndMakeVisible (auditionButton);

        snapButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            const bool on = projectState.snapToGrid();
            // Orange while on, as the transport bar's snap button.
            g.setColour (on ? orange : white (0.08));
            g.fillRoundedRectangle (r, 3.0f);
            icon (g, Icons::gridOn, r, on ? juce::Colours::black : white (0.6), 12.0f);
        };
        snapButton.onClick = [this] { projectState.setSnapToGrid (! projectState.snapToGrid()); };
        snapButton.setTooltip (tr ("Snap to Grid"));
        addAndMakeVisible (snapButton);

        followButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            const bool on = controller.followsArranger;
            g.setColour (on ? accent : systemButton);
            g.fillRoundedRectangle (r, 3.0f);
            auto box = r.withSizeKeepingCentre (14.0f, 12.0f);
            g.setColour (white (on ? 1.0 : 0.85));
            g.drawRoundedRectangle (box, 2.0f, 1.0f);
            centredText (g, juce::String::fromUTF8 ("\xe2\x86\x94"), box, white (on ? 1.0 : 0.85), uiFont (8.0f, true));
        };
        followButton.onClick = [this]
        {
            controller.followsArranger = ! controller.followsArranger;
            controller.changed();
        };
        followButton.setTooltip (tr ("Follow the Track View (scrolls with the playhead)"));
        addAndMakeVisible (followButton);

        chordButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            const bool on = showsChords();
            g.setColour (on ? ChordLane::boxColour.withAlpha (0.85f) : white (0.08));
            g.fillRoundedRectangle (r, 3.0f);
            paintNotes (g, r, on ? juce::Colours::white : white (0.6), 3);
        };
        chordButton.onClick = [this]
        {
            // A project without a chord track gets one, in the track view too.
            const bool on = showsChords();
            controller.setShowsChordLane (! on);
            if (! on && ! projectState.chordTrack().has_value())
                projectState.showChordTrack();
        };
        chordButton.setTooltip (tr ("Chord Track over the Piano Roll"));
        addAndMakeVisible (chordButton);

        markButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            const bool on = controller.coloursByChord();
            const float alpha = markButton.isEnabled() ? 1.0f : 0.4f;
            g.setColour (on ? red.withAlpha (0.85f) : white (0.08 * alpha));
            g.fillRoundedRectangle (r, 3.0f);
            paintNotes (g, r, on ? juce::Colours::white : white (0.6 * alpha), 1);
        };
        markButton.onClick = [this]
        {
            controller.marksNotesOutsideChords = ! controller.marksNotesOutsideChords;
            controller.changed();
        };
        markButton.setTooltip (tr ("Show Notes Outside the Chord in Red"));
        addAndMakeVisible (markButton);

        zoomOutButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool) { icon (g, Icons::zoomOut, r, white (0.75), 12.0f); };
        zoomInButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool) { icon (g, Icons::zoomIn, r, white (0.75), 12.0f); };
        zoomOutButton.onClick = [this] { controller.zoom (1.0 / 1.5); };
        zoomInButton.onClick = [this] { controller.zoom (1.5); };
        zoomOutButton.setTooltip (tr ("Zoom Out"));
        zoomInButton.setTooltip (tr ("Zoom In"));
        addAndMakeVisible (zoomOutButton);
        addAndMakeVisible (zoomInButton);
    }

    void refresh()
    {
        auditionButton.setTooltip (controller.auditionsNotes ? tr ("Audition Notes: On") : tr ("Audition Notes: Off"));
        quantizeButton.setEnabled (controller.canQuantize());
        markButton.setEnabled (controller.canColourByChord());
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (rgb (0.15, 0.16, 0.18));
        g.setColour (white (0.15));
        for (const int x : dividerXs)
            g.fillRect (x, getHeight() / 2 - 8, 1, 16);
    }

    void resized() override
    {
        dividerXs.clear();
        auto r = getLocalBounds().reduced (8, 0);
        auto place = [&] (juce::Component& c, int width)
        {
            c.setBounds (r.removeFromLeft (width).withSizeKeepingCentre (width, 20));
            r.removeFromLeft (4);
        };
        auto divider = [&]
        {
            r.removeFromLeft (4);
            dividerXs.push_back (r.getX());
            r.removeFromLeft (9);
        };
        for (auto& b : toolButtons)
            place (*b, 26);
        divider();
        place (quantizeButton, 52);
        for (auto& b : modeButtons)
            place (b, 30);
        divider();
        place (auditionButton, 26);
        divider();
        place (snapButton, 26);
        place (followButton, 26);
        divider();
        place (chordButton, 26);
        place (markButton, 26);
        zoomInButton.setBounds (r.removeFromRight (22).withSizeKeepingCentre (22, 20));
        r.removeFromRight (4);
        zoomOutButton.setBounds (r.removeFromRight (22).withSizeKeepingCentre (22, 20));
    }

private:
    ProjectState& projectState;
    PianoRollController& controller;
    std::vector<std::unique_ptr<FlatButton>> toolButtons;
    FlatButton quantizeButton, modeButtons[3], auditionButton, snapButton, followButton, chordButton, markButton, zoomOutButton, zoomInButton;
    SnapBlink snapBlink { snapButton, [this] { return projectState.snapToGrid(); } };
    std::vector<int> dividerXs;

    bool showsChords() const { return controller.showsChordLane() && projectState.chordTrack().has_value(); }

    /** A note, or a chord of several on one stem. */
    static void paintNotes (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, int count)
    {
        g.setColour (c);
        const auto box = r.withSizeKeepingCentre (8.0f, 13.0f);
        const float stem = box.getX() + 5.0f;
        for (int i = 0; i < count; ++i)
        {
            const float y = box.getBottom() - 2.0f - 4.0f * (float) i;
            juce::Path head;
            head.addEllipse (-2.9f, -1.8f, 5.8f, 3.6f);
            g.fillPath (head, juce::AffineTransform::rotation (-0.35f).translated (stem - 2.3f, y));
        }
        g.fillRect (stem - 0.5f, box.getY(), 1.2f, box.getHeight() - 2.5f);
        if (count == 1)
        {
            juce::Path flag;
            flag.startNewSubPath (stem, box.getY());
            flag.quadraticTo (stem + 0.5f, box.getY() + 2.5f, stem + 3.6f, box.getY() + 5.8f);
            g.strokePath (flag, juce::PathStrokeType (1.4f));
        }
    }

    /** The arrow tool's pointer (cursorarrow). */
    static void paintArrow (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
    {
        juce::Path p;
        const float x = r.getX(), y = r.getY(), w = r.getWidth(), h = r.getHeight();
        p.startNewSubPath (x, y);
        p.lineTo (x, y + h * 0.82f);
        p.lineTo (x + w * 0.3f, y + h * 0.6f);
        p.lineTo (x + w * 0.5f, y + h);
        p.lineTo (x + w * 0.68f, y + h * 0.92f);
        p.lineTo (x + w * 0.48f, y + h * 0.55f);
        p.lineTo (x + w * 0.85f, y + h * 0.55f);
        p.closeSubPath();
        g.setColour (c);
        g.fillPath (p);
    }
};

// MARK: - Canvas

/** Keyboard (left), ruler (top), note grid and the lane (bottom) in one
    component that scrolls itself: the wheel scrolls, Ctrl-wheel (or the wheel
    over the ruler) zooms in time and Alt-wheel zooms the rows; the scroll bar
    under it scrolls in time, the one at the right edge scrolls the rows. C3 is
    MIDI note 60. */
class PianoRollView::Canvas : public juce::Component
{
public:
    static constexpr float keyboardWidth = 52.0f;
    /** A drum instrument's column: the drum's name, then its hits. */
    static constexpr float drumKeyWidth = 164.0f;
    static constexpr float drumNameWidth = 66.0f;
    static constexpr float rulerHeight = 22.0f;
    /** The lane below the notes: its normal height, and half to twice of it. */
    static constexpr float defaultLaneHeight = 80.0f, minimumLaneHeight = 40.0f, maximumLaneHeight = 160.0f;
    static constexpr float laneTabHeight = 18.0f;
    static constexpr float edgeZone = 5.0f;
    static constexpr float velocityDotGrabRadius = 5.0f;

    /** The scroll bars follow (time in ticks, rows in pixels). */
    std::function<void()> onScrollChanged;
    /** 30 times a second while shown (the chord row's playhead follows). */
    std::function<void()> onPlayheadTick;

    Canvas (ProjectState& state, PianoRollController& c) : projectState (state), controller (c), outsideClicks (*this)
    {
        setWantsKeyboardFocus (true);
        setMouseClickGrabsKeyboardFocus (true);
        laneHeight = juce::jlimit (minimumLaneHeight, maximumLaneHeight,
                                   (float) AppSettings::get().properties().getDoubleValue (AppSettings::pianoRollLaneHeightKey, defaultLaneHeight));
        playheadTimer.callback = [this] { playheadTick(); };
        playheadTimer.startTimerHz (30);
        velocityAuditionTimer.callback = [this] { playVelocityAudition(); };
        // A click elsewhere in the window gives the edit keys back to the arranger.
        juce::Desktop::getInstance().addGlobalMouseListener (&outsideClicks);
    }

    ~Canvas() override
    {
        juce::Desktop::getInstance().removeGlobalMouseListener (&outsideClicks);
        stopVelocityAudition();
        controller.hasKeyFocus = false;
    }

    float keyWidth() const { return drumLayout != nullptr ? drumKeyWidth : keyboardWidth; }
    double scrollTickValue() const { return scrollTick; }
    double pixelsPerTick() const { return (double) ppt(); }
    double visibleTicks() const { return (double) gridRect().getWidth() / std::max ((double) ppt(), 1e-9); }

    /** Ticks the scroll bar spans: past the clip's end (half a view more), or to the view's right edge. */
    double scrollableTicks() const
    {
        auto* c = controller.clip();
        const double clipEnd = c != nullptr ? (double) NoteEditing::endTick (*c) : 0.0;
        return std::max (clipEnd + visibleTicks() / 2.0, scrollTick + visibleTicks());
    }

    void scrollFromBar (double tick)
    {
        if (std::abs (tick - scrollTick) < 0.5)
            return;
        controller.followsArranger = false;
        scrollTick = tick;
        clampScroll();
        repaint();
    }

    double rowsHeight() const { return (double) rowCount() * rowHeight(); }
    double rowsScroll() const { return scrollY; }
    juce::Rectangle<float> rowsArea() const { return gridRect(); }

    void scrollRowsFromBar (double y)
    {
        if (std::abs ((float) y - scrollY) < 0.1f)
            return;
        scrollY = (float) y;
        clampScroll();
        repaint();
    }

    double playheadGridX() const { return ((double) playheadTickValue() - scrollTick) * (double) ppt(); }

    juce::Colour playheadColour() const
    {
        const auto& engine = projectState.engine();
        return engine.isRecording() ? red : engine.isPlaying() ? green : orange;
    }

    void contentDidChange()
    {
        if (handledScrollRequest != controller.scrollRequest())
        {
            handledScrollRequest = controller.scrollRequest();
            needsFit = true;
            juce::Component::SafePointer<Canvas> self (this);
            juce::MessageManager::callAsync ([self] { if (self != nullptr) self->fitIfNeeded(); });
        }
        refreshDrumLayout();
        controller.refreshUsedLanes();
        clampScroll();
        repaint();
    }

    void resized() override
    {
        clampScroll();
        fitIfNeeded();
    }

    void focusGained (FocusChangeType) override { controller.hasKeyFocus = true; }
    void focusLost (FocusChangeType) override { controller.hasKeyFocus = false; }

    // MARK: Painting

    void paint (juce::Graphics& g) override
    {
        g.fillAll (rgb (0.09, 0.10, 0.11));
        refreshDrumLayout();
        refreshChordTones();
        auto* clip = controller.clip();
        if (clip == nullptr)
            return;
        const auto grid = gridRect();
        const auto& map = projectState.tempoMap();
        drawnTempoMap = map;

        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (grid.toNearestInt());
            if (drumLayout != nullptr)
                drawDrumRows (g, *drumLayout, grid);
            else
            {
                // Rows: black keys darker, a line under each C.
                const int firstPitch = pitchAtY (grid.getBottom());
                const int lastPitch = pitchAtY (grid.getY());
                for (int pitch = firstPitch; pitch <= lastPitch; ++pitch)
                {
                    const float rowY = yOfPitch (pitch);
                    g.setColour (juce::Colour::greyLevel (isBlackKey (pitch) ? 0.10f : 0.14f));
                    g.fillRect (grid.getX(), rowY, grid.getWidth(), rowHeight());
                    if (pitch % 12 == 0)
                    {
                        g.setColour (juce::Colour::greyLevel (0.28f));
                        g.fillRect (grid.getX(), rowY + rowHeight() - 1.0f, grid.getWidth(), 1.0f);
                    }
                }
            }
            // Outside the clip is shaded.
            g.setColour (black (0.28));
            const float clipLeft = xOfTick (clip->startTick);
            const float clipRight = xOfTick (NoteEditing::endTick (*clip));
            g.fillRect (grid.getX(), grid.getY(), std::max (0.0f, clipLeft - grid.getX()), grid.getHeight());
            g.fillRect (clipRight, grid.getY(), std::max (0.0f, grid.getRight() - clipRight), grid.getHeight());
            drawEmptyRanges (g, grid);
            drawTimeLines (g, grid, map);

            const float fontSize = juce::jlimit (7.0f, 10.0f, rowHeight() - 3.0f);
            drawOtherClips (g, grid, fontSize);
            for (const int index : shownNotes (*clip))
            {
                const auto r = noteRect (index, *clip);
                if (! r.intersects (grid))
                    continue;
                const auto& note = clip->notes[(size_t) index];
                drawNote (g, note, r, noteColour (note, *clip), note.isMuted ? 0.25f : 0.9f,
                          controller.selection.count (index) > 0, fontSize);
            }
            if (drag.kind == Drag::rubberBand)
                drawSelectionFrame (g);
        }

        drawRuler (g, map, *clip);
        if (drumLayout != nullptr)
            drawDrumKeys (g, *drumLayout, grid);
        else
            drawKeyboard (g, grid);
        drawLane (g, *clip, map);
        drawPlayhead (g);
        drawNoteTip (g, *clip);
    }

    // MARK: Mouse

    void mouseMove (const juce::MouseEvent& e) override
    {
        updateCursor (e.position);
        updateHover (e.position);
    }

    void mouseExit (const juce::MouseEvent&) override { updateHover ({}); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        grabKeyboardFocus();
        hoveredNote.reset();
        const auto point = e.position;
        if (e.mods.isPopupMenu())
        {
            showMenu (point);
            return;
        }
        if (controller.clip() != nullptr && laneTabMouseDown (point))
            return;
        // Changes the view only, so it also works while recording.
        if (controller.clip() != nullptr && laneTabLayout().handle.contains (point))
        {
            drag = {};
            drag.kind = Drag::laneResize;
            drag.startY = point.y;
            drag.startHeight = velocityHeight();
            return;
        }
        const auto grid = gridRect();
        // Folding changes the view only, so it also works while recording.
        if (drumLayout != nullptr && controller.clip() != nullptr && point.x < drumNameWidth
            && point.y >= grid.getY() && point.y <= grid.getBottom())
        {
            if (isOnRow (point.y))
            {
                const auto& group = drumLayout->groups[(size_t) drumLayout->rows[(size_t) rowAtY (point.y)].group];
                controller.toggleDrumFolded (group.id);
                refreshDrumLayout();
                clampScroll();
                repaint();
            }
            return;
        }
        auto* clip = controller.clip();
        if (clip == nullptr || isLocked())
            return;
        const bool shift = e.mods.isShiftDown();
        const bool alt = e.mods.isAltDown();

        if (point.y < rulerHeight && point.x >= keyWidth())
        {
            drag = {};
            drag.kind = Drag::ruler;
            locatePlayhead (point.x);
            return;
        }
        if (point.x < keyWidth() && point.y >= grid.getY() && point.y <= grid.getBottom())
        {
            if (! isOnRow (point.y))
                return;
            const int pitch = pitchAtY (point.y);
            drag = {};
            drag.kind = Drag::keyboard;
            drag.pitch = pitch;
            controller.startAudition (pitch, controller.defaultVelocity);
            repaint();
            return;
        }
        const auto lane = velocityRect();
        if (lane.contains (point) && controller.lane != Lane::velocity)
        {
            controllerLaneMouseDown (point, alt, shift, *clip);
            return;
        }
        if (lane.contains (point))
        {
            if (! alt)
                if (auto index = velocityDot (point, *clip))
                {
                    const auto targets = controller.selection.count (*index) > 0 ? controller.validSelection() : std::vector<int> { *index };
                    controller.beginEdit();
                    drag = {};
                    drag.kind = Drag::velocityNote;
                    drag.index = *index;
                    drag.startY = point.y;
                    for (const int i : targets)
                        drag.velocityOriginals[i] = clip->notes[(size_t) i].velocity;
                    startVelocityAudition (clip->notes[(size_t) *index].pitch);
                    repaint();
                    return;
                }
            // Beside the dots the arrow selects; the pencil sets velocities.
            if (controller.tool == PianoRollController::Tool::arrow && ! alt)
            {
                drag = {};
                drag.kind = Drag::velocityBand;
                drag.start = drag.current = point;
                drag.base = shift ? controller.selection : std::set<int> {};
                if (! shift)
                    controller.selection.clear();
                controller.changed();
                repaint();
                return;
            }
            controller.beginEdit();
            const int value = velocityAtY (point.y);
            drag = {};
            if (alt)
            {
                drag.kind = Drag::velocityLine;
                drag.startX = point.x;
                drag.startValue = value;
                drag.current = point;
                for (const int i : velocityTargets (*clip))
                    drag.velocityOriginals[i] = clip->notes[(size_t) i].velocity;
                return;
            }
            setVelocities ({ point.x, value }, { point.x, value }, *clip, 4.0f);
            drag.kind = Drag::velocity;
            drag.lastX = point.x;
            drag.lastValue = value;
            controller.editing();
            return;
        }
        if (! grid.contains (point))
            return;
        const auto hit = noteAt (point);
        const auto mouseTick = tickAtX (point.x);

        switch (controller.tool)
        {
            case PianoRollController::Tool::arrow:
                if (hit.has_value())
                {
                    if (shift)
                    {
                        toggleSelection (hit->first);
                        controller.changed();
                        return;
                    }
                    if (controller.selection.count (hit->first) == 0)
                        controller.selection = { hit->first };
                    controller.beginEdit();
                    clip = controller.clip();
                    if (alt)
                    {
                        // Copies of the selected notes stay where they are while the originals move.
                        for (const int i : controller.validSelection())
                            clip->notes.push_back (clip->notes[(size_t) i]);
                    }
                    drag = {};
                    for (const int i : controller.validSelection())
                        drag.originals[i] = clip->notes[(size_t) i];
                    const auto& note = clip->notes[(size_t) hit->first];
                    controller.audition (note.pitch, note.velocity);
                    drag.anchor = hit->first;
                    drag.startTick = mouseTick;
                    drag.kind = hit->second == 1 ? Drag::resizeEnd : hit->second == -1 ? Drag::resizeStart : Drag::move;
                    drag.startPitch = pitchAtY (point.y);
                    drag.startRow = rowAtY (point.y);
                    drag.lastPitchDelta = 0;
                }
                else if (e.getNumberOfClicks() == 2)
                {
                    // Outside the clip (shaded): the track's clip there, or a new
                    // one, as a double-click on the arranger's lane.
                    if (mouseTick < clip->startTick || mouseTick >= NoteEditing::endTick (*clip))
                    {
                        drag = {};
                        projectState.openOrCreateMIDIClip (controller.trackID(), mouseTick);
                        return;
                    }
                    addNote (point, *clip);
                }
                else
                {
                    drag = {};
                    drag.kind = Drag::rubberBand;
                    drag.start = drag.current = point;
                    drag.base = shift ? controller.selection : std::set<int> {};
                    if (! shift)
                        controller.selection.clear();
                }
                break;
            case PianoRollController::Tool::pencil:
                // On a note too: the new note may overlap it.
                addNote (point, *clip);
                break;
            case PianoRollController::Tool::eraser:
                controller.beginEdit();
                drag = {};
                drag.kind = Drag::erase;
                if (hit.has_value())
                    controller.deleteNotes ({ hit->first });
                controller.editing();
                break;
        }
        controller.changed();
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        auto* clip = controller.clip();
        if (clip == nullptr || e.mods.isPopupMenu())
            return;
        const auto point = e.position;
        const auto mouseTick = tickAtX (point.x);
        bool edited = true;
        switch (drag.kind)
        {
            case Drag::none:
            case Drag::keyboard:
                edited = false;
                break;
            case Drag::ruler:
                locatePlayhead (point.x);
                edited = false;
                break;
            case Drag::laneResize:
                laneHeight = juce::jlimit (minimumLaneHeight, maximumLaneHeight, drag.startHeight + drag.startY - point.y);
                clampScroll();
                edited = false;
                break;
            case Drag::move:
            {
                auto anchorIt = drag.originals.find (drag.anchor);
                if (anchorIt == drag.originals.end())
                    return;
                const auto anchorNote = anchorIt->second;
                const auto anchorStart = NoteEditing::timelineTick (*clip, anchorNote.startTick);
                auto earliest = anchorStart;
                for (const auto& [i, n] : drag.originals)
                    earliest = std::min (earliest, NoteEditing::timelineTick (*clip, n.startTick));
                const auto tickDelta = std::max (-earliest, controller.snapped (anchorStart + mouseTick - drag.startTick) - anchorStart);
                int delta = 0;
                std::function<int (const MIDINote&)> moved;
                if (drumLayout != nullptr)
                {
                    // By rows. A note that stays on its row keeps its pitch (on a folded drum the row holds several).
                    int lowRow = (int) drumLayout->rows.size(), highRow = 0;
                    for (const auto& [i, n] : drag.originals)
                    {
                        lowRow = std::min (lowRow, drumLayout->rowOfPitch (n.pitch));
                        highRow = std::max (highRow, drumLayout->rowOfPitch (n.pitch));
                    }
                    delta = std::max (-lowRow, std::min ((int) drumLayout->rows.size() - 1 - highRow, rowAtY (point.y) - drag.startRow));
                    auto* layout = drumLayout.get();
                    moved = [layout, delta] (const MIDINote& n)
                    {
                        return delta == 0 ? n.pitch : layout->rows[(size_t) (layout->rowOfPitch (n.pitch) + delta)].pitch;
                    };
                }
                else
                {
                    int low = 127, high = 0;
                    for (const auto& [i, n] : drag.originals)
                    {
                        low = std::min (low, n.pitch);
                        high = std::max (high, n.pitch);
                    }
                    delta = std::max (-low, std::min (127 - high, pitchAtY (point.y) - drag.startPitch));
                    moved = [delta] (const MIDINote& n) { return n.pitch + delta; };
                }
                for (const auto& [i, original] : drag.originals)
                    if (i < (int) clip->notes.size())
                    {
                        clip->notes[(size_t) i].startTick = original.startTick + tickDelta;
                        clip->notes[(size_t) i].pitch = moved (original);
                    }
                if (delta != drag.lastPitchDelta)
                {
                    controller.audition (moved (anchorNote), anchorNote.velocity);
                    drag.lastPitchDelta = delta;
                }
                break;
            }
            case Drag::resizeEnd:
            {
                auto anchorIt = drag.originals.find (drag.anchor);
                if (anchorIt == drag.originals.end())
                    return;
                const auto anchorEnd = NoteEditing::timelineTick (*clip, anchorIt->second.startTick + anchorIt->second.lengthTicks);
                const auto delta = controller.snapped (anchorEnd + mouseTick - drag.startTick) - anchorEnd;
                const juce::int64 shortest = controller.snapsToGrid() ? controller.gridTicks() : 10;
                for (const auto& [i, original] : drag.originals)
                    if (i < (int) clip->notes.size())
                        clip->notes[(size_t) i].lengthTicks = std::max (std::min (shortest, original.lengthTicks), original.lengthTicks + delta);
                break;
            }
            case Drag::resizeStart:
            {
                auto anchorIt = drag.originals.find (drag.anchor);
                if (anchorIt == drag.originals.end())
                    return;
                const auto anchorStart = NoteEditing::timelineTick (*clip, anchorIt->second.startTick);
                const auto delta = controller.snapped (anchorStart + mouseTick - drag.startTick) - anchorStart;
                for (const auto& [i, original] : drag.originals)
                    if (i < (int) clip->notes.size())
                    {
                        const auto shift = std::min (delta, original.lengthTicks - 10);
                        auto& n = clip->notes[(size_t) i];
                        n.startTick = std::max<juce::int64> (0, original.startTick + shift);
                        n.lengthTicks = original.startTick + original.lengthTicks - n.startTick;
                    }
                break;
            }
            case Drag::rubberBand:
            {
                drag.current = point;
                const auto band = juce::Rectangle<float> (drag.start, point);
                auto selection = drag.base;
                for (const int i : shownNotes (*clip))
                    if (noteRect (i, *clip).intersects (band))
                        selection.insert (i);
                controller.selection = std::move (selection);
                controller.changed();
                edited = false;
                break;
            }
            case Drag::velocityBand:
            {
                drag.current = point;
                const auto band = juce::Rectangle<float> (drag.start, point);
                auto selection = drag.base;
                for (const int i : shownNotes (*clip))
                    if (band.contains (velocityDotCentre (clip->notes[(size_t) i], *clip)))
                        selection.insert (i);
                controller.selection = std::move (selection);
                controller.changed();
                edited = false;
                break;
            }
            case Drag::erase:
                if (auto hit = noteAt (point))
                    controller.deleteNotes ({ hit->first });
                break;
            case Drag::velocity:
            {
                const int value = velocityAtY (point.y);
                setVelocities ({ drag.lastX, drag.lastValue }, { point.x, value }, *clip, 2.0f);
                drag.lastX = point.x;
                drag.lastValue = value;
                break;
            }
            case Drag::velocityNote:
            {
                // Always from the velocities at the press, so notes that
                // reached the top or bottom get their proportion back.
                const float change = (drag.startY - point.y) / (velocityRect().getHeight() - 4.0f) * 127.0f;
                for (const auto& [i, v] : NoteEditing::scaledVelocities (drag.velocityOriginals, drag.index, juce::roundToInt (change)))
                    if (i < (int) clip->notes.size())
                        clip->notes[(size_t) i].velocity = v;
                break;
            }
            case Drag::velocityLine:
                // Notes the line no longer covers go back to their velocity.
                for (const auto& [i, v] : drag.velocityOriginals)
                    if (i < (int) clip->notes.size())
                        clip->notes[(size_t) i].velocity = v;
                setVelocities ({ drag.startX, drag.startValue }, { point.x, velocityAtY (point.y) }, *clip, 2.0f);
                drag.current = point;
                break;
            case Drag::laneDraw:
            {
                const std::pair<juce::int64, int> next { contentTickAtX (point.x, *clip), laneValueAtY (point.y) };
                setLaneLine (drag.laneLast, next, clip->events, *clip);
                drag.laneLast = next;
                break;
            }
            case Drag::laneLine:
                setLaneLine (drag.laneStart, { contentTickAtX (point.x, *clip), laneValueAtY (point.y) }, drag.eventOriginals, *clip, true);
                break;
            case Drag::laneErase:
                eraseLaneEvents (drag.lastX, point.x, *clip);
                drag.lastX = point.x;
                break;
            case Drag::laneBand:
            {
                drag.current = point;
                const auto band = laneBandReach (juce::Rectangle<float> (drag.start, point));
                auto points = drag.base;
                for (const auto& [index, event] : NoteEditing::laneEvents (controller.lane, *clip))
                    if (band.contains (lanePointCentre (event, *clip)))
                        points.insert (index);
                controller.setSelectedLanePoints (points);
                edited = false;
                break;
            }
            case Drag::lanePoints:
            {
                if (! drag.movesTime.has_value())
                {
                    // The first 3 pixels decide between time and value, so one
                    // does not disturb the other.
                    const float dx = std::abs (point.x - drag.start.x), dy = std::abs (point.y - drag.start.y);
                    if (std::max (dx, dy) < 3.0f)
                        return;
                    drag.movesTime = dx >= dy;
                }
                const auto& anchor = drag.eventOriginals[(size_t) drag.index];
                if (*drag.movesTime)
                {
                    // The dragged point goes to the grid, as a dragged note does.
                    const auto origin = NoteEditing::timelineTick (*clip, anchor.tick);
                    const auto moved = (juce::int64) std::llround ((double) (point.x - drag.start.x) / controller.pixelsPerTick);
                    controller.moveLanePoints (drag.base, drag.eventOriginals, controller.snapped (origin + moved) - origin);
                }
                else
                    controller.changeLanePoints (drag.base, drag.eventOriginals,
                                                 laneValueAtY (point.y) - NoteEditing::laneValue (controller.lane, anchor));
                break;
            }
        }
        if (edited)
            controller.editing();
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;
        switch (drag.kind)
        {
            case Drag::velocityNote:
                stopVelocityAudition();
                controller.endEdit();
                break;
            case Drag::move: case Drag::resizeEnd: case Drag::resizeStart: case Drag::erase:
            case Drag::velocity: case Drag::velocityLine:
            case Drag::laneDraw: case Drag::laneLine: case Drag::laneErase: case Drag::lanePoints:
                controller.endEdit();
                break;
            case Drag::keyboard:
                controller.stopAudition (drag.pitch);
                break;
            case Drag::laneResize:
                AppSettings::get().properties().setValue (AppSettings::pianoRollLaneHeightKey, (double) laneHeight);
                break;
            case Drag::none: case Drag::rubberBand: case Drag::velocityBand: case Drag::laneBand: case Drag::ruler:
                break;
        }
        drag = {};
        refreshDrumLayout();
        clampScroll();
        repaint();
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        const auto point = e.position;
        const float pixels = 256.0f;
        // On the lane tabs it scrolls them, when they do not all fit.
        const float laneTop = velocityRect().getY();
        if (controller.clip() != nullptr && point.y >= laneTop - laneTabHeight && point.y < laneTop)
        {
            scrollLaneTabs (-(wheel.deltaX + wheel.deltaY) * pixels);
            return;
        }
        // On the ruler the wheel zooms in time, as in the track view.
        if (e.mods.isCtrlDown() || point.y < rulerHeight)
        {
            const double anchor = scrollTick + (double) (point.x - keyWidth()) / ppt();
            controller.zoom (std::pow (1.01, (double) wheel.deltaY * 80.0));
            scrollTick = anchor - (double) (point.x - keyWidth()) / ppt();
        }
        else if (e.mods.isAltDown())
        {
            const double anchorRow = (double) (point.y - rulerHeight + scrollY) / rowHeight();
            controller.zoomRows (std::pow (1.01, (double) wheel.deltaY * 80.0));
            scrollY = (float) (anchorRow * rowHeight()) - (point.y - rulerHeight);
        }
        else
        {
            const float dx = e.mods.isShiftDown() ? wheel.deltaY : wheel.deltaX;
            const float dy = e.mods.isShiftDown() ? 0.0f : wheel.deltaY;
            if (dx != 0.0f)
                controller.followsArranger = false;
            scrollTick -= (double) (dx * pixels) / ppt();
            scrollY -= dy * pixels;
        }
        clampScroll();
        repaint();
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (isLocked() || controller.clip() == nullptr)
            return false;
        const auto mods = key.getModifiers();
        const int code = key.getKeyCode();
        if ((code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey) && ! mods.isAnyModifierKeyDown())
        {
            controller.deleteSelection();
            return true;
        }
        if ((code == juce::KeyPress::upKey || code == juce::KeyPress::downKey) && ! mods.isCtrlDown())
        {
            const int direction = code == juce::KeyPress::upKey ? 1 : -1;
            if (drumLayout != nullptr)
                moveSelectionToVariation (-direction, mods.isAltDown());
            else
                controller.transposeSelection (direction * (mods.isShiftDown() ? 12 : 1));
            repaint();
            return true;
        }
        // Without a selection ← stays the rewind key.
        if ((code == juce::KeyPress::leftKey || code == juce::KeyPress::rightKey) && ! mods.isCtrlDown()
            && (controller.hasSelection() || ! controller.selectedLanePoints().empty()))
        {
            // One grid step, with Shift a bar, with Alt a fine step.
            const auto step = mods.isAltDown() ? PianoRollController::fineMoveTicks
                            : mods.isShiftDown() ? barStep (code == juce::KeyPress::rightKey ? 1 : -1) : controller.gridTicks();
            controller.moveSelection (code == juce::KeyPress::rightKey ? step : -step);
            repaint();
            return true;
        }
        if ((code == 'Q' || code == 'q') && ! mods.isAnyModifierKeyDown())
        {
            controller.quantize();
            return true;
        }
        return false;
    }

private:
    ProjectState& projectState;
    PianoRollController& controller;

    /** One bar of the meter where the selection starts. */
    juce::int64 barStep (int direction) const
    {
        const auto* clip = controller.clip();
        if (clip == nullptr)
            return MIDITiming::ticksPerBar ({});
        std::optional<juce::int64> first;
        for (const int index : controller.selection)
            if (index >= 0 && index < (int) clip->notes.size())
            {
                const auto start = NoteEditing::timelineTick (*clip, clip->notes[(size_t) index].startTick);
                first = std::min (first.value_or (start), start);
            }
        const auto tick = first.value_or (clip->startTick);
        return controller.ticksPerBar (direction < 0 ? tick - 1 : tick);
    }

    struct OutsideClicks : juce::MouseListener
    {
        explicit OutsideClicks (Canvas& c) : canvas (c) {}
        Canvas& canvas;
        void mouseDown (const juce::MouseEvent& e) override
        {
            auto* target = e.eventComponent;
            if (target == nullptr || ! canvas.hasKeyboardFocus (true) || target == &canvas || canvas.isParentOf (target))
                return;
            // Only clicks in the same window (not its menus or the plug-in windows).
            if (target->getTopLevelComponent() == canvas.getTopLevelComponent())
                canvas.giveAwayKeyboardFocus();
        }
    };
    OutsideClicks outsideClicks;

    double scrollTick = 0.0;
    float scrollY = 0.0f;
    float laneHeight = defaultLaneHeight;   // as dragged; see velocityHeight()
    int handledScrollRequest = -1;
    bool needsFit = false;
    FunctionTimer playheadTimer, velocityAuditionTimer;
    float lastPlayheadX = -1.0f;
    std::optional<int> hoveredNote;
    juce::Point<float> hoverPoint;
    std::unique_ptr<DrumRollLayout> drumLayout;
    std::optional<TempoMap> drawnTempoMap;
    /** The chord track's notes, while the notes are coloured by them. */
    std::optional<ChordTones> chordTones;
    /** The track's other clips as last drawn (otherClipsState). */
    std::vector<juce::int64> drawnOtherClips;
    std::optional<int> velocityAuditionPitch;
    /** How far the lane tabs are scrolled, when they do not all fit. */
    float laneTabScroll = 0.0f;
    mutable std::map<juce::String, float> laneTabWidths;

    struct Drag
    {
        enum Kind { none, move, resizeEnd, resizeStart, rubberBand, erase, keyboard, velocity, velocityNote, velocityBand,
                    velocityLine, ruler, laneResize, laneDraw, laneLine, laneErase, lanePoints, laneBand } kind = none;
        int anchor = 0;
        std::map<int, MIDINote> originals;
        juce::int64 startTick = 0;
        int startPitch = 0, startRow = 0, lastPitchDelta = 0;
        juce::Point<float> start, current;
        std::set<int> base;   // selected at the press; for lanePoints the points that move
        int pitch = 0, index = 0;
        float lastX = 0.0f, startY = 0.0f, startX = 0.0f, startHeight = 0.0f;
        int lastValue = 0, startValue = 0;
        std::map<int, int> velocityOriginals;
        std::pair<juce::int64, int> laneLast, laneStart;
        std::vector<MIDIChannelEvent> eventOriginals;
        std::optional<bool> movesTime;   // lanePoints: in time, or in value
    };
    Drag drag;

    // MARK: Geometry

    float ppt() const { return (float) controller.pixelsPerTick; }
    float rowHeight() const { return (float) controller.rowHeight; }
    int rowCount() const { return drumLayout != nullptr ? (int) drumLayout->rows.size() : 128; }
    bool isLocked() const { return projectState.isEditLocked(); }

    /** The lane's height on screen: one made higher than normal gives way in a low
        panel, so some rows stay in view. */
    float velocityHeight() const
    {
        const float room = (float) getHeight() - rulerHeight - laneTabHeight - 60.0f;
        return std::min (laneHeight, std::max (defaultLaneHeight, room));
    }

    juce::Rectangle<float> gridRect() const
    {
        return { keyWidth(), rulerHeight, std::max (0.0f, (float) getWidth() - keyWidth()),
                 std::max (0.0f, (float) getHeight() - rulerHeight - velocityHeight() - laneTabHeight) };
    }

    juce::Rectangle<float> velocityRect() const
    {
        return { keyWidth(), (float) getHeight() - velocityHeight(), std::max (0.0f, (float) getWidth() - keyWidth()), velocityHeight() };
    }

    float xOfTick (juce::int64 tick) const { return keyWidth() + (float) ((double) tick - scrollTick) * ppt(); }
    juce::int64 tickAtX (float x) const { return (juce::int64) std::floor (scrollTick + (double) ((x - keyWidth()) / ppt())); }
    int rowOfPitch (int pitch) const { return drumLayout != nullptr ? drumLayout->rowOfPitch (pitch) : 127 - pitch; }
    float yOfRow (int row) const { return rulerHeight + (float) row * rowHeight() - scrollY; }
    float yOfPitch (int pitch) const { return yOfRow (rowOfPitch (pitch)); }

    int rowAtY (float y) const
    {
        return juce::jlimit (0, rowCount() - 1, (int) std::floor ((y - rulerHeight + scrollY) / rowHeight()));
    }

    int pitchAtY (float y) const
    {
        const int row = rowAtY (y);
        if (drumLayout == nullptr)
            return 127 - row;
        return row < (int) drumLayout->rows.size() ? drumLayout->rows[(size_t) row].pitch : 0;
    }

    /** Whether y is on a row: the drum rows can end above the grid's bottom. */
    bool isOnRow (float y) const { return y - rulerHeight + scrollY < (float) rowCount() * rowHeight(); }

    juce::Rectangle<float> noteRect (int index, const MIDIClipDocument& clip) const
    {
        const auto& note = clip.notes[(size_t) index];
        return noteRect (note, NoteEditing::timelineTick (clip, note.startTick), note.lengthTicks);
    }

    juce::Rectangle<float> noteRect (const MIDINote& note, juce::int64 startTick, juce::int64 lengthTicks) const
    {
        const float width = std::max (3.0f, (float) lengthTicks * ppt());
        return { xOfTick (startTick), yOfPitch (note.pitch) + 1.0f, width, std::max (2.0f, rowHeight() - 1.0f) };
    }

    /** The notes on view: those inside the clip, and the ones being dragged (the clip grows
        to hold them at the end). Notes a trim or a split hides stay out: they moved with the
        clip, and looked like the notes of the clip beside it, out of place. */
    std::vector<int> shownNotes (const MIDIClipDocument& clip) const
    {
        const bool dragging = drag.kind == Drag::move || drag.kind == Drag::resizeStart || drag.kind == Drag::resizeEnd;
        std::vector<int> result;
        for (int i = 0; i < (int) clip.notes.size(); ++i)
            if (NoteEditing::isAudible (clip, clip.notes[(size_t) i]) || (dragging && controller.selection.count (i) > 0))
                result.push_back (i);
        return result;
    }

    void clampScroll()
    {
        const float contentHeight = (float) rowCount() * rowHeight();
        scrollY = std::max (0.0f, std::min (std::max (0.0f, contentHeight - gridRect().getHeight()), scrollY));
        scrollTick = std::max (0.0, scrollTick);
        if (onScrollChanged)
            onScrollChanged();
    }

    void fitIfNeeded()
    {
        const auto grid = gridRect();
        if (! needsFit || grid.getWidth() <= 40.0f || grid.getHeight() <= 20.0f)
            return;
        needsFit = false;
        scrollToClip();
        repaint();
    }

    /** Fits the whole clip in the width (a small margin either side), its notes centred in height.
        While following the arranger, its time span stays and only the height is set. */
    void scrollToClip()
    {
        auto* clip = controller.clip();
        if (clip == nullptr)
            return;
        refreshDrumLayout();
        if (controller.followsArranger)
        {
            followArranger();
        }
        else
        {
            const float margin = 24.0f;
            const double fitted = (double) std::max (40.0f, gridRect().getWidth() - 2.0f * margin) / (double) std::max<juce::int64> (1, clip->lengthTicks);
            controller.pixelsPerTick = juce::jlimit (PianoRollController::minimumZoom, PianoRollController::maximumZoom, fitted);
            scrollTick = std::max (0.0, (double) clip->startTick - (double) (margin / ppt()));
        }
        std::optional<int> low, high;
        for (const auto& n : clip->notes)
            if (NoteEditing::isAudible (*clip, n))
            {
                const int r = rowOfPitch (n.pitch);
                low = std::min (low.value_or (r), r);
                high = std::max (high.value_or (r), r);
            }
        const int emptyMiddle = drumLayout == nullptr ? rowOfPitch (60) : 0;
        const int middle = low.has_value() ? (*low + *high) / 2 : emptyMiddle;
        scrollY = (float) middle * rowHeight() - gridRect().getHeight() / 2.0f;
        clampScroll();
        controller.changed();
    }

    /** Remakes the drum rows when they changed. Not during a move: the rows
        stay as they were at the press, even if the last note of an "Other" row leaves it. */
    void refreshDrumLayout()
    {
        if (drag.kind == Drag::move)
            return;
        auto* kit = controller.drumKit();
        if (kit == nullptr)
        {
            drumLayout.reset();
            return;
        }
        const auto pitches = controller.shownPitches();
        if (drumLayout != nullptr && drumLayout->folded == controller.foldedDrums
            && drumLayout->otherPitches == DrumRollLayout::otherPitchesOf (pitches, *kit))
            return;
        drumLayout = controller.makeDrumLayout (tr ("Other"));
    }

    /** The topmost note under point, and -1 / 1 when on its left / right edge. */
    std::optional<std::pair<int, int>> noteAt (juce::Point<float> point) const
    {
        auto* clip = controller.clip();
        if (clip == nullptr || ! gridRect().contains (point))
            return std::nullopt;
        const auto shown = shownNotes (*clip);
        for (auto it = shown.rbegin(); it != shown.rend(); ++it)
        {
            const int index = *it;
            const auto r = noteRect (index, *clip);
            if (! r.contains (point))
                continue;
            const float zone = std::min (edgeZone, r.getWidth() / 3.0f);
            if (point.x >= r.getRight() - zone)
                return std::make_pair (index, 1);
            if (point.x <= r.getX() + zone)
                return std::make_pair (index, -1);
            return std::make_pair (index, 0);
        }
        return std::nullopt;
    }

    // MARK: Drawing

    void drawNote (juce::Graphics& g, const MIDINote& note, juce::Rectangle<float> r, juce::Colour c, float alpha,
                   bool selected, float fontSize) const
    {
        g.setColour (c.withAlpha (alpha));
        g.fillRoundedRectangle (r, 2.0f);
        g.setColour (selected ? juce::Colours::white : c.interpolatedWith (juce::Colours::black, 0.4f));
        g.drawRoundedRectangle (r.reduced (selected ? 0.75f : 0.5f), 2.0f, selected ? 1.5f : 1.0f);
        if (r.getWidth() > 28.0f && rowHeight() >= 10.0f)
        {
            const auto name = drumLayout != nullptr ? drumLayout->hitName (note.pitch).value_or (noteName (note.pitch))
                                                    : noteName (note.pitch);
            g.setColour (black (0.8));
            g.setFont (uiFont (fontSize / textScale, true));
            g.drawText (name, r.withTrimmedLeft (3.0f), juce::Justification::centredLeft, true);
        }
    }

    /** Plain, without the rows' stripes, where the track has no clip: told apart from the
        other clips' ranges, which keep them. */
    void drawEmptyRanges (juce::Graphics& g, juce::Rectangle<float> grid) const
    {
        std::vector<std::pair<juce::int64, juce::int64>> covered;
        if (auto* track = controller.track())
            for (const auto& c : track->midiClips)
                covered.push_back ({ c.startTick, NoteEditing::endTick (c) });
        std::sort (covered.begin(), covered.end());
        g.setColour (juce::Colour::greyLevel (0.055f));
        float left = grid.getX();
        for (const auto& [startTick, endTick] : covered)
        {
            const float start = std::min (grid.getRight(), xOfTick (startTick));
            if (start > left)
                g.fillRect (left, grid.getY(), start - left, grid.getHeight());
            left = std::max (left, xOfTick (endTick));
        }
        if (left < grid.getRight())
            g.fillRect (left, grid.getY(), grid.getRight() - left, grid.getHeight());
    }

    /** The notes of the track's other clips where they play, grey: only to look at
        (a double-click there opens the clip). */
    void drawOtherClips (juce::Graphics& g, juce::Rectangle<float> grid, float fontSize)
    {
        drawnOtherClips = otherClipsState();
        for (const auto* other : controller.otherClips())
        {
            const auto end = NoteEditing::endTick (*other);
            if (xOfTick (end) < grid.getX() || xOfTick (other->startTick) > grid.getRight())
                continue;
            for (const auto& note : other->notes)
            {
                if (! NoteEditing::isAudible (*other, note))
                    continue;
                const auto start = NoteEditing::timelineTick (*other, note.startTick);
                // Cut at the clip's end, as it sounds.
                const auto r = noteRect (note, start, std::min<juce::int64> (note.lengthTicks, end - start));
                if (r.intersects (grid))
                    drawNote (g, note, r, velocityColour (note.velocity, true),
                              note.isMuted || other->isMuted ? 0.15f : 0.35f, false, fontSize);
            }
        }
    }

    /** Where the other clips are and what they hold, to redraw when that changes (moved in the arranger, say). */
    std::vector<juce::int64> otherClipsState() const
    {
        std::vector<juce::int64> state;
        for (const auto* c : controller.otherClips())
            for (const juce::int64 value : { (juce::int64) c->id.hashCode64(), (juce::int64) c->startTick, (juce::int64) c->lengthTicks,
                                             (juce::int64) c->contentOffsetTicks, (juce::int64) (c->isMuted ? 1 : 0), (juce::int64) c->notes.size(),
                                             (juce::int64) c->events.size() })
                state.push_back (value);
        return state;
    }

    /** Bar, beat and grid lines across r. */
    void drawTimeLines (juce::Graphics& g, juce::Rectangle<float> r, const TempoMap& map) const
    {
        const auto firstTick = std::max<juce::int64> (0, tickAtX (r.getX()));
        const auto lastTick = tickAtX (r.getRight()) + 1;
        const auto step = std::max<juce::int64> (1, controller.gridTicks());
        const bool showsGrid = (float) step * ppt() >= 6.0f;
        for (auto lineTick = map.gridLineAtOrBefore (firstTick, step); lineTick <= lastTick; lineTick = map.gridLineAfter (lineTick, step))
        {
            const auto position = map.position (lineTick);
            float shade;
            if (position.beat == 0 && position.tick == 0)
                shade = 0.42f;
            else if (position.tick == 0)
                shade = 0.27f;
            else if (showsGrid)
                shade = 0.19f;
            else
                continue;
            g.setColour (juce::Colour::greyLevel (shade));
            g.fillRect (xOfTick (lineTick), r.getY(), 1.0f, r.getHeight());
        }
    }

    void drawRuler (juce::Graphics& g, const TempoMap& map, const MIDIClipDocument& clip) const
    {
        const juce::Rectangle<float> ruler { keyWidth(), 0.0f, (float) getWidth() - keyWidth(), rulerHeight };
        g.setColour (rgb (0.15, 0.16, 0.18));
        g.fillRect (ruler);
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (ruler.toNearestInt());
            // The clip's span.
            g.setColour (white (0.1));
            g.fillRect (xOfTick (clip.startTick), rulerHeight - 5.0f, (float) clip.lengthTicks * ppt(), 5.0f);
            const auto firstTick = std::max<juce::int64> (0, tickAtX (ruler.getX()));
            const auto lastTick = tickAtX (ruler.getRight());
            // From the bar the view starts in, so its beats are all there.
            for (auto next = map.beatAtOrAfter (map.barStart (firstTick)); next.tick <= lastTick;)
            {
                const auto position = next;
                next = map.beatAfter (position);
                if (next.tick < firstTick)
                    continue;
                const float pixelsPerBeat = (float) MIDITiming::ticksPerMeterBeat (position.meter) * ppt();
                const bool labelsBeats = pixelsPerBeat >= 40.0f;
                const float lineX = xOfTick (position.tick);
                const auto barIndex = position.bar;
                const int beatInBar = position.beat;
                const bool isBar = position.isBarStart();
                if (! isBar && pixelsPerBeat < 8.0f)
                    continue;
                g.setColour (juce::Colour::greyLevel (isBar ? 0.6f : 0.35f));
                const float top = isBar ? 4.0f : 12.0f;
                g.fillRect (lineX, top, 1.0f, rulerHeight - top);
                if (isBar || labelsBeats)
                {
                    const auto label = isBar ? juce::String (barIndex + 1) : juce::String (barIndex + 1) + "." + juce::String (beatInBar + 1);
                    g.setColour (juce::Colour::greyLevel (isBar ? 0.9f : 0.55f));
                    g.setFont (monoFont (isBar ? 10.0f : 9.0f, isBar));
                    g.drawText (label, juce::Rectangle<float> (lineX + 3.0f, 1.0f, 60.0f, 14.0f), juce::Justification::centredLeft, false);
                }
            }
        }
        g.setColour (rgb (0.15, 0.16, 0.18));
        g.fillRect (0.0f, 0.0f, keyWidth(), rulerHeight);
    }

    void drawKeyboard (juce::Graphics& g, juce::Rectangle<float> grid) const
    {
        const juce::Rectangle<float> keys { 0.0f, grid.getY(), keyWidth(), grid.getHeight() };
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (keys.toNearestInt());
            for (int pitch = pitchAtY (grid.getBottom()); pitch <= pitchAtY (grid.getY()); ++pitch)
            {
                const float rowY = yOfPitch (pitch);
                const bool black = isBlackKey (pitch);
                const bool held = drag.kind == Drag::keyboard && drag.pitch == pitch;
                g.setColour (held ? orange : juce::Colour::greyLevel (black ? 0.12f : 0.92f));
                g.fillRect (0.0f, rowY, black ? keyWidth() * 0.62f : keyWidth(), rowHeight());
                if (! black)
                {
                    g.setColour (juce::Colour::greyLevel (0.55f));
                    g.fillRect (0.0f, rowY + rowHeight() - 0.5f, keyWidth(), 0.5f);
                }
                if (pitch % 12 == 0 && rowHeight() >= 8.0f)
                {
                    g.setColour (juce::Colour::greyLevel (0.25f));
                    g.setFont (uiFont (8.0f));
                    g.drawText (noteName (pitch), juce::Rectangle<float> (keyWidth() - 22.0f, rowY, 21.0f, rowHeight()),
                                juce::Justification::centredLeft, false);
                }
            }
        }
        g.setColour (juce::Colour::greyLevel (0.3f));
        g.fillRect (keyWidth() - 1.0f, grid.getY(), 1.0f, grid.getHeight());
    }

    std::optional<std::pair<int, int>> visibleRows (const DrumRollLayout& layout, juce::Rectangle<float> grid) const
    {
        if (layout.rows.empty() || ! isOnRow (grid.getY()))
            return std::nullopt;
        return std::make_pair (rowAtY (grid.getY()), rowAtY (grid.getBottom()));
    }

    /** The grid behind the notes: each drum in its own shade, a line between drums. */
    void drawDrumRows (juce::Graphics& g, const DrumRollLayout& layout, juce::Rectangle<float> grid) const
    {
        auto visible = visibleRows (layout, grid);
        if (! visible.has_value())
            return;
        for (int index = visible->first; index <= visible->second; ++index)
        {
            const auto& row = layout.rows[(size_t) index];
            const float rowY = yOfRow (index);
            g.setColour (juce::Colour::greyLevel (row.group % 2 == 0 ? 0.15f : 0.115f));
            g.fillRect (grid.getX(), rowY, grid.getWidth(), rowHeight());
            g.setColour (juce::Colour::greyLevel (0.19f));
            g.fillRect (grid.getX(), rowY + rowHeight() - 0.5f, grid.getWidth(), 0.5f);
            if (layout.groups[(size_t) row.group].firstRow == index)
            {
                g.setColour (juce::Colour::greyLevel (0.38f));
                g.fillRect (grid.getX(), rowY, grid.getWidth(), 1.0f);
            }
        }
    }

    /** The key column on a drum instrument: the drum's name (click: fold), then its hits with their note numbers (click: play). */
    void drawDrumKeys (juce::Graphics& g, const DrumRollLayout& layout, juce::Rectangle<float> grid) const
    {
        const juce::Rectangle<float> keys { 0.0f, grid.getY(), keyWidth(), grid.getHeight() };
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (keys.toNearestInt());
            g.setColour (juce::Colour::greyLevel (0.1f));
            g.fillRect (keys);
            if (auto visible = visibleRows (layout, grid))
            {
                const std::optional<int> heldPitch = drag.kind == Drag::keyboard ? std::optional<int> (drag.pitch) : std::nullopt;
                const float nameSize = juce::jlimit (7.0f, 9.0f, rowHeight() - 3.0f);
                for (int index = visible->first; index <= visible->second; ++index)
                {
                    const auto& row = layout.rows[(size_t) index];
                    const float rowY = yOfRow (index);
                    const bool isHeld = heldPitch == row.pitch;
                    g.setColour (isHeld ? orange : juce::Colour::greyLevel (row.group % 2 == 0 ? 0.25f : 0.21f));
                    g.fillRect (drumNameWidth, rowY, keyWidth() - drumNameWidth, rowHeight());
                    g.setColour (juce::Colour::greyLevel (0.13f));
                    g.fillRect (drumNameWidth, rowY + rowHeight() - 0.5f, keyWidth() - drumNameWidth, 0.5f);
                    if (rowHeight() < 8.0f)
                        continue;
                    g.setColour (juce::Colour::greyLevel (isHeld ? 0.05f : row.isVariation ? 0.92f : 0.58f));
                    g.setFont (uiFont (nameSize));
                    g.drawText (row.name, juce::Rectangle<float> (drumNameWidth + 5.0f, rowY, keyWidth() - drumNameWidth - 30.0f, rowHeight()),
                                juce::Justification::centredLeft, true);
                    g.setColour (juce::Colour::greyLevel (isHeld ? 0.05f : 0.55f));
                    g.setFont (monoFont (std::min (8.0f, nameSize)));
                    g.drawText (juce::String (row.pitch), juce::Rectangle<float> (keyWidth() - 30.0f, rowY, 25.0f, rowHeight()),
                                juce::Justification::centredRight, false);
                }
                for (int index = 0; index < (int) layout.groups.size(); ++index)
                {
                    const auto& group = layout.groups[(size_t) index];
                    if (group.firstRow > visible->second || group.firstRow + group.rowCount <= visible->first)
                        continue;
                    const float top = yOfRow (group.firstRow);
                    const float height = (float) group.rowCount * rowHeight();
                    g.setColour (juce::Colour::greyLevel (index % 2 == 0 ? 0.32f : 0.27f));
                    g.fillRect (0.0f, top, drumNameWidth, height);
                    g.setColour (juce::Colour::greyLevel (0.45f));
                    g.fillRect (0.0f, top, keyWidth(), 1.0f);
                    // The name stays in view while its drum is partly scrolled off.
                    const float lineHeight = 13.0f;
                    const float nameY = std::max (top, std::min (grid.getY(), top + height - lineHeight));
                    const auto title = juce::String::fromUTF8 (group.isFolded ? "\xe2\x96\xb6 " : "\xe2\x96\xbc ") + group.name;
                    g.setColour (juce::Colour::greyLevel (0.95f));
                    g.setFont (uiFont (10.0f, true));
                    g.drawText (title, juce::Rectangle<float> (4.0f, nameY, drumNameWidth - 5.0f, lineHeight), juce::Justification::centredLeft, true);
                }
            }
        }
        g.setColour (juce::Colour::greyLevel (0.3f));
        g.fillRect (keyWidth() - 1.0f, grid.getY(), 1.0f, grid.getHeight());
    }

    /** The frame of a rubber band, for notes, velocities and lane points. */
    void drawSelectionFrame (juce::Graphics& g) const
    {
        const auto band = juce::Rectangle<float> (drag.start, drag.current);
        g.setColour (white (0.08));
        g.fillRect (band);
        g.setColour (white (0.7));
        g.drawRect (band, 1.0f);
    }

    /** The tab row's places: the three-line tab, then the lanes' tabs. When
        they do not all fit, they scroll between it and two arrow buttons. */
    struct LaneTabLayout
    {
        struct Tab
        {
            Lane lane;
            juce::String title;
            juce::Rectangle<float> rect;
        };
        juce::Rectangle<float> menu;
        std::vector<Tab> tabs;
        juce::Rectangle<float> strip;   // where tabs are drawn and clicked
        bool scrolls = false;           // the arrows are there
        juce::Rectangle<float> leftArrow, rightArrow;
        float maximumScroll = 0.0f;
        /** The empty rest of the row: dragged to change the lane's height. */
        juce::Rectangle<float> handle;
    };

    LaneTabLayout laneTabLayout() const
    {
        LaneTabLayout layout;
        const juce::Rectangle<float> row (0.0f, velocityRect().getY() - laneTabHeight, (float) getWidth(), laneTabHeight);
        const float top = row.getY() + 2.0f, height = laneTabHeight - 4.0f;
        layout.menu = { keyWidth() + 4.0f, top, 20.0f, height };
        const float left = layout.menu.getRight() + 4.0f;
        float total = 0.0f;
        for (const auto lane : controller.laneTabs())
        {
            const auto title = (controller.usedLanes().count (lane) > 0 ? juce::String::fromUTF8 ("\xef\xbc\x8a") : juce::String())
                               + PianoRollController::laneTitle (lane);
            const float width = laneTabWidth (title);
            layout.tabs.push_back ({ lane, title, { left + total, top, width, height } });
            total += width + 2.0f;
        }
        const float arrowWidth = 16.0f, handleWidth = 40.0f;
        layout.scrolls = left + total + handleWidth > row.getRight();
        const float stripWidth = layout.scrolls ? std::max (0.0f, row.getRight() - handleWidth - 2.0f * arrowWidth - 4.0f - left) : total;
        layout.maximumScroll = std::max (0.0f, total - stripWidth);
        layout.strip = { left, row.getY(), stripWidth, row.getHeight() };
        const float scroll = juce::jlimit (0.0f, layout.maximumScroll, laneTabScroll);
        for (auto& tab : layout.tabs)
            tab.rect.translate (-scroll, 0.0f);
        float handleLeft = layout.strip.getRight() + 2.0f;
        if (layout.scrolls)
        {
            layout.leftArrow = { handleLeft, top, arrowWidth, height };
            layout.rightArrow = layout.leftArrow.translated (arrowWidth, 0.0f);
            handleLeft = layout.rightArrow.getRight() + 2.0f;
        }
        layout.handle = { handleLeft, row.getY(), std::max (0.0f, row.getRight() - handleLeft), row.getHeight() };
        return layout;
    }

    float laneTabWidth (const juce::String& title) const
    {
        auto [it, isNew] = laneTabWidths.try_emplace (title, 0.0f);
        if (isNew)
            it->second = std::ceil (juce::GlyphArrangement::getStringWidth (uiFont (10.0f, true), title)) + 14.0f;
        return it->second;
    }

    void scrollLaneTabs (float distance)
    {
        const float maximum = laneTabLayout().maximumScroll;
        laneTabScroll = juce::jlimit (0.0f, maximum, juce::jlimit (0.0f, maximum, laneTabScroll) + distance);
        repaint();
    }

    /** A click on the tab row; false on its empty part. */
    bool laneTabMouseDown (juce::Point<float> point)
    {
        const auto layout = laneTabLayout();
        if (layout.menu.expanded (2.0f).contains (point))
        {
            LaneSetupDialog::show (this, controller);
            return true;
        }
        if (layout.scrolls)
        {
            const float step = std::max (40.0f, layout.strip.getWidth() * 0.7f);
            if (layout.leftArrow.contains (point))
            {
                scrollLaneTabs (-step);
                return true;
            }
            if (layout.rightArrow.contains (point))
            {
                scrollLaneTabs (step);
                return true;
            }
        }
        if (! layout.strip.contains (point))
            return false;
        for (const auto& tab : layout.tabs)
        {
            if (! tab.rect.contains (point))
                continue;
            controller.selectLane (tab.lane);
            // A tab cut off at an edge comes into view.
            if (tab.rect.getX() < layout.strip.getX())
                scrollLaneTabs (tab.rect.getX() - layout.strip.getX());
            else if (tab.rect.getRight() > layout.strip.getRight())
                scrollLaneTabs (tab.rect.getRight() - layout.strip.getRight());
            repaint();
            return true;
        }
        return false;
    }

    void drawLaneTabs (juce::Graphics& g) const
    {
        const auto layout = laneTabLayout();
        g.setColour (white (0.6));
        for (int line = 0; line < 3; ++line)
            g.fillRect (layout.menu.getX() + 4.0f, layout.menu.getY() + 3.0f + (float) line * 3.5f, 12.0f, 1.5f);
        if (layout.scrolls)
        {
            auto arrow = [&g] (juce::Rectangle<float> r, float direction, bool enabled)
            {
                const auto c = r.getCentre();
                juce::Path p;
                p.addTriangle (c.x + 3.5f * direction, c.y, c.x - 3.5f * direction, c.y - 4.0f, c.x - 3.5f * direction, c.y + 4.0f);
                g.setColour (white (enabled ? 0.8 : 0.2));
                g.fillPath (p);
            };
            arrow (layout.leftArrow, -1.0f, laneTabScroll > 0.0f);
            arrow (layout.rightArrow, 1.0f, laneTabScroll < layout.maximumScroll);
        }
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (layout.strip.toNearestInt());
        for (const auto& tab : layout.tabs)
        {
            if (! tab.rect.intersects (layout.strip))
                continue;
            const bool selected = tab.lane == controller.lane;
            if (selected)
            {
                g.setColour (white (0.14));
                g.fillRoundedRectangle (tab.rect, 3.0f);
            }
            centredText (g, tab.title, tab.rect, white (selected ? 0.95 : 0.45), uiFont (10.0f, true));
        }
    }

    void refreshChordTones()
    {
        const auto& chords = projectState.chordTrack();
        if (! controller.coloursByChord() || ! chords.has_value())
            chordTones.reset();
        else if (! chordTones.has_value() || chordTones->chords() != chords->chords)
            chordTones.emplace (chords->chords);
    }

    /** By velocity; while the chords decide the colour: red outside the chord,
        green in it, blue without a chord, darker when soft. */
    juce::Colour noteColour (const MIDINote& note, const MIDIClipDocument& clip) const
    {
        if (! chordTones.has_value() || note.isMuted)
            return velocityColour (note.velocity, note.isMuted);
        const float brightness = 0.6f + 0.35f * (float) note.velocity / 127.0f;
        const auto holds = chordTones->holds (note.pitch, NoteEditing::timelineTick (clip, note.startTick), note.lengthTicks);
        if (! holds.has_value())
            return juce::Colour::fromHSV (0.58f, 0.35f, brightness, 1.0f);
        return *holds ? juce::Colour::fromHSV (0.37f, 0.6f, brightness, 1.0f) : juce::Colour::fromHSV (0.0f, 0.8f, brightness, 1.0f);
    }

    void drawLane (juce::Graphics& g, const MIDIClipDocument& clip, const TempoMap& map) const
    {
        const auto lane = velocityRect();
        g.setColour (rgb (0.11, 0.12, 0.13));
        g.fillRect (0.0f, lane.getY() - laneTabHeight, (float) getWidth(), laneTabHeight);
        drawLaneTabs (g);
        g.setColour (rgb (0.07, 0.08, 0.09));
        g.fillRect (lane);
        if (controller.lane != Lane::velocity)
        {
            drawControllerLane (g, clip, map);
            return;
        }
        const std::pair<int, const char*> marks[] = { { 127, "127" }, { 64, "64" }, { 0, "0" } };
        for (const auto& [value, label] : marks)
        {
            const float lineY = lane.getBottom() - (float) value / 127.0f * (lane.getHeight() - 4.0f) - 2.0f;
            g.setColour (juce::Colour::greyLevel (0.5f));
            g.setFont (monoFont (8.0f));
            g.drawText (label, juce::Rectangle<float> (keyWidth() - 26.0f, lineY - 6.0f, 22.0f, 12.0f), juce::Justification::centredRight, false);
            g.setColour (juce::Colour::greyLevel (0.18f));
            g.fillRect (lane.getX(), lineY, lane.getWidth(), 0.5f);
        }
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (lane.toNearestInt());
        drawTimeLines (g, lane, map);
        for (const int index : shownNotes (clip))
        {
            const auto& note = clip.notes[(size_t) index];
            const float barX = xOfTick (NoteEditing::timelineTick (clip, note.startTick));
            if (barX < lane.getX() - 4.0f || barX > lane.getRight() + 4.0f)
                continue;
            const float height = (float) note.velocity / 127.0f * (lane.getHeight() - 4.0f);
            g.setColour (controller.selection.count (index) > 0 ? juce::Colours::white : noteColour (note, clip));
            g.fillRect (barX, lane.getBottom() - 2.0f - height, 2.0f, height);
            g.fillEllipse (barX - 2.0f, lane.getBottom() - 2.0f - height - 2.0f, 6.0f, 4.0f);
        }
        if (drag.kind == Drag::velocityNote && drag.index < (int) clip.notes.size())
        {
            const auto& note = clip.notes[(size_t) drag.index];
            const auto dot = velocityDotCentre (note, clip);
            const auto text = trFormat ("Velocity %lld", { juce::String (note.velocity) });
            const auto f = monoFont (10.0f, true);
            const float w = juce::GlyphArrangement::getStringWidth (f, text) + 2.0f, h = 14.0f;
            float x = dot.x + 8.0f;
            if (x + w > lane.getRight() - 2.0f)
                x = dot.x - 8.0f - w;
            const float y = juce::jlimit (lane.getY() + 1.0f, lane.getBottom() - h - 1.0f, dot.y - h / 2.0f);
            g.setColour (black (0.7));
            g.fillRoundedRectangle (juce::Rectangle<float> (x, y, w, h).expanded (3.0f, 1.0f), 3.0f);
            g.setColour (juce::Colours::white);
            g.setFont (f);
            g.drawText (text, juce::Rectangle<float> (x, y, w, h), juce::Justification::centredLeft, false);
        }
        if (drag.kind == Drag::velocityBand)
            drawSelectionFrame (g);
        if (drag.kind == Drag::velocityLine)
        {
            const float y0 = lane.getBottom() - 2.0f - (float) drag.startValue / 127.0f * (lane.getHeight() - 4.0f);
            const float y1 = lane.getBottom() - 2.0f - (float) velocityAtY (drag.current.y) / 127.0f * (lane.getHeight() - 4.0f);
            g.setColour (juce::Colours::white);
            g.drawLine (drag.startX, y0, drag.current.x, y1, 1.5f);
        }
    }

    // MARK: Controller lanes

    float laneYOfValue (int value) const
    {
        const auto lane = velocityRect();
        return lane.getBottom() - 2.0f - (float) value / (float) NoteEditing::laneMaximum (controller.lane) * (lane.getHeight() - 4.0f);
    }

    /** The value at y; pitch bend snaps to the centre near it. */
    int laneValueAtY (float y) const
    {
        const auto lane = velocityRect();
        const auto kind = controller.lane;
        if (kind == Lane::pitchBend && std::abs (y - laneYOfValue (NoteEditing::laneRestingValue (kind))) <= 3.0f)
            return NoteEditing::laneRestingValue (kind);
        const int value = juce::roundToInt ((lane.getBottom() - 2.0f - y) / (lane.getHeight() - 4.0f) * (float) NoteEditing::laneMaximum (kind));
        return juce::jlimit (0, NoteEditing::laneMaximum (kind), value);
    }

    /** Content tick at x, kept inside the clip's visible part. */
    juce::int64 contentTickAtX (float x, const MIDIClipDocument& clip) const
    {
        const auto tick = tickAtX (x) - clip.startTick + clip.contentOffsetTicks;
        return juce::jlimit (clip.contentOffsetTicks, clip.contentOffsetTicks + clip.lengthTicks - 1, tick);
    }

    /** Channel of new events: the lane's existing ones, else the notes'. */
    int laneChannel (const MIDIClipDocument& clip) const
    {
        for (const auto& e : clip.events)
            if (NoteEditing::laneShows (controller.lane, e))
                return NoteEditing::eventChannel (e);
        return clip.notes.empty() ? 0 : clip.notes.front().channel;
    }

    /** A dot at each event joined by lines (by steps on a pedal's or switch's
        lane, which is on or off); after the last, a fainter line holds its
        value to the clip's end. */
    void drawControllerLane (juce::Graphics& g, const MIDIClipDocument& clip, const TempoMap& map) const
    {
        const auto lane = velocityRect();
        const auto kind = controller.lane;
        std::vector<std::pair<int, juce::String>> marks;
        if (kind == Lane::pitchBend)
            marks = { { NoteEditing::laneMaximum (kind), "+8191" }, { NoteEditing::laneRestingValue (kind), "0" },
                      { 0, juce::String::fromUTF8 ("\xe2\x88\x92") + "8192" } };
        else
            marks = { { 127, "127" }, { 64, "64" }, { 0, "0" } };
        for (const auto& [value, label] : marks)
        {
            const float lineY = laneYOfValue (value);
            g.setColour (juce::Colour::greyLevel (0.5f));
            g.setFont (monoFont (8.0f));
            g.drawText (label, juce::Rectangle<float> (0.0f, lineY - 6.0f, keyWidth() - 4.0f, 12.0f), juce::Justification::centredRight, false);
            const bool isCentre = kind == Lane::pitchBend && value == NoteEditing::laneRestingValue (kind);
            g.setColour (juce::Colour::greyLevel (isCentre ? 0.32f : 0.18f));
            g.fillRect (lane.getX(), lineY, lane.getWidth(), isCentre ? 1.0f : 0.5f);
        }
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (lane.toNearestInt());
        drawTimeLines (g, lane, map);
        // The track's other clips first, grey and under the open clip's graph
        // (only to see: clicks and frames do not take their dots).
        for (const auto* other : controller.otherClips())
        {
            const auto end = NoteEditing::endTick (*other);
            if (xOfTick (end) >= lane.getX() && xOfTick (other->startTick) <= lane.getRight())
                drawLaneGraph (g, NoteEditing::laneEvents (kind, *other), *other, end,
                               juce::Colour::greyLevel (0.62f).withAlpha (other->isMuted ? 0.25f : 0.6f));
        }
        // What the open clip's edges hide, dashed: it is not played, and
        // comes back when the clip is made longer.
        const auto [before, after] = NoteEditing::hiddenLaneEvents (kind, clip);
        const auto hiddenColour = juce::Colour::greyLevel (0.62f).withAlpha (0.4f);
        drawLaneGraph (g, before, clip, clip.startTick, hiddenColour, true);
        drawLaneGraph (g, after, clip, std::nullopt, hiddenColour, true);
        drawLaneGraph (g, NoteEditing::laneEvents (kind, clip), clip, NoteEditing::endTick (clip), laneColour (kind), false,
                       controller.selectedLanePoints());
        if (drag.kind == Drag::laneBand)
            drawSelectionFrame (g);
    }

    /** A graph of clip's events in the lane in view, at their place on the
        timeline; the last value is held to holdEnd (timeline ticks). */
    void drawLaneGraph (juce::Graphics& g, const NoteEditing::LaneEvents& events, const MIDIClipDocument& clip,
                        std::optional<juce::int64> holdEnd, juce::Colour c, bool dashed = false, const std::set<int>& selected = {}) const
    {
        if (events.empty())
            return;
        const auto lane = velocityRect();
        std::vector<juce::Point<float>> points;
        for (const auto& [index, event] : events)
            points.push_back (lanePointCentre (event, clip));

        // Only what is in view: a dashed line is cut into its dashes along its whole length.
        const float left = lane.getX() - 8.0f, right = lane.getRight() + 8.0f;
        const float dashes[] = { 3.0f, 3.0f };
        auto segment = [&] (juce::Path& path, juce::Point<float> a, juce::Point<float> b)
        {
            if (std::max (a.x, b.x) < left || std::min (a.x, b.x) > right)
                return;
            if (b.x > a.x)
            {
                const auto start = a, slope = juce::Point<float> (1.0f, (b.y - a.y) / (b.x - a.x));
                if (b.x > right)
                    b = start + slope * (right - start.x);
                // By whole dashes, so they stay on the graph while it scrolls.
                if (a.x < left)
                    a = start + slope * (std::floor ((left - start.x) / 6.0f) * 6.0f);
            }
            if (path.isEmpty() || path.getCurrentPosition() != a)
                path.startNewSubPath (a);
            path.lineTo (b);
        };
        auto stroke = [&] (const juce::Path& path, float width)
        {
            const juce::PathStrokeType type (width);
            if (! dashed)
            {
                g.strokePath (path, type);
                return;
            }
            juce::Path pieces;
            type.createDashedStroke (pieces, path, dashes, 2);
            g.fillPath (pieces);
        };
        juce::Path line;
        for (size_t i = 1; i < points.size(); ++i)
        {
            auto from = points[i - 1];
            if (NoteEditing::laneIsSwitch (controller.lane))
            {
                const juce::Point<float> corner { points[i].x, from.y };
                segment (line, from, corner);
                from = corner;
            }
            segment (line, from, points[i]);
        }
        if (! line.isEmpty())
        {
            g.setColour (c);
            stroke (line, dashed ? 1.0f : 1.5f);
        }
        if (holdEnd.has_value())
        {
            juce::Path hold;
            segment (hold, points.back(), { xOfTick (*holdEnd), points.back().y });
            if (! hold.isEmpty())
            {
                g.setColour (c.withMultipliedAlpha (0.4f));
                stroke (hold, 1.0f);
            }
        }
        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto p = points[i];
            if (p.x < lane.getX() - 4.0f || p.x > lane.getRight() + 4.0f)
                continue;
            const bool isSelected = selected.count (events[i].first) > 0;
            const float radius = isSelected ? 3.5f : 2.5f;
            g.setColour (isSelected ? juce::Colours::white : c);
            g.fillEllipse (p.x - radius, p.y - radius, radius * 2.0f, radius * 2.0f);
        }
    }

    /** What a frame drawn in the lane takes in: a dot's size more, and up to
        the lane's edge when it comes near it, for the dots at the top and at 0
        lie on the edges. A pedal's dots are mostly there, so on its lane a
        quarter of the height is near: a frame across the middle takes both,
        one in the upper or lower half only the ons or the offs. */
    juce::Rectangle<float> laneBandReach (juce::Rectangle<float> frame) const
    {
        const auto lane = velocityRect();
        const float edgeReach = NoteEditing::laneIsSwitch (controller.lane) ? lane.getHeight() / 4.0f + 2.0f : 8.0f;
        if (frame.getY() <= lane.getY() + edgeReach)
            frame.setTop (std::min (frame.getY(), lane.getY()));
        if (frame.getBottom() >= lane.getBottom() - edgeReach)
            frame.setBottom (std::max (frame.getBottom(), lane.getBottom()));
        return frame.expanded (3.0f);
    }

    /** Where a lane event's dot is drawn. */
    juce::Point<float> lanePointCentre (const MIDIChannelEvent& event, const MIDIClipDocument& clip) const
    {
        return { xOfTick (NoteEditing::timelineTick (clip, event.tick)), laneYOfValue (NoteEditing::laneValue (controller.lane, event)) };
    }

    void controllerLaneMouseDown (juce::Point<float> point, bool alt, bool shift, MIDIClipDocument& clip)
    {
        const std::pair<juce::int64, int> start { contentTickAtX (point.x, clip), laneValueAtY (point.y) };
        drag = {};
        // On a pedal's lane the pencil draws off and on; with Alt, and with
        // the arrow, any value (half pedal).
        switch (controller.tool)
        {
            case PianoRollController::Tool::arrow:
            {
                auto points = controller.selectedLanePoints();
                auto index = laneEventNear (point, clip);
                if (! index.has_value())
                {
                    if (! shift)
                        points.clear();
                    controller.setSelectedLanePoints (points);
                    drag.kind = Drag::laneBand;
                    drag.start = drag.current = point;
                    drag.base = points;
                    break;
                }
                if (shift)
                {
                    if (points.erase (*index) == 0)
                        points.insert (*index);
                    controller.setSelectedLanePoints (points);
                    break;
                }
                if (points.count (*index) == 0)
                {
                    points = { *index };
                    controller.setSelectedLanePoints (points);
                }
                controller.beginEdit();
                drag.kind = Drag::lanePoints;
                drag.index = *index;
                drag.base = points;
                drag.eventOriginals = controller.clip()->events;
                drag.start = point;
                break;
            }
            case PianoRollController::Tool::pencil:
            {
                controller.beginEdit();
                auto* c = controller.clip();
                const auto originals = c->events;
                setLaneLine (start, start, originals, *c, alt);
                drag.kind = alt ? Drag::laneLine : Drag::laneDraw;
                drag.laneStart = drag.laneLast = start;
                drag.eventOriginals = originals;
                controller.editing();
                break;
            }
            case PianoRollController::Tool::eraser:
                controller.beginEdit();
                eraseLaneEvents (point.x, point.x, *controller.clip());
                drag.kind = Drag::laneErase;
                drag.lastX = point.x;
                controller.editing();
                break;
        }
        repaint();
    }

    /** The lane's event whose dot is under point, nearest first. */
    std::optional<int> laneEventNear (juce::Point<float> point, const MIDIClipDocument& clip) const
    {
        std::optional<std::pair<int, float>> best;
        for (const auto& [index, event] : NoteEditing::laneEvents (controller.lane, clip))
        {
            const auto dot = lanePointCentre (event, clip);
            const float dx = dot.x - point.x, dy = dot.y - point.y;
            if (std::abs (dx) > 5.0f || std::abs (dy) > 6.0f)
                continue;
            const float distance = std::hypot (dx, dy);
            if (! best.has_value() || distance < best->second)
                best = std::make_pair (index, distance);
        }
        if (! best.has_value())
            return std::nullopt;
        return best->first;
    }

    /** A straight line between the two content ticks, an event every 3 pixels of width (NoteEditing::lineInLane). */
    void setLaneLine (std::pair<juce::int64, int> from, std::pair<juce::int64, int> to,
                      const std::vector<MIDIChannelEvent>& events, MIDIClipDocument& clip, bool allowsHalfPedal = false) const
    {
        const auto step = std::max<juce::int64> (1, (juce::int64) std::llround (3.0 / ppt()));
        clip.events = NoteEditing::lineInLane (controller.lane, events, laneChannel (clip), from, to, step, allowsHalfPedal);
    }

    /** Removes the lane's events whose dots lie between the two x positions. */
    void eraseLaneEvents (float fromX, float toX, MIDIClipDocument& clip) const
    {
        const float low = std::min (fromX, toX) - 3.0f, high = std::max (fromX, toX) + 3.0f;
        std::set<int> removed;
        for (const auto& [index, event] : NoteEditing::laneEvents (controller.lane, clip))
        {
            const float x = xOfTick (NoteEditing::timelineTick (clip, event.tick));
            if (x >= low && x <= high)
                removed.insert (index);
        }
        if (removed.empty())
            return;
        std::vector<MIDIChannelEvent> kept;
        for (int i = 0; i < (int) clip.events.size(); ++i)
            if (removed.count (i) == 0)
                kept.push_back (clip.events[(size_t) i]);
        clip.events = std::move (kept);
    }

    // MARK: Playhead

    juce::int64 playheadTickValue() const
    {
        return projectState.tempoMap().tick (projectState.currentTime());
    }

    void drawPlayhead (juce::Graphics& g)
    {
        const float lineX = xOfTick (playheadTickValue());
        lastPlayheadX = lineX;
        if (lineX < keyWidth() || lineX > (float) getWidth())
            return;
        g.setColour (playheadColour());
        g.fillRect (lineX, 0.0f, 1.0f, (float) getHeight());
        juce::Path marker;
        marker.addTriangle (lineX - 5.0f, 0.0f, lineX + 5.0f, 0.0f, lineX, 7.0f);
        g.fillPath (marker);
    }

    void playheadTick()
    {
        if (! isShowing() || controller.clip() == nullptr)
            return;
        if (onPlayheadTick)
            onPlayheadTick();
        const bool mapChanged = drawnTempoMap != projectState.tempoMap();
        if (followArranger() || mapChanged || drawnOtherClips != otherClipsState() || std::abs (xOfTick (playheadTickValue()) - lastPlayheadX) >= 0.5f)
            repaint();
    }

    /** While following: the arranger's visible span across the grid's width. True when the view moved. */
    bool followArranger()
    {
        if (! controller.followsArranger)
            return false;
        const auto& doc = projectState.document();
        const double visibleSeconds = projectState.timelineViewportWidth / std::max (0.001, doc.pixelsPerSecond);
        // The beats at both edges are the arranger's.
        const auto& map = projectState.tempoMap();
        const double newScroll = map.ticks (doc.timelineScrollTime);
        const double ticks = std::max (1.0, map.ticks (doc.timelineScrollTime + visibleSeconds) - newScroll);
        const double newPPT = juce::jlimit (PianoRollController::minimumZoom, PianoRollController::maximumZoom,
                                            (double) gridRect().getWidth() / ticks);
        if (std::abs (newPPT - controller.pixelsPerTick) <= 1e-9 && std::abs (newScroll - scrollTick) < 0.5)
            return false;
        controller.pixelsPerTick = newPPT;
        scrollTick = newScroll;
        if (onScrollChanged)
            onScrollChanged();
        return true;
    }

    void locatePlayhead (float x)
    {
        if (projectState.engine().isRecording())
            return;
        projectState.seek (projectState.tempoMap().seconds (std::max<juce::int64> (0, tickAtX (x))));
        repaint();
    }

    // MARK: Hover and cursor

    void updateHover (std::optional<juce::Point<float>> point)
    {
        std::optional<int> index;
        if (point.has_value())
            if (auto hit = noteAt (*point))
                index = hit->first;
        if (index == hoveredNote && (! index.has_value() || (point.has_value() && *point == hoverPoint)))
            return;
        hoveredNote = index;
        if (point.has_value())
            hoverPoint = *point;
        repaint();
    }

    /** "F#2  Velocity 76" beside the pointer over a note (not while dragging). */
    void drawNoteTip (juce::Graphics& g, const MIDIClipDocument& clip) const
    {
        if (drag.kind != Drag::none || ! hoveredNote.has_value() || *hoveredNote >= (int) clip.notes.size())
            return;
        const auto& note = clip.notes[(size_t) *hoveredNote];
        const auto name = drumLayout != nullptr ? drumLayout->fullName (note.pitch).value_or (noteName (note.pitch)) : noteName (note.pitch);
        const auto text = trFormat ("%@  Velocity %lld", { name, juce::String (note.velocity) });
        const auto f = uiFont (10.0f, true);
        const float w = juce::GlyphArrangement::getStringWidth (f, text) + 10.0f, h = 17.0f;
        juce::Rectangle<float> box (hoverPoint.x + 12.0f, hoverPoint.y + 14.0f, w, h);
        // Kept inside the view.
        if (box.getRight() > (float) getWidth())
            box.setX (hoverPoint.x - w - 8.0f);
        if (box.getBottom() > (float) getHeight())
            box.setY (hoverPoint.y - h - 8.0f);
        g.setColour (juce::Colour::greyLevel (0.05f).withAlpha (0.9f));
        g.fillRoundedRectangle (box, 3.0f);
        g.setColour (juce::Colours::white);
        g.setFont (f);
        g.drawText (text, box.reduced (5.0f, 0.0f), juce::Justification::centredLeft, false);
    }

    void updateCursor (juce::Point<float> point)
    {
        auto shape = juce::MouseCursor::NormalCursor;
        const auto lane = velocityRect();
        auto toolCursor = [this]
        {
            switch (controller.tool)
            {
                case PianoRollController::Tool::pencil: return juce::MouseCursor::CrosshairCursor;
                case PianoRollController::Tool::eraser: return juce::MouseCursor::PointingHandCursor;
                case PianoRollController::Tool::arrow:  break;
            }
            return juce::MouseCursor::NormalCursor;
        };
        if (controller.clip() != nullptr && laneTabLayout().handle.contains (point))
            shape = juce::MouseCursor::UpDownResizeCursor;
        else if (lane.contains (point))
        {
            if (controller.lane == Lane::velocity)
            {
                if (auto* clip = controller.clip(); clip != nullptr && ! isLocked() && velocityDot (point, *clip).has_value())
                    shape = juce::MouseCursor::UpDownResizeCursor;
            }
            else if (auto* clip = controller.clip(); controller.tool == PianoRollController::Tool::arrow && clip != nullptr
                                                     && ! isLocked() && laneEventNear (point, *clip).has_value())
                shape = juce::MouseCursor::DraggingHandCursor;
            else
                shape = toolCursor();
        }
        else if (gridRect().contains (point))
        {
            if (controller.tool == PianoRollController::Tool::arrow)
            {
                if (auto hit = noteAt (point); hit.has_value() && hit->second != 0)
                    shape = juce::MouseCursor::LeftRightResizeCursor;
            }
            else
                shape = toolCursor();
        }
        setMouseCursor (shape);
    }

    // MARK: Notes

    /** Pencil or double-click: a note of the grid length on the grid; the drag that follows sets its length. */
    void addNote (juce::Point<float> point, MIDIClipDocument&)
    {
        if (! isOnRow (point.y))
            return;
        controller.beginEdit();
        const auto start = controller.snappedDown (tickAtX (point.x));
        const int pitch = pitchAtY (point.y);
        auto index = controller.addNote (start, pitch, controller.gridTicks());
        if (! index.has_value())
            return;
        controller.selection = { *index };
        controller.audition (pitch, controller.defaultVelocity);
        drag = {};
        drag.kind = Drag::resizeEnd;
        drag.anchor = *index;
        drag.originals[*index] = controller.clip()->notes[(size_t) *index];
        drag.startTick = start + controller.gridTicks();
        controller.editing();
    }

    void toggleSelection (int index)
    {
        if (controller.selection.erase (index) == 0)
            controller.selection.insert (index);
    }

    void moveSelectionToVariation (int step, bool crossesDrums)
    {
        auto pitch = controller.moveSelectionToVariation (step, crossesDrums, tr ("Other"));
        if (! pitch.has_value())
            return;
        refreshDrumLayout();
        const auto grid = gridRect();
        const float rowY = yOfPitch (*pitch);
        if (rowY < grid.getY())
            scrollY -= grid.getY() - rowY;
        else if (rowY + rowHeight() > grid.getBottom())
            scrollY += rowY + rowHeight() - grid.getBottom();
        clampScroll();
    }

    // MARK: Velocity lane

    juce::Point<float> velocityDotCentre (const MIDINote& note, const MIDIClipDocument& clip) const
    {
        const auto lane = velocityRect();
        const float barX = xOfTick (NoteEditing::timelineTick (clip, note.startTick));
        const float height = (float) note.velocity / 127.0f * (lane.getHeight() - 4.0f);
        return { barX + 1.0f, lane.getBottom() - 2.0f - height };
    }

    /** The note whose velocity dot is under point (the nearest if several, a
        selected one if they lie on each other, as in a chord). */
    std::optional<int> velocityDot (juce::Point<float> point, const MIDIClipDocument& clip) const
    {
        std::optional<std::pair<int, float>> best;
        for (const int index : shownNotes (clip))
        {
            const auto dot = velocityDotCentre (clip.notes[(size_t) index], clip);
            const float dx = std::abs (dot.x - point.x), dy = std::abs (dot.y - point.y);
            if (dx > velocityDotGrabRadius || dy > velocityDotGrabRadius)
                continue;
            const float distance = dx * dx + dy * dy;
            const bool isPreferred = best.has_value() && distance == best->second && controller.selection.count (index) > 0
                                     && controller.selection.count (best->first) == 0;
            if (! best.has_value() || distance < best->second || isPreferred)
                best = std::make_pair (index, distance);
        }
        if (! best.has_value())
            return std::nullopt;
        return best->first;
    }

    /** Sounds the dragged note now and every half second at its current velocity. */
    void startVelocityAudition (int pitch)
    {
        stopVelocityAudition();
        if (! controller.auditionsNotes)
            return;
        velocityAuditionPitch = pitch;
        playVelocityAudition();
        velocityAuditionTimer.startTimer (500);
    }

    void playVelocityAudition()
    {
        auto* clip = controller.clip();
        if (! velocityAuditionPitch.has_value() || drag.kind != Drag::velocityNote || clip == nullptr || drag.index >= (int) clip->notes.size())
            return;
        controller.stopAudition (*velocityAuditionPitch);
        controller.startAudition (*velocityAuditionPitch, clip->notes[(size_t) drag.index].velocity);
    }

    void stopVelocityAudition()
    {
        velocityAuditionTimer.stopTimer();
        if (velocityAuditionPitch.has_value())
            controller.stopAudition (*velocityAuditionPitch);
        velocityAuditionPitch.reset();
    }

    int velocityAtY (float y) const
    {
        const auto lane = velocityRect();
        return juce::jlimit (1, 127, juce::roundToInt ((lane.getBottom() - 2.0f - y) / (lane.getHeight() - 4.0f) * 127.0f));
    }

    /** The notes a velocity drag acts on: the selection when there is one. */
    std::vector<int> velocityTargets (const MIDIClipDocument& clip) const
    {
        if (! controller.selection.empty())
            return controller.validSelection();
        return shownNotes (clip);
    }

    /** Dragging across the lane draws a line: each note passed takes the line's value at its start. */
    void setVelocities (std::pair<float, int> from, std::pair<float, int> to, MIDIClipDocument& clip, float slack)
    {
        const float low = std::min (from.first, to.first) - slack, high = std::max (from.first, to.first) + slack;
        for (const int index : velocityTargets (clip))
        {
            auto& note = clip.notes[(size_t) index];
            const float noteX = xOfTick (NoteEditing::timelineTick (clip, note.startTick));
            if (noteX < low || noteX > high)
                continue;
            const float amount = to.first == from.first ? 1.0f : (noteX - from.first) / (to.first - from.first);
            const float value = (float) from.second + (float) (to.second - from.second) * juce::jlimit (0.0f, 1.0f, amount);
            note.velocity = juce::jlimit (1, 127, juce::roundToInt (value));
        }
    }

    // MARK: Menu

    /** On a note: that note (or the selection it is in) with the note commands; elsewhere paste and select. */
    void showMenu (juce::Point<float> point)
    {
        if (controller.clip() == nullptr || isLocked())
            return;
        // A note outside the selection becomes the selection; an empty spot keeps it.
        if (auto hit = noteAt (point); hit.has_value() && controller.selection.count (hit->first) == 0)
            controller.selection = { hit->first };
        controller.changed();
        repaint();
        const bool hasPoints = ! controller.selectedLanePoints().empty();
        const bool hasSelection = ! controller.selection.empty();
        juce::WeakReference<PianoRollController> weak (&controller);
        auto run = [weak] (std::function<void (PianoRollController&)> action)
        {
            return [weak, action] { if (auto* c = weak.get()) action (*c); };
        };
        juce::PopupMenu menu;
        auto item = [&menu] (const juce::String& text, const juce::String& shortcut, bool enabled, std::function<void()> action)
        {
            juce::PopupMenu::Item i (text);
            i.shortcutKeyDescription = shortcut;
            i.isEnabled = enabled;
            i.action = std::move (action);
            menu.addItem (std::move (i));
        };
        item (tr ("Mute Notes"), "Ctrl+M", controller.selectionHasUnmutedNotes(), run ([] (auto& c) { c.setSelectionMuted (true); }));
        item (tr ("Unmute Notes"), "Ctrl+M", controller.selectionHasMutedNotes(), run ([] (auto& c) { c.setSelectionMuted (false); }));
        menu.addSeparator();
        item (tr ("Cut"), "Ctrl+X", hasSelection || hasPoints, run ([] (auto& c) { c.cutSelection(); }));
        item (tr ("Copy"), "Ctrl+C", hasSelection || hasPoints, run ([] (auto& c) { c.copySelection(); }));
        item (tr ("Paste at Playhead"), "Ctrl+V", controller.canPaste(), run ([] (auto& c) { c.paste(); }));
        item (tr ("Duplicate Notes"), "Ctrl+D", hasSelection, run ([] (auto& c) { c.duplicateSelection(); }));
        item (hasPoints ? tr ("Delete Points") : tr ("Delete Notes"), "Delete", hasSelection || hasPoints, run ([] (auto& c) { c.deleteSelection(); }));
        menu.addSeparator();
        item (tr ("Select All Notes"), "Ctrl+A", true, run ([] (auto& c) { c.selectAll(); }));
        menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }
};

// MARK: - PianoRollView

PianoRollView::PianoRollView (ProjectState& state) : projectState (state), controller (state.pianoRoll())
{
    inspector = std::make_unique<Inspector> (controller);
    inspectorViewport = std::make_unique<juce::Viewport>();
    inspectorViewport->setViewedComponent (inspector.get(), false);
    inspectorViewport->setScrollBarsShown (true, false);
    inspectorViewport->setScrollBarThickness (8);
    addChildComponent (*inspectorViewport);
    toolbar = std::make_unique<Toolbar> (state, controller);
    addChildComponent (*toolbar);
    canvas = std::make_unique<Canvas> (state, controller);
    addChildComponent (*canvas);
    struct ChordHost : ChordLane::Host
    {
        ChordHost (Canvas& c, PianoRollController& p) : canvas (c), controller (p) {}
        Canvas& canvas;
        PianoRollController& controller;
        int headerWidth() const override { return juce::roundToInt (canvas.keyWidth()); }
        double xOfBeat (double beat) const override { return (beat * (double) MIDITiming::ticksPerBeat - canvas.scrollTickValue()) * canvas.pixelsPerTick(); }
        double beatAtX (double x) const override { return (x / canvas.pixelsPerTick() + canvas.scrollTickValue()) / (double) MIDITiming::ticksPerBeat; }
        double playheadX() const override { return canvas.playheadGridX(); }
        juce::Colour playheadColour() const override { return canvas.playheadColour(); }
        /** The row over the piano roll only. */
        void hide() override { controller.setShowsChordLane (false); }
        bool wheel (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
        {
            canvas.mouseWheelMove (e.getEventRelativeTo (&canvas), w);
            return true;
        }
        bool isOverPianoRoll() const override { return true; }
    };
    chordLane = std::make_unique<ChordLane> (state, std::make_unique<ChordHost> (*canvas, controller));
    addChildComponent (*chordLane);
    canvas->onScrollChanged = [this]
    {
        layoutScrollBars();
        chordLane->projectChanged();   // the name field too
    };
    canvas->onPlayheadTick = [this]
    {
        if (chordLane->isVisible()
            && std::abs (canvas->keyWidth() + drawable (canvas->playheadGridX()) - chordLane->lastPlayheadX) >= 0.5f)
            chordLane->repaint();
    };
    for (auto* bar : { &scrollBar, &rowsScrollBar })
    {
        bar->addListener (this);
        bar->setColour (juce::ScrollBar::thumbColourId, scrollThumb);
        bar->setAutoHide (true);   // no thumb when everything shows
        bar->setColour (juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);
        addChildComponent (*bar);
    }
    projectState.addChangeListener (this);
    controller.addChangeListener (this);
    refresh();
}

PianoRollView::~PianoRollView()
{
    controller.removeChangeListener (this);
    projectState.removeChangeListener (this);
}

void PianoRollView::paint (juce::Graphics& g)
{
    g.fillAll (rgb (0.08, 0.09, 0.11));
    if (controller.clip() == nullptr)
        centredText (g, tr ("Double-click a MIDI clip to edit it here."), getLocalBounds().toFloat(), white (0.5), uiFont (12.0f));
    else
    {
        g.setColour (white (0.12));
        g.fillRect (170, 0, 1, getHeight());
    }
}

void PianoRollView::resized()
{
    auto r = getLocalBounds();
    auto left = r.removeFromLeft (170);
    r.removeFromLeft (1);
    inspectorViewport->setBounds (left);
    inspector->setSize (left.getWidth() - (inspector->preferredHeight() > left.getHeight() ? 8 : 0), inspector->preferredHeight());
    inspector->resized();
    inspector->setSize (inspector->getWidth(), inspector->preferredHeight());
    toolbar->setBounds (r.removeFromTop (28));
    auto bar = r.removeFromBottom (20);   // as the mixer's scroll bar row
    bar.removeFromRight (20);
    r.removeFromRight (20);   // the rows' scroll bar
    if (showsChordLane())
        chordLane->setBounds (r.removeFromTop (ChordTrack::laneHeight));
    canvas->setBounds (r);
    scrollBar.setBounds (bar.withTrimmedLeft (juce::roundToInt (canvas->keyWidth())).reduced (0, 3));
    layoutScrollBars();
}

void PianoRollView::layoutScrollBars()
{
    if (canvas == nullptr)
        return;
    const auto bar = scrollBar.getBounds();
    const int left = canvas->getX() + juce::roundToInt (canvas->keyWidth());
    if (bar.getX() != left)
        scrollBar.setBounds (bar.withLeft (left));
    scrollBar.setRangeLimits (0.0, canvas->scrollableTicks(), juce::dontSendNotification);
    scrollBar.setCurrentRange (canvas->scrollTickValue(), canvas->visibleTicks(), juce::dontSendNotification);

    // Beside the rows only: the ruler and the lane below do not scroll with them.
    const auto rows = canvas->rowsArea().toNearestInt();
    rowsScrollBar.setBounds (canvas->getRight() + 3, canvas->getY() + rows.getY(), 14, rows.getHeight());
    rowsScrollBar.setRangeLimits (0.0, std::max (canvas->rowsHeight(), (double) canvas->rowsArea().getHeight()), juce::dontSendNotification);
    rowsScrollBar.setCurrentRange (canvas->rowsScroll(), (double) canvas->rowsArea().getHeight(), juce::dontSendNotification);
}

void PianoRollView::scrollBarMoved (juce::ScrollBar* bar, double newRangeStart)
{
    if (bar == &rowsScrollBar)
        canvas->scrollRowsFromBar (newRangeStart);
    else
        canvas->scrollFromBar (newRangeStart);
}

void PianoRollView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    refresh();
}

bool PianoRollView::showsChordLane() const
{
    return controller.clip() != nullptr && controller.showsChordLane() && projectState.chordTrack().has_value();
}

void PianoRollView::refresh()
{
    const bool hasClip = controller.clip() != nullptr;
    for (auto* c : std::initializer_list<juce::Component*> { inspectorViewport.get(), toolbar.get(), canvas.get(), &scrollBar, &rowsScrollBar })
        c->setVisible (hasClip);
    const bool showsChords = showsChordLane();
    if (hasClip != hadClip || showsChords != chordLane->isVisible())
    {
        hadClip = hasClip;
        chordLane->setVisible (showsChords);
        resized();
    }
    inspector->refresh();
    if (inspector->getHeight() != inspector->preferredHeight())
        resized();
    toolbar->refresh();
    canvas->contentDidChange();
    chordLane->projectChanged();
    repaint();
}
} // namespace mydaw
