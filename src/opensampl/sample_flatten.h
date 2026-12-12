// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include "opensampl/arranger_input_fx.h"
#include "opensampl/sample_lfo.h"
#include "opensampl/sample_pad_playback.h"
#include <memory>
#include <tuple>
#include <vector>

namespace opensampl_sample_flatten {
struct Settings {
    float start=0.f, end=1.f, fadeIn=0.f, fadeOut=0.f, fine=0.f, rate=1.f;
    int pitch=0;
    bool reverse=false, loop=false;
    float gain=1.f, pan=0.f, attack=0.f, decay=.12f, sustain=1.f, release=0.f;
    float modRate=2.f, modDepth=0.f;
    int modShape=0, modTarget=0, modDivision=0, tempo=0;
    std::array<float, 3> eq {};
    std::shared_ptr<const opensampl_input_fx::PadEq6> eq6;
    auto fields() const {
        return std::tie(start, end, fadeIn, fadeOut, fine, rate, pitch, reverse, loop,
                        gain, pan, attack, decay, sustain, release, modRate, modDepth,
                        modShape, modTarget, modDivision, tempo, eq, eq6);
    }
    bool operator==(const Settings& other) const { return fields() == other.fields(); }
};

inline std::vector<float> render(const std::vector<float>& source, double sourceRate, int outputRate,
                                 const Settings& settings, size_t maxFrames) {
    using namespace opensampl_sample_lfo;
    const auto& s = settings;
    const size_t frames = source.size() / 2;
    if (!frames || outputRate <= 0) return {};
    const size_t begin = size_t(std::floor(std::clamp(s.start, 0.f, 1.f) * (frames - 1)));
    const size_t end = std::min(frames, std::max(begin + 1,
        size_t(std::ceil(std::clamp(s.end, 0.f, 1.f) * frames))));
    const double step = sourceRate / outputRate *
        std::exp2((s.pitch + double(s.fine) / 100.) / 12.) * s.rate;
    if (!std::isfinite(step) || step <= 0.) return {};
    const double range = double(end - begin - 1);
    const bool pitchLfo = s.modTarget == Pitch && s.modDepth > 0.f;
    const double nominal = s.reverse ? std::floor(range / step) + 1. : std::ceil((range + 1.) / step);
    if (!pitchLfo && nominal > maxFrames) return {};

    std::vector<float> result;
    result.reserve(size_t(std::min(nominal, double(maxFrames))) * 2);
    LowPass lowpass;
    auto eq6 = s.eq6 ? s.eq6->filters(float(outputRate)) : std::array<opensampl_input_fx::Biquad, 6>{};
    std::array<float, 2> low {}, high {};
    const float lowCoeff = std::min(1.f, 1570.8f / outputRate);
    const float highCoeff = std::min(1.f, 21991.1f / outputRate);
    const bool legacyEq = s.eq != std::array<float, 3>{};
    const float gl = std::pow(10.f, s.eq[0] / 20.f);
    const float gm = std::pow(10.f, s.eq[1] / 20.f);
    const float gh = std::pow(10.f, s.eq[2] / 20.f);
    double position = s.reverse ? double(end - 1) : double(begin);
    for (size_t frame = 0; pitchLfo ? position >= begin && position < end : frame < nominal; ++frame) {
        if (frame == maxFrames) return {};
        if (!pitchLfo)
            position = s.reverse ? double(end - 1) - frame * step : double(begin) + frame * step;
        const double read = std::clamp(position, double(begin), double(end - 1));
        const size_t index = size_t(read), next = std::min(index + 1, end - 1);
        const float fraction = float(read - index);
        const double elapsed = s.reverse ? double(end - 1) - read : read - begin;
        const double remaining = s.reverse ? read - begin : end - position;
        const double seconds = double(frame) / outputRate;
        const float envelope = opensampl_sample_pad::envelopeLevel(seconds, s.attack, s.decay, s.sustain);
        const float tail = opensampl_sample_pad::releaseTail(remaining / step / outputRate, s.release, s.loop);
        const float gain = s.gain * envelope * tail * opensampl_sample_pad::fadeGain(elapsed, range, s.fadeIn, s.fadeOut);
        const float modulation = s.modDepth > 0.f ? s.modDepth *
            value(s.modShape, cycles(s.modRate, s.modDivision, seconds, seconds * s.tempo / 60.)) : 0.f;
        std::array<float, 2> signal {};
        for (size_t channel = 0; channel < signal.size(); ++channel) {
            const float x = source[index * 2 + channel], y = source[next * 2 + channel];
            signal[channel] = (x + (y - x) * fraction) * gain;
        }
        if (s.modTarget == Cutoff && s.modDepth > 0.f)
            lowpass.process(signal[0], signal[1], modulation, s.modDepth, float(outputRate));
        if (legacyEq) {
            for (size_t channel = 0; channel < signal.size(); ++channel) {
                const float dry = signal[channel];
                low[channel] += lowCoeff * (dry - low[channel]);
                high[channel] += highCoeff * (dry - high[channel]);
                signal[channel] = low[channel] * gl + (high[channel] - low[channel]) * gm + (dry - high[channel]) * gh;
            }
        }
        if (s.eq6) for (auto& band : eq6) band.process(signal[0], signal[1]);
        const float pan = std::clamp(s.pan + (s.modTarget == Pan ? modulation / 12.f : 0.f), -1.f, 1.f);
        const float level = levelGain(s.modTarget, modulation, s.modDepth);
        result.push_back(signal[0] * level * (1.f - std::max(0.f, pan)));
        result.push_back(signal[1] * level * (1.f + std::min(0.f, pan)));
        if (pitchLfo) position += (s.reverse ? -step : step) * std::exp2(double(modulation) / 12.);
    }
    return result;
}
}
