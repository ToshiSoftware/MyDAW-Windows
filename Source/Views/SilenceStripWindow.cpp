// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "SilenceStripWindow.h"
#include "Theme.h"
#include "../Models/AppSettings.h"
#include "../Models/ClipLayering.h"
#include "../Models/Localization.h"
#include "../Platform/ProcessUtils.h"

namespace mydaw
{
using namespace Theme;

namespace
{
constexpr int contentWidth = 460, padding = 16, rowHeight = 22, rowSpacing = 10;

/** A slider of short times has finer steps there: position 0 ... 1, to whole milliseconds. */
double timeAt (double position, double low, double high)
{
    return std::round ((low + std::pow (position, 3.0) * (high - low)) * 1000.0) / 1000.0;
}

double positionOf (double time, double low, double high)
{
    return std::cbrt (std::max (0.0, (time - low) / (high - low)));
}

juce::String timeText (double seconds)
{
    return seconds < 1.0 ? juce::String::formatted ("%.0f ms", seconds * 1000.0) : juce::String::formatted ("%.2f s", seconds);
}

juce::String infoText()
{
    return tr ("Cuts silent parts out of the clips. The fades are added outside the detected sound. The recording itself is not changed.");
}

juce::TextLayout infoLayout (float width)
{
    juce::AttributedString text;
    text.append (infoText(), font (11.0f), white (0.6));
    juce::TextLayout layout;
    layout.createLayout (text, width);
    return layout;
}
} // namespace

// Content ------------------------------------------------------------------------------

SilenceStripHost::Content::Content (ProjectState& state) : projectState (state)
{
    for (auto& s : sliders)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        s.setRange (0.0, 1.0);
        // Space and the other keys belong to the window, not to the last slider moved.
        s.setWantsKeyboardFocus (false);
        s.setMouseClickGrabsKeyboardFocus (false);
        s.onValueChange = [this] { sliderMoved(); };
        addAndMakeVisible (s);
    }
    sliders[threshold].setRange (SilenceSettings::lowestThreshold, SilenceSettings::highestThreshold, 0.5);
    sliders[curve].setRange (Fade::minimumMidpoint, Fade::maximumMidpoint);
    okButton.setButtonText (tr ("OK"));
    okButton.addShortcut (juce::KeyPress (juce::KeyPress::returnKey));   // blue; the window handles the key first
    okButton.onClick = [this] { projectState.applyStripSilence(); };
    cancelButton.setButtonText (tr ("Cancel"));
    cancelButton.onClick = [this] { projectState.cancelStripSilence(); };
    for (auto* b : { &okButton, &cancelButton })
    {
        b->setWantsKeyboardFocus (false);
        b->setMouseClickGrabsKeyboardFocus (false);
        addAndMakeVisible (*b);
    }
    setWantsKeyboardFocus (true);
    load();
    const int infoHeight = (int) std::ceil (infoLayout ((float) (contentWidth - 2 * padding)).getHeight());
    setSize (contentWidth, padding + infoHeight + 14 + rowCount * (rowHeight + rowSpacing) + 6 + 26 + padding);
}

void SilenceStripHost::Content::load()
{
    if (const auto* preview = projectState.silencePreview())
    {
        const auto& s = preview->settings();
        sliders[threshold].setValue (s.thresholdDB, juce::dontSendNotification);
        sliders[minimumSilence].setValue (positionOf (s.minimumSilence, SilenceSettings::shortestSilence, SilenceSettings::longestSilence), juce::dontSendNotification);
        sliders[fade].setValue (positionOf (s.fade, 0.0, SilenceSettings::longestFade), juce::dontSendNotification);
        sliders[curve].setValue (s.midpoint, juce::dontSendNotification);
    }
    refresh();
}

void SilenceStripHost::Content::sliderMoved()
{
    SilenceSettings s;
    s.thresholdDB = sliders[threshold].getValue();
    s.minimumSilence = timeAt (sliders[minimumSilence].getValue(), SilenceSettings::shortestSilence, SilenceSettings::longestSilence);
    s.fade = timeAt (sliders[fade].getValue(), 0.0, SilenceSettings::longestFade);
    s.midpoint = sliders[curve].getValue();
    projectState.setSilenceSettings (s);
    refresh();
}

void SilenceStripHost::Content::refresh()
{
    const auto* preview = projectState.silencePreview();
    if (preview == nullptr)
        return;   // about to close
    const auto& s = preview->settings();
    shape = s.curve();
    values[threshold] = juce::String::formatted ("%.1f dB", s.thresholdDB);
    values[minimumSilence] = timeText (s.minimumSilence);
    values[fade] = timeText (s.fade);
    if (shape.kind == FadeCurve::Kind::equalPower)
        values[curve] = tr ("Equal Power");
    else if (shape.midpoint == 0.5)
        values[curve] = tr ("Linear");
    else
        values[curve] = juce::String::formatted ("%.1f dB", 20.0 * std::log10 (shape.midpoint));

    isWarning = preview->isAllSilent();
    if (isWarning)
        summary = tr ("All of it is below the threshold.");
    else if (! preview->changesAnything())
        summary = tr ("Nothing to remove with these settings.");
    else
        summary = trFormat ("%lld \xe2\x86\x92 %lld clips, %@ s removed",
                            { juce::String (preview->clipCount()), juce::String (preview->pieceCount()),
                              juce::String::formatted ("%.1f", preview->removedDuration()) });
    okButton.setEnabled (! isWarning && preview->changesAnything());
    repaint();
}

