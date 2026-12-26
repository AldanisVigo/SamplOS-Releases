// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/flexer_patterns.h"
#include <algorithm>
#include <cmath>

namespace opensampl_flexer {

namespace {
constexpr float flexerPlatter[16][16] = {
    { 1.4f, 1.2f,-1.1f,-1.3f, 1.2f, 0.6f,-0.7f,-1.4f, 1.5f, 1.0f,-1.0f,-1.2f, 0.8f, 1.4f,-0.9f,-1.4f },
    { 1.7f, 0.7f,-1.8f,-0.4f, 1.9f, 0.3f,-1.7f,-0.8f, 1.4f,-1.3f, 0.5f,-1.9f, 1.8f,-0.7f, 1.5f,-1.5f },
    { 1.6f,-1.4f, 1.7f,-1.6f, 1.2f,-1.1f, 1.8f,-1.9f, 1.5f,-1.2f, 1.8f,-1.5f, 1.0f,-0.8f, 1.6f,-1.7f },
    { 1.8f,-1.5f, 1.4f,-1.8f, 1.8f,-1.2f, 1.7f,-1.5f, 1.6f,-1.8f, 1.8f,-1.5f, 1.5f,-1.3f, 1.8f,-1.6f },
    { 1.3f, 1.2f,-1.4f,-1.1f, 1.5f, 0.8f,-1.6f,-0.6f, 1.4f, 1.2f,-1.5f,-0.9f, 1.7f,-1.5f, 1.1f,-1.3f },
    { 1.5f,-1.5f, 1.7f,-1.6f, 1.6f,-1.5f, 1.4f,-1.4f, 1.9f,-1.7f, 1.6f,-1.8f, 1.7f,-1.6f, 1.5f,-1.4f },
    { 1.8f, 0.4f,-0.6f,-1.7f, 1.8f, 0.3f,-0.7f,-1.6f, 1.5f, 0.2f,-0.9f,-1.5f, 1.8f,-0.4f,-1.0f,-1.4f },
    { 1.6f,-1.4f, 1.7f,-1.7f, 0.6f,-0.8f, 1.9f,-1.5f, 1.7f,-1.9f, 1.5f,-1.4f, 1.8f,-1.6f, 0.4f,-0.6f },
    { 1.7f, 1.4f,-0.8f,-1.8f, 1.6f, 0.2f,-1.5f,-0.8f, 1.9f, 0.5f,-1.9f,-0.4f, 1.4f,-1.6f, 1.8f,-1.5f },
    { 2.0f,-2.0f, 2.1f,-2.2f, 1.8f,-1.9f, 2.0f,-2.1f, 2.1f,-2.2f, 1.9f,-2.0f, 2.2f,-2.1f, 1.8f,-1.9f },
    {-1.6f, 1.6f,-1.4f, 1.9f,-1.8f, 1.5f,-1.6f, 1.8f,-1.3f, 1.8f,-1.7f, 1.6f,-1.9f, 1.4f,-1.5f, 1.7f },
    { 1.6f,-1.8f, 1.7f,-1.7f, 1.4f,-1.5f, 1.8f,-1.7f, 1.9f,-1.6f, 1.6f,-1.8f, 1.7f,-1.4f, 1.9f,-1.7f },
    { 1.4f, 0.8f,-1.6f,-0.7f, 1.5f,-1.4f, 0.8f,-1.0f, 1.8f, 0.7f,-1.5f,-0.9f, 1.6f,-1.7f, 0.6f,-1.3f },
    { 1.8f,-1.7f, 1.6f,-1.8f, 1.9f,-1.5f, 1.7f,-1.6f, 1.5f,-1.8f, 1.8f,-1.7f, 1.6f,-1.5f, 1.9f,-1.8f },
    { 1.7f,-1.5f, 1.8f,-1.6f, 2.0f,-1.9f, 1.3f,-1.2f, 1.7f, 0.4f,-1.8f,-0.7f, 1.8f,-1.9f, 2.0f,-1.7f },
    { 1.5f,-1.5f, 1.8f,-1.7f, 0.7f,-1.2f, 1.9f,-1.8f, 1.7f,-1.6f, 2.0f,-1.9f, 0.4f,-0.8f, 1.8f,-1.7f }
};
constexpr unsigned short flexerFaderMasks[16] = {
    0xffff, 0xf7df, 0xeeee, 0xaaaa, 0xe6ce, 0xb6db, 0xffef, 0x5b6d,
    0xf3b7, 0xfefe, 0xd6b5, 0xadaa, 0xf7bd, 0x6db6, 0xe5da, 0xb6ed
};

} // namespace

PatternBank flexerPatterns;

PatternBank::PatternBank() {
    for (int bank = 0; bank < 4; ++bank)
        for (int pad = 0; pad < 16; ++pad) {
            auto& slot = slots[size_t(bank * 16 + pad)];
            for (int i = 0; i < 16; ++i)
                slot.platter[size_t(i)].store(flexerPlatter[pad][i]);
            slot.fader.store(flexerFaderMasks[pad]);
            slot.populated.store(true);
        }
}
void PatternBank::copy(int source, int destination) {
    auto& from = slots[size_t(source)];
    auto& to = slots[size_t(destination)];
    // Hide destination during update; publish it only after all values are copied.
    to.populated.store(false, std::memory_order_release);
    for (int i = 0; i < 16; ++i)
        to.platter[size_t(i)].store(from.platter[size_t(i)].load());
    to.fader.store(from.fader.load());
    to.populated.store(from.populated.load(), std::memory_order_release);
}
// Continuous, eased platter velocity between authored gesture targets.
// Cubic Hermite with zero endpoint derivatives gives non-linear, human-like
// acceleration/deceleration without discontinuous changes in velocity.
float PatternBank::platterAt(int pad, float position) const noexcept {
    const float wrapped = position - 16.f * std::floor(position / 16.f);
    const int step = std::min(15, int(wrapped));
    const float t = wrapped - float(step);
    const float ease = t * t * (3.f - 2.f * t);
    if (pad < 0 || pad >= 128 || !slots[size_t(pad)].populated.load()) return 0.f;
    const auto& slot = slots[size_t(pad)];
    const float a = slot.platter[size_t(step)].load();
    const float b = slot.platter[size_t((step+1)&15)].load();
    return a + (b - a) * ease;
}
// Smooth crossfader cuts, but keep sharp musical articulations.
float PatternBank::faderAt(int pad, float position) const noexcept {
    const float wrapped = position - 16.f * std::floor(position / 16.f);
    const int step = std::min(15, int(wrapped));
    const float t = wrapped - float(step);
    if (pad < 0 || pad >= 128 || !slots[size_t(pad)].populated.load()) return 0.f;
    const unsigned mask = slots[size_t(pad)].fader.load();
    const float a = (mask & (1u << unsigned(step))) ? 1.f : 0.f;
    const float b = (mask & (1u << unsigned((step+1)&15))) ? 1.f : 0.f;
    const float edge = std::clamp((t - 0.88f) / 0.12f, 0.f, 1.f);
    const float eased = edge * edge * (3.f - 2.f * edge);
    return a + (b-a)*eased;
}

Pattern PatternBank::snapshot(size_t index) const {
    const auto& slot = slots[index];
    Pattern pattern;
    pattern.populated = slot.populated.load();
    pattern.fader = slot.fader.load();
    for (size_t i = 0; i < pattern.platter.size(); ++i)
        pattern.platter[i] = slot.platter[i].load();
    return pattern;
}

void PatternBank::replace(size_t index, const Pattern& pattern) {
    auto& slot = slots[index];
    slot.populated.store(false, std::memory_order_release);
    slot.fader.store(pattern.fader);
    for (size_t i = 0; i < pattern.platter.size(); ++i)
        slot.platter[i].store(pattern.platter[i]);
    slot.populated.store(pattern.populated, std::memory_order_release);
}

} // namespace opensampl_flexer
