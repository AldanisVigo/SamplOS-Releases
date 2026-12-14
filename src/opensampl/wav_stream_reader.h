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
// Use only on a loader or disk worker thread. Open lazily and reuse the file
// position for adjacent reads in the same read-ahead request.
class WavFrameReader {
public:
    explicit WavFrameReader(const WavDescriptor& source) : source(source) {}

    // The caller supplies storage for count interleaved stereo frames.
    bool read(uint64_t start, size_t count, float* output) {
        return seek(start, count) && decodeFrames(count, output);
    }

    bool read(uint64_t start, size_t count, std::vector<float>& output) {
        if (!seek(start, count)) return false;
        output.resize(count * 2);
        return decodeFrames(count, output.data());
    }

private:
    bool seek(uint64_t start, size_t count) {
        if (!source.valid() || start > source.frames() || count > source.frames() - start ||
            count > std::numeric_limits<size_t>::max() / 2) return false;
        const uint64_t offset = source.dataOffset + start * source.blockAlign;
        if (offset > uint64_t(std::numeric_limits<std::streamoff>::max())) return false;
        if (!input.is_open()) {
            input.open(source.path, std::ios::binary);
            if (!input) return false;
        }
        if (input && offset == nextOffset) return true;
        input.clear();
        input.seekg(std::streamoff(offset));
        nextOffset = offset;
        return bool(input);
    }

    bool decodeFrames(size_t count, float* output) {
        constexpr size_t maxFrames = 4096;
        std::array<unsigned char, maxFrames * 8> bytes;
        const bool stereo = source.channels == 2;
        const auto sampleBytes = source.bits / 8;
        for (size_t base = 0; base < count; base += maxFrames) {
            const size_t frames = std::min(maxFrames, count - base);
            if (!input.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(frames * source.blockAlign)))
                return false;
            for (size_t i = 0; i < frames; ++i) {
                const auto* p = bytes.data() + i * source.blockAlign;
                const float left = decode(p, source.encoding, source.bits);
                *output++ = left;
                *output++ = stereo ? decode(p + sampleBytes, source.encoding, source.bits) : left;
            }
        }
        nextOffset += count * source.blockAlign;
        return true;
    }

    const WavDescriptor& source;
    std::ifstream input;
    uint64_t nextOffset = 0;
};

inline bool readFrames(const WavDescriptor& descriptor, uint64_t start, size_t count,
                       std::vector<float>& output) {
    return WavFrameReader(descriptor).read(start, count, output);
}
} // namespace opensampl_stream
