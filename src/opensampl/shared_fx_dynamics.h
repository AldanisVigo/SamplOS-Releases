// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>

namespace opensampl_fx {
// Stereo-linked gate and de-esser kernels; state belongs to the owning insert.
struct GateState { float envelope = 0.f; };
struct DeEsserState { float lowL = 0.f, lowR = 0.f; };
inline void processGate(float& l, float& r, GateState& state, float amount) noexcept {
    const float threshold = 0.005f + std::clamp(amount, 0.f, 1.f) * 0.12f;
    const float peak = std::max(std::abs(l), std::abs(r));
    state.envelope += (peak > state.envelope ? 0.025f : 0.0005f) * (peak - state.envelope);
    const float gain = std::clamp((state.envelope - threshold * 0.5f) / (threshold * 0.5f), 0.f, 1.f);
    l *= gain; r *= gain;
}
inline float deEsserFrequency(float value) noexcept {
    return 4500.f * std::exp2((std::clamp(value, 0.f, 1.f) - .5f) * 2.f);
}
inline float deEsserCoefficient(float rate, float frequency = 4500.f) noexcept {
    return 1.f - std::exp(-6.2831853f * std::min(frequency, rate * .45f) / std::max(rate, 1.f));
}

inline void processDeEsserWithCoefficient(float& l, float& r, DeEsserState& state,
                                          float coeff, float amount) noexcept {
    state.lowL += coeff * (l - state.lowL);
    state.lowR += coeff * (r - state.lowR);
    const float hf = std::max(std::abs(l - state.lowL), std::abs(r - state.lowR));
    const float threshold = 0.22f - std::clamp(amount, 0.f, 1.f) * 0.19f;
    const float reduction = hf > threshold ? std::clamp(threshold / hf, 0.25f, 1.f) : 1.f;
    l *= reduction; r *= reduction;
}
inline void processDeEsser(float& l, float& r, DeEsserState& state,
                           float sampleRate, float amount) noexcept {
    processDeEsserWithCoefficient(l, r, state, deEsserCoefficient(sampleRate), amount);
}
} // namespace opensampl_fx
