// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"


unsigned OpenSamplApp::compactActiveVoices() {
    // Compact only once per audio block, not once per output sample. Voices
    // triggered during the block append to the same dense list in startVoice().
    unsigned survivingVoices = 0;
    for (unsigned n = 0; n < activeVoiceCount; ++n) {
        const unsigned index = activeVoiceIndices[n];
        auto& voice = voices[index];
        if (voice.active) {
            activeVoiceIndices[survivingVoices++] = index;
            if (!voice.instrument && !voice.soundKit && !voice.extraLayer && page.load(std::memory_order_relaxed) == 1) {
                const auto profile = std::atomic_load(&sampleEq6Profiles[voice.pad]);
                if (profile != voice.sampleEq6) {
                    if (!voice.sampleEq6) voice.sampleEq6Bands = {};
                    voice.sampleEq6 = profile;
                    if (profile) {
                        const auto filters = profile->filters(float(audio_rate));
                        for (size_t band = 0; band < filters.size(); ++band)
                            voice.sampleEq6Bands[band].setCoefficients(filters[band].coefficients, audio_rate / 200);
                    }
                }
            }
            if (voice.instrument) {
                const auto patch = std::atomic_load(&sequenceInstruments[size_t(voice.instrumentSequence)]);
                if (patch && patch != voice.instrument && patch->xland == voice.instrument->xland &&
                    patch->externalUid == voice.instrument->externalUid) {
                    if (voice.pluginVoice)
                        opensampl_knob_fx::ExternalFx::syncInstrument(voice.pluginVoice,
                            voice.instrument->controls.data(), patch->controls.data());
                    else if (!patch->xland) voice.synth.setPatch(patch->patch);
                    voice.instrument = patch;
                }
            }
        } else {
            opensampl_knob_fx::ExternalFx::stopInstrument(voice.pluginVoice);
            voice.xland.reset();
            if (voice.instrument && voice.instrument->xland) voice.instrument.reset();
            releaseArrangerPadTimeFx(voice);
            activeVoiceRegistered[index] = false;
        }
    }
    activeVoiceCount = survivingVoices;
    return survivingVoices;
}

OpenSamplApp::VoicePadControls OpenSamplApp::snapshotVoicePadControls() {
    std::array<VoicePadControl, 128> voicePadControls{};
    for (unsigned pad = 0; pad < 128; ++pad) {
        const auto& slot = slots[pad];
        auto& c = voicePadControls[pad];
        c.attack = slot.attack.load(std::memory_order_relaxed);
        c.decay = std::max(0.001f, slot.decay.load(std::memory_order_relaxed));
        c.sustain = slot.sustain.load(std::memory_order_relaxed);
        c.release = slot.release.load(std::memory_order_relaxed);
        c.gain = slot.gain.load(std::memory_order_relaxed);
        c.pan = slot.pan.load(std::memory_order_relaxed);
        c.stretch = slot.stretch.load(std::memory_order_relaxed);
        c.loop = slot.loop.load(std::memory_order_relaxed);
        c.gated = slot.gated.load(std::memory_order_relaxed);
        c.fadeIn = slot.fadeIn.load(std::memory_order_relaxed);
        c.fadeOut = slot.fadeOut.load(std::memory_order_relaxed);
    }
    return voicePadControls;
}

void OpenSamplApp::publishVoicePlayheads() {
    // Resolve each pad's voice in one pass. The direct voice still wins,
    // followed by the first active sequenced voice in the original order.
    std::array<const Voice*,128> playheadVoices {};
    for (unsigned pad = 0; pad < playheadVoices.size(); ++pad)
        if (voices[pad].active && voices[pad].pad == pad) playheadVoices[pad] = &voices[pad];
    for (unsigned i = 128; i < voices.size(); ++i) {
        const auto& voice = voices[i];
        if (voice.active && voice.pad < playheadVoices.size() && !playheadVoices[voice.pad])
            playheadVoices[voice.pad] = &voice;
    }
    for (unsigned pad = 0; pad < playheadVoices.size(); ++pad) {
        float position = -1.0f;
        const auto* shown = playheadVoices[pad];
        if (shown && shown->sample && shown->sample == std::atomic_load(&slots[pad].sample) && shown->sample->frames() > 0)
            position = float(std::clamp(shown->position / double(shown->sample->frames()), 0.0, 1.0));
        padPlayhead[pad].store(position, std::memory_order_relaxed);
    }
}
