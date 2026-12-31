// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ChatPanel.h"
#include "../Control/ControlCenter.h"
#include "../Models/AppSettings.h"
#include "../Models/Localization.h"
#include "../Platform/ProcessUtils.h"
#include "../Views/Theme.h"

namespace mydaw
{
using namespace Theme;

namespace
{
const juce::Colour background { 0xff1f2126 };   // (0.12, 0.13, 0.15)
const juce::Colour okGreen { 0xff34c759 };
const juce::Colour errorRed { 0xffff453a };
const juce::Colour noticeYellow { 0xffffd60a };

juce::String ellipsis()
{
    return juce::String::charToString ((juce::juce_wchar) 0x2026);
}

/** A read-only, selectable text block without its own scrolling. */
void setUpText (juce::TextEditor& editor)
{
    editor.setMultiLine (true, true);
    editor.setReadOnly (true);
    editor.setScrollbarsShown (false);
    editor.setCaretVisible (false);
    editor.setPopupMenuEnabled (true);
    editor.setIndents (0, 0);
    editor.setBorder ({});
    for (auto id : { juce::TextEditor::backgroundColourId, juce::TextEditor::outlineColourId,
                     juce::TextEditor::focusedOutlineColourId, juce::TextEditor::shadowColourId })
        editor.setColour (id, juce::Colours::transparentBlack);
    editor.setColour (juce::TextEditor::highlightColourId, orange.withAlpha (0.35f));
    editor.setColour (juce::TextEditor::highlightedTextColourId, juce::Colours::white);
}

/** Fills editor with text, inline Markdown (**bold**, `code`) drawn as such; line breaks kept. */
void setMarkdown (juce::TextEditor& editor, const juce::String& text, float size, juce::Colour colour, bool markdown)
{
    editor.setReadOnly (false);
    editor.clear();
    auto insert = [&] (const juce::String& part, bool bold, bool code)
    {
        if (part.isEmpty())
            return;
        editor.setFont (code ? monoFont (size * 0.95f) : font (size, bold));
        editor.setColour (juce::TextEditor::textColourId, code ? colour.interpolatedWith (cyan, 0.35f) : colour);
        editor.insertTextAtCaret (part);
    };
    if (! markdown)
        insert (text, false, false);
    else
    {
        bool bold = false, code = false;
        juce::String part;
        for (int i = 0; i < text.length(); ++i)
        {
            const auto c = text[i];
            if (c == '`')
            {
                insert (part, bold, code);
                part.clear();
                code = ! code;
                continue;
            }
            if (! code && c == '*' && i + 1 < text.length() && text[i + 1] == '*')
            {
                insert (part, bold, code);
                part.clear();
                bold = ! bold;
                ++i;
                continue;
            }
            part << juce::String::charToString (c);
        }
        insert (part, bold, code);
    }
    editor.setReadOnly (true);
    editor.moveCaretToTop (false);
}

int textHeight (juce::TextEditor& editor, int width)
{
    editor.setSize (std::max (10, width), 10);
    return editor.getTextHeight() + 2;
}
} // namespace

// Item views -----------------------------------------------------------------------

class ChatPanel::ItemView : public juce::Component
{
public:
    explicit ItemView (ChatCenter& c) : chat (c) {}
    virtual void update (const ChatItem& item) = 0;
    virtual int heightFor (int width) = 0;
    int revision = -1;
    float fontScale = 0.0f;   // the chat's text size when last updated
    std::function<void()> onHeightChanged;

protected:
    ChatCenter& chat;
};

namespace
{
/** What the user wrote (an orange bubble on the right), Claude's text, or a notice. */
class TextItemView : public ChatPanel::ItemView
{
public:
    TextItemView (ChatCenter& c, ChatItem::Kind k) : ItemView (c), kind (k)
    {
        setUpText (editor);
        addAndMakeVisible (editor);
    }

    void update (const ChatItem& item) override
    {
        text = item.text;
        isError = item.isError;
        const auto size = chat.scaled (kind == ChatItem::Kind::notice ? 11.0f : 12.0f);
        const auto colour = kind == ChatItem::Kind::notice ? (isError ? errorRed.withAlpha (0.9f) : white (0.55))
                          : kind == ChatItem::Kind::user ? juce::Colours::white : white (0.92);
        setMarkdown (editor, text, size, colour, kind == ChatItem::Kind::assistant);
    }

    int heightFor (int width) override
    {
        if (kind != ChatItem::Kind::user)
        {
            const int h = textHeight (editor, width);
            editor.setBounds (0, 0, width, h);
            return h;
        }
        // A bubble as wide as its longest line, at most the width less 40.
        const auto f = font (chat.scaled (12.0f));
        float longest = 0.0f;
        juce::StringArray lines;
        lines.addLines (text);
        for (const auto& line : lines)
            longest = std::max (longest, juce::GlyphArrangement::getStringWidth (f, line));
        const int bubbleWidth = std::min (width - 40, juce::roundToInt (longest) + 8 + 20);
        const int h = textHeight (editor, bubbleWidth - 20);
        bubble = { width - bubbleWidth, 0, bubbleWidth, h + 14 };
        editor.setBounds (bubble.reduced (10, 7));
        return bubble.getHeight();
    }

