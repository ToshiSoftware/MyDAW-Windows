// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// Pictures of what an effect's settings do, between its meters and its
// faders: MyReverb's decay, filters and width (ReverbDecayGraph.swift,
// ReverbPictures.swift) and MyDelay's echoes (DelayPatternGraph.swift), with
// the drawing helpers the other effects' graphs share.

#pragma once

#include "MyFXEditor.h"
#include "../MyDelay.h"

namespace mydaw::fxui
{
namespace Draw
{
/** Text whose box has the given corner, edge or centre (justification) at p. */
void text (juce::Graphics& g, const juce::String& string, float size, juce::Colour colour, juce::Point<float> p,
           juce::Justification anchor, bool bold = true);
float textWidth (const juce::String& string, float size, bool bold = true);
void line (juce::Graphics& g, juce::Point<float> from, juce::Point<float> to, juce::Colour colour, float thickness = 1.0f);
void dashed (juce::Graphics& g, const juce::Path& path, juce::Colour colour, float on, float off, float thickness = 1.0f);
juce::Path lineThrough (const std::vector<juce::Point<float>>& points, bool closed = false);
/** A graph's dark field with rounded corners, and what is drawn after it kept inside. */
void clipToWell (juce::Graphics& g, juce::Rectangle<float> r);
} // namespace Draw

/** A graph that is dragged: relative, Ctrl for fine steps, Alt-click resets.
    begin gives what the drag moves (from where it began); change gets the
    distance since then in pixels, already fine when it is. */
class DraggedPicture : public Control
{
public:
    void refresh() override { repaint(); }
    void mouseDown (const juce::MouseEvent& e) override;
    void mouseDrag (const juce::MouseEvent& e) override;
    void mouseUp (const juce::MouseEvent& e) override;

protected:
    virtual void dragBegan (juce::Point<float> start) = 0;
    virtual void dragged (juce::Point<float> distance) = 0;
    virtual void resetAt (juce::Point<float> position) = 0;

private:
    bool isDragging = false, resetting = false;
};

/** One echo of a short full-scale sound, before MIX. */
struct DelayEcho
{
    /** The input it comes from: one side, or L+R (a sound in the centre). */
    enum class Source { left, right, both };
    double time;
    Source source;
    double left, right;   // its level on each output, 0 to 1
};

/** The echoes DelayKernel makes, worked out from the settings. */
namespace DelayPattern
{
inline constexpr double floor = -48.0;
std::vector<DelayEcho> echoes (fx::DelayMode mode, double time, double feedback, double width, double end);
double decibels (double level);
/** The time axis: the shortest round length with room for four echoes. */
double span (double time);
} // namespace DelayPattern

/** MyReverb: the decay graph; under it the filters and the width. */
class ReverbPictures : public Control
{
public:
    static constexpr int height = 3 + 104 + 3 + 66 + 3;
    explicit ReverbPictures (Editor& editor);
    ~ReverbPictures() override;
    void paint (juce::Graphics& g) override;
    void resized() override;

private:
    std::unique_ptr<DraggedPicture> decay, filter, width;
};

/** MyDelay: when the echoes come out of the left (upper lane) and the right
    (lower lane) and how loud. With SYNC the tempo arrives with the audio, so
    it is polled. */
class DelayPicture : public Control, private juce::Timer
{
public:
    static constexpr int height = 3 + 104 + 3;
    DelayPicture (Editor& editor, const fx::DelayKernel& kernel);
    void paint (juce::Graphics& g) override;
    void refresh() override { repaint(); }

private:
    Editor& editor;
    const fx::DelayKernel& kernel;
    double shownTime = 0;
    void timerCallback() override;
};

/** The reverb editor's fader travel for a value and back (its pictures move the same way). */
namespace ReverbTaper
{
double fraction (const fx::Parameter& parameter, float value);
float value (const fx::Parameter& parameter, double fraction);
} // namespace ReverbTaper
} // namespace mydaw::fxui
