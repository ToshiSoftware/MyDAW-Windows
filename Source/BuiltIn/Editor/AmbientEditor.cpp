// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// MyAmbient's editor, 300 x 416 (MyAmbientEditor.swift, AmbientPictures.swift):
// header with the kind of room, channel name, meters, the room and its
// reflections, SIZE / MIC / ROOM as horizontal faders and four knobs.

#include "Editors.h"
#include "Pictures.h"
#include "../MyAmbient.h"

namespace mydaw::fxui
{
namespace
{
namespace AP = fx::AmbientParameter;
using J = juce::Justification;
const juce::Colour reflections = rgb (0.4, 0.86, 0.8);

juce::Colour wallColour (fx::AmbientType type)
{
    switch (type)
    {
        case fx::AmbientType::booth: return rgb (0.55, 0.5, 0.72);
        case fx::AmbientType::wood:  return rgb (0.8, 0.55, 0.32);
        case fx::AmbientType::stone: return rgb (0.72, 0.72, 0.7);
        case fx::AmbientType::studio: break;
    }
    return rgb (0.6, 0.68, 0.75);
}

/** LOW CUT logarithmic, DECAY logarithmic (100 % in the middle), the rest linear. */
bool isAmbientLogarithmic (int address) { return address == AP::lowCut || address == AP::decay; }

double ambientFraction (const fx::Parameter& p, float raw)
{
    const double low = p.minimum, high = p.maximum, value = p.clamp (raw);
    return isAmbientLogarithmic (p.address) ? std::log (value / low) / std::log (high / low) : (value - low) / (high - low);
}

float ambientValue (const fx::Parameter& p, double f)
{
    const double low = p.minimum, high = p.maximum;
    f = juce::jlimit (0.0, 1.0, f);
    return p.clamp ((float) (isAmbientLogarithmic (p.address) ? low * std::pow (high / low, f) : low + f * (high - low)));
}

/** The room from above: SIZE sets its walls, MIC the distance between the
    source and the microphone, the type the walls' look. A symbol, not to scale. */
class AmbientRoomPicture : public DraggedPicture
{
public:
    AmbientRoomPicture (Editor& e, const fx::AmbientKernel& k) : editor (e), kernel (k)
    {
        setTooltip ("White: the source; orange: the microphone. Drag sideways for SIZE");
    }

    void paint (juce::Graphics& g) override
    {
        const auto settings = kernel.roomSettings();
        const float w = (float) getWidth(), h = (float) getHeight();
        const auto white = juce::Colours::white;
        Draw::clipToWell (g, getLocalBounds().toFloat());
        // The floor, deeper than wide, lying on its side. The square root keeps a small room large enough to draw in.
        const auto plan = fx::AmbientRoom::floorPlan (settings.size), largest = fx::AmbientRoom::floorPlan (1);
        const float fw = (w - 14) * (float) std::sqrt (plan.second / largest.second);
        const float fh = (h - 28) * (float) std::sqrt (plan.first / largest.first);
        const juce::Rectangle<float> floor ((w - fw) / 2, 15 + (h - 28 - fh) / 2, fw, fh);
        const auto wall = wallColour (settings.type);
        g.setColour (wall.withAlpha (0.14f));
        g.fillRect (floor);
        {
            const juce::Graphics::ScopedSaveState state (g);
            juce::Path inside;
            inside.addRectangle (floor);
            g.reduceClipRegion (inside);
            drawFloor (g, floor, wall.withAlpha (0.35f), settings.type);
        }

        const juce::Point<float> source (floor.getX() + fw * 0.24f, floor.getCentreY());
        const juce::Point<float> microphone (source.x + fw * (float) (0.16 + 0.42 * settings.mic), source.y);
        // The direct sound, and the first reflections off three walls.
        const float middle = (source.x + microphone.x) / 2;
        for (const juce::Point<float> bounce : { juce::Point<float> (middle, floor.getY()), { middle, floor.getBottom() },
                                                 { floor.getRight(), floor.getCentreY() - fh * 0.16f } })
        {
            g.setColour (reflections.withAlpha (0.65f));
            g.strokePath (Draw::lineThrough ({ source, bounce, microphone }), juce::PathStrokeType (1));
        }
        Draw::line (g, source, microphone, white.withAlpha (0.85f), 1.4f);
        g.setColour (wall);
        g.strokePath ([&] { juce::Path p; p.addRectangle (floor); return p; }(),
                      juce::PathStrokeType (settings.type == fx::AmbientType::booth ? 4.0f : 2.5f));
        g.setColour (white);
        g.fillEllipse (juce::Rectangle<float> (8, 8).withCentre (source));
        g.setColour (rgb (1, 0.62, 0.3));
        g.fillEllipse (juce::Rectangle<float> (7, 7).withCentre (microphone));
        g.drawEllipse (juce::Rectangle<float> (11, 11).withCentre (microphone), 1);

        Draw::text (g, "ROOM", 7.5f, reflections, { 4, 1 }, J::topLeft);
        Draw::text (g, fx::format ("about %.0f x ", plan.first) + fx::format ("%.0f m", plan.second), 7.5f, white.withAlpha (0.7f),
                    { w - 4, 1 }, J::topRight);
    }

private:
    Editor& editor;
    const fx::AmbientKernel& kernel;
    double start = 0;

