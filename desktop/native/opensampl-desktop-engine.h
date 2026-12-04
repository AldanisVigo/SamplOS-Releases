// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/arrangement_command_queue.h"
#include "opensampl/arrangement_snapshot_mailbox.h"
#include <array>
#include <atomic>

namespace studio {
using namespace opensampl_arrangement;

class Engine {
public:
    struct Channel {
        std::atomic<float> trim{1.f}, balance{0.f}, peak{0.f}, peakLeft{0.f}, peakRight{0.f};
        std::atomic<bool> mute{false}, solo{false};
    };
    std::array<Channel, 64> mixer;

    // The device callback must be detached while replacing or preparing a session.
    void install(std::shared_ptr<const Arrangement> arrangement, int tempo,
                 std::map<std::string, AudioAsset> assets, int64_t end = 0,
                 int64_t loopStart = -1, int64_t loopEnd = -1,
                 std::shared_ptr<const DrumRenderer::SourceKitMap> kits = {},
                 const std::map<std::pair<int, std::string>, triad3::Patch>& patches = {}) {
        TransportCommand discarded;
        while (commands.pop(discarded)) {}
        transport = std::make_unique<ArrangementTransport>(rate.load());
        revisions = std::make_unique<ArrangementSnapshotMailbox>();
        appliedRevision = -1;
        for (auto& [id, asset] : assets)
            transport->audioMixer().setAudioAsset(id, std::move(asset));
        transport->audioMixer().drumKits().setSourceKitSnapshot(std::move(kits));
        for (const auto& [key, patch] : patches)
            transport->audioMixer().instruments().addSourceInstrument(key.first, key.second, patch);
        for (auto& channel : mixer) {
            channel.trim.store(1.f);
            channel.balance.store(0.f);
            channel.peak.store(0.f);
            channel.peakLeft.store(0.f);
            channel.peakRight.store(0.f);
            channel.mute.store(false);
            channel.solo.store(false);
        }
        if (arrangement) {
            auto routing = std::make_shared<Arrangement>(*arrangement);
            for (auto& track : routing->tracks) {
                auto& channel = mixer[size_t(track.id)];
                channel.trim.store(track.gain);
                channel.balance.store(track.pan);
                track.gain = 1.f;
                track.pan = 0.f;
                channel.mute.store(track.mute);
                channel.solo.store(track.solo);
                track.mute = track.solo = false;
            }
            transport->audioMixer().setTrackProcessorWhileStopped(
                [](void* context, int track, float& left, float& right) {
                    static_cast<Engine*>(context)->mixTrack(track, left, right);
                }, this);
            transport->setArrangement(std::move(routing));
        }
        transport->setBpm(tempo);
        producedSignal.store(false);
        bpm = tempo;
        endTick.store(end);
        loopStartTick = loopStart;
        loopEndTick = loopEnd;
        publishPosition();
    }

    void prepare(double deviceRate) {
        rate.store(int(std::lround(deviceRate)));
        transport->setSampleRate(rate.load());
        transport->pause();
        publishPosition();
    }

    bool updateArrangement(const Arrangement& arrangement, int64_t end) {
        auto snapshot = std::make_shared<Arrangement>(arrangement);
        for (auto& track : snapshot->tracks) {
            track.gain = 1.f;
            track.pan = 0.f;
            track.mute = track.solo = false;
        }
        if (!revisions->publish(std::move(snapshot))) return false;
        endTick.store(end);
        return true;
    }

    bool send(TransportCommand message) { return commands.push(message); }