    void paint (juce::Graphics& g) override
    {
        if (kind == ChatItem::Kind::user)
        {
            g.setColour (orange.withAlpha (0.22f));
            g.fillRoundedRectangle (bubble.toFloat(), 8.0f);
        }
    }

private:
    ChatItem::Kind kind;
    juce::TextEditor editor;
    juce::String text;
    bool isError = false;
    juce::Rectangle<int> bubble;
};

/** A folding block: "Thinking", or a tool call with its input and result. */
class FoldingItemView : public ChatPanel::ItemView
{
public:
    explicit FoldingItemView (ChatCenter& c) : ItemView (c)
    {
        setUpText (editor);
        addChildComponent (editor);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (e.getPosition().y < headerHeight() && e.mouseWasClicked())
        {
            expanded = ! expanded;
            editor.setVisible (expanded);
            fill();
            if (onHeightChanged)
                onHeightChanged();
        }
    }

    int heightFor (int width) override
    {
        if (! expanded)
            return headerHeight();
        const int h = textHeight (editor, width - 16);
        editor.setBounds (8, headerHeight() + 4 + 8, width - 16, h);
        return headerHeight() + 4 + h + 16;
    }

    void paint (juce::Graphics& g) override
    {
        if (expanded)
        {
            g.setColour (juce::Colours::black.withAlpha (0.3f));
            g.fillRoundedRectangle (getLocalBounds().withTrimmedTop (headerHeight() + 4).toFloat(), 4.0f);
        }
        paintHeader (g, getLocalBounds().removeFromTop (headerHeight()));
    }

protected:
    juce::TextEditor editor;
    bool expanded = false;

    int headerHeight() const { return juce::roundToInt (chat.scaled (11.0f) * textScale) + 8; }
    void chevron (juce::Graphics& g, juce::Rectangle<int>& row)
    {
        auto box = row.removeFromLeft (14).toFloat().withSizeKeepingCentre (8.0f, 8.0f);
        juce::Path p;
        if (expanded)
            p.addTriangle (box.getX(), box.getY() + 1.5f, box.getRight(), box.getY() + 1.5f, box.getCentreX(), box.getBottom() - 1.0f);
        else
            p.addTriangle (box.getX() + 1.5f, box.getY(), box.getX() + 1.5f, box.getBottom(), box.getRight() - 1.0f, box.getCentreY());
        g.setColour (white (0.6));
        g.fillPath (p);
        row.removeFromLeft (4);
    }
    virtual void paintHeader (juce::Graphics& g, juce::Rectangle<int> row) = 0;
    virtual void fill() = 0;
};

class ThinkingItemView : public FoldingItemView
{
public:
    using FoldingItemView::FoldingItemView;

    void update (const ChatItem& item) override
    {
        text = item.text;
        fill();
    }

private:
    juce::String text;

    void fill() override
    {
        if (expanded)
            setMarkdown (editor, text, chat.scaled (11.0f), white (0.55), false);
    }

    void paintHeader (juce::Graphics& g, juce::Rectangle<int> row) override
    {
        chevron (g, row);
        g.setColour (white (0.5));
        g.setFont (font (chat.scaled (11.0f), true));
        g.drawText (tr ("Thinking"), row, juce::Justification::centredLeft, true);
    }
};

class ToolItemView : public FoldingItemView
{
public:
    using FoldingItemView::FoldingItemView;

    void update (const ChatItem& item) override
    {
        name = item.name;
        input = item.input;
        result = item.result;
        isError = item.isError;
        fill();
        repaint();
    }

private:
    juce::String name;
    juce::var input;
    std::optional<juce::String> result;
    bool isError = false;

    void fill() override
    {
        if (! expanded)
            return;
        auto text = ToolDisplay::pretty (input);
        if (result)
        {
            text << "\n" << juce::String::repeatedString (juce::String::charToString ((juce::juce_wchar) 0x2500), 24) << "\n";
            text << (result->length() > 6000 ? result->substring (0, 6000) + "\n" + ellipsis() : *result);
        }
        editor.setReadOnly (false);
        editor.clear();
        editor.setFont (monoFont (chat.scaled (10.0f)));
        editor.setColour (juce::TextEditor::textColourId, isError && result ? errorRed.withAlpha (0.9f) : white (0.75));
        editor.insertTextAtCaret (text);
        editor.setReadOnly (true);
        editor.moveCaretToTop (false);
    }

