// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/arrangement_wav_loader.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

void OpenSamplApp::audioPlaybackWorker() {
    // Keep one bounded window per active audio clip. Disk reads stay off the
    // real-time callback; publishing a complete immutable snapshot is atomic.
    std::vector<std::shared_ptr<const std::vector<AudioWindow>>> retired;
    while (!audioWorkerStop.load(std::memory_order_acquire)) {
        std::unique_lock<std::mutex> diskGuard(audioWorkerDiskMutex);
        if (sdDiskPaused.load(std::memory_order_acquire)) {
            diskGuard.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            continue;
        }
        retired.erase(std::remove_if(retired.begin(), retired.end(),
            [](const auto& snapshot) { return snapshot.use_count() == 1; }), retired.end());
        const auto clips = publishedPlaylist();
        const int64_t tick = audioWantedTick.load(std::memory_order_acquire);
        const float tempo = std::max(30.f, bpm.load(std::memory_order_relaxed));
        const auto cached = std::atomic_load(&audioWindows);
        auto next = std::make_shared<std::vector<AudioWindow>>();
        for (const auto& clip : *clips) {
            if (clip.kind != opensampl_playlist::Kind::Audio || clip.track < 0 ||
                clip.track >= arrangerTrackCount ||
                !allowsAudio(arrangerTrackType(clip.track)) ||
                tick < clip.position - 512 || tick >= clip.position + clip.length) continue;
            const int64_t local = std::max<int64_t>(0, tick - clip.position);
            const double sourceTick = opensampl_playlist::audioSourceTick(clip, double(local));
            if (sourceTick < 0.0) continue;
            const auto frameAtRate = [&](uint32_t rate) {
                return int64_t(sourceTick * 60.0 * rate / (1024.0 * tempo));
            };
            bool reused = false;
            if (cached) for (const auto& window : *cached) {
                const auto frame = frameAtRate(window.sampleRate);
                const auto end = window.firstFrame + int64_t(window.pcm->size() / 2);
                if (window.clipId == clip.id && window.source == clip.source &&
                    frame >= window.firstFrame && frame < end &&
                    (frame + window.sampleRate / 2 < end || uint64_t(end) >= window.sourceFrames)) {
                    next->push_back(window);
                    reused = true;
                    break;
                }
            }
            if (reused) continue;
            opensampl_stream::WavDescriptor source;
            if (!opensampl_arrangement::describeWav(clip.source, source)) continue;
            const int64_t frame = frameAtRate(source.sampleRate);
            const int64_t first = std::max<int64_t>(0, frame - source.sampleRate / 8);
            if (uint64_t(first) >= source.frames()) continue;
            const size_t count = size_t(std::min<uint64_t>(uint64_t(source.sampleRate) * 2, source.frames() - uint64_t(first)));
            auto pcm = std::make_shared<std::vector<float>>();
            if (!opensampl_stream::readFrames(source, uint64_t(first), count, *pcm)) continue;
            AudioWindow window;
            window.clipId = clip.id;
            window.firstFrame = first;
            window.sourceFrames = source.frames();
            window.sampleRate = source.sampleRate;
            window.source = clip.source;
            window.pcm = std::move(pcm);
            next->push_back(std::move(window));
        }
        const bool unchanged = cached && cached->size() == next->size() &&
            std::equal(cached->begin(), cached->end(), next->begin(), [](const auto& a, const auto& b) {
                return a.pcm == b.pcm;
            });
        if (!unchanged) {
            // Keep the last owner of old PCM on this thread, including when the
            // callback is still reading the previous snapshot during a swap.
            if (cached) retired.push_back(cached);
            std::shared_ptr<const std::vector<AudioWindow>> ready = std::move(next);
            std::atomic_store(&audioWindows, std::move(ready));
        }
        diskGuard.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
}

// Surface-thread only. Record can now prepare its own pattern clip instead
// of requiring the performer to place one manually with B1.
