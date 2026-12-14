// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <array>

namespace opensampl_sample_pad {
inline constexpr std::array<int, 6> repeatsPerBeat {{1, 2, 3, 4, 6, 8}};
inline float envelopeLevel(double seconds, float attack, float decay, float sustain) noexcept {
    decay = std::max(.001f, decay);
    if (seconds < attack) return float(seconds / attack);
    if (seconds < attack + decay) return 1.f - (1.f - sustain) * float((seconds - attack) / decay);
    return sustain;
}
// Smooth a live pad's discontinuous sample edge while retaining its envelope.
inline float liveOnsetGain(double seconds, float attack) noexcept {
    return attack > 0.f ? 1.f : std::min(1.f, float(seconds / .00035));
}
inline float releaseTail(double remainingSourceFrames, double step, double outputRate,
                         float release, bool loop) noexcept {
    if (loop || release <= 0.f) return 1.f;
    const double releaseSourceFrames = step * outputRate * release;
    if (remainingSourceFrames >= releaseSourceFrames) return 1.f;
    return std::max(0.f, float(remainingSourceFrames / releaseSourceFrames));
}
inline float fadeGain(double elapsed, double length, float in, float out) noexcept {
    if (length <= 0.) return 1.f;
    const float start = in > 0.f ? std::clamp(float(elapsed / (length * in)), 0.f, 1.f) : 1.f;
    const float end = out > 0.f ? std::clamp(float((length - elapsed) / (length * out)), 0.f, 1.f) : 1.f;
    return start * end;
}
}
