// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"

namespace routing = opensampl_routing;
namespace { constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots); }

void OpenSamplApp::renderTypedArrangement(AudioBlock& output, RenderStageTimer& stageTimer, bool transportPlaying,
                                           bool externalMixerFx, const opensampl_knob_fx::ExternalFx::Inserts& externalMasterInserts,
                                           const opensampl_knob_fx::ExternalFx::RackState* externalTracks) {
    if (mixFxStopped) {
        arrangementBridge.commands.drain(arrangementBridge.transport);
        if (!arrangementBridge.transport.isPlaying()) {
            output.fill(0);
            mixBrowserPreview(output.data(), audio_frames);
            return;
        }
        mixFxStopped = false;
    }
    snapshotChannelInserts(transportPlaying, externalTracks);
    ++instrumentMixerBlock;
    for (auto pending = activeExtendedPadBuses; pending; pending &= pending - 1) {
        const auto index = unsigned(__builtin_ctzll(pending));
        auto& bus = extendedPadBuses[index];
        if (!bus.typed || bus.block + 1 < instrumentMixerBlock) {
            bus.release(extendedPadFx);
            activeExtendedPadBuses &= ~(uint64_t(1) << index);
        }
    }
    stageTimer.record(1, 0); // typed setup / channel snapshots
    const float effectTempo = float(bpm.load(std::memory_order_relaxed));
    for (auto& chain : arrangerChannelFx) chain.tempo = effectTempo;
    arrangerSidechainSources = extendedPadFx.hasSidechain() ? ~uint32_t(0) : 0;
    arrangerSidechainFrame.fill(0.f);
    for (auto& chain : arrangerChannelFx) {
        chain.updateEqCoefficients(float(audio_rate));
        arrangerSidechainSources |= chain.sidechainSources;
    }
    typedRouting = captureArrangerRouting();
    usbTracksActive = typedRouting.hasUsbRoutes;
    typedUsbFrame = 0;
    if (usbTracksActive) usbTracks = {};
    arrangementBridge.renderExclusiveInt32(output.data(), audio_frames);
    const auto& transport = arrangementBridge.transport;
    const auto blockStart = std::max<int64_t>(0, transport.positionFrames() - audio_frames);
    const double ppq = double(blockStart) * effectTempo / (60.0 * audio_rate);
    const auto knobSettings = knobFxBlockSettings(transport.isPlaying(), int64_t(ppq * opensampl_playlist::ticksPerBeat), true);
    const bool externalKnobs = externalKnobFx.active(knobSettings);
    if (externalMixerFx || externalKnobs) {
        std::array<float, audio_frames> left, right;
        constexpr float fullScale = 2147483647.f;
        for (size_t frame = 0; frame < audio_frames; ++frame) {
            left[frame] = float(output[2 * frame]) / fullScale;
            right[frame] = float(output[2 * frame + 1]) / fullScale;
        }
        if (externalMixerFx)
            externalKnobFx.process(externalMasterInserts, left.data(), right.data(), audio_frames,
                                   effectTempo, transport.isPlaying());
        if (externalKnobs)
            externalKnobFx.process(knobSettings, knobFxParameters, left.data(), right.data(),
                                   audio_frames, effectTempo, transport.isPlaying());
        for (size_t frame = 0; frame < audio_frames; ++frame) {
            if (externalMixerFx || left[frame] != float(output[2 * frame]) / fullScale)
                output[2 * frame] = int32_t(std::clamp(left[frame], -.95f, .95f) * fullScale);
            if (externalMixerFx || right[frame] != float(output[2 * frame + 1]) / fullScale)
                output[2 * frame + 1] = int32_t(std::clamp(right[frame], -.95f, .95f) * fullScale);
        }
    }
    for (size_t channel=0;channel<33;++channel)
        for (size_t slot=0;slot<inputSlotCount;++slot) {
            const auto& state=arrangerChannelFx[channel].states[slot];
            arrangerCompInput[channel][slot].store(state.compInputPeak,std::memory_order_relaxed);
            arrangerCompOutput[channel][slot].store(state.compOutputPeak,std::memory_order_relaxed);
            arrangerCompReduction[channel][slot].store(state.compReductionDb,std::memory_order_relaxed);
        }

    stageTimer.record(1, 1); // typed DSP
    mixBrowserPreview(output.data(), audio_frames);
    stageTimer.record(1, 2); // typed preview/post
    pathCallbackCount[1].fetch_add(1, std::memory_order_relaxed);
    return;
}
