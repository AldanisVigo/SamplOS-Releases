// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace opensampl_wavetable {
constexpr size_t cycle = 256;
constexpr size_t frames = 5;
constexpr size_t maxUnison = 4;
constexpr std::array<int, 7> harmonics {{64, 32, 16, 8, 4, 2, 1}};

struct Bank {
    using Table = std::array<float, cycle + 1>;
    std::array<std::array<Table, frames>, harmonics.size()> levels {};
    Bank() {
        constexpr double tau = 6.283185307179586;
        for (size_t i = 0; i < cycle; ++i) {
            std::array<float, frames> sums {};
            size_t mip = harmonics.size();
            for (int h = 1; h <= harmonics.front(); ++h) {
                const float wave = float(std::sin(tau * h * double(i) / cycle));
                const float sign = h % 2 == 0 ? -1.f : 1.f;
                if (h == 1) sums[0] = wave;
                if (h % 2 != 0) sums[1] += (h % 4 == 1 ? 1.f : -1.f) * .80f * wave / (h*h);
                sums[2] += .58f * sign * wave / h;
                if (h % 2 != 0) sums[3] += .75f * wave / h;
                if (h == 1 || h == 3 || h == 5 || h == 8 || h == 13)
                    sums[4] += (h == 1 ? .36f : .22f) * wave;
                if (mip && h == harmonics[mip - 1]) {
                    --mip;
                    for (size_t frame = 0; frame < frames; ++frame) levels[mip][frame][i] = sums[frame];
                }
            }
        }
        for (auto& level : levels)
            for (auto& frame : level) frame[cycle] = frame[0];
    }
    float sample(size_t mip, float phase, float position) const {
        const float tablePosition = std::clamp(position, 0.f, 1.f) * float(frames - 1);
        const size_t a = std::min(size_t(tablePosition), frames - 2);
        const float morph = tablePosition - float(a);
        const float index = phase * float(cycle);
        const size_t i = std::min(size_t(index), cycle - 1);
        const float fraction = index - float(i);
        const auto sampleFrame = [&](size_t frame) {
            const auto& table = levels[mip][frame];
            return table[i] + (table[i + 1] - table[i]) * fraction;
        };
        const float first = sampleFrame(a);
        return first + (sampleFrame(a + 1) - first) * morph;
    }
};

inline const Bank& factoryBank() {
    static const Bank bank;
    return bank;
}
inline int unisonCount(float value) { return 1 + std::min(3, int(value * 4.f)); }

struct Oscillator {
    float position = 0.f, level = 0.f, unisonCents = 0.f;
    int unison = 1;
};
struct Patch {
    const Bank* bank = nullptr;
    std::array<Oscillator, 2> osc {};
    float sub = 0.f, noise = 0.f;
};
}
