// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MixerView.h"
#include "../Models/AppSettings.h"
#include "../Models/Localization.h"
#include "../Models/MixerScale.h"
#include "../Models/VolumeAutomation.h"
#include "ColourPalette.h"

namespace mydaw
{
using namespace Theme;

namespace
{
const juce::Colour mixerBackground = rgb (0.08, 0.09, 0.11);
/** The line before the bus strips and along their tops. */
const juce::Colour busLineColour = juce::Colour::greyLevel (0.55f);

constexpr int sectionHeaderHeight = 16;
constexpr int footerHeight = 3 + 18;
constexpr int faderColumnWidth = 18 + 2 + 26 + 2 + 11;   // scale, fader, meter

/** MixerButtonStyle: 24×18; lit in its colour, grey while held by the folder. */
void paintMixerButton (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& title,
                       bool active, bool held, juce::Colour colour)
{
    g.setColour (held ? juce::Colour::greyLevel (0.55f) : (active ? colour : white (0.08)));
    g.fillRoundedRectangle (r, 3.0f);
    centredText (g, title, r, active || held ? juce::Colours::black : colour.withAlpha (0.75f), font (10.0f, true));
}

/** SectionHeader: "INSERT", "SEND", "POST". */
void paintSectionHeader (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& title)
{
    g.setColour (white (0.55));
    g.setFont (font (9.0f, true));
    g.drawText (title, area.reduced (4, 0), juce::Justification::centredLeft, false);
}

/** What an insert row shows: the part after "Vendor: " (an AU's name). */
juce::String shortPluginName (const juce::String& name)
{
    return name.contains (": ") ? name.fromLastOccurrenceOf (": ", false, false) : name;
}

/** The text a dragged insert carries (its ID after this). */
const juce::String pluginDragPrefix { "mydaw-plugin:" };

/** StripFooter: a line in the strip's colour over its name; the current
    track's name is reversed (black on white). */
void paintFooter (juce::Graphics& g, juce::Rectangle<int> area, const juce::String& name, juce::Colour colour,
                  bool isCurrent, bool drawName)
{
    g.setColour (colour);
    g.fillRect (area.removeFromTop (3));
    if (isCurrent)
    {
        g.setColour (juce::Colours::white);
        g.fillRect (area);
    }
    if (drawName)
    {
        g.setColour (isCurrent ? juce::Colours::black : white (0.9));
        g.setFont (font (10.0f, true));
        g.drawFittedText (name, area.reduced (3, 0), juce::Justification::centred, 1, 1.0f);
    }
}

/** plus.circle */
void paintPlusCircle (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
{
    const auto circle = r.withSizeKeepingCentre (10.0f, 10.0f);
    g.setColour (c);
    g.drawEllipse (circle.reduced (0.5f), 1.0f);
    g.fillRect (circle.withSizeKeepingCentre (5.0f, 1.2f));
    g.fillRect (circle.withSizeKeepingCentre (1.2f, 5.0f));
}

/** Lays out a fader column: the value above, then scale, fader and meter. */
void layoutFaderColumn (juce::Rectangle<int> area, EditableValueText& value, FaderScale& scale, VolumeFader& fader, StereoMeter& meter)
{
    value.setBounds (area.removeFromTop (14));
    area.removeFromTop (2);
    auto row = area.withSizeKeepingCentre (faderColumnWidth, area.getHeight());
    scale.setBounds (row.removeFromLeft (18));
    row.removeFromLeft (2);
    fader.setBounds (row.removeFromLeft (26));
    row.removeFromLeft (2);
    meter.setBounds (row.removeFromLeft (11));
}

/** PanBlock: the bar over its label, 30 high. */
void layoutPanBlock (juce::Rectangle<int> block, PanControl& pan, EditableValueText& text)
{
    block = block.reduced (6, 0).withSizeKeepingCentre (block.getWidth() - 12, 24);
    pan.setBounds (block.removeFromTop (10));
    block.removeFromTop (2);
    text.setBounds (block.removeFromTop (12));
}

/** M, S and the channel meter's button, centred in a 20-high row. */
void layoutMuteSolo (juce::Rectangle<int> row, juce::Component& mute, juce::Component& solo, juce::Component& meter)
{
    auto buttons = row.withSizeKeepingCentre (24 + 4 + 24 + 4 + 24, 18);
    mute.setBounds (buttons.removeFromLeft (24));
    buttons.removeFromLeft (4);
    solo.setBounds (buttons.removeFromLeft (24));
    buttons.removeFromLeft (4);
    meter.setBounds (buttons);
}

void setUpPanText (EditableValueText& text)
{
    text.textFont = monoFont (10.0f, true);
}
} // namespace

// MARK: - Channel meter button

/** ChannelMeterButton: opens the channel meter of a strip, or closes it; green
    while this channel is the one shown. */
class MixerView::MeterButton : public FlatButton
{
public:
    MeterButton (MixerView& owner, ChannelMeterTarget channel) : host (owner.channelMeter), target (std::move (channel))
    {
        drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            const bool isOn = host.isShowing (target);
            g.setColour (isOn ? green : white (0.08));
            g.fillRoundedRectangle (r, 3.0f);
            // chart.bar.fill
            g.setColour (isOn ? juce::Colours::black : green.withAlpha (0.75f));
            const auto glyph = r.withSizeKeepingCentre (11.0f, 9.0f);
            const float heights[] { 5.0f, 9.0f, 6.5f };
            for (int i = 0; i < 3; ++i)
                g.fillRoundedRectangle (glyph.getX() + (float) i * 4.0f, glyph.getBottom() - heights[i], 3.0f, heights[i], 0.5f);
        };
        onClick = [this] { host.toggle (target); };
        setTooltip (tr ("Channel Meter"));
    }

private:
    ChannelMeterHost& host;
    ChannelMeterTarget target;
};

// MARK: - Resize bar and section dividers

class MixerView::ResizeBar : public juce::Component
{
public:
    explicit ResizeBar (MixerView& o) : owner (o) { setMouseCursor (juce::MouseCursor::UpDownResizeCursor); }

    void paint (juce::Graphics& g) override { g.fillAll (white (0.12)); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        startY = e.getScreenY();
        owner.dragStartHeight = owner.preferredHeight();
        // Fixed for the drag: the limit shrinks as the mixer grows into the tracks' space.
        owner.dragGrowthLimit = owner.growthLimit ? (double) owner.growthLimit() : 1.0e9;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const double start = owner.dragStartHeight;
        const double tallest = std::min (1000.0, start + owner.dragGrowthLimit);
        owner.mixerHeight = std::max ((double) owner.minimumMixerHeight(), std::min (tallest, start - (e.getScreenY() - startY)));
        if (owner.onHeightChanged)
            owner.onHeightChanged();
    }

    void mouseUp (const juce::MouseEvent&) override { owner.saveLayout(); }

private:
    MixerView& owner;
    int startY = 0;
};

class MixerView::Divider : public juce::Component
{
public:
    Divider (MixerView& o, bool send) : owner (o), isSendDivider (send)
    {
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (white (0.14));
        g.fillRect (0, 1, getWidth(), 3);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        startY = e.getScreenY();
        owner.beginSectionDrag (isSendDivider);
    }

