// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <cmath>
#include <cstdint>

namespace opensampl_sample_lfo {
enum Shape { Sine, Triangle, Square };
enum Target { Pitch, Level, Pan, Cutoff };
inline constexpr double beatsPerCycle[] = {1./8, 1./4, 1./3, 1./2, 2./3, 1., 2., 4., 8., 16.};
inline constexpr const char* divisions[] = {"1/32", "1/16", "1/8T", "1/8", "1/4T", "1/4", "1/2", "4 BEATS", "8 BEATS", "16 BEATS"};
inline constexpr int divisionCount = int(sizeof(beatsPerCycle) / sizeof(beatsPerCycle[0]));
inline constexpr int defaultDivision = 6; // zero uses Hz; 6 is one quarter note

struct Settings {
    float rate=2.f, depth=0.f;
    int shape=Sine, target=Pitch, division=0;
    bool free=false;
};

struct PadClock {
    // The common clock supplies time only. Each pad starts from its own
    // first strike, and subsequent voices of that pad share its origin.
    uint64_t frame=0;
    double beats=0.;
    bool started=false;
    void start(uint64_t now, double beatPosition) noexcept {
        if (!started) { frame = now; beats = beatPosition; started = true; }
    }
};

inline double cycles(float rate, int division, double seconds, double beats) {
    return division ? beats / beatsPerCycle[division - 1] : rate * seconds;
}

struct LowPass {
    float left = 0.f, right = 0.f;
    void process(float& l, float& r, float modulation, float depth, float sampleRate) {
        const float mix = depth / 12.f;
        const float sweep = .5f + .5f * modulation / depth;
        const float angular = 6.2831853f * (180.f + 9800.f * sweep * sweep);
        const float coefficient = angular / (sampleRate + angular);
        left += coefficient * (l - left);
        right += coefficient * (r - right);
        l += mix * (left - l);
        r += mix * (right - r);
    }
};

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
