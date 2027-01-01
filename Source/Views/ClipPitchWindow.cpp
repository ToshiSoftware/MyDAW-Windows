// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ClipPitchWindow.h"
#include "Theme.h"
#include "../Models/AppSettings.h"
#include "../Models/Localization.h"
#include "../Platform/ProcessUtils.h"

namespace mydaw
{
using namespace Theme;

namespace
{
constexpr int contentWidth = 440, padding = 16, rowHeight = 24, spacing = 12, fieldWidth = 56;

juce::TextLayout infoLayout (float width)
{
    juce::AttributedString text;
    text.append (tr ("Changes the pitch of the clips without changing their length. The recording itself is not changed."), font (11.0f), white (0.6));
    juce::TextLayout layout;
    layout.createLayout (text, width);
    return layout;
}

int textWidth (const juce::String& text, const juce::Font& f)
{
    return (int) std::ceil (juce::GlyphArrangement::getStringWidth (f, text));
}
} // namespace

// Content ------------------------------------------------------------------------------

void ClipPitchHost::Content::FormantBox::paintButton (juce::Graphics& g, bool isOver, bool)
{
    const auto box = juce::Rectangle<float> (1.0f, (float) getHeight() / 2.0f - 7.0f, 14.0f, 14.0f);
    const bool isOn = getToggleState() && ! isMixed;
    g.setColour (isOn || isMixed ? cyan.withAlpha (isOver ? 0.9f : 0.75f) : white (isOver ? 0.16 : 0.08));
    g.fillRoundedRectangle (box, 3.0f);
    g.setColour (white (0.4));
    g.drawRoundedRectangle (box, 3.0f, 1.0f);
    g.setColour (juce::Colours::black);
    if (isMixed)
        g.fillRect (box.withSizeKeepingCentre (8.0f, 2.0f));
    else if (isOn)
    {
        juce::Path tick;
        tick.startNewSubPath (box.getX() + 3.0f, box.getCentreY());
        tick.lineTo (box.getX() + 6.0f, box.getBottom() - 4.0f);
        tick.lineTo (box.getRight() - 3.0f, box.getY() + 4.0f);
        g.strokePath (tick, juce::PathStrokeType (2.0f));
    }
    g.setColour (white (0.92));
    g.setFont (font (12.0f));
    g.drawText (getButtonText(), getLocalBounds().withTrimmedLeft (21), juce::Justification::centredLeft, false);
}

ClipPitchHost::Content::Content (ProjectState& state) : projectState (state)
{
    for (int row = 0; row < rowCount; ++row)
    {
        auto& s = sliders[row];
        const double highest = row == semitones ? ClipPitchEditor::highestSemitones : ClipPitchEditor::highestCents;
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        s.setRange (-highest, highest, 1.0);
        s.setWantsKeyboardFocus (false);
        s.setMouseClickGrabsKeyboardFocus (false);
        s.setScrollWheelEnabled (false);   // each notch would convert the clips
        s.onValueChange = [this, row] { setValue (row, juce::roundToInt (sliders[row].getValue())); };
        s.onDragStart = [this] { grabKeyboardFocus(); };   // a number being typed gives way
        s.onDragEnd = [this] { applySoon(); };
        addAndMakeVisible (s);

        auto& f = fields[row];
        f.setJustification (juce::Justification::centredRight);
        f.setFont (monoFont (12.0f));
        f.setColour (juce::TextEditor::backgroundColourId, white (0.10));
        f.setColour (juce::TextEditor::textColourId, white (0.92));
        f.setColour (juce::TextEditor::outlineColourId, white (0.18));
        f.setColour (juce::TextEditor::focusedOutlineColourId, cyan.withAlpha (0.7f));
        f.setSelectAllWhenFocused (true);
        f.setIndents (4, 3);
        // Each change counts at once, so Apply takes what is shown.
        f.onTextChange = [this, row]
        {
            if (const auto number = ClipPitchEditor::number (fields[row].getText()); number && fields[row].hasKeyboardFocus (true))
                setValue (row, *number);
        };
        f.onReturnKey = [this] { apply(); };
        f.onEscapeKey = [this] { projectState.closeClipPitch(); };
        f.onFocusLost = [this, row] { fields[row].setText (ClipPitchEditor::formatted (value (row)), false); };
        addAndMakeVisible (f);
    }
    formants.setButtonText (tr ("Keep Formants"));
    formants.setTooltip (tr ("Keeps the character of a voice when its pitch changes. Meant for vocals; leave it off for drums and chords."));
    formants.onClick = [this]
    {
        auto* editor = projectState.clipPitchEditor();
        if (editor == nullptr)
            return;
        editor->keepsFormants = ! editor->keepsFormants.value_or (false);   // on first when the clips differ
        refresh();
        applySoon();
    };
    resetButton.setButtonText (tr ("Reset to 0"));
    resetButton.onClick = [this]
    {
        if (auto* editor = projectState.clipPitchEditor())
            editor->resetToZero();
        refresh();
        applySoon();
    };
    closeButton.setButtonText (tr ("Close"));
    closeButton.onClick = [this] { projectState.closeClipPitch(); };
    applyButton.setButtonText (tr ("Apply"));
    applyButton.addShortcut (juce::KeyPress (juce::KeyPress::returnKey));   // blue; the window handles the key first
    applyButton.onClick = [this] { applySoon(); };
    for (juce::Button* b : std::initializer_list<juce::Button*> { &formants, &resetButton, &closeButton, &applyButton })
    {
        b->setWantsKeyboardFocus (false);
        b->setMouseClickGrabsKeyboardFocus (false);
        addAndMakeVisible (*b);
    }
    setWantsKeyboardFocus (true);
    refresh();
    const int infoHeight = (int) std::ceil (infoLayout ((float) (contentWidth - 2 * padding)).getHeight());
    setSize (contentWidth, padding + infoHeight + spacing + rowCount * rowHeight + 10 + spacing + 26 + spacing + 16 + spacing + 26 + padding);
}

std::optional<int> ClipPitchHost::Content::value (int row) const
{
    const auto* editor = projectState.clipPitchEditor();
    return editor == nullptr ? std::nullopt : row == semitones ? editor->semitones() : editor->cents();
}

void ClipPitchHost::Content::setValue (int row, int newValue)
{
    auto* editor = projectState.clipPitchEditor();
    if (editor == nullptr)
        return;
    if (row == semitones)
        editor->setSemitones (newValue);
    else
        editor->setCents (newValue);
    refresh();
}

void ClipPitchHost::Content::apply()
{
    projectState.applyClipPitch();
    // Space plays only while no number is being typed.
    if (isShowing())
        grabKeyboardFocus();
}

void ClipPitchHost::Content::applySoon()
{
    juce::MessageManager::callAsync ([self = juce::Component::SafePointer<Content> (this)]
    {
        if (self != nullptr)
            self->apply();
    });
}

void ClipPitchHost::Content::refresh()
{
    const auto* editor = projectState.clipPitchEditor();
    if (editor == nullptr)
        return;   // about to close
    for (int row = 0; row < rowCount; ++row)
    {
        sliders[row].setValue (value (row).value_or (0), juce::dontSendNotification);
        if (! fields[row].hasKeyboardFocus (true))
            fields[row].setText (ClipPitchEditor::formatted (value (row)), false);
    }
    formants.isMixed = ! editor->keepsFormants.has_value();
    formants.setToggleState (editor->keepsFormants.value_or (false), juce::dontSendNotification);
    presentPitch = editor->presentPitch.isEmpty() ? juce::String()
                                                  : trFormat ("Present pitch: %@ cents (A = 440 Hz)", { editor->presentPitch });
    clipCount = trFormat ("Clips: %lld", { juce::String (editor->clipCount()) });
    applyButton.setEnabled (projectState.canChangeClipPitch() && projectState.changesClipPitch());
    formants.repaint();
    repaint();
}

void ClipPitchHost::Content::paint (juce::Graphics& g)
{
    g.fillAll (windowBackground);
    infoLayout ((float) info.getWidth()).draw (g, info.toFloat());
    g.setFont (font (12.0f));
    g.setColour (white (0.92));
    g.drawText (tr ("Semitones"), names[semitones], juce::Justification::centredLeft, false);
    g.drawText (tr ("Cents"), names[cents], juce::Justification::centredLeft, false);
    g.drawText (presentPitch, presentArea, juce::Justification::centredLeft, false);
    g.setFont (font (11.0f));
    g.setColour (white (0.6));
    g.drawText (clipCount, countArea, juce::Justification::centredLeft, false);
}

void ClipPitchHost::Content::resized()
{
    auto area = getLocalBounds().reduced (padding);
    auto bottom = area.removeFromBottom (26);
    applyButton.setBounds (bottom.removeFromRight (84));
    bottom.removeFromRight (8);
    closeButton.setBounds (bottom.removeFromRight (84));
    bottom.removeFromRight (8);
    countArea = bottom;
    area.removeFromBottom (spacing);
    presentArea = area.removeFromBottom (16);   // kept free in any case, so the window keeps its size
    area.removeFromBottom (spacing);
    auto options = area.removeFromBottom (26);
    resetButton.setBounds (options.removeFromRight (std::max (84, textWidth (resetButton.getButtonText(), font (12.0f)) + 28)));
    formants.setBounds (options.removeFromLeft (textWidth (formants.getButtonText(), font (12.0f)) + 30));
    area.removeFromBottom (spacing);
    const int nameWidth = std::max (textWidth (tr ("Semitones"), font (12.0f)), textWidth (tr ("Cents"), font (12.0f))) + 12;
    for (int row = rowCount; --row >= 0;)
    {
        auto line = area.removeFromBottom (rowHeight);
        names[row] = line.removeFromLeft (nameWidth);
        fields[row].setBounds (line.removeFromRight (fieldWidth));
        line.removeFromRight (8);
        sliders[row].setBounds (line);
        area.removeFromBottom (row > 0 ? 10 : spacing);
    }
    info = area;
}

// Window -------------------------------------------------------------------------------

class ClipPitchHost::Window : public juce::DocumentWindow, private juce::KeyListener
{
public:
    explicit Window (ClipPitchHost& h)
        : DocumentWindow (tr ("Change Pitch"), windowBackground, DocumentWindow::closeButton), host (h), content (h.projectState)
    {
        setUsingNativeTitleBar (true);
        setContentNonOwned (&content, true);
        setResizable (false, false);
        // Space and the other keys work as in the main window. Return and Escape
        // are this window's own: the listener added last is asked first.
        addKeyListener (host.commands.getKeyMappings());
        addKeyListener (this);
    }

