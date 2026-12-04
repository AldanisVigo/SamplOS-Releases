// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_graphics/juce_graphics.h>
#include <array>

namespace opensampl_grid_labels {
enum class DrumIcon {
    Auto, Kick, Snare, ClosedHat, OpenHat, Crash, Ride, Clap,
    Tom, Sample, Sfx, Cowbell, Stick, Tambourine, Congas, Shaker
};

inline constexpr std::array<const char*, 16> drumIconNames {{
    "Auto", "Kick drum", "Snare", "Closed hi-hat", "Open hi-hat", "Crash", "Ride", "Clap",
    "Tom", "Sample", "SFX", "Cowbell", "Stick", "Tambourine", "Congas", "Shaker"
}};

constexpr bool validDrumIcon(int icon) {
    return icon >= 0 && size_t(icon) < drumIconNames.size();
}

constexpr bool blackKey(int pitch) {
    const int note = pitch % 12;
    return note == 1 || note == 3 || note == 6 || note == 8 || note == 10;
}

juce::String pitchLabel(int pitch);
void drawPianoKey(juce::Graphics&, juce::Rectangle<int> bounds, int pitch, bool focused);
void drawDrumIcon(juce::Graphics&, DrumIcon, juce::Rectangle<float>, juce::Colour);
} // namespace opensampl_grid_labels
