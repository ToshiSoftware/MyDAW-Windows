// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ProjectSelectionView.h"
#include "Theme.h"
#include "../AppInfo.h"
#include "../Models/Localization.h"

namespace mydaw
{
namespace
{
const juce::Colour orange (0xffff9500);   // SwiftUI .orange

float textWidth (const juce::Font& font, const juce::String& text)
{
    return juce::GlyphArrangement::getStringWidth (font, text);
}

/** The SF Symbol "waveform", drawn as bars. */
void drawWaveformGlyph (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour)
{
    static const float heights[] = { 0.25f, 0.55f, 0.85f, 0.45f, 1.0f, 0.6f, 0.3f, 0.75f, 0.4f };
    const auto count = (int) std::size (heights);
    const auto step = area.getWidth() / (float) count;
    g.setColour (colour);
    for (int i = 0; i < count; ++i)
    {
        const auto h = area.getHeight() * heights[i];
        g.fillRoundedRectangle (area.getX() + step * (float) i + step * 0.3f, area.getCentreY() - h * 0.5f,
                                step * 0.4f, h, step * 0.2f);
    }
}
} // namespace

//==============================================================================
class ProjectSelectionView::BigButton : public juce::Button
{
public:
    BigButton (const juce::String& text, bool plusIcon) : juce::Button (text), isPlus (plusIcon) {}

    void paintButton (juce::Graphics& g, bool highlighted, bool down) override
    {
        auto bounds = getLocalBounds().toFloat();
        g.setColour (down ? orange.darker (0.25f) : highlighted ? orange.brighter (0.1f) : orange);
        g.fillRoundedRectangle (bounds, 8.0f);

        const juce::Font font (Theme::font (14.0f, true));
        const auto label = getButtonText();
        const auto iconSize = 14.0f;
        const auto total = iconSize + 6.0f + textWidth (font, label);
        auto x = bounds.getCentreX() - total * 0.5f;
        const auto cy = bounds.getCentreY();

        g.setColour (juce::Colours::white);
        if (isPlus)
        {
            g.fillRect (x, cy - 1.0f, iconSize, 2.0f);
            g.fillRect (x + iconSize * 0.5f - 1.0f, cy - iconSize * 0.5f, 2.0f, iconSize);
        }
        else
        {
            // Folder outline
            juce::Path folder;
            folder.startNewSubPath (x, cy - 5.0f);
            folder.lineTo (x + 5.0f, cy - 5.0f);
            folder.lineTo (x + 6.5f, cy - 3.5f);
            folder.lineTo (x + iconSize, cy - 3.5f);
            folder.lineTo (x + iconSize, cy + 5.0f);
            folder.lineTo (x, cy + 5.0f);
            folder.closeSubPath();
            g.strokePath (folder, juce::PathStrokeType (1.4f));
        }
        x += iconSize + 6.0f;
        g.setFont (font);
        g.drawText (label, juce::Rectangle<float> (x, bounds.getY(), bounds.getRight() - x, bounds.getHeight()),
                    juce::Justification::centredLeft, false);
    }

private:
    bool isPlus;
};

//==============================================================================
class ProjectSelectionView::RecentRow : public juce::Component, public juce::SettableTooltipClient
{
public:
    RecentRow (ProjectSelectionView& ownerView) : owner (ownerView) {}

    void setEntry (const RecentProject& e)
    {
        entry = e;
        setTooltip (entry.exists() ? entry.path : trFormat ("Not found: %@", { entry.path }));
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto exists = entry.exists();
        auto bounds = getLocalBounds().reduced (12, 0);
        const juce::Font font (Theme::font (13.0f));
        g.setFont (font);

        const auto date = entry.lastSavedAt.formatted ("%Y/%m/%d %H:%M");
        const auto dateWidth = (int) std::ceil (textWidth (font, date)) + 2;
        g.setColour (juce::Colours::white.withAlpha (exists ? 0.55f : 0.3f));
        g.drawText (date, bounds.removeFromRight (dateWidth), juce::Justification::centredRight, false);
        bounds.removeFromRight (8);

        const auto name = entry.name();
        const auto nameWidth = juce::jmin ((float) bounds.getWidth(), textWidth (font, name));
        nameArea = bounds.withWidth ((int) std::ceil (nameWidth));
        if (exists)
        {
            g.setColour (orange);
            g.drawText (name, bounds, juce::Justification::centredLeft, true);
            if (hovering)
                g.fillRect ((float) nameArea.getX(), (float) bounds.getCentreY() + 7.0f, nameWidth, 1.0f);
        }
        else
        {
            g.setColour (juce::Colours::white.withAlpha (0.35f));
            g.drawText (name, bounds, juce::Justification::centredLeft, true);
            g.fillRect ((float) nameArea.getX(), (float) bounds.getCentreY(), nameWidth, 1.0f);   // strikethrough
        }
    }

    void mouseMove (const juce::MouseEvent& e) override { updateHover (e.getPosition()); }
    void mouseExit (const juce::MouseEvent&) override { updateHover ({ -1, -1 }); }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            juce::PopupMenu menu;
            const auto path = entry.path;
            auto* recent = &owner.recentProjects;
            menu.addItem (tr ("Remove from List"), [recent, path] { recent->remove (path); });
            menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
            return;
        }
        if (entry.exists() && nameArea.contains (e.getPosition()) && ! e.mouseWasDraggedSinceMouseDown())
        {
            // Opening the project removes the start screen: copy what is needed first.
            auto& state = owner.projectState;
            const auto chosen = entry;
            juce::MessageManager::callAsync ([&state, chosen] { state.openRecentProject (chosen); });
        }
    }

