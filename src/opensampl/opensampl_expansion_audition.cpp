// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"

namespace {
constexpr int previewReleaseFrames = 128;
}

void OpenSamplApp::clearExpansionPadPreview() {
    expansionPadPreparation.reset();
    expansionWaitingPad.reset();
    expansionHeldPad.fill(-1);
    expansionPadUnavailable = false;
    if (auto previous = std::atomic_exchange(&expansionPadKit, std::shared_ptr<const ExpansionPadKit>{}))
        expansionRetiredPadKits.push_back(std::move(previous));
}

void OpenSamplApp::queueExpansionPad(ExpansionPadEvent event) {
    const unsigned write = expansionPadWrite.load(std::memory_order_relaxed);
    if (write - expansionPadRead.load(std::memory_order_acquire) == expansionPadEvents.size()) return;
    expansionPadEvents[write % expansionPadEvents.size()] = event;
    expansionPadWrite.store(write + 1, std::memory_order_release);
}

void OpenSamplApp::auditionExpansionPad(const SurfaceEvent& event) {
    if (expansionRows.empty() || expansionPadUnavailable) return;
    const auto pad = uint8_t(expansionPreviewBank.load() * 16 + event.pad);
    const auto kit = std::atomic_load(&expansionPadKit);
    if (kit && !(*kit->sounds)[pad].sample) return;

    expansionHeldPad[size_t(event.pad)] = pad;
    const ExpansionPadEvent hit {expansionRevision, pad, event.midi.value};
    requestFilePreview();
    std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
    if (kit) queueExpansionPad(hit);
    else {
        expansionWaitingPad = hit;
        expansionPadPrepareAfter = {};
        expansionStatus = "Preparing pad preview...";
    }
}

void OpenSamplApp::startExpansionPad(const ExpansionPadEvent& event) {
    const auto& pad = (*expansionAudioKit->sounds)[event.pad];
    if (!event.velocity) {
        for (auto& voice : expansionPreviewVoices)
            if (voice.sample && voice.pad == event.pad && voice.gated && voice.release < 0)
                voice.release = previewReleaseFrames;
        return;
    }
    if (!pad.sample || pad.muted) return;
    std::array<size_t, 4> eligible {};
    unsigned count = 0;
    const LayerPlay mode = pad.layers ? pad.layers->mode : LayerPlay::Velocity;
    const PadLayer defaultLayer;
    const auto layerAt = [&](size_t index) -> const PadLayer& {
        return pad.layers ? pad.layers->layers[index] : defaultLayer;
    };
    for (size_t i = 0; i < eligible.size(); ++i) {
        const auto& layer = layerAt(i);
        if (layer.muted || (i != 0 && !layer.sample)) continue;
        if (mode == LayerPlay::Velocity && (event.velocity < layer.low || event.velocity > layer.high)) continue;
        eligible[count++] = i;
    }
    if (!count) return;
    unsigned first = 0, last = count;
    if (mode == LayerPlay::Cycle) {
        auto& next = expansionPreviewCycles[event.pad];
        first = next % count;
        next = uint8_t((first + 1) % count);
        last = first + 1;
    } else if (mode == LayerPlay::Random) {
        expansionPreviewRandom ^= expansionPreviewRandom << 13;
        expansionPreviewRandom ^= expansionPreviewRandom >> 17;
        expansionPreviewRandom ^= expansionPreviewRandom << 5;
        first = expansionPreviewRandom % count;
        last = first + 1;
    }
    for (auto& voice : expansionPreviewVoices) {
        if (voice.sample && voice.release < 0 && ((pad.mono && voice.pad == event.pad) ||
            (pad.muteGroup && voice.muteGroup == pad.muteGroup))) voice.release = previewReleaseFrames;
    }
    for (unsigned n = first; n < last; ++n) {
        const auto index = eligible[n];
        const auto& layer = layerAt(index);
        const auto* sample = index == 0 ? pad.sample.get() : layer.sample.get();
        if (!sample->frames()) continue;
        auto free = std::find_if(expansionPreviewVoices.begin(), expansionPreviewVoices.end(),
                                 [](const auto& voice) { return !voice.sample; });
        if (free == expansionPreviewVoices.end())
            free = std::max_element(expansionPreviewVoices.begin(), expansionPreviewVoices.end(),
                [](const auto& a, const auto& b) { return a.age < b.age; });

        const float start = index == 0 ? pad.start : layer.start;
        const float end = index == 0 ? pad.end : layer.end;
        const bool reverse = index == 0 ? pad.reverse : layer.reverse;
        const size_t frames = sample->frames();
        const auto begin = size_t(start * (frames - 1));
        const auto finish = std::min(frames, std::max(begin + 1, size_t(std::ceil(end * frames))));
        const double tune = pad.pitch + pad.fineTune / 100.0 + layer.tune;
        const double step = std::exp2(tune / 12.0) * sample->rate / audio_rate * (reverse ? -1.0 : 1.0);
        const float pan = std::clamp(pad.pan + layer.pan, -1.f, 1.f);
        const float gain = pad.gain * layer.gain * event.velocity / 127.f;
        *free = {sample, double(reverse ? finish - 1 : begin), step, begin, finish,
                 gain * (1.f - std::max(0.f, pan)), gain * (1.f + std::min(0.f, pan)),
                 0, -1, event.pad, uint8_t(pad.muteGroup), pad.gated};
    }
}

