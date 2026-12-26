// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_core/juce_core.h>
#include <cstdint>
#include <vector>

namespace opensampl {
struct Sample {
    // Source-file descriptor kept separately from decoded audio. Future
    // background streaming can use this without reparsing the WAV header.
    struct Source {
        uint64_t dataOffset = 0;
        uint64_t dataBytes = 0;
        uint16_t encoding = 0, channels = 0, bits = 0, blockAlign = 0;
        uint32_t sampleRate = 0;
    } source;
    std::vector<float> stereo; // Interleaved stereo, normalized floating point
    double rate = 44100.0;
    juce::String name;
    juce::String path;
    size_t frames() const { return stereo.size() / 2; }
};
} // namespace opensampl
