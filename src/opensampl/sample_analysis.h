// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "dsp/real_fft.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string_view>
#include <vector>

namespace opensampl_sample_analysis {
struct Result {
    int root = -1;
    enum class Tonality { Note, Major, Minor } tonality = Tonality::Note;
    int bpm = 0;
};

// Return the cut between frame - 1 and frame. Require a crossing or
// near silence in each channel so a stereo sum cannot hide a loud edge.
inline std::optional<size_t> nearestZeroCrossing(const std::vector<float>& stereo, size_t target,
                                  size_t low, size_t high, size_t radius) {
    const size_t frames = stereo.size() / 2;
    if (frames < 2) return std::nullopt;
    low = std::max({size_t(1), low, target > radius ? target - radius : size_t(0)});
    high = std::min({frames - 1, high, target + radius});
    const auto acceptable = [](float before, float after) {
        constexpr float quiet = 0.02f;
        return (before < 0.f && after >= 0.f) || (before > 0.f && after <= 0.f) ||
               std::max(std::abs(before), std::abs(after)) <= quiet;
    };
    std::optional<size_t> best;
    size_t distance = radius + 1;
    float peak = 0.f;
    for (size_t frame = low; frame <= high; ++frame) {
        const size_t offset = frame * 2;
        const float left = stereo[offset - 2], right = stereo[offset - 1];
        const float nextLeft = stereo[offset], nextRight = stereo[offset + 1];
        if (!acceptable(left, nextLeft) || !acceptable(right, nextRight)) continue;
        const size_t delta = frame >= target ? frame - target : target - frame;
        const float edgePeak = std::max({std::abs(left), std::abs(right),
                                         std::abs(nextLeft), std::abs(nextRight)});
        if (delta < distance || (delta == distance && edgePeak < peak)) {
            best = frame;
            distance = delta;
            peak = edgePeak;
        }
    }
    return best;
}

inline size_t chopFrame(float position, size_t frames) {
    return size_t(std::llround(double(position) * double(frames)));
}

struct Onsets {
    std::vector<float> strength, levels;
    size_t hop = 1;
};

inline Onsets findOnsets(const std::vector<float>& stereo, size_t begin, size_t end, double rate) {
    Onsets onsets;
    onsets.hop = std::max<size_t>(1, size_t(rate * .005));
    onsets.strength.reserve((end - begin) / onsets.hop + 1);
    onsets.levels.reserve(onsets.strength.capacity());
    float previous = 0.f;
    for (size_t from = begin; from < end; from += onsets.hop) {
        float energy = 0.f;
        int count = 0;
        const size_t stride = std::max<size_t>(1, onsets.hop / 48);
        for (size_t i = from; i < std::min(end, from + onsets.hop); i += stride) {
            const float l = stereo[i * 2], r = stereo[i * 2 + 1];
            energy += l * l + r * r;
            ++count;
        }
        const float level = std::sqrt(energy / (2 * count));
        onsets.strength.push_back(std::max(0.f, level - previous));
        onsets.levels.push_back(level);
        // Follow falling levels more slowly so a single hit does not retrigger.
        previous = std::max(level, .78f * previous);
    }
    return onsets;
}

inline std::vector<float> thresholdSlices(const Onsets& onsets, size_t frames, int sensitivity) {
    std::vector<float> boundaries {0.f};
    const auto& strengths = onsets.strength;
    if (frames == 0) return boundaries;
    if (strengths.size() < 3) {
        boundaries.push_back(1.f);
        return boundaries;
    }
    const float maximum = *std::max_element(strengths.begin(), strengths.end());
    const float floor = std::max(.001f, maximum * (.50f - .0047f * float(sensitivity)));
    // Keep the strongest transient in each short window, then keep up to one bank.
    constexpr size_t gap = 9;
    std::vector<size_t> candidates;
    for (size_t i = gap; i + gap < strengths.size(); ++i) {
        if (strengths[i] < floor || strengths[i] <= strengths[i - 1] || strengths[i] < strengths[i + 1])
            continue;
        if (candidates.empty() || i - candidates.back() >= gap) candidates.push_back(i);
        else if (strengths[i] > strengths[candidates.back()]) candidates.back() = i;
    }
    if (candidates.size() > 15) {
        std::partial_sort(candidates.begin(), candidates.begin() + 15, candidates.end(),
            [&](size_t left, size_t right) { return strengths[left] > strengths[right]; });
        candidates.resize(15);
        std::sort(candidates.begin(), candidates.end());
    }
    for (size_t i : candidates)
        boundaries.push_back(float((i - 1) * onsets.hop) / float(frames));
    boundaries.push_back(1.f);
    return boundaries;
}

// Factory Break-<kit> <tempo> <variation>.wav files carry source tempo.
// Reject kit numbers and names whose audio does not match a whole-beat break.
inline int factoryBreakBpm(std::string_view name, double seconds) {
    constexpr std::string_view prefix = "Break-";
    if (name.substr(0, prefix.size()) != prefix) return 0;
    const auto separator = name.find(' ', prefix.size());
    if (separator == std::string_view::npos) return 0;
    name.remove_prefix(separator + 1);
    const auto digits = name.find(' ');
    if (digits != 2 && digits != 3) return 0;
    int bpm = 0;
    for (const char c : name.substr(0, digits)) {
        if (c < '0' || c > '9') return 0;
        bpm = 10 * bpm + c - '0';
    }
    if (bpm < 50 || bpm > 240) return 0;
    const double beats = seconds * bpm / 60.0;
    return beats >= 1.85 && std::abs(beats - std::round(beats)) <= .15 ? bpm : 0;
}

inline int detectBpm(const Onsets& onsets, double rate) {
    const auto& strength = onsets.strength;
    if (strength.size() < 240) return 0;
    const float maxStrength = *std::max_element(strength.begin(), strength.end());
    if (maxStrength < .0002f) return 0;
    // Short-window fluctuations of sustained notes can recur regularly. Require
    // a change in the slower amplitude envelope before treating them as beats.
    constexpr size_t smoothing = 10;
    float smooth = 0.f, quiet = 1.f, loud = 0.f;
    for (size_t i = 0; i < onsets.levels.size(); ++i) {
        smooth += onsets.levels[i];
        if (i >= smoothing) smooth -= onsets.levels[i - smoothing];
        if (i + 1 >= smoothing) {
            quiet = std::min(quiet, smooth / float(smoothing));
            loud = std::max(loud, smooth / float(smoothing));
        }
    }
    if (loud - quiet < .24f * loud) return 0;
    std::vector<float> pulses(strength.size());
    const float cutoff = maxStrength * .16f;
    int hits = 0;
    for (size_t i = 3; i + 3 < strength.size(); ++i) {
        if (strength[i] <= cutoff || strength[i] <= strength[i - 1] ||
            strength[i] < strength[i + 1]) continue;
        const float weight = std::sqrt(strength[i] / maxStrength);
        // Let nearby peaks match even when a live drummer pushes the beat.
        for (int offset = -3; offset <= 3; ++offset) {
            auto& pulse = pulses[size_t(int(i) + offset)];
            pulse = std::max(pulse, weight * (1.f - .24f * float(std::abs(offset))));
        }
        ++hits;
    }
    if (hits < 3) return 0;
    const double samplesPerMinute = rate * 60.0 / double(onsets.hop);
    const auto correlation = [&](size_t lag) {
        if (lag >= pulses.size()) return 0.f;
        float cross = 0.f, early = 0.f, late = 0.f;
        for (size_t i = lag; i < pulses.size(); ++i) {
            cross += pulses[i] * pulses[i - lag];
            early += pulses[i - lag] * pulses[i - lag];
            late += pulses[i] * pulses[i];
        }
        return cross / std::sqrt(std::max(1.f, early * late));
    };
    const int minLag = int(samplesPerMinute / 205.0), maxLag = int(samplesPerMinute / 60.0);
    int bestLag = 0;
    float best = .24f;
    for (int lag = minLag; lag <= maxLag; ++lag) {
        const float fundamental = correlation(size_t(lag));
        if (fundamental < .18f) continue;
        const float tempo = float(samplesPerMinute / lag);
        const float preference = 1.f - .09f * std::abs(std::log2(tempo / 118.f));
        const float score = preference * (fundamental + .22f * correlation(size_t(lag * 2)));
        if (score > best) { best = score; bestLag = lag; }
    }
    if (!bestLag) return 0;
    const float left = correlation(size_t(bestLag - 1)), centre = correlation(size_t(bestLag));
    const float right = correlation(size_t(bestLag + 1)), curvature = left - 2.f * centre + right;
    const float offset = curvature < -.001f ? std::clamp(.5f * (left - right) / curvature, -.5f, .5f) : 0.f;
    return int(std::lround(samplesPerMinute / (bestLag + offset)));
}

inline void detectKey(const std::vector<float>& stereo, size_t begin, size_t end, double rate, Result& result) {
    constexpr size_t size = 8192;
    const size_t stride = std::max<size_t>(1, size_t(std::lround(rate / 12000.0)));
    const size_t span = std::min(end - begin, size * stride);
    if (span < size_t(rate * .10)) return;
    dsp::RealFft fft(13);
    std::array<float,size + 2> bins {};
    std::array<float,size> window {};
    const size_t windowLength = span / stride;
    constexpr float tau = 6.28318530718f;
    for (size_t i = 0; i < windowLength; ++i)
        window[i] = .5f - .5f * std::cos(tau * float(i) / float(windowLength - 1));
    std::array<float,12> chroma {};
    const double binHz = rate / double(stride * size);
    const size_t lowBin = size_t(55.0 / binHz), highBin = std::min(size / 2 - 1, size_t(1900.0 / binHz));
    const int windows = std::clamp(int(double(end - begin) / (rate * .22)), 1, 96);
    for (int windowIndex = 0; windowIndex < windows; ++windowIndex) {
        const size_t start = begin + (end - begin - span) * size_t(windowIndex) / size_t(std::max(1, windows - 1));
        bins.fill(0.f);
        for (size_t i = 0; i < windowLength; ++i) {
            float mixed = 0.f;
            for (size_t j = 0; j < stride; ++j) {
                const size_t frame = start + i * stride + j;
                mixed += stereo[frame * 2] + stereo[frame * 2 + 1];
            }
            bins[i] = mixed * window[i] / float(2 * stride);
        }
        fft.forward(bins.data());
        const auto power = [&](size_t bin) { return bins[2 * bin] * bins[2 * bin] + bins[2 * bin + 1] * bins[2 * bin + 1]; };
        float peak = 0.f;
        for (size_t bin = lowBin; bin <= highBin; ++bin) peak = std::max(peak, power(bin));
        if (peak < .01f) continue;
        for (size_t bin = lowBin; bin <= highBin; ++bin) {
            const float a = power(bin - 1), b = power(bin), c = power(bin + 1);
            if (b < peak * .015f || b <= a || b < c) continue;
            const float offset = std::clamp(.5f * (a - c) / (a - 2.f * b + c), -.5f, .5f);
            const double frequency = (bin + offset) * binHz;
            const double note = 69. + 12. * std::log2(frequency / 440.0);
            const int nearest = int(std::lround(note));
            if (std::abs(note - nearest) < .43)
                chroma[size_t((nearest % 12 + 12) % 12)] += std::sqrt(b / peak) / std::sqrt(float(frequency / 110.0));
        }
    }
    const auto peak = std::max_element(chroma.begin(), chroma.end());
    float sum = 0.f;
    for (float v : chroma) sum += v;
    if (sum < .01f || *peak < sum * .14f) return;
    if (*peak > sum * .53f) {
        result.root = int(peak - chroma.begin());
        return;
    }
    constexpr std::array<float,12> major {{6.35f,2.23f,3.48f,2.33f,4.38f,4.09f,2.52f,5.19f,2.39f,3.66f,2.29f,2.88f}};
    constexpr std::array<float,12> minor {{6.33f,2.68f,3.52f,5.38f,2.60f,3.53f,2.54f,4.75f,3.98f,2.69f,3.34f,3.17f}};
    float best = 0.f;
    for (int root = 0; root < 12; ++root) {
        for (const auto* profile : {&major, &minor}) {
            float score = 0.f;
            for (int i = 0; i < 12; ++i) score += chroma[size_t((root + i) % 12)] * (*profile)[size_t(i)];
            if (score > best) {
                best = score;
                result.root = root;
                result.tonality = profile == &major ? Result::Tonality::Major : Result::Tonality::Minor;
            }
        }
    }
}

inline Result analyze(const std::vector<float>& stereo, size_t begin, size_t end, double rate,
                      int knownSourceBpm = 0) {
    Result result;
    end = std::min(end, begin + size_t(rate * 60));
    if (end <= begin) return result;
    result.bpm = knownSourceBpm > 0 ? knownSourceBpm : detectBpm(findOnsets(stereo, begin, end, rate), rate);
    try {
        detectKey(stereo, begin, end, rate, result);
    } catch (const std::bad_alloc&) {
        // An unavailable FFT plan must not discard the tempo result.
    }
    return result;
}
}