    void render(float* const* channels, int count, int frames) {
        const int revision = revisions->revision();
        if (revision != appliedRevision) {
            const auto frame = transport->positionFrames();
            transport->setArrangementView(revisions->atRevision(revision));
            transport->seek(frame);
            revisions->acknowledge(revision);
            appliedRevision = revision;
        }
        commands.drain(*transport);
        hasSolo = false;
        for (size_t i = 0; i < mixer.size(); ++i) {
            const auto& channel = mixer[i];
            const float trim = channel.trim.load(std::memory_order_relaxed);
            const float balance = channel.balance.load(std::memory_order_relaxed);
            leftGain[i] = trim * std::sqrt(1.f - balance);
            rightGain[i] = trim * std::sqrt(1.f + balance);
            muted[i] = channel.mute.load(std::memory_order_relaxed);
            soloed[i] = channel.solo.load(std::memory_order_relaxed);
            hasSolo = hasSolo || soloed[i];
        }
        leftPeaks.fill(0.f);
        rightPeaks.fill(0.f);
        int offset = 0;
        const auto end = toFrame(loopEndTick >= 0 ? loopEndTick : endTick.load());
        const auto loopStart = toFrame(loopStartTick);
        while (offset < frames) {
            if (transport->isPlaying() && transport->positionFrames() >= end) {
                if (loopStartTick >= 0 && loopStart < end) transport->seek(loopStart);
                else transport->pause();
            }
            int block = std::min(frames - offset, int(buffer.size() / 2));
            if (transport->isPlaying())
                block = int(std::min<int64_t>(block, end - transport->positionFrames()));
            transport->process(buffer.data(), block);
            if (!producedSignal.load(std::memory_order_relaxed) &&
                std::any_of(buffer.begin(), buffer.begin() + block * 2,
                            [](float value) { return std::abs(value) > 0.0001f; }))
                producedSignal.store(true, std::memory_order_relaxed);
            for (int channel = 0; channel < count; ++channel)
                if (channels[channel])
                    for (int frame = 0; frame < block; ++frame)
                        channels[channel][offset + frame] = channel < 2 ? buffer[size_t(frame * 2 + channel)] : 0.f;
            offset += block;
        }
        for (size_t i = 0; i < mixer.size(); ++i) {
            mixer[i].peak.store(std::max(leftPeaks[i], rightPeaks[i]), std::memory_order_relaxed);
            mixer[i].peakLeft.store(leftPeaks[i], std::memory_order_relaxed);
            mixer[i].peakRight.store(rightPeaks[i], std::memory_order_relaxed);
        }
        publishPosition();
    }

    std::atomic<int> rate{48000};
    std::atomic<int64_t> position{0};
    std::atomic<bool> playing{false}, producedSignal{false};

private:
    void mixTrack(int track, float& left, float& right) {
        const auto channel = size_t(track);
        if (muted[channel] || (hasSolo && !soloed[channel])) {
            left = right = 0.f;
            return;
        }
        left *= leftGain[channel];
        right *= rightGain[channel];
        leftPeaks[channel] = std::max(leftPeaks[channel], std::abs(left));
        rightPeaks[channel] = std::max(rightPeaks[channel], std::abs(right));
    }

    int64_t toFrame(int64_t tick) const {
        const auto frames = static_cast<long double>(tick) * rate.load() * 60 /
                            (bpm * opensampl_playlist::ticksPerBeat);
        return frames >= static_cast<long double>(INT64_MAX) ? INT64_MAX : int64_t(frames);
    }

    void publishPosition() {
        position.store(transport->positionFrames());
        playing.store(transport->isPlaying());
    }

    std::unique_ptr<ArrangementTransport> transport = std::make_unique<ArrangementTransport>();
    ArrangementCommandQueue commands;
    int bpm = 120;
    std::atomic<int64_t> endTick{0};
    int64_t loopStartTick = -1, loopEndTick = -1;
    std::unique_ptr<ArrangementSnapshotMailbox> revisions = std::make_unique<ArrangementSnapshotMailbox>();
    int appliedRevision = -1;
    std::array<float, 64> leftGain{}, rightGain{}, leftPeaks{}, rightPeaks{};
    std::array<bool, 64> muted{}, soloed{};
    bool hasSolo = false;
    std::array<float, 512> buffer{};
};
}
