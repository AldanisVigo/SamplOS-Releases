// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <lame/lame.h>
#include <fstream>

std::shared_ptr<const OpenSamplApp::Sample> OpenSamplApp::decodeMp3(
    const juce::File& file, bool previewPrefix, size_t frameLimit, unsigned maxSeconds) {
    if (!file.existsAsFile()) return {};
    std::ifstream input(file.getFullPathName().toStdString(), std::ios::binary);
    if (!input) return {};
    // ID3v2 tags can include large embedded cover images. Skip the tag before
    // handing MPEG frames to the decoder; ID3v1 trailers need no special read.
    std::array<unsigned char, 10> tag {};
    if (input.read(reinterpret_cast<char*>(tag.data()), tag.size()) &&
        tag[0] == 'I' && tag[1] == 'D' && tag[2] == '3') {
        if ((tag[6] | tag[7] | tag[8] | tag[9]) & 0x80) return {};
        const uint32_t length = (uint32_t(tag[6]) << 21) | (uint32_t(tag[7]) << 14) |
                                (uint32_t(tag[8]) << 7) | uint32_t(tag[9]);
        const uint64_t offset = 10u + length + ((tag[5] & 0x10u) && tag[3] == 4 ? 10u : 0u);
        if (offset >= uint64_t(file.getSize())) return {};
        input.seekg(std::streamoff(offset));
    } else { input.clear(); input.seekg(0); }
    if (!input) return {};

    struct Decoder {
        hip_t handle = hip_decode_init();
        ~Decoder() { if (handle) hip_decode_exit(handle); }
    } decoder;
    if (!decoder.handle) return {};
    auto sample = std::make_shared<Sample>();
    sample->path = file.getFullPathName();
    sample->name = file.getFileName();
    std::array<unsigned char, 4096> encoded {};
    std::array<short, 1152> left {}, right {};
    mp3data_struct info {};
    size_t limit = 0;
    unsigned consecutiveErrors = 0;
    while (input) {
        input.read(reinterpret_cast<char*>(encoded.data()), encoded.size());
        size_t count = size_t(input.gcount());
        // hip_decode1 returns at most one MPEG frame. Drain queued frames
        // before feeding another block, including the final buffered frames.
        for (;;) {
            const int frames = hip_decode1_headers(decoder.handle, encoded.data(), count,
                left.data(), right.data(), &info);
            count = 0;
            if (frames < 0) {
                // Damaged frames or a missing bit reservoir can be followed by
                // valid MPEG frames. Let HIP resynchronize on the next block.
                if (++consecutiveErrors > 8) return {};
                break;
            }
            if (frames > int(left.size())) return {};
            if (!frames) break;
            consecutiveErrors = 0;
            if (!info.header_parsed || info.samplerate < 8000 || info.samplerate > 48000 ||
                (info.stereo != 1 && info.stereo != 2)) return {};
            if (!limit) {
                sample->rate = info.samplerate;
                sample->source.channels = uint16_t(info.stereo);
                limit = size_t(info.samplerate) * (previewPrefix ? 30u : maxSeconds);
                if (frameLimit) limit = std::min(limit, frameLimit);
                // Reserve an approximate decoded size for longer CBR recordings,
                // avoiding repeated large reallocations on the device.
                if (info.bitrate > 0) {
                    const auto estimatedFrames = double(file.getSize()) * 8.0 * info.samplerate /
                                                 (1000.0 * info.bitrate);
                    sample->stereo.reserve(2 * size_t(std::min(double(limit), estimatedFrames * 1.01 + info.samplerate)));
                }
            } else if (sample->rate != info.samplerate || sample->source.channels != info.stereo) return {};
            const auto remaining = limit - sample->frames();
            if (size_t(frames) > remaining && !previewPrefix) return {};
            const auto take = std::min(remaining, size_t(frames));
            for (size_t i = 0; i < take; ++i) {
                sample->stereo.push_back(float(left[i]) / 32768.f);
                sample->stereo.push_back(float(info.stereo == 1 ? left[i] : right[i]) / 32768.f);
            }
            if (previewPrefix && sample->frames() == limit) return sample;
        }
    }
    if (input.bad() || sample->stereo.empty()) return {};
    return sample;
}
