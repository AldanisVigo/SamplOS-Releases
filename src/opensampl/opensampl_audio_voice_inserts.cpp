// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"
#include "opensampl/shared_fx_drive.h"
#include "opensampl/shared_fx_limiter.h"
#include "opensampl/shared_fx_time.h"
#include "opensampl/shared_fx_processor.h"
#include "opensampl/shared_compressor.h"


namespace {
float fxSaturate(float x, int kind) {
    switch (kind) {
        case 0: return std::tanh(x*0.75f) + 0.025f*std::sin(x*12.0f); // vinyl coloration
        case 1: return std::tanh(x*0.85f); // tape
        case 2: return std::tanh(x+0.15f*x*x)-0.015f; // asymmetric tube
        case 3: return x / (1.0f+std::abs(x)*0.7f); // transformer
        case 4: return x>0.0f ? std::tanh(x*1.4f) : std::tanh(x*0.8f); // transistor
        case 5: return std::clamp(x,-1.0f,1.0f); // digital hard clip
        case 6: return std::clamp(x,-0.7f,0.7f); // vintage clipping
        default: return std::tanh(x); // soft clip
    }
}
} // namespace

void OpenSamplApp::processVoiceInserts(Voice& voice, uint8_t voiceInsertMask, const std::array<VoiceInsertSnapshot, padInsertSlots>& inserts,
                                        VoiceInsertMeters& insertMeters, float& voiceL, float& voiceR) {
    const unsigned pad = voice.pad;
    // Traverse only enabled per-voice inserts. Time-based bus inserts
    // are deliberately excluded; their processing remains unchanged.
    uint8_t pendingInserts = voice.insertKit ? voice.sequenceInsertMask : voiceInsertMask;
    while (pendingInserts != 0) {
        const unsigned fx = unsigned(__builtin_ctz(unsigned(pendingInserts)));
        pendingInserts &= uint8_t(pendingInserts - 1u);
        const auto& insert = inserts[fx];
        const auto* saved = voice.insertKit ? &(*voice.insertKit)[pad][fx] : nullptr;
        const int type = saved ? saved->type : insert.type;
        const float amount = saved ? saved->amount : insert.amount;
        const float wet = saved ? saved->mix : insert.wet;
        const float dryL = voiceL, dryR = voiceR;
        if (type == 13 || type == 14) {
            if (!saved || voice.timeFxSlots[fx] < 0) continue;
            auto& state = arrangerPadTimeFxPool[size_t(voice.timeFxSlots[fx])].dsp;
            opensampl_fx::processTimeFx(type == 14, voiceL, voiceR, state, float(audio_rate),
                amount, saved->extra[0], saved->extra[1], saved->extra[2]);
        } else if (type == 1) {
            opensampl_fx::ProcessorState sharedState {};
            opensampl_fx::ProcessorParameters params; params.amount=amount;
            opensampl_fx::processShared(opensampl_fx::Effect::Drive,voiceL,voiceR,sharedState,params);
        } else if (type == 2) {
            const float coeff = std::clamp(1.0f - amount * 0.98f, 0.02f, 1.0f);
            auto& stateL = saved ? voice.fxFilterL[size_t(fx)] : insertFilterL[pad][size_t(fx)];
            auto& stateR = saved ? voice.fxFilterR[size_t(fx)] : insertFilterR[pad][size_t(fx)];
            stateL += coeff * (voiceL - stateL);
            stateR += coeff * (voiceR - stateR);
            voiceL = stateL; voiceR = stateR;
        } else if (type == 3) {
            // Lightweight two-band tilt EQ: neutral at 50%, +/- 12 dB tilt.
            const float lowCoeff = std::min(1.0f, 1256.637f / float(audio_rate));
            auto& lowL = voice.fxLowL[size_t(fx)];
            auto& lowR = voice.fxLowR[size_t(fx)];
            lowL += lowCoeff * (voiceL - lowL);
            lowR += lowCoeff * (voiceR - lowR);
            const float tilt = (amount - 0.5f) * 2.0f;
            const float lowGain = 1.0f - 0.75f * tilt;
            const float highGain = 1.0f + 0.75f * tilt;
            voiceL = lowL * lowGain + (voiceL - lowL) * highGain;
            voiceR = lowR * lowGain + (voiceR - lowR) * highGain;
        } else if (type == 4) {
            // Linked stereo downward compressor. Amount raises compression depth.
            auto& envelope = voice.fxEnvelope[size_t(fx)];
            const auto& c = *(saved ? saved->prepared.get() : insert.prepared);
            const opensampl_fx::CompressorSettings settings {
                -48.0f + amount * 42.0f, c.ratio, c.knee, c.makeup,
                c.attack, c.release
            };
            opensampl_fx::ProcessorState processorState {envelope};
            opensampl_fx::ProcessorParameters processorParams {};
            processorParams.compressor = settings;
            opensampl_fx::processShared(opensampl_fx::Effect::Compressor,
                voiceL, voiceR, processorState, processorParams);
            envelope = processorState.envelope;
            if (int(pad) == insertMeters.analyzedPad && int(fx) == insertMeters.analyzedSlot) {
                insertMeters.compInput = std::max(insertMeters.compInput, envelope);
                insertMeters.compReduction = std::max(insertMeters.compReduction, processorState.reductionDb);
                insertMeters.compOutput = std::max(insertMeters.compOutput, std::max(std::abs(voiceL), std::abs(voiceR)));
            }
        } else if (type == 5) {
            // Soft analog-style saturation with gain compensation.
            const auto& c = *(saved ? saved->prepared.get() : insert.prepared);
            const float driveGain = c.drive;
            const int kind = c.saturationKind;
            const float tone = c.tone;
            const float output = c.output;
            const float drivenL = voiceL * driveGain, drivenR = voiceR * driveGain;
            const float shapedL = fxSaturate(drivenL, kind), shapedR = fxSaturate(drivenR, kind);
            if (!insertMeters.trackFxAnalyzing && !insertMeters.instrumentFxAnalyzing && int(pad) == insertMeters.analyzedPad && int(fx) == insertMeters.analyzedSlot) {
                static constexpr float slopes[] {1.05f, .85f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f};
                const auto load = [&](float driven, float shaped) {
                    const float slope = kind == 4 ? (driven > 0.f ? 1.4f : .8f) : slopes[kind];
                    return opensampl_fx::saturationLoad(driven * slope, shaped + (kind == 2 ? .015f : 0.f), wet * tone);
                };
                insertMeters.padInsertReduction = std::max({insertMeters.padInsertReduction, load(drivenL, shapedL), load(drivenR, shapedR)});
            }
            const float satL = shapedL * output, satR = shapedR * output;
            // Tone interpolates between colored and original harmonics.
            voiceL = satL*tone + voiceL*(1.0f-tone);
            voiceR = satR*tone + voiceR*(1.0f-tone);
        } else if (type == 6) {
            // Transient emphasis from fast-vs-slow linked envelopes.
            const float peak = std::max(std::abs(voiceL), std::abs(voiceR));
            auto& fast = voice.fxEnvelope[size_t(fx)];
            auto& slow = voice.fxSlowEnvelope[size_t(fx)];
            const auto& c = *(saved ? saved->prepared.get() : insert.prepared);
            const float sustainAmount = c.sustain;
            const float output = c.output;
            const float fastCoeff = c.fast;
            const float slowCoeff = c.slow;
            fast += (peak-fast)*fastCoeff;
            slow += (peak-slow)*slowCoeff;
            const float transient = std::clamp((peak-fast)/(fast+0.05f),-1.0f,1.0f);
            const float body = std::clamp((slow-fast)/(slow+0.05f),-1.0f,1.0f);
            const float gain = std::clamp((1.0f+(amount-0.5f)*2.0f*transient+sustainAmount*body)*output,0.1f,4.0f);
            voiceL *= gain; voiceR *= gain;
        } else if (type == 7) {
            // Bitcrusher: reduce resolution from 16 to 4 bits, plus
            // sample-and-hold downsampling at stronger settings.
            const int bits = std::clamp(16 - int(amount * 12.0f), 4, 16);
            const float levels = float((1 << (bits - 1)) - 1);
            const int holdSamples = 1 + int(amount * amount * 23.0f);
            auto& counter = voice.fxHoldCounter[size_t(fx)];
            if (counter <= 0) {
                voice.fxHoldL[size_t(fx)] = std::round(std::clamp(voiceL, -1.0f, 1.0f) * levels) / levels;
                voice.fxHoldR[size_t(fx)] = std::round(std::clamp(voiceR, -1.0f, 1.0f) * levels) / levels;
                counter = holdSamples;
            }
            --counter;
            voiceL = voice.fxHoldL[size_t(fx)];
            voiceR = voice.fxHoldR[size_t(fx)];
        } else if (type == 8) {
            // Mid/side width: 0% mono, 50% original, 100% extra-wide.
            const float mid = 0.5f * (voiceL + voiceR);
            const float side = 0.5f * (voiceL - voiceR);
            const float width = amount * 2.0f;
            voiceL = mid + side * width;
            voiceR = mid - side * width;
        } else if (type == 9) {
            // Per-voice tremolo, 1-14 Hz, amount controls depth too.
            const float rateHz = 1.0f + 13.0f * amount;
            const float phase = float(voice.age / double(audio_rate)) * rateHz * 6.28318530718f;
            const float depth = amount;
            const float modulation = 1.0f - depth * (0.5f - 0.5f * std::cos(phase));
            voiceL *= modulation;
            voiceR *= modulation;
        } else if (type == 10) {
            // One-pole high-pass, cutoff increases with Amount.
            const float coeff = (saved ? saved->prepared.get() : insert.prepared)->highPass;
            auto& lowL = voice.fxLowL[size_t(fx)];
            auto& lowR = voice.fxLowR[size_t(fx)];
            opensampl_fx::ProcessorState processorState {};
            processorState.filterLowL = lowL;
            processorState.filterLowR = lowR;
            opensampl_fx::ProcessorParameters processorParams {};
            processorParams.highPassCoefficient = coeff;
            opensampl_fx::processShared(opensampl_fx::Effect::HighPass,
                voiceL, voiceR, processorState, processorParams);
            lowL = processorState.filterLowL;
            lowR = processorState.filterLowR;
        } else if (saved && (type == 11 || type == 12 || type == 15 || type == 16 || type == 17)) {
            const float amountFx = std::clamp(amount, 0.0f, 1.0f);
            if (type == 11) {
                opensampl_fx::ProcessorState state {voice.postLimiterEnvelope[fx]};
                opensampl_fx::ProcessorParameters params {};
                params.ceiling = saved->prepared->limiterCeiling;
                params.limiterAttack = 1.0f / (0.002f * float(audio_rate));
                params.limiterRelease = saved->prepared->limiterRelease;
                opensampl_fx::processShared(opensampl_fx::Effect::Limiter,
                    voiceL, voiceR, state, params);
                voice.postLimiterEnvelope[fx] = state.envelope;
            } else if (type == 12) {
                float& phase = voice.postPanPhase[fx];
                phase += saved->prepared->autoPanStep;
                if (phase >= 1.0f) phase -= 1.0f;
                const float position = std::sin(6.28318530718f * phase) * saved->extra[0];
                const float mono = (voiceL + voiceR) * 0.5f;
                voiceL = mono * std::sqrt(std::max(0.0f, (1.0f-position)*0.5f)) * 1.41421356f;
                voiceR = mono * std::sqrt(std::max(0.0f, (1.0f+position)*0.5f)) * 1.41421356f;
            } else if (type == 15) {
                for (size_t band=0; band<6; ++band) {
                    const auto [b0,b1,b2,a1,a2] = saved->prepared->eq[band];
                auto& st = voice.postEq6State[fx][band];
                    const float yl = b0*voiceL + st.z1L;
                    st.z1L = b1*voiceL - a1*yl + st.z2L;
                    st.z2L = b2*voiceL - a2*yl;
                    const float yr = b0*voiceR + st.z1R;
                    st.z1R = b1*voiceR - a1*yr + st.z2R;
                    st.z2R = b2*voiceR - a2*yr;
                    voiceL = yl; voiceR = yr;
            }
            } else if (type == 16) {
                opensampl_fx::processGate(voiceL, voiceR, voice.postGateState[fx], amountFx);
            } else {
                opensampl_fx::processDeEsserWithCoefficient(voiceL, voiceR,
                    voice.postDeEsserState[fx], saved->prepared->deEsserCoefficient, amountFx);
            }
        }
        if (!insertMeters.trackFxAnalyzing && !insertMeters.instrumentFxAnalyzing && int(pad) == insertMeters.analyzedPad && int(fx) == insertMeters.analyzedSlot)
            insertMeters.measure(dryL, dryR, voiceL, voiceR, wet);
        voiceL = dryL + (voiceL - dryL) * wet;
        voiceR = dryR + (voiceR - dryR) * wet;
        if (type == 11 && int(pad) == insertMeters.analyzedPad && int(fx) == insertMeters.analyzedSlot) {
            const float before = std::max(std::abs(dryL), std::abs(dryR));
            const float after = std::max(std::abs(voiceL), std::abs(voiceR));
            if (before > 1.e-5f) insertMeters.limiterReduction = std::max(insertMeters.limiterReduction, 1.f - after / before);
        }
    }
}
