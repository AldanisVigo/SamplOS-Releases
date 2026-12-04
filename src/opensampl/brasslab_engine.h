// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/wavetable_synth.h"
#include <cstdint>

namespace opensampl_brasslab {
struct Patch {
    const opensampl_wavetable::Bank* bank = nullptr;
    float pressure = .72f, human = .65f, air = .24f;
    float attack = .026f, release = .075f, color = .45f;
};

inline float attackSeconds(float value) { return .006f + .20f * value * value; }
inline float releaseSeconds(float value) { return .025f + .65f * value * value; }

// BrassLab's pressure-shaped additive model with bounded partials and control-rate gestures.
class Voice {
public:
    static constexpr int maxPartials = 16;
    static constexpr int controlFrames = 32;

    void start(float frequency, float sampleRate, uint32_t seed) {
        hz = frequency;
        step = hz / sampleRate;
        random = seed | 1u;
        count = std::clamp(int(.39f / step), 1, maxPartials);
        for (int i = 0; i < count; ++i) {
            const float harmonic = float(i + 1);
            const float f = harmonic * hz;
            const auto bell = [f](float center, float width) {
                const float x = (f - center) / width;
                return std::exp(-.5f * x * x);
            };
            const float offset = .12f * harmonic + .24f * std::atan(f / 350.f);
            const float polarity = i % 2 == 0 ? 1.f : -1.f;
            shapes[i] = (.48f + bell(230.f, 150.f) + .48f * bell(510.f, 210.f)) *
                        (i == 0 ? 1.3f : 1.f);
            cosOffset[i] = std::cos(offset) * polarity;
            sinOffset[i] = std::sin(offset) * polarity;
            logHarmonic[i] = std::log(harmonic);
        }
    }

    float next(const Patch& patch, float sampleRate, float envelope) {
        if (framesUntilUpdate == 0) {
            framesUntilUpdate = controlFrames;
            update(patch, sampleRate, envelope);
        }
        --framesUntilUpdate;
        phase += increment;
        if (phase >= 1.f) phase -= 1.f;
        float quarter = phase + .25f;
        if (quarter >= 1.f) quarter -= 1.f;
        const float sine = patch.bank->sample(0, phase, 0.f);
        const float cosine = patch.bank->sample(0, quarter, 0.f);
        float sn = sine, cn = cosine, out = 0.f;
        for (int i = 0; i < count; ++i) {
            gain[i] += gainStep[i];
            out += gain[i] * (sn * cosOffset[i] + cn * sinOffset[i]);
            const float nextSin = sn * cosine + cn * sine;
            cn = cn * cosine - sn * sine;
            sn = nextSin;
        }
        if (patch.air > 0.f) {
            noiseLP += .10f * (noise() - noiseLP);
            noiseSlow += .008f * (noiseLP - noiseSlow);
            out += (noiseLP - noiseSlow) * (patch.air * .075f + tongue);
        }
        return out * (.42f + .58f * patch.pressure);
    }

private:
    float noise() {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return float(random >> 8) * (2.f / 16777216.f) - 1.f;
    }

    void update(const Patch& patch, float sampleRate, float envelope) {
        const float interval = float(controlFrames) / sampleRate;
        if (age >= nextGesture) {
            driftTarget = noise();
            breathTarget = noise();
            nextGesture = age + .07f + .12f * (noise() + 1.f);
        }
        drift += (driftTarget - drift) * (interval / .12f);
        breath += (breathTarget - breath) * (interval / .075f);
        const float driven = std::clamp(patch.pressure * (.35f + .65f * envelope) *
            (1.f + .12f * patch.human * breath), 0.f, 1.f);
        pressure += (driven - pressure) * (interval / .045f);
        const float vibrato = std::clamp((age - .18f) * 2.8f, 0.f, 1.f);
        const float cents = -(9.f + 9.f * patch.human) * std::exp(-age / .055f) +
            patch.human * (9.f * drift + vibrato * (3.5f + 2.f * breath) * std::sin(vibratoPhase));
        vibratoPhase += 6.2831853f * (4.7f + .5f * patch.human * drift) * interval;
        if (vibratoPhase >= 6.2831853f) vibratoPhase -= 6.2831853f;
        increment = std::min(.49f, step * std::exp2(cents / 1200.f));
        tongue = patch.air * .035f * std::exp(-age / .045f);
        const float corner = 300.f + 1050.f * pressure + 760.f * patch.color;
        const float tilt = 1.74f - .60f * pressure - .36f * patch.color;
        for (int i = 0; i < count; ++i) {
            const float ratio = (i + 1) * hz / corner;
            const float roll = 1.f / (1.f + ratio * ratio * ratio);
            const float target = shapes[i] * roll * std::exp(-logHarmonic[i] * tilt);
            gainStep[i] = (target - gain[i]) / controlFrames;
        }
        age += interval;
    }

    float hz = 0.f, step = 0.f, increment = 0.f, phase = 0.f, age = 0.f;
    float nextGesture = 0.f, drift = 0.f, driftTarget = 0.f, breath = 0.f, breathTarget = 0.f;
    float vibratoPhase = 0.f, pressure = 0.f, noiseLP = 0.f, noiseSlow = 0.f, tongue = 0.f;
    uint32_t random = 1u;
    int count = 0, framesUntilUpdate = 0;
    std::array<float, maxPartials> shapes {}, cosOffset {}, sinOffset {}, logHarmonic {}, gain {}, gainStep {};
};
}
