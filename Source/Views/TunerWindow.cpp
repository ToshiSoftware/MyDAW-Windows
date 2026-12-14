// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "TunerWindow.h"
#include "../BuiltIn/Editor/MyFXEditor.h"
#include "../Models/AppSettings.h"
#include "../Models/Localization.h"
#include "../Platform/ProcessUtils.h"
#include "Theme.h"

namespace mydaw
{
namespace
{
using namespace fxui;

constexpr const char* parametersKey = "TunerParameters";     // the Mac's UserDefaults keys
constexpr const char* channelKey = "TunerInputChannel";

namespace TunerColours
{
const juce::Colour accent = rgb (0.25, 0.63, 1.0);
const juce::Colour inTune = rgb (0.32, 0.9, 0.45);
const juce::Colour orange = rgb (1.0, 0.62, 0.25);
} // namespace TunerColours

juce::String utf8 (const char* text) { return juce::String::fromUTF8 (text); }
} // namespace

// Editor -------------------------------------------------------------------------------

/** MyTuner's editor, 300 × 300: a needle meter (or the strobe band), the note
    with flat/sharp arrows, Hz and cents readouts, and the mode, strobe and
    calibration controls. Polled 60 times a second while on screen. */
class TunerHost::Editor : public juce::Component, private juce::Timer
{
public:
    static constexpr int width = 300, height = 300;
    static constexpr double interval = 1.0 / 60;
    static constexpr double halfAngle = 50.0 * juce::MathConstants<double>::pi / 180;   // ±50 cents swing ±50°

    explicit Editor (TunerHost& h) : host (h), kernel (h.engine.tunerKernel()), analyzer (kernel)
    {
        setOpaque (true);
        menu.options.add (fx::tunerModeName (fx::TunerMode::chromatic));
        menu.options.add (fx::tunerModeName (fx::TunerMode::guitar));
        menu.selection = [this] { return (int) mode(); };
        menu.onSelect = [this] (int index) { set (fx::TunerParameter::mode, (float) index); };
        addAndMakeVisible (menu);

        strobe.title = "STROBE";
        strobe.litColour = TunerColours::orange;
        strobe.isOn = [this] { return isStrobe(); };
        strobe.onClick = [this] { set (fx::TunerParameter::strobe, isStrobe() ? 0.0f : 1.0f); };
        strobe.setTooltip ("Strobe display: the stripes stand still when in tune");
        addAndMakeVisible (strobe);

        auto stepButton = [this] (LitButton& b, float hertz, bool plus)
        {
            b.offTextColour = Palette::value;
            b.drawLabel = [plus] (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c)
            {
                const auto centre = r.getCentre();
                g.setColour (c);
                g.fillRect (juce::Rectangle<float> (7, 1.6f).withCentre (centre));
                if (plus)
                    g.fillRect (juce::Rectangle<float> (1.6f, 7).withCentre (centre));
            };
            b.onClick = [this, hertz]
            {
                const auto& p = *kernel.parameter (fx::TunerParameter::calibration);
                set (fx::TunerParameter::calibration, p.clamp ((float) calibration() + hertz));
            };
            addAndMakeVisible (b);
        };
        stepButton (minus, -0.5f, false);
        stepButton (plus, 0.5f, true);

        calibrationField.onCommit = [this] (const juce::String& text)
        {
            if (auto v = kernel.parameter (fx::TunerParameter::calibration)->valueFromString (text))
                set (fx::TunerParameter::calibration, *v);
        };
        calibrationField.setTooltip ("Calibration: the pitch of A4 (430 to 450 Hz). Double-click to type.");
        addAndMakeVisible (calibrationField);
        refreshControls();
        setSize (width, height);
        startTimerHz (60);
    }

    ~Editor() override { kernel.isAnalyzing = false; }

