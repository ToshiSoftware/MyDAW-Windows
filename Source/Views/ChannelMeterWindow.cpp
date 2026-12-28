// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only

#include "ChannelMeterWindow.h"
#include "../Models/AppSettings.h"
#include "../Models/Localization.h"
#include "../Platform/ProcessUtils.h"
#include "Theme.h"

#include <cmath>

namespace mydaw
{
using namespace Theme;

namespace
{
using Area = juce::Rectangle<float>;

// The Mac's UserDefaults keys.
constexpr const char* inputTypeKey = "ChannelMeterInputType";
constexpr const char* outputTypeKey = "ChannelMeterOutputType";
constexpr const char* sourceKey = "ChannelMeterGraph";
constexpr const char* holdKey = "ChannelMeterHoldForever";
constexpr const char* windowKey = "ChannelMeterWindow";

const Area graph { 138, 54, 518, 346 };
const Area inputColumn { 10, 54, 100, 366 };
const Area outputColumn { 670, 54, 100, 366 };
constexpr float barTop = 58, barHeight = 250;
constexpr double topLevel = 6.0, bottomLevel = -96.0;

const juce::Colour faceColour = rgb (0.08, 0.09, 0.11);
const juce::Colour panelColour = rgb (0.13, 0.14, 0.16);
const juce::Colour wellColour = rgb (0.03, 0.035, 0.045);
const juce::Colour curveColour = rgb (0.25, 0.78, 1.0);
const juce::Colour holdColour = rgb (1.0, 0.72, 0.25, 0.9);

const juce::String infinity = juce::String::charToString ((juce::juce_wchar) 0x221E);

constexpr ChannelMeterType allTypes[] { ChannelMeterType::peak, ChannelMeterType::vu, ChannelMeterType::rms, ChannelMeterType::loudness };

const char* titleOf (ChannelMeterType type)
{
    switch (type)
    {
        case ChannelMeterType::peak: return "PEAK";
        case ChannelMeterType::vu: return "VU";
        case ChannelMeterType::rms: return "RMS";
        case ChannelMeterType::loudness: break;
    }
    return "LOUD";
}

const Area graphInput { 458, 24, 56, 18 }, graphOutput { 516, 24, 56, 18 }, holdSeconds { 592, 24, 34, 18 }, holdForever { 628, 24, 34, 18 };

Area typeArea (ChannelMeterType type, Area column)
{
    const int index = (int) type;
    return { column.getX() + 6 + (float) (index % 2) * 45, column.getY() + 20 + (float) (index / 2) * 17, 43, 15 };
}

Area meterArea (Area column) { return column.withTrimmedTop (barTop); }

/** Text placed by its middle: horizontally left of, around or right of x. */
void text (juce::Graphics& g, const juce::String& string, float x, float y, float size, bool bold, juce::Colour c,
           juce::Justification::Flags anchor = juce::Justification::horizontallyCentred)
{
    constexpr float room = 200;
    g.setColour (c);
    g.setFont (font (size, bold));
    const float left = anchor == juce::Justification::left ? x : (anchor == juce::Justification::right ? x - room : x - room / 2);
    g.drawText (string, Area (left, y - 20, room, 40), juce::Justification (anchor | juce::Justification::verticallyCentred), false);
}

void paintSwitch (juce::Graphics& g, Area r, const juce::String& title, bool isOn, juce::Colour c)
{
    g.setColour (isOn ? c : white (0.09));
    g.fillRoundedRectangle (r, 3.0f);
    text (g, title, r.getCentreX(), r.getCentreY(), 9, true, isOn ? juce::Colours::black : white (0.65));
}

float xOf (double frequency)
{
    const double fraction = std::log (frequency / ChannelSpectrum::lowestFrequency)
                          / std::log (ChannelSpectrum::highestFrequency / ChannelSpectrum::lowestFrequency);
    return graph.getX() + (float) fraction * graph.getWidth();
}

float yOf (double level)
{
    const double fraction = (topLevel - juce::jlimit (bottomLevel, topLevel, level)) / (topLevel - bottomLevel);
    return graph.getY() + (float) fraction * graph.getHeight();
}

juce::String decibelText (double level, bool isSigned = false)
{
    if (level <= -90.0)
        return "-" + infinity;
    return juce::String::formatted (isSigned ? "%+.1f" : "%.1f", level);
}

/** A meter's scale: level and height (0...1), rising. */
struct Scale
{
    std::vector<std::pair<double, double>> points;
    std::vector<int> ticks;
    double yellow, red;

