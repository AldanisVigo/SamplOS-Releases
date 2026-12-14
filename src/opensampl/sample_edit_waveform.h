// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace opensampl_sample_edit {

constexpr int waveformColumns = 294;
constexpr size_t peakBlockFrames = 64;
using Waveform = std::array<float, waveformColumns>;

struct WaveformView {
    double start, end;

    int column(double position) const noexcept {
        if (position < start || position > end) return -1;
        return int(std::lround((position - start) / (end - start) * (waveformColumns - 1)));
    }
};

inline float stereoPeak(const std::vector<float>& pcm, size_t frame) {
    return std::max(std::abs(pcm[frame * 2]), std::abs(pcm[frame * 2 + 1]));
}

inline std::vector<float> indexWaveformPeaks(const std::vector<float>& pcm) {
    const size_t frames = pcm.size() / 2;
    std::vector<float> peaks((frames + peakBlockFrames - 1) / peakBlockFrames);
    for (size_t first = 0; first < frames; first += peakBlockFrames) {
        float peak = 0.f;
        const size_t end = std::min(first + peakBlockFrames, frames);
        for (size_t frame = first; frame < end; ++frame)
            peak = std::max(peak, stereoPeak(pcm, frame));
        peaks[first / peakBlockFrames] = peak;
    }
    return peaks;
}

inline Waveform measureWaveform(const std::vector<float>& pcm, WaveformView view,
                                const std::vector<float>& index) {
    Waveform waveform {};
    const size_t frames = pcm.size() / 2;
    if (!frames) return waveform;
    const double from = view.start * frames;
    const double framesPerColumn = (view.end * frames - from) / waveformColumns;
    for (size_t x = 0; x < waveform.size(); ++x) {
        size_t frame = std::min(frames - 1, size_t(from + framesPerColumn * x));
        const double next = x + 1 == waveform.size() ? view.end * frames : from + framesPerColumn * (x + 1);
        const size_t end = std::min(frames, std::max(frame + 1, size_t(next)));
        float peak = 0.f;
        if (index.empty()) {
            // Give immediate visual feedback while a long sample is indexed.
            const size_t stride = std::max<size_t>(1, (end - frame) / 16);
            for (; frame < end; frame += stride) peak = std::max(peak, stereoPeak(pcm, frame));
        } else {
            // Complete blocks use their exact cached peak. Scan only the
            // partial blocks at the edges to avoid borrowing nearby peaks.
            for (; frame < end && frame % peakBlockFrames; ++frame)
                peak = std::max(peak, stereoPeak(pcm, frame));
            for (; frame + peakBlockFrames <= end; frame += peakBlockFrames)
                peak = std::max(peak, index[frame / peakBlockFrames]);
            for (; frame < end; ++frame) peak = std::max(peak, stereoPeak(pcm, frame));
        }
        waveform[x] = std::clamp(peak, 0.f, 1.f);
    }
    return waveform;
}

} // namespace opensampl_sample_edit
