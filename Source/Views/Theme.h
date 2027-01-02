// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Colours and small drawing helpers shared by the main window's views, taken
// from the Mac version's SwiftUI views (the values are noted where they are
// used there).

#pragma once

#include "../Models/ProjectDocument.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw::Theme
{
inline juce::Colour rgb (double r, double g, double b, double a = 1.0)
{
    return juce::Colour::fromFloatRGBA ((float) r, (float) g, (float) b, (float) a);
}

inline juce::Colour white (double opacity) { return juce::Colours::white.withAlpha ((float) opacity); }
inline juce::Colour black (double opacity) { return juce::Colours::black.withAlpha ((float) opacity); }

inline juce::Colour colour (const ColorDocument& c) { return rgb (c.red, c.green, c.blue, c.opacity); }

// SwiftUI's named colours in dark mode, as macOS 26 shows them (measured on
// the Mac version's screen).
inline const juce::Colour green { 0xff30d158 };
inline const juce::Colour red { 0xffff4245 };
inline const juce::Colour orange { 0xffff9230 };
inline const juce::Colour yellow { 0xffffd600 };
inline const juce::Colour cyan { 0xff3cd3fe };
inline const juce::Colour purple { 0xffdb34f2 };
inline const juce::Colour teal { 0xff00d2e0 };
inline const juce::Colour accent { 0xff0c7aff };
/** A system button that is not tinted, over the bars' background. */
inline const juce::Colour systemButton { 0x30ffffff };
inline const juce::Colour blueAutomation = rgb (0.25, 0.62, 1.0);
inline const juce::Colour flagBlue = rgb (0.35, 0.65, 1.00);

/** A place on the timeline as a coordinate to draw at. Zoomed in, an hour is
    180 million pixels, more than the drawing takes: far off the screen it is
    any place off the screen. */
inline float drawable (double x) { return (float) juce::jlimit (-60000.0, 60000.0, x); }

/** The thumbs of the horizontal scroll bars. */
inline const juce::Colour scrollThumb { 0x66ffffff };

inline const juce::Colour windowBackground = rgb (0.10, 0.11, 0.13);
inline const juce::Colour transportBackground = rgb (0.16, 0.17, 0.20);
inline const juce::Colour lcdBackground = rgb (0.10, 0.11, 0.13);
inline const juce::Colour statusBackground = rgb (0.12, 0.13, 0.15);
inline const juce::Colour headerColumnBackground = rgb (0.12, 0.13, 0.15);
inline const juce::Colour tracksTitleBackground = rgb (0.15, 0.16, 0.18);
inline const juce::Colour rulerBackground = rgb (0.14, 0.15, 0.17);
inline const juce::Colour lanesBackground = rgb (0.08, 0.09, 0.11);
inline const juce::Colour laneBackground = rgb (0.10, 0.11, 0.13);
inline const juce::Colour laneArmedBackground = rgb (0.20, 0.09, 0.10);

/** The UI's typeface: it has Japanese glyphs and is on every Windows 10 / 11. */
inline const char* const uiTypeface = "Yu Gothic UI";

/** Every text size is the Mac version's SwiftUI size times this. JUCE's font
    height is ascent + descent, so the same number draws smaller glyphs than
    SwiftUI's point size; 1.0 would be a step smaller than the Mac version. */
constexpr float textScale = 1.15f;

/** Text in the UI. Plain text is Yu Gothic UI's Semibold: its Regular is thin
    and greyish at these sizes, unlike the Mac version's medium / semibold SF. */
inline juce::Font font (float height, bool bold = false)
{
    return juce::Font (juce::FontOptions (uiTypeface, height * textScale, juce::Font::plain)
                           .withStyle (bold ? "Bold" : "Semibold"));
}

/** Digits and times: Consolas (on every Windows 10 / 11) is the nearest to the
    Mac version's SF Mono; JUCE's default monospaced font is Lucida Console. */
inline const char* const monoTypeface = "Consolas";

inline juce::Font monoFont (float height, bool bold = false)
{
    return juce::Font (juce::FontOptions (monoTypeface, height * textScale,
                                          bold ? juce::Font::bold : juce::Font::plain));
}

/** Points to pixels: SwiftUI sizes are points; JUCE scales by the display's DPI itself. */
constexpr float pt (double v) { return (float) v; }

/** Peak level to the meter's length (LevelMeterNSView.scale): the top 24 dB get
    almost half the length, lower levels are progressively compressed. */
inline float meterFraction (double db)
{
    static const std::pair<double, double> scale[] = {
        { -60, 0.0 }, { -50, 0.09 }, { -45, 0.16 }, { -40, 0.2267 }, { -35, 0.2967 },
        { -30, 0.3667 }, { -24, 0.4567 }, { -21, 0.5267 }, { -18, 0.5967 }, { -15, 0.6633 },
        { -12, 0.73 }, { -9, 0.7967 }, { -6, 0.8667 }, { -3, 0.93 }, { 0, 1.0 }
    };
    if (db <= scale[0].first)
        return 0.0f;
    if (db >= 0.0)
        return 1.0f;
    for (size_t i = 1; i < std::size (scale); ++i)
        if (db <= scale[i].first)
        {
            const double t = (db - scale[i - 1].first) / (scale[i].first - scale[i - 1].first);
            return (float) (scale[i - 1].second + t * (scale[i].second - scale[i - 1].second));
        }
    return 1.0f;
}

/** A flat button face drawn by its owner (the Mac version's PlainButtonStyle buttons). */
class FlatButton : public juce::Button
{
public:
    std::function<void (juce::Graphics&, juce::Rectangle<float>, bool isOver, bool isDown)> drawFace;
    /** A right-click (it does not press the button). */
    std::function<void()> onRightClick;

    FlatButton() : juce::Button ({})
    {
        // Space and R belong to the transport, not to the last button clicked.
        setWantsKeyboardFocus (false);
        setMouseClickGrabsKeyboardFocus (false);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (onRightClick)
                onRightClick();
            return;
        }
        juce::Button::mouseDown (e);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu())
            juce::Button::mouseUp (e);
    }

    void paintButton (juce::Graphics& g, bool isOver, bool isDown) override
    {
        if (drawFace)
            drawFace (g, getLocalBounds().toFloat(), isOver, isDown);
        if (! isEnabled())
            return;
        if (isDown)
            g.fillAll (black (0.15));
        else if (isOver)
            g.fillAll (white (0.04));
    }
};

