// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "FadeSettingsDialog.h"
#include "Theme.h"
#include "../Models/ClipLayering.h"
#include "../Models/Localization.h"

namespace mydaw
{
using namespace Theme;

namespace
{
/** The fade shapes to choose from. */
std::vector<std::pair<juce::String, FadeCurve>> shapes()
{
    return { { tr ("Auto"), FadeCurve() },
             { tr ("Linear"), Fade::linear() },
             { tr ("Equal Power"), Fade::equalPower() },
             { tr ("Gentle"), { FadeCurve::Kind::bend, 0.2 } },
             { tr ("Steep"), { FadeCurve::Kind::bend, 0.8 } } };
}

/** Full-width digits and signs, as a Japanese input method types them, made plain. */
juce::String halfWidth (const juce::String& text)
{
    juce::String result;
    for (auto p = text.getCharPointer(); ! p.isEmpty(); ++p)
    {
        const auto c = *p;
        result += juce::String::charToString (c >= 0xff01 && c <= 0xff5e ? (juce::juce_wchar) (c - 0xfee0) : c == 0x3000 ? (juce::juce_wchar) ' ' : c);
    }
    return result;
}
} // namespace

FadeSettingsDialog::FadeSettingsDialog (ProjectState& s) : state (&s)
{
    const auto& settings = s.fadeSettings();
    const auto choices = shapes();
    for (auto* row : { &in, &out })
    {
        const bool atStart = row == &in;
        row->duration = settings.duration (atStart);
        row->text = juce::String::formatted ("%g", std::round (row->duration * 10000.0) / 10.0);
        row->length.setFont (font (12.0f));
        row->length.setJustification (juce::Justification::centredRight);
        row->length.setSelectAllWhenFocused (true);
        row->length.setText (row->text, juce::dontSendNotification);
        row->length.onReturnKey = [this] { confirm(); };
        row->length.onEscapeKey = [this] { close(); };
        addAndMakeVisible (row->length);
        for (int i = 0; i < (int) choices.size(); ++i)
        {
            row->shape.addItem (choices[(size_t) i].first, i + 1);
            if (Fade::equal (choices[(size_t) i].second, settings.curve (atStart)))
                row->shape.setSelectedId (i + 1, juce::dontSendNotification);
        }
        if (row->shape.getSelectedId() == 0)
            row->shape.setSelectedId (1, juce::dontSendNotification);
        addAndMakeVisible (row->shape);
    }
    okButton.setButtonText (tr ("OK"));
    okButton.addShortcut (juce::KeyPress (juce::KeyPress::returnKey));
    okButton.onClick = [this] { confirm(); };
    cancelButton.setButtonText (tr ("Cancel"));
    cancelButton.onClick = [this] { close(); };
    addAndMakeVisible (okButton);
    addAndMakeVisible (cancelButton);
    setSize (400, 204);
}

std::optional<double> FadeSettingsDialog::lengthOf (const Row& row)
{
    if (row.length.getText() == row.text)
        return row.duration;
    const auto typed = halfWidth (row.length.getText()).trim();
    if (typed.isEmpty() || ! typed.containsOnly ("0123456789.") || typed.indexOfChar ('.') != typed.lastIndexOfChar ('.') || typed == ".")
        return std::nullopt;
    const double seconds = typed.getDoubleValue() / 1000.0;
    return seconds <= ClipFadeSettings::maximumDuration ? std::optional<double> (seconds) : std::nullopt;
}

void FadeSettingsDialog::confirm()
{
    const auto inLength = lengthOf (in), outLength = lengthOf (out);
    if (! inLength.has_value() || ! outLength.has_value())
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, tr ("Fade Shape Settings"),
                                                tr ("Enter a time from 0 to 10000 ms."), tr ("OK"), this);
        return;
    }
    if (auto* project = state.get())
    {
        const auto choices = shapes();
        ClipFadeSettings settings;
        settings.inDuration = *inLength;
        settings.outDuration = *outLength;
        settings.inCurve = choices[(size_t) std::max (0, in.shape.getSelectedId() - 1)].second;
        settings.outCurve = choices[(size_t) std::max (0, out.shape.getSelectedId() - 1)].second;
        project->setFadeSettings (settings);
    }
    close();
}

void FadeSettingsDialog::close()
{
    if (auto* window = findParentComponentOfClass<juce::DialogWindow>())
        window->exitModalState (0);
}

void FadeSettingsDialog::paint (juce::Graphics& g)
{
    g.fillAll (windowBackground);
    g.setColour (white (0.75));
    g.setFont (font (11.5f));
    g.drawFittedText (tr ("Length and shape of the fades that are added automatically when a clip is moved onto another clip. Clips that already have a fade are not changed. 0 ms: no fade is added."),
                      info, juce::Justification::topLeft, 6, 1.0f);
    g.setColour (white (0.92));
    g.setFont (font (12.0f));
    g.drawText (tr ("Fade In"), in.name, juce::Justification::centredLeft, false);
    g.drawText (tr ("Fade Out"), out.name, juce::Justification::centredLeft, false);
    for (const auto* row : { &in, &out })
        g.drawText ("ms", row->unit, juce::Justification::centredLeft, false);
}

void FadeSettingsDialog::resized()
{
    auto area = getLocalBounds().reduced (16);
    auto buttons = area.removeFromBottom (28);
    okButton.setBounds (buttons.removeFromRight (90));
    buttons.removeFromRight (8);
    cancelButton.setBounds (buttons.removeFromRight (90));
    area.removeFromBottom (16);
    for (auto* row : { &out, &in })
    {
        auto line = area.removeFromBottom (26);
        row->name = line.removeFromLeft (110);
        row->length.setBounds (line.removeFromLeft (70));
        line.removeFromLeft (6);
        row->unit = line.removeFromLeft (28);
        row->shape.setBounds (line);
        area.removeFromBottom (8);
    }
    info = area;
}

void FadeSettingsDialog::show (juce::Component* parent, ProjectState& state)
{
    juce::DialogWindow::LaunchOptions options;
    auto* dialog = new FadeSettingsDialog (state);
    options.content.setOwned (dialog);
    options.dialogTitle = tr ("Fade Shape Settings");
    options.dialogBackgroundColour = windowBackground;
    options.componentToCentreAround = parent;
    options.useNativeTitleBar = true;
    options.resizable = false;
    options.escapeKeyTriggersCloseButton = true;
    options.launchAsync();
    dialog->in.length.grabKeyboardFocus();
}
} // namespace mydaw
