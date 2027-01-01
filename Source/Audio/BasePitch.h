// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The pitch a recording is sung or played at, roughly in the middle of its
// notes (BasePitch.swift). Keeping the formants when the pitch changes needs
// it, and the Change Pitch window shows it. Reads files: not for the audio
// thread.

#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <optional>
#include <vector>

namespace mydaw::BasePitch
{
/** Where none can be made out: drums, chords. */
constexpr double fallback = 200.0;

/** The median over sections of that part of the files (in seconds), or nothing
    when fewer than half of those with sound have a clear pitch. The same part
    always gives the same answer. False when a file cannot be read. */
bool find (const std::vector<juce::AudioFormatReader*>& files, double start, double duration, std::optional<double>& frequency);

/** The median pitch of a part that keeps to one note, as shown to the user;
    nothing also when the pitch moves over more than a semitone and a half in
    the middle half of the sections. */
std::optional<double> steadyPitch (const juce::File& file, double start, double duration);
} // namespace mydaw::BasePitch
