// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/triad3_engine.h"
#include "opensampl/wav_attack_cache.h"
#include "opensampl/wav_multi_voice_scheduler.h"
#include <memory>
#include <string>
#include <vector>

namespace opensampl_xland {
struct Audio {
    std::vector<int16_t> pcm;
    unsigned channels = 1;
    std::shared_ptr<const opensampl_stream::WavDescriptor> source;
    size_t frames() const noexcept { return size_t(source->frames()); }
    size_t cachedFrames() const noexcept { return pcm.size() / channels; }
};
struct Region {
    std::shared_ptr<const Audio> audio;
    double rate = 44100;
    int root = 60, low = 0, high = 127, velocityLow = 1, velocityHigh = 127;
    size_t loopStart = 0, loopEnd = 0;
    float gain = 1.f, tune = 0.f;
};
struct Layer {
    std::string name;
    bool enabled = false, samples = false, oneShot = false;
    int low = 0, high = 127, tone = 0;
    float left = 0.f, right = 0.f, pitch = 0.f, velocity = .8f, cutoff = 16000.f;
    float attack = 5.f, decay = 900.f, sustain = .65f, release = 350.f;
    std::shared_ptr<const std::vector<Region>> regions;
};
struct Program {
    std::array<Layer, 4> layers {};
    float master = .5f, outputTrim = 1.f;
};
struct Voice {
    using Scheduler = opensampl_stream::WavMultiVoiceScheduler;
    struct Part {
        const Region* region = nullptr;
        size_t sourceFrames = 0, cachedFrames = 0;
        double position = 0., step = 0.;
        float level = 0.f, velocity = 0.f, attack = 0.f, decay = 0.f, release = 0.f;
        float left = 0.f, right = 0.f;
        float phase = 0.f, modPhase = 0.f, modStep = 0.f, transient = 1.f;
        float filter = 1.f, filteredL = 0.f, filteredR = 0.f;
        bool active = false, attackDone = false;
        int lane = -1;
        unsigned retry = 0;
        uint64_t requestedBlock = UINT64_MAX;
        Scheduler::View lease;
        float streamFade = 1.f;
    };
    std::array<Part, 4> parts {};
    Scheduler* stream = nullptr;

    void endBlock() noexcept {
        if (!stream) return;
        for (auto& part : parts) {
            if (part.lease.slot >= 0) stream->release(part.lease);
            part.lease = {};
        }
    }

    void releasePart(Part& part) noexcept {
        if (stream) {
            if (part.lease.slot >= 0) stream->release(part.lease);
            if (part.lane >= 0) stream->unclaim(part.lane);
        }
        part.lease = {};
        part.lane = -1;
        part.active = false;
    }

    void reset() noexcept {
        if (!stream) return;
        for (auto& part : parts) releasePart(part);
        stream = nullptr;
    }

    void request(Part& part, uint64_t frame) noexcept {
        const auto block = frame / Scheduler::kFramesPerBlock;
        if (part.lane < 0 || frame >= part.sourceFrames || block == part.requestedBlock) return;
        stream->request(size_t(part.lane), frame);
        part.requestedBlock = block;
    }

    void claim(Part& part, const Audio& audio, uint64_t frame) noexcept {
        part.lane = stream->claim(audio.source, frame);
        if (part.lane >= 0) part.requestedBlock = frame / Scheduler::kFramesPerBlock;
    }

    bool readFrame(Part& part, const Audio& audio, size_t frame, float& left, float& right) noexcept {
        if (frame < part.cachedFrames) {
            const size_t offset = frame * audio.channels;
            left = audio.pcm[offset] * (1.f / 32768.f);
            right = audio.pcm[offset + audio.channels - 1] * (1.f / 32768.f);
            return true;
        }
        if (!stream) return false;
        if (part.lease.slot < 0 || frame < part.lease.start || frame - part.lease.start >= part.lease.frames) {
            if (part.retry) { --part.retry; return false; }
            if (part.lease.slot >= 0) stream->release(part.lease);
            const bool claimed = part.lane < 0;
            if (claimed) claim(part, audio, frame);
            part.lease = part.lane >= 0 ? stream->acquire(size_t(part.lane), frame, audio.source.get())
                                        : Scheduler::View{};
            if (part.lease.slot < 0) {
                if (!claimed) {
                    part.requestedBlock = UINT64_MAX;
                    request(part, frame);
                }
                part.retry = 31;
                return false;
            }
        }
        const size_t offset = 2 * (frame - part.lease.start);
        left = part.lease.stereo[offset];
        right = part.lease.stereo[offset + 1];
        const auto blockEnd = part.lease.start + part.lease.frames;
        if (blockEnd - frame <= 1024) request(part, blockEnd);
        return true;
    }