    float fraction (double level) const
    {
        if (level <= points.front().first)
            return 0.0f;
        for (size_t i = 1; i < points.size(); ++i)
            if (level <= points[i].first)
            {
                const auto& [lowLevel, lowHeight] = points[i - 1];
                const auto& [highLevel, highHeight] = points[i];
                return (float) (lowHeight + (level - lowLevel) / (highLevel - lowLevel) * (highHeight - lowHeight));
            }
        return 1.0f;
    }
};

const Scale& scaleOf (ChannelMeterType type)
{
    static const Scale decibels { { { -60, 0 }, { -50, 0.08 }, { -40, 0.18 }, { -30, 0.33 }, { -20, 0.53 }, { -10, 0.76 }, { 0, 0.93 }, { 6, 1 } },
                                  { 6, 0, -6, -12, -18, -24, -30, -40, -50 }, -12, -6 };
    static const Scale vu = []
    {
        // Even in amplitude, as on the face of a VU meter.
        Scale s { {}, { 3, 0, -3, -5, -7, -10, -20 }, -3, 0 };
        auto add = [&s] (double level) { s.points.emplace_back (level, std::pow (10.0, (level - 3.0) / 20.0)); };
        for (const double level : { -60.0, -40.0, -30.0, -25.0 })
            add (level);
        for (int half = -40; half <= 6; ++half)
            add (half * 0.5);
        return s;
    }();
    static const Scale loudness { { { -54, 0 }, { -36, 0.25 }, { 0, 1 } }, { 0, -6, -9, -14, -18, -23, -30, -36, -45 }, -14, -9 };
    return type == ChannelMeterType::vu ? vu : (type == ChannelMeterType::loudness ? loudness : decibels);
}

/** L and R, or one bar for the loudness of both. */
std::vector<Area> barAreas (Area column, ChannelMeterType type)
{
    const float top = column.getY() + barTop + 6;
    if (type == ChannelMeterType::loudness)
        return { { column.getX() + 14, top, 40, barHeight } };
    return { { column.getX() + 10, top, 22, barHeight }, { column.getRight() - 32, top, 22, barHeight } };
}
} // namespace

// MARK: - View

ChannelMeterView::ChannelMeterView()
{
    face.setBufferedToImage (true);
    face.setOpaque (true);
    for (auto* c : std::initializer_list<juce::Component*> { &face, &levels })
    {
        c->setInterceptsMouseClicks (false, false);
        addAndMakeVisible (*c);
    }
    setMouseClickGrabsKeyboardFocus (false);
    setSize (width, height);
}

void ChannelMeterView::resized()
{
    face.setBounds (getLocalBounds());
    levels.setBounds (getLocalBounds());
}

void ChannelMeterView::show (const juce::String& newName, juce::Colour newColour)
{
    if (newName == name && newColour == colour)
        return;
    name = newName;
    colour = newColour;
    face.repaint();
}

void ChannelMeterView::setReading (ChannelMeterReading newReading)
{
    reading = std::move (newReading);
    levels.repaint();
}

void ChannelMeterView::mouseDown (const juce::MouseEvent& e)
{
    const auto point = e.position;
    auto hits = [point] (Area r) { return r.expanded (1, 3).contains (point); };
    auto typeAt = [point] (Area column) -> std::optional<ChannelMeterType>
    {
        for (const auto type : allTypes)
            if (typeArea (type, column).contains (point))
                return type;
        return {};
    };
    auto call = [] (const std::function<void()>& f) { if (f) f(); };

    if (hits (graphInput) || hits (graphOutput))
    {
        source = hits (graphInput) ? ChannelMeterSource::input : ChannelMeterSource::output;
        call (onChange);
    }
    else if (hits (holdSeconds) || hits (holdForever))
    {
        holdsForever = hits (holdForever);
        call (onChange);
    }
    else if (graph.contains (point))
        call (onResetHolds);
    else if (const auto in = typeAt (inputColumn))
    {
        inputType = *in;
        call (onChange);
    }
    else if (const auto out = typeAt (outputColumn))
    {
        outputType = *out;
        call (onChange);
    }
    else if (meterArea (inputColumn).contains (point))
        call (onResetInput);
    else if (meterArea (outputColumn).contains (point))
        call (onResetOutput);
    face.repaint();
    levels.repaint();
}

void ChannelMeterView::mouseMove (const juce::MouseEvent& e)
{
    const bool wasInside = pointer.has_value();
    pointer = graph.contains (e.position) ? std::optional (e.position) : std::nullopt;
    if (wasInside || pointer.has_value())
        levels.repaint();
}

void ChannelMeterView::mouseExit (const juce::MouseEvent&)
{
    pointer.reset();
    levels.repaint();
}

juce::String ChannelMeterView::getTooltip()
{
    const auto point = getMouseXYRelative().toFloat();
    if (graphInput.contains (point))
        return tr ("Show what comes into the channel, before its fader and plug-ins");
    if (graphOutput.contains (point))
        return tr ("Show the channel's final output");
    if (holdSeconds.contains (point))
        return tr ("The peak curve falls after 3 seconds");
    if (holdForever.contains (point))
        return tr ("The peak curve stays until the graph is clicked");
    if (meterArea (inputColumn).contains (point) || meterArea (outputColumn).contains (point))
        return tr ("Click to reset the maximum");
    return {};
}

juce::String ChannelMeterView::noteName (double frequency)
{
    static const char* const names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const int number = (int) std::lround (69.0 + 12.0 * std::log2 (frequency / 440.0));
    return names[((number % 12) + 12) % 12] + juce::String ((int) std::floor (number / 12.0) - 1);
}

// Drawing ----------------------------------------------------------------------------

void ChannelMeterView::paintFace (juce::Graphics& g)
{
    g.fillAll (faceColour);
    g.setColour (colour);
    g.fillRoundedRectangle (12, 11, 6, 32, 2);
    g.setColour (juce::Colours::white);
    g.setFont (font (25, true));
    g.drawText (name, Area (27, 9, 415, 36), juce::Justification::centredLeft, true);

    text (g, "GRAPH", 458, 15, 8, true, white (0.5), juce::Justification::left);
    text (g, "PEAK HOLD", 592, 15, 8, true, white (0.5), juce::Justification::left);
    paintSwitch (g, graphInput, "INPUT", source == ChannelMeterSource::input, curveColour);
    paintSwitch (g, graphOutput, "OUTPUT", source == ChannelMeterSource::output, curveColour);
    paintSwitch (g, holdSeconds, "3 s", ! holdsForever, holdColour);
    paintSwitch (g, holdForever, infinity, holdsForever, holdColour);

    paintGraphFace (g);
    paintColumn (g, inputColumn, "IN", inputType);
    paintColumn (g, outputColumn, "OUT", outputType);
}

void ChannelMeterView::paintLevels (juce::Graphics& g)
{
    paintCurves (g);
    paintPointer (g);
    paintColumnLevels (g, inputColumn, inputType, reading.input);
    paintColumnLevels (g, outputColumn, outputType, reading.output);
}

void ChannelMeterView::paintGraphFace (juce::Graphics& g)
{
    g.setColour (wellColour);
    g.fillRect (graph);
    for (int decade = 10; decade <= 10000; decade *= 10)
        for (int step = 1; step <= 9; ++step)
        {
            const int frequency = decade * step;
            if (frequency <= 20 || frequency >= 20000)
                continue;
            g.setColour (white (step == 1 ? 0.2 : 0.07));
            g.fillRect (xOf (frequency), graph.getY(), 1.0f, graph.getHeight());
        }
    for (int level = 0; level >= -90; level -= 10)
    {
        g.setColour (white (level == 0 ? 0.3 : 0.09));
        g.fillRect (graph.getX(), yOf (level), graph.getWidth(), 1.0f);
        text (g, juce::String (level), graph.getX() - 4, yOf (level), 9, false, white (0.6), juce::Justification::right);
    }
    for (const int frequency : { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 })
        text (g, frequency < 1000 ? juce::String (frequency) : juce::String (frequency / 1000) + "k", xOf (frequency),
              graph.getBottom() + 10, 9, false, white (0.6));
}

void ChannelMeterView::paintCurves (juce::Graphics& g)
{
    if (reading.spectrum.size() < 2)
        return;
    auto pathOf = [] (const std::vector<double>& values)
    {
        juce::Path path;
        const float step = graph.getWidth() / (float) (values.size() - 1);
        for (size_t i = 0; i < values.size(); ++i)
        {
            // Silence runs below the graph's edge, not along it.
            const float y = values[i] <= bottomLevel ? graph.getBottom() + 2 : yOf (values[i]);
            const float x = graph.getX() + (float) i * step;
            if (i == 0)
                path.startNewSubPath (x, y);
            else
                path.lineTo (x, y);
        }
        return path;
    };
    const juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (graph.toNearestInt());
    const auto line = pathOf (reading.spectrum);
    auto area = line;
    area.lineTo (graph.getRight(), graph.getBottom() + 2);
    area.lineTo (graph.getX(), graph.getBottom() + 2);
    area.closeSubPath();
    g.setColour (curveColour.withAlpha (0.25f));
    g.fillPath (area);
    g.setColour (curveColour);
    g.strokePath (line, juce::PathStrokeType (1.2f, juce::PathStrokeType::beveled));
    g.setColour (holdColour);
    g.strokePath (pathOf (reading.holds), juce::PathStrokeType (1.0f, juce::PathStrokeType::beveled));
}

/** Frequency, note and level under the mouse pointer. */
void ChannelMeterView::paintPointer (juce::Graphics& g)
{
    if (! pointer.has_value())
        return;
    g.setColour (white (0.4));
    g.fillRect (pointer->x, graph.getY(), 1.0f, graph.getHeight());
    const double fraction = juce::jlimit (0.0, 1.0, (double) ((pointer->x - graph.getX()) / graph.getWidth()));
    const double frequency = ChannelSpectrum::frequencyAt (fraction);
    auto label = frequency < 1000.0 ? juce::String::formatted ("%.0f Hz", frequency) : juce::String::formatted ("%.2f kHz", frequency / 1000.0);
    label << "  " << noteName (frequency);
    if (! reading.spectrum.empty())
        label << "  " << decibelText (reading.spectrum[(size_t) (fraction * (double) (reading.spectrum.size() - 1) + 0.5)]) << " dB";
    const auto f = font (11, true);
    const float w = juce::GlyphArrangement::getStringWidth (f, label);
    const Area box (graph.getRight() - w - 18, graph.getY() + 6, w + 12, 20);
    g.setColour (black (0.7));
    g.fillRoundedRectangle (box, 3.0f);
    centredText (g, label, box, juce::Colours::white, f);
}

void ChannelMeterView::paintColumn (juce::Graphics& g, Area column, const juce::String& title, ChannelMeterType type)
{
    g.setColour (panelColour);
    g.fillRoundedRectangle (column, 5.0f);
    text (g, title, column.getCentreX(), column.getY() + 10, 13, true, juce::Colours::white);
    for (const auto option : allTypes)
        paintSwitch (g, typeArea (option, column), titleOf (option), option == type, green);
    const auto& scale = scaleOf (type);
    const auto bars = barAreas (column, type);
    g.setColour (wellColour);
    for (const auto& bar : bars)
        g.fillRect (bar);
    const float labelX = type == ChannelMeterType::loudness ? column.getX() + 72 : column.getCentreX();
    for (const int tick : scale.ticks)
        text (g, (tick > 0 ? "+" : "") + juce::String (tick), labelX, bars[0].getBottom() - scale.fraction (tick) * barHeight, 9,
              tick == 0, white (tick == 0 ? 0.9 : 0.6));
}

void ChannelMeterView::paintColumnLevels (juce::Graphics& g, Area column, ChannelMeterType type, const ChannelLevels& l)
{
    struct Bar { double level, mark; };
    std::vector<Bar> values;
    switch (type)
    {
        case ChannelMeterType::peak:
            values = { { l.peak.left, l.peakHold.left }, { l.peak.right, l.peakHold.right } };
            break;
        case ChannelMeterType::rms:
            values = { { l.rms.left, ChannelLevels::floor }, { l.rms.right, ChannelLevels::floor } };
            break;
        case ChannelMeterType::vu:
            values = { { l.vu.left, ChannelLevels::floor }, { l.vu.right, ChannelLevels::floor } };
            break;
        case ChannelMeterType::loudness:
            values = { { l.momentary, l.shortTerm } };   // the bar is momentary, the white line short-term
            break;
    }
    const auto& scale = scaleOf (type);
    const auto bars = barAreas (column, type);
    const float yellowFrom = scale.fraction (scale.yellow), redFrom = scale.fraction (scale.red);
    const struct { float from, to; juce::Colour c; } bands[] { { 0, yellowFrom, green }, { yellowFrom, redFrom, yellow }, { redFrom, 1, red } };
    for (size_t i = 0; i < bars.size(); ++i)
    {
        const auto& r = bars[i];
        const float level = scale.fraction (values[i].level);
        for (const auto& band : bands)
            if (level > band.from)
            {
                const float upper = std::min (level, band.to);
                g.setColour (band.c);
                g.fillRect (r.getX(), r.getBottom() - upper * barHeight, r.getWidth(), (upper - band.from) * barHeight);
            }
        g.setColour (black (0.55));
        for (const int tick : scale.ticks)
            g.fillRect (r.getX(), r.getBottom() - scale.fraction (tick) * barHeight, r.getWidth(), 1.0f);
        if (const float mark = scale.fraction (values[i].mark); mark > 0.0f)
        {
            g.setColour (white (0.9));
            g.fillRect (r.getX(), r.getBottom() - mark * barHeight - 1, r.getWidth(), 2.0f);
        }
    }
    paintValues (g, column, bars[0].getBottom() + 6, type, l);
}

void ChannelMeterView::paintValues (juce::Graphics& g, Area column, float y, ChannelMeterType type, const ChannelLevels& l)
{
    if (type == ChannelMeterType::loudness)
    {
        float rowY = y + 6;
        for (const auto& [title, level] : std::initializer_list<std::pair<const char*, double>> { { "M", l.momentary }, { "S", l.shortTerm }, { "I", l.integrated } })
        {
            text (g, title, column.getX() + 12, rowY, 9, true, white (0.55), juce::Justification::left);
            text (g, decibelText (level), column.getX() + 58, rowY, 11, true, juce::Colours::white, juce::Justification::right);
            rowY += 13;
        }
        text (g, "LUFS", column.getRight() - 6, y + 32, 8, false, white (0.5), juce::Justification::right);
        return;
    }
    const double maximum = type == ChannelMeterType::peak ? l.peakMax : (type == ChannelMeterType::vu ? l.vuMax : l.rmsMax);
    const bool isOver = type == ChannelMeterType::peak && maximum >= 0.0;
    text (g, "MAX", column.getCentreX(), y + 6, 8, true, white (0.55));
    text (g, decibelText (maximum, type == ChannelMeterType::vu), column.getCentreX(), y + 20, 15, true, isOver ? red : juce::Colours::white);
    text (g, type == ChannelMeterType::vu ? "VU" : "dBFS", column.getCentreX(), y + 34, 8, false, white (0.5));
}

// MARK: - Window

class ChannelMeterHost::Window : public juce::DocumentWindow
{
public:
    explicit Window (ChannelMeterHost& h) : DocumentWindow (tr ("Channel Meter"), faceColour, DocumentWindow::closeButton), host (h)
    {
        setUsingNativeTitleBar (true);
        setContentNonOwned (&view, true);
        setResizable (false, false);
    }