    /** Foam dots, a plain floor, boards, or blocks. */
    static void drawFloor (juce::Graphics& g, juce::Rectangle<float> floor, juce::Colour colour, fx::AmbientType type)
    {
        g.setColour (colour);
        if (type == fx::AmbientType::booth)
        {
            for (float x = floor.getX() + 4; x < floor.getRight(); x += 7)
                for (float y = floor.getY() + 4; y < floor.getBottom(); y += 7)
                    g.fillEllipse (juce::Rectangle<float> (2.2f, 2.2f).withCentre ({ x, y }));
        }
        else if (type != fx::AmbientType::studio)
        {
            const bool blocks = type == fx::AmbientType::stone;
            int row = 0;
            for (float y = floor.getY(); y < floor.getBottom(); y += blocks ? 9.0f : 6.0f, ++row)
            {
                g.drawLine (floor.getX(), y, floor.getRight(), y, 0.8f);
                if (blocks)
                    for (float x = floor.getX() + (row % 2 == 0 ? 0.0f : 8.0f); x < floor.getRight(); x += 16)
                        g.drawLine (x, y, x, y + 9, 0.8f);
            }
        }
    }

    void dragBegan (juce::Point<float>) override { start = ambientFraction (editor.parameter (AP::size), editor.value (AP::size)); }
    void dragged (juce::Point<float> distance) override
    {
        editor.set (AP::size, ambientValue (editor.parameter (AP::size), start + (double) distance.x / std::max (1, getWidth())));
    }
    void resetAt (juce::Point<float>) override { editor.reset (AP::size); }
};

/** The reflections a short sound gets on each output (left above, right below),
    at the times and levels the kernel plays them, and the tail behind them.
    White is the dry sound, 0 dB at the top, -60 at the base. */
class AmbientReflectionGraph : public Control
{
public:
    AmbientReflectionGraph (Editor& e, const fx::AmbientKernel& k) : editor (e), kernel (k)
    {
        setTooltip ("When the room's reflections come back on the left and right; white is the dry sound");
    }
    void refresh() override { repaint(); }