    void resized() override
    {
        auto area = getLocalBounds().withTrimmedLeft (8).withTrimmedRight (8).withTrimmedBottom (8);
        header = area.removeFromTop (24).reduced (4, 0);
        menu.setBounds (header.withLeft (header.getRight() - MenuPicker::width).withSizeKeepingCentre (MenuPicker::width, MenuPicker::height));
        area.removeFromTop (6);
        meterStrip = area.removeFromTop (128);
        area.removeFromTop (6);
        noteStrip = area.removeFromTop (92);
        area.removeFromTop (6);
        controlStrip = area.removeFromTop (30);
        auto row = controlStrip.reduced (8, 0);
        strobe.setBounds (row.removeFromLeft (58).withSizeKeepingCentre (58, 20));
        plus.setBounds (row.removeFromRight (20).withSizeKeepingCentre (20, 20));
        row.removeFromRight (6);
        calibrationField.setBounds (row.removeFromRight (66).withSizeKeepingCentre (66, 20));
        row.removeFromRight (6);
        minus.setBounds (row.removeFromRight (20).withSizeKeepingCentre (20, 20));
        row.removeFromRight (6);
        calLabel = row.removeFromRight (24);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (Palette::background);
        g.setColour (juce::Colours::white.withAlpha (0.75f));
        g.setFont (font (11.0f));
        g.drawText ("MyTuner", header, juce::Justification::centredLeft, false);

        drawStrip (g, meterStrip.toFloat());
        drawStrip (g, noteStrip.toFloat());
        drawStrip (g, controlStrip.toFloat());

        const auto note = state.note (calibration(), mode());
        const auto colour = state.isInTune() ? TunerColours::inTune : TunerColours::accent;
        {
            juce::Graphics::ScopedSaveState save (g);
            g.reduceClipRegion (meterStrip.reduced (1));
            g.setOrigin (meterStrip.getPosition());
            drawMeter (g, (float) meterStrip.getWidth(), (float) meterStrip.getHeight(), colour);
        }
        drawNoteRow (g, noteStrip.withTrimmedTop (6).withHeight (46), note, colour);
        drawReadouts (g, noteStrip.withTrimmedTop (6 + 46 + 4).withTrimmedBottom (6), note);

        // The calibration field's well and the CAL caption.
        const auto field = calibrationField.getBounds().toFloat();
        fillWell (g, field, 3.0f);
        g.setColour (Palette::border);
        g.drawRoundedRectangle (field.reduced (0.5f), 3.0f, 1.0f);
        g.setColour (Palette::heading);
        g.setFont (font (9.0f));
        g.drawText ("CAL", calLabel, juce::Justification::centredRight, false);
    }

private:
    TunerHost& host;
    fx::TunerKernel& kernel;
    fx::TunerAnalyzer analyzer;
    fx::TunerDisplayState state;
    std::optional<double> lastTick;
    MenuPicker menu;
    LitButton strobe, minus, plus;
    EditableValue calibrationField;
    juce::Rectangle<int> header, meterStrip, noteStrip, controlStrip, calLabel;

    double calibration() const { return kernel.targetValue (fx::TunerParameter::calibration); }
    fx::TunerMode mode() const
    {
        return (fx::TunerMode) juce::jlimit (0, 1, (int) std::lround (kernel.targetValue (fx::TunerParameter::mode)));
    }
    bool isStrobe() const { return kernel.targetValue (fx::TunerParameter::strobe) >= 0.5f; }

    void set (int address, float value)
    {
        kernel.applyParameter (address, value);
        host.saveParameters();
        refreshControls();
        repaint();
    }

    void refreshControls()
    {
        calibrationField.show (kernel.parameter (fx::TunerParameter::calibration)->displayString ((float) calibration()));
        menu.repaint();
        strobe.repaint();
    }

    void timerCallback() override
    {
        const bool visible = isShowing();
        kernel.isAnalyzing = visible;
        if (! visible)
            return;
        const double now = juce::Time::getMillisecondCounterHiRes() / 1000.0;
        auto next = state;
        if (lastTick.has_value() && now - *lastTick > fx::TunerDisplayState::holdSeconds)
            next = {};   // hidden for a while: don't show what was playing back then
        lastTick = now;
        next.advance (analyzer.update(), calibration(), mode(), interval);
        const bool changed = next.frequency != state.frequency || next.needleCents != state.needleCents
                          || next.brightness != state.brightness || next.strobePhase != state.strobePhase;
        state = next;
        if (changed)
            repaint (meterStrip.getUnion (noteStrip));
    }

