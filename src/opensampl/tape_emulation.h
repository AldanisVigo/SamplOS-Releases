// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace opensampl_fx {

inline constexpr std::array<float, 3> tapeSpeeds {{7.5f, 15.f, 30.f}};
inline constexpr float tapeDefaultDrive = .32f;
inline int tapeSpeedIndex(float speed) noexcept {
    return std::clamp(int(speed * float(tapeSpeeds.size())), 0, int(tapeSpeeds.size()) - 1);
}
inline float tapeOutputDb(float value) noexcept { return (value - .5f) * 24.f; }

class TapeEmulation {
public:
    void reset() noexcept {
        position = 0;
        history = 0;
        frames = 0;
        shownFrames.store(0, std::memory_order_relaxed);
        slow = {};
        fast = {};
        tone = {};
        head = {};
        headDc = {};
        noisePrevious = 0.f;
        impulse = 0.f;
        crackleLow = 0.f;
        controlsReady = false;
    }

    template<size_t N>
    void configure(float rate, float drive, const std::array<float, N>& controls) noexcept {
        static_assert(N >= 7);
        const int speed = tapeSpeedIndex(controls[5]);
        const float scale = tapeSpeeds[size_t(speed)] / 15.f;
        const float pre = 1.f + 3.4f * drive;
        nominalDelay = std::clamp(rate * .0048f, 8.f, 1100.f);
        const float wow = controls[0] * controls[0];
        const float flutter = controls[1] * controls[1];
        target = {pre, 1.f / std::sqrt(pre),
                  nominalDelay * (.69f - .12f * float(speed)) * wow,
                  nominalDelay * .105f * flutter,
                  pole((3300.f + controls[4] * controls[4] * (7500.f + 2900.f * float(speed))), rate),
                  std::exp2(tapeOutputDb(controls[6]) / 6.0206f),
                  controls[3] * controls[3] * .015f,
                  controls[2] * controls[2] * .14f};
        smoothing = pole(17.f, rate);
        lowPole = pole(80.f + 35.f * scale, rate);
        dcPole = pole(37.f, rate);
        bump = .22f / (1.f + scale * .5f);
        slow.setRate(.48f * std::sqrt(scale), rate);
        fast.setRate(8.5f * std::sqrt(scale), rate);
        cracklePole = pole(5800.f, rate);
        crackleDecay = std::exp(-1.f / (.0014f * rate));
        crackleThreshold = uint32_t(std::min(.1, double(controls[2]) * double(controls[2]) * 46.0 /
                                               double(rate)) * 4294967295.0);
        if (!controlsReady) {
            current = target;
            controlsReady = true;
        }
    }

    // Use the insert slot's existing delay buffers. No heap allocation or buffer
    // clear is needed when engaging Tape, and stale samples are never read.
    template<class DelayState>
    void process(float& left, float& right, float mix, DelayState& delay) noexcept {
        static_assert(DelayState::length >= ringSize);
        for (size_t i = 0; i < current.size(); ++i) current[i] += smoothing * (target[i] - current[i]);
        delay.left[position] = left;
        delay.right[position] = right;
        const float drift = current[2] * slow.sine;
        const float flutter = current[3] * fast.sine;
        const float leftDelay = nominalDelay + drift + flutter;
        const float rightDelay = nominalDelay + drift + current[3] * (.94f * fast.sine + .34f * fast.cosine);
        const unsigned dryDelay = unsigned(nominalDelay + .5f);
        const unsigned dryAt = (position - dryDelay) & ringMask;
        const unsigned longestTap = unsigned(std::max(leftDelay, rightDelay)) + 2;
        if (mix > 0.f && history >= longestTap) {
            const float dryL = delay.left[dryAt];
            const float dryR = delay.right[dryAt];
            const float wetL = color(0, read(delay.left, leftDelay));
            const float wetR = color(1, read(delay.right, rightDelay));
            const float noise = tapeNoise();
            const float outL = dryL + mix * (current[5] * (wetL + noise) - dryL);
            const float outR = dryR + mix * (current[5] * (wetR + noise * .91f) - dryR);
            // Fade into the delayed path after it has enough fresh samples.
            if (history < longestTap + 128) {
                const float fade = float(history - longestTap) * (1.f / 128.f);
                left += fade * (outL - left);
                right += fade * (outR - right);
            } else {
                left = outL;
                right = outR;
            }
        }
        position = (position + 1) & ringMask;
        if (history < ringSize) ++history;
        slow.advance();
        fast.advance();
        ++frames;
        if ((frames & 127u) == 0) shownFrames.store(frames, std::memory_order_relaxed);
        if ((frames & 4095u) == 0) {
            slow.normalize();
            fast.normalize();
        }
    }