    void paintHeader (juce::Graphics& g, juce::Rectangle<int> row) override
    {
        chevron (g, row);
        const auto display = ToolDisplay::name (name);
        const auto f = monoFont (chat.scaled (11.0f));
        // Status at the right: running, failed or done.
        auto status = row.removeFromRight (16).toFloat().withSizeKeepingCentre (10.0f, 10.0f);
        if (! result)
        {
            g.setColour (white (0.5));
            const float angle = (float) (juce::Time::getMillisecondCounter() % 1000) / 1000.0f * juce::MathConstants<float>::twoPi;
            juce::Path arc;
            arc.addCentredArc (status.getCentreX(), status.getCentreY(), 4.0f, 4.0f, angle, 0.0f, 4.0f, true);
            g.strokePath (arc, juce::PathStrokeType (1.5f));
        }
        else
        {
            g.setColour (isError ? errorRed : okGreen.withAlpha (0.8f));
            g.fillEllipse (status);
        }
        // An orange piano key for MyDAW's tools, a cyan dot for the rest.
        auto mark = row.removeFromLeft (14).toFloat().withSizeKeepingCentre (9.0f, 9.0f);
        g.setColour (display.isMyDAW ? orange : cyan);
        if (display.isMyDAW)
            g.fillRoundedRectangle (mark, 2.0f);
        else
            g.fillEllipse (mark);
        row.removeFromLeft (4);
        g.setFont (monoFont (chat.scaled (11.0f), true));
        g.setColour (white (0.85));
        const int titleWidth = std::min (row.getWidth(), juce::roundToInt (juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), display.title)) + 8);
        g.drawText (display.title, row.removeFromLeft (titleWidth), juce::Justification::centredLeft, true);
        g.setFont (f);
        g.setColour (white (0.5));
        g.drawText (ToolDisplay::summary (input), row, juce::Justification::centredLeft, true);
    }
};

/** "Claude wants to use …" with Allow / Always Allow / Deny, or what was answered. */
class PermissionItemView : public ChatPanel::ItemView
{
public:
    explicit PermissionItemView (ChatCenter& c) : ItemView (c)
    {
        allowButton.setButtonText (tr ("Allow"));
        alwaysButton.setButtonText (tr ("Always Allow in This Conversation"));
        denyButton.setButtonText (tr ("Deny"));
        allowButton.onClick = [this] { chat.answer (requestID, true); };
        alwaysButton.onClick = [this] { chat.answer (requestID, true, true); };
        denyButton.onClick = [this] { chat.answer (requestID, false); };
        for (auto* b : { &allowButton, &alwaysButton, &denyButton })
        {
            b->setWantsKeyboardFocus (false);
            addChildComponent (*b);
        }
        setUpText (summaryText);
        addAndMakeVisible (summaryText);
    }

    void update (const ChatItem& item) override
    {
        requestID = item.requestID;
        const auto display = ToolDisplay::name (item.toolName);
        title = trFormat ("Claude wants to use %@", { display.isMyDAW ? "MyDAW: " + display.title : display.title });
        description = item.description;
        state = item.state;
        hasSuggestions = item.suggestions.isArray() && item.suggestions.size() > 0;
        auto summary = ToolDisplay::summary (item.input);
        juce::StringArray lines;
        lines.addLines (summary);
        if (lines.size() > 6)
        {
            lines.removeRange (6, lines.size());
            summary = lines.joinIntoString ("\n") + ellipsis();
        }
        summaryText.setReadOnly (false);
        summaryText.clear();
        summaryText.setFont (monoFont (chat.scaled (10.0f)));
        summaryText.setColour (juce::TextEditor::textColourId, white (0.75));
        summaryText.insertTextAtCaret (summary);
        summaryText.setReadOnly (true);
        const bool pending = state == ChatItem::PermissionState::pending;
        allowButton.setVisible (pending);
        alwaysButton.setVisible (pending && hasSuggestions);
        denyButton.setVisible (pending);
        repaint();
    }

    int heightFor (int width) override
    {
        const int inner = width - 20;
        int y = 10;
        titleBounds = { 10, y, inner, juce::roundToInt (chat.scaled (12.0f) * textScale) + 4 };
        y = titleBounds.getBottom() + 6;
        if (description.isNotEmpty())
        {
            juce::AttributedString text;
            text.append (description, font (chat.scaled (11.0f)), white (0.7));
            juce::TextLayout layout;
            layout.createLayout (text, (float) inner);
            descriptionBounds = { 10, y, inner, juce::roundToInt (layout.getHeight()) + 2 };
            y = descriptionBounds.getBottom() + 6;
        }
        else
            descriptionBounds = {};
        const int summaryHeight = textHeight (summaryText, inner);
        summaryText.setBounds (10, y, inner, summaryHeight);
        y += summaryHeight + 8;
        if (state == ChatItem::PermissionState::pending)
        {
            int x = 10;
            auto place = [&] (juce::Button& b, int w)
            {
                if (! b.isVisible())
                    return;
                b.setBounds (x, y, w, 24);
                x += w + 8;
            };
            place (allowButton, 80);
            place (alwaysButton, std::min (260, inner - 180));
            place (denyButton, 80);
            y += 24;
        }
        else
        {
            stateBounds = { 10, y, inner, 16 };
            y += 16;
        }
        return y + 10;
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (noticeYellow.withAlpha (0.08f));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (noticeYellow.withAlpha (0.35f));
        g.drawRoundedRectangle (r.reduced (0.5f), 6.0f, 1.0f);
        g.setColour (juce::Colours::white);
        g.setFont (font (chat.scaled (12.0f), true));
        g.drawText (title, titleBounds, juce::Justification::centredLeft, true);
        if (! descriptionBounds.isEmpty())
        {
            juce::AttributedString text;
            text.append (description, font (chat.scaled (11.0f)), white (0.7));
            text.draw (g, descriptionBounds.toFloat());
        }
        if (state != ChatItem::PermissionState::pending)
        {
            const bool denied = state == ChatItem::PermissionState::denied;
            g.setColour (denied ? errorRed : okGreen);
            g.setFont (font (chat.scaled (10.0f)));
            g.drawText (denied ? tr ("Denied")
                               : state == ChatItem::PermissionState::allowedAlways ? tr ("Always allowed in this conversation") : tr ("Allowed"),
                        stateBounds, juce::Justification::centredLeft, true);
        }
    }

private:
    juce::String requestID, title, description;
    ChatItem::PermissionState state = ChatItem::PermissionState::pending;
    bool hasSuggestions = false;
    juce::TextEditor summaryText;
    juce::TextButton allowButton, alwaysButton, denyButton;
    juce::Rectangle<int> titleBounds, descriptionBounds, stateBounds;
};
} // namespace

