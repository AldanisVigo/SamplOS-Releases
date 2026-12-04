// SPDX-License-Identifier: MIT
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace room_keys {

class Voice {
public:
    void strike(int note, float sampleRate, float velocity, float brightness) noexcept {
        constexpr float tau = 6.28318530718f;
        constexpr std::array<float, 6> levels {{1.f, .48f, .32f, .19f, .13f, .08f}};
        const float hz = 440.f * std::exp2((note - 69.f) / 12.f);
        const float highKey = std::clamp((note - 36.f) / 60.f, 0.f, 1.f);
        for (std::size_t i = 0; i < modes.size(); ++i) {
            const float harmonic = float(i + 1);
            const float frequency = hz * harmonic * std::sqrt(1.f + .00016f * harmonic * harmonic);
            const float angle = tau * std::min(.49f, frequency / sampleRate);
            const float life = (2.4f - 1.7f * highKey) / (1.f + .17f * harmonic * harmonic);
            const float decay = std::exp(-1.f / (life * sampleRate));
            const float band = std::clamp((.48f * sampleRate - frequency) / (.09f * sampleRate), 0.f, 1.f);
            const float colour = std::pow(.45f + .30f * brightness + .25f * velocity, float(i));
            modes[i] = {0.f, .50f * levels[i] * colour * band, decay * std::cos(angle), decay * std::sin(angle)};
        }
    }

    float next() noexcept {
        float sum = 0.f;
        for (auto& mode : modes) {
            const float sine = mode.sine * mode.cosStep + mode.cosine * mode.sinStep;
            mode.cosine = mode.cosine * mode.cosStep - mode.sine * mode.sinStep;
            mode.sine = sine;
            sum += sine;
        }
        return sum;
    }

private:
    struct Mode { float sine = 0.f, cosine = 0.f, cosStep = 0.f, sinStep = 0.f; };
    std::array<Mode, 6> modes {};
};

} // namespace room_keys