    /** The −50 to +50 cents scale on an arc bowed upwards, with a needle from
        a pivot below the view, or in strobe mode a band of moving stripes. */
    void drawMeter (juce::Graphics& g, float w, float h, juce::Colour colour) const
    {
        const float radius = h + 12;
        const juce::Point<float> pivot (w / 2, h + radius - 104);
        const float dim = (float) (0.35 + 0.65 * state.brightness);
        auto point = [&] (double cents, double distance)
        {
            const double angle = cents / 50 * halfAngle;
            return juce::Point<float> (pivot.x + (float) (distance * std::sin (angle)), pivot.y - (float) (distance * std::cos (angle)));
        };

        juce::Path arc;
        arc.addCentredArc (pivot.x, pivot.y, radius, radius, 0, (float) -halfAngle, (float) halfAngle, true);
        const auto arcColour = state.frequency.has_value() ? colour : Palette::heading;
        g.setColour (arcColour.withMultipliedAlpha (0.35f * dim));
        g.strokePath (arc, juce::PathStrokeType (6.0f));
        g.setColour (arcColour.withMultipliedAlpha (dim));
        g.strokePath (arc, juce::PathStrokeType (1.5f));
        for (int cents = -50; cents <= 50; cents += 10)
        {
            const bool centre = cents == 0;
            g.setColour (juce::Colours::white.withAlpha (centre ? 0.8f : 0.4f));
            g.drawLine (juce::Line<float> (point (cents, radius + 2), point (cents, radius + (centre ? 16 : 7))), centre ? 2.0f : 1.0f);
        }
        g.setColour (Palette::heading);
        g.setFont (font (9.0f));
        const auto left = point (-50, radius), right = point (50, radius);
        g.drawText (utf8 ("\xe2\x88\x92" "50 ct"), juce::Rectangle<float> (60, 14).withCentre ({ left.x + 14, left.y + 32 }),
                    juce::Justification::centred, false);
        g.drawText ("+50 ct", juce::Rectangle<float> (60, 14).withCentre ({ right.x - 14, right.y + 32 }),
                    juce::Justification::centred, false);

        if (isStrobe())
        {
            drawStrobe (g, pivot, radius);
        }
        else if (state.frequency.has_value())
        {
            const juce::Line<float> needle (point (state.needleCents, radius - 120), point (state.needleCents, radius + 12));
            const auto needleColour = colour.withMultipliedAlpha ((float) state.brightness);
            juce::Path path;
            path.startNewSubPath (needle.getStart());
            path.lineTo (needle.getEnd());
            g.setColour (needleColour.withMultipliedAlpha (0.3f));
            g.strokePath (path, juce::PathStrokeType (6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (needleColour);
            g.strokePath (path, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    /** Stripes inside the arc, moving right when sharp and left when flat. */
    void drawStrobe (juce::Graphics& g, juce::Point<float> pivot, float radius) const
    {
        const float inner = radius - 26, outer = radius - 10;
        constexpr int stripes = 24;
        const double stripeAngle = 2 * halfAngle / stripes;
        const bool sounding = state.frequency.has_value();
        const auto colour = (state.isInTune() ? TunerColours::inTune : TunerColours::accent)
                                .withMultipliedAlpha (sounding ? (float) state.brightness : 0.2f);
        juce::Path band;
        band.addPieSegment (pivot.x - outer, pivot.y - outer, 2 * outer, 2 * outer, (float) -halfAngle, (float) halfAngle,
                            inner / outer);
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (band);
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.fillPath (band);
        g.setColour (colour);
        const float big = outer + 1, small = inner - 1;
        for (int index = -1; index <= stripes; ++index)
        {
            const double start = -halfAngle + (index + state.strobePhase) * stripeAngle;
            juce::Path stripe;
            stripe.addPieSegment (pivot.x - big, pivot.y - big, 2 * big, 2 * big, (float) start,
                                  (float) (start + stripeAngle / 2), small / big);
            g.fillPath (stripe);
        }
    }

    /** ▶ (flat) note ◀ (sharp); both lit and green when in tune. */
    void drawNoteRow (juce::Graphics& g, juce::Rectangle<int> r, const std::optional<fx::TunerNote>& note, juce::Colour colour) const
    {
        const bool sounding = note.has_value();
        const bool flatLit = sounding && (state.isInTune() || state.needleCents < -fx::TunerDisplayState::inTuneCents);
        const bool sharpLit = sounding && (state.isInTune() || state.needleCents > fx::TunerDisplayState::inTuneCents);
        auto row = r.withSizeKeepingCentre (60 + 110 + 60, r.getHeight());
        auto arrow = [&] (juce::Rectangle<int> box, bool pointsRight, bool lit)
        {
            const auto c = box.toFloat().getCentre();
            juce::Path triangle;
            if (pointsRight)
                triangle.addTriangle (c.x - 8, c.y - 9, c.x - 8, c.y + 9, c.x + 9, c.y);
            else
                triangle.addTriangle (c.x + 8, c.y - 9, c.x + 8, c.y + 9, c.x - 9, c.y);
            g.setColour (lit ? colour.withMultipliedAlpha ((float) (0.4 + 0.6 * state.brightness)) : juce::Colours::white.withAlpha (0.12f));
            g.fillPath (triangle);
        };
        arrow (row.removeFromLeft (60), true, flatLit);
        const auto sharpBox = row.removeFromRight (60);
        arrow (sharpBox, false, sharpLit);

        // The note and its octave on one baseline.
        const float alpha = sounding ? (float) (0.4 + 0.6 * state.brightness) : 1.0f;
        const auto nameFont = Theme::font (34.0f);
        const auto octaveFont = font (13.0f);
        const auto name = sounding ? note->name() : utf8 ("\xe2\x80\x94");   // —
        const auto octave = sounding ? juce::String (note->octave()) : juce::String();
        const float nameWidth = juce::GlyphArrangement::getStringWidth (nameFont, name);
        const float octaveWidth = std::max (10.0f, juce::GlyphArrangement::getStringWidth (octaveFont, octave));
        const float total = nameWidth + 2 + octaveWidth;
        const float x = (float) row.getCentreX() - total / 2;
        const float baseline = (float) row.getCentreY() + nameFont.getAscent() / 2 - 2;
        g.setColour ((sounding ? (state.isInTune() ? TunerColours::inTune : Palette::value) : Palette::heading).withMultipliedAlpha (alpha));
        g.setFont (nameFont);
        g.drawSingleLineText (name, juce::roundToInt (x), juce::roundToInt (baseline));
        g.setColour (Palette::heading.withMultipliedAlpha (alpha));
        g.setFont (octaveFont);
        g.drawSingleLineText (octave, juce::roundToInt (x + nameWidth + 2), juce::roundToInt (baseline));

        if (sounding && note->guitarString.has_value())
        {
            const auto circle = juce::Rectangle<float> (16, 16).withCentre ({ (float) row.getRight() - 8 + 6, (float) row.getCentreY() });
            g.setColour (Palette::heading);
            g.drawEllipse (circle.reduced (0.5f), 1.0f);
            g.setColour (Palette::value);
            g.setFont (font (9.0f));
            g.drawText (juce::String (*note->guitarString), circle, juce::Justification::centred, false);
        }
    }

    /** Frequency | Difference. */
    void drawReadouts (juce::Graphics& g, juce::Rectangle<int> r, const std::optional<fx::TunerNote>& note) const
    {
        const auto frequency = state.frequency.has_value() ? fx::format ("%.1f Hz", *state.frequency) : utf8 ("\xe2\x80\x94 Hz");
        const auto cents = note.has_value() ? fx::format ("%+.1f cents", note->cents).replace ("-", utf8 ("\xe2\x88\x92"))
                                            : utf8 ("\xe2\x80\x94 cents");
        auto left = r.removeFromLeft (r.getWidth() / 2);
        g.setColour (Palette::border);
        g.fillRect (juce::Rectangle<float> ((float) r.getX() - 0.5f, (float) r.getCentreY() - 15, 1, 30));
        auto readout = [&] (juce::Rectangle<int> box, const juce::String& value, const juce::String& label)
        {
            auto valueBox = box.withSizeKeepingCentre (box.getWidth(), 31).removeFromTop (18);
            g.setColour (note.has_value() ? Palette::value : Palette::heading);
            g.setFont (Theme::font (14.0f));
            g.drawText (value, valueBox, juce::Justification::centred, false);
            g.setColour (Palette::heading);
            g.setFont (font (9.0f));
            g.drawText (label, valueBox.translated (0, 20).withHeight (11), juce::Justification::centred, false);
        };
        readout (left, frequency, "Frequency");
        readout (r, cents, "Difference");
    }
};

// Input row ----------------------------------------------------------------------------

/** A microphone and the input menu above the tuner's own editor. */
class TunerHost::InputRow : public juce::Component, private juce::Timer
{
public:
    static constexpr int height = 30;

    explicit InputRow (TunerHost& h) : host (h)
    {
        setOpaque (true);
        menu.selection = [this] { return std::min (host.channel(), std::max (0, channelCount - 1)); };
        menu.onSelect = [this] (int channel) { host.select (channel); };
        menu.setTooltip (tr ("The input channel the tuner listens to"));
        addChildComponent (menu);
        update();
        startTimer (500);   // inputs come and go with the audio device
    }

    void resized() override
    {
        menu.setBounds (12 + 16 + 6, (height - MenuPicker::height) / 2, MenuPicker::width, MenuPicker::height);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (Palette::background);
        Theme::icon (g, Theme::Icons::microphone, { 12, 0, 16, (float) height }, Palette::heading, 12.0f);
        if (channelCount == 0)
        {
            g.setColour (Theme::orange);
            g.setFont (font (10.0f));
            g.drawText (tr ("No Input"), 34, 0, 200, height, juce::Justification::centredLeft, false);
        }
    }

private:
    TunerHost& host;
    MenuPicker menu;
    int channelCount = -1;

    void timerCallback() override { update(); }

    void update()
    {
        const int count = host.engine.inputChannelCount();
        if (count != channelCount)
        {
            channelCount = count;
            menu.options.clear();
            for (int i = 0; i < count; ++i)
                menu.options.add (trFormat ("Input %lld", { juce::String (i + 1) }));
            menu.setVisible (count > 0);
            repaint();
        }
        menu.repaint();
    }
};

class TunerHost::Content : public juce::Component
{
public:
    explicit Content (TunerHost& host) : row (host), editor (host)
    {
        addAndMakeVisible (row);
        addAndMakeVisible (editor);
        setSize (Editor::width, Editor::height + InputRow::height);
    }

    void resized() override
    {
        auto area = getLocalBounds();
        row.setBounds (area.removeFromTop (InputRow::height));
        editor.setBounds (area);
    }

private:
    InputRow row;
    Editor editor;
};

class TunerHost::Window : public juce::DocumentWindow
{
public:
    Window (TunerHost& h) : DocumentWindow (tr ("Tuner"), Palette::background, DocumentWindow::closeButton), host (h)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new Content (host), true);
        setResizable (false, false);
    }

    void closeButtonPressed() override
    {
        host.hide();
        if (host.onClose)
            host.onClose();
    }

private:
    TunerHost& host;
};

// TunerHost ----------------------------------------------------------------------------

TunerHost::TunerHost (AudioEngine& e, juce::ApplicationCommandManager& c, juce::Component& view)
    : engine (e), commands (c), mainView (view)
{
    inputChannel = std::max (0, AppSettings::get().properties().getIntValue (channelKey, 0));
    engine.setTunerChannel (inputChannel);
    restoreParameters();
}

TunerHost::~TunerHost()
{
    engine.setTunerActive (false);
    window = nullptr;
}

bool TunerHost::isVisible() const
{
    return window != nullptr && window->isVisible();
}

void TunerHost::show()
{
    if (window == nullptr)
    {
        window = std::make_unique<Window> (*this);
        window->addKeyListener (commands.getKeyMappings());
        window->centreAroundComponent (&mainView, window->getWidth(), window->getHeight());
    }
    engine.setTunerActive (true);
    window->setVisible (true);
    if (auto* top = mainView.getTopLevelComponent())
        ProcessUtils::setOwnerWindow (window->getWindowHandle(), top->getWindowHandle());
    window->toFront (true);
}

void TunerHost::hide()
{
    engine.setTunerActive (false);
    if (window != nullptr)
        window->setVisible (false);
}

void TunerHost::select (int channel)
{
    inputChannel = std::max (0, channel);
    engine.setTunerChannel (inputChannel);
    AppSettings::get().properties().setValue (channelKey, inputChannel);
    if (window != nullptr)
        window->repaint();
}

void TunerHost::restoreParameters()
{
    auto& kernel = engine.tunerKernel();
    const auto saved = juce::JSON::parse (AppSettings::get().properties().getValue (parametersKey));
    if (auto* object = saved.getDynamicObject())
        for (const auto& p : kernel.parameters())
            if (object->hasProperty (p.identifier))
                kernel.applyParameter (p.address, (float) (double) object->getProperty (p.identifier));
}

void TunerHost::saveParameters()
{
    auto& kernel = engine.tunerKernel();
    auto* values = new juce::DynamicObject();
    for (const auto& p : kernel.parameters())
        values->setProperty (p.identifier, (double) kernel.targetValue (p.address));
    AppSettings::get().properties().setValue (parametersKey, juce::JSON::toString (juce::var (values), true));
}
} // namespace mydaw
