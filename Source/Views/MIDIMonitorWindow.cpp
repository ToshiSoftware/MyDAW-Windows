// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "MIDIMonitorWindow.h"
#include "Theme.h"
#include "../Models/AppSettings.h"
#include "../Models/Localization.h"
#include "../Models/PianoRollController.h"
#include "../Platform/ProcessUtils.h"

namespace mydaw
{
using namespace Theme;

// MIDIMonitorLine ----------------------------------------------------------------------

MIDIMonitorLine::MIDIMonitorLine (const MIDIMonitorMessage& message, const juce::String& time)
{
    auto& [timeText, port, channel, kind, value, data] = columns;
    timeText = time;
    port = message.port;
    juce::StringArray hex;
    for (int i = 0; i < message.keptBytes; ++i)
        hex.add (juce::String::toHexString ((int) message.bytes[(size_t) i]).paddedLeft ('0', 2).toUpperCase());
    data = hex.joinIntoString (" ");
    if (message.byteCount > message.keptBytes)
        data += " " + juce::String::charToString ((juce::juce_wchar) 0x2026);

    const int status = message.byte (0), data1 = message.byte (1), data2 = message.byte (2);
    if (status >= 0xF0)
    {
        group = status == 0xF8 || status == 0xFE ? Group::clock : Group::system;
        switch (status)
        {
            case 0xF0:
                kind = tr ("System Exclusive");
                value = trFormat ("%lld bytes", { juce::String (message.byteCount) });
                break;
            case 0xF1: kind = tr ("MIDI Time Code"); value = juce::String (data1); break;
            case 0xF2: kind = tr ("Song Position"); value = juce::String (data2 << 7 | data1); break;
            case 0xF3: kind = tr ("Song Select"); value = juce::String (data1); break;
            case 0xF6: kind = tr ("Tune Request"); break;
            case 0xF8: kind = tr ("MIDI Clock"); break;
            case 0xFA: kind = tr ("MIDI Start"); break;
            case 0xFB: kind = tr ("MIDI Continue"); break;
            case 0xFC: kind = tr ("MIDI Stop"); break;
            case 0xFE: kind = tr ("Active Sensing"); break;
            case 0xFF: kind = tr ("System Reset"); break;
            default:   kind = juce::String::toHexString (status).toUpperCase(); break;
        }
        return;
    }
    channel = juce::String ((status & 0x0F) + 1);
    const auto note = PianoRollController::noteName (data1) + " (" + juce::String (data1) + ")";
    group = Group::controls;
    switch (status & 0xF0)
    {
        case 0x80:
            group = Group::notes;
            kind = tr ("Note Off");
            value = note;
            break;
        case 0x90:
            group = Group::notes;
            // Many keyboards send velocity 0 for a note off.
            kind = data2 > 0 ? tr ("Note On") : tr ("Note Off");
            value = data2 > 0 ? note + "  " + trFormat ("Velocity %lld", { juce::String (data2) }) : note;
            break;
        case 0xA0:
            kind = tr ("Poly Aftertouch");
            value = note + "  " + juce::String (data2);
            break;
        case 0xB0:
        {
            kind = tr ("Control Change");
            const auto lane = NoteEditing::controlLane (data1);
            const auto number = NoteEditing::controlNumberText (lane), title = PianoRollController::laneTitle (lane);
            value = (title == number ? number : number + " " + title) + "  " + juce::String (data2);
            break;
        }
        case 0xC0:
            kind = tr ("Program Change");
            value = juce::String (data1);
            break;
        case 0xD0:
            kind = tr ("Aftertouch");
            value = juce::String (data1);
            break;
        default:
        {
            kind = tr ("Pitch Bend");
            const int bend = (data2 << 7 | data1) - 8192;
            value = (bend > 0 ? "+" : "") + juce::String (bend);
            break;
        }
    }
}

juce::String MIDIMonitorLine::text() const
{
    juce::StringArray list;
    for (const auto& column : columns)
        list.add (column);
    return list.joinIntoString ("\t");
}

// Content ------------------------------------------------------------------------------

bool MIDIMonitorHost::Content::Table::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress ('c', juce::ModifierKeys::commandModifier, 0))
    {
        onCopy();
        return true;
    }
    return juce::TableListBox::keyPressed (key);
}

