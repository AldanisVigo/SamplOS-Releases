// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <juce_graphics/juce_graphics.h>
#include <array>
#include <cstdint>

void drawOpenSamplTapeDeck(juce::Graphics& g, const std::array<float, 9>& controls,
                           int selected, uint32_t frames, float sampleRate, float peak, bool bypassed);
