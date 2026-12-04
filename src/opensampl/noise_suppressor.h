// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace opensampl_fx {

// Three complementary bands estimate and reduce steady background sound.
// The filters and gain smoothing run in place without buffering the audio.
class NoiseSuppressor {
public:
    void reset() noexcept {
        channels = {};
        power = {};
        floor.fill(.00006f);
        gain.fill(1.f);
        target.fill(1.f);
        frames = 0;
        meter.store(0.f, std::memory_order_relaxed);
    }

    void configure(float rate, float amount) noexcept {
        depth = std::clamp(amount, 0.f, 1.f);
        const auto coefficient = [rate](float hz) { return 1.f - std::exp(-6.2831853f * hz / rate); };
        lowCut = coefficient(280.f);
        highCut = coefficient(3200.f);
        openSpeed = 1.f - std::exp(-1.f / (.004f * rate));
        closeSpeed = 1.f - std::exp(-1.f / (.045f * rate));
    }

    void process(float& left, float& right) noexcept {
        if (depth <= 0.f) {
            meter.store(0.f, std::memory_order_relaxed);
            return;
        }
        const auto l = split(left, channels[0]);
        const auto r = split(right, channels[1]);
        left = right = 0.f;
        for (size_t i = 0; i < gain.size(); ++i) {
            power[i] += .5f * (l[i] * l[i] + r[i] * r[i]);
            gain[i] += (target[i] > gain[i] ? openSpeed : closeSpeed) * (target[i] - gain[i]);
            left += l[i] * gain[i];
            right += r[i] * gain[i];
        }
        if (++frames != window) return;
        frames = 0;
        float inputPower = 0.f, outputPower = 0.f;
        for (size_t i = 0; i < gain.size(); ++i) {
            const float level = power[i] / window;
            power[i] = 0.f;
            // Track quieter intervals faster. Clear voiced peaks cannot
            // pull the estimate up and get learned as background.
            if (level < floor[i] * 6.f)
                floor[i] += (level < floor[i] ? .009f : .0008f) * (level - floor[i]);
            floor[i] = std::max(floor[i], 1.e-9f);
            const float speech = std::clamp((level / floor[i] - 1.25f) / 5.f, 0.f, 1.f);
            target[i] = 1.f - .94f * depth * (1.f - speech * speech * (3.f - 2.f * speech));
            inputPower += level;
            outputPower += level * gain[i] * gain[i];
        }
        meter.store(inputPower > 1.e-9f ? std::sqrt(outputPower / inputPower) : 1.f,
                    std::memory_order_relaxed);
    }

    float gainRatio() const noexcept { return meter.load(std::memory_order_relaxed); }

private:
    struct Crossover { float low = 0.f, belowHigh = 0.f; };

    std::array<float, 3> split(float value, Crossover& state) const noexcept {
        state.low += lowCut * (value - state.low);
        state.belowHigh += highCut * (value - state.belowHigh);
        return {state.low, state.belowHigh - state.low, value - state.belowHigh};
    }

    static constexpr unsigned window = 64;
    std::array<Crossover, 2> channels {};
    std::array<float, 3> power {}, floor {}, gain {}, target {};
    std::atomic<float> meter {0.f};
    float depth = 0.f, lowCut = 0.f, highCut = 0.f, openSpeed = 0.f, closeSpeed = 0.f;
    unsigned frames = 0;
};
}
