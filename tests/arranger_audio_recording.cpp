// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

uint32_t littleEndian(std::istream& file, unsigned bytes) {
    uint32_t value = 0;
    for (unsigned i = 0; i < bytes; ++i) {
        const int next = file.get();
        check(next != std::char_traits<char>::eof(), "WAV data is truncated");
        value |= uint32_t(next) << (8 * i);
    }
    return value;
}
}

int main() {
    juce::ScopedJuceInitialiser_GUI gui;
    juce::TemporaryFile storage;
    check(storage.getFile().createDirectory().wasOk(), "create test storage");
    struct Cleanup {
        juce::File directory;
        ~Cleanup() { directory.deleteRecursively(); }
    } cleanup {storage.getFile()};
    auto app = std::make_unique<OpenSamplApp>(nullptr, storage.getFile());
    app->page.store(7);
    app->arrangerInputSource.store(OpenSamplApp::ArrangerInputSource::Line);
    app->arrangerRecordWet.store(false);
    app->playlistMode.store(true);
    app->playing.store(true);
    AudioBlock input {}, output {};
    app->render(input, output); // Punch in after transport is ready.
    check(app->startArrangerVocalTake(), "start Arranger recording");
    check(!app->startArrangerVocalTake(), "reject a second start during a take");
    const auto sample = [](size_t block, size_t index) {
        const int32_t magnitude = int32_t(1000 + block * 512 + index);
        return index % 2 ? -magnitude : magnitude;
    };
    constexpr unsigned blocks = 3;
    for (unsigned block = 0; block < blocks; ++block) {
        for (size_t i = 0; i < input.size(); ++i) input[i] = sample(block, i) * 65536;
        app->render(input, output);
    }
    check(app->requestCaptureStop(), "stop Arranger recording");
    check(!app->requestCaptureStop(), "do not replace a pending stop");
    input.fill(0);
    app->render(input, output);
    app->saveRecording();
    check(app->playlist.clips().size() == 1, "publish one Arranger audio clip");
    std::ifstream wav(app->playlist.clips().front().source, std::ios::binary);
    check(bool(wav), "open the saved WAV");
    wav.seekg(4);
    constexpr size_t dataBytes = blocks * audio_frames * 4;
    check(littleEndian(wav, 4) == 36 + dataBytes, "finalize RIFF size");
    wav.seekg(40);
    check(littleEndian(wav, 4) == dataBytes, "finalize the exact recorded frame count");
    for (unsigned block = 0; block < blocks; ++block)
        for (size_t i = 0; i < input.size(); ++i)
            check(littleEndian(wav, 2) == uint16_t(sample(block, i)),
                  "preserve PCM channel order and the final callback");
    check(wav.get() == std::char_traits<char>::eof(), "omit audio after stop");
    std::cout << "Arranger recording preserved all " << blocks * audio_frames << " stereo frames\n";
}