// The conversation -----------------------------------------------------------------

class ChatPanel::Content : public juce::Component
{
public:
    explicit Content (ChatCenter& c) : chat (c) {}

    std::function<void()> onLayoutChanged;

    void sync()
    {
        std::map<juce::String, std::unique_ptr<ItemView>> kept;
        order.clear();
        for (const auto& item : chat.items())
        {
            const auto key = item.id.toString();
            std::unique_ptr<ItemView> view;
            if (auto found = views.find (key); found != views.end())
                view = std::move (found->second);
            else
            {
                switch (item.kind)
                {
                    case ChatItem::Kind::user:
                    case ChatItem::Kind::assistant:
                    case ChatItem::Kind::notice:     view = std::make_unique<TextItemView> (chat, item.kind); break;
                    case ChatItem::Kind::thinking:   view = std::make_unique<ThinkingItemView> (chat); break;
                    case ChatItem::Kind::tool:       view = std::make_unique<ToolItemView> (chat); break;
                    case ChatItem::Kind::permission: view = std::make_unique<PermissionItemView> (chat); break;
                }
                view->onHeightChanged = [this] { layout(); };
                addAndMakeVisible (*view);
            }
            if (view->revision != item.revision || view->fontScale != chat.scaled (12.0f))
            {
                view->revision = item.revision;
                view->fontScale = chat.scaled (12.0f);
                view->update (item);
            }
            order.push_back (view.get());
            kept[key] = std::move (view);
        }
        views = std::move (kept);   // the rest go
        layout();
    }

    void layout()
    {
        const int width = std::max (100, getWidth());
        int y = 12;
        emptyBounds = {};
        if (order.empty())
        {
            emptyBounds = { 12, 20, width - 24, 60 };
            y = emptyBounds.getBottom();
        }
        for (auto* view : order)
        {
            const int h = view->heightFor (width - 24);
            view->setBounds (12, y, width - 24, h);
            y += h + 10;
        }
        progressBounds = chat.isResponding() ? juce::Rectangle<int> (16, y, 40, 14) : juce::Rectangle<int>();
        if (chat.isResponding())
            y += 20;
        y += 12;
        if (getHeight() != y)
            setSize (width, y);
        repaint();
        if (onLayoutChanged)
            onLayoutChanged();
    }

    void paint (juce::Graphics& g) override
    {
        if (! emptyBounds.isEmpty())
        {
            g.setColour (white (0.45));
            g.setFont (font (chat.scaled (12.0f)));
            g.drawFittedText (tr ("Ask Claude to do something in MyDAW, for example: \"Play from bar 5 to bar 7.\""),
                              emptyBounds, juce::Justification::topLeft, 4, 1.0f);
        }
        if (! progressBounds.isEmpty())
        {
            // Three dots that take turns.
            const int lit = (int) (juce::Time::getMillisecondCounter() / 300) % 3;
            for (int i = 0; i < 3; ++i)
            {
                g.setColour (white (i == lit ? 0.8 : 0.3));
                g.fillEllipse ((float) progressBounds.getX() + (float) i * 10.0f, (float) progressBounds.getCentreY() - 3.0f, 6.0f, 6.0f);
            }
        }
    }

    void tick()
    {
        if (! progressBounds.isEmpty())
            repaint (progressBounds);
        for (auto* view : order)
            if (dynamic_cast<ToolItemView*> (view) != nullptr)
                view->repaint (0, 0, view->getWidth(), 24);
    }

private:
    ChatCenter& chat;
    std::map<juce::String, std::unique_ptr<ItemView>> views;
    std::vector<ItemView*> order;
    juce::Rectangle<int> emptyBounds, progressBounds;
};

// Controls -------------------------------------------------------------------------

