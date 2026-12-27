// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/samplos_plugin_api.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/harmony_progressions.h"
#include "opensampl/shared_fx_processor.h"
#include "drivers/mixer.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

using opensampl_fx::eq6Frequency;
using opensampl_fx::eq6Gain;
using opensampl_fx::eq6Q;
namespace harmony = opensampl_harmony;
namespace routing = opensampl_routing;
constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);

namespace {
juce::File standaloneSdRoot() {
    const auto launchRoot = juce::File::getSpecialLocation(juce::File::currentExecutableFile)
        .getSiblingFile("sd-root").loadFileAsString();
    const juce::File media("/media");
    if (launchRoot.startsWith("/media/")) {
        const juce::File card(launchRoot);
        if (card.getParentDirectory() == media) return card;
    }

    // A development launch can also run without the SD worker's metadata.
    const auto mounts = parse_mountinfo(juce::File("/proc/self/mountinfo").loadFileAsString().toStdString());
    const auto card = std::find_if(mounts.begin(), mounts.end(), [&](const auto& mount) {
        return (mount.device == "/dev/mmcblk1" || mount.device.rfind("/dev/mmcblk1p", 0) == 0) &&
            juce::File(mount.path).getParentDirectory() == media;
    });
    if (card != mounts.end()) return juce::File(card->path);

    const juce::File branded("/media/SamplOS");
    if (branded.isDirectory()) return branded;
    const juce::File root("/media/OpenSamplOS");
    const juce::File fatRoot("/media/OPENSAMPLOS");
    return !root.isDirectory() && fatRoot.isDirectory() ? fatRoot : root;
}

juce::File prepareStorageRoot(juce::File root) {
    const auto legacy = root.getChildFile("OpenSampl");
    const auto current = root.getChildFile("SamplOS");
    if (root.isDirectory() && !root.isSymbolicLink() && legacy.isDirectory() &&
        !legacy.isSymbolicLink() && !current.exists() && !current.isSymbolicLink()) {
        // Rename on the same card without copying or deleting any content.
        std::rename(legacy.getFullPathName().toRawUTF8(), current.getFullPathName().toRawUTF8());
    }
    return root;
}
} // namespace

juce::File OpenSamplApp::sdRoot() const {
    return storageRoot;
}