    ~Window() override
    {
        removeKeyListener (this);
        clearContentComponent();
    }

    void closeButtonPressed() override { host.projectState.closeClipPitch(); }

private:
    ClipPitchHost& host;

public:
    Content content;

private:
    using juce::DocumentWindow::keyPressed;
    bool keyPressed (const juce::KeyPress& key, juce::Component*) override
    {
        if (key == juce::KeyPress (juce::KeyPress::escapeKey))
        {
            host.projectState.closeClipPitch();
            return true;
        }
        if (key == juce::KeyPress (juce::KeyPress::returnKey))
        {
            content.apply();
            return true;
        }
        return false;
    }
};

// ClipPitchHost ------------------------------------------------------------------------

ClipPitchHost::ClipPitchHost (ProjectState& state, juce::ApplicationCommandManager& c, juce::Component& view)
    : projectState (state), commands (c), mainView (view)
{
    projectState.addChangeListener (this);
}

ClipPitchHost::~ClipPitchHost()
{
    projectState.removeChangeListener (this);
    hide();
}

void ClipPitchHost::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (projectState.clipPitchEditor() == nullptr)
        hide();
    else if (window == nullptr)
        show();
    else if (shownSerial != projectState.clipPitchEditorSerial())
    {
        shownSerial = projectState.clipPitchEditorSerial();
        window->content.grabKeyboardFocus();   // a number half typed was for the clips before
        window->content.refresh();
        window->toFront (true);
    }
    else
        window->content.refresh();
}

void ClipPitchHost::show()
{
    shownSerial = projectState.clipPitchEditorSerial();
    window = std::make_unique<Window> (*this);
    const int width = window->getWidth(), height = window->getHeight();
    const auto saved = AppSettings::get().properties().getValue (AppSettings::clipPitchWindowKey);
    if (saved.isEmpty() || ! window->restoreWindowStateFromString (saved))
        window->centreAroundComponent (&mainView, width, height);
    else
        window->setSize (width, height);   // the place only: the text's height goes by the language
    window->setVisible (true);
    if (auto* top = mainView.getTopLevelComponent())
        ProcessUtils::setOwnerWindow (window->getWindowHandle(), top->getWindowHandle());
    window->toFront (true);
    window->content.grabKeyboardFocus();
}

void ClipPitchHost::hide()
{
    if (window == nullptr)
        return;
    AppSettings::get().properties().setValue (AppSettings::clipPitchWindowKey, window->getWindowStateAsString());
    window = nullptr;
}
} // namespace mydaw