    void mouseDrag (const juce::MouseEvent& e) override { owner.dragSection (isSendDivider, e.getScreenY() - startY); }
    void mouseUp (const juce::MouseEvent&) override { owner.endSectionDrag(); }

private:
    MixerView& owner;
    bool isSendDivider;
    int startY = 0;
};

// MARK: - Insert list

/** INSERT / POST: the "+" menu, then a row per plug-in (InsertMenu,
    PluginRow). The dot switches it ON / OFF, a click on the name opens its
    window, × removes it; dragging the name moves it within the list or
    copies it, with its settings, to another strip's list. A plug-in that
    cannot be loaded is red, and says why in its tooltip. */
class MixerView::PluginList : public juce::Component,
                              public juce::TooltipClient,
                              public juce::DragAndDropTarget
{
public:
    PluginList (ProjectState& s, ProjectState::PluginChain c, juce::String t)
        : state (s), chain (std::move (c)), title (std::move (t))
    {
    }

    void paint (juce::Graphics& g) override
    {
        paintSectionHeader (g, headerArea(), title);
        const auto plus = plusArea().toFloat().withSizeKeepingCentre (8.0f, 8.0f);
        g.setColour (white (state.canEditPlugins() ? 0.8 : 0.3));
        g.fillRect (plus.withSizeKeepingCentre (8.0f, 1.6f));
        g.fillRect (plus.withSizeKeepingCentre (1.6f, 8.0f));

        const auto* list = plugins();
        if (list == nullptr)
            return;
        juce::Graphics::ScopedSaveState saved (g);
        g.reduceClipRegion (listArea());
        for (int i = 0; i < (int) list->size(); ++i)
        {
            const auto& plugin = (*list)[(size_t) i];
            const auto row = rowArea (i);
            g.setColour (white (plugin.enabled ? 0.08 : 0.03));
            g.fillRoundedRectangle (row.toFloat(), 2.0f);
            g.setColour (plugin.enabled ? green : juce::Colours::grey);
            g.fillEllipse (dotArea (row).toFloat().withSizeKeepingCentre (7.0f, 7.0f));
            g.setColour (state.isPluginUnavailable (plugin.id) ? red : white (0.85));
            g.setFont (font (9.0f));
            g.drawText (shortPluginName (plugin.name), nameArea (row), juce::Justification::centredLeft, true);
            // xmark
            const auto x = closeArea (row).toFloat().withSizeKeepingCentre (5.0f, 5.0f);
            g.setColour (white (0.5));
            g.drawLine (x.getX(), x.getY(), x.getRight(), x.getBottom(), 1.3f);
            g.drawLine (x.getX(), x.getBottom(), x.getRight(), x.getY(), 1.3f);
        }
        if (dropIndex >= 0)
        {
            const int y = dropIndex < (int) list->size() ? rowArea (dropIndex).getY() - 1
                                                          : rowArea ((int) list->size()).getY() - 1;
            g.setColour (white (0.85));
            g.fillRect (listArea().getX(), y - 1, listArea().getWidth(), 2);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        pressedRow = -1;
        dragStarted = false;
        if (e.mods.isPopupMenu())
        {
            // The strip's own menu (FX channels, master).
            if (auto* parent = getParentComponent())
                parent->mouseDown (e.getEventRelativeTo (parent));
            return;
        }
        if (plusArea().contains (e.getPosition()))
        {
            showInsertMenu();
            return;
        }
        const int index = rowAt (e.getPosition());
        const auto* list = plugins();
        if (index < 0 || list == nullptr)
            return;
        const auto id = (*list)[(size_t) index].id;
        const auto row = rowArea (index);
        if (dotArea (row).contains (e.getPosition()))
            state.togglePlugin (id);
        else if (closeArea (row).contains (e.getPosition()))
            state.removePlugin (id);
        else
            pressedRow = index;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const auto* list = plugins();
        if (pressedRow < 0 || dragStarted || list == nullptr || pressedRow >= (int) list->size()
            || e.getDistanceFromDragStart() < 4)
            return;
        const auto& plugin = (*list)[(size_t) pressedRow];
        if (! state.canEditPlugins() || state.isPluginUnavailable (plugin.id))
            return;
        if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
        {
            dragStarted = true;
            const auto row = rowArea (pressedRow);
            juce::Image image (juce::Image::ARGB, row.getWidth(), row.getHeight(), true);
            {
                juce::Graphics g (image);
                g.setColour (white (0.25));
                g.fillRoundedRectangle (image.getBounds().toFloat(), 2.0f);
                g.setColour (juce::Colours::white);
                g.setFont (font (9.0f));
                g.drawText (shortPluginName (plugin.name), image.getBounds().reduced (6, 0), juce::Justification::centredLeft, true);
            }
            container->startDragging (pluginDragPrefix + plugin.id, this, juce::ScaledImage (image), false,
                                      nullptr, &e.source);
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const auto* list = plugins();
        if (pressedRow >= 0 && ! dragStarted && ! e.mouseWasDraggedSinceMouseDown() && list != nullptr
            && pressedRow < (int) list->size())
        {
            const auto id = (*list)[(size_t) pressedRow].id;
            if (! state.isPluginUnavailable (id))
                state.openPluginUI (id);
        }
        pressedRow = -1;
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        const int overflow = contentHeight() - listArea().getHeight();
        if (overflow <= 0)
        {
            Component::mouseWheelMove (e, wheel);   // the mixer scrolls sideways
            return;
        }
        scroll = juce::jlimit (0, overflow, scroll - juce::roundToInt (wheel.deltaY * 60.0f));
        repaint();
    }

    juce::String getTooltip() override
    {
        const auto position = getMouseXYRelative();
        if (plusArea().contains (position))
            return tr ("Insert plug-in");
        const int index = rowAt (position);
        const auto* list = plugins();
        if (index < 0 || list == nullptr)
            return {};
        const auto& plugin = (*list)[(size_t) index];
        if (! nameArea (rowArea (index)).contains (position))
            return {};
        const auto name = PluginCatalog::menuDisplayName (plugin);
        if (! state.isPluginUnavailable (plugin.id))
            return name;
        return PluginCatalog::isInstalled (plugin) ? trFormat ("%@-This plug-in cannot be used", { name })
                                                   : trFormat ("%@-This plug-in was not found", { name });
    }

    // Drops ---------------------------------------------------------------------------

    bool isInterestedInDragSource (const SourceDetails& details) override
    {
        return details.description.toString().startsWith (pluginDragPrefix) && state.canEditPlugins();
    }

    void itemDragMove (const SourceDetails& details) override
    {
        const auto* list = plugins();
        const int index = rowAt (details.localPosition);
        const int next = index >= 0 ? index : (list != nullptr ? (int) list->size() : 0);
        if (next != dropIndex)
        {
            dropIndex = next;
            repaint();
        }
    }

    void itemDragExit (const SourceDetails&) override
    {
        dropIndex = -1;
        repaint();
    }

    void itemDropped (const SourceDetails& details) override
    {
        const auto* list = plugins();
        const int index = rowAt (details.localPosition);
        const auto before = list != nullptr && index >= 0 ? (*list)[(size_t) index].id : juce::String();
        dropIndex = -1;
        repaint();
        const auto id = details.description.toString().fromFirstOccurrenceOf (pluginDragPrefix, false, false);
        // After the drag has ended: the drop rebuilds the strips.
        juce::MessageManager::callAsync ([s = &state, id, before, c = chain] { s->dropPlugin (id, before, c); });
    }

private:
    static constexpr int rowHeight = 18, rowGap = 2;

    ProjectState& state;
    ProjectState::PluginChain chain;
    juce::String title;
    int pressedRow = -1, dropIndex = -1, scroll = 0;
    bool dragStarted = false;

    const std::vector<TrackPluginDescriptor>* plugins() const { return state.plugins (chain); }

    juce::Rectangle<int> headerArea() const { return getLocalBounds().removeFromTop (sectionHeaderHeight); }
    juce::Rectangle<int> plusArea() const { return headerArea().removeFromRight (20); }
    juce::Rectangle<int> listArea() const { return getLocalBounds().withTrimmedTop (sectionHeaderHeight + 2).reduced (3, 0); }
    juce::Rectangle<int> rowArea (int index) const
    {
        const auto area = listArea();
        return { area.getX(), area.getY() + index * (rowHeight + rowGap) - scroll, area.getWidth(), rowHeight };
    }
    static juce::Rectangle<int> dotArea (juce::Rectangle<int> row) { return row.withTrimmedLeft (2).withWidth (12); }
    static juce::Rectangle<int> closeArea (juce::Rectangle<int> row) { return row.removeFromRight (14); }
    static juce::Rectangle<int> nameArea (juce::Rectangle<int> row) { return row.withTrimmedLeft (15).withTrimmedRight (14); }
    int contentHeight() const
    {
        const auto* list = plugins();
        return list != nullptr ? (int) list->size() * (rowHeight + rowGap) : 0;
    }

    int rowAt (juce::Point<int> p) const
    {
        const auto* list = plugins();
        if (list == nullptr || ! listArea().contains (p))
            return -1;
        for (int i = 0; i < (int) list->size(); ++i)
            if (rowArea (i).contains (p))
                return i;
        return -1;
    }

    void showInsertMenu()
    {
        auto& catalog = state.pluginCatalog();
        juce::PopupMenu menu;
        const bool enabled = state.canEditPlugins();
        for (const auto& p : catalog.available())
            menu.addItem (PluginCatalog::menuDisplayName (p), enabled, false,
                          [s = &state, p, c = chain] { s->insertPlugin (p, c); });
        if (catalog.available().empty())
            menu.addItem (catalog.isScanning() ? tr ("Scanning VST3 plug-ins...") : tr ("No VST3 plug-ins found"), false, false, [] {});
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (plusArea())));
    }
};

// MARK: - Strip

/** A strip's three stacked sections with the dividers between them, under
    its group bar (StripSections). */
class MixerView::Strip : public juce::Component
{
public:
    explicit Strip (MixerView& o) : owner (o), state (o.projectState), pluginDivider (o, false), sendDivider (o, true)
    {
        addAndMakeVisible (pluginDivider);
        addAndMakeVisible (sendDivider);
    }