OpenSamplApp::OpenSamplApp(std::atomic<int>* startupProgress, juce::File root)
    : smartKitController(*this),
      mixerPresetsController(*this),
      generateController(*this),
      flattenController(*this),
      browserSearchController(*this),
      sampleMatchController(*this),
      rollingCapture(*this),
      storageRoot(prepareStorageRoot(root == juce::File() ? standaloneSdRoot() : std::move(root))),
      projectDirectory(sdRoot().getChildFile("SamplOS/Projects")) {
    for (auto& playhead : padPlayhead) playhead.store(-1.f, std::memory_order_relaxed);
    externalKnobFx.scan(sdRoot(), audio_rate, audio_frames);
    const auto textPreference = displayTextPreference();
    if (textPreference.existsAsFile() && textPreference.getSize() <= 16)
        largeDisplayText.store(textPreference.loadFileAsString().trim() != "Standard");
    setRecordGridTicks(defaultRecordGridTicks);
    // Arranger channel gain is multiplicative. Value-initialized atomics are
    // zero, which silences BOTH pattern voices and disk-backed audio clips.
    // Start every track at unity; user mixer adjustments still override it.
    for (auto& type : playlistTrackTypes) type.store(flexibleTrack);
    for (auto& group : arrangerFolderGroups) group.store(0);
    for (auto& collapsed : arrangerFolderCollapsed) collapsed.store(false);
    for (auto& gain : arrangerGain) gain.store(1.0f, std::memory_order_relaxed);
    resetArrangerRouting();
    restoreExtendedArrangerInserts({});
    // Typed and legacy engines share the same audio-thread-owned insert DSP.
    // This hook is installed before audio starts and never changed while running.
    arrangerInputFx.setSidechainFrame(&arrangerSidechainFrame);
    for (auto& chain : arrangerChannelFx) chain.setSidechainFrame(&arrangerSidechainFrame);
    arrangementBridge.transport.audioMixer().setFrameTapWhileStopped(
        [](void* context, const opensampl_arrangement::AudioMixer::TrackFrame& tracks) {
            auto* app = static_cast<OpenSamplApp*>(context);
            for (uint32_t remaining = app->arrangerSidechainSources; remaining; remaining &= remaining - 1) {
                const size_t track = size_t(__builtin_ctz(remaining));
                app->arrangerSidechainFrame[track] = std::max(std::abs(tracks[track][0]), std::abs(tracks[track][1]));
            }
        }, this);
    arrangementBridge.transport.audioMixer().setTrackProcessorWhileStopped(
        [](void* context, int trackId, float& left, float& right) {
            auto* app = static_cast<OpenSamplApp*>(context);
            if (trackId < 0 || trackId >= 32) return;
            if (app->arrangerChannelFx[size_t(trackId)].hasActiveSlots)
                app->arrangerChannelFx[size_t(trackId)].processPrepared(left, right, float(audio_rate));
            // Typed arrangement rendering uses a separate track graph. Its
            // snapshot mute/solo/gain/pan can lag the live mixer controls, so
            // apply those controls to this post-insert bus before summing.
            bool anySolo = false;
            if (!app->typedRouting.active) for (const auto& solo : app->arrangerSolo) {
                if (solo.load(std::memory_order_relaxed)) { anySolo = true; break; }
            }
            const size_t channel = size_t(trackId);
            if (!app->typedRouting.active &&
                (app->arrangerMuted[channel].load(std::memory_order_relaxed) ||
                 (anySolo && !app->arrangerSolo[channel].load(std::memory_order_relaxed)))) {
                left = 0.0f;
                right = 0.0f;
            } else {
                const float gain = app->arrangerGain[channel].load(std::memory_order_relaxed);
                const float pan = app->arrangerPan[channel].load(std::memory_order_relaxed);
                left *= gain * std::min(1.0f, 1.0f - pan);
                right *= gain * std::min(1.0f, 1.0f + pan);
            }
            if (app->arrangerMixerOpen.load(std::memory_order_relaxed) &&
                app->arrangerInputInsertsOpen.load(std::memory_order_relaxed) &&
                app->arrangerFxDetailOpen.load(std::memory_order_relaxed) &&
                app->arrangerMixerChannel.load(std::memory_order_relaxed)==trackId &&
                app->arrangerChannelFxType[size_t(trackId)][size_t(std::clamp(app->arrangerChannelFxSlot.load(std::memory_order_relaxed),0,inputSlotCount-1))].load(std::memory_order_relaxed)==9) {
                app->eqAnalyzerAudio[app->eqAnalyzerCursor & (OpenSamplApp::eqAnalyzerSize-1)].store(.5f*(left+right),std::memory_order_relaxed);
                ++app->eqAnalyzerCursor;
                app->eqAnalyzerWrite.store(app->eqAnalyzerCursor,std::memory_order_release);
            }
        }, this);
    arrangementBridge.transport.audioMixer().setOutputRouterWhileStopped(
        [](void* context, const auto& tracks, float& l, float& r) {
            auto* app = static_cast<OpenSamplApp*>(context);
            const auto& state = app->typedRouting;
            if (!state.active) return;
            routing::Frame frame;
            for (size_t i = 0; i < state.output.size(); ++i) frame.addTrack(state, i, tracks[i][0], tracks[i][1]);
            frame.finish(state, [&](size_t bus, float& left, float& right) {
                app->arrangerChannelFx[routing::legacyFxChannels + bus].processPrepared(left, right, float(audio_rate));
            });
            if (app->usbTracksActive && app->typedUsbFrame < audio_frames)
                app->writeUsbTrackFrame(frame, app->typedUsbFrame++);
            l = frame.master.l;
            r = frame.master.r;
        }, this);
    // First live post-voice pad FX connection for typed drum tracks.
    // Limiter and auto-pan reuse the legacy algorithms and parameter controls,
    // with state isolated by destination track, source pad, and insert slot.
    arrangementBridge.transport.audioMixer().setSourceDrumPadBusProcessorWhileStopped(
        [](void* context, int sourceId, int trackId, int padId, float& left, float& right) {
            auto* app = static_cast<OpenSamplApp*>(context);
            if (trackId < 0 || trackId >= 32 || padId < 0 || padId >= 128) return;
            const auto track = size_t(trackId), pad = size_t(padId);
            // Live pad buses retain their existing DSP. Pattern buses have
            // independent source-owned state, with bounded real-time storage.
            auto* sourceState = sourceId >= 0
                ? app->findTypedSourceInsertState(sourceId, trackId, padId) : nullptr;
            if (sourceId >= 0 && !sourceState) return;
            // Typed pattern indices are 0..7; legacy source -1 retains live pad inserts.
            // The immutable snapshot is published from the control thread.
            const auto kit = sourceId >= 0 && sourceId < 8
                ? std::atomic_load(&app->playbackInsertKits[size_t(sourceId)]) : nullptr;
            const auto savedSlot = [&](size_t slot) -> const OpenSamplApp::PadInsertAssignment* {
                return kit ? &(*kit)[pad][slot] : nullptr;
            };
            const auto enabledAt = [&](size_t slot) {
                const auto* saved = savedSlot(slot);
                return saved ? saved->enabled : app->insertEnabled[pad][slot].load(std::memory_order_relaxed);
            };
            const auto typeAt = [&](size_t slot) {
                const auto* saved = savedSlot(slot);
                return saved ? saved->type : app->insertType[pad][slot].load(std::memory_order_relaxed);
            };
            const auto amountAt = [&](size_t slot) {
                const auto* saved = savedSlot(slot);
                return saved ? saved->amount : app->insertAmount[pad][slot].load(std::memory_order_relaxed);
            };
            const auto mixAt = [&](size_t slot) {
                const auto* saved = savedSlot(slot);
                return saved ? saved->mix : app->insertMix[pad][slot].load(std::memory_order_relaxed);
            };
            const auto extraAt = [&](size_t slot, size_t index) {
                const auto* saved = savedSlot(slot);
                return saved ? saved->extra[index] : app->insertExtra[pad][slot][index].load(std::memory_order_relaxed);
            };
            // Spread buffer clearing over audio frames instead of zeroing 128 KiB
            // synchronously when a time effect is removed.
            app->typedTimeFxPool[app->typedTimeFxClearIndex].clearStep();
            app->typedTimeFxClearIndex = (app->typedTimeFxClearIndex + 1) % app->typedTimeFxPool.size();
            for (size_t slot = 0; slot < padInsertSlots; ++slot) {
                const bool enabled = enabledAt(slot);
                const int type = enabled ? typeAt(slot) : 0;
                // State must not survive disabling, replacing, or re-enabling a slot.
                // Otherwise a new limiter inherits the old envelope and auto-pan
                // resumes from the previous plugin's oscillator phase.
                auto& lastType = (sourceState ? sourceState->lastType[slot] : app->typedPadLastFxType[track][pad][slot]);
                if (lastType != type) {
                    (sourceState ? sourceState->limiter[slot] : app->typedPadLimiterEnvelope[track][pad][slot]) = 0.0f;
                    (sourceState ? sourceState->pan[slot] : app->typedPadPanPhase[track][pad][slot]) = 0.0f;
                    for (auto& band : (sourceState ? sourceState->eqState[slot] : app->typedPadEqState[track][pad][slot])) band = {};
                    (sourceState ? sourceState->eqRefresh[slot] : app->typedPadEqRefresh[track][pad][slot]) = 0;
                    // Release the old time effect only after its slot changes.
                    for (auto& instance : app->typedTimeFxPool) {
                        if (instance.source == sourceId && instance.track == trackId && instance.pad == padId && instance.insert == int(slot)) {
                            instance.release();
                        }
                    }
                    if (opensampl_fx::extendedPadEffect(lastType) && !opensampl_fx::extendedPadEffect(type)) {
                        for (auto pending = app->activeExtendedPadBuses; pending; pending &= pending - 1) {
                            auto& bus = app->extendedPadBuses[size_t(__builtin_ctzll(pending))];
                            if (bus.typed && bus.sequence == sourceId && bus.track == trackId && bus.pad == padId) {
                                app->extendedPadFx.release(bus.slots[slot].instance);
                                bus.slots[slot].type = 0;
                                break;
                            }
                        }
                    }
                    lastType = type;
                }
                if (opensampl_fx::extendedPadEffect(type)) {
                    int busIndex = -1;
                    for (auto pending = app->activeExtendedPadBuses; pending; pending &= pending - 1) {
                        const auto i = unsigned(__builtin_ctzll(pending));
                        const auto& bus = app->extendedPadBuses[i];
                        if (bus.typed && bus.sequence == sourceId && bus.track == trackId && bus.pad == padId) {
                            busIndex = int(i); break;
                        }
                    }
                    if (busIndex < 0 && app->activeExtendedPadBuses != ~uint64_t(0)) {
                        busIndex = int(__builtin_ctzll(~app->activeExtendedPadBuses));
                        auto& bus = app->extendedPadBuses[size_t(busIndex)];
                        bus.typed = true; bus.sequence = sourceId; bus.track = trackId; bus.pad = padId;
                        app->activeExtendedPadBuses |= uint64_t(1) << unsigned(busIndex);
                    }
                    if (busIndex >= 0) {
                        auto& bus = app->extendedPadBuses[size_t(busIndex)];
                        auto& setting = bus.slots[slot];
                        if (setting.block != app->instrumentMixerBlock || setting.type != type) {
                            setting.block = app->instrumentMixerBlock;
                            setting.type = type;
                            setting.amount = amountAt(slot); setting.mix = mixAt(slot);
                            const auto* saved = savedSlot(slot);
                            for (size_t i = 0; i < setting.controls.size(); ++i)
                                setting.controls[i] = saved ? saved->eq[i] : app->eq6Params[pad][slot][i].load(std::memory_order_relaxed);
                        }
                        bus.block = app->instrumentMixerBlock;
                        app->extendedPadFx.process(setting.instance, type, setting.amount, setting.mix, setting.controls,
                            float(audio_rate), app->bpm.load(std::memory_order_relaxed), app->instrumentMixerBlock,
                            app->playing.load(std::memory_order_relaxed), &app->arrangerSidechainFrame, left, right);
                    }
                    continue;
                }
                if (type != 11 && type != 12 && type != 13 && type != 14 && type != 15) continue;
                const float amount = std::clamp(amountAt(slot), 0.0f, 1.0f);
                const float mix = std::clamp(mixAt(slot), 0.0f, 1.0f);
                const float dryL = left, dryR = right;
                if (type == 13 || type == 14) {
                    OpenSamplApp::TypedTimeFxSlot* instance = nullptr;
                    for (auto& candidate : app->typedTimeFxPool) {
                        if (candidate.source == sourceId && candidate.track == trackId && candidate.pad == padId &&
                            candidate.insert == int(slot) && candidate.type == type) {
                            instance = &candidate;
                            break;
                        }
                    }
                    // Do not claim a large delay/reverb buffer for a silent bus.
                    // In particular, a retired tail must not be reallocated on
                    // every silent callback after its cleanup finishes.
                    if (!instance && std::abs(left) < 1.0e-5f && std::abs(right) < 1.0e-5f)
                        continue;
                    if (!instance) {
                        for (auto& candidate : app->typedTimeFxPool) {
                            if (candidate.track == -1) {
                                candidate.source = sourceId;
                                candidate.track = trackId;
                                candidate.pad = padId;
                                candidate.insert = int(slot);
                                candidate.type = type;
                                candidate.quietFrames = 0;
                                instance = &candidate;
                                break;
                            }
                        }
                    }
                    if (!instance) continue; // Capacity reached: preserve existing tails.
                    auto& state = instance->dsp;
                    constexpr unsigned mask = FxTimeState::length - 1;
                    const unsigned at = state.cursor;
                    float wetL = 0.0f, wetR = 0.0f;
                    if (type == 14) {
                        const unsigned delay = unsigned((0.020f + amount * 0.320f) * float(audio_rate));
                        const unsigned read = (at - std::min(delay, mask)) & mask;
                        const float spread = extraAt(slot,1);
                        const unsigned offset = unsigned(spread * 0.018f * float(audio_rate));
                        wetL = state.left[read]; wetR = state.right[(read-offset)&mask];
                        const float feedback = 0.05f + 0.88f * extraAt(slot,0);
                        const float tone = extraAt(slot,2);
                        const float lp = 0.015f + tone * 0.9f;
                        state.lowL += lp * (wetL - state.lowL);
                        state.lowR += lp * (wetR - state.lowR);
                        state.left[at] = std::clamp(left + state.lowL * feedback, -2.0f, 2.0f);
                        state.right[at] = std::clamp(right + state.lowR * feedback, -2.0f, 2.0f);
                    } else {
                        const unsigned a = unsigned(0.037f * float(audio_rate));
                        const unsigned b = unsigned(0.071f * float(audio_rate));
                        const unsigned c = unsigned(0.113f * float(audio_rate));
                        const unsigned pre = unsigned(extraAt(slot,0) * 0.100f * float(audio_rate));
                        wetL = (state.left[(at-a-pre)&mask] + state.right[(at-b-pre)&mask] * 0.65f + state.left[(at-c-pre)&mask] * 0.5f) * 0.46f;
                        wetR = (state.right[(at-a-pre)&mask] + state.left[(at-b-pre)&mask] * 0.65f + state.right[(at-c-pre)&mask] * 0.5f) * 0.46f;
                        const float damping = extraAt(slot,1);
                        const float lp = 0.02f + (1.0f-damping) * 0.9f;
                        state.lowL += lp * (wetL-state.lowL);
                        state.lowR += lp * (wetR-state.lowR);
                        wetL = state.lowL; wetR = state.lowR;
                        const float width = extraAt(slot,2) * 2.0f;
                        const float mid = (wetL+wetR)*0.5f;
                        const float side = (wetL-wetR)*0.5f*width;
                        wetL = mid+side; wetR = mid-side;
                        const float decay = 0.35f + 0.60f * amount;
                        state.left[at] = std::clamp(left * 0.6f + wetL * decay, -2.0f, 2.0f);
                        state.right[at] = std::clamp(right * 0.6f + wetR * decay, -2.0f, 2.0f);
                    }
                    state.cursor = (at+1) & mask;
                    // Retire a time-FX instance only after sustained silence.
                    // Delay lines can contain gaps; a single quiet frame is not enough.
                    constexpr float silence = 1.0e-5f;
                    if (std::abs(dryL) < silence && std::abs(dryR) < silence &&
                        std::abs(wetL) < silence && std::abs(wetR) < silence &&
                        std::abs(state.lowL) < silence && std::abs(state.lowR) < silence) {
                        if (instance->quietFrames < unsigned(audio_rate) * 2u)
                            ++instance->quietFrames;
                        if (instance->quietFrames >= unsigned(audio_rate) * 2u)
                            instance->release();
                    } else {
                        instance->quietFrames = 0;
                    }
                    left = wetL; right = wetR;
                } else if (type == 15) {
                    const auto& params = app->eq6Params[pad][slot];
                    const auto eqParam = [&](size_t index) {
                        const auto* saved = savedSlot(slot);
                        return saved ? saved->eq[index] : params[index].load(std::memory_order_relaxed);
                    };
                    auto& refresh = (sourceState ? sourceState->eqRefresh[slot] : app->typedPadEqRefresh[track][pad][slot]);
                    const bool updateCoefficients = (refresh == 0);
                    refresh = uint8_t((unsigned(refresh) + 1u) & 63u);
                    for (int band = 0; band < 6; ++band) {
                        if (updateCoefficients) {
                        const float hz = std::min(eq6Frequency(eqParam(size_t(band*3))), float(audio_rate)*0.45f);
                        const float db = eq6Gain(eqParam(size_t(band*3+1)));
                        const float q = std::max(0.01f, eq6Q(eqParam(size_t(band*3+2))));
                        const float w = 6.28318530718f*hz/float(audio_rate);
                        const float cs = std::cos(w), sn = std::sin(w);
                        const float a = std::pow(10.0f,db/40.0f);
                        const int shape = (band==0 || band==5) ?
                            std::clamp(int(eqParam(size_t(band==0?18:19))*3.0f),0,2) : 0;
                        float b0,b1,b2,a0,a1,a2;
                        if (shape==1) {
                            const float slope=std::clamp(q,0.35f,1.0f);
                            const float alpha=sn*0.5f*std::sqrt(std::max(0.0f,(a+1.0f/a)*(1.0f/slope-1.0f)+2.0f));
                            const float root=2.0f*std::sqrt(a)*alpha;
                            if (band==0) {
                                b0=a*((a+1)-(a-1)*cs+root); b1=2*a*((a-1)-(a+1)*cs); b2=a*((a+1)-(a-1)*cs-root);
                                a0=(a+1)+(a-1)*cs+root; a1=-2*((a-1)+(a+1)*cs); a2=(a+1)+(a-1)*cs-root;
                            } else {
                                b0=a*((a+1)+(a-1)*cs+root); b1=-2*a*((a-1)+(a+1)*cs); b2=a*((a+1)+(a-1)*cs-root);
                                a0=(a+1)-(a-1)*cs+root; a1=2*((a-1)-(a+1)*cs); a2=(a+1)-(a-1)*cs-root;
                            }
                        } else if (shape==2) {
                            const float alpha=sn/(2.0f*q);
                            if (band==0) { b0=(1+cs)*0.5f; b1=-(1+cs); b2=b0; }
                            else { b0=(1-cs)*0.5f; b1=1-cs; b2=b0; }
                            a0=1+alpha; a1=-2*cs; a2=1-alpha;
                        } else {
                            const float alpha=sn/(2.0f*q);
                            b0=1+alpha*a; b1=-2*cs; b2=1-alpha*a;
                            a0=1+alpha/a; a1=-2*cs; a2=1-alpha/a;
                        }
                        const float inv=1.0f/a0;
                        b0*=inv; b1*=inv; b2*=inv; a1*=inv; a2*=inv;
                        (sourceState ? sourceState->eqCoefficients[slot] : app->typedPadEqCoefficients[track][pad][slot])[size_t(band)] = {b0,b1,b2,a1,a2};
                        }
                        const auto& c = (sourceState ? sourceState->eqCoefficients[slot] : app->typedPadEqCoefficients[track][pad][slot])[size_t(band)];
                        auto& st=(sourceState ? sourceState->eqState[slot] : app->typedPadEqState[track][pad][slot])[size_t(band)];
                        const float yl=c.b0*left+st.z1L;
                        st.z1L=c.b1*left-c.a1*yl+st.z2L; st.z2L=c.b2*left-c.a2*yl;
                        const float yr=c.b0*right+st.z1R;
                        st.z1R=c.b1*right-c.a1*yr+st.z2R; st.z2R=c.b2*right-c.a2*yr;
                        left=yl; right=yr;
                    }
                } else if (type == 11) {
                    auto& env = (sourceState ? sourceState->limiter[slot] : app->typedPadLimiterEnvelope[track][pad][slot]);
                    const float peak = std::max(std::abs(left), std::abs(right));
                    const float releaseMs = 20.0f + extraAt(slot,0) * 780.0f;
                    const float coeff = peak > env ? 1.0f / (0.002f * float(audio_rate)) : 1000.0f / (releaseMs * float(audio_rate));
                    env += (peak - env) * std::min(1.0f, coeff);
                    const float ceiling = std::pow(10.0f, (-18.0f + amount * 17.9f) / 20.0f);
                    const float gain = env > ceiling ? ceiling / env : 1.0f;
                    left = std::clamp(left * gain, -ceiling, ceiling);
                    right = std::clamp(right * gain, -ceiling, ceiling);
                } else {
                    auto& phase = (sourceState ? sourceState->pan[slot] : app->typedPadPanPhase[track][pad][slot]);
                    phase += (0.1f + amount * 9.9f) / float(audio_rate);
                    if (phase >= 1.0f) phase -= 1.0f;
                    const float depth = extraAt(slot,0);
                    const float pan = std::sin(6.28318530718f * phase) * depth;
                    const float mono = (left + right) * 0.5f;
                    left = mono * std::sqrt(std::max(0.0f, (1.0f - pan) * 0.5f)) * 1.41421356f;
                    right = mono * std::sqrt(std::max(0.0f, (1.0f + pan) * 0.5f)) * 1.41421356f;
                }
                left = dryL + (left - dryL) * mix;
                right = dryR + (right - dryR) * mix;
            }
        }, this);
    arrangementBridge.setMasterProcessorWhileStopped(
        [](void* context, float& left, float& right) {
            auto* app=static_cast<OpenSamplApp*>(context);
            app->arrangerChannelFx[32].processPrepared(left,right,float(audio_rate));
            const float gain=app->arrangerMasterGain.load(std::memory_order_relaxed) *
                app->master.load(std::memory_order_relaxed);
            left*=gain;
            right*=gain;
        }, this);
    for (auto& channel : arrangerPitchParams)
        for (auto& slot : channel)
            for (size_t i = 0; i < slot.size(); ++i)
                slot[i].store(opensampl_pitch::defaultControls[i]);
    for (auto& bars : sequenceBars) bars.store(1);
    sequenceCreated[0].store(true);
    captureBuffer.resize(size_t(48000) * 30 * 2); // maximum 30 seconds at 48 kHz
    for (int i = 0; i < 16; ++i) song[size_t(i)].store(uint8_t(i % 8));
    for (auto& pad : insertAmount) for (auto& amount : pad) amount.store(0.5f);
    for (auto& pad : insertPresetIndex) for (auto& index : pad) index.store(-1);
    for (auto& pad : insertMix) for (auto& mix : pad) mix.store(1.0f);
    // Insert wet/dry is not a zero-initialized control: 0% bypasses DSP audibly.
    // Match the Pad Mixer default and preserve explicit project values on load.
    for (auto& channel : arrangerChannelFxMix)
        for (auto& mix : channel) mix.store(1.0f);
    for (auto& pad : insertExtra) for (auto& slot : pad) for (auto& param : slot) param.store(0.5f);
    const float frequencies[6]={80,220,600,1700,4700,12000};
    for (auto& pad : eq6Params) for (auto& slot : pad) for (int b=0;b<6;++b) {
        slot[size_t(b*3)].store(std::log(frequencies[b]/30.0f)/std::log(600.0f));
        slot[size_t(b*3+1)].store(0.5f);
        slot[size_t(b*3+2)].store(0.4f);
    }
    for (auto& pad : eq6Params) for (auto& slot : pad) { slot[18].store(0.0f); slot[19].store(0.0f); }
    // Arranger EQ6 must start with the exact same six neutral bands as Pad EQ6.
    // Zero-initialized atomics otherwise place all six nodes at 30 Hz/-18 dB.
    for (auto& channel : arrangerEq6Params) for (auto& slot : channel) {
        for (int b=0;b<6;++b) {
            slot[size_t(b*3)].store(std::log(frequencies[b]/30.0f)/std::log(600.0f));
            slot[size_t(b*3+1)].store(0.5f);
            slot[size_t(b*3+2)].store(0.4f);
        }
        slot[18].store(0.0f); slot[19].store(0.0f);
    }
    resetInputInserts();
    if (startupProgress) startupProgress->store(20, std::memory_order_relaxed);
    scanBrowser();
    loadSamples(startupProgress);
    markProjectClean();
    audioWorker = std::thread([this] { audioPlaybackWorker(); });
}

OpenSamplApp::~OpenSamplApp() {
    pluginManagerCancel.store(true);
    pluginManagerArtworkCancel.store(true);
    browserSearchController.shutdown();
    sampleMatchController.shutdown();
    stopNetworkRemote();
    if (chopPreviewRender.valid()) chopPreviewRender.wait();
    if (sampleEditTask.valid()) sampleEditTask.wait();
    if (clipEditJob.valid()) clipEditJob.wait();
    if (xlandLoad.valid()) xlandLoad.wait();
    generateController.shutdown();
    flattenController.shutdown();
    stemCancel.store(true, std::memory_order_release);
    if (stemTask.valid()) stemTask.wait();
    smartKitController.shutdown();
    audioWorkerStop.store(true, std::memory_order_release);
    if (audioWorker.joinable()) audioWorker.join();
    finishStream();
}

void OpenSamplApp::browseProgressions(int delta) {
    const int count = harmony::genres[progressionGenre.load()].count;
    progressionIndex.store((progressionIndex.load() + delta % count + count) % count);
}
