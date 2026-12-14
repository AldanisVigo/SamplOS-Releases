// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace opensampl_fx {
// Canonical Pad Mixer delay/reverb algorithm. State is owned by each pad or track.
// Storage must be a power of two; no allocation occurs in the audio callback.
template<class State>
inline void processTimeFx(bool delay, float& l, float& r, State& st,
                          float sampleRate, float amount, float extra0,
                          float extra1, float extra2) noexcept {
    static_assert(State::length > 0 && (State::length & (State::length - 1)) == 0,
                  "Time FX buffer length must be a power of two");
    constexpr unsigned mask = State::length - 1;
    const unsigned at = st.cursor;
    const auto readHistory = [&](const auto& ring, unsigned offset) {
        // Wrap the read index. Clamp the requested delay so a stereo offset
        // near the maximum delay cannot turn into a short echo.
        const unsigned distance = std::clamp(offset, 1u, State::length);
        return distance <= st.timeHistory ? ring[(at - distance) & mask] : 0.f;
    };
    float wetL = 0.f, wetR = 0.f;
    if (delay) {
        const unsigned samples = unsigned((0.020f + amount * 0.320f) * sampleRate);
        const unsigned distance = std::min(samples, mask);
        const unsigned offset = unsigned(extra1 * 0.018f * sampleRate);
        wetL = readHistory(st.left, distance);
        wetR = readHistory(st.right, distance + offset);
        const float feedback = 0.05f + 0.88f * extra0;
        const float lp = 0.015f + extra2 * 0.9f;
        st.lowL += lp * (wetL - st.lowL);
        st.lowR += lp * (wetR - st.lowR);
        st.left[at] = std::clamp(l + st.lowL * feedback, -2.f, 2.f);
        st.right[at] = std::clamp(r + st.lowR * feedback, -2.f, 2.f);
    } else {
        const unsigned a = unsigned(0.037f * sampleRate);
        const unsigned b = unsigned(0.071f * sampleRate);
        const unsigned c = unsigned(0.113f * sampleRate);
        const unsigned pre = unsigned(extra0 * 0.100f * sampleRate);
        wetL = (readHistory(st.left, a + pre) + readHistory(st.right, b + pre)*0.65f +
                readHistory(st.left, c + pre)*0.5f)*0.46f;
        wetR = (readHistory(st.right, a + pre) + readHistory(st.left, b + pre)*0.65f +
                readHistory(st.right, c + pre)*0.5f)*0.46f;
        const float lp = 0.02f + (1.f-extra1)*0.9f;
        st.lowL += lp * (wetL - st.lowL);
        st.lowR += lp * (wetR - st.lowR);
        wetL = st.lowL; wetR = st.lowR;
        const float mid = (wetL + wetR)*0.5f;
        const float side = (wetL - wetR)*0.5f*extra2*2.f;
        wetL = mid + side; wetR = mid - side;
        const float decay = 0.35f + 0.60f*amount;
        st.left[at] = std::clamp(l*0.6f + wetL*decay, -2.f, 2.f);
        st.right[at] = std::clamp(r*0.6f + wetR*decay, -2.f, 2.f);
    }
    st.cursor = (at+1)&mask;
    if (st.timeHistory < State::length) ++st.timeHistory;
    l=wetL; r=wetR;
}
} // namespace opensampl_fx