    /** After a change to the project: tints and texts follow. */
    virtual void refresh() { repaint(); }
    virtual void updateMeter (const AudioEngine::MeterReadings&) {}

    void resized() override
    {
        auto r = getLocalBounds();
        groupBarArea = r.removeFromTop (groupLineWidth);
        pluginArea = r.removeFromTop (juce::roundToInt (owner.pluginSectionHeight));
        if (pluginList != nullptr)
            pluginList->setBounds (pluginArea.withTrimmedTop (topRowHeight()));
        pluginDivider.setBounds (r.removeFromTop (dividerHeight));
        sendArea = r.removeFromTop (juce::roundToInt (owner.sendSectionHeight));
        sendDivider.setBounds (r.removeFromTop (dividerHeight));
        controlArea = r;
        layoutSections();
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (background());
        g.fillRoundedRectangle (getLocalBounds().toFloat(), 3.0f);
        if (auto colour = groupColour())
        {
            g.setColour (*colour);
            g.fillRect (groupBarArea);
        }
        paintSections (g);
    }

    void paintOverChildren (juce::Graphics& g) override
    {
        g.setColour (border());
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (0.5f), 3.0f, 1.0f);
    }

protected:
    MixerView& owner;
    ProjectState& state;
    juce::Rectangle<int> groupBarArea, pluginArea, sendArea, controlArea;

    virtual juce::Colour background() const = 0;
    virtual juce::Colour border() const = 0;
    /** The line along the top: a folder's or the buses' colour. */
    virtual std::optional<juce::Colour> groupColour() const { return {}; }
    virtual void layoutSections() = 0;
    virtual void paintSections (juce::Graphics&) {}
    /** A row above the inserts (an instrument, an output channel's source). */
    virtual int topRowHeight() const { return 0; }

    /** The INSERT (POST) section of the strip. */
    void addPluginList (ProjectState::PluginChain chain, const juce::String& title)
    {
        pluginList = std::make_unique<PluginList> (state, std::move (chain), title);
        addAndMakeVisible (*pluginList);
    }

private:
    Divider pluginDivider, sendDivider;
    std::unique_ptr<PluginList> pluginList;
};

// MARK: - Track strip