    ~Window() override { clearContentComponent(); }

    void closeButtonPressed() override { host.hide(); }

    ChannelMeterView view;

private:
    ChannelMeterHost& host;
    juce::TooltipWindow tooltips { &view, 600 };
};

ChannelMeterHost::ChannelMeterHost (ProjectState& state, juce::ApplicationCommandManager& c, juce::Component& main)
    : projectState (state), commands (c), mainView (main),
      analyzer (state.engine().channelMeterInput(), state.engine().channelMeterOutput())
{
}

ChannelMeterHost::~ChannelMeterHost()
{
    onTargetChanged = nullptr;
    hide();
}

ChannelMeterView& ChannelMeterHost::view()
{
    return window->view;
}

std::optional<std::pair<juce::String, juce::Colour>> ChannelMeterHost::info() const
{
    if (! target.has_value())
        return {};
    switch (target->kind)
    {
        case ChannelMeterTarget::Kind::track:
            if (const auto* t = projectState.track (target->id))
                return std::pair { t->name, colour (t->color) };
            return {};
        case ChannelMeterTarget::Kind::fx:
            if (const auto* f = projectState.fxChannel (target->id))
                return std::pair { f->name, colour (f->color) };
            return {};
        case ChannelMeterTarget::Kind::master:
            break;
    }
    if (! projectState.isProjectOpen())
        return {};
    return std::pair { juce::String ("MASTER"), juce::Colours::white };
}

void ChannelMeterHost::toggle (const ChannelMeterTarget& newTarget)
{
    if (target == newTarget)
    {
        hide();
        return;
    }
    const auto before = target;
    target = newTarget;
    const auto channel = info();
    if (! channel.has_value())
    {
        target = before;
        return;
    }
    if (window == nullptr)
        makeWindow();
    restart();
    view().show (channel->first, channel->second);
    if (! window->isVisible())
    {
        // The main window stays active: the meter is only looked at.
        window->setVisible (true);
        if (auto* top = mainView.getTopLevelComponent())
            if (top->getWindowHandle() != nullptr)
                ProcessUtils::setOwnerWindow (window->getWindowHandle(), top->getWindowHandle());
    }
    window->toFront (false);
    analyzer.start();
    startTimerHz (30);
    if (onTargetChanged)
        onTargetChanged();
}

void ChannelMeterHost::hide()
{
    stopTimer();
    projectState.engine().setMeteredChannel ({});
    analyzer.stop();
    if (window != nullptr && window->isVisible())
    {
        AppSettings::get().properties().setValue (windowKey, window->getWindowStateAsString());
        window->setVisible (false);
    }
    if (! target.has_value())
        return;
    target.reset();
    if (onTargetChanged)
        onTargetChanged();
}

void ChannelMeterHost::restart()
{
    auto& engine = projectState.engine();
    engine.setMeteredChannel (target);
    sampleRate = engine.sampleRate();
    generation = analyzer.restart (sampleRate);
    view().setReading ({});
}

void ChannelMeterHost::timerCallback()
{
    const auto channel = info();
    if (! channel.has_value())
    {
        hide();   // the channel was deleted, or another project opened
        return;
    }
    view().show (channel->first, channel->second);
    if (projectState.engine().sampleRate() != sampleRate)
        restart();
    projectState.engine().setMeteredChannel (target);   // its object may be a new one
    ChannelMeterReading reading;
    if (analyzer.takeReading (reading) && reading.generation == generation)
        view().setReading (std::move (reading));
}

void ChannelMeterHost::makeWindow()
{
    window = std::make_unique<Window> (*this);
    auto& v = view();
    auto& settings = AppSettings::get().properties();
    auto savedType = [&settings] (const char* key) { return (ChannelMeterType) juce::jlimit (0, 3, settings.getIntValue (key, 0)); };
    v.inputType = savedType (inputTypeKey);
    v.outputType = savedType (outputTypeKey);
    v.source = settings.getIntValue (sourceKey, 0) == 1 ? ChannelMeterSource::input : ChannelMeterSource::output;
    v.holdsForever = settings.getBoolValue (holdKey, false);
    auto apply = [this]
    {
        analyzer.setSource (view().source);
        analyzer.setHoldsForever (view().holdsForever);
    };
    apply();
    v.onChange = [this, apply]
    {
        auto& s = AppSettings::get().properties();
        s.setValue (inputTypeKey, (int) view().inputType);
        s.setValue (outputTypeKey, (int) view().outputType);
        s.setValue (sourceKey, (int) view().source);
        s.setValue (holdKey, view().holdsForever);
        apply();
    };
    v.onResetInput = [this] { analyzer.resetInput(); };
    v.onResetOutput = [this] { analyzer.resetOutput(); };
    v.onResetHolds = [this] { analyzer.resetHolds(); };

    window->addKeyListener (commands.getKeyMappings());   // Space runs the transport
    window->centreAroundComponent (&mainView, window->getWidth(), window->getHeight());
    if (const auto saved = settings.getValue (windowKey); saved.isNotEmpty())
        window->restoreWindowStateFromString (saved);
}
} // namespace mydaw