void OpenSamplApp::mixExpansionPads(int32_t* output, unsigned frames) {
    const auto kit = page.load(std::memory_order_relaxed) == 5 ? std::atomic_load(&expansionPadKit) : nullptr;
    if (kit != expansionAudioKit) {
        expansionPreviewVoices.fill({});
        expansionPreviewCycles.fill(0);
        expansionAudioKit = kit;
    }
    unsigned read = expansionPadRead.load(std::memory_order_relaxed);
    const unsigned write = expansionPadWrite.load(std::memory_order_acquire);
    for (; read != write; ++read) {
        const auto event = expansionPadEvents[read % expansionPadEvents.size()];
        if (kit && event.revision == kit->revision) startExpansionPad(event);
    }
    expansionPadRead.store(read, std::memory_order_release);
    if (!kit) return;

    std::array<float, audio_frames * 2> mixed {};
    bool sounding = false;
    for (auto& voice : expansionPreviewVoices) {
        if (!voice.sample) continue;
        sounding = true;
        for (unsigned frame = 0; frame < frames; ++frame) {
            if (voice.position < double(voice.begin) || voice.position >= double(voice.end) || voice.release == 0) {
                voice.sample = nullptr;
                break;
            }
            const auto index = size_t(voice.position);
            const auto next = std::min(index + 1, voice.end - 1);
            const float fraction = float(voice.position - index);
            float envelope = std::min(1.f, float(++voice.age) / 24.f);
            const double remaining = voice.step < 0.0 ? voice.position - voice.begin + 1.0 :
                voice.end - voice.position;
            envelope *= float(std::min(1.0, remaining / (std::abs(voice.step) * 48.0)));
            if (voice.release > 0) envelope *= float(voice.release--) / previewReleaseFrames;
            const auto& pcm = voice.sample->stereo;
            const float l = pcm[index * 2], r = pcm[index * 2 + 1];
            mixed[frame * 2] += (l + (pcm[next * 2] - l) * fraction) * voice.left * envelope;
            mixed[frame * 2 + 1] += (r + (pcm[next * 2 + 1] - r) * fraction) * voice.right * envelope;
            voice.position += voice.step;
        }
    }
    if (!sounding) return;
    const double gain = double(previewVolume.load(std::memory_order_relaxed)) *
        master.load(std::memory_order_relaxed) * 2147483647.0;
    for (unsigned i = 0; i < frames * 2; ++i)
        output[i] = int32_t(std::clamp(output[i] + mixed[i] * gain, -2147483647.0, 2147483647.0));
}