class MixerView::TrackStrip : public Strip
{
public:
    TrackStrip (MixerView& o, const juce::String& trackID)
        : Strip (o), id (trackID), meterButton (o, { ChannelMeterTarget::Kind::track, trackID })
    {
        pan.tint = cyan;
        pan.getPan = [this] { auto* t = track(); return t != nullptr ? t->pan : 0.0f; };
        pan.onChange = [this] (float value) { state.setMixerPan (id, value); };
        pan.onEnd = [this] { state.endMixerGroupEdit(); };
        setUpPanText (panText);
        panText.getText = [this] { auto* t = track(); return MixerScale::panLabel (t != nullptr ? t->pan : 0.0f); };
        panText.onCommit = [this] (const juce::String& text)
        {
            if (auto value = MixerScale::parsePan (text))
            {
                state.setMixerPan (id, *value);
                state.endMixerGroupEdit();
            }
        };

        muteButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            if (auto* t = track())
                paintMixerButton (g, r, "M", t->isMuted, state.isMutedByFolder (*t), cyan);
        };
        muteButton.onClick = [this] { state.toggleMixerMute (id); };
        soloButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            if (auto* t = track())
                paintMixerButton (g, r, "S", t->isSoloed, state.isSoloedByFolder (*t), yellow);
        };
        soloButton.onClick = [this] { state.toggleMixerSolo (id); };

        fader.getGain = [this] { auto* t = track(); return t != nullptr ? t->volume : 1.0f; };
        fader.onChange = [this] (float value) { state.setMixerVolume (id, value); };
        fader.onEnd = [this] { state.endMixerGroupEdit(); };
        volumeText.getText = [this] { auto* t = track(); return MixerScale::label (t != nullptr ? t->volume : 1.0f); };
        volumeText.onCommit = [this] (const juce::String& text)
        {
            if (auto value = MixerScale::parseGain (text))
            {
                state.setMixerVolume (id, std::min (MixerGain::maximum, *value));
                state.endMixerGroupEdit();
            }
        };

        for (auto* c : std::initializer_list<juce::Component*> { &pan, &panText, &muteButton, &soloButton, &meterButton, &volumeText, &scale, &fader, &meter })
            addAndMakeVisible (*c);

        // The sends scroll when they do not fit; clicks between them reach the strip.
        sendsView.setViewedComponent (&sendsContent, false);
        sendsView.setScrollBarsShown (true, false);
        sendsView.setScrollBarThickness (6);
        sendsView.setInterceptsMouseClicks (false, true);
        sendsContent.setInterceptsMouseClicks (false, true);
        sendsView.getVerticalScrollBar().setColour (juce::ScrollBar::thumbColourId, white (0.3));
        addAndMakeVisible (sendsView);
        addPluginList ({ ProjectState::PluginChain::Kind::track, id }, tr ("INSERT"));
        setUpRoutingControls();
        rebuildSends();
        refresh();
    }

    void refresh() override
    {
        auto* t = track();
        if (t == nullptr)
            return;
        refreshRoutingControls (*t);
        fader.tint = t->isRecordArmed ? red : juce::Colour::greyLevel (0.85f);
        // The FX channels' colours and names (their count rebuilds the mixer).
        for (size_t i = 0; i < sends.size() && i < state.document().fxChannels.size(); ++i)
            sends[i]->bar.tint = colour (state.document().fxChannels[i].color);
        Strip::refresh();
        sendsContent.repaint();
    }

    void updateMeter (const AudioEngine::MeterReadings& meters) override
    {
        auto* t = track();
        if (t == nullptr)
            return;
        if (t->isRecordArmed && t->kind == "audio")
        {
            // While armed: the record input on both sides.
            const int inputs = state.engine().inputChannelCount();
            const auto first = t->inputChannelIndex < inputs ? t->inputChannelIndex : 0;
            float level = meters.input (first);
            if (t->channelMode != "Mono")
                level = std::max (level, meters.input (first + 1 < inputs ? first + 1 : first));
            meter.update ({ level, level });
        }
        else
            meter.update (meters.track (id));
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        // Anywhere on the channel but its controls: they take their clicks.
        if (! e.mods.isPopupMenu())
        {
            state.clickMixerChannel (id, e.mods.isShiftDown() || e.mods.isCtrlDown());
            return;
        }
        auto* t = track();
        if (t == nullptr || t->kind != "bus")
            return;
        juce::PopupMenu menu;
        menu.addItem (tr ("Delete Bus"), state.canChangeRouting(), false, [s = &state, busID = id]
        {
            // After the menu has closed: the question is a window of its own.
            juce::MessageManager::callAsync ([s, busID] { s->confirmDeleteBus (busID); });
        });
        menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

private:
    struct SendRow
    {
        juce::String fxChannelID;
        EditableValueText value;
        SendLevelBar bar;
    };

    /** The send rows, with the FX channels' names drawn beside their values. */
    class SendsContent : public juce::Component
    {
    public:
        explicit SendsContent (TrackStrip& s) : strip (s) {}

        void paint (juce::Graphics& g) override
        {
            const auto& channels = strip.state.document().fxChannels;
            g.setColour (white (0.85));
            g.setFont (font (9.0f));
            for (size_t i = 0; i < strip.sends.size() && i < channels.size(); ++i)
            {
                const auto value = strip.sends[i]->value.getBounds();
                g.drawText (channels[i].name, juce::Rectangle<int> (5, value.getY(), value.getX() - 2 - 5, value.getHeight()),
                            juce::Justification::centredLeft, true);
            }
        }

        void resized() override
        {
            int y = 0;
            for (auto& send : strip.sends)
            {
                auto row = juce::Rectangle<int> (5, y, getWidth() - 10, 18);
                send->value.setBounds (row.removeFromTop (11).removeFromRight (34));
                row.removeFromTop (1);
                send->bar.setBounds (row.removeFromTop (6));
                y += 18 + 4;
            }
        }

        int contentHeight() const { return std::max (0, (int) strip.sends.size() * (18 + 4) - 4); }

    private:
        TrackStrip& strip;
    };

    juce::String id;
    PanControl pan;
    EditableValueText panText, volumeText;
    FlatButton muteButton, soloButton;
    MeterButton meterButton;
    FaderScale scale;
    VolumeFader fader;
    StereoMeter meter;
    juce::Viewport sendsView;
    SendsContent sendsContent { *this };
    std::vector<std::unique_ptr<SendRow>> sends;
    // Routing (phase 7): the instrument row, the output destination, a bus's name.
    FlatButton instrumentButton, outputsMenuButton, hideOutputsButton, outputButton;
    EditableValueText busName;
    juce::String kind;

    TrackDocument* track() const { return state.track (id); }

    int topRowHeight() const override { return kind == "instrument" || kind == "instrumentOutput" ? 20 : 0; }

    void setUpRoutingControls()
    {
        if (auto* t = track())
            kind = t->kind;

        // InstrumentRow: opens the instrument's window (it is chosen in the track header).
        instrumentButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            auto* t = track();
            if (t == nullptr)
                return;
            const bool none = ! t->instrument.has_value();
            g.setColour (orange.withAlpha (none ? 0.08f : 0.22f));
            g.fillRoundedRectangle (r, 3.0f);
            const bool unavailable = ! none && state.isPluginUnavailable (t->instrument->id);
            const auto c = unavailable ? red.withAlpha (0.8f) : white (none ? 0.4 : 0.85);
            auto inner = r.reduced (4.0f, 0.0f);
            // pianokeys
            auto glyph = inner.removeFromLeft (9.0f).withSizeKeepingCentre (9.0f, 7.0f);
            g.setColour (c);
            g.drawRect (glyph, 0.8f);
            for (int i = 1; i < 3; ++i)
                g.fillRect (glyph.getX() + glyph.getWidth() * (float) i / 3.0f, glyph.getY(), 0.8f, glyph.getHeight());
            inner.removeFromLeft (3.0f);
            g.setFont (font (10.0f, true));
            g.drawText (none ? tr ("No Instrument") : ProjectState::trackName (*t->instrument), inner,
                        juce::Justification::centredLeft, true);
        };
        instrumentButton.onClick = [this]
        {
            if (auto* t = track(); t != nullptr && t->instrument.has_value())
                state.openInstrumentUI (id);
        };

        // InstrumentOutputsMenu: which of the instrument's outputs have a channel of their own.
        outputsMenuButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            // rectangle.split.3x1
            const bool separated = ! state.instrumentOutputs (id).empty();
            const auto box = r.withSizeKeepingCentre (12.0f, 8.0f);
            g.setColour (separated ? orange : white (outputsMenuButton.isEnabled() ? 0.7 : 0.3));
            g.drawRoundedRectangle (box, 1.5f, 1.0f);
            for (int i = 1; i < 3; ++i)
                g.fillRect (box.getX() + box.getWidth() * (float) i / 3.0f - 0.5f, box.getY(), 1.0f, box.getHeight());
        };
        outputsMenuButton.setTooltip (tr ("Instrument Outputs"));
        outputsMenuButton.onClick = [this] { showOutputsMenu(); };

        hideOutputsButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            auto* t = track();
            const bool hidden = t != nullptr && t->areOutputChannelsHidden;
            const auto box = r.withSizeKeepingCentre (5.0f, 7.0f);
            juce::Path p;
            if (hidden)   // arrowtriangle.right.fill
                p.addTriangle (box.getX(), box.getY(), box.getX(), box.getBottom(), box.getRight(), box.getCentreY());
            else          // arrowtriangle.left.fill
                p.addTriangle (box.getRight(), box.getY(), box.getRight(), box.getBottom(), box.getX(), box.getCentreY());
            g.setColour (orange);
            g.fillPath (p);
        };
        hideOutputsButton.onClick = [this] { state.toggleOutputChannelsHidden (id); };

        // OutputDestinationMenu: under the fader, where the channel's output goes.
        outputButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            g.setColour (black (0.35));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (white (outputButton.isEnabled() ? 0.85 : 0.4));
            g.setFont (font (9.0f, true));
            g.drawFittedText (destinationName(), r.toNearestInt().reduced (3, 0), juce::Justification::centred, 1, 0.7f);
        };
        outputButton.setTooltip (tr ("Output Destination"));
        outputButton.onClick = [this] { showOutputMenu(); };

        busName.getText = [this] { auto* t = track(); return t != nullptr ? t->name : juce::String(); };
        busName.onCommit = [this] (const juce::String& text)
        {
            if (text.trim().isNotEmpty())
                state.renameTrack (id, text.trim());
        };
        busName.textFont = font (10.0f, true);
        busName.setTooltip (tr ("Double-click to rename"));

        addChildComponent (instrumentButton);
        addChildComponent (outputsMenuButton);
        addChildComponent (hideOutputsButton);
        addAndMakeVisible (outputButton);
        addChildComponent (busName);
    }

    void refreshRoutingControls (const TrackDocument& t)
    {
        const bool isInstrument = t.kind == "instrument";
        instrumentButton.setVisible (isInstrument);
        instrumentButton.setEnabled (t.instrument.has_value());
        instrumentButton.setTooltip (t.instrument.has_value() ? t.instrument->name : tr ("No Instrument"));
        outputsMenuButton.setVisible (isInstrument && state.instrumentOutputBusCount (id) > 0);
        outputsMenuButton.setEnabled (state.canChangeInstrument());
        hideOutputsButton.setVisible (isInstrument && ! state.instrumentOutputs (id).empty());
        hideOutputsButton.setTooltip (t.areOutputChannelsHidden ? tr ("Show Output Channels") : tr ("Hide Output Channels"));
        outputButton.setEnabled (state.canChangeRouting());
        busName.setVisible (t.kind == "bus");
        busName.textColour = state.document().selectedTrackId == id ? juce::Colours::black : white (0.9);
        layoutTopRow();
        for (auto* c : std::initializer_list<juce::Component*> { &instrumentButton, &outputsMenuButton, &hideOutputsButton, &outputButton, &busName })
            c->repaint();
    }

    void layoutTopRow()
    {
        if (kind != "instrument")
            return;
        auto row = pluginArea.withHeight (18);
        if (hideOutputsButton.isVisible())
            hideOutputsButton.setBounds (row.removeFromRight (16));
        if (outputsMenuButton.isVisible())
            outputsMenuButton.setBounds (row.removeFromRight (18));
        instrumentButton.setBounds (row.reduced (3, 0));
    }

    juce::String destinationName() const
    {
        auto* t = track();
        if (t != nullptr && t->outputDestinationID.has_value())
            if (auto* destination = state.track (*t->outputDestinationID))
                return destination->name;
        return "MASTER";
    }

    void showOutputMenu()
    {
        auto* t = track();
        if (t == nullptr || ! state.canChangeRouting())
            return;
        juce::PopupMenu menu;
        menu.addItem ("MASTER", true, ! t->outputDestinationID.has_value(),
                      [s = &state, trackID = id] { s->setOutputDestination (trackID, std::nullopt); });
        const auto choices = state.outputDestinations (id);
        if (! choices.empty())
            menu.addSeparator();
        for (auto* channel : choices)
            menu.addItem (channel->name, true, t->outputDestinationID == channel->id,
                          [s = &state, trackID = id, destinationID = channel->id]
                          { s->setOutputDestination (trackID, destinationID); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (outputButton));
    }

    void showOutputsMenu()
    {
        if (! state.canChangeInstrument())
            return;
        const auto buses = state.instrumentOutputBuses (id);
        std::set<juce::int64> channels;
        for (auto* output : state.instrumentOutputs (id))
            channels.insert (output->outputBus);
        juce::PopupMenu menu;
        menu.addItem (tr ("Separate All Outputs"), channels.size() != buses.size(), false,
                      [s = &state, trackID = id] { s->setAllInstrumentOutputs (trackID, true); });
        menu.addItem (tr ("Back to the Mix"), ! channels.empty(), false,
                      [s = &state, trackID = id] { s->setAllInstrumentOutputs (trackID, false); });
        menu.addSeparator();
        for (const auto& bus : buses)
        {
            const bool on = channels.count (bus.index) > 0;
            menu.addItem (bus.name, true, on, [s = &state, trackID = id, bus, on] { s->setInstrumentOutput (trackID, bus, ! on); });
        }
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (outputsMenuButton));
    }

    void rebuildSends()
    {
        sends.clear();
        for (const auto& channel : state.document().fxChannels)
        {
            auto send = std::make_unique<SendRow>();
            send->fxChannelID = channel.id;
            const auto fxID = channel.id;
            send->value.textFont = monoFont (9.0f);
            send->value.justification = juce::Justification::centredRight;
            send->value.getText = [this, fxID]
            {
                auto* t = track();
                return MixerScale::label (t != nullptr ? state.sendLevel (*t, fxID) : 0.0f);
            };
            send->value.onCommit = [this, fxID] (const juce::String& text)
            {
                if (auto value = MixerScale::parseGain (text))
                {
                    state.setMixerSend (id, fxID, std::min (MixerGain::maximum, *value));
                    state.endMixerGroupEdit();
                }
            };
            send->bar.tint = colour (channel.color);
            send->bar.getGain = [this, fxID] { auto* t = track(); return t != nullptr ? state.sendLevel (*t, fxID) : 0.0f; };
            send->bar.onSet = [this, fxID] (float value) { state.setMixerSend (id, fxID, value); };
            send->bar.onEnd = [this] { state.endMixerGroupEdit(); };
            sendsContent.addAndMakeVisible (send->value);
            sendsContent.addAndMakeVisible (send->bar);
            sends.push_back (std::move (send));
        }
    }

    juce::Colour background() const override
    {
        return state.isMixerTarget (id) ? rgb (0.18, 0.20, 0.24) : rgb (0.13, 0.14, 0.16);
    }

    juce::Colour border() const override
    {
        auto* t = track();
        return t != nullptr ? colour (t->color).withMultipliedAlpha (0.45f) : white (0.1);
    }

    std::optional<juce::Colour> groupColour() const override
    {
        auto* t = track();
        if (t == nullptr)
            return {};
        if (t->kind == "bus")
            return busLineColour;
        if (auto* f = state.folderOf (*t))
            return colour (f->color);
        return {};
    }

    void layoutSections() override
    {
        sendsView.setBounds (sendArea.withTrimmedTop (sectionHeaderHeight + 2));
        // Twice: the first size decides whether the scroll bar shows, which narrows the second.
        sendsContent.setSize (sendsView.getMaximumVisibleWidth(), sendsContent.contentHeight());
        sendsContent.setSize (sendsView.getMaximumVisibleWidth(), sendsContent.contentHeight());

        auto r = controlArea;
        r.removeFromTop (4);
        layoutPanBlock (r.removeFromTop (30), pan, panText);
        r.removeFromTop (4);
        layoutMuteSolo (r.removeFromTop (20), muteButton, soloButton, meterButton);
        r.removeFromTop (4);
        footerArea = r.removeFromBottom (footerHeight);
        busName.setBounds (footerArea.withTrimmedTop (3).reduced (3, 0));
        r.removeFromBottom (4);
        outputButton.setBounds (r.removeFromBottom (16).reduced (3, 0));
        r.removeFromBottom (4);
        layoutFaderColumn (r, volumeText, scale, fader, meter);
        layoutTopRow();
    }

    void paintSections (juce::Graphics& g) override
    {
        auto* t = track();
        if (t == nullptr)
            return;
        paintSectionHeader (g, sendArea.withHeight (sectionHeaderHeight), tr ("SEND"));

        if (t->kind == "instrumentOutput")
        {
            // InstrumentOutputRow: the channel's source, its instrument track.
            auto row = pluginArea.withHeight (18).reduced (7, 0);
            const auto c = white (0.55);
            auto glyph = row.removeFromLeft (9).toFloat().withSizeKeepingCentre (8.0f, 7.0f);
            juce::Path arrow;   // arrow.turn.down.right
            arrow.startNewSubPath (glyph.getX() + 1.0f, glyph.getY());
            arrow.lineTo (glyph.getX() + 1.0f, glyph.getCentreY() + 1.0f);
            arrow.lineTo (glyph.getRight(), glyph.getCentreY() + 1.0f);
            g.setColour (c);
            g.strokePath (arrow, juce::PathStrokeType (1.0f));
            g.drawArrow ({ glyph.getRight() - 3.0f, glyph.getCentreY() + 1.0f, glyph.getRight(), glyph.getCentreY() + 1.0f }, 0.0f, 5.0f, 4.0f);
            row.removeFromLeft (3);
            auto* parent = t->parentTrackID.has_value() ? state.track (*t->parentTrackID) : nullptr;
            g.setFont (font (10.0f));
            g.drawText (parent != nullptr ? parent->name : juce::String(), row, juce::Justification::centredLeft, true);
        }

        paintFooter (g, footerArea, t->name, colour (t->color), state.document().selectedTrackId == id, t->kind != "bus");
    }

    juce::Rectangle<int> footerArea;
};

