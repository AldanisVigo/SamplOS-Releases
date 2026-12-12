// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cmath>

namespace opensampl_sample_lfo {
enum Shape { Sine, Triangle, Square };
enum Target { Pitch, Level, Pan };

inline float value(int shape, double cycles) {
    if (shape == Sine) return float(std::sin(6.283185307179586 * cycles));
    const double phase = cycles - std::floor(cycles);
    if (shape == Square) return phase < .5 ? 1.f : -1.f;
    return float(phase < .25 ? 4. * phase : phase < .75 ? 2. - 4. * phase : 4. * phase - 4.);
}

// Depth is stored on the legacy 0–12 scale. Pitch uses semitones;
// level and pan use the same setting as a fraction of their full range.
inline float levelGain(int target, float modulation, float depth) {
    return target == Level ? 1.f - (depth - modulation) / 24.f : 1.f;
}
}
