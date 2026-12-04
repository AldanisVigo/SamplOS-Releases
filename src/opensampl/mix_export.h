// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace opensampl_export {
// All encoder and file operations run on the service thread.
class MixWriter {
public:
    MixWriter();
    ~MixWriter();
    bool open(const std::filesystem::path& directory, const std::string& name,
              unsigned sampleRate, uint64_t frames, bool withMp3 = true, bool stageHeadroom = false);
    bool write(const int32_t* stereo, size_t frames);
    bool finish(double stagedGain = 1.0);
    void discard();
    std::string name() const;

private:
    struct Files;
    std::unique_ptr<Files> files;
};
}