class ChatPanel::Button : public FlatButton
{
public:
    Button (int iconCode, const juce::String& tooltip, float size = 12.0f) : code (iconCode), iconSize (size)
    {
        setTooltip (tooltip);
        drawFace = [this] (juce::Graphics& g, juce::Rectangle<float> r, bool over, bool)
        {
            if (fill != juce::Colours::transparentBlack)
            {
                g.setColour (isEnabled() ? fill : fill.withAlpha (0.3f));
                g.fillRoundedRectangle (r, 6.0f);
            }
            else if (over && isEnabled())
            {
                g.setColour (white (0.08));
                g.fillRoundedRectangle (r, 4.0f);
            }
            const auto c = isEnabled() ? colour : colour.withAlpha (0.3f);
            if (text.isNotEmpty())
                centredText (g, text, r, c, font (iconSize, true));
            else
                icon (g, code, r, c, iconSize);
        };
    }

    int code;
    float iconSize;
    juce::String text;
    juce::Colour colour = white (0.8);
    juce::Colour fill = juce::Colours::transparentBlack;
};

/** The left edge of the overlay and side panel: drag to resize (300–900). */
class ChatPanel::ResizeEdge : public juce::Component
{
public:
    std::function<void()> onChanged;

    ResizeEdge() { setMouseCursor (juce::MouseCursor::LeftRightResizeCursor); }

    void paint (juce::Graphics& g) override { g.fillAll (white (0.12)); }

    void mouseDown (const juce::MouseEvent&) override { startWidth = ChatPanel::preferredWidth(); }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const int width = juce::jlimit (300, 900, startWidth - e.getDistanceFromDragStartX());
        AppSettings::get().properties().setValue (AppSettings::chatWidthKey, width);
        if (onChanged)
            onChanged();
    }

private:
    int startWidth = 420;
};

/** Enter sends, Shift+Enter (or Alt+Enter) makes a new line. */
class ChatPanel::Input : public juce::TextEditor
{
public:
    std::function<void()> onSubmit;

    Input()
    {
        setMultiLine (true, true);
        setReturnKeyStartsNewLine (false);
        setScrollbarsShown (true);
        setColour (backgroundColourId, juce::Colours::black.withAlpha (0.3f));
        setColour (outlineColourId, juce::Colours::transparentBlack);
        setColour (focusedOutlineColourId, orange.withAlpha (0.5f));
        setColour (textColourId, juce::Colours::white);
        setColour (highlightColourId, orange.withAlpha (0.35f));
        setColour (juce::CaretComponent::caretColourId, juce::Colours::white);
        setIndents (6, 5);
    }

    bool keyPressed (const juce::KeyPress& key) override
    {
        if (key.getKeyCode() == juce::KeyPress::returnKey)
        {
            if (key.getModifiers().isShiftDown() || key.getModifiers().isAltDown())
                insertTextAtCaret ("\n");
            else if (onSubmit)
                onSubmit();
            return true;
        }
        return TextEditor::keyPressed (key);
    }
};

/** Ctrl+- and Ctrl+= change the text size, Ctrl+0 sets the normal one, wherever
    the keyboard is in the window that shows the chat (as on the Mac). */
class ChatPanel::TextSizeKeys : private juce::KeyListener
{
public:
    explicit TextSizeKeys (ChatPanel& p) : panel (p) {}
    ~TextSizeKeys() override { listenTo (nullptr); }

    void listenTo (juce::Component* newWindow)
    {
        if (window == newWindow)
            return;
        if (window != nullptr)
            window->removeKeyListener (this);
        window = newWindow;
        if (window != nullptr)
            window->addKeyListener (this);
    }

private:
    ChatPanel& panel;
    juce::Component::SafePointer<juce::Component> window;

    bool keyPressed (const juce::KeyPress& key, juce::Component*) override
    {
        const auto modifiers = key.getModifiers();
        if (! modifiers.isCtrlDown() || modifiers.isAltDown() || ! panel.isShowing())
            return false;

        const int code = key.getKeyCode();
        const bool shift = modifiers.isShiftDown();
        const auto equals = ProcessUtils::keyForCharacter (L'=');
        // "=" itself, and the key of "+" as in web browsers (";" on a Japanese keyboard).
        if ((code == equals.code && shift == equals.shift) || code == ProcessUtils::keyForCharacter (L'+').code
            || code == juce::KeyPress::numberPadAdd)
            panel.chat.setFontSize (panel.chat.fontSize() + 1.0);
        else if ((code == '-' && ! shift) || code == juce::KeyPress::numberPadSubtract)
            panel.chat.setFontSize (panel.chat.fontSize() - 1.0);
        else if ((code == '0' && ! shift) || code == juce::KeyPress::numberPad0)
            panel.chat.setFontSize (ChatCenter::defaultFontSize);
        else
            return false;
        return true;
    }
};

// ChatPanel ------------------------------------------------------------------------

int ChatPanel::preferredWidth()
{
    return juce::jlimit (300, 900, AppSettings::get().properties().getIntValue (AppSettings::chatWidthKey, 420));
}

