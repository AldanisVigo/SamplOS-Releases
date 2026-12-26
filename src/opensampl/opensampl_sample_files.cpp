// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/arrangement_wav_loader.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <cstring>
#include <limits>
#include <cctype>

namespace {
uint16_t u16(const unsigned char* p) { return uint16_t(p[0] | (unsigned(p[1]) << 8)); }
uint32_t u32(const unsigned char* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
}

std::shared_ptr<const OpenSamplApp::Sample> OpenSamplApp::decodeWav(const juce::File& file, bool previewPrefix, size_t frameLimit, unsigned maxSeconds) {
    if (!file.existsAsFile()) return {};
    if (file.hasFileExtension("mp3")) return decodeMp3(file, previewPrefix, frameLimit, maxSeconds);
    std::ifstream in(file.getFullPathName().toStdString(), std::ios::binary);
    unsigned char header[12] {};
    if (!in.read(reinterpret_cast<char*>(header), 12) || std::memcmp(header, "RIFF", 4) || std::memcmp(header+8, "WAVE", 4)) return {};
    uint16_t encoding = 0, channels = 0, bits = 0;
    uint32_t rate = 0, blockAlign = 0;
    uint64_t dataOffset = 0;
    uint32_t dataBytes = 0;
    bool haveFormat = false, haveData = false;
    // Parse the RIFF directory without buffering the entire compressed/PCM
    // payload. Keeping the data offset enables a later read-ahead worker.
    while (in.good()) {
        unsigned char chunk[8] {};
        if (!in.read(reinterpret_cast<char*>(chunk), 8)) break;
        const uint32_t bytes = u32(chunk + 4);
        const auto chunkStart = in.tellg();
        if (chunkStart < 0) return {};
        if (!std::memcmp(chunk, "fmt ", 4)) {
            if (bytes < 16 || bytes > 4096) return {};
            std::vector<unsigned char> fmt(bytes);
            if (!in.read(reinterpret_cast<char*>(fmt.data()), bytes)) return {};
            encoding = u16(fmt.data()); channels = u16(fmt.data()+2);
            rate = u32(fmt.data()+4); blockAlign = u16(fmt.data()+12); bits = u16(fmt.data()+14);
            haveFormat = true;
        } else if (!std::memcmp(chunk, "data", 4)) {
            if (haveData || (!previewPrefix && bytes > uint64_t(maxSeconds) * 48000u * 2u * 4u)) return {};
            dataOffset = uint64_t(std::streamoff(chunkStart));
            dataBytes = bytes;
            haveData = true;
        }
        // Skip unknown chunks and padding using an absolute position.
        in.seekg(chunkStart + std::streamoff(bytes) + std::streamoff(bytes & 1u));
        if (!in) return {};
    }
    if (!haveFormat || !haveData || !dataBytes || (encoding != 1 && encoding != 3) || channels < 1 || channels > 2 ||
        rate < 8000 || rate > 48000 || (bits != 16 && bits != 24 && bits != 32) ||
        (encoding == 3 && bits != 32) || blockAlign != channels * (bits / 8) || dataBytes % blockAlign) return {};
    const size_t fileFrames = dataBytes / blockAlign;
    if (!fileFrames || (!previewPrefix && fileFrames > size_t(rate) * maxSeconds)) return {};
    const size_t frames = std::min(fileFrames, frameLimit ? frameLimit : size_t(rate) * (previewPrefix ? 30u : maxSeconds));
    auto sample = std::make_shared<Sample>();
    sample->rate = double(rate); sample->name = file.getFileName(); sample->path = file.getFullPathName();
    sample->source = {dataOffset, dataBytes, encoding, channels, bits, uint16_t(blockAlign), rate};
    sample->stereo.resize(frames * 2);
    // Decode in bounded chunks: no second full-file PCM allocation.
    // This is still RAM playback, NOT disk streaming; the decoder runs
    // outside the real-time callback, as before.
    constexpr size_t chunkFrames = 4096;
    std::array<unsigned char, chunkFrames * 8> chunk{};
    in.clear();
    in.seekg(std::streamoff(dataOffset), std::ios::beg);
    if (!in) return {};
    for (size_t base = 0; base < frames; base += chunkFrames) {
        const size_t count = std::min(chunkFrames, frames - base);
        const size_t byteCount = count * blockAlign;
        if (!in.read(reinterpret_cast<char*>(chunk.data()), std::streamsize(byteCount))) return {};
        for (size_t i = 0; i < count; ++i) for (unsigned channel = 0; channel < 2; ++channel) {
            const auto* p = chunk.data() + i * blockAlign + std::min(unsigned(channels - 1), channel) * (bits / 8);
            float v = 0;
            if (encoding == 3) { const uint32_t raw = u32(p); std::memcpy(&v, &raw, sizeof(v)); if (!std::isfinite(v)) v = 0; }
            else if (bits == 16) v = float(int16_t(u16(p))) / 32768.0f;
            else if (bits == 24) { int32_t n = int32_t(uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16); if (n & 0x800000) n |= ~0xffffff; v = float(n) / 8388608.0f; }
            else v = float(int32_t(u32(p))) / 2147483648.0f;
            sample->stereo[2*(base+i) + channel] = std::clamp(v, -1.0f, 1.0f);
        }
    }
    return sample;
}


std::shared_ptr<const OpenSamplApp::Sample> OpenSamplApp::decodeProjectPadWav(const juce::File& file) const {
    if (file.hasFileExtension("mp3")) return decodeMp3(file, false, 0, maxMp3SampleSeconds);
    if (file.isAChildOf(sdRoot().getChildFile("Expansions")))
        return decodeWav(file, false, 0, maxExpansionSampleSeconds);
    return decodeWav(file);
}

std::shared_ptr<const OpenSamplApp::Sample> OpenSamplApp::loadProjectPadSample(
    const juce::File& file, ProjectSampleCache& cache) const {
    // Each project load shares its own immutable PCM across interchangeable
    // file references. Pad settings still belong to each assignment.
    const auto entry = cache.try_emplace(file);
    auto& decoded = entry.first->second;
    if (entry.second) decoded = decodeProjectPadWav(file);
    return decoded;
}

bool OpenSamplApp::assignFile(unsigned pad, const juce::File& file, bool recordHistory) {
    if (pad >= 128) return false;
    const auto sample = file.hasFileExtension("mp3") ? decodeMp3(file, false, 0, maxMp3SampleSeconds) : decodeWav(file);
    if (!sample) return false;
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    EditHistoryScope history(*this, recordHistory);
    slots[pad].mono.store(true);
    std::atomic_store(&slots[pad].layers, std::shared_ptr<const PadLayers>{});
    std::atomic_store(&slots[pad].keygroup, std::shared_ptr<const KeygroupProgram>{});
    std::atomic_store(&slots[pad].sample, sample);
    slots[pad].start.store(0); slots[pad].end.store(1);
    // Only this pad changed. Never overwrite other pads in this sequence.
    captureSoundKitPad(activePattern.load(std::memory_order_relaxed), pad);
    publishTypedDrumKit();
    return true;
}

bool OpenSamplApp::installKeygroup(unsigned pad, int sequence, std::shared_ptr<const KeygroupProgram> program) {
    if (!program || !program->firstSample || pad >= slots.size()) return false;
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    if (sequence != activePattern.load() || editTakeActive() || captureState.load() != 0 ||
        std::atomic_load(&sequenceInstruments[size_t(sequence)])) return false;
    EditHistoryScope history(*this);
    auto& slot = slots[pad];
    std::atomic_store(&slot.layers, std::shared_ptr<const PadLayers>{});
    const auto& envelope = program->defaultEnvelope();
    slot.attack.store(envelope.attack);
    slot.decay.store(envelope.decay);
    slot.sustain.store(envelope.sustain);
    slot.release.store(envelope.release);
    slot.keygroupEnvelopeEdits.store(0);
    std::atomic_store(&slot.sample, program->firstSample);
    std::atomic_store(&slot.keygroup, std::move(program));
    slot.start.store(0.f);
    slot.end.store(1.f);
    slot.gated.store(true);
    slot.mono.store(false);
    slot.loop.store(false);
    captureSoundKitPad(sequence, pad);
    selectedPad.store(int(pad));
    return true;
}

void OpenSamplApp::loadSamples(std::atomic<int>* startupProgress) {
    if (startupProgress) startupProgress->store(36, std::memory_order_relaxed);
    const juce::File directory = sdRoot().getChildFile("SamplOS/Samples");
    for (unsigned pad = 0; pad < 128; ++pad) {
        const auto file = directory.getChildFile(juce::String::formatted("pad%02u.wav", pad + 1));
        if (file.existsAsFile()) assignFile(pad, file);
        if (startupProgress) startupProgress->store(36 + int((pad + 1) * 39 / 128), std::memory_order_relaxed);
    }
}