/** Draws an icon of Windows' Segoe MDL2 Assets font (on every Windows 10 / 11)
    centred in r: the counterpart of the Mac version's SF Symbols. */
inline void icon (juce::Graphics& g, int codepoint, juce::Rectangle<float> r, juce::Colour c, float size)
{
    g.setColour (c);
    g.setFont (juce::Font (juce::FontOptions ("Segoe MDL2 Assets", size, juce::Font::plain)));
    g.drawText (juce::String::charToString ((juce::juce_wchar) codepoint), r, juce::Justification::centred, false);
}

namespace Icons
{
    constexpr int settings = 0xE713, undo = 0xE7A7, redo = 0xE7A6, save = 0xE74E, folder = 0xED25,
                  zoomOut = 0xE71F, zoomIn = 0xE8A3, clock = 0xE121, musicNote = 0xEC4F, close = 0xE8BB,
                  microphone = 0xE720, add = 0xE710, gridOn = 0xE80A, gridOff = 0xE80A, waveform = 0xE9D9,
                  rows = 0xE8FD, timeline = 0xE8B3, warning = 0xE7BA, chevronDown = 0xE70D;
}

/** "44.1 kHz", "48 kHz" (the Mac's sampleRateLabel). */
inline juce::String sampleRateLabel (double rate)
{
    const int tenths = juce::roundToInt (rate / 100.0);
    return (tenths % 10 == 0 ? juce::String (tenths / 10) : juce::String (tenths / 10.0, 1)) + " kHz";
}

/** Draws text centred in r. */
inline void centredText (juce::Graphics& g, const juce::String& text, juce::Rectangle<float> r, juce::Colour c, const juce::Font& f)
{
    g.setColour (c);
    g.setFont (f);
    g.drawText (text, r, juce::Justification::centred, false);
}

/** A metronome of that height in the middle of r: a trapezoid body and its pendulum. */
inline void metronomeSymbol (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour colour, float height)
{
    const auto c = r.getCentre();
    const float s = height / 14.0f, stroke = std::max (1.0f, 1.6f * s);
    juce::Path body;
    body.startNewSubPath (c.x - 6.0f * s, c.y + 7.0f * s);
    body.lineTo (c.x - 2.5f * s, c.y - 7.0f * s);
    body.lineTo (c.x + 2.5f * s, c.y - 7.0f * s);
    body.lineTo (c.x + 6.0f * s, c.y + 7.0f * s);
    body.closeSubPath();
    g.setColour (colour);
    g.strokePath (body, juce::PathStrokeType (stroke));
    g.drawLine (c.x, c.y + 4.0f * s, c.x + 5.0f * s, c.y - 6.0f * s, stroke);
}

/** A folded / unfolded triangle (arrowtriangle.up / down.fill), for the fold buttons. */
inline void paintTriangle (juce::Graphics& g, juce::Rectangle<float> r, bool up, juce::Colour c)
{
    const auto box = r.withSizeKeepingCentre (8.0f, 6.0f);
    juce::Path p;
    if (up)
        p.addTriangle (box.getX(), box.getBottom(), box.getRight(), box.getBottom(), box.getCentreX(), box.getY());
    else
        p.addTriangle (box.getX(), box.getY(), box.getRight(), box.getY(), box.getCentreX(), box.getBottom());
    g.setColour (c);
    g.fillPath (p);
}
} // namespace mydaw::Theme