// MARK: - FX strip

class MixerView::FXStrip : public Strip
{
public:
    FXStrip (MixerView& o, const juce::String& channelID)
        : Strip (o), id (channelID), meterButton (o, { ChannelMeterTarget::Kind::fx, channelID })
    {
        pan.getPan = [this] { auto* c = channel(); return c != nullptr ? c->pan : 0.0f; };
        pan.onChange = [this] (float value) { state.setFXPan (id, value); };
        setUpPanText (panText);
        panText.getText = [this] { auto* c = channel(); return MixerScale::panLabel (c != nullptr ? c->pan : 0.0f); };
        panText.onCommit = [this] (const juce::String& text)
        {
            if (auto value = MixerScale::parsePan (text))
                state.setFXPan (id, *value);
        };

        muteButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            if (auto* c = channel())
                paintMixerButton (g, r, "M", c->isMuted, false, cyan);
        };
        muteButton.onClick = [this] { state.toggleFXMute (id); };
        soloButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            if (auto* c = channel())
                paintMixerButton (g, r, "S", c->isSoloed, false, yellow);
        };
        soloButton.onClick = [this] { state.toggleFXSolo (id); };

        fader.getGain = [this] { auto* c = channel(); return c != nullptr ? c->volume : 1.0f; };
        fader.onChange = [this] (float value) { state.setFXVolume (id, value); };
        volumeText.getText = [this] { auto* c = channel(); return MixerScale::label (c != nullptr ? c->volume : 1.0f); };
        volumeText.onCommit = [this] (const juce::String& text)
        {
            if (auto value = MixerScale::parseGain (text))
                state.setFXVolume (id, std::min (MixerGain::maximum, *value));
        };

        nameText.getText = [this] { auto* c = channel(); return c != nullptr ? c->name : juce::String(); };
        nameText.onCommit = [this] (const juce::String& text) { state.renameFXChannel (id, text); };
        nameText.textFont = font (10.0f, true);
        nameText.setTooltip (tr ("Double-click to rename"));

        for (auto* c : std::initializer_list<juce::Component*> { &pan, &panText, &muteButton, &soloButton, &meterButton, &volumeText, &scale, &fader, &meter, &nameText })
            addAndMakeVisible (*c);
        addPluginList ({ ProjectState::PluginChain::Kind::fx, id }, tr ("INSERT"));
        refresh();
    }

    void refresh() override
    {
        if (auto* c = channel())
            pan.tint = fader.tint = colour (c->color);
        Strip::refresh();
    }

    void updateMeter (const AudioEngine::MeterReadings& meters) override { meter.update (meters.fxChannel (id)); }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            return;
        auto* c = channel();
        if (c == nullptr)
            return;
        // Replaces the mixer-wide menu on this strip, so it repeats Add FX.
        juce::PopupMenu menu;
        menu.addItem (tr ("Add FX"), [s = &state] { s->addFXChannel(); });
        menu.addSeparator();
        menu.addItem (trFormat ("Remove %@", { c->name }), [s = &state, channelID = id] { s->confirmRemoveFXChannel (channelID); });
        menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