private:
    ProjectSelectionView& owner;
    RecentProject entry;
    juce::Rectangle<int> nameArea;
    bool hovering = false;

    void updateHover (juce::Point<int> p)
    {
        const auto now = entry.exists() && nameArea.contains (p);
        if (now != hovering)
        {
            hovering = now;
            setMouseCursor (hovering ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
            repaint();
        }
    }
};

//==============================================================================
ProjectSelectionView::ProjectSelectionView (ProjectState& state, RecentProjects& recent)
    : projectState (state), recentProjects (recent)
{
    newButton = std::make_unique<BigButton> (tr ("New Project"), true);
    newButton->setTooltip (tr ("Create a new project"));
    newButton->onClick = [this] { projectState.createNewProject(); };
    addAndMakeVisible (*newButton);

    openButton = std::make_unique<BigButton> (tr ("Open Project"), false);
    openButton->setTooltip (tr ("Open an existing project"));
    openButton->onClick = [this] { projectState.openProjectWithChooser(); };
    addAndMakeVisible (*openButton);

    list.setModel (this);
    list.setRowHeight (26);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.setColour (juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (list);

    recentProjects.addChangeListener (this);
    setWantsKeyboardFocus (true);
}

ProjectSelectionView::~ProjectSelectionView()
{
    recentProjects.removeChangeListener (this);
    list.setModel (nullptr);
}

void ProjectSelectionView::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff141414));   // black at 92 % over the window

    auto area = getLocalBounds();
    const auto contentHeight = 42 + 24 + 34 + 24 + 14 + 24 + 20 + 24 + 100 + 24 + 20 + 240;
    auto top = juce::jmax (24, (area.getHeight() - contentHeight) / 2);
    auto row = [&] (int height) { auto r = juce::Rectangle<int> (0, top, area.getWidth(), height); top += height; return r; };

    drawWaveformGlyph (g, row (42).withSizeKeepingCentre (48, 42).toFloat(), orange);
    top += 24;
    g.setColour (juce::Colours::white);
    g.setFont (Theme::font (28.0f, true));
    g.drawText ("MyDAW", row (34), juce::Justification::centred);
    top += 24;
    g.setColour (juce::Colours::white.withAlpha (0.55f));
    g.setFont (Theme::font (11.0f));
    g.drawText (trFormat ("Version %@", { AppInfo::version }), row (14), juce::Justification::centred);
    top += 24;
    g.setColour (juce::Colours::white.withAlpha (0.7f));
    g.setFont (Theme::font (14.0f));
    g.drawText (tr ("Create a new project or open a project file"), row (20), juce::Justification::centred);

    // The recent list's caption and frame
    g.setColour (juce::Colours::white.withAlpha (0.7f));
    g.setFont (Theme::font (12.0f, true));
    g.drawText (tr ("Recent Projects"), listFrame.withY (listFrame.getY() - 20).withHeight (16), juce::Justification::left);
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRoundedRectangle (listFrame.toFloat(), 8.0f);
    g.setColour (juce::Colours::white.withAlpha (0.12f));
    g.drawRoundedRectangle (listFrame.toFloat().reduced (0.5f), 8.0f, 1.0f);

    if (recentProjects.entries().empty())
    {
        g.setColour (juce::Colours::white.withAlpha (0.4f));
        g.setFont (Theme::font (12.0f));
        g.drawText (tr ("No recent projects"), listFrame.withHeight (48), juce::Justification::centred);
    }
}

void ProjectSelectionView::resized()
{
    auto area = getLocalBounds();
    const auto contentHeight = 42 + 24 + 34 + 24 + 14 + 24 + 20 + 24 + 100 + 24 + 20 + 240;
    const auto top = juce::jmax (24, (area.getHeight() - contentHeight) / 2);
    const auto buttonsTop = top + 42 + 24 + 34 + 24 + 14 + 24 + 20 + 24;
    const auto centreX = area.getCentreX();
    newButton->setBounds (centreX - 150 - 7, buttonsTop, 150, 100);
    openButton->setBounds (centreX + 7, buttonsTop, 150, 100);
    listFrame = juce::Rectangle<int> (centreX - 260, buttonsTop + 100 + 24 + 20, 520, 240);
    list.setBounds (listFrame.reduced (1, 5));
}

bool ProjectSelectionView::keyPressed (const juce::KeyPress& key)
{
    // Return is the default action: New Project.
    if (key == juce::KeyPress::returnKey)
    {
        projectState.createNewProject();
        return true;
    }
    return false;
}

int ProjectSelectionView::getNumRows()
{
    return (int) recentProjects.entries().size();
}

juce::Component* ProjectSelectionView::refreshComponentForRow (int row, bool, juce::Component* existing)
{
    if (row < 0 || row >= getNumRows())
    {
        delete existing;
        return nullptr;
    }
    auto* rowComponent = dynamic_cast<RecentRow*> (existing);
    if (rowComponent == nullptr)
    {
        delete existing;
        rowComponent = new RecentRow (*this);
    }
    rowComponent->setEntry (recentProjects.entries()[(size_t) row]);
    return rowComponent;
}

void ProjectSelectionView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    list.updateContent();
    list.repaint();
    repaint();
}
} // namespace mydaw
