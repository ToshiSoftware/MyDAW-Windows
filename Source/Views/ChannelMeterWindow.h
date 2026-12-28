// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The channel meter opened from the mixer's meter buttons (ChannelMeterHost.swift,
// ChannelMeterView.swift): one window, IN | spectrum | OUT, that shows one
// channel at a time. Pressing the button of the channel shown closes it.
//
// Nothing is wired to meter a channel: the engine copies the sound of the one
// metered channel (AudioEngine::setMeteredChannel) and everything is measured
// on a thread of its own, so it opens, switches and closes freely while playing
// or recording. The meter types, the graph's signal and the peak hold are the
// app's settings, not a project's.

#pragma once

#include "../Audio/AudioEngine.h"
#include "../Audio/ChannelMeterAnalyzer.h"
#include "../Models/ProjectState.h"

#include <juce_gui_basics/juce_gui_basics.h>

namespace mydaw
{
/** IN | graph | OUT of one channel, 780 × 430. */
class ChannelMeterView : public juce::Component, public juce::TooltipClient
{
public:
    static constexpr int width = 780, height = 430;

    ChannelMeterView();

    ChannelMeterType inputType = ChannelMeterType::peak, outputType = ChannelMeterType::peak;
    ChannelMeterSource source = ChannelMeterSource::output;
    bool holdsForever = false;
    /** After a click changed one of the four above. */
    std::function<void()> onChange;
    std::function<void()> onResetInput, onResetOutput, onResetHolds;

    void show (const juce::String& name, juce::Colour colour);
    void setReading (ChannelMeterReading reading);

    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    juce::String getTooltip() override;

    /** The nearest note, with C4 = MIDI 60. */
    static juce::String noteName (double frequency);

private:
    /** What stands still, kept as an image; the levels are drawn over it. */
    struct Face : juce::Component
    {
        explicit Face (ChannelMeterView& v) : owner (v) {}
        void paint (juce::Graphics& g) override { owner.paintFace (g); }
        ChannelMeterView& owner;
    };
    struct Levels : juce::Component
    {
        explicit Levels (ChannelMeterView& v) : owner (v) {}
        void paint (juce::Graphics& g) override { owner.paintLevels (g); }
        ChannelMeterView& owner;
    };

    juce::String name;
    juce::Colour colour = juce::Colours::white;
    ChannelMeterReading reading;
    std::optional<juce::Point<float>> pointer;
    Face face { *this };
    Levels levels { *this };

    void paintFace (juce::Graphics&);
    void paintLevels (juce::Graphics&);
    void paintGraphFace (juce::Graphics&);
    void paintCurves (juce::Graphics&);
    void paintPointer (juce::Graphics&);
    void paintColumn (juce::Graphics&, juce::Rectangle<float> column, const juce::String& title, ChannelMeterType);
    void paintColumnLevels (juce::Graphics&, juce::Rectangle<float> column, ChannelMeterType, const ChannelLevels&);
    void paintValues (juce::Graphics&, juce::Rectangle<float> column, float y, ChannelMeterType, const ChannelLevels&);
};

class ChannelMeterHost : private juce::Timer
{
public:
    ChannelMeterHost (ProjectState& state, juce::ApplicationCommandManager& commands, juce::Component& mainView);
    ~ChannelMeterHost() override;

    /** A meter button: shows that channel, or closes the meter when it is
        already the one shown. */
    void toggle (const ChannelMeterTarget& target);
    void hide();
    bool isShowing (const ChannelMeterTarget& t) const { return target == t; }
    /** Another channel is shown, or none: the meter buttons follow. */
    std::function<void()> onTargetChanged;

private:
    class Window;

    ProjectState& projectState;
    juce::ApplicationCommandManager& commands;
    juce::Component& mainView;
    ChannelMeterAnalyzer analyzer;
    std::unique_ptr<Window> window;
    std::optional<ChannelMeterTarget> target;
    double sampleRate = 0.0;
    int generation = 0;

    ChannelMeterView& view();
    void makeWindow();
    /** The channel's name and colour; nothing when it is gone. */
    std::optional<std::pair<juce::String, juce::Colour>> info() const;
    void restart();
    void timerCallback() override;
};
} // namespace mydaw