private:
    juce::String id;
    PanControl pan;
    EditableValueText panText, volumeText, nameText;
    FlatButton muteButton, soloButton;
    MeterButton meterButton;
    FaderScale scale;
    VolumeFader fader;
    StereoMeter meter;
    juce::Rectangle<int> footerArea;

    FXChannelDocument* channel() const { return state.fxChannel (id); }

    juce::Colour background() const override { return rgb (0.14, 0.12, 0.19); }
    juce::Colour border() const override
    {
        auto* c = channel();
        return c != nullptr ? colour (c->color).withMultipliedAlpha (0.6f) : white (0.1);
    }

    void layoutSections() override
    {
        auto r = controlArea;
        r.removeFromTop (4);
        layoutPanBlock (r.removeFromTop (30), pan, panText);
        r.removeFromTop (4);
        layoutMuteSolo (r.removeFromTop (20), muteButton, soloButton, meterButton);
        r.removeFromTop (4);
        footerArea = r.removeFromBottom (footerHeight);
        nameText.setBounds (footerArea.withTrimmedTop (3).reduced (3, 0));
        r.removeFromBottom (4);
        layoutFaderColumn (r, volumeText, scale, fader, meter);
    }

    void paintSections (juce::Graphics& g) override
    {
        auto* c = channel();
        if (c == nullptr)
            return;
        // The send section stays empty so the strips line up with the tracks'.
        paintFooter (g, footerArea, c->name, colour (c->color), false, false);
    }
};

// MARK: - Master strip

class MixerView::MasterStrip : public Strip
{
public:
    explicit MasterStrip (MixerView& o) : Strip (o), meterButton (o, {})
    {
        automationButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
        {
            const bool on = state.document().isMasterVolumeAutomationEnabled;
            g.setColour (on ? blueAutomation : white (0.08));
            g.fillRoundedRectangle (r, 3.0f);
            centredText (g, "A", r, on ? juce::Colours::black : blueAutomation.withAlpha (0.7f), font (12.0f, true));
        };
        automationButton.onClick = [this] { state.toggleVolumeAutomation (ProjectState::masterAutomationID); };
        automationButton.setTooltip (tr ("Volume Automation"));

        fader.tint = juce::Colour::greyLevel (0.9f);
        fader.getGain = [this] { return state.document().masterVolume; };
        fader.onChange = [this] (float value) { state.setMasterVolume (value); };
        volumeText.getText = [this] { return MixerScale::label (state.document().masterVolume); };
        volumeText.onCommit = [this] (const juce::String& text)
        {
            if (auto value = MixerScale::parseGain (text))
                state.setMasterVolume (std::min (MixerGain::maximum, *value));
        };

        for (auto* c : std::initializer_list<juce::Component*> { &meterButton, &automationButton, &volumeText, &scale, &fader, &meter })
            addAndMakeVisible (*c);
        addPluginList ({ ProjectState::PluginChain::Kind::master, {} }, tr ("POST"));
        refresh();
    }

    void refresh() override
    {
        readoutText = currentReadout();
        Strip::refresh();
    }

    void updateMeter (const AudioEngine::MeterReadings& meters) override
    {
        meter.update (meters.master);
        // The automation gain at the playhead follows the transport.
        if (auto text = currentReadout(); text != readoutText)
        {
            readoutText = text;
            repaint (readoutArea);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            owner.showBackgroundMenu();
    }

private:
    MeterButton meterButton;
    FlatButton automationButton;
    EditableValueText volumeText;
    FaderScale scale;
    VolumeFader fader;
    StereoMeter meter;
    juce::Rectangle<int> stereoOutArea, readoutArea, footerArea;
    juce::String readoutText;

    juce::String currentReadout() const
    {
        const auto& d = state.document();
        if (! d.isMasterVolumeAutomationEnabled)
            return "-- dB";
        return VolumeAutomationScale::text (VolumeAutomationScale::levelAt (state.currentTime(), d.masterVolumeAutomation));
    }

    juce::Colour background() const override { return rgb (0.17, 0.17, 0.18); }
    juce::Colour border() const override { return white (0.55); }

    void layoutSections() override
    {
        auto r = controlArea;
        r.removeFromTop (4);
        stereoOutArea = r.removeFromTop (30);
        meterButton.setBounds (stereoOutArea.reduced (3, 0).removeFromRight (24).withSizeKeepingCentre (24, 18));
        stereoOutArea.setRight (meterButton.getX());
        r.removeFromTop (4);
        auto row = r.removeFromTop (20).withSizeKeepingCentre (22 + 2 + 46, 20);
        automationButton.setBounds (row.removeFromLeft (22).withSizeKeepingCentre (22, 18));
        row.removeFromLeft (2);
        readoutArea = row;
        r.removeFromTop (4);
        footerArea = r.removeFromBottom (footerHeight);
        r.removeFromBottom (4);
        layoutFaderColumn (r, volumeText, scale, fader, meter);
    }

    void paintSections (juce::Graphics& g) override
    {
        const auto& d = state.document();
        centredText (g, tr ("STEREO OUT"), stereoOutArea.toFloat(), white (0.45), font (8.0f, true));
        g.setColour (black (0.3));
        g.fillRoundedRectangle (readoutArea.toFloat(), 3.0f);
        // Segoe UI has the infinity glyph; the monospaced face may not.
        centredText (g, readoutText, readoutArea.toFloat(), d.isMasterVolumeAutomationEnabled ? blueAutomation : white (0.3), font (10.0f, true));

        paintFooter (g, footerArea, "MASTER", juce::Colours::white, false, true);
    }
};

// MARK: - Edge lines

/** The line where a folder's tracks start, the plain line before the buses,
    or the line before the FX strips. Clicking a folder's or the FX line opens
    the colour palette (the FX colour goes to every FX channel). */
class MixerView::EdgeLine : public juce::Component, public juce::SettableTooltipClient
{
public:
    EdgeLine (ProjectState& s, Item::Kind k, const juce::String& folderID) : state (s), kind (k), id (folderID)
    {
        if (kind == Item::Kind::folderEdge)
            setTooltip (tr ("Change folder color"));
        else if (kind == Item::Kind::fxEdge)
            setTooltip (tr ("Change FX color"));
    }

    void paint (juce::Graphics& g) override
    {
        if (auto c = current())
            g.fillAll (colour (*c));
        else
            g.fillAll (busLineColour);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
            return;
        auto c = current();
        if (! c)
            return;
        auto* s = &state;
        const auto edgeKind = kind;
        const auto folderID = id;
        ColourPalette::show (localAreaToGlobal (getLocalBounds()), *c, [s, edgeKind, folderID] (ColorDocument picked)
        {
            if (edgeKind == Item::Kind::folderEdge)
                s->setFolderColor (folderID, picked);
            else
                s->setFXColor (picked);
        });
    }

private:
    ProjectState& state;
    Item::Kind kind;
    juce::String id;

