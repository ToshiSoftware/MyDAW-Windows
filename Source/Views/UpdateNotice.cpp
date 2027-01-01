// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "UpdateNotice.h"
#include "Theme.h"
#include "../Models/Localization.h"

namespace mydaw
{
namespace
{
constexpr int panelWidth = 460;
constexpr int padding = 16;
constexpr int titleHeight = 24;
constexpr int buttonHeight = 28;
constexpr int topMargin = 12;
}

void UpdateNotice::show (juce::Component& parent, const juce::String& title, const juce::String& message,
                         std::function<void()> onDownload, std::function<void()> onReleaseNotes)
{
    // Owned by parent as a child; deleted by close() or componentBeingDeleted().
    auto* notice = new UpdateNotice (parent, title, message, std::move (onDownload), std::move (onReleaseNotes));
    parent.addAndMakeVisible (notice);
    notice->place();
    notice->toFront (false);
}

void UpdateNotice::show (juce::Component& parent, const juce::String& title, const juce::String& message)
{
    show (parent, title, message, {}, {});
}

UpdateNotice::UpdateNotice (juce::Component& parent, const juce::String& titleText, const juce::String& messageText,
                            std::function<void()> download, std::function<void()> notes)
    : parentComponent (&parent), title (titleText), message (messageText),
      onDownload (std::move (download)), onReleaseNotes (std::move (notes))
{
    downloadButton.setButtonText (tr ("Open Download Page"));
    notesButton.setButtonText (tr ("Release Notes"));
    laterButton.setButtonText (onDownload ? tr ("Later") : tr ("OK"));
    addAndMakeVisible (laterButton);
    if (onDownload)
        addAndMakeVisible (downloadButton);
    if (onReleaseNotes)
        addAndMakeVisible (notesButton);

    downloadButton.onClick = [this]
    {
        if (onDownload)
            onDownload();
        close();
    };
    notesButton.onClick = [this]
    {
        if (onReleaseNotes)
            onReleaseNotes();
    };
    laterButton.onClick = [this] { close(); };

    parent.addComponentListener (this);
}

UpdateNotice::~UpdateNotice()
{
    if (parentComponent != nullptr)
        parentComponent->removeComponentListener (this);
}

void UpdateNotice::close()
{
    // Not from inside the button's own callback.
    juce::Component::SafePointer<UpdateNotice> self (this);
    setVisible (false);
    juce::MessageManager::callAsync ([self]
    {
        if (auto* notice = self.getComponent())
        {
            if (auto* parent = notice->getParentComponent())
                parent->removeChildComponent (notice);
            delete notice;
        }
    });
}

void UpdateNotice::place()
{
    if (parentComponent == nullptr)
        return;
    const auto messageFont = Theme::font (12);
    juce::AttributedString text;
    text.append (message, messageFont, juce::Colours::white.withAlpha (0.85f));
    juce::TextLayout layout;
    layout.createLayout (text, (float) (panelWidth - padding * 2));
    const int messageHeight = (int) std::ceil (layout.getHeight());
    const int height = padding + titleHeight + 6 + messageHeight + 12 + buttonHeight + padding;
    const int width = juce::jmin (panelWidth, parentComponent->getWidth() - 20);
    setBounds ((parentComponent->getWidth() - width) / 2, topMargin, width, height);
}

void UpdateNotice::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRoundedRectangle (area.translated (0.0f, 3.0f), 10.0f);
    g.setColour (Theme::transportBackground);
    g.fillRoundedRectangle (area.reduced (0.5f), 10.0f);
    g.setColour (Theme::flagBlue.withAlpha (0.8f));
    g.drawRoundedRectangle (area.reduced (0.5f), 10.0f, 1.5f);

    auto content = getLocalBounds().reduced (padding);
    g.setColour (juce::Colours::white);
    g.setFont (Theme::font (14, true));
    g.drawText (title, content.removeFromTop (titleHeight), juce::Justification::centredLeft, true);
    content.removeFromTop (6);

    juce::AttributedString text;
    text.append (message, Theme::font (12), juce::Colours::white.withAlpha (0.85f));
    juce::TextLayout layout;
    layout.createLayout (text, (float) content.getWidth());
    layout.draw (g, content.removeFromTop ((int) std::ceil (layout.getHeight())).toFloat());
}

void UpdateNotice::resized()
{
    auto row = getLocalBounds().reduced (padding).removeFromBottom (buttonHeight);
    laterButton.setBounds (row.removeFromRight (90));
    row.removeFromRight (8);
    notesButton.setBounds (row.removeFromRight (130));
    row.removeFromRight (8);
    downloadButton.setBounds (row.removeFromRight (180));
}

void UpdateNotice::componentMovedOrResized (juce::Component&, bool, bool wasResized)
{
    if (wasResized)
        place();
}

void UpdateNotice::componentBeingDeleted (juce::Component&)
{
    // The parent deletes its children only if it owns them; it does not, so
    // leave before it goes.
    parentComponent = nullptr;
    delete this;
}
} // namespace mydaw
