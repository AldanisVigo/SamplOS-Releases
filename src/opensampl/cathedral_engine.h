// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/wavetable_synth.h"
#include <cstdint>

namespace opensampl_cathedral {

struct Profile {
    const char* name;
    std::array<float, 6> ratios, strengths, damping;
};

inline constexpr Profile profiles[] {
    {"Tower",    {.50f,1.f,1.20f,1.50f,2.f,2.53f}, {.42f,1.f,.35f,.26f,.29f,.17f}, {.45f,.60f,1.f,1.3f,2.f,3.2f}},
    {"Handbell", {.51f,1.f,2.f,2.41f,3.f,4.16f}, {.14f,1.f,.47f,.27f,.19f,.12f}, {.74f,.55f,1.3f,1.8f,2.7f,4.1f}},
    {"Tubular",  {.50f,1.f,1.49f,2.f,2.75f,4.09f}, {.03f,1.f,.32f,.65f,.34f,.16f}, {1.f,.55f,1.5f,1.2f,2.1f,3.6f}},
    {"Bronze",   {.49f,1.f,1.46f,1.91f,2.68f,4.33f}, {.38f,1.f,.46f,.45f,.30f,.17f}, {.49f,.64f,.90f,1.3f,1.8f,3.5f}},
    {"Sleigh",   {.77f,1.f,1.39f,2.34f,3.69f,5.28f}, {.22f,1.f,.61f,.52f,.36f,.21f}, {1.8f,1.f,1.42f,2.15f,2.8f,3.2f}},
    {"Cowbell",  {.67f,1.f,1.48f,2.21f,3.19f,4.12f}, {.12f,1.f,.86f,.21f,.15f,.10f}, {1.6f,.70f,.86f,2.4f,3.1f,4.5f}},
    {"Glass",    {.58f,1.f,2.02f,2.76f,4.12f,5.61f}, {.04f,1.f,.54f,.48f,.25f,.16f}, {1.4f,.50f,.95f,1.4f,2.3f,4.1f}},
    {"Singing",  {.47f,1.f,1.91f,2.73f,4.39f,5.78f}, {.15f,1.f,.52f,.32f,.21f,.14f}, {.74f,.42f,1.2f,2.f,3.f,4.8f}}
};
inline size_t profileIndex(float value) { return size_t(std::clamp(int(value * std::size(profiles)), 0, int(std::size(profiles)) - 1)); }
inline float ringSeconds(float value) { return .065f + 5.8f * value * value; }

struct Patch {
    const opensampl_wavetable::Bank* bank = nullptr;
    const Profile* profile = nullptr;
    float brightness = 0.f, ring = 1.f, hardness = 0.f, strike = 0.f;
    float damp = 0.f, inharmonicity = 0.f, hum = 0.f, shimmer = 0.f;
};

// The shaper's smooth curve needs only linear interpolation at this
// resolution. Build the table during startup, before rendering begins.
inline constexpr unsigned shaperSamplesPerUnit = 1024;
inline constexpr unsigned shaperLimit = 4;
inline const auto shaperTable = [] {
    std::array<float, shaperSamplesPerUnit * shaperLimit + 1> output {};
    for (size_t i = 0; i < output.size(); ++i)
        output[i] = std::tanh(float(i) / float(shaperSamplesPerUnit));
    return output;
}();

inline float shapeOutput(float input) noexcept {
    const float magnitude = std::abs(input);
    if (!(magnitude < float(shaperLimit))) return std::tanh(input);
    const float position = magnitude * float(shaperSamplesPerUnit);
    const auto index = size_t(position);
    const float low = shaperTable[index];
    return std::copysign(low + (shaperTable[index + 1] - low) * (position - float(index)), input);
}

struct Voice {
    std::array<float, 6> phase {}, step {}, gain {}, decay {};
    float strikeLevel = 0.f, strikeDecay = 0.f, noiseLow = 0.f, shimmerPhase = 0.f;
    uint32_t random = 1u;
    unsigned activePartials = 0;

    void start(const Patch& patch, float increment, float sampleRate, float velocity, uint32_t seed) {
        random = seed | 1u;
        activePartials = 0;
        strikeLevel = patch.strike * (.18f + .28f * patch.hardness) * (.40f + .60f * velocity);
        strikeDecay = std::exp(-1.f / (sampleRate * (.0025f + .006f * (1.f - patch.hardness))));
        const auto& profile = *patch.profile;
        for (size_t i = 0; i < step.size(); ++i) {
            const float shape = i < 2 ? profile.ratios[i] :
                1.f + (profile.ratios[i] - 1.f) * (.83f + .38f * patch.inharmonicity);
            step[i] = shape * increment;
            const float band = std::clamp((.44f - step[i]) * 12.f, 0.f, 1.f);
            const float color = i == 0 ? .15f + 1.45f * patch.hum : i == 1 ? 1.f :
                (.23f + .87f * patch.brightness) * (.50f + patch.hardness * (.25f + .55f * velocity));
            gain[i] = band * profile.strengths[i] * color;
            if (gain[i] >= .00004f) activePartials |= 1u << i;
            const float damping = profile.damping[i] * (1.f + patch.damp * (.9f + float(i) * .21f));
            decay[i] = std::exp(-4.8f * damping / (sampleRate * patch.ring));
        }
    }

    float next(const Patch& patch, float inverseRate) {
        const auto& sine = patch.bank->levels[0][0];
        const auto sampleSine = [&](float position) {
            const float index = position * float(opensampl_wavetable::cycle);
            const size_t i = std::min(size_t(index), opensampl_wavetable::cycle - 1);
            return sine[i] + (sine[i + 1] - sine[i]) * (index - float(i));
        };
        float overtoneGain = 1.f;
        if (patch.shimmer > 0.f && (activePartials & ~3u)) {
            overtoneGain += .30f * sampleSine(shimmerPhase) * patch.shimmer;
            shimmerPhase += inverseRate * (2.8f + 2.3f * patch.shimmer);
            if (shimmerPhase >= 1.f) shimmerPhase -= 1.f;
        }
        float sum = 0.f;
        for (unsigned partials = activePartials; partials != 0; partials &= partials - 1) {
            const auto i = size_t(__builtin_ctz(partials));
            phase[i] += step[i];
            if (phase[i] >= 1.f) phase[i] -= 1.f;
            sum += sampleSine(phase[i]) * gain[i] * (i > 1 ? overtoneGain : 1.f);
            gain[i] *= decay[i];
            if (gain[i] < .00004f) activePartials &= ~(1u << i);
        }
        if (strikeLevel > .00004f) {
            random ^= random << 13;
            random ^= random >> 17;
            random ^= random << 5;
            const float noise = float(random >> 8) * (2.f / 16777216.f) - 1.f;
            noiseLow += .22f * (noise - noiseLow);
            sum += (noise - noiseLow) * strikeLevel;
            strikeLevel *= strikeDecay;
        }
        return sum;
    }

    float remainingPeakBound(const Patch& patch) const noexcept {
        float peak = strikeLevel > .00004f ? 2.f * strikeLevel : 0.f;
        const float shimmerPeak = 1.f + .30f * patch.shimmer;
        for (unsigned partials = activePartials; partials; partials &= partials - 1) {
            const unsigned i = unsigned(__builtin_ctz(partials));
            peak += gain[i] * (i > 1 ? shimmerPeak : 1.f);
        }
        return peak;
    }

    bool ringing() const {
        return strikeLevel >= .00004f || activePartials != 0;
    }
};

} // namespace opensampl_cathedral