void SilenceStripHost::Content::paint (juce::Graphics& g)
{
    g.fillAll (windowBackground);
    infoLayout ((float) info.getWidth()).draw (g, info.toFloat());
    const juce::String titles[] = { tr ("Threshold"), tr ("Minimum Silence"), tr ("Fade Time"), tr ("Fade Curve") };
    g.setFont (font (12.0f));
    for (int row = 0; row < rowCount; ++row)
    {
        g.setColour (white (0.92));
        g.drawText (titles[row], names[row], juce::Justification::centredLeft, false);
        g.drawText (values[row], valueAreas[row], juce::Justification::centredRight, false);
    }
    // A fade-in of the chosen shape.
    juce::Path path;
    const auto box = curveIcon.toFloat();
    for (int step = 0; step <= 24; ++step)
    {
        const double ramp = step / 24.0;
        const juce::Point<float> p (box.getX() + box.getWidth() * (float) ramp, box.getY() + box.getHeight() * (float) (1.0 - Fade::value (shape, ramp)));
        step == 0 ? path.startNewSubPath (p) : path.lineTo (p);
    }
    g.strokePath (path, juce::PathStrokeType (1.5f));

    g.setFont (font (11.0f));
    g.setColour (isWarning ? orange : white (0.6));
    g.drawFittedText (summary, summaryArea, juce::Justification::centredLeft, 2, 1.0f);
}

void SilenceStripHost::Content::resized()
{
    auto area = getLocalBounds().reduced (padding);
    auto bottom = area.removeFromBottom (26);
    okButton.setBounds (bottom.removeFromRight (84));
    bottom.removeFromRight (8);
    cancelButton.setBounds (bottom.removeFromRight (84));
    bottom.removeFromRight (8);
    summaryArea = bottom;
    area.removeFromBottom (6);
    for (int row = rowCount; --row >= 0;)
    {
        area.removeFromBottom (rowSpacing);
        auto line = area.removeFromBottom (rowHeight);
        names[row] = line.removeFromLeft (112);
        valueAreas[row] = line.removeFromRight (92);
        if (row == curve)
        {
            curveIcon = line.removeFromRight (26).withSizeKeepingCentre (26, 18);
            line.removeFromRight (8);
        }
        sliders[row].setBounds (line);
    }
    info = area.withTrimmedBottom (8);
}

// Window -------------------------------------------------------------------------------

class SilenceStripHost::Window : public juce::DocumentWindow, private juce::KeyListener
{
public:
    explicit Window (SilenceStripHost& h)
        : DocumentWindow (tr ("Strip Silence"), windowBackground, DocumentWindow::closeButton), host (h), content (h.projectState)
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

    /** The close button cancels. */
    void closeButtonPressed() override { host.projectState.cancelStripSilence(); }

private:
    SilenceStripHost& host;

public:
    Content content;

private:
    using juce::DocumentWindow::keyPressed;
    bool keyPressed (const juce::KeyPress& key, juce::Component*) override
    {
        if (key == juce::KeyPress (juce::KeyPress::escapeKey))
        {
            host.projectState.cancelStripSilence();
            return true;
        }
        if (key == juce::KeyPress (juce::KeyPress::returnKey))
        {
            if (content.okButton.isEnabled())
                host.projectState.applyStripSilence();
            return true;
        }
        return false;
    }
};

// SilenceStripHost ---------------------------------------------------------------------

SilenceStripHost::SilenceStripHost (ProjectState& state, juce::ApplicationCommandManager& c, juce::Component& view)
    : projectState (state), commands (c), mainView (view)
{
    projectState.addChangeListener (this);
}

SilenceStripHost::~SilenceStripHost()
{
    projectState.removeChangeListener (this);
    hide();
}

void SilenceStripHost::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (projectState.silencePreview() == nullptr)
        hide();
    else if (window == nullptr)
        show();
    else if (shownSerial != projectState.silencePreviewSerial())
    {
        shownSerial = projectState.silencePreviewSerial();
        window->content.load();
        window->toFront (true);
    }
    else
        window->content.refresh();
}

void SilenceStripHost::show()
{
    shownSerial = projectState.silencePreviewSerial();
    window = std::make_unique<Window> (*this);
    const int width = window->getWidth(), height = window->getHeight();
    const auto saved = AppSettings::get().properties().getValue (AppSettings::stripSilenceWindowKey);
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

void SilenceStripHost::hide()
{
    if (window == nullptr)
        return;
    AppSettings::get().properties().setValue (AppSettings::stripSilenceWindowKey, window->getWindowStateAsString());
    window = nullptr;
}
} // namespace mydaw
