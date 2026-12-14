// MyDAW for Windows — Copyright (C) 2026 ToshiSoftware
// SPDX-License-Identifier: AGPL-3.0-only
//
// The colour palette of a track or folder (TrackColorPalette in
// TrackHeaderView.swift): 16 preset swatches, plus "Custom…" for any other
// colour. Shown in a call-out box beside the colour bar.

#pragma once

#include "Theme.h"

#include <functional>

namespace mydaw
{
namespace ColourPalette
{
    /** Opens the palette pointing at area (screen coordinates). onPick gets
        each colour chosen; a swatch closes the palette, the custom picker
        follows the colour as it changes. */
    void show (juce::Rectangle<int> screenArea, ColorDocument current, std::function<void (ColorDocument)> onPick);
}
} // namespace mydaw
