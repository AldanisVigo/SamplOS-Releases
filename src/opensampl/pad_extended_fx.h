// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/arranger_input_fx.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/shared_fx_selection.h"

namespace opensampl_fx {
// Keep the first 18 pad IDs stable for existing projects. New pad IDs map
// explicitly to the arranger processors, including effects without canonical
// equivalents in the original pad catalog.
inline constexpr std::array<int, 26> extendedPadEffects {{
    arrangerPitchEffect, arrangerFlangerEffect, arrangerChorusEffect, arrangerPhaserEffect,
    arrangerVocalDelayEffect, arrangerMultibandEffect, arrangerTapeEffect,
    arrangerAmpEffect, arrangerRotaryEffect, arrangerUtilityEffect, arrangerExpanderEffect,
    arrangerNotchEffect, arrangerBandPassEffect, arrangerAutoFilterEffect, arrangerRingModEffect,
    arrangerVibratoEffect, arrangerDoublerEffect, arrangerVolumeShapeEffect, arrangerPingPongEffect,
    arrangerPitchShiftEffect, arrangerHarmonizerEffect, arrangerBeatRepeatEffect, arrangerConvolutionEffect,
    arrangerSidechainEffect, arrangerNoiseSuppressorEffect, arrangerSpringReverbEffect
}};
inline constexpr int padEffectCount = 18 + int(extendedPadEffects.size());
inline constexpr bool extendedPadEffect(int type) noexcept { return type >= 18 && type < padEffectCount; }
inline int padArrangerEffect(int type) noexcept { return extendedPadEffect(type) ? extendedPadEffects[size_t(type - 18)] : 0; }
inline const char* padEffectName(int type) noexcept {
    return extendedPadEffect(type) ? arrangerEffectName(padArrangerEffect(type)) : effectNames[size_t(std::clamp(type, 0, 17))];
}
inline int padParameterCount(int type) noexcept {
    return extendedPadEffect(type) ? arrangerParameterCount(padArrangerEffect(type)) : parameterCount(type);
}
inline const char* padParameterLabel(int type, int parameter) noexcept {
    return extendedPadEffect(type) ? arrangerParameterLabel(padArrangerEffect(type), parameter) : parameterLabel(type, parameter);
}
inline int extendedPadTailFrames(int type, float rate) noexcept {
    const int effect = padArrangerEffect(type);
    if (needsAdvancedHistory(effect)) return int(rate * 8.f);
    if (effect == arrangerSpringReverbEffect) return int(rate * 3.f);
    if (effect == arrangerPitchEffect || effect == arrangerPitchShiftEffect || effect == arrangerHarmonizerEffect ||
        effect == arrangerChorusEffect || effect == arrangerFlangerEffect || effect == arrangerDoublerEffect ||
        effect == arrangerVibratoEffect || effect == arrangerTapeEffect) return int(rate * .15f);
    return 0;
}

// Prepared on the service thread only. A fixed pool gives concurrent voices
// independent histories without allocating delay lines in an audio callback.
class ExtendedPadFxPool {
public:
    using Chain = opensampl_input_fx::InsertChain<1>;
    void prepare(int padType, float rate, bool compact = false) {
        if (!extendedPadEffect(padType)) return;
        const int type = padArrangerEffect(padType);
        if (type == arrangerSidechainEffect) sidechain.store(true, std::memory_order_release);
        const auto [first, last] = range(type);
        const size_t initial = compact ? 1 : first == 0 ? 16 : 2;
        for (size_t i = first; i < std::min(last, first + initial); ++i) prepareEntry(i, type, rate);
    }
    void prepareRequested(float rate) {
        const unsigned pending = requests.exchange(0, std::memory_order_acq_rel);
        for (unsigned category = 0; category < 3; ++category) {
            if (!(pending & (1u << category))) continue;
            const int type = category == 0 ? arrangerFlangerEffect : category == 1 ? arrangerVocalDelayEffect : arrangerPitchEffect;
            const auto [first, last] = range(type);
            for (size_t i = first; i < last; ++i) {
                if (!entries[i].ready.load(std::memory_order_acquire)) { prepareEntry(i, type, rate); break; }
            }
        }
    }
    bool hasSidechain() const noexcept { return sidechain.load(std::memory_order_acquire); }
    void release(int& index) noexcept {
        if (index < 0) return;
        auto& entry = entries[size_t(index)];
        entry.used = false;
        entry.type = 0;
        index = -1;
    }
    bool process(int& index, int padType, float amount, float mix, const AdvancedControls& values,
                 float rate, float tempo, uint64_t block, bool playing,
                 const Chain::SidechainFrame* sidechainFrame, float& l, float& r) noexcept {
        const int type = padArrangerEffect(padType);
        if (!type || mix <= 0.f) { release(index); return false; }
        if (index >= 0 && entries[size_t(index)].type != type) release(index);
        if (index < 0) {
            const auto [first, last] = range(type);
            for (size_t i = first; i < last; ++i) {
                auto& candidate = entries[i];
                if (candidate.used || !candidate.ready.load(std::memory_order_acquire)) continue;
                candidate.used = true;
                candidate.type = type;
                candidate.block = ~uint64_t(0);
                candidate.ready.load(std::memory_order_relaxed)->clearTails();
                index = int(i);
                break;
            }
        }
        if (index < 0) {
            const unsigned category = type == arrangerPitchEffect ? 2 : needsAdvancedHistory(type) ? 1 : 0;
            requests.fetch_or(1u << category, std::memory_order_relaxed);
            return false;
        }
        auto& entry = entries[size_t(index)];
        auto& chain = *entry.ready.load(std::memory_order_relaxed);
        if (entry.block != block) {
            entry.block = block;
            chain.tempo = tempo;
            chain.transportPlaying = playing;
            auto& slot = chain.slots[0];
            slot.type = static_cast<opensampl_input_fx::Type>(type);
            slot.amount = amount;
            slot.mix = mix;
            slot.bypass = false;
            slot.advanced = values;
            std::copy_n(values.begin(), slot.pitchControls.size(), slot.pitchControls.begin());
            chain.setSidechainFrame(sidechainFrame);
            chain.updateEqCoefficients(rate);
        }
        chain.processPrepared(l, r, rate);
        return true;
    }
private:
    static std::pair<size_t,size_t> range(int type) noexcept {
        if (type == arrangerPitchEffect) return {68, 76};
        if (needsAdvancedHistory(type)) return {64, 68};
        return {0, 64};
    }
    struct Entry {
        std::unique_ptr<Chain> owned;
        std::atomic<Chain*> ready {nullptr};
        bool used = false;
        int type = 0;
        uint64_t block = 0;
    };
    void prepareEntry(size_t i, int type, float rate) {
        auto& entry = entries[i];
        if (entry.ready.load(std::memory_order_acquire)) return;
        entry.owned = std::make_unique<Chain>();
        if (type == arrangerPitchEffect) entry.owned->preparePitchInsert(0, rate);
        if (needsAdvancedHistory(type)) entry.owned->states[0].advanced.prepareDelay();
        entry.ready.store(entry.owned.get(), std::memory_order_release);
    }
    std::array<Entry,76> entries {};
    std::atomic<unsigned> requests {0};
    std::atomic<bool> sidechain {false};
};
// One bus for each independently routed pad/source. Repeated hits share the
// effect history and tail, rather than claiming another long delay per voice.
struct ExtendedPadBus {
    struct Setting {
        int type = 0;
        float amount = 0.f, mix = 0.f;
        AdvancedControls controls {};
        int instance = -1;
        uint64_t block = ~uint64_t(0);
    };
    int sequence = -2, track = -2, pad = -1;
    uint64_t block = ~uint64_t(0);
    bool saved = false, typed = false;
    float left = 0.f, right = 0.f;
    int tail = 0, tailLength = 0;
    std::array<Setting, 8> slots {};
    void release(ExtendedPadFxPool& pool) noexcept {
        for (auto& slot : slots) pool.release(slot.instance);
        *this = {};
    }
    void process(ExtendedPadFxPool& pool, float rate, float tempo, uint64_t token, bool playing,
                 const ExtendedPadFxPool::Chain::SidechainFrame* sidechain, float& l, float& r) noexcept {
        for (auto& slot : slots)
            pool.process(slot.instance, slot.type, slot.amount, slot.mix, slot.controls, rate, tempo, token, playing, sidechain, l, r);
    }
};
} // namespace opensampl_fx