ChatPanel::ChatPanel (ChatCenter& c, bool window) : chat (c), inWindow (window)
{
    if (! inWindow)
    {
        edge = std::make_unique<ResizeEdge>();
        edge->onChanged = [this] { if (onWidthChanged) onWidthChanged(); };
        addAndMakeVisible (*edge);
    }

    smallerButton = std::make_unique<Button> (0, tr ("Smaller Text (Ctrl+-)"), 10.0f);
    smallerButton->text = "A";
    smallerButton->onClick = [this] { chat.setFontSize (chat.fontSize() - 1.0); };
    largerButton = std::make_unique<Button> (0, tr ("Larger Text (Ctrl+=)"), 14.0f);
    largerButton->text = "A";
    largerButton->onClick = [this] { chat.setFontSize (chat.fontSize() + 1.0); };
    historyButton = std::make_unique<Button> (0xE81C, tr ("Past Conversations"));
    historyButton->onClick = [this] { showHistoryMenu(); };
    layoutButton = std::make_unique<Button> (0xE90C, tr ("Chat Layout"));
    layoutButton->onClick = [this] { showLayoutMenu(); };
    newButton = std::make_unique<Button> (0xE70F, tr ("New Conversation"));
    newButton->onClick = [this] { chat.newConversation(); };
    closeButton = std::make_unique<Button> (Icons::close, tr ("Close Chat"), 10.0f);
    closeButton->onClick = [this] { chat.setVisible (false); };
    for (auto* b : { smallerButton.get(), largerButton.get(), historyButton.get(), layoutButton.get(), newButton.get(), closeButton.get() })
        addAndMakeVisible (*b);

    bannerText.setText (tr ("External control is off, so Claude cannot operate MyDAW. You can still talk."), juce::dontSendNotification);
    bannerText.setFont (font (11.0f));
    bannerText.setColour (juce::Label::textColourId, white (0.85));
    bannerText.setJustificationType (juce::Justification::topLeft);
    bannerText.setMinimumHorizontalScale (1.0f);
    addChildComponent (bannerText);
    bannerButton.setButtonText (tr ("Turn On External Control"));
    bannerButton.onClick = []
    {
        if (auto* control = control::ControlCenter::instance())
            control->setEnabled (true);
    };
    addChildComponent (bannerButton);

    // Claude Code not found.
    auto label = [this] (juce::Label& l, const juce::String& text, const juce::Font& f, juce::Colour colour)
    {
        l.setText (text, juce::dontSendNotification);
        l.setFont (f);
        l.setColour (juce::Label::textColourId, colour);
        l.setJustificationType (juce::Justification::topLeft);
        l.setMinimumHorizontalScale (1.0f);
        addChildComponent (l);
    };
    label (missingTitle, tr ("Claude Code is needed"), font (15.0f, true), juce::Colours::white);
    label (missingText, tr ("The chat uses Claude Code with your Claude plan (Pro, Max, Team or Enterprise). Install Claude Code, sign in once, then press Check Again.")
                            + "\n\n" + tr ("In PowerShell:"),
           font (12.0f), white (0.8));
    label (missingCommand, "irm https://claude.ai/install.ps1 | iex\nclaude", monoFont (11.0f), juce::Colours::white);
    missingCommand.setColour (juce::Label::backgroundColourId, juce::Colours::black.withAlpha (0.35f));
    missingCommand.setBorderSize ({ 8, 8, 8, 8 });
    missingCommand.setEditable (false, true, false);   // selectable by double-click
    label (missingNote, tr ("The Claude Code extension for VS Code also works."), font (11.0f), white (0.6));
    checkAgainButton.setButtonText (tr ("Check Again"));
    checkAgainButton.onClick = [this] { chat.recheckInstallation(); };
    addChildComponent (checkAgainButton);
    openPowerShellButton.setButtonText (tr ("Open PowerShell"));
    openPowerShellButton.onClick = []
    {
       #if JUCE_WINDOWS
        juce::File::getSpecialLocation (juce::File::windowsSystemDirectory)
            .getChildFile ("WindowsPowerShell\\v1.0\\powershell.exe").startAsProcess();
       #endif
    };
    addChildComponent (openPowerShellButton);

    content = std::make_unique<Content> (chat);
    viewport.setViewedComponent (content.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);
    addAndMakeVisible (viewport);

    input = std::make_unique<Input>();
    input->setTextToShowWhenEmpty (tr ("Message Claude (Enter to send, Shift+Enter for a new line)"), white (0.35));
    input->setText (chat.draft, false);
    input->onTextChange = [this] { chat.draft = input->getText(); refresh(); };
    input->onSubmit = [this] { submitInput(); };
    addAndMakeVisible (*input);

    sendButton = std::make_unique<Button> (0xE74A, tr ("Send"), 13.0f);
    sendButton->onClick = [this]
    {
        if (chat.isResponding())
            chat.interrupt();
        else
            submitInput();
    };
    addAndMakeVisible (*sendButton);

    chat.addChangeListener (this);
    if (auto* control = control::ControlCenter::instance())
        control->addChangeListener (this);
    textSizeKeys = std::make_unique<TextSizeKeys> (*this);
    startTimerHz (10);
    refresh();
}

