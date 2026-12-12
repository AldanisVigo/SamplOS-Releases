// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include "opensampl/arranger_routing.h"

namespace opensampl_export {
// All encoder and file operations run on the service thread.
class MixWriter {
public:
    MixWriter();
    ~MixWriter();
    bool open(const std::filesystem::path& directory, const std::string& name,
              unsigned sampleRate, uint64_t frames, bool withMp3 = true, bool stageHeadroom = false, bool floatWav = false);
    bool write(const int32_t* stereo, size_t frames);
    bool finish(double stagedGain = 1.0);
    void discard();
    std::string name() const;

private:
    struct Files;
    std::unique_ptr<Files> files;
};

class AlignedWriter {
public:
    static constexpr size_t returnBase = opensampl_routing::tracks;
    static constexpr size_t reference = returnBase + opensampl_routing::returns;
    using Channels = std::array<bool, reference>;

    AlignedWriter();
    ~AlignedWriter();
    bool open(const std::filesystem::path& directory, const std::string& name,
              unsigned sampleRate, uint64_t frames, size_t blockFrames, const Channels&);
    void start();
    void clearBlock() noexcept;
    void tap(size_t channel, size_t frame, float left, float right) noexcept;
    bool push(const int32_t* master, size_t frames) noexcept;
    bool drain();
    bool finish();
    void discard();
    std::string name() const;

private:
    struct Session;
    std::unique_ptr<Session> session;
};
}