MIDIMonitorHost::Content::Content (MIDIMonitorFeed& f) : feed (f)
{
    const juce::String titles[] = { tr ("Notes"), tr ("Controls"), tr ("System"), tr ("Clock / Active Sensing") };
    for (size_t i = 0; i < boxes.size(); ++i)
    {
        boxes[i].setButtonText (titles[i]);
        boxes[i].setToggleState (i != (size_t) MIDIMonitorLine::Group::clock, juce::dontSendNotification);
        boxes[i].onClick = [this]
        {
            feed.setTakesClock (shows (MIDIMonitorLine::Group::clock));
            reload (false);
        };
        addAndMakeVisible (boxes[i]);
    }
    pauseButton.setButtonText (tr ("Pause"));
    pauseButton.setClickingTogglesState (true);
    pauseButton.setColour (juce::TextButton::buttonOnColourId, orange.withAlpha (0.8f));
    pauseButton.onClick = [this] { feed.setActive (! isPaused()); };
    clearButton.setButtonText (tr ("Clear"));
    clearButton.onClick = [this] { clear(); };
    copyButton.setButtonText (tr ("Copy"));
    copyButton.setTooltip (tr ("Copies the selected lines, or all of them"));
    copyButton.onClick = [this] { copyLines(); };
    for (auto* b : { &pauseButton, &clearButton, &copyButton })
        addAndMakeVisible (*b);
    // Space stays with the transport.
    for (auto* b : std::initializer_list<juce::Button*> { &boxes[0], &boxes[1], &boxes[2], &boxes[3], &pauseButton, &clearButton, &copyButton })
    {
        b->setWantsKeyboardFocus (false);
        b->setMouseClickGrabsKeyboardFocus (false);
    }

    const std::pair<juce::String, int> tableColumns[] = { { tr ("Time"), 96 }, { tr ("Device"), 140 }, { "Ch", 34 }, { tr ("Message"), 185 },
                                                          { tr ("Value"), 230 }, { tr ("Data"), 220 } };
    int id = 1;
    for (const auto& [title, width] : tableColumns)
        table.getHeader().addColumn (title, id++, width, 30, -1,
                                     juce::TableHeaderComponent::visible | juce::TableHeaderComponent::resizable);
    auto& header = table.getHeader();
    header.setColour (juce::TableHeaderComponent::backgroundColourId, juce::Colour::greyLevel (0.16f));
    header.setColour (juce::TableHeaderComponent::textColourId, white (0.75));
    header.setColour (juce::TableHeaderComponent::outlineColourId, white (0.15));
    header.setColour (juce::TableHeaderComponent::highlightColourId, white (0.08));
    table.setModel (this);
    table.setRowHeight (19);
    table.setHeaderHeight (22);
    table.setMultipleSelectionEnabled (true);
    table.setColour (juce::ListBox::backgroundColourId, lanesBackground);
    table.onCopy = [this] { copyLines(); };
    addAndMakeVisible (table);
    setSize (925, 400);
}

MIDIMonitorHost::Content::~Content() { table.setModel (nullptr); }

void MIDIMonitorHost::Content::paint (juce::Graphics& g) { g.fillAll (windowBackground); }

void MIDIMonitorHost::Content::resized()
{
    auto area = getLocalBounds();
    auto bar = area.removeFromTop (38).reduced (10, 7);
    for (auto* b : { &copyButton, &clearButton, &pauseButton })
    {
        b->setBounds (bar.removeFromRight (76));
        bar.removeFromRight (6);
    }
    for (auto& box : boxes)
    {
        box.setSize (box.getWidth(), bar.getHeight());
        box.changeWidthToFitText();
        box.setBounds (bar.removeFromLeft (box.getWidth()));
        bar.removeFromLeft (6);
    }
    table.setBounds (area);
}

void MIDIMonitorHost::Content::append (std::vector<MIDIMonitorLine> newLines)
{
    for (auto& line : newLines)
        lines.push_back (std::move (line));
    // The rows move only when old ones go, so a selection is dropped then.
    const bool isTrimmed = lines.size() > capacity;
    if (isTrimmed)
        lines.erase (lines.begin(), lines.begin() + (std::ptrdiff_t) (lines.size() - capacity));
    reload (! isTrimmed);
}

void MIDIMonitorHost::Content::clear()
{
    lines.clear();
    reload (false);
}

void MIDIMonitorHost::Content::reload (bool keepsSelection)
{
    // Follows the newest line unless scrolled up to read.
    const auto* viewport = table.getViewport();
    const bool isAtEnd = viewport->getViewPositionY() + viewport->getViewHeight()
                             >= viewport->getViewedComponent()->getHeight() - table.getRowHeight();
    if (! keepsSelection)
        table.deselectAllRows();
    shown.clear();
    for (const auto& line : lines)
        if (shows (line.group))
            shown.push_back (line);
    table.updateContent();
    if (isAtEnd && ! shown.empty())
        table.scrollToEnsureRowIsOnscreen ((int) shown.size() - 1);
    table.repaint();
}

