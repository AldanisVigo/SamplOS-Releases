// SPDX-License-Identifier: AGPL-3.0-only
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include "opensampl/arranger_input_fx.h"
#include "opensampl/arranger_routing.h"
#include <cstdint>

namespace opensampl {

struct MixerInsertState {
    static constexpr size_t instrumentFxIndex = opensampl_routing::fxChannels;
    static constexpr size_t insertEditorChannels = instrumentFxIndex + 1;

    // Track, master and bus DSP state is only touched by the audio callback.
    std::array<opensampl_input_fx::Chain,opensampl_routing::fxChannels> arrangerChannelFx {};
    std::array<std::array<std::atomic<int>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerChannelFxType {};
    std::array<std::array<std::atomic<float>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerChannelFxAmount {};
    std::array<std::array<std::atomic<float>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerChannelFxMix {};
    std::array<std::array<std::atomic<bool>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerChannelFxBypass {};
    std::atomic<int> arrangerChannelFxSlot {0};
    std::atomic<int> arrangerInputFxSlot {0};
    std::atomic<bool> arrangerFxDetailOpen {false};
    std::atomic<int> arrangerFxParameter {0};

    // Compressor parameters shared by the arranger input/track instances.
    // Indexed 0=ratio, 1=knee, 2=makeup, 3=attack, 4=release.
    std::array<std::array<std::array<std::atomic<float>,5>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerCompressorParams {};
    // EQ6: 6 x frequency/gain/Q plus edge filter shapes, one state per arranger insert.
    std::array<std::array<std::array<std::atomic<float>,20>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerEq6Params {};
    // Delay: feedback/spread/tone; Reverb: predelay/damping/width.
    std::array<std::array<std::array<std::atomic<float>,3>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerTimeFxParams {};
    // Key, scale, correction speed, and formant shift per Arranger insert.
    std::array<std::array<std::array<std::atomic<float>,opensampl_fx::advancedControlCount>,
                          opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerAdvancedParams {};
    std::array<std::array<std::array<std::atomic<float>,4>,opensampl_input_fx::inputSlots>,insertEditorChannels> arrangerPitchParams {};
};

} // namespace opensampl