    std::optional<ColorDocument> current() const
    {
        if (kind == Item::Kind::folderEdge)
            if (auto* f = state.folder (id))
                return f->color;
        if (kind == Item::Kind::fxEdge && ! state.document().fxChannels.empty())
            return state.document().fxChannels.front().color;
        return {};
    }
};

// MARK: - MixerView

MixerView::MixerView (ProjectState& state, ChannelMeterHost& meterHost) : projectState (state), channelMeter (meterHost)
{
    auto& settings = AppSettings::get().properties();
    mixerHeight = settings.getDoubleValue (AppSettings::mixerHeightKey, 460.0);
    pluginSectionHeight = std::max (36.0, settings.getDoubleValue (AppSettings::mixerPluginSectionHeightKey, 110.0));
    sendSectionHeight = std::max (28.0, settings.getDoubleValue (AppSettings::mixerSendSectionHeightKey, 80.0));
    collapsed = settings.getBoolValue (AppSettings::mixerCollapsedKey, false);

    foldButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    { paintTriangle (g, r, collapsed, white (0.75)); };
    foldButton.onClick = [this] { setCollapsed (! collapsed); };

    // The bottom panel's tabs (BottomPanelTab): the selected one bright on a lighter box.
    mixerTab.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool selected = ! showsPianoRoll();
        if (selected)
        {
            g.setColour (white (0.14));
            g.fillRoundedRectangle (r, 3.0f);
        }
        auto inner = r.reduced (6.0f, 0.0f);
        // slider.vertical.3
        auto glyph = inner.removeFromLeft (12.0f).withSizeKeepingCentre (11.0f, 11.0f);
        g.setColour (white (selected ? 0.95 : 0.45));
        for (int i = 0; i < 3; ++i)
        {
            const float x = glyph.getX() + 1.5f + (float) i * 4.0f;
            g.fillRect (x, glyph.getY(), 1.0f, glyph.getHeight());
            g.fillRoundedRectangle (x - 1.5f, glyph.getY() + (i == 1 ? 6.5f : 2.0f), 4.0f, 2.5f, 1.0f);
        }
        inner.removeFromLeft (4.0f);
        g.setFont (font (12.0f, true));
        g.drawText (tr ("Mixer"), inner, juce::Justification::centredLeft, false);
    };
    mixerTab.onClick = [this]
    {
        projectState.setBottomPanel (ProjectState::BottomPanel::mixer);
        setCollapsed (false);
    };
    pianoRollTab.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const bool selected = showsPianoRoll();
        if (selected)
        {
            g.setColour (white (0.14));
            g.fillRoundedRectangle (r, 3.0f);
        }
        auto inner = r.reduced (6.0f, 0.0f);
        // pianokeys
        auto glyph = inner.removeFromLeft (12.0f).withSizeKeepingCentre (12.0f, 10.0f);
        const auto c = white (selected ? 0.95 : 0.45);
        g.setColour (c);
        g.drawRoundedRectangle (glyph, 1.5f, 1.0f);
        for (int i = 1; i < 3; ++i)
            g.fillRect (glyph.getX() + glyph.getWidth() * (float) i / 3.0f, glyph.getY(), 1.0f, glyph.getHeight());
        for (int i = 0; i < 2; ++i)
            g.fillRect (glyph.getX() + glyph.getWidth() * ((float) i + 0.7f) / 3.0f, glyph.getY(), 2.5f, glyph.getHeight() * 0.6f);
        inner.removeFromLeft (4.0f);
        g.setFont (font (12.0f, true));
        g.drawText (tr ("Piano Roll"), inner, juce::Justification::centredLeft, false);
    };
    pianoRollTab.onClick = [this]
    {
        projectState.setBottomPanel (ProjectState::BottomPanel::pianoRoll);
        setCollapsed (false);
    };

    addFXButton.drawFace = [] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        paintPlusCircle (g, r.removeFromLeft (12.0f), cyan);
        r.removeFromLeft (3.0f);
        g.setColour (cyan);
        g.setFont (font (10.0f, true));
        g.drawText (tr ("Add FX"), r, juce::Justification::centredLeft, false);
    };
    addFXButton.onClick = [this] { projectState.addFXChannel(); };
    addBusButton.drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool, bool)
    {
        const auto c = addBusButton.isEnabled() ? cyan : cyan.withAlpha (0.35f);
        paintPlusCircle (g, r.removeFromLeft (12.0f), c);
        r.removeFromLeft (3.0f);
        g.setColour (c);
        g.setFont (font (10.0f, true));
        g.drawText (tr ("Add Bus"), r, juce::Justification::centredLeft, false);
    };
    addBusButton.onClick = [this] { projectState.addBus(); };

    for (auto* b : { &foldButton, &mixerTab, &pianoRollTab, &addBusButton, &addFXButton })
        addAndMakeVisible (*b);
    pianoRollView = std::make_unique<PianoRollView> (projectState);
    addChildComponent (*pianoRollView);
    shownPanel = projectState.bottomPanel();
    // A double-click on a MIDI clip unfolds the panel.
    projectState.onBottomPanelOpenRequest = [this] { setCollapsed (false); };

    resizeBar = std::make_unique<ResizeBar> (*this);
    addAndMakeVisible (*resizeBar);

    // Clicks between the strips reach the mixer (its menu).
    stripsViewport.setInterceptsMouseClicks (false, true);
    stripsContent.setInterceptsMouseClicks (false, true);
    stripsViewport.addAndMakeVisible (stripsContent);
    addAndMakeVisible (stripsViewport);

    masterStrip = std::make_unique<MasterStrip> (*this);
    addAndMakeVisible (*masterStrip);

    scrollBar.addListener (this);
    scrollBar.setColour (juce::ScrollBar::thumbColourId, scrollThumb);
    scrollBar.setAutoHide (true);   // no thumb when everything shows
    scrollBar.setColour (juce::ScrollBar::trackColourId, juce::Colours::transparentBlack);
    addAndMakeVisible (scrollBar);

    projectState.addChangeListener (this);
    projectState.engine().addListener (this);
    channelMeter.onTargetChanged = [this] { refreshStrips(); };
    rebuildItems();
}

MixerView::~MixerView()
{
    channelMeter.onTargetChanged = nullptr;
    projectState.onBottomPanelOpenRequest = nullptr;
    pianoRollView = nullptr;
    projectState.engine().removeListener (this);
    projectState.removeChangeListener (this);
}

int MixerView::minimumMixerHeight() const
{
    return chromeHeight + juce::roundToInt (pluginSectionHeight + sendSectionHeight) + minControlHeight;
}

int MixerView::preferredHeight() const
{
    return collapsed ? collapsedHeight : std::max (juce::roundToInt (mixerHeight), minimumMixerHeight());
}

double MixerView::maxTopHeight() const
{
    return std::max (64.0, (double) preferredHeight() - chromeHeight - minControlHeight);
}

void MixerView::saveLayout()
{
    auto& settings = AppSettings::get().properties();
    settings.setValue (AppSettings::mixerHeightKey, mixerHeight);
    settings.setValue (AppSettings::mixerPluginSectionHeightKey, pluginSectionHeight);
    settings.setValue (AppSettings::mixerSendSectionHeightKey, sendSectionHeight);
    settings.setValue (AppSettings::mixerCollapsedKey, collapsed);
}

void MixerView::setCollapsed (bool shouldCollapse)
{
    if (collapsed == shouldCollapse)
        return;
    collapsed = shouldCollapse;
    foldButton.setTooltip (collapsed ? tr ("Show Mixer") : tr ("Hide Mixer"));
    saveLayout();
    if (onHeightChanged)
        onHeightChanged();
    resized();
    repaint();
}

std::pair<double, double> MixerView::clampTop (double plugin, double send) const
{
    const double pluginValue = std::max (36.0, plugin);
    const double sendValue = std::max (28.0, send);
    const double overflow = pluginValue + sendValue - maxTopHeight();
    return overflow > 0.0 ? std::pair { pluginValue, std::max (28.0, sendValue - overflow) } : std::pair { pluginValue, sendValue };
}

void MixerView::beginSectionDrag (bool sendDivider)
{
    dragStartSection = sendDivider ? sendSectionHeight : pluginSectionHeight;
}

void MixerView::dragSection (bool sendDivider, double delta)
{
    // As on the Mac: the insert divider only sets the inserts' height (the
    // mixer grows when they need it), the send divider stops at the top.
    if (sendDivider)
        sendSectionHeight = clampTop (pluginSectionHeight, dragStartSection + delta).second;
    else
        pluginSectionHeight = clampTop (dragStartSection + delta, sendSectionHeight).first;
    if (onHeightChanged)
        onHeightChanged();
    layoutStrips();
}

void MixerView::paint (juce::Graphics& g)
{
    g.fillAll (mixerBackground);
    if (collapsed)
    {
        g.setColour (white (0.12));
        g.fillRect (0, 0, getWidth(), 1);
        return;
    }
    if (showsPianoRoll())
        return;
    g.setColour (white (0.18));
    g.fillRect (masterSeparator);
    // Under the master strip, beside the scroll bar.
    g.setColour (statusBackground);
    g.fillRect (scrollRowBounds.withLeft (masterSeparator.getX()));
}