void MIDIMonitorHost::Content::copyLines()
{
    juce::StringArray copied;
    const auto selected = table.getSelectedRows();
    for (int i = 0; i < (int) shown.size(); ++i)
        if (selected.isEmpty() || selected.contains (i))
            copied.add (shown[(size_t) i].text());
    if (! copied.isEmpty())
        juce::SystemClipboard::copyTextToClipboard (copied.joinIntoString ("\r\n"));
}

void MIDIMonitorHost::Content::paintRowBackground (juce::Graphics& g, int row, int, int, bool isSelected)
{
    if (isSelected)
        g.fillAll (juce::Colour (0xff0a5fc4));
    else if (row % 2 == 1)
        g.fillAll (white (0.035));
}

void MIDIMonitorHost::Content::paintCell (juce::Graphics& g, int row, int column, int width, int height, bool)
{
    if (row < 0 || row >= (int) shown.size() || column < 1 || column > MIDIMonitorLine::columnCount)
        return;
    g.setColour (white (0.88));
    // Times and bytes line up; the rest may be Japanese.
    g.setFont (column == 1 || column == 6 ? monoFont (11.0f) : font (10.0f));
    g.drawText (shown[(size_t) row].columns[(size_t) column - 1], 5, 0, width - 7, height, juce::Justification::centredLeft, true);
}

// Window -------------------------------------------------------------------------------

class MIDIMonitorHost::Window : public juce::DocumentWindow
{
public:
    explicit Window (MIDIMonitorHost& h)
        : DocumentWindow (tr ("MIDI Monitor"), windowBackground, DocumentWindow::closeButton), host (h), content (h.feed)
    {
        setUsingNativeTitleBar (true);
        setContentNonOwned (&content, true);
        setResizable (true, false);
        setResizeLimits (620, 200, 4000, 4000);
    }

    ~Window() override { clearContentComponent(); }

    void closeButtonPressed() override { host.hide(); }

private:
    MIDIMonitorHost& host;

public:
    Content content;
};

// MIDIMonitorHost ----------------------------------------------------------------------

MIDIMonitorHost::MIDIMonitorHost (MIDIMonitorFeed& f, juce::ApplicationCommandManager& c, juce::Component& view)
    : feed (f), commands (c), mainView (view) {}

MIDIMonitorHost::~MIDIMonitorHost()
{
    hide();
    window = nullptr;
}

bool MIDIMonitorHost::isVisible() const { return window != nullptr && window->isVisible(); }

void MIDIMonitorHost::toggle()
{
    if (isVisible())
        hide();
    else
        show();
}

void MIDIMonitorHost::show()
{
    if (window == nullptr)
    {
        window = std::make_unique<Window> (*this);
        // Space and the other keys work as in the main window.
        window->addKeyListener (commands.getKeyMappings());
        const auto saved = AppSettings::get().properties().getValue (AppSettings::midiMonitorWindowKey);
        if (saved.isEmpty() || ! window->restoreWindowStateFromString (saved))
            window->centreAroundComponent (&mainView, window->getWidth(), window->getHeight());
    }
    if (! isVisible())
    {
        feed.setTakesClock (window->content.shows (MIDIMonitorLine::Group::clock));
        feed.setActive (! window->content.isPaused());
        window->setVisible (true);
        if (auto* top = mainView.getTopLevelComponent())
            ProcessUtils::setOwnerWindow (window->getWindowHandle(), top->getWindowHandle());
    }
    window->toFront (true);
    startTimer (50);
}

void MIDIMonitorHost::hide()
{
    stopTimer();
    feed.setActive (false);
    if (! isVisible())
        return;
    AppSettings::get().properties().setValue (AppSettings::midiMonitorWindowKey, window->getWindowStateAsString());
    window->setVisible (false);
}

void MIDIMonitorHost::timerCallback()
{
    const auto messages = feed.takeMessages();
    if (messages.empty() || window == nullptr)
        return;
    const double now = juce::Time::getMillisecondCounterHiRes();
    const auto clock = juce::Time::currentTimeMillis();
    std::vector<MIDIMonitorLine> lines;
    for (const auto& message : messages)
    {
        // When it was played, by the input's time stamp.
        const juce::Time played (clock - (juce::int64) std::llround (now - message.timeMs));
        lines.emplace_back (message, played.formatted ("%H:%M:%S.") + juce::String (played.getMilliseconds()).paddedLeft ('0', 3));
    }
    window->content.append (std::move (lines));
}
} // namespace mydaw