    bool start(const Program& program, int note, int velocity, float rate, Scheduler* scheduler = nullptr) noexcept {
        reset();
        parts = {};
        stream = scheduler;
        bool any = false;
        for (size_t i = 0; i < parts.size(); ++i) {
            auto& part = parts[i];
            const auto& layer = program.layers[i];
            if (!layer.enabled || note < layer.low || note > layer.high) continue;
            if (layer.samples) {
                if (!layer.regions) continue;
                const int key = std::clamp(note + int(std::lround(layer.pitch)), 0, 127);
                int best = 100000000;
                for (const auto& region : *layer.regions) {
                    const int velGap = std::max({0, region.velocityLow - velocity, velocity - region.velocityHigh});
                    const int keyGap = std::max({0, region.low - key, key - region.high});
                    const int score = velGap * 16384 + keyGap * 128 + std::abs(key - region.root);
                    if (score < best) { best = score; part.region = &region; }
                }
                if (!part.region) continue;
                const auto& audio = *part.region->audio;
                part.sourceFrames = audio.frames();
                part.cachedFrames = audio.cachedFrames();
                if (part.sourceFrames < 2) continue;
                if (stream && part.sourceFrames > part.cachedFrames) claim(part, audio, part.cachedFrames);
                part.step = part.region->rate / rate * std::exp2((note - part.region->root +
                    layer.pitch + part.region->tune * .01f) / 12.f);
            } else {
                part.step = std::clamp(440. * std::exp2((note + layer.pitch - 69) / 12.f) / rate, .0001, .20);
                const float ratio = layer.tone == 11 ? 2.76f : layer.tone == 6 ? .5f :
                    layer.tone <= 2 ? 2.f : 1.004f;
                part.modStep = std::min(.45f, float(part.step) * ratio);
                part.modPhase = .17f;
            }
            part.velocity = (1.f - layer.velocity) + layer.velocity * velocity / 127.f;
            part.attack = 1000.f / (rate * std::max(1.f, layer.attack));
            part.decay = (1.f - layer.sustain) * 1000.f / (rate * std::max(1.f, layer.decay));
            part.release = std::exp(-6.9f * 1000.f / (rate * std::max(10.f, layer.release)));
            part.filter = 1.f - std::exp(-6.283185f * std::clamp(layer.cutoff, 20.f, rate * .45f) / rate);
            part.active = any = true;
        }
        return any;
    }

    bool mix(const Program& program, const float* controls, bool released, float& left, float& right) noexcept {
        bool any = false;
        for (size_t i = 0; i < parts.size(); ++i) {
            auto& part = parts[i];
            if (!part.active) continue;
            const auto& layer = program.layers[i];
            const bool release = released && !layer.oneShot;
            if (release) {
                part.level *= part.release;
                if (part.level < .001f) { releasePart(part); continue; }
            } else if (!part.attackDone) {
                part.level = std::min(1.f, part.level + part.attack);
                part.attackDone = part.level >= 1.f;
            } else part.level = std::max(layer.sustain, part.level - part.decay);

            float l, r;
            if (part.region) {
                const auto& region = *part.region;
                const auto& audio = *region.audio;
                const auto frames = part.sourceFrames;
                const bool loop = region.loopEnd && !release && !layer.oneShot;
                if (loop && part.position >= double(region.loopEnd))
                    part.position = double(region.loopStart) + std::fmod(part.position - region.loopStart,
                        double(region.loopEnd - region.loopStart));
                if (part.position >= double(frames - 1)) { releasePart(part); continue; }
                const auto at = size_t(part.position);
                const auto next = loop && at + 1 >= region.loopEnd ? region.loopStart : at + 1;
                const auto fraction = float(part.position - at);
                const float edge = std::min({1.f, float(part.position / 32.),
                    loop ? 1.f : float((frames - part.position) / 32.)});
                float l0 = 0.f, r0 = 0.f, l1 = 0.f, r1 = 0.f;
                if (readFrame(part, audio, at, l0, r0) &&
                    (fraction == 0.f || readFrame(part, audio, next, l1, r1))) {
                    part.streamFade = std::min(1.f, part.streamFade + .03125f);
                    const float gain = edge * region.gain * .5f * part.streamFade;
                    l = (l0 + (l1 - l0) * fraction) * gain;
                    r = (r0 + (r1 - r0) * fraction) * gain;
                } else {
                    part.streamFade = std::max(0.f, part.streamFade - .03125f);
                    l = part.filteredL * part.streamFade;
                    r = part.filteredR * part.streamFade;
                }
                part.position += part.step;
            } else {
                using triad3::Wave;
                constexpr Wave a[] {Wave::Sine, Wave::Sine, Wave::Sine, Wave::Saw, Wave::Saw, Wave::Saw,
                                    Wave::Triangle, Wave::Pulse, Wave::Saw, Wave::Triangle, Wave::Saw, Wave::Sine};
                constexpr Wave b[] {Wave::Sine, Wave::Sine, Wave::Sine, Wave::Saw, Wave::Saw, Wave::Pulse,
                                    Wave::Sine, Wave::Triangle, Wave::Pulse, Wave::Sine, Wave::Pulse, Wave::Sine};
                const float mod = triad3::waveSample(b[layer.tone], part.modPhase, part.modStep, .5f);
                const float inc = float(part.step);
                float oscillation;
                if (layer.tone == 0 || layer.tone == 1 || layer.tone == 11) {
                    const float depth = layer.tone == 0 ? .22f : layer.tone == 1 ? .65f : .45f;
                    oscillation = std::sin((part.phase + mod * depth * part.transient) * 6.283185f) *
                        (.3f + .7f * part.transient);
                } else {
                    oscillation = .6f * triad3::waveSample(a[layer.tone], part.phase, inc, .5f) + .4f * mod;
                    if (layer.tone == 7) oscillation *= .15f + .85f * part.transient;
                }
                part.transient *= .999919f;
                part.phase += inc; if (part.phase >= 1.f) part.phase -= 1.f;
                part.modPhase += part.modStep; if (part.modPhase >= 1.f) part.modPhase -= 1.f;
                l = r = .25f * oscillation;
            }
            const float* adjust = controls + i * 3;
            const float filter = std::min(1.f, part.filter * (.15f + 1.7f * adjust[2]));
            part.filteredL += filter * (l - part.filteredL);
            part.filteredR += filter * (r - part.filteredR);
            const float gain = part.level * part.velocity * program.master * (2.f * adjust[0]);
            const float pan = 2.f * adjust[1] - 1.f;
            left += part.filteredL * gain * layer.left * (1.f - std::max(0.f, pan));
            right += part.filteredR * gain * layer.right * (1.f + std::min(0.f, pan));
            any = true;
        }
        return any;
    }
};
} // namespace opensampl_xland
