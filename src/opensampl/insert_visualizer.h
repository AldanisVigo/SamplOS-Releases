// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/shared_fx_catalog.h"
#include <juce_graphics/juce_graphics.h>

namespace opensampl_fx {
juce::Colour insertVisualColour(Effect type);
void drawInsertVisual(juce::Graphics&, Effect, float amount, float mix, float peak, bool bypassed);
}