    uint32_t reelFrames() const noexcept { return shownFrames.load(std::memory_order_relaxed); }

private:
    static constexpr unsigned ringSize = 2048;
    static constexpr unsigned ringMask = ringSize - 1;
    static constexpr float tau = 6.283185307f;

    struct Oscillator {
        float sine = 0.f, cosine = 1.f, stepSin = 0.f, stepCos = 1.f;
        void setRate(float hz, float rate) noexcept {
            stepSin = std::sin(tau * hz / rate);
            stepCos = std::cos(tau * hz / rate);
        }
        void advance() noexcept {
            const float next = sine * stepCos + cosine * stepSin;
            cosine = cosine * stepCos - sine * stepSin;
            sine = next;
        }
        void normalize() noexcept {
            const float scale = 1.f / std::sqrt(sine * sine + cosine * cosine);
            sine *= scale;
            cosine *= scale;
        }
    };

    static float pole(float hz, float rate) noexcept {
        return 1.f - std::exp(-tau * std::min(hz, rate * .45f) / rate);
    }

    template<class Samples>
    float read(const Samples& buffer, float samplesBack) const noexcept {
        const unsigned whole = unsigned(samplesBack);
        const float t = samplesBack - float(whole);
        const unsigned center = position - whole;
        const float p0 = buffer[(center + 1) & ringMask];
        const float p1 = buffer[center & ringMask];
        const float p2 = buffer[(center - 1) & ringMask];
        const float p3 = buffer[(center - 2) & ringMask];
        const float slope = .5f * (p2 - p0);
        const float quadratic = p0 - 2.5f * p1 + 2.f * p2 - .5f * p3;
        const float cubic = .5f * (p3 - p0) + 1.5f * (p1 - p2);
        return p1 + t * (slope + t * (quadratic + t * cubic));
    }

    float color(size_t channel, float input) noexcept {
        head[channel] += lowPole * (input - head[channel]);
        headDc[channel] += dcPole * (head[channel] - headDc[channel]);
        const float biased = input + bump * (head[channel] - headDc[channel]);
        const float x = std::clamp(biased * current[0], -1.f, 1.f);
        const float magnetized = (x - x * x * x * (1.f / 3.f)) * current[1];
        tone[channel] += current[4] * (magnetized - tone[channel]);
        return tone[channel];
    }

    uint32_t noiseBits() noexcept {
        random ^= random << 13;
        random ^= random >> 17;
        random ^= random << 5;
        return random;
    }

    float tapeNoise() noexcept {
        float hiss = 0.f;
        if (current[6] > 1.e-6f) {
            const float white = float(noiseBits() >> 8) * (1.f / 8388608.f) - 1.f;
            hiss = (white - .82f * noisePrevious) * current[6];
            noisePrevious = white;
        }
        if (crackleThreshold && noiseBits() < crackleThreshold)
            impulse += (float(noiseBits() >> 8) * (1.f / 8388608.f) - 1.f) * current[7];
        crackleLow += cracklePole * (impulse - crackleLow);
        impulse *= crackleDecay;
        // Avoid spending cycles on denormals while a click fades to silence.
        if (std::abs(impulse) < 1.e-9f) impulse = 0.f;
        if (std::abs(crackleLow) < 1.e-9f) crackleLow = 0.f;
        return hiss + crackleLow;
    }

    Oscillator slow, fast;
    std::array<float, 8> current {}, target {};
    std::array<float, 2> tone {}, head {}, headDc {};
    unsigned position = 0, history = 0;
    uint32_t frames = 0, crackleThreshold = 0, random = 0x5fac3941u;
    std::atomic<uint32_t> shownFrames {0};
    float nominalDelay = 0.f, smoothing = 0.f, lowPole = 0.f, dcPole = 0.f, bump = 0.f;
    float noisePrevious = 0.f, impulse = 0.f, crackleLow = 0.f, cracklePole = 0.f, crackleDecay = 0.f;
    bool controlsReady = false;
};

} // namespace opensampl_fx
