#pragma once
// Background-only PCM WAV reader. Never call read() from the audio callback.
// This independent component is the I/O foundation for the hybrid voice cache.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

namespace opensampl_stream {
struct WavDescriptor {
    std::string path;
    uint64_t dataOffset = 0;
    uint64_t dataBytes = 0;
    uint16_t encoding = 0, channels = 0, bits = 0, blockAlign = 0;
    uint32_t sampleRate = 0;
    uint64_t frames() const { return blockAlign ? dataBytes / blockAlign : 0; }
    bool valid() const {
        return !path.empty() && (encoding == 1 || (encoding == 3 && bits == 32)) &&
            (channels == 1 || channels == 2) && (bits == 8 || bits == 16 || bits == 24 || bits == 32) &&
            blockAlign == channels * (bits / 8) && sampleRate >= 8000 && sampleRate <= 384000 &&
            dataBytes && dataBytes % blockAlign == 0 &&
            dataOffset <= std::numeric_limits<uint64_t>::max() - dataBytes;
    }
};
inline uint32_t little32(const unsigned char* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline float decode(const unsigned char* p, uint16_t encoding, uint16_t bits) {
    float value = 0.0f;
    if (encoding == 3) {
        const uint32_t raw = little32(p);
        std::memcpy(&value, &raw, sizeof(value));
        if (!std::isfinite(value)) value = 0.0f;
    } else if (bits == 8) {
        value = float(int(p[0]) - 128) / 128.0f;
    } else if (bits == 16) {
        const int16_t v = int16_t(uint16_t(p[0]) | (uint16_t(p[1]) << 8));
        value = float(v) / 32768.0f;
    } else if (bits == 24) {
        int32_t v = int32_t(uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16));
        if (v & 0x800000) v |= ~0xffffff;
        value = float(v) / 8388608.0f;
    } else {
        value = float(int32_t(little32(p))) / 2147483648.0f;
    }
    return std::clamp(value, -1.0f, 1.0f);
}
// Use only on a loader or disk worker thread. Returns interleaved stereo.
inline bool readFrames(const WavDescriptor& d, uint64_t start, size_t count,
                       std::vector<float>& output) {
    if (!d.valid() || start > d.frames() || count > d.frames() - start ||
        count > (std::numeric_limits<size_t>::max() / 2)) return false;
    std::ifstream input(d.path, std::ios::binary);
    if (!input) return false;
    const uint64_t offset = d.dataOffset + start * d.blockAlign;
    if (offset > uint64_t(std::numeric_limits<std::streamoff>::max())) return false;
    input.seekg(std::streamoff(offset));
    if (!input) return false;
    output.resize(count * 2);
    constexpr size_t maxFrames = 4096;
    std::array<unsigned char, maxFrames * 8> bytes{};
    for (size_t base = 0; base < count; base += maxFrames) {
        const size_t n = std::min(maxFrames, count - base);
        if (!input.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(n * d.blockAlign))) return false;
        for (size_t i = 0; i < n; ++i) {
            const auto* p = bytes.data() + i * d.blockAlign;
            output[(base + i) * 2] = decode(p, d.encoding, d.bits);
            output[(base + i) * 2 + 1] = decode(p + (d.channels == 2 ? d.bits / 8 : 0), d.encoding, d.bits);
        }
    }
    return true;
}
} // namespace opensampl_stream