    void paint (juce::Graphics& g) override
    {
        constexpr float start = 18, top = 13;
        const float w = (float) getWidth(), h = (float) getHeight();
        const auto white = juce::Colours::white;
        Draw::clipToWell (g, getLocalBounds().toFloat());
        const fx::AmbientRoom room (kernel.roomSettings(), 48000);
        double span = 150;   // milliseconds across
        for (const double s : { 20.0, 30.0, 50.0, 75.0, 100.0 })
            if (s >= room.last * 1200)
            {
                span = s;
                break;
            }
        const float lane = (h - top - 11 - 5) / 2;
        const float bases[] = { top + lane, top + 2 * lane + 5 };
        auto x = [&] (double seconds) { return start + (float) (seconds * 1000 / span) * (w - start - 2); };
        auto height = [&] (double decibels) { return lane * (float) juce::jlimit (0.0, 1.0, 1 - decibels / -60); };

        for (int step = 1; step < 5; ++step)
        {
            const double milliseconds = span * step / 5;
            const float at = x (milliseconds / 1000);
            g.setColour (white.withAlpha (0.09f));
            g.fillRect (juce::Rectangle<float> (at, top, 1, bases[1] - top));
            Draw::text (g, fx::format ("%.3g", milliseconds) + (step == 4 ? " ms" : ""), 7, white.withAlpha (0.45f), { at, h - 1 }, J::centredBottom);
        }
        const float level = editor.value (AP::room);
        const double gain = AP::isOff (AP::room, level) ? -200.0 : (double) level;
        const bool isRoomOnly = editor.value (AP::roomOnly) >= 0.5f;
        for (int side = 0; side < 2; ++side)
        {
            const float base = bases[side];
            // The tail grows out of the reflections.
            std::vector<juce::Point<float>> tail { { x (room.first), base } };
            for (float at = x (room.first); at <= w; at += 3)
            {
                const double seconds = (double) ((at - start) / (w - start - 2)) * span / 1000;
                const double growth = 20 * std::log10 (juce::jlimit (0.01, 1.0, (seconds - room.first) / (room.last * 0.4)));
                tail.push_back ({ at, base - height (room.tailLevel (seconds) + growth + gain) });
            }
            tail.push_back ({ w, base });
            g.setColour (reflections.withAlpha (0.22f));
            g.fillPath (Draw::lineThrough (tail, true));
            g.setColour (reflections);
            for (int i = 0; i < room.character.taps; ++i)
            {
                const auto tap = room.tap (side, i);
                const float tall = height (20 * std::log10 (tap.gain) + gain);
                g.fillRect (juce::Rectangle<float> (x (tap.time) - 0.75f, base - tall, 1.5f, tall));
            }
            const juce::Rectangle<float> dry (start - 3, base - lane, 3, lane);
            if (isRoomOnly)
            {
                juce::Path outline;
                outline.addRectangle (dry);
                Draw::dashed (g, outline, white.withAlpha (0.35f), 2, 2);
            }
            else
            {
                g.setColour (white.withAlpha (0.9f));
                g.fillRect (dry);
            }
            g.setColour (white.withAlpha (0.2f));
            g.fillRect (juce::Rectangle<float> (0, base, w, 1));
            Draw::text (g, side == 0 ? "L" : "R", 9, white.withAlpha (0.7f), { 7, base - lane / 2 }, J::centred);
        }
        Draw::text (g, "REFLECTIONS", 7.5f, reflections, { 4, 1 }, J::topLeft);
        Draw::text (g, fx::format ("TAIL %.2f s", room.reverbTime), 7.5f, white.withAlpha (0.7f), { w - 4, 1 }, J::topRight);
    }

private:
    Editor& editor;
    const fx::AmbientKernel& kernel;
};

/** SIZE, MIC or ROOM: name, a horizontal fader (with words at its ends) and the value. */
class AmbientRow : public Control
{
public:
    AmbientRow (Editor& e, int a, juce::String low, juce::String high, const char* help, int readout)
        : editor (e), address (a), lowEnd (std::move (low)), highEnd (std::move (high)), readoutWidth (readout)
    {
        const auto& p = editor.parameter (address);
        fader.fraction = [this, &p] { return ambientFraction (p, editor.value (address)); };
        fader.onChange = [this, &p] (double f) { editor.set (address, ambientValue (p, f)); };
        fader.onReset = [this] { editor.reset (address); };
        fader.mark = ambientFraction (p, p.defaultValue);
        fader.setTooltip (help);
        field.onCommit = [this, &p] (const juce::String& text)
        {
            if (const auto typed = p.valueFromString (text))
                editor.set (address, *typed);
        };
        addAndMakeVisible (fader);
        addAndMakeVisible (field);
        refresh();
    }
    void refresh() override { field.show (editor.parameter (address).displayString (editor.value (address))); }
    void resized() override
    {
        auto r = getLocalBounds();
        field.setBounds (r.removeFromRight (readoutWidth).withSizeKeepingCentre (readoutWidth, 14));
        r.removeFromRight (5);
        r.removeFromLeft (28 + 5);
        if (lowEnd.isNotEmpty())
        {
            r.removeFromLeft (28 + 5);
            r.removeFromRight (28 + 5);
        }
        fader.setBounds (r.withSizeKeepingCentre (r.getWidth(), 16));
    }
    void paint (juce::Graphics& g) override
    {
        fillWell (g, field.getBounds().toFloat());
        g.setColour (Palette::heading);
        g.setFont (font (8));
        g.drawText (editor.parameter (address).displayName, getLocalBounds().withWidth (34), J::centredLeft, false);
        if (lowEnd.isEmpty())
            return;
        g.setColour (juce::Colours::white.withAlpha (0.7f));
        g.setFont (font (8.5f));
        g.drawText (lowEnd, juce::Rectangle<int> (fader.getX() - 5 - 32, 0, 32, getHeight()), J::centredRight, false);
        g.drawText (highEnd, juce::Rectangle<int> (fader.getRight() + 5, 0, 32, getHeight()), J::centredLeft, false);
    }

private:
    Editor& editor;
    int address;
    juce::String lowEnd, highEnd;
    int readoutWidth;
    HorizontalFader fader;
    EditableValue field;
};

class AmbientEditor : public Editor
{
public:
    explicit AmbientEditor (BuiltInProcessor& p)
        : Editor (p, 300, 416), ambient (static_cast<fx::AmbientKernel&> (kernel)), channelLabel (*this), meters (*this, true),
          roomPicture (*this, ambient), reflectionGraph (*this, ambient),
          size (*this, AP::size, "Small", "Large", "The size of the room", 28),
          mic (*this, AP::mic, "Close", "Far", "The microphone's distance from the source", 28),
          room (*this, AP::room, {}, {}, "How much of the room is added; the dry sound stays as it is", 48)
    {
        for (int i = 0; i < fx::ambientTypeCount; ++i)
            menu.options.add (parameter (AP::type).displayString ((float) i));
        menu.selection = [this] { return (int) value (AP::type); };
        menu.onSelect = [this] (int index) { set (AP::type, (float) index); };
        roomOnly.title = parameter (AP::roomOnly).displayName;
        roomOnly.isOn = [this] { return value (AP::roomOnly) >= 0.5f; };
        roomOnly.onClick = [this] { set (AP::roomOnly, value (AP::roomOnly) >= 0.5f ? 0.0f : 1.0f); };
        roomOnly.setTooltip ("Hear only the room, without the dry sound");
        meterViews.push_back (&meters);
        for (juce::Component* c : std::initializer_list<juce::Component*> { &menu, &channelLabel, &meters, &roomPicture, &reflectionGraph,
                                                                            &size, &mic, &room, &roomOnly })
            addAndMakeVisible (c);
        for (const int address : { AP::decay, AP::tone, AP::lowCut, AP::width })
        {
            knobs.push_back (std::make_unique<ParameterKnob> (*this, address, reflections, 32, ambientFraction, ambientValue));
            addAndMakeVisible (*knobs.back());
        }
        resized();
    }