ChatPanel::~ChatPanel()
{
    if (auto* control = control::ControlCenter::instance())
        control->removeChangeListener (this);
    chat.removeChangeListener (this);
}

void ChatPanel::parentHierarchyChanged()
{
    auto* top = getTopLevelComponent();
    textSizeKeys->listenTo (top != this ? top : nullptr);
}

void ChatPanel::focusInput()
{
    if (input != nullptr && input->isShowing())
        input->grabKeyboardFocus();
}

bool ChatPanel::showsBanner() const
{
    auto* control = control::ControlCenter::instance();
    return control != nullptr && ! control->isEnabled();
}

void ChatPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    refresh();
}

void ChatPanel::timerCallback()
{
    if (chat.isResponding())
        content->tick();
}

/** Sends what is typed; once the chat took it, the box is emptied (refresh() leaves a focused box alone). */
void ChatPanel::submitInput()
{
    chat.draft = input->getText();
    chat.sendDraft();
    if (chat.draft.isEmpty())
        input->clear();
}

void ChatPanel::refresh()
{
    const bool missing = chat.availability() == ChatCenter::Availability::notInstalled;
    for (juce::Component* c : { (juce::Component*) &missingTitle, (juce::Component*) &missingText, (juce::Component*) &missingCommand,
                                (juce::Component*) &missingNote, (juce::Component*) &checkAgainButton, (juce::Component*) &openPowerShellButton })
        c->setVisible (missing);
    viewport.setVisible (! missing);
    input->setVisible (! missing);
    sendButton->setVisible (! missing);
    bannerText.setVisible (! missing && showsBanner());
    bannerButton.setVisible (! missing && showsBanner());
    smallerButton->setEnabled (chat.fontSize() > ChatCenter::minimumFontSize);
    largerButton->setEnabled (chat.fontSize() < ChatCenter::maximumFontSize);

    // Send, or Stop while Claude replies.
    const bool responding = chat.isResponding();
    sendButton->code = responding ? 0xE71A : 0xE74A;
    sendButton->setTooltip (responding ? tr ("Stop") : tr ("Send"));
    sendButton->fill = responding ? errorRed.withAlpha (0.8f) : (input->getText().trim().isEmpty() ? white (0.25) : orange);
    sendButton->colour = responding ? juce::Colours::white : juce::Colours::black;
    sendButton->repaint();
    if (! input->hasKeyboardFocus (true) && input->getText() != chat.draft)
        input->setText (chat.draft, false);
    input->applyFontToAllText (font (chat.scaled (12.0f)));

    // Keep the end in view when it was in view.
    const bool atEnd = viewport.getViewPositionY() + viewport.getViewHeight() >= content->getHeight() - 24;
    content->setSize (viewport.getMaximumVisibleWidth(), content->getHeight());
    content->sync();
    if (atEnd)
        viewport.setViewPosition (0, std::max (0, content->getHeight() - viewport.getViewHeight()));
    resized();
    repaint();
}

void ChatPanel::resized()
{
    auto area = getLocalBounds();
    if (edge != nullptr)
        edge->setBounds (area.removeFromLeft (4));

    headerBounds = area.removeFromTop (36);
    auto row = headerBounds.reduced (12, 6);
    for (auto* b : { closeButton.get(), newButton.get(), layoutButton.get(), historyButton.get(), largerButton.get(), smallerButton.get() })
    {
        b->setBounds (row.removeFromRight (24));
        row.removeFromRight (4);
    }
    area.removeFromTop (1);

    if (missingTitle.isVisible())
    {
        auto box = area.reduced (16);
        missingTitle.setBounds (box.removeFromTop (24));
        box.removeFromTop (8);
        missingText.setBounds (box.removeFromTop (110));
        missingCommand.setBounds (box.removeFromTop (54));
        box.removeFromTop (8);
        missingNote.setBounds (box.removeFromTop (20));
        box.removeFromTop (8);
        auto buttons = box.removeFromTop (26);
        openPowerShellButton.setBounds (buttons.removeFromLeft (140));
        buttons.removeFromLeft (8);
        checkAgainButton.setBounds (buttons.removeFromLeft (120));
        return;
    }

    if (bannerText.isVisible())
    {
        bannerBounds = area.removeFromTop (74);
        auto inner = bannerBounds.reduced (10).withTrimmedLeft (20);
        bannerText.setBounds (inner.removeFromTop (32));
        inner.removeFromTop (4);
        bannerButton.setBounds (inner.removeFromTop (22).withWidth (220));
    }
    else
        bannerBounds = {};

    footerBounds = area.removeFromBottom (20);
    inputBounds = area.removeFromBottom (86);
    auto inputRow = inputBounds.reduced (10);
    sendButton->setBounds (inputRow.removeFromRight (28).removeFromBottom (28));
    inputRow.removeFromRight (8);
    input->setBounds (inputRow);
    area.removeFromBottom (1);
    viewport.setBounds (area);
    if (content->getWidth() != viewport.getMaximumVisibleWidth())
    {
        content->setSize (viewport.getMaximumVisibleWidth(), content->getHeight());
        content->layout();
    }
}

