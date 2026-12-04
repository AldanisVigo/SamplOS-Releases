// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/arranger_advanced_parameters.h"
#include "opensampl/shared_fx_parameters.h"
#include <string>

namespace opensampl_fx {
// Adapter for the legacy arranger effect IDs and compressor storage order.
// The displayed names and parameter counts come from the canonical pad FX
// metadata; legacy storage indices are translated explicitly.
inline int arrangerParameterCount(int legacyType) noexcept {
    if (isAdvancedArrangerEffect(legacyType)) return advancedParameterCount(legacyType);
    if (!legacyHasCanonicalEquivalent(legacyType)) return 2;
    if (legacyType == arrangerPitchEffect) return 6;
    if (legacyType == 5) return 3;
    if (legacyType == 9) return 20; // EQ6 uses all 20 direct band/curve parameters, like Pad Mixer.
    // Only expose parameters with live arranger storage and DSP wiring.
    // Delay/Reverb extras will be enabled when their values are persisted.
    return (legacyType == 2 || legacyType == 6 || legacyType == 7 || legacyType == 9)
        ? parameterCount(int(legacyArrangerToCanonical[size_t(legacyType)])) : 2;
}
inline const char* arrangerParameterLabel(int legacyType, int parameter) noexcept {
    if (isAdvancedArrangerEffect(legacyType)) return advancedParameterLabel(legacyType, parameter);
    if (!legacyHasCanonicalEquivalent(legacyType)) return parameterLabel(0, parameter);
    if (legacyType == arrangerPitchEffect) {
        static constexpr const char* labels[] = {"STRENGTH", "MIX", "KEY", "SCALE", "SPEED", "FORMANT"};
        return labels[std::clamp(parameter, 0, 5)];
    }
    const int canonical = int(legacyArrangerToCanonical[size_t(legacyType)]);
    // Arranger compressor stores Ratio, Knee, Makeup, Attack, Release.
    // Pad metadata orders Knee after Release; map labels to stored values.
    if (legacyType == 8 && parameter == 0) return "CEILING";
    if (legacyType == 5 && parameter == 2) return "FREQUENCY";
    if (legacyType == 2) {
        static constexpr int canonicalIndex[] = {0, 1, 2, 6, 3, 4, 5};
        return parameterLabel(canonical, canonicalIndex[std::clamp(parameter, 0, 6)]);
    }
    return parameterLabel(canonical, std::clamp(parameter, 0, arrangerParameterCount(legacyType)-1));
}
// Fully qualified parameter label for automation lanes. EQ6 uses six groups
// of FREQ/GAIN/Q followed by the low/high edge curve controls.
inline std::string arrangerAutomationParameterName(int legacyType, int parameter) {
    if (legacyType == 9 && parameter >= 0 && parameter < 18) {
        static constexpr const char* names[] = {"Frequency", "Gain", "Q"};
        return "Band " + std::to_string(parameter / 3 + 1) + " " + names[parameter % 3];
    }
    if (legacyType == 9 && parameter == 18) return "Low Edge Curve";
    if (legacyType == 9 && parameter == 19) return "High Edge Curve";
    return arrangerParameterLabel(legacyType, parameter);
}
} // namespace opensampl_fx