    void paint (juce::Graphics& g) override
    {
        Editor::paint (g);
        drawTitle (g, "MyAmbient", 4, 22);
        for (const auto& strip : { pictureStrip, faderStrip, knobStrip })
            drawStrip (g, strip.toFloat());
    }

    void resized() override
    {
        if (knobs.empty())
            return;
        auto area = getLocalBounds().withTrimmedLeft (8).withTrimmedRight (8).withTrimmedTop (4).withTrimmedBottom (8);
        auto header = area.removeFromTop (22).withTrimmedRight (2);
        menu.setBounds (header.removeFromRight (MenuPicker::width).withSizeKeepingCentre (MenuPicker::width, MenuPicker::height));
        area.removeFromTop (4);
        channelLabel.setBounds (area.removeFromTop (ChannelLabel::height));
        area.removeFromTop (4);
        meters.setBounds (area.removeFromTop (MeterStrip::height));
        area.removeFromTop (4);
        pictureStrip = area.removeFromTop (118);
        auto pictures = pictureStrip.reduced (3);
        roomPicture.setBounds (pictures.removeFromLeft (122));
        pictures.removeFromLeft (3);
        reflectionGraph.setBounds (pictures);
        area.removeFromTop (4);
        faderStrip = area.removeFromTop (7 + 18 + 5 + 18 + 5 + 20 + 7);
        auto rows = faderStrip.reduced (7);
        size.setBounds (rows.removeFromTop (18));
        rows.removeFromTop (5);
        mic.setBounds (rows.removeFromTop (18));
        rows.removeFromTop (5);
        roomOnly.setBounds (rows.removeFromRight (66));
        rows.removeFromRight (5);
        room.setBounds (rows);
        area.removeFromTop (4);
        knobStrip = area.removeFromTop (16 + ParameterKnob::heightFor (32));
        auto row = knobStrip.reduced (4, 8);
        for (size_t i = 0; i < knobs.size(); ++i)
            knobs[i]->setBounds (row.removeFromLeft (row.getWidth() / (int) (knobs.size() - i)));
    }

private:
    fx::AmbientKernel& ambient;
    MenuPicker menu;
    ChannelLabel channelLabel;
    MeterStrip meters;
    AmbientRoomPicture roomPicture;
    AmbientReflectionGraph reflectionGraph;
    AmbientRow size, mic, room;
    LitButton roomOnly;
    std::vector<std::unique_ptr<ParameterKnob>> knobs;
    juce::Rectangle<int> pictureStrip, faderStrip, knobStrip;
};
} // namespace

juce::AudioProcessorEditor* makeAmbientEditor (BuiltInProcessor& p) { return new AmbientEditor (p); }
} // namespace mydaw::fxui