void ChatPanel::paint (juce::Graphics& g)
{
    g.fillAll (background);

    // Header: a sparkle, "Claude" and the model.
    auto row = headerBounds.reduced (12, 0);
    if (edge != nullptr)
        row.removeFromLeft (4);
    g.setColour (orange);
    g.setFont (font (13.0f, true));
    g.drawText (juce::String::charToString ((juce::juce_wchar) 0x2726), row.removeFromLeft (16), juce::Justification::centredLeft);
    row.removeFromLeft (4);
    g.setColour (juce::Colours::white);
    g.drawText ("Claude", row.removeFromLeft (52), juce::Justification::centredLeft);
    g.setColour (white (0.5));
    g.setFont (monoFont (10.0f));
    g.drawText (chat.model(), row.withTrimmedRight (6 * 28), juce::Justification::centredLeft, true);
    g.setColour (white (0.1));
    g.fillRect (headerBounds.getX(), headerBounds.getBottom(), headerBounds.getWidth(), 1);

    if (! bannerBounds.isEmpty())
    {
        g.setColour (noticeYellow.withAlpha (0.08f));
        g.fillRect (bannerBounds);
        icon (g, Icons::warning, bannerBounds.reduced (10).removeFromLeft (16).removeFromTop (16).toFloat(), noticeYellow, 12.0f);
    }
    if (missingTitle.isVisible())
        return;

    g.setColour (white (0.1));
    g.fillRect (inputBounds.getX(), inputBounds.getY() - 1, inputBounds.getWidth(), 1);

    // Footer: MyDAW tools' state, the plan's usage.
    auto footer = footerBounds.reduced (12, 0);
    g.setFont (font (10.0f));
    const auto status = chat.mydawToolsStatus();
    if (status.isNotEmpty())
    {
        g.setColour (status == "connected" ? okGreen : errorRed);
        g.fillEllipse ((float) footer.getX(), (float) footer.getCentreY() - 3.0f, 6.0f, 6.0f);
        g.setColour (white (0.5));
        g.drawText ("MyDAW: " + status, footer.withTrimmedLeft (10), juce::Justification::centredLeft, true);
    }
    if (chat.usageFraction() >= 0.0)
    {
        const auto fraction = chat.usageFraction();
        g.setColour (fraction >= 0.9 ? errorRed : (fraction >= 0.75 ? noticeYellow : white (0.5)));
        g.drawText (chat.usageWindow() + " " + juce::String (juce::roundToInt (fraction * 100.0)) + "%", footer,
                    juce::Justification::centredRight, true);
    }
}

void ChatPanel::showHistoryMenu()
{
    chat.refreshHistory();
    juce::PopupMenu menu;
    menu.addSectionHeader (tr ("Past Conversations"));
    const auto& history = chat.history();
    if (history.empty())
        menu.addItem (tr ("No past conversations yet."), false, false, [] {});
    juce::PopupMenu deleting;
    for (const auto& entry : history)
    {
        const auto label = entry.title + "   " + entry.updated.formatted ("%Y/%m/%d %H:%M") + "  " + juce::String::charToString ((juce::juce_wchar) 0x00B7) + "  "
                         + juce::File (entry.directory).getFileName();
        const bool isCurrent = entry.id == chat.conversationID();
        const auto id = entry.id;
        menu.addItem (label, ! chat.isResponding(), isCurrent, [this, id] { chat.openConversation (id); });
        deleting.addItem (label, ! (isCurrent && chat.isResponding()), false, [this, id] { chat.deleteConversation (id); });
    }
    if (! history.empty())
    {
        menu.addSeparator();
        menu.addSubMenu (tr ("Delete from History"), deleting);
    }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (historyButton.get()));
}

void ChatPanel::showLayoutMenu()
{
    juce::PopupMenu menu;
    for (auto layout : { ChatLayout::overlay, ChatLayout::docked, ChatLayout::floating })
        menu.addItem (ChatCenter::title (layout), true, chat.layout() == layout, [this, layout] { chat.setLayout (layout); });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (layoutButton.get()));
}

// ChatWindow -----------------------------------------------------------------------

ChatWindow::ChatWindow (ChatCenter& c)
    : DocumentWindow (tr ("Chat"), juce::Colour (0xff1f2126), DocumentWindow::closeButton | DocumentWindow::minimiseButton),
      chat (c)
{
    setUsingNativeTitleBar (true);
    setContentOwned (new ChatPanel (chat, true), false);
    setResizable (true, false);
    setResizeLimits (300, 320, 2000, 2000);
    const auto saved = AppSettings::get().properties().getValue ("MyDAW.chatWindowBounds");
    if (saved.isNotEmpty())
        restoreWindowStateFromString (saved);
    else
        centreWithSize (420, 640);
}

ChatWindow::~ChatWindow()
{
    AppSettings::get().properties().setValue ("MyDAW.chatWindowBounds", getWindowStateAsString());
}

void ChatWindow::closeButtonPressed()
{
    chat.setVisible (false);
}
} // namespace mydaw
