// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/knob_fx.h"
#include "opensampl/shared_fx_limiter.h"

namespace opensampl_knob_fx {
namespace {
constexpr unsigned mask = StereoState::length - 1;

int insertType(int effect) noexcept {
    switch (effect) {
        case Chorus: return opensampl_fx::arrangerChorusEffect;
        case Phaser: return opensampl_fx::arrangerPhaserEffect;
        case Flanger: return opensampl_fx::arrangerFlangerEffect;
        case Tremolo: return opensampl_fx::arrangerTremoloEffect;
        case Transient: return opensampl_fx::arrangerTransientEffect;
        case Tape: return opensampl_fx::arrangerTapeEffect;
        default: return 0;
    }
}

float triangle(float x) noexcept {
    if (x >= 1.f) x -= 1.f;
    return 1.f - 4.f * std::abs(x - .5f);
}

float tap(const std::array<float, StereoState::length>& ring, const StereoState& s,
          float delay) noexcept {
    delay = std::clamp(delay, 1.f, float(mask - 1));
    const auto offset = unsigned(delay);
    if (s.age < offset) return 0.f;
    const auto index = (unsigned(s.cursor) - offset) & mask;
    const float older = s.age > offset ? ring[(index - 1) & mask] : 0.f;
    return ring[index] + (older - ring[index]) * (delay - float(offset));
}

void writeStereo(StereoState& s, float l, float r) noexcept {
    s.left[s.cursor] = std::clamp(l, -4.f, 4.f);
    s.right[s.cursor] = std::clamp(r, -4.f, 4.f);
    s.cursor = (s.cursor + 1) & mask;
    if (s.age < StereoState::length) ++s.age;
}

float cabinet(float x, StereoState& s, size_t ch, float blend) noexcept {
    // Short original cabinet responses. Auto IR morphs between the two
    // responses with input level, so the response follows the performance.
    constexpr std::array<float, 8> open {{.40f,.34f,.23f,.08f,-.10f,-.09f,.04f,.02f}};
    constexpr std::array<float, 8> closed {{.22f,.33f,.36f,.30f,.18f,.05f,-.17f,-.12f}};
    auto& ring = s.ir[ch];
    ring[s.sample & 7u] = x;
    float l = 0.f, r = 0.f;
    for (unsigned i = 0; i < ring.size(); ++i) {
        const float z = ring[(s.sample - i) & 7u];
        l += z * open[i];
        r += z * closed[i];
    }
    return l + (r - l) * blend;
}

bool isAmbience(int effect) noexcept {
    return effect == Delay || effect == TapeDelay || effect == PingPongDelay ||
           effect == Reverb || effect == RoomReverb || effect == PlateReverb;
}

float saturate(float x) noexcept { return x / (1.f + std::abs(x)); }
}

bool hasTail(int effect) noexcept {
    return isAmbience(effect) || effect == Ensemble ||
        effect == MultiChorus || effect == Chorus || effect == Flanger || effect == Tape;
}

void process(Setting setting, StereoState& s, float& l, float& r, int rate, float bpm) noexcept {
    if (setting.effect >= Count) return;
    const int route = setting.target * Count + int(setting.effect);
    if (s.route != route) {
        s.route = route;
        s.amount = s.phase = s.envelope = s.fast = 0.f;
        s.gain = 1.f;
        s.cursor = s.age = s.sample = 0;
        s.low = {l, r};
        s.held = {};
        s.ir = {};
        s.gate = {};
        s.advancedType = insertType(setting.effect);
        s.advanced.configure(0, float(rate), bpm, 0.f, {});
        if (s.advancedType) {
            auto controls = opensampl_fx::defaultAdvancedControls(s.advancedType);
            if (setting.effect == Tape) controls = {.35f,.30f,.12f,0.f,.68f,.5f,.5f};
            s.advanced.configure(s.advancedType, float(rate), bpm,
                setting.effect == Transient ? .78f : .58f, controls);
        }
    }
    s.amount += (setting.amount / 127.f - s.amount) * (200.f / rate);
    const float wet = s.amount;
    if (wet < .0001f) return;
    const float dryL = l, dryR = r;
    const auto advance = [&](float hz) {
        s.phase += hz / rate;
        if (s.phase >= 1.f) s.phase -= 1.f;
    };
    if (s.advancedType) {
        if (setting.effect == Tape) {
            s.advanced.process(l, r, s, wet);
            return;
        }
        s.advanced.process(l, r, s);
    } else switch (setting.effect) {
        case LowPass:
        case HighPass: {
            const float shape = setting.effect == LowPass ? 1.f - wet : wet;
            const float coeff = std::min(1.f, (90.f + 42000.f * shape * shape * shape) / rate);
            s.low[0] += coeff * (l - s.low[0]);
            s.low[1] += coeff * (r - s.low[1]);
            l = setting.effect == LowPass ? s.low[0] : l - s.low[0];
            r = setting.effect == LowPass ? s.low[1] : r - s.low[1];
            break;
        }
        case Drive:
            l = saturate(l * (1.f + 7.f * wet));
            r = saturate(r * (1.f + 7.f * wet));
            break;
        case Crush: {
            const float resolution = 8.f + 504.f * (1.f - wet) * (1.f - wet);
            l = std::round(l * resolution) / resolution;
            r = std::round(r * resolution) / resolution;
            break;
        }
        case Delay:
        case PingPongDelay:
        case TapeDelay: {
            const bool tape = setting.effect == TapeDelay;
            const bool pingPong = setting.effect == PingPongDelay;
            const float frames = std::min(float(mask) - 32.f, rate * (tape ? 40.f : 30.f) / bpm);
            const float wobble = tape ? 15.f * triangle(s.phase) : 0.f;
            l = tap(s.left, s, frames + wobble);
            r = tap(s.right, s, frames * .83f - wobble);
            s.low[0] += (tape ? .12f : .35f) * (l - s.low[0]);
            s.low[1] += (tape ? .12f : .35f) * (r - s.low[1]);
            const float regen = .28f + .29f * wet;
            const float feedL = tape ? saturate(s.low[1]) : s.low[1];
            const float feedR = tape ? saturate(s.low[0]) : s.low[0];
            const float sendL = pingPong ? (dryL + dryR) * .5f : dryL;
            const float sendR = pingPong ? 0.f : dryR;
            writeStereo(s, sendL + regen * feedL, sendR + regen * feedR);
            if (tape) advance(.62f);
            break;
        }
        case Reverb:
        case RoomReverb:
        case PlateReverb: {
            const bool room = setting.effect == RoomReverb;
            const bool plate = setting.effect == PlateReverb;
            const float length = rate * (room ? .47f : plate ? .78f : 1.f);
            l = .36f * tap(s.left, s, length * .0297f) + .28f * tap(s.right, s, length * .0437f) +
                .2f * tap(s.left, s, length * .0719f);
            r = .36f * tap(s.right, s, length * .0371f) + .28f * tap(s.left, s, length * .0533f) +
                .2f * tap(s.right, s, length * .0839f);
            const float tone = room ? .11f : plate ? .31f : .19f;
            s.low[0] += tone * (l - s.low[0]);
            s.low[1] += tone * (r - s.low[1]);
            const float feedback = room ? .42f : plate ? .76f : .60f;
            writeStereo(s, dryL + feedback * s.low[1], dryR + feedback * s.low[0]);
            break;
        }
        case Ensemble:
        case MultiChorus: {
            const int voices = setting.effect == Ensemble ? 3 : 5;
            l = r = 0.f;
            for (int i = 0; i < voices; ++i) {
                const float phase = s.phase + float(i) / voices;
                const float base = .010f + .004f * i;
                l += tap(s.left, s, rate * (base + .0035f * triangle(phase)));
                r += tap(s.right, s, rate * (base - .0035f * triangle(phase)));
            }
            l /= voices;
            r /= voices;
            writeStereo(s, dryL, dryR);
            advance(setting.effect == Ensemble ? .37f : .67f);
            break;
        }
        case BusComp: {
            const float peak = std::max(std::abs(l), std::abs(r));
            s.envelope += (peak - s.envelope) * (peak > s.envelope ? .0028f : .00018f);
            if ((s.sample & 15u) == 0)
                s.fast = (opensampl_fx::compressorGain(s.envelope, -12.f - 18.f * wet, 4.f, 4.f, 1.f).gain - s.gain) / 16.f;
            s.gain += s.fast;
            l *= s.gain;
            r *= s.gain;
            break;
        }
        case Limiter:
            opensampl_fx::processLimiter(l, r, s.envelope, .94f - .45f * wet, 1.f, .00045f);
            break;
        case Gate:
            opensampl_fx::processGate(l, r, s.gate, wet);
            break;
        case Pumper: {
            const float rise = std::min(1.f, s.phase * 1.4f);
            l *= rise * rise;
            r *= rise * rise;
            advance(bpm / 60.f);
            break;
        }
        case SoftClip:
            l = saturate(l * 1.8f) / 1.15f;
            r = saturate(r * 1.8f) / 1.15f;
            break;
        case Amp:
        case AutoIR: {
            const bool amp = setting.effect == Amp;
            const float level = std::max(std::abs(l), std::abs(r));
            s.envelope += .004f * (level - s.envelope);
            const float blend = amp ? .85f : std::min(1.f, s.envelope * 2.5f);
            l = cabinet(amp ? saturate(l * (2.f + wet * 5.f)) : l, s, 0, blend);
            r = cabinet(amp ? saturate(r * (2.f + wet * 5.f)) : r, s, 1, blend);
            break;
        }
        case ChewedDrive:
            l = std::round(saturate(l * 6.f + .07f) * 48.f) / 48.f - .0625f;
            r = std::round(saturate(r * 6.f + .07f) * 48.f) / 48.f - .0625f;
            break;
        case Vinyl: {
            s.random = s.random * 1664525u + 1013904223u;
            const float dust = (float(s.random >> 16) / 65535.f - .5f) * .003f;
            const float pop = (s.random & 16383u) < 3u ? .014f : 0.f;
            s.fast = std::max(pop, s.fast * .92f);
            s.low[0] += .54f * (l - s.low[0]);
            s.low[1] += .54f * (r - s.low[1]);
            l = s.low[0] + dust + s.fast;
            r = s.low[1] + dust - s.fast * .7f;
            break;
        }
        case MPC3000: case MPC60: case SP1200: case SP1200Ring: {
            const bool mpc3k = setting.effect == MPC3000;
            const bool mpc60 = setting.effect == MPC60;
            const float clock = mpc3k ? 44100.f : mpc60 ? 40000.f : 26040.f;
            const float scale = mpc3k ? 32767.f : mpc60 ? 2047.f : 1023.f;
            s.phase += clock / rate;
            if (s.phase >= 1.f || s.sample == 0) {
                if (s.phase >= 1.f) s.phase -= 1.f;
                s.held = {std::round(l * scale) / scale, std::round(r * scale) / scale};
            }
            const float coeff = mpc3k ? .82f : mpc60 ? .64f : .38f;
            s.low[0] += coeff * (s.held[0] - s.low[0]);
            s.low[1] += coeff * (s.held[1] - s.low[1]);
            const float ring = setting.effect == SP1200Ring ?
                .78f + .22f * triangle(float(s.sample % 71u) / 71.f) : 1.f;
            l = s.low[0] * ring;
            r = s.low[1] * ring;
            break;
        }
        default: break;
    }
    ++s.sample;
    const float mix = isAmbience(setting.effect) ? wet * .63f : wet;
    l = dryL + (l - dryL) * mix;
    r = dryR + (r - dryR) * mix;
}
}
