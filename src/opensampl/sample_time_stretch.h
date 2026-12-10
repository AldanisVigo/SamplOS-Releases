// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace opensampl_sample_stretch {

inline std::vector<float> resample(const std::vector<float>& input, size_t outputFrames, double pitchRatio) {
    const size_t inputFrames = input.size() / 2;
    // Windowed sinc also filters frequencies above the new Nyquist limit
    // when pitching upward, avoiding aliases on bright percussion.
    constexpr double pi = 3.141592653589793;
    constexpr int radius = 8;
    const double cutoff = std::min(1., 1. / pitchRatio);
    std::vector<float> result(outputFrames * 2);
    for (size_t out = 0; out < outputFrames; ++out) {
        const double position = out * pitchRatio;
        const auto center = std::ptrdiff_t(position);
        double left = 0., right = 0., weight = 0.;
        for (int offset = 1 - radius; offset <= radius; ++offset) {
            const auto index = center + offset;
            if (index < 0 || size_t(index) >= inputFrames) continue;
            const double distance = double(index) - position;
            if (std::abs(distance) >= radius) continue;
            const double x = pi * distance * cutoff;
            const double kernel = (std::abs(x) < 1e-8 ? 1. : std::sin(x) / x) *
                (.5 + .5 * std::cos(pi * distance / radius));
            left += kernel * input[2 * size_t(index)];
            right += kernel * input[2 * size_t(index) + 1];
            weight += kernel;
        }
        if (weight > 1e-8) {
            result[out * 2] = float(left / weight);
            result[out * 2 + 1] = float(right / weight);
        }
    }
    return result;
}

inline std::vector<float> renderVarispeed(const std::vector<float>& input, double rate, double lengthRatio) {
    const size_t frames = input.size() / 2;
    const double length = std::round(frames * lengthRatio);
    if (frames < 64 || !std::isfinite(rate) || rate < 8000 || rate > 192000 ||
        !std::isfinite(lengthRatio) || lengthRatio < .25 || lengthRatio > 4. || length > rate * 60) return {};
    return resample(input, size_t(length), 1.0 / lengthRatio);
}

// Offline, stereo-linked waveform similarity overlap-add. A shared alignment
// for both channels preserves stereo placement at every crossfade.
inline std::vector<float> render(const std::vector<float>& input, double rate,
                                 double tempoRatio, double semitones) {
    const size_t frames = input.size() / 2;
    if (frames < 64 || !std::isfinite(rate) || rate < 8000 || rate > 192000 ||
        tempoRatio < .25 || tempoRatio > 4. || !std::isfinite(semitones) || std::abs(semitones) > 25) return {};
    const double pitchRatio = std::exp2(semitones / 12.0);
    const double outputLength = std::round(frames * tempoRatio);
    const double intermediateLength = std::round(outputLength * pitchRatio);
    // Bound simultaneous PCM buffers on the device.
    if (outputLength > rate * 60 || intermediateLength > rate * 60) return {};
    const size_t outputFrames = size_t(outputLength);
    const size_t intermediateFrames = size_t(intermediateLength);
    if (intermediateFrames == frames && !semitones) return input;

    const size_t hop = std::min(frames / 2, size_t(rate * .020));
    const size_t window = 2 * hop;
    const size_t maxStart = frames - window;
    const size_t search = size_t(rate * .012);
    const double ratio = double(intermediateFrames) / double(frames);
    std::vector<float> aligned(intermediateFrames * 2);
    const size_t first = std::min(window, intermediateFrames);
    std::copy_n(input.begin(), first * 2, aligned.begin());
    for (size_t out = hop; out < intermediateFrames; out += hop) {
        const size_t expected = std::min(maxStart, size_t(std::llround(out / ratio)));
        const size_t low = expected > search ? expected - search : 0;
        const size_t high = std::min(maxStart, expected + search);
        const size_t overlap = std::min(hop, intermediateFrames - out);
        const size_t stride = std::max<size_t>(1, hop / 96);
        size_t best = expected;
        double bestScore = -.02;
        double referenceEnergy = 0.;
        for (size_t i = 0; i < overlap; i += stride)
            for (size_t ch = 0; ch < 2; ++ch) {
                const float x = aligned[2 * (out + i) + ch];
                referenceEnergy += x * x;
            }
        if (referenceEnergy > 1e-10) {
            const auto consider = [&](size_t candidate) {
                double cross = 0., energy = 0.;
                for (size_t i = 0; i < overlap; i += stride)
                    for (size_t ch = 0; ch < 2; ++ch) {
                        const float x = input[2 * (candidate + i) + ch];
                        cross += x * aligned[2 * (out + i) + ch];
                        energy += x * x;
                    }
                if (energy <= 1e-10) return;
                const double penalty = .018 * std::abs(double(candidate) - double(expected)) / double(search);
                const double score = cross / std::sqrt(referenceEnergy * energy) - penalty;
                if (score > bestScore) { best = candidate; bestScore = score; }
            };
            consider(expected);
            for (size_t candidate = low; candidate <= high; candidate += 4) consider(candidate);
            const size_t coarse = best;
            for (size_t candidate = std::max(low, coarse > 3 ? coarse - 3 : 0);
                 candidate <= std::min(high, coarse + 3); ++candidate) consider(candidate);
        }
        const size_t count = std::min(window, intermediateFrames - out);
        for (size_t i = 0; i < count; ++i) {
            const float mix = std::min(1.f, float(i) / float(hop));
            for (size_t ch = 0; ch < 2; ++ch) {
                auto& dst = aligned[2 * (out + i) + ch];
                const float src = input[2 * (best + i) + ch];
                dst += (src - dst) * mix;
            }
        }
    }
    if (!semitones) return aligned;

    return resample(aligned, outputFrames, pitchRatio);
}

} // namespace opensampl_sample_stretch