void MixerView::resized()
{
    auto r = getLocalBounds();
    const bool piano = showsPianoRoll();
    resizeBar->setVisible (! collapsed);
    for (auto* c : std::initializer_list<juce::Component*> { &stripsViewport, masterStrip.get(), &scrollBar })
        c->setVisible (! collapsed && ! piano);
    pianoRollView->setVisible (! collapsed && piano);
    addFXButton.setVisible (! piano);
    addBusButton.setVisible (! piano);

    if (collapsed)
        r.removeFromTop (1);
    else
        resizeBar->setBounds (r.removeFromTop (resizeBarHeight));
    titleBounds = r.removeFromTop (titleHeight);

    auto title = titleBounds.reduced (10, 0);
    foldButton.setBounds (title.removeFromLeft (16).withSizeKeepingCentre (16, 16));
    foldButton.setTooltip (collapsed ? tr ("Show Mixer") : tr ("Hide Mixer"));
    title.removeFromLeft (8);
    const int tabWidth = 6 + 12 + 4 + juce::roundToInt (juce::GlyphArrangement::getStringWidth (font (12.0f, true), tr ("Mixer"))) + 6 + 2;
    mixerTab.setBounds (title.removeFromLeft (tabWidth).withSizeKeepingCentre (tabWidth, 18));
    title.removeFromLeft (8);
    const int pianoTabWidth = 6 + 12 + 4 + juce::roundToInt (juce::GlyphArrangement::getStringWidth (font (12.0f, true), tr ("Piano Roll"))) + 6 + 2;
    pianoRollTab.setBounds (title.removeFromLeft (pianoTabWidth).withSizeKeepingCentre (pianoTabWidth, 18));
    const int addWidth = 12 + 3 + juce::roundToInt (juce::GlyphArrangement::getStringWidth (font (10.0f, true), tr ("Add FX"))) + 2;
    addFXButton.setBounds (title.removeFromRight (addWidth).withSizeKeepingCentre (addWidth, 18));
    title.removeFromRight (12);
    const int busWidth = 12 + 3 + juce::roundToInt (juce::GlyphArrangement::getStringWidth (font (10.0f, true), tr ("Add Bus"))) + 2;
    addBusButton.setBounds (title.removeFromRight (busWidth).withSizeKeepingCentre (busWidth, 18));

    if (collapsed)
        return;
    if (piano)
    {
        pianoRollView->setBounds (r);
        return;
    }
    scrollRowBounds = r.removeFromBottom (scrollBarHeight);
    r.removeFromBottom (4);
    auto master = r.removeFromRight (4 + stripWidth + 4);
    masterStrip->setBounds (master.reduced (4, 0));
    masterStrip->resized();
    masterSeparator = r.removeFromRight (1);
    stripsViewport.setBounds (r);
    scrollBar.setBounds (scrollRowBounds.withWidth (r.getWidth()).reduced (0, 3));
    layoutStrips();
}

juce::String MixerView::makeStructureKey() const
{
    juce::String key;
    const auto& d = projectState.document();
    std::set<juce::String> hiddenParents;
    for (const auto& t : d.tracks)
        if (t.areOutputChannelsHidden)
            hiddenParents.insert (t.id);
    for (const auto& row : projectState.rows())
    {
        if (row.isFolder)
        {
            key << "f:" << row.id << ";";
            continue;
        }
        auto* t = const_cast<ProjectState&> (projectState).track (row.id);
        if (t == nullptr || t->kind == "bus" || t->kind == "take")
            continue;   // a take plays through its track's strip
        if (t->parentTrackID && hiddenParents.count (*t->parentTrackID) > 0)
            continue;
        key << "t:" << row.id << ";";
    }
    bool hasBus = false;
    for (const auto& t : d.tracks)
        if (t.kind == "bus")
        {
            if (! hasBus)
                key << "b;";
            hasBus = true;
            key << "t:" << t.id << ";";
        }
    for (const auto& c : d.fxChannels)
        key << "x:" << c.id << ";";
    return key;
}

void MixerView::rebuildItems()
{
    structureKey = makeStructureKey();
    items.clear();

    // The tracks' strips in order, with a line in the folder's colour where
    // each folder starts, then a plain line before the bus strips. Closed
    // folders hide nothing here.
    juce::StringArray tokens;
    tokens.addTokens (structureKey, ";", {});
    tokens.removeEmptyStrings();
    for (const auto& token : tokens)
    {
        Item item;
        const auto tag = token.upToFirstOccurrenceOf (":", false, false);
        item.id = token.fromFirstOccurrenceOf (":", false, false);
        if (tag == "f")
        {
            item.kind = Item::Kind::folderEdge;
            item.component = std::make_unique<EdgeLine> (projectState, item.kind, item.id);
        }
        else if (tag == "b")
        {
            item.kind = Item::Kind::busEdge;
            item.component = std::make_unique<EdgeLine> (projectState, item.kind, juce::String());
        }
        else if (tag == "t")
        {
            item.kind = Item::Kind::track;
            item.component = std::make_unique<TrackStrip> (*this, item.id);
        }
        else
        {
            if (items.empty() || items.back().kind != Item::Kind::fx)
            {
                // The FX colour's line before the first FX strip.
                Item edge;
                edge.kind = Item::Kind::fxEdge;
                edge.component = std::make_unique<EdgeLine> (projectState, edge.kind, juce::String());
                stripsContent.addAndMakeVisible (*edge.component);
                items.push_back (std::move (edge));
            }
            item.kind = Item::Kind::fx;
            item.component = std::make_unique<FXStrip> (*this, item.id);
        }
        stripsContent.addAndMakeVisible (*item.component);
        items.push_back (std::move (item));
    }
    layoutStrips();
}

void MixerView::layoutStrips()
{
    const int height = stripsViewport.getHeight();
    int x = 4;
    for (auto& item : items)
    {
        const bool isStrip = item.kind == Item::Kind::track || item.kind == Item::Kind::fx;
        const int width = isStrip ? stripWidth : groupLineWidth;
        item.component->setBounds (x, 0, width, height);
        if (auto* strip = dynamic_cast<Strip*> (item.component.get()))
            strip->resized();
        x += width + 2;
    }
    const int contentWidth = std::max (stripsViewport.getWidth(), items.empty() ? 0 : x - 2 + 4);
    stripsContent.setSize (contentWidth, height);
    masterStrip->resized();

    scrollBar.setRangeLimits (0.0, (double) contentWidth, juce::dontSendNotification);
    scrollTo (scrollBar.getCurrentRangeStart());
}

void MixerView::scrollTo (double x)
{
    const double maximum = std::max (0.0, (double) (stripsContent.getWidth() - stripsViewport.getWidth()));
    const double offset = juce::jlimit (0.0, maximum, x);
    scrollBar.setCurrentRange (offset, (double) stripsViewport.getWidth(), juce::dontSendNotification);
    stripsContent.setTopLeftPosition (-juce::roundToInt (offset), 0);
}

void MixerView::scrollBarMoved (juce::ScrollBar*, double newRangeStart)
{
    scrollTo (newRangeStart);
}

void MixerView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    // A mouse's wheel scrolls the strips sideways.
    const float delta = std::abs (wheel.deltaX) > std::abs (wheel.deltaY) ? wheel.deltaX : wheel.deltaY;
    if (! collapsed)
        scrollTo (scrollBar.getCurrentRangeStart() - delta * 256.0);
}

void MixerView::showInMixer (const juce::String& rowID)
{
    setCollapsed (false);
    for (const auto& item : items)
        if (item.id == rowID && (item.kind == Item::Kind::track || item.kind == Item::Kind::folderEdge))
        {
            scrollTo ((double) item.component->getX());
            return;
        }
}

void MixerView::mouseDown (const juce::MouseEvent& e)
{
    // Only on the mixer: the piano roll has its own menu.
    if (e.mods.isPopupMenu() && ! showsPianoRoll())
        showBackgroundMenu();
}

void MixerView::showBackgroundMenu()
{
    juce::PopupMenu menu;
    menu.addItem (tr ("Add Bus"), projectState.canChangeRouting(), false, [s = &projectState] { s->addBus(); });
    menu.addItem (tr ("Add FX"), [s = &projectState] { s->addFXChannel(); });
    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

void MixerView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (projectState.bottomPanel() != shownPanel)
    {
        shownPanel = projectState.bottomPanel();
        resized();
        repaint();
    }
    if (makeStructureKey() != structureKey)
        rebuildItems();
    addBusButton.setEnabled (projectState.canChangeRouting());
    refreshStrips();
}

void MixerView::refreshStrips()
{
    for (auto& item : items)
    {
        if (auto* strip = dynamic_cast<Strip*> (item.component.get()))
            strip->refresh();
        else
            item.component->repaint();
    }
    masterStrip->refresh();
}

void MixerView::metersChanged()
{
    if (collapsed || showsPianoRoll() || ! isShowing())
        return;
    const auto& meters = projectState.engine().meters();
    for (auto& item : items)
        if (auto* strip = dynamic_cast<Strip*> (item.component.get()))
            strip->updateMeter (meters);
    masterStrip->updateMeter (meters);
}
} // namespace mydaw
