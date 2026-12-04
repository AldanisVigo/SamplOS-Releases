// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/mix_export.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <lame/lame.h>
#include <unistd.h>

namespace opensampl_export {
namespace {
constexpr size_t blockFrames = 2048;

struct Output {
    std::filesystem::path finalPath;
    std::string tempPath;
    std::FILE* stream = nullptr;

    ~Output() {
        if (stream) std::fclose(stream);
        if (!tempPath.empty()) std::remove(tempPath.c_str());
    }

    bool open(const std::filesystem::path& path) {
        finalPath = path;
        auto pattern = (path.parent_path() / ".opensampl-export-XXXXXX").string();
        const int descriptor = mkstemp(pattern.data());
        if (descriptor < 0) return false;
        tempPath = std::move(pattern);
        stream = fdopen(descriptor, "wb+");
        if (!stream) close(descriptor);
        return stream != nullptr;
    }

    bool write(const void* buffer, size_t size) const {
        return std::fwrite(buffer, 1, size, stream) == size;
    }

    bool finish() {
        const bool ok = std::fclose(stream) == 0;
        stream = nullptr;
        return ok;
    }

    bool publish() {
        std::error_code error;
        if (std::filesystem::exists(finalPath, error) || error) return false;
        std::filesystem::rename(tempPath, finalPath, error);
        if (error) return false;
        tempPath.clear();
        return true;
    }
};
}

struct MixWriter::Files {
    Output wav, mp3;
    std::unique_ptr<lame_global_flags, decltype(&lame_close)> encoder {nullptr, lame_close};
    std::string stem;
    uint64_t remaining = 0, totalFrames = 0;
    bool stageHeadroom = false;
};

MixWriter::MixWriter() = default;
MixWriter::~MixWriter() = default;

bool MixWriter::open(const std::filesystem::path& directory, const std::string& name,
                     unsigned sampleRate, uint64_t frames, bool withMp3, bool stageHeadroom) {
    discard();
    if ((stageHeadroom && withMp3) || !frames || frames > (std::numeric_limits<uint32_t>::max() - 36) / 4) return false;
    auto next = std::make_unique<Files>();
    for (unsigned suffix = 1; suffix <= 10000; ++suffix) {
        next->stem = suffix == 1 ? name : name + " " + std::to_string(suffix);
        std::error_code error;
        const bool wavExists = std::filesystem::exists(directory / (next->stem + ".wav"), error);
        if (error) return false;
        const bool mp3Exists = std::filesystem::exists(directory / (next->stem + ".mp3"), error);
        if (error) return false;
        if (!wavExists && !mp3Exists) break;
        if (suffix == 10000) return false;
    }
    if (withMp3) {
        next->encoder.reset(lame_init());
        auto* encoder = next->encoder.get();
        if (!encoder || lame_set_in_samplerate(encoder, int(sampleRate)) < 0 ||
            lame_set_num_channels(encoder, 2) < 0 || lame_set_brate(encoder, 320) < 0 ||
            lame_init_params(encoder) < 0 ||
            !next->mp3.open(directory / (next->stem + ".mp3"))) return false;
    }
    if (!next->wav.open(directory / (next->stem + ".wav"))) return false;

    constexpr std::array<unsigned char, 44> templateHeader {{
        'R','I','F','F',0,0,0,0,'W','A','V','E','f','m','t',' ',
        16,0,0,0,1,0,2,0,0,0,0,0,0,0,0,0,4,0,16,0,'d','a','t','a',0,0,0,0
    }};
    auto header = templateHeader;
    const auto writeU32 = [&header](size_t offset, uint32_t value) {
        for (unsigned byte = 0; byte < 4; ++byte)
            header[offset + byte] = static_cast<unsigned char>(value >> (8 * byte));
    };
    writeU32(4, uint32_t(frames * 4 + 36));
    writeU32(24, sampleRate);
    writeU32(28, sampleRate * 4);
    writeU32(40, uint32_t(frames * 4));
    if (!next->wav.write(header.data(), header.size())) return false;
    next->totalFrames = next->remaining = frames;
    next->stageHeadroom = stageHeadroom;
    files = std::move(next);
    return true;
}

bool MixWriter::write(const int32_t* stereo, size_t frames) {
    if (!files || frames > files->remaining || frames > blockFrames) return false;
    if (files->stageHeadroom) {
        if (!files->wav.write(stereo, frames * 2 * sizeof(int32_t))) return false;
        files->remaining -= frames;
        return true;
    }
    std::array<unsigned char, blockFrames * 4> wav {};
    std::array<short, blockFrames * 2> pcm {};
    std::array<unsigned char, 7200 + blockFrames * 5 / 4> encoded {};
    for (size_t i = 0; i < frames * 2; ++i) {
        pcm[i] = static_cast<short>(stereo[i] / 65536);
        const auto bits = static_cast<uint16_t>(pcm[i]);
        wav[2 * i] = static_cast<unsigned char>(bits);
        wav[2 * i + 1] = static_cast<unsigned char>(bits >> 8);
    }
    if (!files->wav.write(wav.data(), frames * 4)) return false;
    if (files->encoder) {
        const int bytes = lame_encode_buffer_interleaved(files->encoder.get(), pcm.data(),
                                                        int(frames), encoded.data(), int(encoded.size()));
        if (bytes < 0 || !files->mp3.write(encoded.data(), size_t(bytes))) return false;
    }
    files->remaining -= frames;
    return true;
}

bool MixWriter::finish(double stagedGain) {
    if (!files || files->remaining) return false;
    if (files->stageHeadroom) {
        // Compact the raw capture to PCM in place. Each output block ends
        // before the next unread block, so only one small buffer is needed.
        auto* stream = files->wav.stream;
        std::array<int32_t, blockFrames * 2> raw {};
        std::array<unsigned char, blockFrames * 4> pcm {};
        if (std::fflush(stream) != 0) return false;
        for (uint64_t at = 0; at < files->totalFrames;) {
            const size_t count = size_t(std::min<uint64_t>(blockFrames, files->totalFrames - at));
            if (fseeko(stream, off_t(44 + at * 8), SEEK_SET) ||
                std::fread(raw.data(), sizeof(int32_t), count * 2, stream) != count * 2) return false;
            for (size_t i = 0; i < count * 2; ++i) {
                const auto sample = int16_t(std::clamp(std::lround(raw[i] * stagedGain / 65536.0), -32768L, 32767L));
                const auto bits = uint16_t(sample);
                pcm[2 * i] = static_cast<unsigned char>(bits);
                pcm[2 * i + 1] = static_cast<unsigned char>(bits >> 8);
            }
            if (fseeko(stream, off_t(44 + at * 4), SEEK_SET) || !files->wav.write(pcm.data(), count * 4))
                return false;
            at += count;
        }
        if (std::fflush(stream) != 0 || ftruncate(fileno(stream), off_t(44 + files->totalFrames * 4)) != 0)
            return false;
    }
    if (!files->encoder) return files->wav.finish() && files->wav.publish();
    std::array<unsigned char, 7200> end {};
    const int bytes = lame_encode_flush(files->encoder.get(), end.data(), int(end.size()));
    if (bytes < 0 || !files->mp3.write(end.data(), size_t(bytes))) return false;
    lame_mp3_tags_fid(files->encoder.get(), files->mp3.stream);
    const bool mp3Ok = !std::ferror(files->mp3.stream) && files->mp3.finish();
    const bool wavOk = files->wav.finish();
    if (!mp3Ok || !wavOk || !files->wav.publish()) return false;
    if (files->mp3.publish()) return true;
    std::error_code ignored;
    std::filesystem::remove(files->wav.finalPath, ignored);
    return false;
}

void MixWriter::discard() { files.reset(); }
std::string MixWriter::name() const { return files ? files->stem : std::string{}; }
}
