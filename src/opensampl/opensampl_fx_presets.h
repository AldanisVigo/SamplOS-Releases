// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_core/juce_core.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace opensampl_fx {
// Normalized controls shared with the DSP; these conversions are pure and
// safe to call from any thread.
inline float eq6Frequency(float v) { return 30.0f * std::pow(600.0f, std::clamp(v, 0.0f, 1.0f)); }
inline float eq6Gain(float v) { return (v - 0.5f) * 36.0f; }
inline float eq6Q(float v) { return 0.35f * std::pow(28.0f, v); }

struct FxPreset { const char* name; float amount, mix; float extra[6]; };

juce::String advancedValueLabel(int type, int parameter, float value, bool sync);
juce::String fxParameterDisplay(int type, int index, float v);
const char* eq6PresetName(int index);
void applyEq6Preset(std::array<std::atomic<float>, 20>& eq, int preset);
const FxPreset& factoryPreset(int type, int index);
FxPreset arrangerFactoryPreset(int legacyType, int index);
} // namespace opensampl_fx
