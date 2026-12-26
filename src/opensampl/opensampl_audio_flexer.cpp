// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"
#include "opensampl/flexer_patterns.h"

using opensampl_flexer::flexerPatterns;

void OpenSamplApp::processFlexerFrame(float& left, float& right, const Sample* scratchSampleForBlock, bool scratchSampleModeForBlock,
                                       float flexerBypassTarget, float flexerBypassStep, float flexerSpeedSlew) {
    // Flexer turntable engine: two independent, tempo-synchronised curves.
    // The platter curve controls the fractional read-head velocity (negative
    // means reverse); the fader curve controls crossfader amplitude.
    // Factory phrases are original turntablist-inspired gestures.
    const uint32_t ringMask = uint32_t(flexerRingL.size() - 1);
    flexerRingL[flexerWrite & ringMask] = left;
    flexerRingR[flexerWrite & ringMask] = right;
    // Activate queued pad only when the transport crosses the next beat.
    // No allocations or locks in the audio callback.
    const int queuedPad = flexerQueuedPad.load(std::memory_order_acquire);
    if (queuedPad >= 0 && playing.load(std::memory_order_relaxed) &&
        midiAbsoluteTick.load(std::memory_order_acquire) >=
            flexerQueuedTick.load(std::memory_order_acquire)) {
        if (flexerQueuedPad.exchange(-1, std::memory_order_acq_rel) == queuedPad)
            flexerPad.store(queuedPad, std::memory_order_release);
    }
    const int flexPad = mixFxStopped ? -1 : flexerPad.load(std::memory_order_relaxed);
    if (scratchSampleModeForBlock != flexerLastSampleMode) {
        flexerLastSampleMode = scratchSampleModeForBlock;
        flexerSampleHead = 0.0;
        flexerAttack = 0.f;
        flexerLastSpeed = 0.f;
    }
    if (flexPad != flexerLastPad) {
        flexerPhase = 0;
        flexerLastPad = flexPad;
        flexerReadHead = double(flexerWrite) - double(std::min<int>(8192, int(audio_rate / 8)));
        flexerAttack = 0.f;
        flexerLastSpeed = 0.f;
        flexerLastGate = 0.f;
        flexerSampleHead = 0.0;
    }
    flexerBypassMix += std::clamp(flexerBypassTarget - flexerBypassMix,
                                 -flexerBypassStep, flexerBypassStep);
    if (flexPad >= 0 && flexPad < 128) {
        // Every factory pattern is one complete 4-beat phrase (one 4/4 bar).
        // Sixteen gesture positions span that bar; holding a pad repeats
        // the same fader and platter curves from beat 1 after beat 4.
        const float tempo = std::max(30.f, float(bpm.load(std::memory_order_relaxed)));
        const uint32_t phraseFrames = std::max(256u, uint32_t(float(audio_rate) * 60.f / tempo * 4.f));
        const uint32_t phase = flexerPhase;
        flexerPhase = (flexerPhase + 1u) % phraseFrames;
        const float stepPosition = 16.f * float(phase) / float(phraseFrames);
        const float targetSpeed = std::clamp(flexerPatterns.platterAt(flexPad, stepPosition), -3.5f, 3.5f);
        flexerLastSpeed += (targetSpeed - flexerLastSpeed) * flexerSpeedSlew;
        flexerReadHead += double(flexerLastSpeed);

        // The source is a live master-mix history, not an infinite record.
        // Keep the head safely behind the write pointer and avoid hard
        // boundary pinning, which previously produced audible flat spots.
        const double minimumDelay = double(std::max(64, int(audio_rate / 100))); // 10 ms
        const double maximumDelay = double(flexerRingL.size() - 128);
        const double write = double(flexerWrite);
        double delay = write - flexerReadHead;
        if (delay < minimumDelay) {
            flexerReadHead = write - minimumDelay;
            if (flexerLastSpeed > 0.f) flexerLastSpeed = 0.f;
        } else if (delay > maximumDelay) {
            flexerReadHead = write - maximumDelay;
            if (flexerLastSpeed < 0.f) flexerLastSpeed = 0.f;
        }
        // Four-point cubic interpolation avoids harsh high-frequency
        // artifacts when the platter moves slowly or in reverse.
        const int64_t readIndex = int64_t(std::floor(flexerReadHead));
        const float t = float(flexerReadHead - double(readIndex));
        const auto interpolate = [ringMask, readIndex, t](const auto& ring) {
            const float p0 = ring[uint32_t(readIndex - 1) & ringMask];
            const float p1 = ring[uint32_t(readIndex) & ringMask];
            const float p2 = ring[uint32_t(readIndex + 1) & ringMask];
            const float p3 = ring[uint32_t(readIndex + 2) & ringMask];
            const float a = -0.5f*p0 + 1.5f*p1 - 1.5f*p2 + 0.5f*p3;
            const float b = p0 - 2.5f*p1 + 2.f*p2 - 0.5f*p3;
            const float c = -0.5f*p0 + 0.5f*p2;
            return ((a*t + b)*t + c)*t + p1;
        };
        float scratchL = interpolate(flexerRingL);
        float scratchR = interpolate(flexerRingR);
        if (scratchSampleModeForBlock) {
            // Sample rate compensation and fractional bidirectional playback.
            // Wrapping, rather than pinning, avoids the live-buffer boundary.
            const double count = double(scratchSampleForBlock->frames());
            flexerSampleHead += double(flexerLastSpeed) *
                (scratchSampleForBlock->rate / double(audio_rate));
            if (flexerSampleHead < 0.0 || flexerSampleHead >= count) {
                flexerSampleHead = std::fmod(flexerSampleHead, count);
                if (flexerSampleHead < 0.0) flexerSampleHead += count;
            }
            const size_t i = size_t(flexerSampleHead);
            const size_t j = (i + 1) % size_t(count);
            const float blend = float(flexerSampleHead - double(i));
            const auto& pcm = scratchSampleForBlock->stereo;
            scratchL = pcm[i*2] + (pcm[j*2] - pcm[i*2]) * blend;
            scratchR = pcm[i*2+1] + (pcm[j*2+1] - pcm[i*2+1]) * blend;
        }
        // A short click-free onset is independent of the authored fader
        // envelope, which retains fast, crisp cuts for chirps and crabs.
        flexerAttack = std::min(1.f, flexerAttack + 1.f / (0.002f * float(audio_rate)));
        const float targetGate = flexerPatterns.faderAt(flexPad, stepPosition);
        const float gateSlew = 1.f - std::exp(-1.f / (0.00035f * float(audio_rate)));
        flexerLastGate += (targetGate - flexerLastGate) * gateSlew;
        const float wet = flexerBypassMix *
            std::clamp(flexerWet.load(std::memory_order_relaxed), 0.f, 1.f);
        const float scratchGain = flexerLastGate * flexerAttack;
        left += (scratchL * scratchGain - left) * wet;
        right += (scratchR * scratchGain - right) * wet;
        flexerVisualPhase.store(uint32_t(stepPosition * 64.f), std::memory_order_relaxed);
    }
    ++flexerWrite;
}
