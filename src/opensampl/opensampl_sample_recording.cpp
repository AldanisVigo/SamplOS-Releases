// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <limits>
#include <cctype>

namespace {
void put16(std::ostream& out, uint16_t n) { const char b[] = {char(n), char(n >> 8)}; out.write(b, 2); }
void put32(std::ostream& out, uint32_t n) { put16(out, uint16_t(n)); put16(out, uint16_t(n >> 16)); }
void writeStereoPcm16Header(std::ostream& out, uint32_t bytes) {
    out.write("RIFF", 4); put32(out, bytes + 36); out.write("WAVEfmt ", 8);
    put32(out, 16); put16(out, 1); put16(out, 2); put32(out, audio_rate);
    put32(out, audio_rate * 4); put16(out, 4); put16(out, 16);
    out.write("data", 4); put32(out, bytes);
}

} // namespace

bool OpenSamplApp::startArrangerVocalTake() {
    if (captureState.load(std::memory_order_acquire) != 0) return false;
    int track = playlistTrack.load();
    if (!allowsAudio(arrangerTrackType(track))) {
        track = 0;
        while (track < arrangerTrackCount && !allowsAudio(arrangerTrackType(track))) ++track;
        if (track == arrangerTrackCount) {
            track = 0;
            for (; track < arrangerTrackCount; ++track)
                if (std::none_of(playlist.clips().begin(), playlist.clips().end(),
                    [track](const auto& clip) { return clip.track == track; })) break;
        }
    }
    if (track == arrangerTrackCount) {
        arrangerRecordError.store("NO TRACK AVAILABLE FOR AUDIO");
        notice.store(2);
        return false;
    }
    if (!startStream()) {
        arrangerRecordError.store("CAN'T WRITE TO SD CARD");
        notice.store(2);
        return false;
    }
    arrangerRecordError.store(nullptr);
    if (arrangerTrackType(track) != flexibleTrack) playlistTrackTypes[size_t(track)].store(2);
    playlistTrack.store(track);
    const bool punchIn = playing.load(std::memory_order_acquire);
    const int64_t queuedSeek = punchIn ? -1 : arrangerSeekTick.exchange(-1);
    const int64_t requestedTick = punchIn ? midiAbsoluteTick.load() : queuedSeek >= 0 ? queuedSeek :
        int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
    const int64_t tick = arrangerRecordStartTick(requestedTick);
    const bool continuePlaying = punchIn && tick == requestedTick;
    arrangerCaptureEndTick.store(arrangerLoopEnabled.load() ? arrangerLoopEndTick() : 0);
    notice.store(0);
    arrangerCaptureTrack.store(track);
    arrangerCaptureTick.store(tick);
    arrangerCaptureBpm.store(bpm.load());
    capturedFrames.store(0);
    arrangerVocalPositioned.store(continuePlaying);
    arrangerCapture.store(true);
    playlistMode.store(true);
    captureState.store(1, std::memory_order_release);
    if (!continuePlaying) {
        arrangerVocalStartTick.store(tick, std::memory_order_release);
        playing.store(true, std::memory_order_release);
    }
    return true;
}

bool OpenSamplApp::startStream() {
    finishStream();
    const juce::File dir = sdRoot().getChildFile("SamplOS/Recordings");
    if (!dir.createDirectory()) return false;
    streamPath = dir.getNonexistentChildFile("Recording", ".wav", true).getFullPathName().toStdString();
    streamRing.reset();
    streamWritten = 0;
    streamFailed.store(false); streamStop.store(false);
    // Open and reserve header before arming audio; never perform file I/O in render().
    auto out = std::make_shared<std::ofstream>(streamPath, std::ios::binary | std::ios::trunc);
    if (!*out) return false;
    writeStereoPcm16Header(*out, 0);
    if (!*out) return false;
    streamThread = std::thread([this, out]() {
        std::vector<int16_t> chunk(8192 * 2);
        uint64_t written = 0;
        while (true) {
            // Observe stop before checking the queue so the callback's final
            // publication is visible before an empty queue ends the take.
            const bool stopping = streamStop.load(std::memory_order_acquire);
            const size_t frames = streamRing.pop(chunk.data(), chunk.size() / 2);
            if (!frames) {
                if (stopping) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            // PCM16 stereo RIFF has a ~4GB limit.
            if (written + frames > (uint64_t(UINT32_MAX) - 36) / 4) {
                streamFailed.store(true);
                break;
            }
            out->write(reinterpret_cast<const char*>(chunk.data()), std::streamsize(frames*4));
            if (!*out) { streamFailed.store(true); break; }
            written += frames;
        }
        if (!streamFailed.load() && written) {
            out->seekp(0);
            writeStereoPcm16Header(*out, uint32_t(written * 4));
        }
        out->close();
        if (!*out || !written) streamFailed.store(true);
        streamWritten = written;
    });
    return true;
}

void OpenSamplApp::finishStream() {
    streamStop.store(true, std::memory_order_release);
    if (streamThread.joinable()) streamThread.join();
}

bool OpenSamplApp::requestCaptureStop() noexcept {
    int active = 1;
    return captureState.compare_exchange_strong(active, 2, std::memory_order_release,
                                                std::memory_order_relaxed);
}

void OpenSamplApp::saveRecording() {
    if (captureState.load(std::memory_order_acquire) != 3) return;
    const size_t frames = capturedFrames.load(std::memory_order_acquire);
    if (arrangerCapture.load(std::memory_order_acquire)) {
        finishStream();
        const uint64_t streamed = streamWritten;
        if (streamFailed.load() || !streamed) { arrangerCapture.store(false); notice.store(2); return; }
        const int track = arrangerCaptureTrack.load();
        const float tempo = arrangerCaptureBpm.load();
        const int64_t length = std::max<int64_t>(1, int64_t(std::llround(
            double(streamed) * double(tempo) * 1024.0 / (60.0 * double(audio_rate)))));
        opensampl_playlist::Clip clip;
        clip.kind = opensampl_playlist::Kind::Audio;
        clip.track = track;
        clip.source = streamPath;
        clip.position = arrangerCaptureTick.load();
        const int64_t end = arrangerCaptureEndTick.load();
        clip.length = end > clip.position ? std::min(length, end - clip.position) : length;
        clip.sourceLength = length;
        clip.loopLength = clip.length;
        arrangerCapture.store(false);
        const auto id = playlist.add(std::move(clip));
        if (id) { playlistSelected.store(id); publishPlaylist(); page.store(7); notice.store(1); }
        else notice.store(2);
        return;
    }
    if (rollingCapture.recording()) {
        rollingCapture.prepareAssignment(frames);
        return;
    }
    if (!frames || frames > size_t(audio_rate) * 30) { notice.store(2); return; }
    const juce::File directory = sdRoot().getChildFile("SamplOS/Recordings");
    if (!directory.createDirectory()) { notice.store(2); return; }
    const auto file = directory.getNonexistentChildFile("Recording", ".wav", true);
    std::ofstream out(file.getFullPathName().toStdString(), std::ios::binary | std::ios::trunc);
    if (!out || frames > (std::numeric_limits<uint32_t>::max() - 44u) / 4u) { notice.store(2); return; }
    writeStereoPcm16Header(out, uint32_t(frames * 4));
    for (size_t i = 0; i < frames * 2; ++i) {
        const float v = std::clamp(captureBuffer[i], -1.0f, 1.0f);
        put16(out, uint16_t(int16_t(std::lrint(v * 32767.0f))));
    }
    out.close();
    if (out.good()) { scanBrowser(); notice.store(1); }
    else notice.store(2);
}
