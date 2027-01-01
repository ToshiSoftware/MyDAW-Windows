// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The Change Pitch window (ClipPitchEditor in ClipPitchEditing.swift): values
// entered for the clips it was opened for. The clips change only with
// ProjectState::applyClipPitch. No dependencies on the project, so it can be
// tested on its own.

#pragma once

#include "ClipTempo.h"

namespace mydaw
{
class ClipPitchEditor
{
public:
    static constexpr int highestSemitones = 12, highestCents = 99;   // as far down, too

    /** sets: those that go together in a group in one set. By ID: an edit taken
        back puts new clips with the same IDs in their place. */
    ClipPitchEditor (std::vector<std::vector<juce::String>> sets, const std::vector<std::optional<ClipPitch>>& pitches);

    const std::vector<std::vector<juce::String>> sets;
    int clipCount() const;

    /** Nothing while the clips differ and nothing was entered: each stays as it
        is in a clip then. Both together keep within ±12 semitones. */
    std::optional<int> semitones() const { return wholeSemitones; }
    std::optional<int> cents() const { return restCents; }
    void setSemitones (int value);
    void setCents (int value);
    void resetToZero();
    std::optional<bool> keepsFormants;

    /** The pitch heard now, such as "A3 −18"; empty when there is none to show. */
    juce::String presentPitch;

    /** The pitch a clip that now has `pitch` gets. */
    std::optional<ClipPitch> changing (const std::optional<ClipPitch>& pitch) const;

    /** "A3 −18", from a frequency; octaves counted as in the tuner. */
    static juce::String nameOfFrequency (double frequency);

    /** A whole number as it is typed, also with a Japanese input method
        (full-width digits and signs). */
    static std::optional<int> number (const juce::String& text);
    /** With its sign: "+3", "−2", "0"; empty for nothing. */
    static juce::String formatted (std::optional<int> value);

private:
    std::optional<int> wholeSemitones, restCents;
};
} // namespace mydaw
