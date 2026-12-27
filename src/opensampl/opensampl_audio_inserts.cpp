// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"

namespace external = opensampl_knob_fx;

void OpenSamplApp::snapshotInsert(opensampl_input_fx::Slot& slot, size_t ch, size_t fx,
                                     const std::atomic<float>& amount, const std::atomic<float>& mix,
                                     const std::atomic<bool>& bypass) {
    using InsertType = opensampl_input_fx::Type;
    if (slot.type == InsertType::Eq6)
        for (size_t k = 0; k < slot.eq6.size(); ++k)
            slot.eq6[k] = arrangerEq6Params[ch][fx][k].load(std::memory_order_relaxed);
    slot.amount = std::clamp(amount.load(std::memory_order_relaxed), 0.f, 1.f);
    slot.mix = std::clamp(mix.load(std::memory_order_relaxed), 0.f, 1.f);
    slot.bypass = bypass.load(std::memory_order_relaxed);
    if (opensampl_fx::isAdvancedArrangerEffect(int(slot.type)))
        for (size_t p = 0; p < slot.advanced.size(); ++p)
            slot.advanced[p] = arrangerAdvancedParams[ch][fx][p].load(std::memory_order_relaxed);
    if (slot.type == InsertType::Compressor) {
        const auto& cp = arrangerCompressorParams[ch][fx];
        slot.ratio = 1.f + cp[0].load(std::memory_order_relaxed) * 19.f;
        slot.kneeDb = cp[1].load(std::memory_order_relaxed) * 18.f;
        slot.makeup = std::pow(10.f, cp[2].load(std::memory_order_relaxed) * 24.f / 20.f);
        slot.attackMs = 1.f + cp[3].load(std::memory_order_relaxed) * 99.f;
        slot.releaseMs = 20.f + cp[4].load(std::memory_order_relaxed) * 780.f;
    } else if (slot.type == InsertType::Delay || slot.type == InsertType::Reverb || slot.type == InsertType::DeEsser) {
        for (size_t param = 0; param < slot.timeExtra.size(); ++param)
            slot.timeExtra[param] = arrangerTimeFxParams[ch][fx][param].load(std::memory_order_relaxed);
    } else if (slot.type == InsertType::PitchCorrection) {
        for (size_t param = 0; param < slot.pitchControls.size(); ++param)
            slot.pitchControls[param] = arrangerPitchParams[ch][fx][param].load(std::memory_order_relaxed);
    }
}

void OpenSamplApp::snapshotChannelInserts(bool transportPlaying, const opensampl_knob_fx::ExternalFx::RackState* externalTracks) {
    using InsertType = opensampl_input_fx::Type;
    for (size_t ch = 0; ch < arrangerChannelFx.size(); ++ch) {
        if (ch == 33) continue; // The input has its own chain.
        auto& chain = arrangerChannelFx[ch];
        chain.transportPlaying = transportPlaying;
        for (size_t fx = 0; fx < chain.slots.size(); ++fx) {
            auto& slot = chain.slots[fx];
            const int type = arrangerChannelFxType[ch][fx].load(std::memory_order_relaxed);
            slot.type = static_cast<InsertType>(opensampl_fx::normalizeArrangerEffect(type));
            opensampl_input_fx::ExternalFrameInsert plugin;
            if (ch < external::ExternalFx::trackCount && opensampl_fx::externalInsertType(type)) {
                const auto parameters = external::ExternalFx::readInsertParameters(arrangerEq6Params[ch][fx]);
                plugin = externalKnobFx.rackInsert(externalTracks, ch, fx, type, &parameters);
            }
            chain.setExternalInsert(fx, plugin);
            if (slot.type != InsertType::Off || plugin.process)
                snapshotInsert(slot, ch, fx, arrangerChannelFxAmount[ch][fx],
                               arrangerChannelFxMix[ch][fx], arrangerChannelFxBypass[ch][fx]);
        }
    }
}
