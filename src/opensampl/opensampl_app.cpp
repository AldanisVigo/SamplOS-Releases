#include "opensampl/samplos_plugin_api.h"
#include "opensampl/display_type.h"
#include "opensampl/flexer_patterns.h"
#include "opensampl/pad_colours.h"
#include "opensampl/project_name_presets.h"
#include "opensampl/mixer_fader.h"

#include "opensampl/sample_pad_playback.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include "opensampl/shared_fx_selection.h"
#include "opensampl/shared_fx_time.h"
#include "opensampl/shared_fx_limiter.h"
#include "opensampl/shared_fx_drive.h"
// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/opensampl_fx_presets.h"
#include "opensampl/sample_browser_files.h"
#include "opensampl/sample_trim.h"
#include "opensampl/samplos_performance_api.h"
#include "opensampl/arranger_interaction.h"
#include "opensampl/popup_style.h"
#include "opensampl/harmony_progressions.h"
#include <rotary-cabinet-art.h>
#include <rotary-backplate-art.h>
#include "opensampl/remote_protocol.h"
#include "opensampl/opensampl_tape_deck.h"
#include "opensampl/insert_visualizer.h"
#include "opensampl/analog_insert_panel.h"
#include "opensampl/sequencer_row_labels.h"
#include "opensampl/mute_group.h"
#include "opensampl/arrangement_wav_loader.h"
#include "opensampl/shared_compressor.h"
#include "opensampl/shared_fx_catalog.h"
#include "opensampl/shared_fx_parameters.h"
#include "opensampl/shared_fx_processor.h"
#include "opensampl/arrangement_publication.h"
#include "opensampl/arrangement_legacy_pad_mapping.h"
#include "opensampl/arrangement_playback_handoff.h"
#include "runtime/screen.h"
#include "drivers/mixer.h"
#include "drivers/jacks.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <cstring>
#include <limits>
#include <cctype>
#include <sys/stat.h>

using opensampl::padColours;
using opensampl::trimMarkerFrame;
using opensampl::trimMarkerPosition;
using opensampl::trimMarkerRange;
using opensampl_flexer::flexerPatterns;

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

using opensampl_fx::eq6Frequency;
using opensampl_fx::eq6Gain;
using opensampl_fx::eq6Q;
using opensampl_fx::fxParameterDisplay;
using opensampl_fx::eq6PresetName;
using opensampl_fx::applyEq6Preset;
using opensampl_fx::factoryPreset;
using opensampl_fx::arrangerFactoryPreset;
using opensampl_scales::levelScales;
using opensampl_scales::levelScaleCount;
using opensampl_scales::levelPitchOffset;
using opensampl_scales::levelScaleSemitone;
using opensampl_project::projectPresetCategories;
using opensampl_scales::selectableLevelScales;
namespace harmony = opensampl_harmony;
using harmony::harmonyGenreCount;
using harmony::progressionIndexForId;
using harmony::selectedProgression;

using opensampl_routing::flexerMixerChannel;
namespace routing = opensampl_routing;

juce::String mixerBusName(int channel) {
    const int index = channel - routing::firstMixerBus;
    return index < routing::subs ? "SUB " + juce::String(index + 1) :
        "RET " + juce::String(index - routing::subs + 1);
}

constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);
constexpr int trackSlotCount = int(opensampl_input_fx::trackSlots);

juce::String advancedValueLabel(int type, int parameter, float value, bool sync) {
    using namespace opensampl_fx;
    const auto hz = [](float frequency) { return juce::String(juce::roundToInt(frequency)) + " Hz"; };
    if (type == arrangerSidechainEffect) {
        if (parameter == 0) return juce::String(expanderThreshold(value), 1) + " dB";
        if (parameter == 2) return "TRACK " + juce::String(sidechainTrack(value) + 1);
        if (parameter == 3) return juce::String(1.f + value * 19.f, 1) + ":1";
    }
    if (type == arrangerConvolutionEffect && parameter == 0) return convolutionRooms[size_t(convolutionRoom(value))];
    if (type == arrangerConvolutionEffect && parameter == 2) return juce::String(1.f + value * 100.f, 0) + " ms";
    if (type == arrangerBeatRepeatEffect && parameter == 0) return delayDivision(value).label;
    if (type == arrangerBeatRepeatEffect && parameter == 3) return value >= .5f ? "HOLD" : "LIVE";
    if (type == arrangerPitchShiftEffect && parameter == 0)
        return juce::String(pitchShiftInterval(value)) + " st";
    if (type == arrangerPitchShiftEffect && parameter == 2)
        return juce::String(18.f + 50.f * value, 0) + " ms";
    if (type == arrangerHarmonizerEffect && (parameter == 0 || parameter == 2))
        return juce::String(harmonyInterval(value)) + " st";
    if (type == arrangerUtilityEffect) {
        static constexpr const char* polarity[] {"NORMAL", "LEFT", "RIGHT", "BOTH"};
        if (parameter == 0) return juce::String((value - .5f) * 48.f, 1) + " dB";
        if (parameter == 2) return polarity[std::clamp(int(value * 4.f), 0, 3)];
    }
    if (type == arrangerExpanderEffect) {
        if (parameter == 0) return juce::String(expanderThreshold(value), 1) + " dB";
        if (parameter == 2) return juce::String(1.f + value * 7.f, 1) + ":1";
    }
    if (type >= arrangerNotchEffect && type <= arrangerAutoFilterEffect) {
        if (parameter == 0) return hz(filterFrequency(value));
        if (parameter == 2) return juce::String(.35f + 7.65f * value, 2);
        if (parameter == 3) return juce::String(modulationRate(value), 2) + " Hz";
    }
    if (type == arrangerRingModEffect && parameter == 0) return hz(ringFrequency(value));
    if (type == arrangerVibratoEffect && parameter == 2) return juce::String(modulationRate(value), 2) + " Hz";
    if (type == arrangerVolumeShapeEffect && parameter == 2) return delayDivision(value).label;
    if (type == arrangerAmpEffect && parameter == 2) return ampCabinetNames[size_t(ampCabinet(value))];
    if (type == arrangerRotaryEffect && parameter == 0) return juce::String(.45f + 7.15f * value * value, 2) + " Hz";
    if (isAdvancedDelay(type)) {
        if (parameter == 0) return sync ? juce::String(delayDivision(value).label) :
            juce::String(juce::roundToInt(freeDelaySeconds(value) * 1000.f)) + " ms";
        if (parameter == 3) return value >= .5f ? "ON" : "OFF";
        if (parameter == 4) return juce::String(.5f + value, 2) + "x";
        if (parameter == 5) return hz(delayHighPass(value));
        if (parameter == 7) return hz(delayDampFrequency(value));
        if (parameter == 9) return hz(delayResonanceFrequency(value));
    } else if (type == arrangerMultibandEffect) {
        if (parameter == 0) return juce::String((value - .5f) * 24.f, 1) + " dB";
        if (parameter >= 2 && parameter <= 4) return juce::String(-60.f + value * 60.f, 1) + " dB";
        if (parameter >= 5 && parameter <= 7) return juce::String(1.f + value * 11.f, 1) + ":1";
        if (parameter == 8) return hz(lowCrossover(value));
        if (parameter == 9) return hz(highCrossover(value));
        if (parameter == 10) return juce::String(1.f + 69.f * value * value, 1) + " ms";
        if (parameter == 11) return juce::String(25.f + 775.f * value * value, 1) + " ms";
    } else if (type == arrangerBitcrusherEffect) {
        if (parameter == 0) return juce::String(bitcrusherBits(value)) + " bit";
        if (parameter == 2) return juce::String(juce::roundToInt(float(audio_rate) / bitcrusherHold(value))) + " Hz";
    } else if (type <= arrangerTremoloEffect && parameter == 2) {
        return juce::String(modulationRate(value), 2) + " Hz";
    }
    return juce::String(juce::roundToInt(value * 100.f)) + "%";
}


}

juce::File OpenSamplApp::sdRoot() const {
    return storageRoot;
}

// Durable project-open breadcrumbs: flushed before any potentially blocking
// file I/O or sample decode. Stored on the SD card for retrieval after reboot.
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

void OpenSamplApp::visitFlexerEditControls(
    const std::function<void(std::atomic<unsigned>&)>& integer,
    const std::function<void(std::atomic<float>&)>& parameter,
    const std::function<void(std::atomic<bool>&)>& toggle) {
    for (size_t i = 0; i < opensampl_flexer::PatternBank::size; ++i) {
        auto& pattern = flexerPatterns.slot(i);
        integer(pattern.fader);
        toggle(pattern.populated);
        for (auto& point : pattern.platter) parameter(point);
    }
}

void OpenSamplApp::setRecordGridTicks(int ticks) {
    midiEditor.quantizeTicks = ticks;
    if (ticks != 0) lastRecordGridTicks = ticks;
    recordGridTicks.store(ticks, std::memory_order_relaxed);
}

// The grid surface holds editMutex while editing the model.
void OpenSamplApp::moveGridSelection(int microsteps, int grid) {
    const int pattern = activePattern.load();
    const int onset = midiEditor.moveSelected(microsteps, pattern, sequenceLengthTicks(pattern), grid);
    if (onset < 0) return;
    gridCursor.store(onset / 16);
    publishMidi();
}

void OpenSamplApp::moveGridSelectionBySteps(int steps, bool fine) {
    const int grid = !fine && recordQuantizeEnabled.load(std::memory_order_relaxed)
        ? midi_grid::recordGrid(midiEditor.quantizeTicks) : 0;
    const int step = fine ? 1 : grid ? midi_grid::gridStep(grid) : gridZoom.load() * 16;
    moveGridSelection(steps * step, grid);
}

void OpenSamplApp::publishMidi() {
    auto snapshot = std::make_shared<MidiPlayback>();
    snapshot->notes = midiEditor.notes;
    for (size_t i = 0; i < snapshot->notes.size(); ++i) {
        const auto& note = snapshot->notes[i];
        if (note.pattern < 0 || size_t(note.pattern) >= snapshot->byPattern.size()) continue;
        const int onset = note.start * 16 + note.fine;
        snapshot->byPattern[size_t(note.pattern)].push_back({onset / midi_grid::swing_pair_microticks, i});
    }
    // Keep the original triggering order for chords and for notes that swing
    // places on the same tick.
    for (auto& pattern : snapshot->byPattern)
        std::stable_sort(pattern.begin(), pattern.end(),
                         [](const auto& a, const auto& b) { return a.pair < b.pair; });
    std::atomic_store(&midiPlayback, std::shared_ptr<const MidiPlayback>(snapshot));
    midiHasNotes.store(!snapshot->notes.empty(), std::memory_order_release);
    publishTypedArrangement();
}

std::array<juce::File, 3> OpenSamplApp::browserStorageRoots() const {
    return {{juce::File("/content/Samples"),
             juce::File("/data/UserContent/Samples/User"), sdRoot()}};
}

namespace {
using opensampl_browser::browserAudio;
using opensampl_browser::browserWithin;
const char* browserRootNames[] = {"FACTORY SOUNDS", "INTERNAL USER", "SD CARD"};
}

void OpenSamplApp::scanProjects() {
    // Keep the highlighted project across a save/rescan. A list refresh must
    // never jump the browser to its first item.
    const auto previous = projectSelectedFile();
    const int previousIndex = projectIndex.load();
    auto updated = std::make_shared<std::vector<juce::File>>();
    const auto root = sdRoot();
    if (projectDirectory.isDirectory() && browserWithin(projectDirectory, root)) {
        juce::Array<juce::File> found;
        projectDirectory.findChildFiles(found, juce::File::findFilesAndDirectories, false);
        for (const auto& f : found)
            if (!f.isSymbolicLink() && browserWithin(f, root) &&
                (f.isDirectory() || f.hasFileExtension("osampl;osproj"))) updated->push_back(f);
        std::sort(updated->begin(), updated->end(), [](const juce::File& a, const juce::File& b) {
            if (a.isDirectory() != b.isDirectory()) return a.isDirectory();
            return a.getFileName().compareIgnoreCase(b.getFileName()) < 0;
        });
    }
    int restored = std::clamp(previousIndex, 0, std::max(0, int(updated->size()) - 1));
    for (size_t i = 0; i < updated->size(); ++i) {
        if ((*updated)[i] == previous) { restored = int(i); break; }
    }
    std::atomic_store(&projectFiles, std::shared_ptr<const std::vector<juce::File>>(updated));
    projectIndex.store(restored);
}

juce::File OpenSamplApp::projectSelectedFile() const {
    const auto files = std::atomic_load(&projectFiles);
    const int i = projectIndex.load();
    return i >= 0 && size_t(i) < files->size() ? (*files)[size_t(i)] : juce::File();
}

bool OpenSamplApp::projectEnter() {
    const auto f = projectSelectedFile();
    if (!f.isDirectory() || f.isSymbolicLink() || !browserWithin(f, sdRoot())) return false;
    projectDirectory = f;
    scanProjects();
    return true;
}

bool OpenSamplApp::projectBack() {
    const auto root = sdRoot();
    if (projectDirectory == root) return false;
    projectDirectory = projectDirectory.getParentDirectory();
    if (!browserWithin(projectDirectory, root)) { projectDirectory = root; return false; }
    scanProjects();
    return true;
}

bool OpenSamplApp::projectPreviewAvailable() const {
    const auto f = projectSelectedFile();
    return f.existsAsFile() && f.getSiblingFile(f.getFileNameWithoutExtension()+".wav").existsAsFile();
}

void OpenSamplApp::scanBrowser() {
    auto updated = std::make_shared<std::vector<juce::File>>();
    if (browserDirectory == juce::File()) {
        for (const auto& root : browserStorageRoots()) updated->push_back(root);
    } else if (browserWithin(browserDirectory, browserRoot) && browserDirectory.isDirectory()) {
        juce::Array<juce::File> found;
        browserDirectory.findChildFiles(found, juce::File::findFilesAndDirectories, false);
        for (const auto& entry : found) {
            // Do not follow symbolic links out of the selected storage root.
            if (entry.isSymbolicLink() || !browserWithin(entry, browserRoot)) continue;
            if (entry.isDirectory() || browserAudio(entry) ||
                (!browserForAudioTrack.load() && isKeygroupProgram(entry))) updated->push_back(entry);
        }
        std::sort(updated->begin(), updated->end(), [](const juce::File& a, const juce::File& b) {
            if (a.isDirectory() != b.isDirectory()) return a.isDirectory();
            return a.getFileName().compareIgnoreCase(b.getFileName()) < 0;
        });
    }
    std::atomic_store(&browserFiles, std::shared_ptr<const std::vector<juce::File>>(updated));
    browserIndex.store(0);
}

bool OpenSamplApp::browserSelectedAudio() const {
    const auto files = std::atomic_load(&browserFiles);
    if (files->empty()) return false;
    const int index = browserIndex.load();
    return index >= 0 && size_t(index) < files->size() &&
           browserDirectory != juce::File() && browserAudio((*files)[size_t(index)]) &&
           browserWithin((*files)[size_t(index)], browserRoot);
}

bool OpenSamplApp::browserEnter() {
    const auto files = std::atomic_load(&browserFiles);
    const int index = browserIndex.load();
    if (index < 0 || size_t(index) >= files->size()) return false;
    const auto target = (*files)[size_t(index)];
    if (!target.isDirectory() || target.isSymbolicLink()) return false;
    if (browserDirectory == juce::File()) {
        bool recognized = false;
        for (const auto& root : browserStorageRoots()) if (target == root) recognized = true;
        if (!recognized) return false;
        browserRoot = target;
    } else if (!browserWithin(target, browserRoot)) return false;
    browserDirectory = target;
    scanBrowser();
    return true;
}

void OpenSamplApp::openBrowser(bool forAudioTrack) {
    const int previousPage = page.load();
    closeExpansionBrowser();
    sampleMatchController.close();
    browserSearchController.close();
    if (previousPage != 5) browserReturnPage = previousPage;
    browserForAudioTrack.store(forAudioTrack);
    if (!forAudioTrack) browserDestinationPad.store(selectedPad.load());
    browserAssignmentNotice.store(0);
    audioClipImportError = nullptr;
    playlistMode.store(usesArrangerPlayback(5), std::memory_order_release);
    scanBrowser();
    page.store(5);
}

bool OpenSamplApp::importArrangerAudio(const juce::File& file, int track, int64_t tick, bool looperExport, unsigned maxSeconds) {
    audioClipImportError = "INVALID CLIP POSITION OR SOURCE";
    if (tick < 0 || file.isSymbolicLink()) return false;
    if (file.hasFileExtension("mp3")) {
        audioClipImportError = "COULD NOT DECODE MP3 (15 MIN LIMIT)";
        const auto decoded = decodeMp3(file, false, 0, maxMp3SampleSeconds);
        if (!decoded) return false;
        const auto directory = sdRoot().getChildFile("SamplOS/Imported Audio");
        audioClipImportError = "COULD NOT WRITE IMPORTED WAV";
        if (!opensampl_browser::withinSource(directory, sdRoot()) || !directory.createDirectory()) return false;
        const auto target = directory.getNonexistentChildFile(file.getFileNameWithoutExtension(), ".wav", false);
        juce::TemporaryFile temporary(target);
        if (!writeFloatWav(temporary.getFile(), decoded->stereo.data(), decoded->frames(), uint32_t(decoded->rate)) ||
            !temporary.overwriteTargetFileWithTemporary()) return false;
        if (importArrangerAudio(target, track, tick, looperExport, maxMp3SampleSeconds)) return true;
        target.deleteFile();
        return false;
    }
    opensampl_stream::WavDescriptor source;
    const auto path = file.getFullPathName().toStdString();
    if (!opensampl_arrangement::describeWav(path, source, &audioClipImportError)) return false;
    if (!looperExport && source.frames() > uint64_t(source.sampleRate) * maxSeconds) {
        audioClipImportError = maxSeconds == maxMp3SampleSeconds ?
            "AUDIO EXCEEDS 15 MINUTE LIMIT" : "WAV EXCEEDS 5 MINUTE LIMIT";
        return false;
    }
    const double beats = double(source.frames()) * double(std::max(1.f, bpm.load())) /
                         (60.0 * double(source.sampleRate));
    opensampl_playlist::Clip clip;
    clip.kind = opensampl_playlist::Kind::Audio;
    clip.source = path;
    clip.position = tick;
    clip.length = clip.sourceLength = clip.loopLength = std::max<int64_t>(1, std::llround(beats * 1024.0));
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    const bool occupiedAtPlayhead = std::any_of(playlist.clips().begin(), playlist.clips().end(),
        [track, tick, looperExport](const auto& existing) {
            return existing.track == track && (looperExport ||
                (tick >= existing.position && tick - existing.position < existing.length));
        });
    const bool needsAudioTrack = arrangerTrackType(track) != 2 || occupiedAtPlayhead;
    if (needsAudioTrack) {
        const int after = track >= 0 && track < arrangerTrackCount ? track : -1;
        track = -1;
        for (int offset = 1; offset <= arrangerTrackCount; ++offset) {
            const int candidate = (after + offset) % arrangerTrackCount;
            const bool emptyAudioTrack = looperExport && arrangerTrackType(candidate) == 2 &&
                std::none_of(playlist.clips().begin(), playlist.clips().end(),
                    [candidate](const auto& existing) { return existing.track == candidate; });
            if (candidate != after && (emptyAudioTrack || unusedArrangerTrack(candidate))) {
                track = candidate;
                break;
            }
        }
        if (track < 0) {
            audioClipImportError = "NO FREE ARRANGER TRACK";
            return false;
        }
    }
    clip.track = track;
    EditHistoryScope history(*this);
    const auto id = playlist.add(std::move(clip));
    if (!id) { audioClipImportError = "INVALID AUDIO CLIP"; return false; }
    if (needsAudioTrack) playlistTrackTypes[size_t(track)].store(2);
    flexerLaneSelected = knobFxLaneSelected = false;
    playlistTrack.store(track);
    playlistCursorBar.store(int(std::clamp<int64_t>(tick / projectBarTicks(), 0, 255)));
    playlistFineOffset.store(int(tick % projectBarTicks()));
    selectedInsertAutomationClip = 0;
    playlistSelected.store(id);
    publishPlaylist();
    return true;
}

void OpenSamplApp::browserOpenOrLoad() {
    if (browserEnter()) return;
    const auto files = std::atomic_load(&browserFiles);
    const size_t index = size_t(browserIndex.load());
    if (index >= files->size() || browserDirectory == juce::File()) return;
    queueBrowserFile((*files)[index]);
}

void OpenSamplApp::queueBrowserFile(const juce::File& file) {
    queueBrowserFile(file, browserRoot);
}

void OpenSamplApp::queueBrowserFile(const juce::File& file, const juce::File& sourceRoot) {
    if (!opensampl_browser::withinSource(file, sourceRoot)) return;
    const bool keygroup = !browserForAudioTrack.load() && isKeygroupProgram(file);
    if (!browserAudio(file) && !keygroup) return;
    if (browserForAudioTrack.load()) {
        const int64_t tick = playing.load() ? midiAbsoluteTick.load() :
            int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
        audioClipImportRequest = AudioClipImportRequest{file, playlistTrack.load(), tick};
        audioClipImportError = nullptr;
        return;
    }
    const int pad = browserDestinationPad.load();
    if (browserAssignments.size() >= 16) {
        browserAssignmentNotice.store(-pad - 1);
        return;
    }
    browserAssignments.push_back({pad, activePattern.load(), file, sourceRoot});
}

bool OpenSamplApp::browserBack() {
    if (browserDirectory == juce::File()) {
        if (page.load() != 5) return false;
        browserForAudioTrack.store(false);
        playlistMode.store(usesArrangerPlayback(browserReturnPage), std::memory_order_release);
        page.store(browserReturnPage);
        return true;
    }
    if (browserDirectory == browserRoot) {
        browserDirectory = juce::File();
        browserRoot = juce::File();
    } else {
        const auto parent = browserDirectory.getParentDirectory();
        if (!browserWithin(parent, browserRoot)) return false;
        browserDirectory = parent;
    }
    scanBrowser();
    return true;
}

namespace {
uint16_t u16(const unsigned char* p) { return uint16_t(p[0] | (unsigned(p[1]) << 8)); }
uint32_t u32(const unsigned char* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
void put16(std::ostream& out, uint16_t n) { const char b[] = {char(n), char(n >> 8)}; out.write(b, 2); }
void put32(std::ostream& out, uint32_t n) { put16(out, uint16_t(n)); put16(out, uint16_t(n >> 16)); }
void writeStereoPcm16Header(std::ostream& out, uint32_t bytes) {
    out.write("RIFF", 4); put32(out, bytes + 36); out.write("WAVEfmt ", 8);
    put32(out, 16); put16(out, 1); put16(out, 2); put32(out, audio_rate);
    put32(out, audio_rate * 4); put16(out, 4); put16(out, 16);
    out.write("data", 4); put32(out, bytes);
}
}

std::shared_ptr<const OpenSamplApp::Sample> OpenSamplApp::decodeWav(const juce::File& file, bool previewPrefix, size_t frameLimit, unsigned maxSeconds) {
    if (!file.existsAsFile()) return {};
    if (file.hasFileExtension("mp3")) return decodeMp3(file, previewPrefix, frameLimit, maxSeconds);
    std::ifstream in(file.getFullPathName().toStdString(), std::ios::binary);
    unsigned char header[12] {};
    if (!in.read(reinterpret_cast<char*>(header), 12) || std::memcmp(header, "RIFF", 4) || std::memcmp(header+8, "WAVE", 4)) return {};
    uint16_t encoding = 0, channels = 0, bits = 0;
    uint32_t rate = 0, blockAlign = 0;
    uint64_t dataOffset = 0;
    uint32_t dataBytes = 0;
    bool haveFormat = false, haveData = false;
    // Parse the RIFF directory without buffering the entire compressed/PCM
    // payload. Keeping the data offset enables a later read-ahead worker.
    while (in.good()) {
        unsigned char chunk[8] {};
        if (!in.read(reinterpret_cast<char*>(chunk), 8)) break;
        const uint32_t bytes = u32(chunk + 4);
        const auto chunkStart = in.tellg();
        if (chunkStart < 0) return {};
        if (!std::memcmp(chunk, "fmt ", 4)) {
            if (bytes < 16 || bytes > 4096) return {};
            std::vector<unsigned char> fmt(bytes);
            if (!in.read(reinterpret_cast<char*>(fmt.data()), bytes)) return {};
            encoding = u16(fmt.data()); channels = u16(fmt.data()+2);
            rate = u32(fmt.data()+4); blockAlign = u16(fmt.data()+12); bits = u16(fmt.data()+14);
            haveFormat = true;
        } else if (!std::memcmp(chunk, "data", 4)) {
            if (haveData || (!previewPrefix && bytes > uint64_t(maxSeconds) * 48000u * 2u * 4u)) return {};
            dataOffset = uint64_t(std::streamoff(chunkStart));
            dataBytes = bytes;
            haveData = true;
        }
        // Skip unknown chunks and padding using an absolute position.
        in.seekg(chunkStart + std::streamoff(bytes) + std::streamoff(bytes & 1u));
        if (!in) return {};
    }
    if (!haveFormat || !haveData || !dataBytes || (encoding != 1 && encoding != 3) || channels < 1 || channels > 2 ||
        rate < 8000 || rate > 48000 || (bits != 16 && bits != 24 && bits != 32) ||
        (encoding == 3 && bits != 32) || blockAlign != channels * (bits / 8) || dataBytes % blockAlign) return {};
    const size_t fileFrames = dataBytes / blockAlign;
    if (!fileFrames || (!previewPrefix && fileFrames > size_t(rate) * maxSeconds)) return {};
    const size_t frames = std::min(fileFrames, frameLimit ? frameLimit : size_t(rate) * (previewPrefix ? 30u : maxSeconds));
    auto sample = std::make_shared<Sample>();
    sample->rate = double(rate); sample->name = file.getFileName(); sample->path = file.getFullPathName();
    sample->source = {dataOffset, dataBytes, encoding, channels, bits, uint16_t(blockAlign), rate};
    sample->stereo.resize(frames * 2);
    // Decode in bounded chunks: no second full-file PCM allocation.
    // This is still RAM playback, NOT disk streaming; the decoder runs
    // outside the real-time callback, as before.
    constexpr size_t chunkFrames = 4096;
    std::array<unsigned char, chunkFrames * 8> chunk{};
    in.clear();
    in.seekg(std::streamoff(dataOffset), std::ios::beg);
    if (!in) return {};
    for (size_t base = 0; base < frames; base += chunkFrames) {
        const size_t count = std::min(chunkFrames, frames - base);
        const size_t byteCount = count * blockAlign;
        if (!in.read(reinterpret_cast<char*>(chunk.data()), std::streamsize(byteCount))) return {};
        for (size_t i = 0; i < count; ++i) for (unsigned channel = 0; channel < 2; ++channel) {
            const auto* p = chunk.data() + i * blockAlign + std::min(unsigned(channels - 1), channel) * (bits / 8);
            float v = 0;
            if (encoding == 3) { const uint32_t raw = u32(p); std::memcpy(&v, &raw, sizeof(v)); if (!std::isfinite(v)) v = 0; }
            else if (bits == 16) v = float(int16_t(u16(p))) / 32768.0f;
            else if (bits == 24) { int32_t n = int32_t(uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16); if (n & 0x800000) n |= ~0xffffff; v = float(n) / 8388608.0f; }
            else v = float(int32_t(u32(p))) / 2147483648.0f;
            sample->stereo[2*(base+i) + channel] = std::clamp(v, -1.0f, 1.0f);
        }
    }
    return sample;
}


std::shared_ptr<const OpenSamplApp::Sample> OpenSamplApp::decodeProjectPadWav(const juce::File& file) const {
    if (file.hasFileExtension("mp3")) return decodeMp3(file, false, 0, maxMp3SampleSeconds);
    if (file.isAChildOf(sdRoot().getChildFile("Expansions")))
        return decodeWav(file, false, 0, maxExpansionSampleSeconds);
    return decodeWav(file);
}

bool OpenSamplApp::assignFile(unsigned pad, const juce::File& file, bool recordHistory) {
    if (pad >= 128) return false;
    const auto sample = file.hasFileExtension("mp3") ? decodeMp3(file, false, 0, maxMp3SampleSeconds) : decodeWav(file);
    if (!sample) return false;
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    EditHistoryScope history(*this, recordHistory);
    slots[pad].mono.store(true);
    std::atomic_store(&slots[pad].layers, std::shared_ptr<const PadLayers>{});
    std::atomic_store(&slots[pad].keygroup, std::shared_ptr<const KeygroupProgram>{});
    std::atomic_store(&slots[pad].sample, sample);
    slots[pad].start.store(0); slots[pad].end.store(1);
    // Only this pad changed. Never overwrite other pads in this sequence.
    captureSoundKitPad(activePattern.load(std::memory_order_relaxed), pad);
    publishTypedDrumKit();
    return true;
}

bool OpenSamplApp::installKeygroup(unsigned pad, int sequence, std::shared_ptr<const KeygroupProgram> program) {
    if (!program || !program->firstSample || pad >= slots.size()) return false;
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    if (sequence != activePattern.load() || editTakeActive() || captureState.load() != 0 ||
        std::atomic_load(&sequenceInstruments[size_t(sequence)])) return false;
    EditHistoryScope history(*this);
    auto& slot = slots[pad];
    std::atomic_store(&slot.layers, std::shared_ptr<const PadLayers>{});
    const auto& envelope = program->defaultEnvelope();
    slot.attack.store(envelope.attack);
    slot.decay.store(envelope.decay);
    slot.sustain.store(envelope.sustain);
    slot.release.store(envelope.release);
    slot.keygroupEnvelopeEdits.store(0);
    std::atomic_store(&slot.sample, program->firstSample);
    std::atomic_store(&slot.keygroup, std::move(program));
    slot.start.store(0.f);
    slot.end.store(1.f);
    slot.gated.store(true);
    slot.mono.store(false);
    slot.loop.store(false);
    captureSoundKitPad(sequence, pad);
    selectedPad.store(int(pad));
    return true;
}

void OpenSamplApp::loadSamples(std::atomic<int>* startupProgress) {
    if (startupProgress) startupProgress->store(36, std::memory_order_relaxed);
    const juce::File directory = sdRoot().getChildFile("SamplOS/Samples");
    for (unsigned pad = 0; pad < 128; ++pad) {
        const auto file = directory.getChildFile(juce::String::formatted("pad%02u.wav", pad + 1));
        if (file.existsAsFile()) assignFile(pad, file);
        if (startupProgress) startupProgress->store(36 + int((pad + 1) * 39 / 128), std::memory_order_relaxed);
    }
}

void OpenSamplApp::refreshThresholdPreview(unsigned pad) {
    const auto& slot = slots[pad];
    const auto sample = std::atomic_load(&slot.sample);
    const float start = slot.start.load(), end = slot.end.load();
    const int sequence = activePattern.load();
    if (sample != thresholdSource || start != thresholdStart || end != thresholdEnd) {
        thresholdSource = sample;
        thresholdStart = start;
        thresholdEnd = end;
        thresholdOnsets = {};
        previewSensitivity = -1;
        if (sample && sample->frames() && end > start) {
            const auto [begin, finish] = trimMarkerRange(start, end, int(sample->frames()));
            thresholdOnsets = opensampl_sample_analysis::findOnsets(sample->stereo, size_t(begin), size_t(finish), sample->rate);
        }
    }
    if (previewSensitivity != thresholdSensitivity || thresholdPreviewPad != int(pad) ||
        thresholdPreviewSequence != sequence) {
        thresholdPreviewPad = int(pad);
        thresholdPreviewSequence = sequence;
        previewSensitivity = thresholdSensitivity;
        const auto [begin, finish] = sample && sample->frames() && end > start
            ? trimMarkerRange(start, end, int(sample->frames())) : std::pair{0, 0};
        thresholdBoundaries = opensampl_sample_analysis::thresholdSlices(thresholdOnsets, size_t(finish - begin), thresholdSensitivity);
        if (chopZeroSnap) snapThresholdMarkers();
        const int lastSlice = std::max(0, int(thresholdBoundaries.size()) - 2);
        auto& marker = slots[pad].chopMarker;
        marker.store(std::clamp(marker.load(), 0, lastSlice));
        displayInputChanged.store(true, std::memory_order_release);
    }
}

bool OpenSamplApp::thresholdPreviewReady(unsigned pad, const Sample* sample, float start, float end) const {
    return sample && sample == thresholdSource.get() && start == thresholdStart && end == thresholdEnd &&
        previewSensitivity == thresholdSensitivity && thresholdPreviewPad == int(pad) &&
        thresholdPreviewSequence == activePattern.load();
}

void OpenSamplApp::serviceChopAssignment() {
    const auto request = std::exchange(chopRequested, std::nullopt);
    if (page.load() != 1 || editTab.load() != 1 || sampleEditToolsOpen.load()) return;
    const bool manual = manualChopMode.load();
    const int pad = manual ? manualChopSource.load() : selectedPad.load();
    if (pad < 0 || pad >= int(slots.size())) return;
    const int mode = manual ? 0 : thresholdChopMode ? 2 : 1;
    if (mode == 2) refreshThresholdPreview(unsigned(pad));
    if (!request || recording.load() || request->sequence != activePattern.load() ||
        request->pad != pad || request->mode != mode) return;
    const auto sample = request->sample.lock();
    if (!sample || sample != (manual ? manualSourceSample : std::atomic_load(&slots[size_t(pad)].sample))) return;

    EditHistoryScope history(*this);
    if (manual) {
        notice.store(assignManualChopsToNewSequence() ? 4 : 2);
    } else if (chopSample(unsigned(pad), mode == 2 ? &thresholdBoundaries : nullptr)) {
        activeBank.store(pad / 16);
        selectedPad.store((pad / 16) * 16);
        clearChopTune();
        page.store(0);
        notice.store(4);
    } else notice.store(2);
}

juce::File OpenSamplApp::sampleStorageRoot() const { return sdRoot(); }

void OpenSamplApp::startTuneAnalysis(unsigned pad) {
    if (tuneAnalysis.valid()) return;
    const auto& slot = tuningChops() ? chopTuneSlots[size_t(chopTuneSelected)] : slots[pad];
    const auto sample = std::atomic_load(&slot.sample);
    if (!sample) return;
    analyzedSample = sample;
    analyzedStart = slot.start.load();
    analyzedEnd = slot.end.load();
    if (!sample->frames()) return;
    const auto [first, last] = trimMarkerRange(analyzedStart, analyzedEnd, int(sample->frames()));
    const size_t begin = size_t(first), end = size_t(last);
    try {
        tuneAnalysis = std::async(std::launch::async, [sample, begin, end] {
            const bool factoryBreak = sample->path.startsWith("/content/Samples/") &&
                begin == 0 && end == sample->frames();
            const int sourceBpm = factoryBreak ? opensampl_sample_analysis::factoryBreakBpm(
                sample->name.toStdString(), double(sample->frames()) / sample->rate) : 0;
            return opensampl_sample_analysis::analyze(sample->stereo, begin, end, sample->rate, sourceBpm);
        });
    } catch (const std::exception&) {
        analyzedTune = {};
    }
}

void OpenSamplApp::adjustTrimMarker(unsigned pad, bool start, int amount, TrimAdjustment adjustment) {
    auto& slot = slots[pad];
    const auto sample = std::atomic_load(&slot.sample);
    if (!sample || sample->frames() < 2 || (amount == 0 && adjustment != TrimAdjustment::Fader)) return;
    const int frames = int(sample->frames());
    const auto [first, last] = trimMarkerRange(slot.start.load(), slot.end.load(), frames);
    const int low = start ? 0 : first + 1;
    const int high = start ? last - 1 : frames;
    const int current = start ? first : last;
    int requested;
    if (adjustment == TrimAdjustment::Fader) {
        requested = low + int(std::lround(double(high - low) * amount / 127.));
    } else {
        const int step = adjustment == TrimAdjustment::FrameStep ? 1 :
            std::max(1, int(std::lround(frames / (127. * slot.zoom.load()))));
        requested = current + amount * step;
    }
    const int next = std::clamp(requested, low, high);
    if (current == next) return;
    const float position = trimMarkerPosition(next, frames, start);
    // Keep normalized start/end strictly ordered for existing project readers.
    if (start) slot.start.store(std::min(position, std::nextafter(slot.end.load(), 0.f)));
    else slot.end.store(std::max(position, std::nextafter(slot.start.load(), 1.f)));
    publishSampleEditFields(pad, 0, start ? 0 : 1);
}

const opensampl_sample_edit::Waveform& OpenSamplApp::sampleEditWaveform(
    const std::shared_ptr<const Sample>& sample, opensampl_sample_edit::WaveformView view) {
    using namespace opensampl_sample_edit;
    if (sampleEditWaveJob.valid() &&
        sampleEditWaveJob.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        sampleEditWaveIndexSource = sampleEditWaveJobSource;
        try { sampleEditWaveIndex = sampleEditWaveJob.get(); }
        catch (const std::exception&) { sampleEditWaveIndex.clear(); }
        sampleEditWaveSource.reset();
    }
    const bool indexed = sampleEditWaveIndexSource.lock() == sample;
    if (!indexed && !sampleEditWaveJob.valid() && sample->frames() > waveformColumns * 16u) {
        sampleEditWaveJobSource = sample;
        try {
            sampleEditWaveJob = std::async(std::launch::async, [sample] {
                return indexWaveformPeaks(sample->stereo);
            });
        } catch (const std::exception&) {
            sampleEditWaveIndexSource = sample;
            sampleEditWaveIndex.clear();
        }
    }
    if (sampleEditWaveSource.lock() != sample || sampleEditWaveView.start != view.start ||
        sampleEditWaveView.end != view.end) {
        static const std::vector<float> noIndex;
        sampleEditWavePeaks = measureWaveform(sample->stereo, view, indexed ? sampleEditWaveIndex : noIndex);
        sampleEditWaveSource = sample;
        sampleEditWaveView = view;
    }
    return sampleEditWavePeaks;
}

int OpenSamplApp::automaticChopFrames(unsigned pad, const Sample& sample,
                                     const std::vector<float>* boundaries,
                                     std::array<size_t, 17>& edges) const {
    const auto& slot = slots[pad];
    const float start = slot.start.load(), end = slot.end.load();
    if (sample.frames() == 0 || start < 0.f || end > 1.f || !(end > start)) return 0;
    if (boundaries && (boundaries->size() < 2 || boundaries->size() > edges.size() ||
        !thresholdPreviewReady(pad, &sample, start, end))) return 0;

    const int total = int(sample.frames());
    const int count = boundaries ? int(boundaries->size()) - 1 : std::clamp(slot.chopCount.load(), 2, 16);
    const auto [first, finish] = trimMarkerRange(start, end, total);
    if (finish - first < count) return 0;
    edges[0] = size_t(first);
    edges[size_t(count)] = size_t(finish);
    for (int i = 1; i < count; ++i) {
        const float fraction = boundaries ? (*boundaries)[size_t(i)] : slot.chopPositions[size_t(i)].load();
        if (!(fraction > 0.f && fraction < 1.f)) return 0;
        const size_t boundary = size_t(first) + opensampl_sample_analysis::chopFrame(fraction, size_t(finish - first));
        if (boundary <= edges[size_t(i - 1)] || boundary >= size_t(finish)) return 0;
        edges[size_t(i)] = boundary;
    }
    // Every assigned pad needs a range that the pad trim format can store.
    for (int i = 0; i < count; ++i) {
        const float begin = i == 0 ? start : trimMarkerPosition(int(edges[size_t(i)]), total, true);
        const float last = i + 1 == count ? end : trimMarkerPosition(int(edges[size_t(i + 1)]), total, false);
        if (!(begin < last)) return 0;
    }
    return count;
}

bool OpenSamplApp::chopSample(unsigned pad, const std::vector<float>* boundaries) {
    if (pad >= 128) return false;
    const auto sample = std::atomic_load(&slots[pad].sample);
    if (!sample) return false;
    std::array<size_t, 17> frames {};
    const int sliceCount = automaticChopFrames(pad, *sample, boundaries, frames);
    if (sliceCount < 2) return false;
    const unsigned count = unsigned(sliceCount);
    const float first = slots[pad].start.load(), last = slots[pad].end.load();
    std::array<std::shared_ptr<const Sample>, 16> pitchedSlices;
    std::array<bool, 16> reversed {};
    for (unsigned i = 0; i < count; ++i) {
        const auto* tune = stagedChopTune(pad, i, boundaries ? 2 : 1);
        const auto& settings = tune ? *tune : slots[pad];
        reversed[i] = settings.reverse.load();
        const double pitch = settings.pitch.load() + settings.fineTune.load() / 100.0;
        if (pitch != 0.) {
            pitchedSlices[i] = renderChopPitch(*sample, frames[i], frames[i + 1], pitch, true);
            if (!pitchedSlices[i]) return false;
        }
    }
    const unsigned firstPad = (pad / 16) * 16;
    std::array<int, opensampl_mute_group::maxGroup + 1> groupUse {};
    for (unsigned i = 0; i < slots.size(); ++i) {
        if (i >= firstPad && i < firstPad + count) continue;
        const int group = slots[i].muteGroup.load();
        if (group > 0 && group <= opensampl_mute_group::maxGroup) ++groupUse[size_t(group)];
    }
    const int chopGroup = int(std::min_element(groupUse.begin() + 1, groupUse.end()) - groupUse.begin());
    for (unsigned i = 0; i < count; ++i) {
        auto& slot = slots[firstPad + i];
        std::atomic_store(&slot.sample, pitchedSlices[i] ? pitchedSlices[i] : sample);
        std::atomic_store(&slot.layers, std::shared_ptr<const PadLayers>{});
        std::atomic_store(&slot.keygroup, std::shared_ptr<const KeygroupProgram>{});
        const float begin = i == 0 ? first : trimMarkerPosition(int(frames[i]), int(sample->frames()), true);
        const float end = i + 1 == count ? last : trimMarkerPosition(int(frames[i + 1]), int(sample->frames()), false);
        slot.start.store(pitchedSlices[i] ? 0.f : begin);
        slot.end.store(pitchedSlices[i] ? 1.f : end);
        slot.gated.store(false);
        slot.mono.store(true);
        slot.muted.store(false);
        slot.muteGroup.store(chopGroup); slot.linkedPad.store(-1); slot.stretchValues = defaultStretchValues;
        slot.fadeIn.store(0.f); slot.fadeOut.store(0.f);
        slot.articulation.store(0); slot.articulationRate.store(3); slot.articulationHits.store(3);
        for (auto& mask : slot.muteTargets) mask.store(0);
        std::atomic_store(&sampleEq6Profiles[size_t(&slot - slots.data())], std::shared_ptr<const opensampl_input_fx::PadEq6>{});
        // Slice pads should be playable immediately, even when a destination pad
        // previously had a loop or pitch/speed setting from another sample.
        slot.loop.store(false);
        slot.reverse.store(reversed[i]);
        slot.pitch.store(0);
        slot.fineTune.store(0.f);
        slot.stretch.store(1.0f);
        resetPadLfo(slot);
    }
    const int sequence = activePattern.load(std::memory_order_relaxed);
    for (unsigned i = 0; i < count; ++i) {
        const unsigned destination = firstPad + i;
        assignedChopSamples[{sequence, destination}] = std::atomic_load(&slots[destination].sample);
        captureSoundKitPad(sequence, destination);
    }
    publishTypedDrumKit();
    return true;
}

OpenSamplApp::~OpenSamplApp() {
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

bool OpenSamplApp::startArrangerVocalTake() {
    if (captureState.load(std::memory_order_acquire) != 0) return false;
    int track = playlistTrack.load();
    if (!allowsAudio(arrangerTrackType(track))) {
        track = 0;
        while (track < arrangerTrackCount && !allowsAudio(arrangerTrackType(track))) ++track;
        if (track == arrangerTrackCount) {
            track = 0;
            for (; track < arrangerTrackCount; ++track)
                if (std::none_of(playlist.clips().begin(), playlist.clips().end(),
                    [track](const auto& clip) { return clip.track == track; })) break;
        }
    }
    if (track == arrangerTrackCount) {
        arrangerRecordError.store("NO TRACK AVAILABLE FOR AUDIO");
        notice.store(2);
        return false;
    }
    if (!startStream()) {
        arrangerRecordError.store("CAN'T WRITE TO SD CARD");
        notice.store(2);
        return false;
    }
    arrangerRecordError.store(nullptr);
    if (arrangerTrackType(track) != flexibleTrack) playlistTrackTypes[size_t(track)].store(2);
    playlistTrack.store(track);
    const bool punchIn = playing.load(std::memory_order_acquire);
    const int64_t queuedSeek = punchIn ? -1 : arrangerSeekTick.exchange(-1);
    const int64_t requestedTick = punchIn ? midiAbsoluteTick.load() : queuedSeek >= 0 ? queuedSeek :
        int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
    const int64_t tick = arrangerRecordStartTick(requestedTick);
    const bool continuePlaying = punchIn && tick == requestedTick;
    arrangerCaptureEndTick.store(arrangerLoopEnabled.load() ? arrangerLoopEndTick() : 0);
    notice.store(0);
    arrangerCaptureTrack.store(track);
    arrangerCaptureTick.store(tick);
    arrangerCaptureBpm.store(bpm.load());
    capturedFrames.store(0);
    arrangerVocalPositioned.store(continuePlaying);
    arrangerCapture.store(true);
    playlistMode.store(true);
    captureState.store(1, std::memory_order_release);
    if (!continuePlaying) {
        arrangerVocalStartTick.store(tick, std::memory_order_release);
        playing.store(true, std::memory_order_release);
    }
    return true;
}

bool OpenSamplApp::startStream() {
    finishStream();
    const juce::File dir = sdRoot().getChildFile("SamplOS/Recordings");
    if (!dir.createDirectory()) return false;
    streamPath = dir.getNonexistentChildFile("Recording", ".wav", true).getFullPathName().toStdString();
    streamRing.reset();
    streamWritten = 0;
    streamFailed.store(false); streamStop.store(false);
    // Open and reserve header before arming audio; never perform file I/O in render().
    auto out = std::make_shared<std::ofstream>(streamPath, std::ios::binary | std::ios::trunc);
    if (!*out) return false;
    writeStereoPcm16Header(*out, 0);
    if (!*out) return false;
    streamThread = std::thread([this, out]() {
        std::vector<int16_t> chunk(8192 * 2);
        uint64_t written = 0;
        while (true) {
            // Observe stop before checking the queue so the callback's final
            // publication is visible before an empty queue ends the take.
            const bool stopping = streamStop.load(std::memory_order_acquire);
            const size_t frames = streamRing.pop(chunk.data(), chunk.size() / 2);
            if (!frames) {
                if (stopping) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            // PCM16 stereo RIFF has a ~4GB limit.
            if (written + frames > (uint64_t(UINT32_MAX) - 36) / 4) {
                streamFailed.store(true);
                break;
            }
            out->write(reinterpret_cast<const char*>(chunk.data()), std::streamsize(frames*4));
            if (!*out) { streamFailed.store(true); break; }
            written += frames;
        }
        if (!streamFailed.load() && written) {
            out->seekp(0);
            writeStereoPcm16Header(*out, uint32_t(written * 4));
        }
        out->close();
        if (!*out || !written) streamFailed.store(true);
        streamWritten = written;
    });
    return true;
}

void OpenSamplApp::finishStream() {
    streamStop.store(true, std::memory_order_release);
    if (streamThread.joinable()) streamThread.join();
}

bool OpenSamplApp::requestCaptureStop() noexcept {
    int active = 1;
    return captureState.compare_exchange_strong(active, 2, std::memory_order_release,
                                                std::memory_order_relaxed);
}

void OpenSamplApp::saveRecording() {
    if (captureState.load(std::memory_order_acquire) != 3) return;
    const size_t frames = capturedFrames.load(std::memory_order_acquire);
    if (arrangerCapture.load(std::memory_order_acquire)) {
        finishStream();
        const uint64_t streamed = streamWritten;
        if (streamFailed.load() || !streamed) { arrangerCapture.store(false); notice.store(2); return; }
        const int track = arrangerCaptureTrack.load();
        const float tempo = arrangerCaptureBpm.load();
        const int64_t length = std::max<int64_t>(1, int64_t(std::llround(
            double(streamed) * double(tempo) * 1024.0 / (60.0 * double(audio_rate)))));
        opensampl_playlist::Clip clip;
        clip.kind = opensampl_playlist::Kind::Audio;
        clip.track = track;
        clip.source = streamPath;
        clip.position = arrangerCaptureTick.load();
        const int64_t end = arrangerCaptureEndTick.load();
        clip.length = end > clip.position ? std::min(length, end - clip.position) : length;
        clip.sourceLength = length;
        clip.loopLength = clip.length;
        arrangerCapture.store(false);
        const auto id = playlist.add(std::move(clip));
        if (id) { playlistSelected.store(id); publishPlaylist(); page.store(7); notice.store(1); }
        else notice.store(2);
        return;
    }
    if (rollingCapture.recording()) {
        rollingCapture.prepareAssignment(frames);
        return;
    }
    if (!frames || frames > size_t(audio_rate) * 30) { notice.store(2); return; }
    const juce::File directory = sdRoot().getChildFile("SamplOS/Recordings");
    if (!directory.createDirectory()) { notice.store(2); return; }
    const auto file = directory.getNonexistentChildFile("Recording", ".wav", true);
    std::ofstream out(file.getFullPathName().toStdString(), std::ios::binary | std::ios::trunc);
    if (!out || frames > (std::numeric_limits<uint32_t>::max() - 44u) / 4u) { notice.store(2); return; }
    writeStereoPcm16Header(out, uint32_t(frames * 4));
    for (size_t i = 0; i < frames * 2; ++i) {
        const float v = std::clamp(captureBuffer[i], -1.0f, 1.0f);
        put16(out, uint16_t(int16_t(std::lrint(v * 32767.0f))));
    }
    out.close();
    if (out.good()) { scanBrowser(); notice.store(1); }
    else notice.store(2);
}

void OpenSamplApp::releaseArrangerPadTimeFx(Voice& voice) noexcept {
    if (!voice.hasTimeFx) return;
    for (auto& index : voice.timeFxSlots) {
        if (index >= 0) arrangerPadTimeFxPool[size_t(index)].release();
        index = -1;
    }
    voice.hasTimeFx = false;
    voice.timeFxTailFrames = 0;
}

void OpenSamplApp::finishVoiceRecording(Voice& voice) {
    if (voice.synthRecordOnset < 0) return;
    const unsigned write = levelRecordWrite.load(std::memory_order_relaxed);
    if (write - levelRecordRead.load(std::memory_order_acquire) < levelRecordCapacity) {
        const double tempo = voice.synthRecordTempo;
        const int duration = std::max(1, int((voice.age - voice.synthRecordAge) *
            (std::max(30., tempo) * 1024.0 / (60.0 * double(audio_rate)))));
        levelRecorded[write % levelRecordCapacity] = {int(voice.pad), voice.instrument ? voice.synthNote : voice.levelRecordPitch, 0,
            voice.synthRecordOnset, voice.synthRecordPattern, duration, voice.synthRecordClip, true};
        levelRecordWrite.store(write + 1, std::memory_order_release);
    }
    voice.synthRecordOnset = -1;
}

void OpenSamplApp::retireVoice(unsigned index, bool declick) {
    auto& voice = voices[index];
    if (declick && voice.active && (voice.lastLeft != 0.f || voice.lastRight != 0.f) &&
        stolenVoiceTailCount < stolenVoiceTails.size()) {
        stolenVoiceTails[stolenVoiceTailCount++] = {
            voice.lastLeft, voice.lastRight, voice.pad, voice.lastTrack, stealFadeFrames,
            voice.lastInstrumentBus, voice.instrumentSequence};
    }
    finishVoiceRecording(voice);
    releaseArrangerPadTimeFx(voice);
    voice.active = false;
    opensampl_knob_fx::ExternalFx::stopInstrument(voice.pluginVoice);
    voice.xland.reset();
    if (index >= 128) idleMidiVoiceMask[(index - 128) / 64] |= uint64_t(1) << ((index - 128) % 64);
}

void OpenSamplApp::makeVoiceRoom(unsigned index, unsigned incomingCost) {
    if (voices[index].active) retireVoice(index, true);
    const auto voiceCost = [](const Voice& voice) -> unsigned {
        return voice.instrument && voice.instrument->patch.bell.bank ? 2u : 1u;
    };
    unsigned usage = 0;
    unsigned retained = 0;
    for (unsigned entry = 0; entry < activeVoiceCount; ++entry) {
        const unsigned candidate = activeVoiceIndices[entry];
        if (!voices[candidate].active) {
            retireVoice(candidate, false);
            activeVoiceRegistered[candidate] = false;
            continue;
        }
        activeVoiceIndices[retained++] = candidate;
        usage += voiceCost(voices[candidate]);
    }
    activeVoiceCount = retained;
    while (usage + incomingCost > maxActiveVoices) {
        unsigned victimEntry = 0;
        int victimPriority = -1;
        double victimAge = -1.0;
        for (unsigned entry = 0; entry < activeVoiceCount; ++entry) {
            const auto& voice = voices[activeVoiceIndices[entry]];
            // Evict retiring FX or released notes before sustained voices.
            const int priority = voice.muteGroupFade >= 0 || voice.synthReleased ||
                (voice.hasTimeFx && voice.age / double(audio_rate) >= voice.durationSeconds &&
                 voice.durationSeconds >= 0.0) ? 2 : voice.sequenced ? 1 : 0;
            if (priority > victimPriority || (priority == victimPriority && voice.age > victimAge)) {
                victimEntry = entry;
                victimPriority = priority;
                victimAge = voice.age;
            }
        }
        const unsigned victim = activeVoiceIndices[victimEntry];
        usage -= voiceCost(voices[victim]);
        retireVoice(victim, true);
        activeVoiceIndices[victimEntry] = activeVoiceIndices[--activeVoiceCount];
        activeVoiceRegistered[victim] = false;
        voiceLimitSteals.fetch_add(1, std::memory_order_relaxed);
    }
}

namespace {
int64_t padLightTimeMs(std::chrono::steady_clock::time_point now) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
}
} // namespace

void OpenSamplApp::flashPlaybackPad(unsigned pad, int sequence) {
    if (sequence < 0 || size_t(sequence) >= sequencePadFlashUntilMs.size() ||
        mixExportActive.load(std::memory_order_relaxed)) return;
    const auto deadline = padLightTimeMs(Clock::now()) + 75;
    sequencePadFlashUntilMs[size_t(sequence)][pad].store(deadline, std::memory_order_relaxed);
    arrangementPadFlashUntilMs[pad].store(deadline, std::memory_order_relaxed);
}

int OpenSamplApp::rememberGlidePitch(const GlideLane& lane, int pitch) {
    uint64_t hash = lane.clip;
    for (const uint64_t field : {uint64_t(lane.pad), uint64_t(lane.sequence), uint64_t(lane.track),
                                 uint64_t(lane.origin), uint64_t(lane.midiPort), uint64_t(lane.midiChannel),
                                 uint64_t(lane.songSegmentStart)})
        hash ^= field + 0x9e3779b97f4a7c15ULL + (hash << 6) + (hash >> 2);
    auto& bucket = glidePitches[size_t(hash % glidePitches.size())];
    auto* oldest = &bucket.front();
    for (auto& entry : bucket) {
        if (entry.stamp && entry.lane == lane) {
            const int previous = entry.pitch;
            entry.pitch = pitch;
            entry.stamp = ++glidePitchStamp;
            return previous;
        }
        if (entry.stamp < oldest->stamp) oldest = &entry;
    }
    *oldest = {lane, pitch, ++glidePitchStamp};
    return pitch;
}

opensampl_sample_lfo::Settings OpenSamplApp::readPadLfo(const Slot& slot) {
    using std::memory_order_relaxed;
    const auto depth = slot.modDepth.load(memory_order_relaxed);
    if (depth <= 0.f) return {};
    return {slot.modRate.load(memory_order_relaxed), depth,
        slot.modShape.load(memory_order_relaxed), slot.modTarget.load(memory_order_relaxed),
        slot.modDivision.load(memory_order_relaxed), slot.modFree.load(memory_order_relaxed)};
}

void OpenSamplApp::resetPadLfo(Slot& slot) {
    const opensampl_sample_lfo::Settings defaults;
    slot.modRate.store(defaults.rate);
    slot.modDepth.store(defaults.depth);
    slot.modShape.store(defaults.shape);
    slot.modTarget.store(defaults.target);
    slot.modDivision.store(defaults.division);
    slot.modFree.store(defaults.free);
}

OpenSamplApp::Voice* OpenSamplApp::startVoice(unsigned pad, unsigned velocity, bool fromSequencer, int pitch, int lengthTicks, int durationMicro, int arrangerTrack, int soundSequence, uint64_t arrangerClipId, bool progressionVoice, int instrumentPitch, int linkSourcePad, int notePan, opensampl::ChopSlice chop,
                                         int64_t songSegmentStart, const PadLayer* layer, bool extraLayer, bool firstLayerVoice, uint32_t layerStrike,
                                         PadNoteOrigin noteOrigin, unsigned layerIndex, size_t midiPort, int midiChannel, int previousPitch) {
    if (!velocity) return nullptr;
    const auto soundKit = soundSequence >= 0 && soundSequence < 128
        ? std::atomic_load(&playbackSoundKits[size_t(soundSequence)]) : nullptr;
    const PadAssignment* sound = soundKit ? &(*soundKit)[pad] : nullptr;
    const int instrumentSequence = soundSequence >= 0 ? soundSequence : activePattern.load(std::memory_order_relaxed);
    const auto instrument = instrumentSequence >= 0 && instrumentSequence < 128
        ? std::atomic_load(&sequenceInstruments[size_t(instrumentSequence)]) : nullptr;
    if (instrument && instrument->type == opensampl_instruments::Instrument::XLand && !instrument->xland)
        return nullptr;
    // A missing sequence kit must never fall back to the currently selected pad.
    if (soundSequence >= 0 && !sound && !instrument) return nullptr;
    const int portamentoMs = !instrument && !chop.active() && linkSourcePad < 0 && fromSequencer &&
        noteOrigin != PadNoteOrigin::Other && !progressionVoice
        ? (sound ? sound->portamentoMs : slots[pad].portamentoMs.load(std::memory_order_relaxed)) : 0;
    const auto lastPitch = [&] {
        if (!portamentoMs) return pitch;
        return rememberGlidePitch({arrangerClipId, midiPort, stopGeneration.load(std::memory_order_relaxed),
                                  pad, instrumentSequence, arrangerTrack, midiChannel, noteOrigin, songSegmentStart}, pitch);
    };
    const auto keygroup = !instrument && !chop.active() ?
        (sound ? sound->keygroup : std::atomic_load(&slots[pad].keygroup)) : nullptr;
    if (!instrument && !chop.active() && !layer) {
        if (keygroup) {
            previousPitch = lastPitch();
            if (++layerStrikeCounter == 0) ++layerStrikeCounter;
            const auto strike = layerStrikeCounter;
            auto& cycle = layerCycle[size_t(std::clamp(instrumentSequence, 0, 127))][pad];
            bool advanceCycle = false;
            Voice* lead = nullptr;
            for (size_t index = 0; index < keygroup->zones.size(); ++index) {
                const auto& zone = keygroup->zones[index];
                if (pitch < zone.low || pitch > zone.high) continue;
                std::array<unsigned, 4> eligible {};
                unsigned count = 0;
                for (unsigned i = 0; i < zone.samples.layers.size(); ++i) {
                    const auto& candidate = zone.samples.layers[i];
                    if (!candidate.sample || candidate.muted) continue;
                    if (zone.samples.mode == LayerPlay::Velocity &&
                        (int(velocity) < candidate.low || int(velocity) > candidate.high)) continue;
                    eligible[count++] = i;
                }
                if (!count) continue;
                unsigned first = 0, last = count;
                if (zone.samples.mode == LayerPlay::Cycle) {
                    first = unsigned(cycle % count);
                    last = first + 1;
                    advanceCycle = true;
                } else if (zone.samples.mode == LayerPlay::Random) {
                    layerRandom ^= layerRandom << 13;
                    layerRandom ^= layerRandom >> 17;
                    layerRandom ^= layerRandom << 5;
                    first = unsigned(layerRandom % count);
                    last = first + 1;
                }
                for (unsigned n = first; n < last; ++n) {
                    const auto i = eligible[n];
                    auto* voice = startVoice(pad, velocity, fromSequencer, pitch, lengthTicks, durationMicro,
                                             arrangerTrack, soundSequence, arrangerClipId, progressionVoice,
                                             instrumentPitch, linkSourcePad, notePan, chop, songSegmentStart, &zone.samples.layers[i],
                                             true, !lead, strike, noteOrigin, unsigned(index * 4 + i),
                                             midiPort, midiChannel, previousPitch);
                    if (!lead) lead = voice;
                }
            }
            if (advanceCycle) ++cycle;
            if (lead && keygroup->polyphony && activeVoiceCount > keygroup->polyphony) {
                const auto samePart = [&](const Voice& voice) {
                    return voice.active && voice.nativeKeygroup && voice.pad == pad &&
                        voice.muteGroupSequence == instrumentSequence && voice.arrangerTrack == arrangerTrack &&
                        voice.arrangerClipId == arrangerClipId && voice.muteGroupFade < 0;
                };
                const auto currentStrike = lead->layerStrike;
                std::array<uint32_t, maxActiveVoices> notes {};
                unsigned count = 0;
                const Voice* victim = nullptr;
                for (unsigned n = 0; n < activeVoiceCount; ++n) {
                    const auto& voice = voices[activeVoiceIndices[n]];
                    if (!samePart(voice) || voice.layerStrike == currentStrike) continue;
                    if (std::find(notes.begin(), notes.begin() + count, voice.layerStrike) == notes.begin() + count &&
                        count < notes.size()) notes[count++] = voice.layerStrike;
                    if (!victim || (voice.releaseStarted >= 0.0) > (victim->releaseStarted >= 0.0) ||
                        ((voice.releaseStarted >= 0.0) == (victim->releaseStarted >= 0.0) && voice.age > victim->age))
                        victim = &voice;
                }
                if (victim && count >= keygroup->polyphony) {
                    const auto stolen = victim->layerStrike;
                    for (unsigned n = 0; n < activeVoiceCount; ++n) {
                        auto& voice = voices[activeVoiceIndices[n]];
                        if (samePart(voice) && voice.layerStrike == stolen)
                            voice.muteGroupFade = opensampl_mute_group::fadeFrames;
                    }
                }
            }
            return lead;
        }
        const auto layered = sound ? sound->layers : std::atomic_load(&slots[pad].layers);
        if (layered) {
            std::array<unsigned, 4> eligible {};
            unsigned count = 0;
            for (unsigned i = 0; i < layered->layers.size(); ++i) {
                const auto& candidate = layered->layers[i];
                if (candidate.muted || (i > 0 && !candidate.sample)) continue;
                if (layered->mode == LayerPlay::Velocity &&
                    (int(velocity) < candidate.low || int(velocity) > candidate.high)) continue;
                eligible[count++] = i;
            }
            if (!count) return nullptr;
            previousPitch = lastPitch();
            unsigned first = 0, last = count;
            if (layered->mode == LayerPlay::Cycle) {
                auto& next = layerCycle[size_t(std::clamp(instrumentSequence, 0, 127))][pad];
                first = next % count;
                next = uint8_t((first + 1) % count);
                last = first + 1;
            } else if (layered->mode == LayerPlay::Random) {
                layerRandom ^= layerRandom << 13;
                layerRandom ^= layerRandom >> 17;
                layerRandom ^= layerRandom << 5;
                first = layerRandom % count;
                last = first + 1;
            }
            if (last - first > 1 && ++layerStrikeCounter == 0) ++layerStrikeCounter;
            const uint32_t strike = last - first > 1 ? layerStrikeCounter : 0;
            Voice* started = nullptr;
            for (unsigned n = first; n < last; ++n) {
                const auto index = eligible[n];
                auto* voice = startVoice(pad, velocity, fromSequencer, pitch, lengthTicks, durationMicro,
                                         arrangerTrack, soundSequence, arrangerClipId, progressionVoice,
                                         instrumentPitch, linkSourcePad, notePan, chop, songSegmentStart,
                                         &layered->layers[index], index != 0, started == nullptr, strike,
                                         noteOrigin, index, midiPort, midiChannel, previousPitch);
                if (!started) started = voice;
            }
            return started;
        }
    }
    const auto sample = instrument ? nullptr : extraLayer ? layer->sample :
        sound ? sound->sample : std::atomic_load(&slots[pad].sample);
    if (!instrument && (!sample || !sample->frames() || (sound ? sound->muted : slots[pad].muted.load())))
        return nullptr;
    const bool mono = !instrument && (chop.active() || (sound ? sound->mono : slots[pad].mono.load(std::memory_order_relaxed)));
    const bool padHold = !chop.active() &&
        ((layer && layer->keygroup) || (sound ? sound->gated : slots[pad].gated.load(std::memory_order_relaxed)));
    if (!layer) previousPitch = lastPitch();
    const unsigned glideFrames = portamentoMs > 0 && previousPitch != pitch
        ? std::max(1u, audio_rate * unsigned(portamentoMs) / 1000u) : 0u;
    const int gateTicks = lengthTicks > 0 ? lengthTicks : (fromSequencer ? 16 : 0);
    const double noteDuration = fromSequencer && (padHold || instrument || portamentoMs) && gateTicks > 0
        ? double(durationMicro > 0 ? durationMicro : gateTicks * 16) * 60.0
            / (double((playlistMode.load() || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(audibleSequence())) * 1024.0)
        : -1.0;
    double increment = 1.0;
    if (sample) {
        const double semitones = chop.active() ? chop.semitones :
            double(sound ? sound->pitch : slots[pad].pitch.load(std::memory_order_relaxed)) +
            double(sound ? sound->fineTune : slots[pad].fineTune.load(std::memory_order_relaxed)) / 100.0 +
            (layer ? layer->tune : 0.f);
        const int playedPitch = layer && layer->fixedPitch ? 60 : pitch;
        increment = (sample->rate / double(audio_rate)) * std::exp2((semitones + playedPitch - 60) / 12.0);
    }
    if (portamentoMs > 0) {
        for (unsigned n = 0; n < activeVoiceCount; ++n) {
            auto& previous = voices[activeVoiceIndices[n]];
            if (!previous.active || previous.chop || previous.instrument || previous.pad != pad ||
                previous.layerIndex != layerIndex || previous.muteGroupSequence != instrumentSequence ||
                previous.arrangerTrack != arrangerTrack || previous.arrangerClipId != arrangerClipId ||
                previous.noteOrigin != noteOrigin || previous.songSegmentStart != songSegmentStart ||
                previous.muteGroupFade >= 0) continue;
            if (noteOrigin == PadNoteOrigin::External &&
                (previous.externalPort != midiPort || previous.externalChannel != midiChannel)) continue;

            const bool heldNote = noteOrigin == PadNoteOrigin::Levels
                ? previous.synthLevelKey >= 0 &&
                    levelsPadHeld[size_t(previous.synthLevelKey)].load(std::memory_order_relaxed)
                : noteOrigin == PadNoteOrigin::External
                    ? previous.externalNote >= 0 && !previous.externalGateReleased
                    : previous.age + 0.5 < previous.noteEndAge;
            const bool hasSource = (previous.position >= double(previous.begin) &&
                previous.position < double(previous.end)) || (sound ? sound->loop : slots[pad].loop.load());
            if (glideFrames && heldNote && hasSource && previous.sample == sample && previous.releaseStarted < 0.0) {
                finishVoiceRecording(previous);
                previous.glideFrames = glideFrames;
                previous.glideFactor = std::pow(increment / previous.increment, 1.0 / previous.glideFrames);
                previous.glideTarget = increment;
                previous.noteEndAge = previous.age + noteDuration * audio_rate;
                previous.durationSeconds = padHold && noteOrigin == PadNoteOrigin::Sequence
                    ? previous.noteEndAge / audio_rate : -1.0;
                previous.notePan = std::clamp(notePan, -100, 100) * .01f + (layer ? layer->pan : 0.f);
                previous.layerStrike = layerStrike;
                flashPlaybackPad(pad, soundSequence);
                return &previous;
            }
            previous.articulationHits = 0;
            previous.muteGroupFade = opensampl_mute_group::fadeFrames;
        }
    }
    unsigned voiceIndex = pad;
    if (extraLayer || (fromSequencer && (lengthTicks > 0 || arrangerTrack >= 0)) ||
        (!instrument && !mono && !manualChopMode.load(std::memory_order_relaxed))) {
        // Prefer an idle polyphonic voice. A rotating overwrite can cut off
        // sustained chord tones even when most of the pool is free.
        constexpr unsigned poolStart = 128u;
        constexpr unsigned poolSize = 128u;
        // A 128-bit idle bitmap is refreshed at each callback boundary and
        // consumed as notes are scheduled. The common case takes constant
        // time instead of inspecting all 128 polyphonic voices per strike.
        // Progression chords have a separate voice budget inside the shared
        // MIDI pool. Steal the oldest progression note only; never evict an
        // unrelated Arranger/sequence note to enforce this mode's limit.
        unsigned progressionCount = 0;
        unsigned oldestProgression = poolStart;
        double oldestProgressionAge = -1.0;
        if (progressionVoice) {
            for (unsigned n = 0; n < activeVoiceCount; ++n) {
                const unsigned i = activeVoiceIndices[n];
                if (!voices[i].active || !voices[i].progressionVoice) continue;
                ++progressionCount;
                if (voices[i].age > oldestProgressionAge) {
                    oldestProgressionAge = voices[i].age;
                    oldestProgression = i;
                }
            }
        }
        const bool stealProgression = progressionVoice && progressionCount >= maxProgressionVoices;
        if (stealProgression) {
            voiceIndex = oldestProgression;
            idleMidiVoiceMask[(voiceIndex - poolStart) / 64u] &=
                ~(uint64_t(1) << ((voiceIndex - poolStart) % 64u));
        } else {
        const uint64_t lower = idleMidiVoiceMask[0];
        const uint64_t upper = idleMidiVoiceMask[1];
        if (lower || upper) {
            const unsigned word = lower ? 0u : 1u;
            const unsigned bit = unsigned(__builtin_ctzll(word == 0 ? lower : upper));
            voiceIndex = poolStart + word * 64u + bit;
            idleMidiVoiceMask[word] &= ~(uint64_t(1) << bit);
        } else {
            // Saturation is uncommon. Keep the previous oldest-voice policy
            // rather than sacrificing sustain or changing the sound engine.
            unsigned oldestIndex = poolStart;
            double oldestAge = -1.0;
            for (unsigned n = 0; n < poolSize; ++n) {
                const unsigned candidate = poolStart + n;
                if (!voices[candidate].active) { oldestIndex = candidate; break; }
                if (voices[candidate].age > oldestAge) {
                    oldestAge = voices[candidate].age;
                    oldestIndex = candidate;
                }
            }
            voiceIndex = oldestIndex;
        }
        }
    }
    if (instrument && instrument->patch.bassDrum.enabled) {
        for (unsigned n = 0; n < activeVoiceCount; ++n) {
            const unsigned i = activeVoiceIndices[n];
            const auto& previous = voices[i];
            if (!previous.active || !previous.instrument || !previous.instrument->patch.bassDrum.enabled)
                continue;
            const bool samePart = arrangerTrack >= 0 && previous.arrangerTrack >= 0 ?
                previous.arrangerTrack == arrangerTrack : previous.instrumentSequence == instrumentSequence;
            if (samePart) retireVoice(i, true);
        }
    }
    const auto& replacedVoice = voices[voiceIndex];
    const bool replacingBrass = replacedVoice.active && replacedVoice.instrument &&
        replacedVoice.instrument->patch.brass.bank;
    if (instrument && instrument->patch.brass.bank && !replacingBrass) {
        unsigned count = 0;
        unsigned victim = voiceIndex;
        double oldest = -1.;
        bool released = false;
        for (unsigned n = 0; n < activeVoiceCount; ++n) {
            const unsigned i = activeVoiceIndices[n];
            const auto& previous = voices[i];
            if (!previous.active || !previous.instrument || !previous.instrument->patch.brass.bank) continue;
            ++count;
            if ((previous.synthReleased && !released) ||
                (previous.synthReleased == released && previous.age > oldest)) {
                oldest = previous.age;
                released = previous.synthReleased;
                victim = i;
            }
        }
        if (count >= triad3::Engine::brassVoices) retireVoice(victim, true);
    }
    makeVoiceRoom(voiceIndex, instrument && instrument->patch.bell.bank ? 2u : 1u);
    if (voiceIndex >= 128)
        idleMidiVoiceMask[(voiceIndex - 128) / 64] &= ~(uint64_t(1) << ((voiceIndex - 128) % 64));
    auto& voice = voices[voiceIndex];
    opensampl_knob_fx::ExternalFx::stopInstrument(voice.pluginVoice);
    voice.notePan = std::clamp(notePan, -100, 100) * .01f + (layer ? layer->pan : 0.f);
    voice.xland.reset();
    releaseArrangerPadTimeFx(voice);
    voice.synthRecordOnset = -1;
    voice.synthLevelKey = -1;
    voice.lastLeft = voice.lastRight = 0.f;
    voice.lastTrack = -1;
    voice.lastInstrumentBus = -1;
    voice.progressionVoice = progressionVoice;
    voice.pad = pad;
    voice.gatePad = linkSourcePad < 0 ? pad : unsigned(linkSourcePad);
    voice.soundSequence = soundSequence;
    voice.soundKit = soundKit;
    voice.sampleEq6 = instrument ? nullptr : sound ? sound->eq6 : std::atomic_load(&sampleEq6Profiles[pad]);
    if (voice.sampleEq6) voice.sampleEq6Bands = voice.sampleEq6->filters(float(audio_rate));
    voice.insertKit = !instrument && soundSequence >= 0 && soundSequence < 128
        ? std::atomic_load(&playbackInsertKits[size_t(soundSequence)]) : nullptr;
    voice.arrangerTrack = arrangerTrack;
    voice.arrangerClipId = arrangerClipId;
    voice.songSegmentStart = songSegmentStart;
    // Playback mode belongs to the source sequence's pad, not the currently
    // selected sequence. A one-shot ignores sequenced note-off entirely.
    // PAD HOLD follows the MIDI note length, independently for each voice.
    voice.externalNote = -1;
    voice.externalGateReleased = false;
    voice.instrument = instrument;
    voice.instrumentSequence = voice.instrument ? instrumentSequence : -1;
    if (voice.instrument) {
        voice.synth.setSampleRate(float(audio_rate));
        voice.synth.patch = voice.instrument->patch;
        voice.synth.allNotesOff();
        voice.synthNote = std::clamp(instrumentPitch >= 0 ? instrumentPitch :
            fromSequencer ? pitch : midi_grid::drum_key_for_pad(int(pad)), 0, 127);
        voice.synthLevelKey = -1;
        if (voice.instrument->externalUid) {
            voice.active = false;
            voice.pluginVoice = externalKnobFx.startInstrument(voice.instrument->externalUid,
                voice.synthNote, int(velocity), voice.instrument->controls.data(), voice.instrumentSequence);
            if (!voice.pluginVoice) {
                if (voiceIndex >= 128)
                    idleMidiVoiceMask[(voiceIndex - 128) / 64] |= uint64_t(1) << ((voiceIndex - 128) % 64);
                return nullptr;
            }
        } else if (voice.instrument->xland)
            voice.xland.start(*voice.instrument->xland, voice.synthNote, int(velocity), float(audio_rate), xlandStream.get());
        else voice.synth.noteOn(voice.synthNote, 1.f, velocity / 127.f);
        voice.synthReleased = false;
        voice.synthRecordOnset = -1;
    }
    voice.chop = chop.active();
    voice.extraLayer = extraLayer;
    voice.layerStrike = layerStrike;
    voice.layerIndex = layerIndex;
    voice.noteOrigin = portamentoMs || (keygroup && noteOrigin == PadNoteOrigin::Levels) ?
        noteOrigin : PadNoteOrigin::Other;
    voice.noteEndAge = noteDuration * audio_rate;
    voice.glideFrames = glideFrames;
    voice.glideTarget = increment;
    voice.sampleLoopBegin = layer ? layer->loopBegin : 0;
    voice.sampleLoopEnd = layer ? layer->loopEnd : 0;
    voice.sampleLoopCrossfade = layer ? layer->loopCrossfade : 0;
    voice.nativeKeygroup = layer && layer->keygroup;
    if (voice.nativeKeygroup) {
        auto& envelope = voice.keygroupEnvelope;
        envelope = layer->envelope;
        const auto& slot = slots[pad];
        const unsigned edits = sound ? sound->keygroupEnvelopeEdits : slot.keygroupEnvelopeEdits.load();
        if (edits & 1u) envelope.attack = sound ? sound->attack : slot.attack.load();
        if (edits & 2u) envelope.decay = sound ? sound->decay : slot.decay.load();
        if (edits & 4u) envelope.sustain = sound ? sound->sustain : slot.sustain.load();
        if (edits & 8u) envelope.release = sound ? sound->release : slot.release.load();
    }
    voice.keygroupPedalHeld = false;
    voice.keygroupBend = 1.0;
    voice.articulation = voice.instrument || voice.chop ? 0 : sound ? sound->articulation : slots[pad].articulation.load(std::memory_order_relaxed);
    voice.articulationHits = 0;
    voice.articulationNext = voice.articulationPeriod = 0;
    voice.articulationGate = !fromSequencer && voice.articulation == 2;
    if (voice.articulation) {
        const int rate = sound ? sound->articulationRate : slots[pad].articulationRate.load(std::memory_order_relaxed);
        const int hits = sound ? sound->articulationHits : slots[pad].articulationHits.load(std::memory_order_relaxed);
        const float tempo = (playlistMode.load() || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(instrumentSequence);
        voice.articulationPeriod = voice.articulationNext = std::max(1u, unsigned(double(audio_rate) * 60.0 /
            (std::max(1.f, tempo) * opensampl_sample_pad::repeatsPerBeat[size_t(rate)])));
        voice.articulationHits = voice.articulation == 3 ? int((hits - 1) * velocity / 127) : hits - 1;
    }
    voice.durationSeconds = padHold || voice.instrument ? noteDuration : -1.0;
    voice.muteGroup = 0;
    voice.muteGroupFade = -1;
    voice.releaseStarted = -1.0;
    voice.releaseLevel = 0.0;
    voice.active = false;
    voice.sequenced = fromSequencer;
    voice.sample = sample;
    if (!voice.instrument) {
    voice.muteGroup = sound ? sound->muteGroup : slots[pad].muteGroup.load(std::memory_order_relaxed);
    voice.muteGroupSequence = instrumentSequence;
    const std::array<uint64_t, 2> muteTargets = sound ? sound->muteTargets : std::array<uint64_t, 2>{{
        slots[pad].muteTargets[0].load(std::memory_order_relaxed),
        slots[pad].muteTargets[1].load(std::memory_order_relaxed)
    }};
    if (firstLayerVoice && (mono || voice.muteGroup > 0 || muteTargets[0] || muteTargets[1])) {
        for (unsigned i = 0; i < activeVoiceCount; ++i) {
            auto& previous = voices[activeVoiceIndices[i]];
            if (!previous.active || previous.instrument || previous.muteGroupSequence != voice.muteGroupSequence ||
                previous.muteGroupFade >= 0) continue;
            const bool mutedByGroup = voice.muteGroup > 0 && previous.muteGroup == voice.muteGroup;
            const bool mutedByTarget = previous.pad != pad &&
                (muteTargets[previous.pad / 64] & (uint64_t(1) << (previous.pad % 64)));
            const bool samePadLane = previous.pad == pad && (!portamentoMs ||
                (previous.arrangerTrack == arrangerTrack && previous.arrangerClipId == arrangerClipId));
            if ((mono && samePadLane) || mutedByGroup || mutedByTarget) {
                previous.articulationHits = 0;
                previous.muteGroupFade = opensampl_mute_group::fadeFrames;
            }
        }
    }
    const auto frames = voice.sample->frames();
    const float start = std::clamp(voice.chop ? chop.start : extraLayer ? layer->start : sound ? sound->start : slots[pad].start.load(), 0.0f, 1.0f);
    const float end = std::clamp(voice.chop ? chop.end : extraLayer ? layer->end : sound ? sound->end : slots[pad].end.load(), start, 1.0f);
    voice.begin = voice.chop ? std::min(frames - 1, size_t(std::llround(start * frames))) :
        size_t(std::floor(start * (frames - 1)));
    voice.end = std::min(frames, std::max<size_t>(voice.begin + 1, size_t(voice.chop ? std::round(end * frames) : std::ceil(end * frames))));
    if (voice.sampleLoopEnd) {
        voice.sampleLoopBegin = std::max(voice.sampleLoopBegin, voice.begin);
        voice.sampleLoopEnd = std::min(voice.sampleLoopEnd, voice.end);
        voice.sampleLoopCrossfade = voice.sampleLoopEnd > voice.sampleLoopBegin ?
            std::min(voice.sampleLoopCrossfade, (voice.sampleLoopEnd - voice.sampleLoopBegin) / 2) : 0;
    }
    voice.reverse = voice.chop ? chop.reverse : extraLayer ? layer->reverse : sound ? sound->reverse : slots[pad].reverse.load(std::memory_order_relaxed);
    voice.sequenced = fromSequencer;
    voice.position = voice.reverse ? double(voice.end - 1) : double(voice.begin);
    voice.increment = glideFrames ? increment * std::exp2((previousPitch - pitch) / 12.0) : increment;
    if (glideFrames)
        voice.glideFactor = std::pow(increment / voice.increment, 1.0 / glideFrames);
    // A pad can sound simultaneously in several Arranger sequences. Cache
    // sequence EQ on the voice; the shared pad cache cannot represent both.
    if (sound) {
        voice.sequenceEqGains = {
            std::pow(10.0f, sound->eqLow / 20.0f),
            std::pow(10.0f, sound->eqMid / 20.0f),
            std::pow(10.0f, sound->eqHigh / 20.0f)
        };
    } else voice.sequenceEqGains = {1.0f,1.0f,1.0f};
    voice.sequenceInsertMask = 0;
    voice.hasExtendedFx = false;
    if (voice.insertKit) {
        for (size_t fx = 0; fx < padInsertSlots; ++fx) {
            const auto& saved = (*voice.insertKit)[pad][fx];
            if (saved.enabled && opensampl_fx::extendedPadEffect(saved.type)) voice.hasExtendedFx = true;
            if (saved.enabled && ((saved.type >= 1 && saved.type <= 12) ||
                                  (saved.type >= 15 && saved.type <= 17)))
                voice.sequenceInsertMask |= uint8_t(1u << fx);
        }
    }
    // Only filter delay elements are voice-specific.
    voice.postEq6State = {};
    voice.fxFilterL.fill(0.0f); voice.fxFilterR.fill(0.0f);
    voice.eqLpL = voice.eqLpR = voice.eqHpL = voice.eqHpR = 0;
    voice.fxEnvelope.fill(0.0f); voice.fxSlowEnvelope.fill(0.0f);
    voice.fxLowL.fill(0.0f); voice.fxLowR.fill(0.0f);
    voice.fxHoldL.fill(0.0f); voice.fxHoldR.fill(0.0f); voice.fxHoldCounter.fill(0);
    voice.postLimiterEnvelope.fill(0.0f);
    voice.postPanPhase.fill(0.0f);
    voice.postGateState = {};
    voice.postDeEsserState = {};
    }
    voice.age = 0;
    voice.lfoBeats = 0.;
    voice.lfoFilter = {};
    voice.lfoSequence = instrumentSequence;
    voice.lfo = {};
    voice.lfoOrigin = {};
    if (!voice.chop && !voice.instrument) {
        voice.lfo = sound ? opensampl_sample_lfo::Settings{sound->modRate, sound->modDepth,
            sound->modShape, sound->modTarget, sound->modDivision, sound->modFree} : readPadLfo(slots[pad]);
        auto& clock = padLfoClocks[size_t(instrumentSequence)][pad];
        clock.start(sampleLfoFrame, sampleLfoBeats);
        voice.lfoOrigin = clock;
    }

    voice.gain = float(!fromSequencer && fullLevelEnabled.load(std::memory_order_relaxed) ? 127u : velocity) / 127.0f;
    if (layer) {
        if (voice.nativeKeygroup) voice.gain = 1.f + (voice.gain - 1.f) * layer->velocitySensitivity;
        voice.gain *= layer->gain;
    }
    voice.active = voice.gain > 0;
    if (voice.active && fromSequencer) flashPlaybackPad(pad, soundSequence);
    if (voice.active && voice.insertKit) {
        for (size_t fx = 0; fx < padInsertSlots; ++fx) {
            const auto& insert = (*voice.insertKit)[pad][fx];
            if (!insert.enabled || insert.mix <= 0.f || (insert.type != 13 && insert.type != 14)) continue;
            auto free = std::find_if(arrangerPadTimeFxPool.begin(), arrangerPadTimeFxPool.end(),
                [](const auto& state) { return state.track == -1; });
            if (free == arrangerPadTimeFxPool.end()) continue;
            free->track = int(voiceIndex);
            voice.timeFxSlots[fx] = int(free - arrangerPadTimeFxPool.begin());
            voice.hasTimeFx = true;
            voice.sequenceInsertMask |= uint8_t(1u << fx);
            if (insert.prepared) voice.timeFxTailFrames += insert.prepared->tailFrames;
        }
    }
    if (voice.active && !activeVoiceRegistered[voiceIndex]) {
        activeVoiceRegistered[voiceIndex] = true;
        activeVoiceIndices[activeVoiceCount++] = voiceIndex;
        if (activeVoiceCount > peakPolyphony.load(std::memory_order_relaxed))
            peakPolyphony.store(activeVoiceCount, std::memory_order_relaxed);
    }
    if (firstLayerVoice && !instrument && !voice.chop && linkSourcePad < 0) {
        const int target = sound ? sound->linkedPad : slots[pad].linkedPad.load(std::memory_order_relaxed);
        if (target >= 0 && target < 128 && unsigned(target) != pad)
            startVoice(unsigned(target), velocity, fromSequencer, 60, lengthTicks, durationMicro,
                       arrangerTrack, soundSequence, arrangerClipId, progressionVoice, -1, int(pad), 0, {}, songSegmentStart);
    }
    return &voice;
}

void OpenSamplApp::requestProjectPreview() {
    const auto selected = projectSelectedFile();
    const auto wav = selected.getSiblingFile(selected.getFileNameWithoutExtension()+".wav");
    requestFilePreview(selected.existsAsFile() && browserAudio(wav) && !wav.isSymbolicLink() ?
        wav : juce::File());
}

void OpenSamplApp::requestFilePreview(const juce::File& file, double rate, Clock::time_point notBefore,
                                      const juce::File& sourceRoot) {
    auto request = std::make_shared<PreviewRequest>();
    request->file = file;
    request->sourceRoot = sourceRoot;
    request->notBefore = notBefore;
    request->voice.page = page.load();
    request->voice.rate = rate;
    if (request->voice.page == 4)
        projectPreviewStatus.store(file == juce::File() ? ProjectPreviewStatus::Idle :
            ProjectPreviewStatus::Reading);
    std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>(std::move(request)));
}

void OpenSamplApp::requestPadPreview(int pad) {
    const auto& slot = slots[size_t(pad)];
    const auto sample = std::atomic_load(&slot.sample);
    if (!sample || !sample->frames()) return;

    auto request = std::make_shared<PreviewRequest>();
    const auto frames = sample->frames();
    const float start = std::clamp(slot.start.load(), 0.f, 1.f);
    const float end = std::clamp(slot.end.load(), start, 1.f);
    auto& voice = request->voice;
    voice.sample = sample;
    voice.begin = size_t(std::floor(start * (frames - 1)));
    voice.end = std::min(frames, std::max(voice.begin + 1, size_t(std::ceil(end * frames))));
    voice.rate = std::exp2((slot.pitch.load() + slot.fineTune.load() / 100.0) / 12.0) *
        slot.stretch.load();
    voice.reverse = slot.reverse.load();
    std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>(std::move(request)));
}

void OpenSamplApp::servicePreview() {
    const auto request = std::atomic_load(&previewRequested);
    if (!request || request == previewServiced || Clock::now() < request->notBefore) return;
    previewServiced = request;
    auto voice = request->voice;
    if (!voice.sample && request->file != juce::File()) {
        juce::File root;
        {
            std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
            if (page.load() != voice.page) return;
            root = voice.page == 4 ? sdRoot() : request->sourceRoot != juce::File() ? request->sourceRoot : browserRoot;
        }
        const auto& file = request->file;
        if (opensampl_browser::withinSource(file, root)) {
            if (browserAudio(file)) voice.sample = decodeWav(file, voice.page == 4 || file.hasFileExtension("mp3"));
            else if (voice.page == 5 && isKeygroupProgram(file)) {
                ExpansionRequest preview;
                preview.root = root;
                preview.pack = keygroupPack(file, root);
                preview.program = file;
                preview.preview = file.getSiblingFile(file.getFileName() + ".wav");
                preview.audition = true;
                voice.sample = readExpansion(preview).preview;
            }
        }
        if (voice.sample) voice.end = voice.sample->frames();
    }
    auto status = ProjectPreviewStatus::Idle;
    if (voice.page == 4 && request->file != juce::File()) {
        status = !voice.sample ? ProjectPreviewStatus::Unreadable :
            std::any_of(voice.sample->stereo.begin(), voice.sample->stereo.end(),
                [](float value) { return std::abs(value) > 1.f / 32768.f; }) ?
                ProjectPreviewStatus::Ready : ProjectPreviewStatus::Silent;
    }
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    if (request == std::atomic_load(&previewRequested) && voice.page == page.load()) {
        if (voice.page == 4) projectPreviewStatus.store(status);
        std::atomic_store(&previewPublished, std::make_shared<const PreviewVoice>(std::move(voice)));
    }
}

void OpenSamplApp::mixBrowserPreview(int32_t* output, unsigned frames) {
    mixExpansionPads(output, frames);
    const auto voice = std::atomic_load(&previewPublished);
    const bool replaced = voice != previewAudioVoice;
    const bool wrongPage = voice && page.load(std::memory_order_relaxed) != voice->page;
    if (replaced || (previewPlaying && wrongPage)) {
        // A pad can interrupt a slice at any waveform value. Ramp away the
        // last contribution while the next slice ramps in.
        previewTail = previewLast;
        previewTailFrames = previewRampFrames;
        previewAudioVoice = voice;
        previewPlaying = replaced && !wrongPage && voice && voice->sample && voice->end > voice->begin;
        previewAge = 0;
        if (previewPlaying)
            previewPosition = double(voice->reverse ? voice->end - 1 : voice->begin);
    }
    const double step = previewPlaying
        ? voice->sample->rate / double(audio_rate) * voice->rate * (voice->reverse ? -1.0 : 1.0) : 0.0;
    const float level = previewPlaying ? previewVolume.load(std::memory_order_relaxed) *
        voice->gain * master.load(std::memory_order_relaxed) : 0.f;
    for (unsigned i = 0; i < frames && (previewPlaying || previewTailFrames); ++i) {
        const float tail = float(previewTailFrames) / previewRampFrames;
        if (previewTailFrames) --previewTailFrames;
        previewLast = {previewTail[0] * tail, previewTail[1] * tail};
        if (previewPlaying) {
            const size_t index = size_t(previewPosition);
            const double remaining = voice->reverse ? previewPosition - double(voice->begin)
                                                    : double(voice->end - 1) - previewPosition;
            const float fadeOut = float(std::clamp(remaining / (std::abs(step) * previewRampFrames), 0., 1.));
            const float fadeIn = float(previewAge) / previewRampFrames;
            if (previewAge < previewRampFrames) ++previewAge;
            const float gain = level * std::min(fadeIn, fadeOut);
            for (unsigned ch = 0; ch < 2; ++ch)
                previewLast[ch] += voice->sample->stereo[index * 2 + ch] * gain;
            previewPosition += step;
            previewPlaying = previewPosition >= double(voice->begin) && previewPosition < double(voice->end);
        }
        for (unsigned ch = 0; ch < 2; ++ch) {
            const size_t at = size_t(i) * 2 + ch;
            const double sum = double(output[at]) + double(previewLast[ch]) * 2147483647.0;
            output[at] = int32_t(std::clamp(sum, -2147483647.0, 2147483647.0));
        }
    }
    if (!previewPlaying && !previewTailFrames) previewLast = {};
    // The preview may have its own pitch-rendered buffer. Map its playback
    // position back to the original sample's waveform coordinates.
    float playhead = -1.f;
    if (previewPlaying && voice->chopStart >= 0.f && previewPosition >= double(voice->begin) &&
        previewPosition < double(voice->end) && editTab.load(std::memory_order_relaxed) == 1) {
        const double progress = (previewPosition - double(voice->begin)) / double(voice->end - voice->begin);
        playhead = voice->chopStart + float(progress) * (voice->chopEnd - voice->chopStart);
    }
    chopPreviewPlayhead.store(playhead, std::memory_order_relaxed);
}

void OpenSamplApp::browseProgressions(int delta) {
    const int count = harmony::genres[progressionGenre.load()].count;
    progressionIndex.store((progressionIndex.load() + delta % count + count) % count);
}

float OpenSamplApp::chopPlaybackPosition() const {
    const float preview = chopPreviewPlayhead.load(std::memory_order_relaxed);
    if (preview >= 0.f) return preview;
    const int auditionPad = manualAuditionPad.load(std::memory_order_relaxed);
    if (manualChopMode.load() && manualChopRunning.load() && auditionPad >= 0 && auditionPad < 128)
        return padPlayhead[size_t(auditionPad)].load(std::memory_order_relaxed);
    return -1.f;
}

float OpenSamplApp::chopViewStart(unsigned pad, float span) const {
    const auto& slot = slots[pad];
    const float start = slot.start.load(), end = slot.end.load();
    const bool manual = manualChopMode.load(), right = chopFocusRight.load();
    const int marker = slot.chopMarker.load();
    const int boundary = marker + (right ? 1 : 0);
    float left = (manual ? chopViewportCentre.load() : (start + end) * .5f) - span * .5f;
    if (chopMarkerSelected.load() && chopFollowMarker.load()) {
        float at = -1.f;
        if (manual && marker >= 0 && marker < manualSliceCount.load()) {
            at = (right ? manualSliceEnds : manualSliceStarts)[size_t(marker)].load();
        } else if (thresholdChopMode && thresholdPreviewReady(pad, std::atomic_load(&slot.sample).get(), start, end) &&
                   boundary >= 0 &&
                   size_t(boundary) < thresholdBoundaries.size()) {
            at = start + (end - start) * thresholdBoundaries[size_t(boundary)];
        } else if (!manual && !thresholdChopMode && boundary >= 0 && boundary <= slot.chopCount.load()) {
            at = start + (end - start) * slot.chopPositions[size_t(boundary)].load();
        }
        if (at >= 0.f) left = at - span * (right ? .94f : .06f);
    }
    return std::clamp(left, 0.f, 1.f - span);
}

int OpenSamplApp::sampleEditFieldCount(int tab) const {
    switch (tab) {
        case 0:
        case 3:
        case 12: return 3;
        case 6: return sampleLfoTiming ? 2 : 4;
        case 7: return sampleStretchMode == SampleStretchMode::Varispeed ? 1 : 4;
        case 8: return 1;
        default: return 4;
    }
}

int OpenSamplApp::sampleEditControlContext() const {
    const int tab = editTab.load();
    const bool manual = tab == 1 && manualChopMode.load();
    const int pad = std::clamp(manual ? manualChopSource.load() : selectedPad.load(), 0, 127);
    int field = editControl.load();
    if (tab == 2 && padLayersOpen) field = 4 + padLayerRow;
    if (tab == 5) field = sampleEq6Parameter;
    if (tab == 6 && sampleLfoTiming) field += 4;
    if (tab == 7) field += 4 * int(sampleStretchMode);
    if (tuningChops()) field += 4 * (chopTuneSelected + 1);
    // Reserve separate ranges for the sequence, pad, tab and its subpages.
    return ((activePattern.load() * 128 + pad) * 16 + tab) * 128 + field;
}

void OpenSamplApp::selectPadMixerPad(int pad) {
    const int selected = std::clamp(pad, 0, 127);
    activeBank.store(selected / 16);
    if (selectedPad.exchange(selected) != selected) {
        // A different pad has its own insert chain and parameter layout.
        externalKnobFx.clearPerformanceFocus();
        insertDetail.store(false);
        insertParameter.store(0);
    }
}

void OpenSamplApp::editPatternStep(int pattern, int pad, int step, uint8_t value) {
    if (pattern < 0 || pattern >= 128 || pad < 0 || pad >= 128 || step < 0 || step >= 16) return;
    std::lock_guard<std::mutex> lock(editMutex);
    auto& cell = patterns[size_t(pattern)][size_t(pad)][size_t(step)];
    const uint8_t before = cell.load();
    if (before == value) return;
    if (undoSteps.size() == 128) undoSteps.erase(undoSteps.begin());
    undoSteps.push_back({pattern, pad, step, before, value});
    redoSteps.clear();
    cell.store(value);
    historySteps[size_t(pattern)].reset();
}

OpenSamplApp::ManualChopSnapshot OpenSamplApp::captureManualChopSnapshot() const {
    ManualChopSnapshot result;
    result.count = manualSliceCount.load();
    result.tunings = manualChopTunings;
    for (int i = 0; i < 16; ++i) {
        result.starts[size_t(i)] = manualSliceStarts[size_t(i)].load();
        result.ends[size_t(i)] = manualSliceEnds[size_t(i)].load();
    }
    return result;
}

void OpenSamplApp::restoreManualChopSnapshot(const ManualChopSnapshot& snapshot) {
    const int count = std::clamp(snapshot.count, 0, 16);
    for (int i = 0; i < 16; ++i) {
        manualSliceStarts[size_t(i)].store(snapshot.starts[size_t(i)]);
        manualSliceEnds[size_t(i)].store(snapshot.ends[size_t(i)]);
    }
    manualChopTunings = snapshot.tunings;
    manualEdgeGesture = -1;
    manualSliceCount.store(count);
    manualLastBoundary = count ? snapshot.starts[size_t(count - 1)] : manualSourceStart;
    manualChopRunning.store(false);
    manualAuditionPad.store(-1);
    manualAuditionSerial.fetch_add(1, std::memory_order_release);
    const int source = manualChopSource.load();
    if (source >= 0 && source < 128) {
        auto& slot = slots[size_t(source)];
        slot.chopCount.store(count);
        slot.chopMarker.store(count ? count - 1 : 0);
        if (manualSourceSample) {
            std::atomic_store(&slot.sample, manualSourceSample);
            slot.start.store(manualSourceStart);
            slot.end.store(manualSourceEnd);
        }
    }
    chopMarkerSelected.store(count != 0);
    std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>{});
    std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
    if (source >= 0 && source < 128) refreshChopTune(unsigned(source), true);
}

void OpenSamplApp::checkpointManualChop() {
    if (manualChopUndo.size() >= 64) manualChopUndo.erase(manualChopUndo.begin());
    manualChopUndo.push_back(captureManualChopSnapshot());
    manualChopRedo.clear();
}

void OpenSamplApp::undoManualChop(bool redo) {
    auto& from = redo ? manualChopRedo : manualChopUndo;
    auto& to = redo ? manualChopUndo : manualChopRedo;
    if (from.empty()) return;
    if (to.size() >= 64) to.erase(to.begin());
    to.push_back(captureManualChopSnapshot());
    const auto snapshot = from.back();
    from.pop_back();
    restoreManualChopSnapshot(snapshot);
}

void OpenSamplApp::undoPatternStep(bool redo) {
    std::lock_guard<std::mutex> lock(editMutex);
    auto& source = redo ? redoSteps : undoSteps;
    auto& target = redo ? undoSteps : redoSteps;
    if (source.empty()) return;
    const auto edit = source.back();
    source.pop_back();
    patterns[size_t(edit.pattern)][size_t(edit.pad)][size_t(edit.step)].store(redo ? edit.after : edit.before);
    historySteps[size_t(edit.pattern)].reset();
    target.push_back(edit);
}

void OpenSamplApp::finishPadCopy() {
    if (!padCopyActive) return;
    const int source = padCopySource;
    padCopyActive = false;
    padCopySource = -1;
    if (source < 0 || source >= 128) return;
    const auto& from = slots[size_t(source)];
    const auto sample = std::atomic_load(&from.sample);
    if (!sample) return;
    for (int dest = 0; dest < 128; ++dest) {
        if (!padCopyDestinations[size_t(dest)] || dest == source) continue;
        auto& to = slots[size_t(dest)];
        // Copy every editable per-pad setting; share immutable PCM, not pad state.
        to.start.store(from.start.load()); to.end.store(from.end.load());
        to.mono.store(from.mono.load());
        to.gated.store(from.gated.load()); to.muteGroup.store(from.muteGroup.load()); to.gain.store(from.gain.load());
        to.drumIcon.store(from.drumIcon.load());
        to.padColour.store(from.padColour.load());
        to.portamentoMs.store(from.portamentoMs.load());
        to.linkedPad.store(from.linkedPad.load() == dest ? -1 : from.linkedPad.load());
        to.fadeIn.store(from.fadeIn.load()); to.fadeOut.store(from.fadeOut.load());
        to.articulation.store(from.articulation.load()); to.articulationRate.store(from.articulationRate.load());
        to.articulationHits.store(from.articulationHits.load());
        for (size_t i = 0; i < to.muteTargets.size(); ++i) to.muteTargets[i].store(from.muteTargets[i].load());
        to.muteTargets[size_t(dest / 64)].fetch_and(~(uint64_t(1) << (dest % 64)));
        to.pan.store(from.pan.load()); to.pitch.store(from.pitch.load());
        to.muted.store(from.muted.load()); to.reverse.store(from.reverse.load());
        to.loop.store(from.loop.load());
        to.attack.store(from.attack.load()); to.decay.store(from.decay.load());
        to.sustain.store(from.sustain.load()); to.release.store(from.release.load());
        to.eqLow.store(from.eqLow.load()); to.eqMid.store(from.eqMid.load());
        to.eqHigh.store(from.eqHigh.load());
        to.modRate.store(from.modRate.load()); to.modDepth.store(from.modDepth.load());
        to.modShape.store(from.modShape.load()); to.modTarget.store(from.modTarget.load());
        to.modDivision.store(from.modDivision.load()); to.modFree.store(from.modFree.load());
        to.chopCount.store(from.chopCount.load());
        to.chopMarker.store(from.chopMarker.load());
        for (size_t i=0; i<17; ++i)
            to.chopPositions[i].store(from.chopPositions[i].load());
        to.zoom.store(from.zoom.load()); to.fineTune.store(from.fineTune.load());
        to.stretch.store(from.stretch.load());
        to.stretchValues = from.stretchValues;
        std::atomic_store(&sampleEq6Profiles[size_t(dest)], std::atomic_load(&sampleEq6Profiles[size_t(source)]));
        std::atomic_store(&to.sample, sample);
        std::atomic_store(&to.keygroup, std::atomic_load(&from.keygroup));
        to.keygroupEnvelopeEdits.store(from.keygroupEnvelopeEdits.load());
        std::atomic_store(&to.layers, std::atomic_load(&from.layers));
        captureSoundKitPad(activePattern.load(), unsigned(dest));
    }
    padCopyDestinations.fill(false);
}

OpenSamplApp::InsertCoeffs OpenSamplApp::preparePadInsert(const PadInsertAssignment& saved) {
    InsertCoeffs c;
    const float amount = saved.amount;
    const auto param = [&](size_t i) { return saved.extra[i]; };
    if (saved.type == 4) {
        c.ratio = 1.0f + param(0) * 19.0f;
        c.makeup = std::pow(10.0f, param(1) * 24.0f / 20.0f);
        c.attack = 1.0f - std::exp(-1000.0f / ((1.0f + param(2) * 99.0f) * float(audio_rate)));
        c.release = 1.0f - std::exp(-1000.0f / ((20.0f + param(3) * 780.0f) * float(audio_rate)));
        c.knee = param(4) * 18.0f;
    } else if (saved.type == 5) {
        c.drive = 1.0f + amount * 14.0f;
        c.saturationKind = std::clamp(int(param(0) * 8.0f), 0, 7);
        c.tone = param(1);
        c.output = std::pow(10.0f, (-18.0f + param(2) * 24.0f) / 20.0f);
    } else if (saved.type == 6) {
        c.fast = 1.0f - std::exp(-1.0f / ((0.002f + param(0) * 0.198f) * float(audio_rate)));
        c.sustain = (param(1) - 0.5f) * 2.0f;
        c.slow = 1.0f - std::exp(-1.0f / ((0.002f + param(2) * 0.798f) * float(audio_rate)));
        c.output = std::pow(10.0f, (param(3) - 0.5f) * 12.0f / 20.0f);
    } else if (saved.type == 10) {
        const float hz = 30.0f * std::pow(250.0f, amount);
        c.highPass = 1.0f - std::exp(-6.28318530718f * hz / float(audio_rate));
    }
    if (saved.type == 11) {
        const float releaseMs = 20.f + saved.extra[0] * 780.f;
        c.limiterRelease = 1000.f / (releaseMs * float(audio_rate));
        c.limiterCeiling = std::pow(10.f, (-18.f + std::clamp(amount, 0.f, 1.f) * 17.9f) / 20.f);
    } else if (saved.type == 12) {
        c.autoPanStep = (0.1f + std::clamp(amount, 0.f, 1.f) * 9.9f) / float(audio_rate);
    } else if (saved.type == 15) {
        for (int band = 0; band < 6; ++band)
            c.eq[size_t(band)] = opensampl_input_fx::eq6Coefficients(saved.eq, band, float(audio_rate));
    } else if (saved.type == 13 || saved.type == 14) {
        const double spacing = saved.type == 14 ?
            .020 + amount * .320 + saved.extra[1] * .018 : .113 + saved.extra[0] * .100;
        const double feedback = saved.type == 14 ? .05 + saved.extra[0] * .88 : .35 + amount * .60;
        c.tailFrames = int(std::min(8.0, spacing *
            std::ceil(std::log(.001) / std::log(std::clamp(feedback, .01, .96)))) * audio_rate);
    }
    if (saved.type == 17)
        c.deEsserCoefficient = opensampl_fx::deEsserCoefficient(float(audio_rate),
            opensampl_fx::deEsserFrequency(saved.extra[0]));
    return c;
}

void OpenSamplApp::prepareSavedPadInsert(PadInsertAssignment& insert) {
    if (insert.enabled && insert.type >= 1 && insert.type <= 17)
        insert.prepared = std::make_shared<const InsertCoeffs>(preparePadInsert(insert));
    else insert.prepared.reset();
}

void OpenSamplApp::publishSequenceSoundKit(int sequence) {
    if (sequence < 0 || sequence >= 128) return;
    std::shared_ptr<const SoundKit> snapshot;
    if (sequenceKits[size_t(sequence)])
        snapshot = std::make_shared<const SoundKit>(*sequenceKits[size_t(sequence)]);
    std::atomic_store(&playbackSoundKits[size_t(sequence)], std::move(snapshot));
    std::shared_ptr<const InsertKit> inserts;
    if (auto& kit = sequenceInsertKits[size_t(sequence)]) {
        for (auto& pad : *kit) for (auto& insert : pad) {
            if (opensampl_fx::extendedPadEffect(insert.type)) extendedPadFx.prepare(insert.type, float(audio_rate));
            else if (insert.enabled && !insert.prepared) prepareSavedPadInsert(insert);
        }
        inserts = std::make_shared<const InsertKit>(*kit);
    }
    std::atomic_store(&playbackInsertKits[size_t(sequence)], std::move(inserts));
}

void OpenSamplApp::setPadFade(unsigned pad, bool fromStart, float value) {
    auto& slot = slots[pad];
    auto& fade = fromStart ? slot.fadeIn : slot.fadeOut;
    value = std::clamp(value, 0.f, 1.f);
    if (fade.exchange(value) != value) publishPadPerformance(pad);
}

void OpenSamplApp::publishPadPerformance(unsigned pad) {
    const int sequence = activePattern.load();
    auto& kit = sequenceKits[size_t(sequence)];
    if (!kit) captureSoundKitPad(sequence, pad, false);
    auto& saved = (*kit)[pad];
    const auto& live = slots[pad];
    saved.fadeIn = live.fadeIn.load(); saved.fadeOut = live.fadeOut.load();
    saved.articulation = live.articulation.load();
    saved.articulationRate = live.articulationRate.load();
    saved.articulationHits = live.articulationHits.load();
    for (size_t i = 0; i < saved.muteTargets.size(); ++i)
        saved.muteTargets[i] = live.muteTargets[i].load();
    publishSequenceSoundKit(sequence);
    typedDrumParametersDirty.store(true, std::memory_order_release);
}

void OpenSamplApp::publishSampleEditFields(unsigned pad, int tab, int control) {
    if (tab == 2 || tab == 5 || (tab == 1 && manualChopMode.load())) return;
    const int sequence = activePattern.load(std::memory_order_relaxed);
    auto& kit = sequenceKits[size_t(sequence)];
    if (!kit) captureSoundKitPad(sequence, pad, false);
    auto& saved = (*kit)[pad];
    const auto& live = slots[pad];
    bool changed = false;
    const auto copy = [&changed](auto& target, const auto& source) {
        const auto next = source.load();
        if (target != next) { target = next; changed = true; }
    };
    switch (tab) {
        case 0:
        case 1:
            copy(saved.start, live.start);
            copy(saved.end, live.end);
            if (tab == 0) copy(saved.zoom, live.zoom);
            else if (!thresholdChopMode && control >= 2) {
                copy(saved.chopCount, live.chopCount);
                copy(saved.chopMarker, live.chopMarker);
                for (size_t i = 0; i < saved.chopPositions.size(); ++i)
                    copy(saved.chopPositions[i], live.chopPositions[i]);
            }
            break;
        case 3:
            copy(saved.pitch, live.pitch); copy(saved.reverse, live.reverse);
            copy(saved.fineTune, live.fineTune);
            break;
        case 4:
            copy(saved.attack, live.attack); copy(saved.decay, live.decay);
            copy(saved.sustain, live.sustain); copy(saved.release, live.release);
            if (saved.keygroup && changed && control >= 0 && control < 4) {
                saved.keygroupEnvelopeEdits |= 1u << unsigned(control);
                slots[pad].keygroupEnvelopeEdits.store(saved.keygroupEnvelopeEdits);
            }
            break;
        case 6:
            copy(saved.modRate, live.modRate); copy(saved.modDepth, live.modDepth);
            copy(saved.modShape, live.modShape); copy(saved.modTarget, live.modTarget);
            copy(saved.modDivision, live.modDivision); copy(saved.modFree, live.modFree);
            break;
        case 7: copy(saved.stretch, live.stretch); break;
        case 8: copy(saved.loop, live.loop); break;
        default: return;
    }
    if (!changed) return;
    if (tab == 0 && control < 2) clearSampleEditFeedback(SampleEditAction::Crop);
    if (tab == 3) clearSampleEditFeedback(SampleEditAction::Pitch);
    publishSequenceSoundKit(sequence);
    typedDrumParametersDirty.store(true, std::memory_order_release);
}

std::array<float, 20> OpenSamplApp::sampleEq6Parameters(unsigned pad) const {
    const auto profile = std::atomic_load(&sampleEq6Profiles[pad]);
    if (profile) return profile->parameters;
    constexpr std::array<float, 6> frequencies {{80.f, 200.f, 500.f, 1500.f, 4500.f, 10000.f}};
    std::array<float, 20> values {};
    for (size_t band = 0; band < frequencies.size(); ++band) {
        values[band * 3] = std::log(frequencies[band] / 30.f) / std::log(600.f);
        values[band * 3 + 1] = .5f;
        values[band * 3 + 2] = .25f;
    }
    return values;
}

void OpenSamplApp::setSampleEq6(unsigned pad, int parameter, float value) {
    auto values = sampleEq6Parameters(pad);
    auto& current = values[size_t(parameter)];
    value = std::clamp(value, 0.f, 1.f);
    if (current == value) return;
    current = value;
    const auto profile = std::make_shared<const opensampl_input_fx::PadEq6>(values, float(audio_rate));
    std::atomic_store(&sampleEq6Profiles[pad], profile);
    const int sequence = activePattern.load();
    auto& kit = sequenceKits[size_t(sequence)];
    if (!kit) captureSoundKitPad(sequence, pad, false);
    (*kit)[pad].eq6 = profile;
    publishSequenceSoundKit(sequence);
    typedDrumParametersDirty.store(true, std::memory_order_release);
}

void OpenSamplApp::setLinkedPad(unsigned pad, int choice) {
    choice = std::clamp(choice, 0, 127);
    const int target = choice == 0 ? -1 : choice - (choice <= int(pad) ? 1 : 0);
    if (slots[pad].linkedPad.exchange(target) == target) return;
    captureSoundKitPad(activePattern.load(), pad);
    publishTypedArrangement();
}

int OpenSamplApp::linkedPadForNote(const midi_grid::Note& note) const {
    if (note.chop.active() || note.pattern < 0 || note.pattern >= 128 || note.lane < 0 || note.lane >= 128 ||
        std::atomic_load(&sequenceInstruments[size_t(note.pattern)])) return -1;
    const auto* kit = sequenceKits[size_t(note.pattern)].get();
    if (!kit) return -1;
    const auto& pad = (*kit)[size_t(note.lane)];
    return pad.sample && !pad.muted ? pad.linkedPad : -1;
}

// Typed renderers receive expanded MIDI at publication time. Keep the original
// notes in the editors so changing the link also changes existing sequences.
std::vector<midi_grid::Note> OpenSamplApp::notesWithPadLinks(const std::vector<midi_grid::Note>& notes) const {
    std::vector<midi_grid::Note> expanded;
    for (const auto& note : notes) {
        const int target = linkedPadForNote(note);
        if (target < 0) continue;
        if (expanded.empty()) expanded = notes;
        auto layer = note;
        layer.lane = target;
        layer.pitch = midi_grid::drum_key_for_pad(target);
        expanded.push_back(layer);
    }
    return expanded;
}

void OpenSamplApp::captureSoundKitPad(int sequence, unsigned pad, bool publish) {
    if (sequence < 0 || sequence >= 128 || pad >= slots.size()) return;
    if (!sequenceKits[size_t(sequence)])
        sequenceKits[size_t(sequence)] = std::make_unique<SoundKit>();
    const auto& from = slots[pad];
    auto& to = (*sequenceKits[size_t(sequence)])[pad];
    to.sample = std::atomic_load(&from.sample);
    to.layers = std::atomic_load(&from.layers);
    to.keygroup = std::atomic_load(&from.keygroup);
    to.keygroupEnvelopeEdits = to.keygroup ? from.keygroupEnvelopeEdits.load() : 0;
    to.eq6 = std::atomic_load(&sampleEq6Profiles[pad]);
    to.stretchValues = from.stretchValues;
#define COPY_PAD_FIELD(f) to.f = from.f.load()
    COPY_PAD_FIELD(start); COPY_PAD_FIELD(end); COPY_PAD_FIELD(gain); COPY_PAD_FIELD(pan);
    COPY_PAD_FIELD(attack); COPY_PAD_FIELD(decay); COPY_PAD_FIELD(sustain); COPY_PAD_FIELD(release);
    COPY_PAD_FIELD(eqLow); COPY_PAD_FIELD(eqMid); COPY_PAD_FIELD(eqHigh);
    COPY_PAD_FIELD(modRate); COPY_PAD_FIELD(modDepth); COPY_PAD_FIELD(modShape); COPY_PAD_FIELD(modTarget); COPY_PAD_FIELD(modDivision); COPY_PAD_FIELD(modFree); COPY_PAD_FIELD(zoom);
    COPY_PAD_FIELD(fineTune); COPY_PAD_FIELD(stretch); COPY_PAD_FIELD(pitch);
    COPY_PAD_FIELD(chopCount); COPY_PAD_FIELD(chopMarker); COPY_PAD_FIELD(gated);
    COPY_PAD_FIELD(fadeIn); COPY_PAD_FIELD(fadeOut); COPY_PAD_FIELD(articulation);
    COPY_PAD_FIELD(mono); COPY_PAD_FIELD(articulationRate); COPY_PAD_FIELD(articulationHits);
    for (size_t i = 0; i < to.muteTargets.size(); ++i) to.muteTargets[i] = from.muteTargets[i].load();
    COPY_PAD_FIELD(linkedPad); COPY_PAD_FIELD(muteGroup); COPY_PAD_FIELD(drumIcon); COPY_PAD_FIELD(padColour); COPY_PAD_FIELD(portamentoMs); COPY_PAD_FIELD(muted); COPY_PAD_FIELD(reverse); COPY_PAD_FIELD(loop);
#undef COPY_PAD_FIELD
    for (size_t j = 0; j < 17; ++j)
        to.chopPositions[j] = from.chopPositions[j].load();
    if (publish) publishSequenceSoundKit(sequence);
}

void OpenSamplApp::setPadInsertParameter(unsigned pad, unsigned slot, int parameter, float value, bool relative) {
    const int type = insertType[pad][slot].load();
    if (parameter < 0 || parameter >= opensampl_fx::padParameterCount(type)) return;
    auto& target = type == 15 ? eq6Params[pad][slot][size_t(parameter)] :
        parameter == 0 ? insertAmount[pad][slot] : parameter == 1 ? insertMix[pad][slot] :
        opensampl_fx::extendedPadEffect(type) ? eq6Params[pad][slot][size_t(parameter - 2)] :
        insertExtra[pad][slot][size_t(parameter - 2)];
    const float old = target.load();
    const float next = std::clamp(relative ? old + value : value, 0.f, 1.f);
    if (next == old) return;
    target.store(next);
    insertPresetIndex[pad][slot].store(-1);
    capturePadInserts(pad);
}

void OpenSamplApp::capturePadInserts(unsigned pad) {
    const auto sequence = size_t(std::clamp(activePattern.load(), 0, 127));
    auto& kit = sequenceInsertKits[sequence];
    if (!kit) kit = std::make_unique<InsertKit>();
    for (size_t fx = 0; fx < padInsertSlots; ++fx) {
        auto& dest = (*kit)[pad][fx];
        dest.enabled = insertEnabled[pad][fx].load();
        dest.type = insertType[pad][fx].load();
        dest.preset = insertPresetIndex[pad][fx].load();
        dest.amount = insertAmount[pad][fx].load();
        dest.mix = insertMix[pad][fx].load();
        for (size_t p = 0; p < dest.extra.size(); ++p) dest.extra[p] = insertExtra[pad][fx][p].load();
        for (size_t p = 0; p < dest.eq.size(); ++p) dest.eq[p] = eq6Params[pad][fx][p].load();
        prepareSavedPadInsert(dest);
        if (opensampl_fx::extendedPadEffect(dest.type)) extendedPadFx.prepare(dest.type, float(audio_rate));
    }
    std::atomic_store(&playbackInsertKits[sequence], std::make_shared<const InsertKit>(*kit));
}

void OpenSamplApp::captureSoundKit(int sequence) {
    if (sequence < 0 || sequence >= 128) return;
    if (!sequenceKits[size_t(sequence)]) sequenceKits[size_t(sequence)] = std::make_unique<SoundKit>();
    auto& kit = *sequenceKits[size_t(sequence)];
    if (!sequenceInsertKits[size_t(sequence)]) sequenceInsertKits[size_t(sequence)] = std::make_unique<InsertKit>();
    auto& fxKit = *sequenceInsertKits[size_t(sequence)];
    for (size_t pad=0;pad<128;++pad) for (size_t fx=0;fx<padInsertSlots;++fx) {
        auto& dst=fxKit[pad][fx];
        dst.enabled=insertEnabled[pad][fx].load(); dst.type=insertType[pad][fx].load();
        dst.preset=insertPresetIndex[pad][fx].load();
        dst.amount=insertAmount[pad][fx].load(); dst.mix=insertMix[pad][fx].load();
        for (size_t k=0;k<6;++k) dst.extra[k]=insertExtra[pad][fx][k].load();
        for (size_t k=0;k<20;++k) dst.eq[k]=eq6Params[pad][fx][k].load();
        prepareSavedPadInsert(dst);
    }
    for (size_t i=0; i<slots.size(); ++i) {
        const auto& from=slots[i]; auto& to=kit[i];
        to.sample=std::atomic_load(&from.sample);
        to.layers=std::atomic_load(&from.layers);
        to.keygroup=std::atomic_load(&from.keygroup);
        to.keygroupEnvelopeEdits = to.keygroup ? from.keygroupEnvelopeEdits.load() : 0;
        to.eq6=std::atomic_load(&sampleEq6Profiles[i]);
        to.stretchValues=from.stretchValues;
#define COPY_FIELD(f) to.f=from.f.load()
        COPY_FIELD(start); COPY_FIELD(end); COPY_FIELD(gain); COPY_FIELD(pan);
        COPY_FIELD(attack); COPY_FIELD(decay); COPY_FIELD(sustain); COPY_FIELD(release);
        COPY_FIELD(eqLow); COPY_FIELD(eqMid); COPY_FIELD(eqHigh); COPY_FIELD(modRate); COPY_FIELD(modDepth); COPY_FIELD(modShape); COPY_FIELD(modTarget); COPY_FIELD(modDivision); COPY_FIELD(modFree);
        COPY_FIELD(zoom); COPY_FIELD(fineTune); COPY_FIELD(stretch); COPY_FIELD(pitch);
        COPY_FIELD(chopCount); COPY_FIELD(chopMarker); COPY_FIELD(gated); COPY_FIELD(mono); COPY_FIELD(muted);
        COPY_FIELD(fadeIn); COPY_FIELD(fadeOut); COPY_FIELD(articulation);
        COPY_FIELD(articulationRate); COPY_FIELD(articulationHits);
        for (size_t j = 0; j < to.muteTargets.size(); ++j) to.muteTargets[j] = from.muteTargets[j].load();
        COPY_FIELD(reverse); COPY_FIELD(loop); COPY_FIELD(linkedPad); COPY_FIELD(muteGroup); COPY_FIELD(drumIcon); COPY_FIELD(padColour); COPY_FIELD(portamentoMs);
#undef COPY_FIELD
        for (size_t j=0;j<17;++j) to.chopPositions[j]=from.chopPositions[j].load();
    }
    publishSequenceSoundKit(sequence);
}

void OpenSamplApp::restoreSoundKit(int sequence) {
    if (sequence < 0 || sequence >= 128 || !sequenceKits[size_t(sequence)]) return;
    const auto& kit=*sequenceKits[size_t(sequence)];
    // Missing insert snapshots represent an empty chain, not the effects
    // previously loaded for a different sequence (including older projects).
    const InsertKit emptyInserts {};
    const auto& fxKit = sequenceInsertKits[size_t(sequence)]
        ? *sequenceInsertKits[size_t(sequence)] : emptyInserts;
    {
        for (size_t pad=0;pad<128;++pad) for (size_t fx=0;fx<padInsertSlots;++fx) {
            const auto& src=fxKit[pad][fx];
            if (src.enabled && src.type >= 12 && src.type <= 14 && !std::atomic_load(&insertTimeState[pad][fx]))
                std::atomic_store(&insertTimeState[pad][fx], std::make_shared<FxTimeState>());
            insertEnabled[pad][fx].store(src.enabled); insertType[pad][fx].store(src.type);
            insertPresetIndex[pad][fx].store(src.preset);
            insertAmount[pad][fx].store(src.amount); insertMix[pad][fx].store(src.mix);
            for (size_t k=0;k<6;++k) insertExtra[pad][fx][k].store(src.extra[k]);
            for (size_t k=0;k<20;++k) eq6Params[pad][fx][k].store(src.eq[k]);
        }
    }
    for (size_t i=0;i<slots.size();++i) {
        auto& to=slots[i]; const auto& from=kit[i];
#define RESTORE_FIELD(f) to.f.store(from.f)
        RESTORE_FIELD(start); RESTORE_FIELD(end); RESTORE_FIELD(gain); RESTORE_FIELD(pan);
        RESTORE_FIELD(attack); RESTORE_FIELD(decay); RESTORE_FIELD(sustain); RESTORE_FIELD(release);
        RESTORE_FIELD(eqLow); RESTORE_FIELD(eqMid); RESTORE_FIELD(eqHigh); RESTORE_FIELD(modRate); RESTORE_FIELD(modDepth); RESTORE_FIELD(modShape); RESTORE_FIELD(modTarget); RESTORE_FIELD(modDivision); RESTORE_FIELD(modFree);
        RESTORE_FIELD(zoom); RESTORE_FIELD(fineTune); RESTORE_FIELD(stretch); RESTORE_FIELD(pitch);
        RESTORE_FIELD(chopCount); RESTORE_FIELD(chopMarker); RESTORE_FIELD(gated); RESTORE_FIELD(mono); RESTORE_FIELD(muted);
        RESTORE_FIELD(fadeIn); RESTORE_FIELD(fadeOut); RESTORE_FIELD(articulation);
        RESTORE_FIELD(articulationRate); RESTORE_FIELD(articulationHits);
        for (size_t j = 0; j < to.muteTargets.size(); ++j) to.muteTargets[j].store(from.muteTargets[j]);
        RESTORE_FIELD(reverse); RESTORE_FIELD(loop); RESTORE_FIELD(linkedPad); RESTORE_FIELD(muteGroup); RESTORE_FIELD(drumIcon); RESTORE_FIELD(padColour); RESTORE_FIELD(portamentoMs);
#undef RESTORE_FIELD
        for (size_t j=0;j<17;++j) to.chopPositions[j].store(from.chopPositions[j]);
        to.stretchValues = from.stretchValues;
        std::atomic_store(&sampleEq6Profiles[i], from.eq6);
        std::atomic_store(&to.sample,from.sample);
        std::atomic_store(&to.layers,from.layers);
        std::atomic_store(&to.keygroup,from.keygroup);
        to.keygroupEnvelopeEdits.store(from.keygroupEnvelopeEdits);
    }
    publishTypedDrumKit();
}

bool OpenSamplApp::assignManualChopsToNewSequence() {
    manualChopAssignError = nullptr;
    if (!manualSourceSample || manualSliceCount.load() <= 0) return false;
    rememberManualChops();
    const int current=activePattern.load();
    const auto* sourceKit = sequenceKits[size_t(current)].get();
    if (!sourceKit) return false;
    int next=-1;
    for (int i=0;i<128;++i) if (!sequenceCreated[size_t(i)].load()) { next=i; break; }
    if (next<0) {
        manualChopAssignError = "NO FREE SEQUENCE";
        return false;
    }
    // Manual-chop audition temporarily writes slices into live pads. Those
    // writes are NOT edits to the source sequence. Its authoritative kit was
    // captured on entry to CHOP, before any audition-pad mutation.
    // Use the saved source kit for tuning while preparing the destination.
    const auto sourcePad = unsigned(std::clamp(manualChopSource.load(), 0, 127));
    const int count = std::min(16, manualSliceCount.load());
    std::array<std::shared_ptr<const Sample>, 16> pitchedSlices;
    std::array<bool, 16> reversed {};
    std::array<double, 16> pitches {};
    std::array<std::pair<size_t, size_t>, 16> ranges {};
    uint64_t bytes = 0;
    for (int i = 0; i < count; ++i) {
        const auto* tune = stagedChopTune(sourcePad, unsigned(i), 0);
        const auto& saved = (*sourceKit)[sourcePad];
        reversed[size_t(i)] = tune ? tune->reverse.load() : saved.reverse;
        const double pitch = tune ? tune->pitch.load() + tune->fineTune.load() / 100.0 :
            saved.pitch + saved.fineTune / 100.0;
        pitches[size_t(i)] = pitch;
        if (pitch != 0.) {
            const auto first = opensampl_sample_analysis::chopFrame(manualSliceStarts[size_t(i)].load(), manualSourceSample->frames());
            const auto last = opensampl_sample_analysis::chopFrame(manualSliceEnds[size_t(i)].load(), manualSourceSample->frames());
            if (last <= first) {
                manualChopAssignError = "PITCHED SLICE TOO SHORT";
                return false;
            }
            ranges[size_t(i)] = {first, last};
            bytes += (last - first) * 2 * sizeof(float) + 44;
        }
    }
    const auto free = bytes ? sampleStorageRoot().getBytesFreeOnVolume() : 0;
    if (bytes && free >= 0 && uint64_t(free) < bytes) {
        manualChopAssignError = "SD FULL / PITCHED CHOPS";
        return false;
    }
    for (int i = 0; i < count; ++i) {
        if (!pitches[size_t(i)]) continue;
        const auto [first, last] = ranges[size_t(i)];
        pitchedSlices[size_t(i)] = renderChopPitch(*manualSourceSample, first, last, pitches[size_t(i)], true);
        if (!pitchedSlices[size_t(i)]) {
            manualChopAssignError = "PITCH RENDER FAILED";
            return false;
        }
    }
    restoreSoundKit(current);
    // Before splitting a shared legacy pad setup into a new chop sequence,
    // materialize the kit for every already-created sequence that still uses
    // the legacy shared pads. Otherwise Arranger playback of those sequences
    // falls back to the newly selected chops.
    if (sequenceKits[size_t(current)]) {
        for (int seq = 0; seq < 128; ++seq) {
            if (seq == next || !sequenceCreated[size_t(seq)].load() || sequenceKits[size_t(seq)]) continue;
            sequenceKits[size_t(seq)] = std::make_unique<SoundKit>(*sequenceKits[size_t(current)]);
            if (sequenceInsertKits[size_t(current)])
                sequenceInsertKits[size_t(seq)] = std::make_unique<InsertKit>(*sequenceInsertKits[size_t(current)]);
            publishSequenceSoundKit(seq);
        }
    }
    // A fresh chop sequence has no inherited step events or notes.
    historySteps[size_t(next)].reset();
    for (auto& lane : patterns[size_t(next)])
        for (auto& step : lane) step.store(0);
    sequenceBars[size_t(next)].store(1);
    sequenceSpeedPercent[size_t(next)].store(100);
    sequenceTempo[size_t(next)].store(0);
    sequenceMeter[size_t(next)].store(0);
    // An unoccupied sequence must not inherit orphaned MIDI notes from a
    // previously cleared/reused sequence slot.
    {
        std::lock_guard<std::mutex> lock(editMutex);
        auto& notes = midiEditor.notes;
        notes.erase(std::remove_if(notes.begin(), notes.end(), [next](const auto& note) {
            return note.pattern == next;
        }), notes.end());
    }
    publishMidi();
    sequenceKits[size_t(next)]=std::make_unique<SoundKit>();
    sequenceInsertKits[size_t(next)]=std::make_unique<InsertKit>();
    // Flush old pad voices on the audio thread before the new kit is played.
    // The callback owns Voice objects; never mutate them from the UI thread.
    stopGeneration.fetch_add(1, std::memory_order_release);
    for (auto& padHeld : held) padHeld.store(false, std::memory_order_release);
    // New sequence starts with an empty sound kit, never the previous sequence's pads.
    restoreSoundKit(next);
    for (int i=0;i<count;++i) {
        auto& slot=slots[size_t(i)];
        const auto& pitched = pitchedSlices[size_t(i)];
        std::atomic_store(&slot.sample, pitched ? pitched : manualSourceSample);
        const float start = manualSliceStarts[size_t(i)].load(), finish = manualSliceEnds[size_t(i)].load();
        const auto frames = manualSourceSample->frames();
        const float begin = i == 0 ? start :
            trimMarkerPosition(int(opensampl_sample_analysis::chopFrame(start, frames)), int(frames), true);
        const float end = i + 1 == count ? finish :
            trimMarkerPosition(int(opensampl_sample_analysis::chopFrame(finish, frames)), int(frames), false);
        slot.start.store(pitched ? 0.f : begin < end ? begin : start);
        slot.end.store(pitched ? 1.f : begin < end ? end : finish);
        slot.mono.store(true);
        slot.gated.store(false); slot.loop.store(false); slot.reverse.store(false); slot.muteGroup.store(1); slot.linkedPad.store(-1); slot.stretchValues = defaultStretchValues;
        slot.fadeIn.store(0.f); slot.fadeOut.store(0.f);
        slot.articulation.store(0); slot.articulationRate.store(3); slot.articulationHits.store(3);
        for (auto& mask : slot.muteTargets) mask.store(0);
        std::atomic_store(&sampleEq6Profiles[size_t(&slot - slots.data())], std::shared_ptr<const opensampl_input_fx::PadEq6>{});
        slot.reverse.store(reversed[size_t(i)]);
        slot.pitch.store(0);
        slot.fineTune.store(0.f);
        slot.stretch.store(1);
        assignedChopSamples[{next, unsigned(i)}] = std::atomic_load(&slot.sample);
    }
    captureSoundKit(next);
    sequenceCreated[size_t(next)].store(true);
    activePattern.store(next);
    manualChopMode.store(false);
    clearChopTune();
    activeBank.store(0); selectedPad.store(0); page.store(0);
    publishTypedDrumKit();
    return true;
}

void OpenSamplApp::leaveManualChopAudition() {
    if (!manualChopMode.load(std::memory_order_relaxed)) return;
    rememberManualChops();
    // The pad voices used to audition slices are temporary. Restore the
    // authoritative source-sequence kit, including ALL overlapping drum pads.
    // Slice boundaries and source sample are retained for reopening CHOP.
    stopGeneration.fetch_add(1, std::memory_order_release);
    for (auto& padHeld : held) padHeld.store(false, std::memory_order_release);
    manualAuditionPad.store(-1, std::memory_order_relaxed);
    manualAuditionSerial.fetch_add(1, std::memory_order_release);
    manualChopRunning.store(false);
    manualChopMode.store(false, std::memory_order_relaxed);
    // An old audition must never restore its pad selection into a new sequence.
    if (chopWorkspaceSequence == activePattern.load(std::memory_order_relaxed)) {
        restoreSoundKit(chopWorkspaceSequence);
        const int source = manualChopSource.load();
        if (source >= 0 && source < 128) selectedPad.store(source);
    }
}

void OpenSamplApp::chooseSequence(int index, bool stopVoices) {
    if (index < 0 || index >= 128) return;
    const int previous=activePattern.load();
    if (previous!=index && manualChopMode.load(std::memory_order_relaxed))
        leaveManualChopAudition();
    if (previous!=index) {
        // Request the audio callback to retire all voices and pending triggers.
        // It observes this generation change before starting new voices.
        if (stopVoices) {
            stopGeneration.fetch_add(1, std::memory_order_release);
            for (auto& padHeld : held) padHeld.store(false, std::memory_order_release);
        }
        // The saved sequence kit is authoritative. A transient empty live bank
        // must never overwrite its sample assignments on sequence selection.
        if (!sequenceKits[size_t(previous)]) captureSoundKit(previous);
        if (!sequenceKits[size_t(index)]) {
            // A newly created sequence starts with an empty kit.
            sequenceKits[size_t(index)]=std::make_unique<SoundKit>();
        }
        if (!sequenceInsertKits[size_t(index)])
            sequenceInsertKits[size_t(index)]=std::make_unique<InsertKit>();
        restoreSoundKit(index);
    }
    // Pad banks are a UI selection, not part of a sequence sound kit. A bank
    // left at B-H can appear entirely empty despite a populated Bank A.
    // Prefer the current bank if populated; otherwise show the first populated bank.
    if (sequenceKits[size_t(index)]) {
        const auto& kit = *sequenceKits[size_t(index)];
        const int bank = std::clamp(activeBank.load(), 0, 7);
        auto hasSamples = [&](int b) {
            for (int p=b*16; p<(b+1)*16; ++p) if (kit[size_t(p)].sample) return true;
            return false;
        };
        if (!hasSamples(bank)) {
            for (int b=0;b<8;++b) if (hasSamples(b)) { activeBank.store(b); break; }
        }
        selectedPad.store(activeBank.load()*16);
    }
    sequenceCreated[size_t(index)].store(true);
    activePattern.store(index);
    if (previous != index) {
        chopRequested.reset();
        if (page.load() == 1 && editTab.load() == 1 && !sampleEditToolsOpen.load())
            openSampleEditTool(1);
    }
    if (stopVoices) currentStep.store(0);
    gridCursor.store(0);
    gridSelecting.store(false);
    gridK1Remainder = 0;
    editStep.store(0);
    // Keep existing sequence notes and drum steps untouched.
}

namespace {
bool clipUsesSequence(const opensampl_playlist::Clip& clip, const std::string& number) {
    return clip.kind == opensampl_playlist::Kind::Pattern &&
           (clip.source == number || clip.source == "pattern-" + number);
}
}

std::vector<uint64_t> OpenSamplApp::audioClipsInCursorBar() const {
    const int track = playlistTrack.load();
    const int64_t start = int64_t(playlistCursorBar.load()) * projectBarTicks();
    const int64_t end = start + projectBarTicks();
    std::vector<std::pair<int64_t, uint64_t>> ordered;
    for (const auto& clip : playlist.clips())
        if (clip.kind == opensampl_playlist::Kind::Audio && clip.track == track &&
            clip.position < end && clip.position + clip.length > start)
            ordered.emplace_back(clip.position, clip.id);
    std::sort(ordered.begin(), ordered.end());
    std::vector<uint64_t> ids;
    ids.reserve(ordered.size());
    for (const auto& entry : ordered) ids.push_back(entry.second);
    return ids;
}

void OpenSamplApp::selectArrangerClip(uint64_t id) {
    playlistSelected.store(id);
    const auto* clip = playlist.find(id);
    if (!clip || clip->kind != opensampl_playlist::Kind::Pattern || editTakeActive()) return;
    std::string_view source(clip->source);
    constexpr std::string_view prefix = "pattern-";
    if (source.substr(0, prefix.size()) == prefix) source.remove_prefix(prefix.size());
    if (source.empty() || source.size() > 3) return;
    int number = 0;
    for (const char digit : source) {
        if (digit < '0' || digit > '9') return;
        number = number * 10 + digit - '0';
    }
    if (number >= 1 && number <= int(sequenceBars.size()) && number - 1 != activePattern.load())
        chooseSequence(number - 1, !playing.load());
}

void OpenSamplApp::deleteSequence(int sequence) {
    const size_t index = size_t(sequence);
    if (index >= sequenceCreated.size() || !sequenceCreated[index].load() || editTakeActive()) return;

    const auto number = std::to_string(sequence + 1);
    playlist.eraseMatching([&](const auto& clip) {
        return clipUsesSequence(clip, number);
    });
    if (!playlist.find(playlistSelected.load())) playlistSelected.store(0);

    stopGeneration.fetch_add(1, std::memory_order_release);
    if (activePattern.load() == sequence) {
        // Keep the deleted slot empty, including when it was the last sequence.
        const auto next = std::find_if(sequenceCreated.begin(), sequenceCreated.end(), [&](const auto& created) {
            return &created != &sequenceCreated[index] && created.load();
        });
        chooseSequence(next != sequenceCreated.end() ? int(next - sequenceCreated.begin())
                                                     : (sequence + 1) % int(sequenceCreated.size()));
    }

    classicSong.erase(std::remove_if(classicSong.begin(), classicSong.end(),
        [sequence](const SongEntry& entry) { return entry.sequence == sequence; }), classicSong.end());
    sequenceCreated[index].store(false);
    sequenceKits[index].reset();
    sequenceInsertKits[index].reset();
    std::atomic_store(&sequenceInstruments[index], std::shared_ptr<const InstrumentAssignment>{});
    publishSequenceSoundKit(sequence);
    sequenceBars[index].store(1);
    sequenceTempo[index].store(0);
    sequenceMeter[index].store(0);
    sequenceSpeedPercent[index].store(100);
    historySteps[index].reset();
    for (auto& lane : patterns[index])
        for (auto& step : lane) step.store(0);
    {
        std::lock_guard<std::mutex> lock(editMutex);
        auto& notes = midiEditor.notes;
        notes.erase(std::remove_if(notes.begin(), notes.end(), [sequence](const auto& note) {
            return note.pattern == sequence;
        }), notes.end());
        publishMidi();
    }
    publishPlaylist();
    publishTypedDrumKit();
}

void OpenSamplApp::duplicateSequence(int source, int destination) {
    if (source < 0 || source >= 128 || destination < 0 || destination >= 128 || source == destination ||
        !sequenceCreated[size_t(source)].load()) return;
    // Capture the currently edited kit before cloning, including when it is
    // the source. Do not accidentally capture it into a different sequence.
    captureSoundKit(activePattern.load());
    copySequenceContents(source, destination, true);
    if (activePattern.load() == destination) {
        // Replacing the active sequence cannot use chooseSequence(): its
        // same-index fast path deliberately skips restoring the sound kit.
        // Retire live voices before replacing their pad/sample assignments.
        stopGeneration.fetch_add(1, std::memory_order_release);
        for (auto& padHeld : held) padHeld.store(false, std::memory_order_release);
        restoreSoundKit(destination);
        currentStep.store(0);
        gridCursor.store(0);
        editStep.store(0);
    } else {
        chooseSequence(destination);
    }
}

void OpenSamplApp::copySequenceContents(int source, int destination, bool copyNotes) {
    // Copy step events and edited MIDI notes. Keep a separate note identity for every copy.
    historySteps[size_t(destination)].reset();
    for (int pad = 0; pad < 128; ++pad)
        for (int step = 0; step < 16; ++step)
            patterns[size_t(destination)][size_t(pad)][size_t(step)].store(
                copyNotes ? patterns[size_t(source)][size_t(pad)][size_t(step)].load() : 0);
    sequenceBars[size_t(destination)].store(copyNotes ? sequenceBars[size_t(source)].load() : 1);
    sequenceTempo[size_t(destination)].store(sequenceTempo[size_t(source)].load());
    sequenceMeter[size_t(destination)].store(sequenceMeter[size_t(source)].load());
    {
        std::lock_guard<std::mutex> lock(editMutex);
        midiEditor.checkpoint();
        auto& notes = midiEditor.notes;
        notes.erase(std::remove_if(notes.begin(), notes.end(), [destination](const auto& n) {
            return n.pattern == destination;
        }), notes.end());
        const size_t count = notes.size();
        for (size_t i = 0; copyNotes && i < count; ++i) {
            if (notes[i].pattern != source) continue;
            auto copy = notes[i];
            copy.pattern = destination;
            copy.id = midiEditor.nextId++;
            copy.selected = false;
            notes.push_back(copy);
        }
    }
    if (sequenceKits[size_t(source)])
        sequenceKits[size_t(destination)]=std::make_unique<SoundKit>(*sequenceKits[size_t(source)]);
    else
        sequenceKits[size_t(destination)]=std::make_unique<SoundKit>();
    if (sequenceInsertKits[size_t(source)])
        sequenceInsertKits[size_t(destination)]=std::make_unique<InsertKit>(*sequenceInsertKits[size_t(source)]);
    else sequenceInsertKits[size_t(destination)]=std::make_unique<InsertKit>();
    std::atomic_store(&sequenceInstruments[size_t(destination)], std::atomic_load(&sequenceInstruments[size_t(source)]));
    publishMidi();
    sequenceCreated[size_t(destination)].store(true);
    publishSequenceSoundKit(destination);
}

int OpenSamplApp::freeArrangerSequence(int excluded) const {
    std::array<bool, 128> referenced {};
    for (const auto& clip : playlist.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Pattern) continue;
        const char* source = clip.source.c_str();
        if (clip.source.compare(0, 8, "pattern-") == 0) source += 8;
        const int index = std::atoi(source) - 1;
        if (index >= 0 && index < int(referenced.size()))
            referenced[size_t(index)] = true;
    }
    for (int index = 0; index < int(referenced.size()); ++index)
        if (index != excluded && !sequenceCreated[size_t(index)].load() && !referenced[size_t(index)]) return index;
    return -1;
}

int OpenSamplApp::instrumentChangeSequence(int sequence) {
    const int currentPage = page.load();
    if (currentPage != 7 || !usesArrangerPlayback(currentPage)) return sequence;
    const auto number = std::to_string(sequence + 1);
    if (std::none_of(playlist.clips().begin(), playlist.clips().end(),
                     [&](const auto& clip) { return clipUsesSequence(clip, number); })) {
        manualArrangerRecordSequence = sequence;
        return sequence;
    }
    if (recording.load()) return -1;
    const int destination = freeArrangerSequence();
    if (destination < 0) {
        notice.store(2);
        return -1;
    }

    // The clip keeps its original sequence and instrument. The new sound
    // becomes the live instrument, with an empty grid for the next take.
    captureSoundKit(destination);
    activePattern.store(destination);
    sequenceCreated[size_t(destination)].store(true);
    manualArrangerRecordSequence = destination;
    return destination;
}

int OpenSamplApp::instrumentBrowserCount() const {
    return int(opensampl_instruments::names.size() + externalKnobFx.instrumentCount());
}

juce::String OpenSamplApp::instrumentDisplayName(const InstrumentAssignment& assignment) const {
    if (assignment.externalUid) return externalKnobFx.instrumentName(assignment.externalUid);
    return opensampl_instruments::names[size_t(assignment.type)];
}

bool OpenSamplApp::loadExternalInstrument(int sequence, uint32_t uid) {
    if (externalKnobFx.instrumentIndex(uid) < 0) return false;
    const auto current = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
    if (current && current->externalUid == uid) return true;
    sequence = instrumentChangeSequence(sequence);
    if (sequence < 0) return false;
    auto next = std::make_shared<InstrumentAssignment>();
    next->type = opensampl_instruments::Instrument::External;
    next->externalUid = uid;
    next->controls.fill(0.f);
    next->controls[opensampl_instruments::outputControl] = 1.f;
    externalKnobFx.instrumentDefaults(uid, 0, next->controls.data());
    std::atomic_store(&sequenceInstruments[size_t(sequence)],
        std::shared_ptr<const InstrumentAssignment>(std::move(next)));
    sequenceCreated[size_t(sequence)].store(true);
    return true;
}

void OpenSamplApp::loadInstrumentPreset(int sequence, opensampl_instruments::Instrument type, int preset) {
    if (type == opensampl_instruments::Instrument::XLand) {
        requestXLandLoad(sequence, preset);
        return;
    }
    const auto current = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
    if (!current || current->type != type || current->presetIndex != preset)
        sequence = instrumentChangeSequence(sequence);
    if (sequence < 0) return;
    auto next = std::make_shared<InstrumentAssignment>();
    next->type = type;
    if (current && current->type == type) next->mixerInserts = current->mixerInserts;
    next->presetIndex = std::clamp(preset, 0, int(opensampl_instruments::presetCount(type)) - 1);
    next->controls = opensampl_instruments::instrumentPreset(type, next->presetIndex);
    next->updatePatch();
    std::atomic_store(&sequenceInstruments[size_t(sequence)],
        std::shared_ptr<const InstrumentAssignment>(std::move(next)));
    sequenceCreated[size_t(sequence)].store(true);
}

int OpenSamplApp::instrumentPadPitch(unsigned pad) const noexcept {
    return std::clamp(60 + levelsRoot.load(std::memory_order_relaxed) +
        12 * levelsOctave.load(std::memory_order_relaxed) +
        levelScaleSemitone(levelsScale.load(std::memory_order_relaxed), int(pad % 16)), 0, 127);
}

void OpenSamplApp::setInstrumentOutput(size_t sequence, float level) {
    const auto current = std::atomic_load(&sequenceInstruments[sequence]);
    if (!current || current->controls[opensampl_instruments::outputControl] == level) return;
    auto edited = std::make_shared<InstrumentAssignment>(*current);
    edited->controls[opensampl_instruments::outputControl] = level;
    if (!edited->externalUid) edited->updatePatch();
    std::atomic_store(&sequenceInstruments[sequence], std::shared_ptr<const InstrumentAssignment>(std::move(edited)));
}

bool OpenSamplApp::instrumentSurface(const SurfaceEvent& event) {
    using namespace opensampl_instruments;
    const int mode = instrumentPage.load();
    if (!mode) {
        const int pg = page.load();
        const bool audioTrack = pg == 7 && arrangerTrackType(playlistTrack.load()) == 2;
        if (!audioTrack && (pg == 0 || pg == 2 || (pg == 7 && playlistTrack.load() < arrangerTrackCount)) && shiftHeld.load() &&
            is_button(event.input, SurfaceButton::SampleSelect) && event.input.pressed) {
            const auto instrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]);
            const int external = instrument && instrument->externalUid
                ? externalKnobFx.instrumentIndex(instrument->externalUid) : -1;
            instrumentChoice.store(external >= 0 ? int(names.size()) + external
                : instrument && !instrument->externalUid ? int(instrument->type) : 0);
            instrumentParameter.store(0);
            instrumentPage.store(1);
            return true;
        }
        return false;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    // Let 16 Levels capture the instrument screen before closing the overlay.
    if (is_button(event.input, SurfaceButton::SixteenLevels)) return false;
    if (is_button(event.input, SurfaceButton::Play) ||
        is_button(event.input, SurfaceButton::Stop) ||
        is_button(event.input, SurfaceButton::SeqRecord)) {
        if (event.input.pressed) instrumentPage.store(0);
        return false;
    }
    const auto seq = size_t(std::clamp(activePattern.load(), 0, 127));
    const auto current = std::atomic_load(&sequenceInstruments[seq]);
    if (current && (mode == 5 || mode == 6))
        return userInstrumentPresetSurface(event, mode, int(seq), *current);
    if ((mode == 2 || mode == 3) && current && !event.syncing && is_control(event.input, SurfaceControl::Fader)) {
        setInstrumentOutput(seq, opensampl_fader::gain(float(event.input.value) / 127.f, 1.f));
        return true;
    }
    if (event.pad >= 0 && event.pad < 16 && (mode == 2 || mode == 3)) {
        const auto kind = event.midi.status & 0xf0;
        if (kind != 0x90 && kind != 0x80) return true;
        const auto physical = size_t(event.pad);
        if (kind == 0x90 && event.midi.value) {
            const int bank = activeBank.load();
            physicalPadBank[physical].store(bank);
            const auto pad = size_t(bank * 16 + event.pad);
            selectedPad.store(int(pad));
            padVelocity[pad].store(unsigned(event.midi.value), std::memory_order_relaxed);
            const int note = instrumentPadPitch(unsigned(event.pad));
            triggerPitch[pad].store(-note - 1, std::memory_order_relaxed);
            held[pad].store(true, std::memory_order_release);
            const unsigned old = trigger[pad].load(std::memory_order_relaxed);
            trigger[pad].store((((old >> 8) + 1u) << 8) | unsigned(event.midi.value), std::memory_order_release);
        } else {
            const auto pad = size_t(physicalPadBank[physical].load() * 16 + event.pad);
            held[pad].store(false, std::memory_order_release);
        }
        return true;
    }
    if ((mode == 2 || mode == 3) && current && current->externalUid) {
        const int presets = externalKnobFx.instrumentPresetCount(current->externalUid);
        if (mode == 3) {
            if (!event.syncing && is_control(event.input, SurfaceControl::Wheel))
                instrumentPresetChoice.store(std::clamp(instrumentPresetChoice.load() + event.input.delta,
                                                        0, std::max(0, presets - 1)));
            else if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft))
                instrumentPage.store(2);
            else if (presets > 0 && event.input.pressed &&
                     (is_button(event.input, SurfaceButton::WheelPush) || is_button(event.input, SurfaceButton::TopRight))) {
                auto edited = std::make_shared<InstrumentAssignment>(*current);
                edited->presetIndex = instrumentPresetChoice.load();
                externalKnobFx.instrumentDefaults(current->externalUid, edited->presetIndex, edited->controls.data());
                std::atomic_store(&sequenceInstruments[seq],
                    std::shared_ptr<const InstrumentAssignment>(std::move(edited)));
                instrumentPage.store(2);
            }
            return true;
        }
        if (presets > 0 && event.input.pressed && is_button(event.input, SurfaceButton::TopMiddle)) {
            instrumentPresetChoice.store(std::clamp(current->presetIndex, 0, presets - 1));
            instrumentPage.store(3);
            return true;
        }
        const int count = int(externalKnobFx.instrumentParameterCount(current->externalUid));
        if (!event.syncing && is_control(event.input, SurfaceControl::Wheel))
            instrumentParameter.store(std::clamp(instrumentParameter.load() + event.input.delta * 3, 0,
                                                 std::max(0, (count - 1) / 3 * 3)));
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft))
            instrumentPage.store(0);
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight))
            instrumentPage.store(1);
        else if (!event.syncing) {
            const int knob = is_control(event.input, SurfaceControl::K1) ? 0 :
                is_control(event.input, SurfaceControl::K2) ? 1 :
                is_control(event.input, SurfaceControl::K3) ? 2 : -1;
            const int index = instrumentParameter.load() + knob;
            if (knob >= 0 && index < count) {
                auto edited = std::make_shared<InstrumentAssignment>(*current);
                edited->controls[size_t(index)] = float(event.input.value) / 127.f;
                std::atomic_store(&sequenceInstruments[seq],
                    std::shared_ptr<const InstrumentAssignment>(std::move(edited)));
            }
        }
        return true;
    }
    if (mode == 4 || (mode == 3 && current)) {
        const auto type = mode == 4 ? Instrument::XLand : current->type;
        const int count = int(presetCount(type));
        const auto move = [&](int offset) {
            instrumentPresetChoice.store(std::clamp(instrumentPresetChoice.load() + offset, 0, count - 1));
        };
        if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
            move(event.input.delta);
        } else if (event.input.pressed) {
            if (is_button(event.input, SurfaceButton::TopLeft)) instrumentPage.store(mode == 4 ? 1 : 2);
            else if (is_button(event.input, SurfaceButton::Plus)) move(shiftHeld.load() ? 7 : 1);
            else if (is_button(event.input, SurfaceButton::Minus)) move(shiftHeld.load() ? -7 : -1);
            else if (is_button(event.input, SurfaceButton::WheelPush) || is_button(event.input, SurfaceButton::TopRight)) {
                loadInstrumentPreset(int(seq), type, instrumentPresetChoice.load());
                if (type != Instrument::XLand) instrumentPage.store(2);
            }
        }
        return true;
    }
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
        if (mode == 1)
            instrumentChoice.store(std::clamp(instrumentChoice.load() + event.input.delta, 0, instrumentBrowserCount() - 1));
        else if (current && current->type == Instrument::XLand)
            instrumentParameter.store(std::clamp(instrumentParameter.load() / 3 + event.input.delta, 0, 3) * 3);
        else
            instrumentParameter.store(std::clamp(instrumentParameter.load() + event.input.delta, 0, current ? instrumentParameterCount(current->type, current->presetIndex) - 1 : int(parameters.size()) - 1));
        return true;
    }
    if (mode == 2 && current && !event.syncing) {
        int knob = -1;
        if (is_control(event.input, SurfaceControl::K1)) knob = 0;
        else if (is_control(event.input, SurfaceControl::K2)) knob = 1;
        else if (is_control(event.input, SurfaceControl::K3)) knob = 2;
        if (knob >= 0) {
            const auto position = size_t(std::clamp(instrumentParameter.load(),
                0, instrumentParameterCount(current->type, current->presetIndex) - 1) / 3 * 3 + knob);
            const auto index = isMorph808(current->type, current->presetIndex) ? bassDrumControls[position] : position;
            auto edited = std::make_shared<InstrumentAssignment>(*current);
            edited->controls[index] = float(std::clamp(int(event.input.value), 0, 127)) / 127.f;
            edited->updatePatch();
            std::atomic_store(&sequenceInstruments[seq], std::shared_ptr<const InstrumentAssignment>(std::move(edited)));
            instrumentParameter.store(int(position));
            return true;
        }
    }
    if (event.input.pressed) {
        if (is_button(event.input, SurfaceButton::TopLeft)) instrumentPage.store(0);
        else if (mode == 1 && page.load() == 0 && is_button(event.input, SurfaceButton::TopMiddle)) {
            instrumentPage.store(0);
            smartKitController.open();
        } else if (mode == 1 && (is_button(event.input, SurfaceButton::WheelPush) ||
                              is_button(event.input, SurfaceButton::TopRight))) {
            if (instrumentChoice.load() == int(Instrument::SampleKit)) {
                std::atomic_store(&sequenceInstruments[seq], std::shared_ptr<const InstrumentAssignment>{});
                instrumentPage.store(0);
            } else if (instrumentChoice.load() >= int(names.size())) {
                const auto index = size_t(instrumentChoice.load() - int(names.size()));
                if (loadExternalInstrument(int(seq), externalKnobFx.instrumentId(index))) {
                    instrumentParameter.store(0);
                    instrumentPage.store(2);
                }
            } else {
                const auto type = Instrument(instrumentChoice.load());
                instrumentParameter.store(0);
                if (type == Instrument::XLand && (!current || current->type != type)) {
                    instrumentPresetChoice.store(0);
                    instrumentPage.store(4);
                } else {
                    if (!current || current->type != type) loadInstrumentPreset(int(seq), type, 0);
                    instrumentPage.store(2);
                }
            }
        } else if (mode == 2 && is_button(event.input, SurfaceButton::TopRight)) {
            if (current && shiftHeld.load()) {
                userInstrumentPresetRow = 0;
                userInstrumentPresetMessage.clear();
                scanUserInstrumentPresets();
                instrumentPage.store(5);
            } else instrumentPage.store(1);
        } else if (mode == 2 && current && is_button(event.input, SurfaceButton::TopMiddle)) {
            if (shiftHeld.load()) {
                const int count = int(presetCount(current->type));
                loadInstrumentPreset(int(seq), current->type, (current->presetIndex + count - 1) % count);
            } else {
                instrumentPresetChoice.store(current->presetIndex);
                instrumentPage.store(3);
            }
        }
    }
    return true;
}

void OpenSamplApp::drawInstrument(juce::Graphics& g) {
    using namespace opensampl_instruments;
    const auto bg = juce::Colour(0xff10171b), panel = juce::Colour(0xff202c31);
    const auto ink = juce::Colour(0xfff0ede0), sub = juce::Colour(0xff9fafaa);
    const auto text = [&](const juce::String& value, int x, int y, int w, int h,
                          float font, juce::Colour colour, juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(font, float(h))));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };
    const int seq = std::clamp(activePattern.load(), 0, 127);
    const auto instrument = std::atomic_load(&sequenceInstruments[size_t(seq)]);
    const int mode = instrumentPage.load();
    if (instrument && (mode == 5 || mode == 6)) {
        drawUserInstrumentPresets(g, mode, *instrument);
        return;
    }
    if (mode == 4 || (mode != 1 && instrument && instrument->type == Instrument::XLand)) {
        drawXLand(g, instrument.get(), mode);
        return;
    }
    const bool browsing = mode == 1 || !instrument;
    if (!browsing && instrument->externalUid) {
        g.fillAll(bg);
        text(instrumentDisplayName(*instrument), 12, 7, 211, 25, 18, ink);
        text("SEQ " + juce::String(seq + 1), 221, 8, 87, 23, 12, sub, juce::Justification::centredRight);
        if (mode == 3) {
            const int count = externalKnobFx.instrumentPresetCount(instrument->externalUid);
            const int selected = instrumentPresetChoice.load();
            const int first = std::clamp(selected - 3, 0, std::max(0, count - 7));
            for (int i = first; i < std::min(first + 7, count); ++i) {
                const int y = 43 + (i - first) * 23;
                text(externalKnobFx.instrumentPresetName(instrument->externalUid, i), 15, y, 290, 20, 13,
                     i == selected ? juce::Colour(0xfff6c36a) : ink);
            }
            text("B1 BACK", 12, 215, 78, 15, 10, sub);
            text("PUSH / B3 LOAD", 177, 215, 131, 15, 10, sub, juce::Justification::centredRight);
            return;
        }
        SamplOSEditorFrameV1 frame {sizeof(SamplOSEditorFrameV1), 0,
            instrument->controls[outputControl], float(bpm.load()), {},
            uint32_t(instrumentPadPitch(0)), uint32_t(instrumentPadPitch(15))};
        for (size_t physical = 0; physical < 16; ++physical) {
            const auto pad = size_t(physicalPadBank[physical].load()) * 16 + physical;
            if (!held[pad].load(std::memory_order_acquire)) continue;
            const int encoded = triggerPitch[pad].load(std::memory_order_relaxed);
            if (encoded < -128 || encoded >= 0) continue;
            const auto note = uint32_t(-encoded - 1);
            frame.held_notes[note / 32] |= uint32_t(1) << (note % 32);
        }
        if (!externalKnobFx.drawInstrumentPanel(g, instrument->externalUid, seq, instrument->controls.data(), frame)) {
            const int count = int(externalKnobFx.instrumentParameterCount(instrument->externalUid));
            const int start = instrumentParameter.load();
            for (int knob = 0; knob < 3 && start + knob < count; ++knob) {
                const int index = start + knob;
                const int y = 53 + knob * 45;
                const auto label = externalKnobFx.instrumentParameterName(instrument->externalUid, size_t(index));
                text("K" + juce::String(knob + 1) + "  " + label, 15, y, 210, 26, 15, ink);
                text(juce::String(juce::roundToInt(instrument->controls[size_t(index)] * 100.f)) + "%",
                     224, y, 82, 26, 15, sub, juce::Justification::centredRight);
            }
        }
        text("B1 BACK", 12, 215, 78, 15, 10, sub);
        if (externalKnobFx.instrumentPresetCount(instrument->externalUid) > 0)
            text("B2 PRESETS", 91, 215, 132, 15, 10, sub);
        text("B3 LIST", 227, 215, 81, 15, 10, sub, juce::Justification::centredRight);
        return;
    }
    const bool choosingPreset = mode == 3 && instrument;
    const bool fm = instrument && usesPhaseModulation(instrument->type);
    const bool trap = instrument && (instrument->type == Instrument::Trappezoid ||
                                     instrument->type == Instrument::TrappezoidFM);
    const bool brass = instrument && instrument->type == Instrument::BrassLabMini;
    const bool flute = instrument && instrument->type == Instrument::Windpipe;
    const bool bell = instrument && instrument->type == Instrument::Cathedral;
    const bool keys = instrument && instrument->type == Instrument::RoomKeys;
    const auto accent = browsing || choosingPreset || trap || brass || flute || bell ? opensampl_popup::accent :
        juce::Colour(fm ? 0xff77e1ce : 0xfff6c36a);
    const bool morph = !browsing && instrument->type == Instrument::Morph;
    const bool drum = morph && instrument->patch.bassDrum.enabled;
    static constexpr std::array<const char*, names.size()> descriptions {{
        "Play the sequence's assigned samples", "Three-oscillator polyphonic synthesizer",
        "Three-operator phase modulation synthesizer",
        "Trap plucks, leads, bass and evolving pads",
        "Metallic bells, mallets and animated textures",
        "Four-layer workstation with its sounds on SD",
        "Dual wavetable synth with unison, sub and noise",
        "Pressure-shaped brass with breath and pitch gestures",
        "Breathy flutes, piccolos and trap leads",
        "Struck-metal bells, handbells and chimes",
        "Velocity-sensitive piano with three voicings"
    }};
    if (browsing || choosingPreset) opensampl_popup::screen(g);
    else g.fillAll(bg);
    text(browsing ? "INSTRUMENTS" : choosingPreset ? "PRESETS" : names[size_t(instrument->type)], 12, 7, 200, 25, 19, ink);
    text("SEQ " + juce::String(seq + 1), 222, 8, 85, 23, 12, accent, juce::Justification::centredRight);
    g.setColour(juce::Colour(0xff405152));
    g.drawHorizontalLine(37, 12.f, 308.f);
    if (browsing) {
        constexpr int visibleRows = 3;
        const int chosen = instrumentChoice.load();
        const int first = std::clamp(chosen - 1, 0, instrumentBrowserCount() - visibleRows);
        text(juce::String(chosen + 1) + " / " + juce::String(instrumentBrowserCount()),
             230, 39, 77, 15, 9, sub, juce::Justification::centredRight);
        for (int row = 0; row < visibleRows; ++row) {
            const auto i = size_t(first + row);
            const int y = 56 + row * 52;
            const bool focused = chosen == int(i);
            g.setColour(focused ? opensampl_popup::selected : opensampl_popup::surface);
            g.fillRoundedRectangle(12.f, float(y), 296.f, 45.f, 6.f);
            const bool external = i >= names.size();
            const auto name = external ? externalKnobFx.instrumentName(externalKnobFx.instrumentId(i - names.size()))
                                       : juce::String(names[i]);
            text(name, 22, y + 3, 225, 20, 15, focused ? accent : ink);
            text(external ? "Third-party instrument" : descriptions[i],
                 22, y + 23, 270, 16, 10, sub);
        }
        text("B1 BACK", 12, 215, 75, 16, 10, sub);
        if (page.load() == 0) text("B2 SMARTKIT", 94, 215, 95, 16, 10, accent);
        text("PUSH / B3 LOAD", 170, 215, 138, 16, 10, accent, juce::Justification::centredRight);
        return;
    }
    if (choosingPreset) {
        constexpr int visibleRows = 7;
        const int count = int(presetCount(instrument->type));
        const int selected = instrumentPresetChoice.load();
        const int first = std::clamp(selected - visibleRows / 2, 0, std::max(0, count - visibleRows));
        text(names[size_t(instrument->type)], 12, 40, 170, 15, 10, sub);
        text(juce::String(selected + 1) + " / " + juce::String(count), 222, 40, 86, 15, 10, accent,
             juce::Justification::centredRight);
        for (int index = first; index < std::min(first + visibleRows, count); ++index) {
            const int y = 58 + (index - first) * 21;
            const bool focused = index == selected;
            const bool loaded = index == instrument->presetIndex;
            g.setColour(focused ? opensampl_popup::selected : opensampl_popup::surface);
            g.fillRoundedRectangle(12.f, float(y), 296.f, 19.f, 3.f);
            text(presetName(instrument->type, size_t(index)), 20, y, 166, 19, 12, focused ? accent : ink);
            if (loaded) text("LOADED", 185, y, 55, 19, 8, accent);
            text(presetCategory(instrument->type, size_t(index)), 240, y, 59, 19, 9, sub,
                 juce::Justification::centredRight);
        }
        text("B1 BACK", 12, 215, 73, 16, 10, sub);
        text("WHEEL SELECT", 96, 215, 102, 16, 10, sub);
        text("PUSH / B3 LOAD", 200, 215, 108, 16, 10, accent, juce::Justification::centredRight);
        return;
    }
    text(presetName(instrument->type, size_t(instrument->presetIndex)), 12, 44, 175, 18, 13, accent);
    const auto& values = instrument->controls;
    text("SLIDER OUT " + juce::String(juce::roundToInt(values[outputControl] * 100.f)) + "%",
         188, 44, 120, 18, 10, sub, juce::Justification::centredRight);
    if (bell) {
        const auto& tone = instrument->patch.bell;
        g.setColour(juce::Colour(0xff251a16));
        g.fillRoundedRectangle(12.f, 67.f, 296.f, 52.f, 5.f);
        text("BELL RESONANCE", 21, 69, 100, 13, 9, accent);
        text(tone.profile->name, 223, 69, 74, 13, 9, sub, juce::Justification::centredRight);
        for (size_t partial = 0; partial < tone.profile->ratios.size(); ++partial) {
            const float x = 23.f + 44.f * tone.profile->ratios[partial];
            const float height = 4.f + 24.f * tone.profile->strengths[partial] *
                (partial < 2 ? 1.f : .4f + .6f * tone.brightness);
            g.setColour(accent.withAlpha(partial == 1 ? .96f : .65f));
            g.fillRoundedRectangle(x, 113.f - height, 7.f, height, 2.f);
        }
    } else if (flute) {
        const auto& tone = instrument->patch.flute;
        const auto surface = juce::Colour(0xff1d141b);
        g.setColour(surface);
        g.fillRoundedRectangle(12.f, 67.f, 296.f, 52.f, 5.f);
        g.setColour(accent.withAlpha(.40f));
        g.drawRoundedRectangle(12.f, 67.f, 296.f, 52.f, 5.f, 1.f);
        text("WIND COLUMN", 21, 69, 112, 13, 9, accent);
        text("AIR " + juce::String(juce::roundToInt(tone.air * 100.f)) + "%",
             229, 69, 68, 13, 9, sub, juce::Justification::centredRight);
        g.setColour(accent.withAlpha(.23f));
        g.fillRoundedRectangle(22.f, 90.f, 274.f, 19.f, 9.f);
        g.setColour(accent);
        g.drawRoundedRectangle(22.f, 90.f, 274.f, 19.f, 9.f, 1.f);
        for (int hole = 0; hole < 6; ++hole) {
            const float x = 107.f + hole * 27.f;
            g.setColour(surface);
            g.fillEllipse(x, 94.5f, 10.f, 10.f);
            g.setColour(accent.withAlpha(.26f + .68f * (hole < 3 ? tone.body : tone.edge)));
            g.drawEllipse(x, 94.5f, 10.f, 10.f, 1.4f);
        }
        g.fillEllipse(43.f, 95.f, 22.f, 9.f);
    } else if (brass) {
        const auto& tone = instrument->patch.brass;
        g.setColour(juce::Colour(0xff281b18));
        g.fillRoundedRectangle(12.f, 67.f, 296.f, 52.f, 5.f);
        text("BRASS RESONANCE", 21, 69, 130, 13, 9, accent);
        text("4 VOICES", 208, 69, 89, 13, 9, sub, juce::Justification::centredRight);
        for (int harmonic = 1; harmonic <= 16; ++harmonic) {
            const float rolloff = 1.f / (1.f + harmonic * (.28f + (1.f - tone.color) * .7f));
            const float height = (11.f + 23.f * tone.pressure) * rolloff;
            g.setColour(accent.withAlpha(.85f - harmonic * .028f));
            g.fillRoundedRectangle(21.f + (harmonic - 1) * 17.f, 111.f - height, 11.f, height, 2.f);
        }
    } else if (drum) {
        const auto& voice = instrument->patch.bassDrum;
        g.setColour(juce::Colour(0xff191620));
        g.fillRoundedRectangle(12.f, 67.f, 296.f, 52.f, 5.f);
        text("808 / PITCH DROP", 21, 69, 146, 13, 9, accent);
        text(juce::String(voice.duration, 2) + " s", 223, 69, 74, 13, 9, sub, juce::Justification::centredRight);
        juce::Path trace;
        for (int x = 0; x <= 270; ++x) {
            const float t = float(x) / 270.f;
            const float y = 107.f - 22.f * std::exp(-18.f * t) * (voice.sweep / 1.62f);
            if (x == 0) trace.startNewSubPath(24.f, y);
            else trace.lineTo(24.f + x, y);
        }
        g.setColour(accent);
        g.strokePath(trace, juce::PathStrokeType(1.5f));
    } else if (morph) {
        const auto& wave = instrument->patch.wavetable;
        for (int osc = 0; osc < 2; ++osc) {
            const float x = 12.f + osc * 151.f;
            const auto& settings = wave.osc[size_t(osc)];
            g.setColour(juce::Colour(0xff171b27));
            g.fillRoundedRectangle(x, 67.f, 145.f, 52.f, 5.f);
            g.setColour(juce::Colour(0xff363b50));
            g.drawHorizontalLine(98, x + 8.f, x + 137.f);
            text(osc == 0 ? "TABLE A" : "TABLE B", int(x) + 7, 69, 60, 13, 9, accent);
            text(juce::String(int(settings.position * 100.f)) + "%  /  " +
                 juce::String(settings.unison) + " VOICES", int(x) + 62, 69, 75, 13, 8, sub,
                 juce::Justification::centredRight);
            juce::Path trace;
            for (int point = 0; point <= 128; ++point) {
                const float y = 98.f - 14.f * wave.bank->sample(0, float(point) / 128.f, settings.position);
                if (point == 0) trace.startNewSubPath(x + 8.f, y);
                else trace.lineTo(x + 8.f + point, y);
            }
            g.setColour(accent.withAlpha(settings.level > 0.f ? 1.f : .38f));
            g.strokePath(trace, juce::PathStrokeType(1.4f));
        }
    } else for (int osc = 0; osc < 3; ++osc) {
        const int x = 12 + osc * 100;
        const float level = values[size_t(osc * 5 + 1)];
        g.setColour(panel);
        g.fillRoundedRectangle(float(x), 69.f, 96.f, 45.f, 5.f);
        static constexpr std::array<const char*,3> operators {{"CARRIER", "MOD A", "MOD B"}};
        text(fm ? juce::String(operators[size_t(osc)]) : "OSC " + juce::String(osc + 1), x + 6, 70, 77, 12, 9, sub);
        juce::Path trace;
        for (int i = 0; i <= 80; ++i) {
            const float phase = float(i % 40) / 40.f;
            const float y = 97.f - 10.f * level * triad3::waveSample(instrument->patch.osc[size_t(osc)].wave,
                phase, .025f, instrument->patch.osc[size_t(osc)].pulseWidth);
            if (i == 0) trace.startNewSubPath(float(x + 8), y);
            else trace.lineTo(float(x + 8 + i), y);
        }
        g.setColour(accent.withAlpha(level > 0.f ? .95f : .35f));
        g.strokePath(trace, juce::PathStrokeType(1.5f));
    }
    if (keys) {
        g.setColour(bg);
        g.fillRect(12, 62, 296, 58);
        for (int key = 0; key < 14; ++key) {
            const float x = 13.f + 21.f * key;
            g.setColour(juce::Colour(0xffe6dccc));
            g.fillRoundedRectangle(x, 64.f, 19.f, 52.f, 2.f);
        }
        for (int key = 0; key < 13; ++key) {
            if (key % 7 == 2 || key % 7 == 6) continue;
            g.setColour(juce::Colour(0xff192025));
            g.fillRoundedRectangle(26.f + 21.f * key, 64.f, 13.f, 30.f, 2.f);
        }
    }
    const int parameterCount = instrumentParameterCount(instrument->type, instrument->presetIndex);
    const int selected = std::clamp(instrumentParameter.load(), 0, parameterCount - 1);
    const int first = selected / 3 * 3;
    for (int knob = 0; knob < 3; ++knob) {
        const int index = first + knob;
        const float value = values[drum ? bassDrumControls[size_t(index)] : size_t(index)];
        const int x = 12 + knob * 100;
        g.setColour(index == selected ? juce::Colour(0xff344543) : panel);
        g.fillRoundedRectangle(float(x), 125.f, 96.f, 70.f, 5.f);
        const char* label = keys ? roomKeysLabels[size_t(index)] : drum ? bassDrumLabels[size_t(index)] : bell ? bellParameters[size_t(index)] : flute ? fluteParameters[size_t(index)] : brass ? brassParameters[size_t(index)] : morph ? morphParameters[size_t(index)] : fm && index < int(fmOperators.size()) ? fmOperators[size_t(index)] : parameters[size_t(index)];
        text("K" + juce::String(knob + 1) + "  " + label,
             x + 6, 129, 84, 15, 8, index == selected ? accent : sub);
        juce::String shown = juce::String(juce::roundToInt(value * 100.f)) + "%";
        static constexpr const char* waves[] = {"Sine", "Triangle", "Saw", "Pulse"};
        if (keys) {
            if (index == 1) shown = juce::String(juce::roundToInt(instrument->patch.amp.release * 1000.f)) + " ms";
        } else if (drum) {
            if (index >= 3 && index <= 5) {
                const float seconds = index == 3 ? instrument->patch.amp.attack :
                    index == 4 ? instrument->patch.bassDrum.duration : instrument->patch.amp.release;
                shown = juce::String(juce::roundToInt(seconds * 1000.f)) + " ms";
            } else if (index == 6) shown = juce::String(octave(value)) + " oct";
            else if (index == 7) shown = juce::String(juce::roundToInt((value - .5f) * 100.f)) + " ct";
        } else if (bell) {
            if (index == 0) shown = instrument->patch.bell.profile->name;
            else if (index == 2) shown = juce::String(instrument->patch.bell.ring, 2) + " s";
        } else if (flute) {
            if (index == 3 || index == 4)
                shown = juce::String(juce::roundToInt((index == 3 ? instrument->patch.amp.attack :
                    instrument->patch.amp.release) * 1000.f)) + " ms";
            else if (index == 7)
                shown = juce::String(instrument->patch.flute.vibratoHz, 1) + " Hz";
            else if (index == 8)
                shown = juce::String(juce::roundToInt(instrument->patch.flute.bend * 100.f)) + "%";
            else if (index == 12)
                shown = juce::String(instrument->patch.flute.lfoHz, 2) + " Hz";
            else if (index == 14)
                shown = opensampl_windpipe::targetNames[size_t(instrument->patch.flute.lfoTarget)];
        } else if (brass) {
            if (index == 3 || index == 4) {
                const auto& tone = instrument->patch.brass;
                shown = juce::String(juce::roundToInt((index == 3 ? tone.attack : tone.release) * 1000.f)) + " ms";
            }
        } else if (morph && (index == 4 || index == 10))
            shown = juce::String(opensampl_wavetable::unisonCount(value));
        else if (morph && (index == 2 || index == 8 || index == 14))
            shown = juce::String(octave(value)) + " oct";
        else if (morph && (index == 3 || index == 9))
            shown = juce::String(juce::roundToInt((value - .5f) * 100.f)) + " ct";
        else if (morph && (index == 5 || index == 11))
            shown = juce::String(juce::roundToInt(value * 70.f)) + " ct";
        else if (morph && index < 15) {}
        else if (fm && index == 0)
            shown = value < .5f ? "Parallel" : "Stacked";
        else if (fm && (index == 5 || index == 10))
            shown = juce::String(fmRatio(value), 2) + " : 1";
        else if (fm && (index == 7 || index == 12))
            shown = juce::String(juce::roundToInt((value - .5f) * 100.f)) + " ct";
        else if ((!fm && index < 15 && index % 5 == 0) || (index >= 26 && index < 35 && (index - 26) % 3 == 0))
            shown = waves[waveIndex(value)];
        else if (index == 2 || (!fm && index < 15 && index % 5 == 2))
            shown = juce::String(octave(value)) + " oct";
        else if (index == 3 || (!fm && index < 15 && index % 5 == 3))
            shown = juce::String(juce::roundToInt((value - .5f) * 100.f)) + " ct";
        else if (index == 19)
            shown = juce::String(juce::roundToInt(opensampl_instruments::cutoff(value))) + " Hz";
        else if (index >= 26 && index < 35 && (index - 26) % 3 == 1)
            shown = juce::String(rate(value), 2) + " Hz";
        else if ((index >= 15 && index <= 18 && index != 17) || (index >= 22 && index <= 25 && index != 24))
            shown = juce::String(juce::roundToInt(time(value) * 1000.f)) + " ms";
        text(shown, x + 6, 150, 84, 22, 14, ink);
        g.setColour(juce::Colour(0xff48595a));
        g.fillRect(x + 7, 181, 82, 4);
        g.setColour(accent);
        g.fillRect(x + 7, 181, juce::roundToInt(82.f * value), 4);
    }
    text("WHEEL PARAMS", 12, 199, 106, 13, 9, sub);
    text(juce::String(first / 3 + 1) + " / " + juce::String(parameterCount / 3), 229, 199, 79, 13, 9, sub, juce::Justification::centredRight);
    text("B1 BACK", 12, 217, 90, 14, 10, sub);
    text("B2 FACTORY", 98, 217, 90, 14, 10, accent);
    text("SHIFT+B3 USER", 200, 217, 108, 14, 10, sub);
}

std::array<std::atomic<bool>*, 4> OpenSamplApp::settingsValues() {
    return {{&metronomeEnabled, &countInEnabled, &recordQuantizeEnabled, &fullLevelEnabled}};
}

juce::File OpenSamplApp::displayTextPreference() const {
    const auto root = sdRoot();
    const auto folder = root.getChildFile("SamplOS");
    const auto file = folder.getChildFile("Display Text.txt");
    if (!root.isDirectory() || root.isSymbolicLink() || folder.isSymbolicLink() || file.isSymbolicLink()) return {};
    return file;
}

void OpenSamplApp::serviceDisplayTextPreference() {
    if (!displayTextSaveRequested.exchange(false)) return;
    const auto file = displayTextPreference();
    if (file == juce::File() || !file.getParentDirectory().createDirectory()) return;
    juce::TemporaryFile temporary(file);
    if (temporary.getFile().replaceWithText(largeDisplayText.load() ? "Large" : "Standard"))
        temporary.overwriteTargetFileWithTemporary();
}

int OpenSamplApp::settingsRowCount() const {
    return int(settingsRows.size()) + (settingsMidiExpanded ? int(settingsMidiRows.size()) : 0);
}

int OpenSamplApp::settingsRowAt(int index) const {
    static_assert(settingsRows[settingsMidiGroupIndex] == settingsMidiGroupRow);
    if (settingsMidiExpanded && index > settingsMidiGroupIndex) {
        const int child = index - settingsMidiGroupIndex - 1;
        if (child < int(settingsMidiRows.size())) return settingsMidiRows[size_t(child)];
        index -= int(settingsMidiRows.size());
    }
    return settingsRows[size_t(index)];
}

int OpenSamplApp::settingsFirstRow() const {
    return std::clamp(settingsSelection - settingsVisibleRows + 1, 0,
                      settingsRowCount() - settingsVisibleRows);
}

bool OpenSamplApp::settingsSurface(const SurfaceEvent& event) {
    if (usbHostSurface(event)) return true;
    constexpr int shortcutPad = 7;
    const auto kind = event.midi.status & 0xf0;
    const bool padDown = kind == 0x90 && event.midi.value > 0;
    const bool padUp = kind == 0x80 || (kind == 0x90 && !event.midi.value);
    if (event.pad >= 0 && event.pad < 16 && padUp && settingsPadConsumed[size_t(event.pad)]) {
        settingsPadConsumed[size_t(event.pad)] = false;
        return true;
    }
    if (event.pad == shortcutPad && padDown && shiftHeld.load()) {
        settingsPadConsumed[shortcutPad] = true;
        settingsOpen = !settingsOpen;
        aboutOpen = false;
        settingsDisplayRefresh.store(true);
        returnToStockConfirm = false;
        return true;
    }
    if (!settingsOpen) return false;
    const auto values = settingsValues();
    const auto toggle = [&](int index) {
        settingsSelection = index;
        auto& value = *values[size_t(index)];
        value.store(!value.load());
        settingsDisplayRefresh.store(true);
    };
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (event.pad >= 0 && event.pad < 16) {
        if (padDown) {
            settingsPadConsumed[size_t(event.pad)] = true;
            if (shiftHeld.load() && !returnToStockConfirm && !aboutOpen) {
                if (event.pad == 11) { // SHIFT+Pad 12: Arranger
                    settingsOpen = false;
                    instrumentPage.store(0);
                    page.store(7);
                    return true;
                }
                if (event.pad == 3) toggle(1); // Count-In
                if (event.pad == 9) toggle(2); // Record Quantize
                if (event.pad == 0) toggle(3); // Full Level
            }
        }
        if (padUp) return false;
        return true;
    }
    if (is_button(event.input, SurfaceButton::Play) || is_button(event.input, SurfaceButton::Stop))
        return false;
    if (aboutOpen) {
        if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft)) {
            aboutOpen = false;
            settingsDisplayRefresh.store(true);
        }
        return !is_control(event.input, SurfaceControl::MainVolume);
    }
    if (returnToStockConfirm) {
        if (event.input.pressed && is_button(event.input, SurfaceButton::TopLeft))
            returnToStockConfirm = false;
        else if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight))
            exitRequested.store(true, std::memory_order_release);
        return true;
    }
    const auto move = [&](int offset) {
        settingsSelection = std::clamp(settingsSelection + offset, 0, settingsRowCount() - 1);
    };
    if (!event.syncing && is_control(event.input, SurfaceControl::Wheel)) {
        move(event.input.delta);
    } else if (event.input.kind == SurfaceInput::Kind::Button) {
        if (!event.input.pressed) return false;
        if (is_button(event.input, SurfaceButton::TopLeft))
            settingsOpen = false;
        else if (is_button(event.input, SurfaceButton::TopRight))
            returnToStockConfirm = true;
        else if (shiftHeld.load() && is_button(event.input, SurfaceButton::TapTempo)) toggle(0);
        else if (is_button(event.input, SurfaceButton::Plus)) move(1);
        else if (is_button(event.input, SurfaceButton::Minus)) move(-1);
        else if (is_button(event.input, SurfaceButton::TopMiddle) || is_button(event.input, SurfaceButton::WheelPush)) {
            const int row = settingsRowAt(settingsSelection);
            if (row == settingsMidiGroupRow) {
                settingsMidiExpanded = !settingsMidiExpanded;
                settingsDisplayRefresh.store(true);
            } else if (row == settingsUsbHostRow ||
                (usbHost.busy() && (row == settingsCardRow ||
                 row == settingsRemoteRow ||
                 row == settingsStudioRow))) {
                usbHostDialog = true;
                usbHostDeviceScroll = 0;
                settingsDisplayRefresh.store(true);
            } else if (row == settingsCardRow) {
                remoteMode.store(0, std::memory_order_release);
                settingsDisplayRefresh.store(true);
                deviceDialog = DeviceDialog::Card;
                deviceMessage.clear();
            } else if (row == settingsRemoteRow) {
                remoteMode.store(uint8_t((remoteMode.load() + 1) % 3));
                settingsDisplayRefresh.store(true);
            } else if (row == settingsStudioRow) {
                if (!playing.load() && !recording.load() && !editTakeActive() &&
                    !projectLoading.load() && !projectSaveBusy() && !mixExportActive.load()) {
                    remoteMode.store(0, std::memory_order_release);
                    studioShift = false;
                    studioHeartbeat = {};
                    studioCommand.reset();
                    studioConnected.store(false);
                    studioSelection.store(0);
                    studioGrabbedClip.store(0);
                    studioCursorBar.store(0);
                    studioCursorTrack.store(0);
                    studioPlacement.reset();
                    studioMixerTrack.store(0);
                    studioPixelsPerBar.store(playlistPixelsPerBar.load());
                    studioVisibleTracks.store(playlistVisibleTracks.load());
                    studioClipAck.reset();
                    studioNoteAck.reset();
                    std::atomic_store(&studioClips, std::shared_ptr<const opensampl_controller::Snapshot>{});
                    std::atomic_store(&studioNotes, std::shared_ptr<const opensampl_controller::Snapshot>{});
                    studioMode.store(true, std::memory_order_release);
                    settingsOpen = false;
                }
            } else if (row == settingsMidiClockRow) {
                midiClockEnabled.store(!midiClockEnabled.load(), std::memory_order_release);
                midiClockRunning.store(false, std::memory_order_release);
                if (playing.load() || recording.load()) stopSequencerTransport();
                settingsDisplayRefresh.store(true);
            } else if (row == settingsMidiOutRow) {
                midiOutRoute.store(MidiRoute((unsigned(midiOutRoute.load()) + 1) % 3), std::memory_order_release);
                settingsDisplayRefresh.store(true);
            } else if (row == settingsLiveMidiRow) {
                liveMidiOutEnabled.store(!liveMidiOutEnabled.load(), std::memory_order_release);
                settingsDisplayRefresh.store(true);
            } else if (row == settingsMidiChannelRow) {
                const unsigned channel = midiOutChannel.load();
                midiOutChannel.store(shiftHeld.load() ? (channel + 14) % 16 + 1 : channel % 16 + 1,
                                     std::memory_order_release);
                settingsDisplayRefresh.store(true);
            } else if (row == settingsManualRow) openManual();
            else if (row == settingsAboutRow) openAbout();
            else if (row == settingsTextSizeRow) {
                largeDisplayText.store(!largeDisplayText.load());
                displayTextSaveRequested.store(true);
                settingsDisplayRefresh.store(true);
            } else if (row == settingsUsbOutputRow) {
                const bool enable = !usbInterfaceOutputEnabled.load();
                usbInterfaceOutputEnabled.store(enable);
                if (enable && usbHost.phase() != UsbHostSession::Phase::Active) {
                    usbHostDialog = true;
                    usbHostDeviceScroll = 0;
                }
                settingsDisplayRefresh.store(true);
            }
            else if (row == settingsGenerateRow) {
                settingsOpen = false;
                generateController.open();
            } else toggle(row);
        }
    }
    return true;
}

OpenSamplApp::SavedArrangerInsert OpenSamplApp::makeChannelFactoryInsert(int type, int index) {
    SavedArrangerInsert result;
    result.type = type;
    const auto preset = arrangerFactoryPreset(type, index);
    result.amount = preset.amount;
    result.mix = preset.mix;
    if (type == 9) {
        std::array<std::atomic<float>, 20> bands {};
        applyEq6Preset(bands, index);
        for (size_t p = 0; p < bands.size(); ++p) result.eq[p] = bands[p].load();
    } else if (type == 2) {
        std::copy_n(preset.extra, result.compressor.size(), result.compressor.begin());
    } else if (type == 6 || type == 7) {
        std::copy_n(preset.extra, result.time.size(), result.time.begin());
    } else if (type == opensampl_fx::arrangerPitchEffect) {
        std::copy_n(preset.extra, result.pitch.size(), result.pitch.begin());
    } else if (opensampl_fx::isAdvancedArrangerEffect(type)) {
        result.advanced = opensampl_fx::defaultAdvancedControls(type);
        const auto count = std::min(6, opensampl_fx::advancedParameterCount(type) - 2);
        std::copy_n(preset.extra, count, result.advanced.begin());
    }
    return result;
}

void OpenSamplApp::applyArrangerPreset(int channel, int slot, int type) {
    const bool input = channel == 32;
    const size_t index = input ? size_t(33) : mixerInsertEditorIndex(channel);
    const int target = (channel * inputSlotCount + slot) * opensampl_fx::arrangerEffectCount + type;
    const int count = type == 9 ? 8 : 4;
    arrangerPresetIndex = target == arrangerPresetTarget ? (arrangerPresetIndex + 1) % count : 0;
    arrangerPresetTarget = target;
    const auto preset = arrangerFactoryPreset(type, std::min(arrangerPresetIndex,3));
    const auto apply = [&](auto& dest, const auto& values, size_t count, int parameter) {
        for (size_t i = 0; i < count; ++i) {
            dest[i].store(values[i]);
            captureInsertAutomation(channel, slot, parameter + int(i), values[i]);
        }
    };
    auto& mix = input ? arrangerInputFxMix[slot] : arrangerChannelFxMix[index][slot];
    mix.store(preset.mix);
    if (type == 9) {
        auto& eq = arrangerEq6Params[index][slot];
        applyEq6Preset(eq, arrangerPresetIndex);
        for (int parameter = 0; parameter < int(eq.size()); ++parameter)
            captureInsertAutomation(channel, slot, parameter, eq[size_t(parameter)].load());
        return;
    }
    auto& amount = input ? arrangerInputFxAmount[slot] : arrangerChannelFxAmount[index][slot];
    amount.store(preset.amount);
    captureInsertAutomation(channel, slot, 0, preset.amount);
    captureInsertAutomation(channel, slot, 1, preset.mix);
    if (type == 2) apply(arrangerCompressorParams[index][slot], preset.extra, 5, 2);
    else if (type == 5 || type == 6 || type == 7) apply(arrangerTimeFxParams[index][slot], preset.extra, 3, 2);
    else if (type == opensampl_fx::arrangerPitchEffect) apply(arrangerPitchParams[index][slot], preset.extra, 4, 2);
    else if (opensampl_fx::isAdvancedArrangerEffect(type)) {
        auto values = opensampl_fx::defaultAdvancedControls(type);
        const int extra = opensampl_fx::advancedParameterCount(type) - 2;
        std::copy_n(preset.extra, std::min(extra,6), values.begin());
        apply(arrangerAdvancedParams[index][slot], values, size_t(extra), 2);
    }
}

void OpenSamplApp::drawSettings(juce::Graphics& g) {
    if (usbHostDialog) {
        drawUsbHost(g);
        return;
    }
    if (aboutOpen) {
        drawAbout(g);
        return;
    }
    const auto ink = opensampl_popup::ink, muted = opensampl_popup::muted;
    const auto accent = opensampl_popup::accent, panel = opensampl_popup::surface;
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float font, juce::Colour colour,
                          juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(font, float(h))));
        g.drawFittedText(value, x, y, w, h, align, 1);
    };
    static constexpr std::array<const char*,4> labels {{"Metronome", "Count-in", "Record quantize", "Full-level pads"}};
    static constexpr std::array<const char*,4> details {{
        "Play a click during transport", "One bar before sequence recording",
        "Snap new notes to the current grid", "Play pads at full velocity"
    }};
    opensampl_popup::screen(g);
    if (returnToStockConfirm) {
        text("Return to stock MPC?", 15, 58, 290, 33, 22, ink);
        text("Save your work before leaving SamplOS.", 15, 106, 290, 21, 12, muted);
        text("B1 CANCEL", 15, 173, 130, 24, 13, muted);
        text("B3 RETURN", 175, 173, 130, 24, 13, accent, juce::Justification::centredRight);
        return;
    }
    text("Settings", 12, 6, 296, 25, 20, ink);
    text("B1 BACK", 12, 33, 78, 16, 10, muted);
    text("B2 / PUSH TOGGLE", 98, 33, 125, 16, 10, accent);
    text("B3 STOCK", 230, 33, 78, 16, 10, muted, juce::Justification::centredRight);
    const auto values = settingsValues();
    const int first = settingsFirstRow();
    for (int index = first; index < first + settingsVisibleRows; ++index) {
        const int i = settingsRowAt(index);
        const int y = 54 + (index - first) * 30;
        const bool selected = index == settingsSelection;
        g.setColour(selected ? opensampl_popup::selected : panel);
        g.fillRoundedRectangle(12.f, float(y), 296.f, 27.f, 5.f);
        const bool midiChild = std::find(settingsMidiRows.begin(), settingsMidiRows.end(), i) != settingsMidiRows.end();
        if (midiChild) {
            g.setColour(muted.withAlpha(.55f));
            g.drawVerticalLine(24, float(y), float(y + (i == settingsLiveMidiRow ? 14 : 30)));
            g.drawHorizontalLine(y + 13, 24.f, 32.f);
        }
        if (i == settingsMidiGroupRow) {
            text(settingsMidiExpanded ? "-" : "+", 16, y + 1, 14, 24, 14, accent,
                 juce::Justification::centred);
            text("MIDI", 35, y + 1, 210, 15, 14, selected ? accent : ink);
            text("Clock, output and live playing", 35, y + 15, 210, 11, 9, muted);
            text(settingsMidiExpanded ? "COLLAPSE" : "EXPAND", 236, y + 1, 64, 24, 10,
                 muted, juce::Justification::centred);
        } else if (i == settingsUsbOutputRow) {
            const bool enabled = usbInterfaceOutputEnabled.load();
            const auto state = usbInterfaceOutputStatus.load();
            text("USB Interface Playback", 22, y + 1, 222, 15, 14, selected ? accent : ink);
            text(!enabled ? "Stereo master to a USB audio interface" :
                 usbHost.phase() != UsbHostSession::Phase::Active ? "USB Host must be started first" :
                 state == UsbStreamState::Running ? "Sending stereo master" :
                 state == UsbStreamState::Failed ? "Interface unavailable" : "Waiting for interface",
                 22, y + 15, 225, 11, 9, muted);
            text(enabled ? "ON" : "OFF", 255, y + 1, 42, 24, 10, enabled ? accent : muted, juce::Justification::centred);
        } else if (i == settingsLiveMidiRow) {
            const bool enabled = liveMidiOutEnabled.load();
            text("Live MIDI Out", 36, y + 1, 206, 15, 14, selected ? accent : ink);
            text(enabled && midiOutRoute.load() == MidiRoute::Off ? "Choose a MIDI Out destination" :
                 "Send pads and 16 Levels while you play", 36, y + 15, 225, 11, 9, muted);
            text(enabled ? "ON" : "OFF", 247, y + 1, 51, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsMidiClockRow || i == settingsMidiOutRow || i == settingsMidiChannelRow) {
            const bool clock = i == settingsMidiClockRow;
            const bool channel = i == settingsMidiChannelRow;
            const auto route = midiOutRoute.load();
            const double tempo = midiClock.incomingTempo();
            const bool enabled = midiClockEnabled.load();
            text(clock ? "MIDI Clock In" : channel ? "MIDI Out Channel" : "MIDI Out",
                 36, y + 1, 206, 15, 14, selected ? accent : ink);
            text(clock ? (!enabled ? "Follow USB-C clock and transport" :
                tempo > 0. ? juce::String(tempo, 1) + " BPM  |  USB-C" : "Waiting for USB clock") :
                channel ? "B2 increases  |  SHIFT + B2 decreases" : "Send sequenced notes to external gear",
                 36, y + 15, 225, 11, 9, muted);
            text(clock ? (enabled ? "USB-C" : "OFF") : channel ? juce::String(midiOutChannel.load()) :
                route == MidiRoute::Usb ? "USB-C" : route == MidiRoute::Din ? "TRS" : "OFF",
                 247, y + 1, 51, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsTextSizeRow) {
            text("Text Size", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Bigger labels and brighter text", 22, y + 15, 220, 11, 9, muted);
            text(largeDisplayText.load() ? "LARGE" : "STANDARD", 231, y + 1, 71, 24, 10,
                 accent, juce::Justification::centred);
        } else if (i == settingsUsbHostRow) {
            text("USB Host", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Connected devices and USB host controls", 22, y + 15, 225, 11, 9, muted);
            text(usbHost.phase() == UsbHostSession::Phase::Active ? "ON" : "OPEN", 255, y + 1, 42, 24, 10, accent,
                 juce::Justification::centred);
        } else if (i == settingsStudioRow) {
            text("Studio Controller", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Stop transport before entering", 22, y + 15, 225, 11, 9, muted);
            text("ENTER", 255, y + 1, 42, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsAboutRow) {
            text("About", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("VigoBeatz, version and website", 22, y + 15, 225, 11, 9, muted);
            text("OPEN", 255, y + 1, 42, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsGenerateRow) {
            text("Generate Sample", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Create an offline one-shot for the selected pad", 22, y + 15, 225, 11, 9, muted);
            text("OPEN", 255, y + 1, 42, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsManualRow) {
            text("User Manual", 22, y + 1, 220, 15, 14, selected ? accent : ink);
            text("Illustrated workflows and shortcuts", 22, y + 15, 225, 11, 9, muted);
            text("OPEN", 255, y + 1, 42, 24, 10, accent, juce::Justification::centred);
        } else if (i == settingsRemoteRow) {
            const auto mode = remoteMode.load();
            const bool network = legacyRemoteUnavailable();
            text(network ? "USB Network Remote" : "USB Screen Sharing",
                 22, y + 1, 220, 15, 14, selected ? accent : ink);
            const auto state = static_cast<MirrorState>(session().mirror.state.load());
            const bool failed = !network && mode && state == MirrorState::Failed;
            const bool viewerOpen = !mode && session().mirror.held.load();
            text(network ? (mode && !networkRemoteListening.load() ? "Waiting for USB network" :
                            mode ? "http://192.168.155.1:8080" : "Browser over USB networking") :
                 failed ? "Could not start the USB webcam" :
                 viewerOpen ? "Close the viewer to finish" :
                 mode ? "mpcpluginlab.com/remote" : "Mirror the MPC to Mac or PC",
                 22, y + 15, 222, 11, 9, muted);
            static constexpr const char* modes[] = {"OFF", "VIEW", "CONTROL"};
            text(failed ? "FAILED" : modes[mode],
                 231, y + 1, 71, 24, 9, mode && !failed ? accent : muted, juce::Justification::centred);
        } else if (i == settingsCardRow) {
            text("SD Card Access", 22, y + 1, 229, 16, 14, selected ? accent : ink);
            text("Open the card on a computer over USB-C", 22, y + 16, 240, 12, 9, muted);
            text("OPEN", 255, y + 2, 42, 26, 10, accent, juce::Justification::centred);
        } else {
            const bool enabled = values[i]->load();
            text(labels[i], 22, y + 1, 229, 16, 14, selected ? accent : ink);
            text(details[i], 22, y + 16, 229, 12, 9, muted);
            g.setColour(enabled ? accent : juce::Colour(0xff162025));
            g.fillRoundedRectangle(251.f, float(y + 5), 52.f, 21.f, 5.f);
            text(enabled ? "ON" : "OFF", 251, y + 2, 52, 26, 11, enabled ? panel : muted,
                 juce::Justification::centred);
        }
    }
    g.setColour(muted);
    const float rowCount = float(settingsRowCount());
    g.fillRoundedRectangle(311.f, 54.f + 180.f * float(first) / rowCount, 3.f,
                           180.f * settingsVisibleRows / rowCount, 1.5f);
}

void OpenSamplApp::startPitchKeyAnalysis(int channel, int slot) {
    if (pitchKeyAnalysis.valid()) return;
    pitchKeyChannel = channel;
    pitchKeySlot = slot;
    pitchKeyInstrumentSequence = channel == instrumentFxChannel ? activePattern.load() : -1;
    if (!playing.load()) {
        pitchKeyMessage = "PLAY THE BACKING TRACK";
        return;
    }
    const auto& parameters = arrangerPitchParams[channel == 32 ? 33 : mixerInsertEditorIndex(channel)][size_t(slot)];
    pitchKeyOriginalRoot = parameters[0].load();
    pitchKeyOriginalScale = parameters[1].load();
    const auto through = rollingAudio.latest();
    pitchKeyAnalysis = std::async(std::launch::async, [this, through] {
        std::vector<uint32_t> frames;
        opensampl_sample_analysis::Result result;
        if (!rollingAudio.copy(through, frames)) return result;
        const size_t count = std::min(frames.size(), size_t(audio_rate * 8));
        std::vector<float> audio;
        audio.reserve(count * 2);
        for (size_t i = frames.size() - count; i < frames.size(); ++i) {
            audio.push_back(float(int16_t(frames[i] & 0xffffu)) / 32768.f);
            audio.push_back(float(int16_t(frames[i] >> 16)) / 32768.f);
        }
        opensampl_sample_analysis::detectKey(audio, 0, count, audio_rate, result);
        return result;
    });
    pitchKeyMessage = "LISTENING TO MIX...";
}

void OpenSamplApp::servicePitchKeyAnalysis() {
    if (!pitchKeyAnalysis.valid() ||
        pitchKeyAnalysis.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    opensampl_sample_analysis::Result result;
    try { result = pitchKeyAnalysis.get(); }
    catch (const std::exception&) {}
    const int channel = mixerInsertEditorChannel();
    const bool input = channel == 32;
    const int slot = (input ? arrangerInputFxSlot : arrangerChannelFxSlot).load();
    if (page.load() != 3 || !mixerInsertEditorOpen() ||
        !arrangerFxDetailOpen.load() || channel != pitchKeyChannel || slot != pitchKeySlot ||
        (channel == instrumentFxChannel && activePattern.load() != pitchKeyInstrumentSequence)) {
        pitchKeyMessage.clear();
        return;
    }
    const size_t index = mixerInsertEditorIndex(channel);
    auto& parameters = arrangerPitchParams[input ? 33 : index][size_t(slot)];
    const int type = (input ? arrangerInputFxType[slot] : arrangerChannelFxType[index][slot]).load();
    if (type != opensampl_fx::arrangerPitchEffect || parameters[0].load() != pitchKeyOriginalRoot ||
        parameters[1].load() != pitchKeyOriginalScale) {
        pitchKeyMessage.clear();
        return;
    }
    using Tonality = opensampl_sample_analysis::Result::Tonality;
    if (result.root < 0 || result.tonality == Tonality::Note) {
        pitchKeyMessage = "NO CLEAR KEY | PLAY MORE OF THE SONG";
        return;
    }
    EditHistoryScope history(*this, !editTakeActive());
    const float key = (float(result.root) + .5f) / 12.f;
    const float scale = result.tonality == Tonality::Major ? .5f : 1.f;
    parameters[0].store(key);
    parameters[1].store(scale);
    captureInsertAutomation(channel, slot, 2, key);
    captureInsertAutomation(channel, slot, 3, scale);
    publishInstrumentInsertEdits();
    pitchKeyMessage = "KEY AND SCALE SET FROM MIX";
}

int OpenSamplApp::emptyArrangerPlacementTrack(int after) const {
    for (int offset = 1; offset < arrangerTrackCount; ++offset) {
        const int track = (after + offset) % arrangerTrackCount;
        if (!allowsPattern(arrangerTrackType(track))) continue;
        const auto& clips = playlist.clips();
        if (std::any_of(clips.begin(), clips.end(), [track](const auto& clip) { return clip.track == track; }))
            continue;
        if (std::any_of(insertAutomationClips.begin(), insertAutomationClips.end(),
                        [track](const auto& clip) { return clip.channel == track; }))
            continue;
        return track;
    }
    return -1;
}

void OpenSamplApp::finishArrangerPlacement(opensampl_playlist::Clip clip, bool replace) {
    const int track = clip.track;
    const auto id = replace ? playlist.replaceRegion(clip) : playlist.add(std::move(clip));
    if (!id) {
        notice.store(2);
        return;
    }
    playlistTrack.store(track);
    playlistSelected.store(id);
    playlistMoving.store(false);
    playlistLoopEditing.store(false);
    selectedInsertAutomationClip = 0;
    publishPlaylist();
}

void OpenSamplApp::performProjectReplacement(ProjectReplacement action) {
    if (action == ProjectReplacement::New) {
        projectNewRequested.store(true);
    } else if (action == ProjectReplacement::Open) {
        projectOpenTrace("BUTTON OPEN " + projectLoadTarget.getFullPathName());
        projectLoadPercent.store(0);
        std::atomic_store(&projectLoadStage, std::make_shared<const juce::String>("Preparing project"));
        projectLoading.store(true, std::memory_order_release);
        loadRequested.store(true, std::memory_order_release);
    }
}

void OpenSamplApp::confirmProjectReplacement(ProjectReplacement action) {
    if (projectHasUnsavedChanges()) projectReplacementConfirm = action;
    else if (action == ProjectReplacement::Open) projectLoadConfirm.store(true);
    else if (action == ProjectReplacement::New) projectNewConfirm.store(true);
}

void OpenSamplApp::stepRepeatRate(int delta) {
    if (!delta) return;
    const int selected = noteRepeatDivision.load(std::memory_order_relaxed);
    const auto found = std::find(repeatRates.begin(), repeatRates.end(), selected);
    const int index = found != repeatRates.end() ? int(found - repeatRates.begin()) : (selected < 8 ? 0 : 3);
    const int count = int(repeatRates.size());
    noteRepeatDivision.store(repeatRates[size_t((index + delta % count + count) % count)],
                             std::memory_order_relaxed);
}

void OpenSamplApp::recordPadNote(unsigned pad, int pitch, unsigned velocity, opensampl::ChopSlice chop) {
    std::lock_guard<std::mutex> lock(editMutex);
    // Playback clock is already in 1/1024-note microticks.
    // Preserve the exact timing when record quantization is OFF.
    const bool earlyDownbeat = !sequenceRecordReady.load(std::memory_order_acquire) &&
        countInGraceWindow.load(std::memory_order_acquire);
    const uint64_t renderTick = midiRenderTick.load(std::memory_order_relaxed);
    const unsigned monitorStop = stopGeneration.load(std::memory_order_relaxed);
    // In Arranger mode, MIDI notes belong to the selected clip's
    // source timeline, not the looping global sequence clock.
    // This is essential when recording at bar 20, for example.
    const int pattern = activePattern.load();
    const int loopLength = sequenceLengthTicks(pattern);
    int64_t rawMicro64 = earlyDownbeat ? 0 : midiTick.load(std::memory_order_relaxed);
    const auto* clip = playlistMode.load(std::memory_order_relaxed)
        ? playlist.find(levelsRecordClipId.load()) : nullptr;
    const bool arrangerTake = clip && clipUsesSequence(*clip, std::to_string(pattern + 1));
    const int64_t pending = arrangerTake ? pendingMidiTakeSeek.load(std::memory_order_acquire) : -1;
    const int64_t absolute = pending >= 0 ? pending : midiAbsoluteTick.load(std::memory_order_relaxed);
    if (arrangerTake && absolute < clip->position) return;
    if (arrangerTake) {
        const auto localTick = absolute - clip->position;
        rawMicro64 = clip->sourceOffset + (clip->loop ? (localTick + clip->loopPhase) % clip->loopLength : localTick);
    }
    const int division = recordQuantizeEnabled.load() ? midiEditor.quantizeTicks : 0;
    const int grid = midi_grid::recordGrid(division);
    auto timing = midi_grid::record_onset(rawMicro64, grid, arrangerTake ? 0 : loopLength);
    if (arrangerTake && clip->loop) {
        const int64_t first = clip->sourceOffset;
        const int64_t end = first + std::min(clip->loopLength, clip->sourceLength - first);
        if (grid && end > first) {
            const int64_t firstGrid = midi_grid::gridCeil(first, grid);
            const int64_t lastGrid = midi_grid::gridLine(midi_grid::gridFloorIndex(end - 1, grid), grid);
            if (firstGrid <= lastGrid && timing.tick >= end) {
                timing = {int(firstGrid), int(end - rawMicro64 + firstGrid - first)};
            } else if (firstGrid <= lastGrid && timing.tick < firstGrid) {
                timing = {int(firstGrid), int(std::max<int64_t>(0, firstGrid - rawMicro64))};
            } else if (firstGrid > lastGrid) {
                timing = {int(std::clamp<int64_t>(rawMicro64, first, end - 1)), 0};
            }
        }
        timing.tick %= loopLength;
    }
    int durationLimit = midi_grid::max_record_microticks;
    if (arrangerTake && arrangerLoopEnabled.load()) {
        const int64_t remaining = std::max<int64_t>(1, arrangerLoopEndTick() - absolute);
        if (timing.forward >= remaining) timing = {int(rawMicro64), 0};
        durationLimit = int(std::min<int64_t>(durationLimit, remaining - timing.forward));
    }
    const int atMicro = timing.tick;
    const auto clipId = arrangerTake ? clip->id : 0;
    if (clipId) extendArrangerMidiClip(clipId, pattern, int64_t(atMicro) + 1, absolute + 1);
    // One-shot chops use a fixed grid note length. Other pads track release.
    const int noteLength = grid ? midi_grid::gridStep(grid) : 256;
    const int id = midiEditor.add(int(pad), pitch, atMicro / 16,
                   (noteLength + 15) / 16, int(velocity), pattern);
    for (auto& note : midiEditor.notes) if (note.id == id) {
        note.chop = chop;
        note.fine = atMicro % 16;
        if (division < 0 || durationLimit < noteLength) {
            note.durationMicro = std::min(durationLimit, noteLength);
            note.length = (note.durationMicro + 15) / 16;
        }
        // The pad was already heard live. Skip its written onset
        // this pass, even when recording quantize moves it forward.
        note.monitorUntil = renderTick + 1 + uint64_t(timing.forward);
        note.monitorStopGeneration = monitorStop;
        break;
    }
    if (!chop.active()) {
        recordedNoteId[pad] = id;
        recordedNoteClip[pad] = clipId;
        recordedStartTick[pad] = renderTick;
        recordedDurationLimit[pad] = durationLimit;
    }
    publishMidi();
}

void OpenSamplApp::stopSequencerTransport() {
    const auto tick = midiAbsoluteTick.load();
    extendMixerAutomationTake(tick);
    arrangerSeekTick.store(-1);
    arrangerVocalStartTick.store(-1);
    if (flexerPerformanceRecording && flexerActiveRecordingPad >= 0 && !flexerTakes.empty())
        flexerTakes.back().end = std::max<int64_t>(flexerTakes.back().start + 1, tick);
    flexerRecordingStartTick = -1;
    flexerLastRecordTick = -1;
    flexerActiveRecordingPad = -1;
    flexerPerformanceRecording = false;
    if (arrangerCapture.load()) requestCaptureStop();
    playing.store(false);
    recording.store(false);
    routedInputTake.store(0, std::memory_order_release);
    insertAutomationArmed = false;
    mixerAutomationTake = false;
    {
        std::lock_guard<std::mutex> lock(editMutex);
        midiEditor.endRecordingTake();
    }
    currentStep.store(0);
    songPosition.store(0);
    midiAbsoluteTick.store(0);
    midiTick.store(0);
    stopGeneration.fetch_add(1, std::memory_order_release);
}

void OpenSamplApp::closeArrangerMultiCopy() {
    arrangerAutomationCopy.reset();
    arrangerMultiCopyOpen = false;
    arrangerMultiCopyFocus = 0;
    arrangerMultiCopyClips.clear();
    arrangerMultiCopyStatus.clear();
}

std::vector<uint64_t> OpenSamplApp::arrangerMultiCopyCandidates() const {
    const int track = playlistTrack.load();
    const int64_t start = int64_t(playlistCursorBar.load()) * projectBarTicks();
    const int64_t end = start + projectBarTicks();
    std::vector<uint64_t> ids;
    for (const auto& clip : playlist.clips()) {
        if (clip.track == track && clip.position < end &&
            (clip.position >= start || start - clip.position < clip.length))
            ids.push_back(clip.id);
    }
    return ids;
}

bool OpenSamplApp::arrangerMultiCopySurface(const SurfaceEvent& event) {
    if (page.load() != 7) return false;
    const bool shortcut = event.input.pressed && shiftHeld.load() &&
        is_button(event.input, SurfaceButton::PadBank);
    if (!arrangerMultiCopyOpen) {
        if (!shortcut || automationEditorOpen || flexerOpen.load() || classicSongOpen.load() ||
            pendingArrangerPlacement || editTakeActive() || projectOperationVisible.load() ||
            noteRepeatActive() || playlistTrackTypeEditing.load() || instrumentPage.load()) return false;
        arrangerMultiCopyOpen = true;
        arrangerAudioSelection = false;
        arrangerCutTool = false;
        playlistMoving.store(false);
        playlistLoopEditing.store(false);
        arrangerLoopEditing.store(false);
        selectedInsertAutomationClip = 0;
        arrangerMultiCopyFocus = playlistSelected.exchange(0);
        flexerLaneSelected = knobFxLaneSelected = false;
        playlistTrack.store(std::clamp(playlistTrack.load(), 0, arrangerTrackCount - 1));
        return true;
    }
    if (is_button(event.input, SurfaceButton::Shift)) {
        shiftHeld.store(event.input.pressed);
        return true;
    }
    if (is_button(event.input, SurfaceButton::Stop)) {
        if (event.input.pressed) closeArrangerMultiCopy();
        return false;
    }
    if (is_control(event.input, SurfaceControl::MainVolume)) return false;
    const auto kind = event.midi.status & 0xf0;
    if (event.pad >= 0 && (kind == 0x80 || (kind == 0x90 && !event.midi.value))) return false;
    if (is_control(event.input, SurfaceControl::Wheel)) {
        if (event.syncing || !event.input.delta) return true;
        if (shiftHeld.load()) {
            const int step = event.input.delta < 0 ? -1 : 1;
            auto rows = arrangerTimelineRows();
            rows.resize(rows.size() - 2);
            const int index = arrangerTimelineRowIndex(rows, playlistTrack.load());
            playlistTrack.store(rows[size_t(std::clamp(index + step, 0, int(rows.size()) - 1))]);
        } else {
            playlistCursorBar.store(opensampl_arranger::cursorBarAfterTurn(playlistCursorBar.load(), event.input.delta));
        }
        arrangerMultiCopyFocus = 0;
        arrangerMultiCopyStatus.clear();
        return true;
    }
    if (!event.input.pressed) return true;
    if (shortcut || is_button(event.input, SurfaceButton::TopLeft)) {
        closeArrangerMultiCopy();
    } else if (is_button(event.input, SurfaceButton::WheelPush) ||
               is_button(event.input, SurfaceButton::TopMiddle)) {
        const auto hits = arrangerMultiCopyCandidates();
        if (hits.empty()) { arrangerMultiCopyStatus = "NO CLIP HERE"; return true; }
        const auto focus = std::find(hits.begin(), hits.end(), arrangerMultiCopyFocus);
        if (is_button(event.input, SurfaceButton::TopMiddle)) {
            arrangerMultiCopyFocus = focus != hits.end() && std::next(focus) != hits.end() ? *std::next(focus) : hits.front();
        } else {
            if (focus == hits.end()) arrangerMultiCopyFocus = hits.front();
            const auto selected = std::find(arrangerMultiCopyClips.begin(), arrangerMultiCopyClips.end(), arrangerMultiCopyFocus);
            if (selected == arrangerMultiCopyClips.end()) arrangerMultiCopyClips.push_back(arrangerMultiCopyFocus);
            else arrangerMultiCopyClips.erase(selected);
        }
        arrangerMultiCopyStatus.clear();
    } else if (is_button(event.input, SurfaceButton::TopRight)) {
        if (arrangerMultiCopyClips.empty()) { arrangerMultiCopyStatus = "PUSH TO SELECT CLIPS"; return true; }
        const auto destination = int64_t(playlistCursorBar.load()) * projectBarTicks();
        requestArrangerCopy(arrangerMultiCopyClips, destination, true);
    }
    return true;
}

void OpenSamplApp::lights(SurfaceLights& lights, Clock::time_point now) {
    // The five-segment physical stereo meter follows the currently selected
    // mixer channel; outside the mixer it shows the final master output.
    float levelL = hardwareMasterPeakL.load(std::memory_order_relaxed);
    float levelR = hardwareMasterPeakR.load(std::memory_order_relaxed);
    if (page.load(std::memory_order_relaxed) == 3) {
        if (arrangerMixerOpen.load(std::memory_order_relaxed)) {
            const int channel = arrangerMixerChannel.load(std::memory_order_relaxed);
            if (channel >= 0 && channel < arrangerTrackCount) {
                levelL = arrangerPeakL[size_t(channel)].load(std::memory_order_relaxed);
                levelR = arrangerPeakR[size_t(channel)].load(std::memory_order_relaxed);
            } else if (routing::isBus(channel)) {
                const size_t bus = size_t(channel - routing::firstMixerBus);
                levelL = arrangerBusPeakL[bus].load(std::memory_order_relaxed);
                levelR = arrangerBusPeakR[bus].load(std::memory_order_relaxed);
            } else if (channel == 32) {
                levelL = arrangerInputPeakL.load(std::memory_order_relaxed);
                levelR = arrangerInputPeakR.load(std::memory_order_relaxed);
            }
            // Channel 33 (master) and no selection use the final output.
        } else if (std::atomic_load(&sequenceInstruments[size_t(activePattern.load())])) {
            levelL = instrumentMixerPeakL.load(std::memory_order_relaxed);
            levelR = instrumentMixerPeakR.load(std::memory_order_relaxed);
        } else if (mixerTab.load(std::memory_order_relaxed) == 1 ||
                   mixerTab.load(std::memory_order_relaxed) == 2) {
            const int pad = selectedPad.load(std::memory_order_relaxed);
            if (pad >= 0 && pad < 128) {
                levelL = meterPeakL[size_t(pad)].load(std::memory_order_relaxed);
                levelR = meterPeakR[size_t(pad)].load(std::memory_order_relaxed);
            }
        }
    }
    const auto segments = [](float peak) -> uint8_t {
        // Five fixed hardware LEDs: three green, yellow, then red.
        constexpr float thresholds[] = {0.01585f, 0.05012f, 0.15849f, 0.50119f, 0.89125f};
        uint8_t mask = 0;
        for (unsigned i = 0; i < 5; ++i)
            if (peak >= thresholds[i]) mask |= uint8_t(1u << i);
        return mask;
    };
    lights.meter(0, segments(levelL));
    lights.meter(1, segments(levelR));
    const int screen = page.load();
    const bool piano = screen == 2 && gridMode.load();
    const bool sequenceBank = sequenceSelector.load();
    const bool pickingPianoPads = piano && !sequenceBank && pianoPadPickerOpen.load();
    // Both selectors browse banks independently of the performance pads.
    // The Piano Roll picker sets its bank together with its pad lights below.
    if (!pickingPianoPads) {
        const int indicatedBank = std::clamp(sequenceBank ? sequenceSelectorBank.load() : activeBank.load(), 0, 7);
        for (unsigned i = 0; i < 8; ++i)
            lights.bank(i, int(i) == indicatedBank);
    }
    // Explicitly drive both record LEDs, including OFF, so inherited stock
    // LED states cannot leave them illuminated while idle.
    const int capture = captureState.load(std::memory_order_relaxed);
    lights.button(SurfaceButton::SampleRecord,
                  (capture == 1 || capture == 2) ? ButtonLight::Bright : ButtonLight::Off);
    lights.button(SurfaceButton::SeqRecord,
                  (recording.load(std::memory_order_relaxed) || knobFxRecording.load(std::memory_order_relaxed))
                      ? ButtonLight::Bright : ButtonLight::Off);
    lights.button(SurfaceButton::KnobFx, knobFxOpen.load() ? ButtonLight::Bright : ButtonLight::Off);
    if (page.load() == 5) {
        if (browserSearchController.editing() ||
            expansionSearchOpen.load(std::memory_order_relaxed)) {
            lightPhoneKeypad(lights);
            return;
        }
        if (const auto preview = std::atomic_load(&expansionPadKit)) {
            const unsigned bank = unsigned(expansionPreviewBank.load());
            for (unsigned i = 0; i < 8; ++i) lights.bank(i, i == bank);
            const auto heldPads = session().held.load();
            for (unsigned pad = 0; pad < 16; ++pad) {
                const auto& sound = (*preview->sounds)[bank * 16 + pad];
                const auto colour = heldPads & (1u << pad) ? Rgb{0, 90, 127} : Rgb{0, 12, 30};
                lights.pad(pad, sound.sample && !sound.muted ? colour : Rgb{});
            }
            return;
        }
    }
    if (padMuteTargetsOpen.load()) {
        const int source = std::clamp(selectedPad.load(), 0, 127);
        const int bank = padMuteTargetBank.load();
        for (unsigned i = 0; i < 8; ++i) lights.bank(i, int(i) == bank);
        for (unsigned pad = 0; pad < 16; ++pad) {
            const int id = bank * 16 + int(pad);
            const bool enabled = slots[size_t(source)].muteTargets[size_t(id / 64)].load() &
                (uint64_t(1) << (id % 64));
            lights.pad(pad, id == source ? Rgb {100, 63, 0} : enabled ? Rgb {100, 20, 18} : Rgb {});
        }
        return;
    }
    if (const int count = smartKitController.padLightCount(); count >= 0) {
        for (int pad = 0; pad < count; ++pad) lights.pad(unsigned(pad), Rgb {105, 30, 23});
        return;
    }
    if (sampleEditToolsOpen.load()) {
        const auto& tools = sampleEditTools(shiftHeld.load());
        for (unsigned pad = 0; pad < tools.size(); ++pad)
            lights.pad(pad, tools[pad] >= 0 ? Rgb {100, 20, 18} : Rgb {});
        return;
    }
    if (rollingCapture.lights(lights)) return;
    if (generateController.promptOpen() || timingEditor == TimingEditor::Marker ||
        (lyricsOpen.load(std::memory_order_relaxed) && !lyricsReadMode.load(std::memory_order_relaxed)) ||
        mixerPresetsController.naming() ||
        instrumentPage.load(std::memory_order_relaxed) == 6 ||
        (page.load() == 4 && projectNaming.load() && !projectNameClearConfirm.load() && !projectNamePresetsOpen.load())) {
        lightPhoneKeypad(lights);
        return;
    }
    if (page.load() == 3 && arrangerMixerOpen.load()) {
        const int bank = activeBank.load() % 2;
        for (unsigned i = 0; i < 8; ++i) lights.bank(i, int(i) == bank);
        std::array<bool, 32> populated {};
        const auto clips = publishedPlaylist();
        if (clips) for (const auto& clip : *clips)
            if (clip.track >= 0 && clip.track < 32) populated[size_t(clip.track)] = true;
        const int selected = arrangerMixerChannel.load();
        for (unsigned pad = 0; pad < 16; ++pad) {
            const int track = bank * 16 + int(pad);
            const bool occupied = populated[size_t(track)];
            lights.pad(pad, track == selected ? Rgb {0, 110, 127} :
                occupied ? Rgb {0, 0, 75} : Rgb {});
        }
        return;
    }
    if (sequenceSelector.load()) {
        for (unsigned pad = 0; pad < 16; ++pad) {
            const int seq = sequenceSelectorBank.load() * 16 + int(pad);
            const bool existing = sequenceCreated[size_t(seq)].load();
            const bool selected = seq == activePattern.load();
            lights.pad(pad, selected ? Rgb {127, 0, 0} : existing ? Rgb {0, 0, 110} : Rgb {});
        }
        return;
    }
    lights.button(SurfaceButton::SixteenLevels, page.load() == 9 ? ButtonLight::Bright : ButtonLight::Off);
    lights.button(SurfaceButton::Mute, page.load() == 3 && !mixerInserts.load() && mixerTab.load() == 2 ? ButtonLight::Bright : ButtonLight::Off);
    if (page.load() == 3 && !mixerInserts.load() && mixerTab.load() == 2) {
        for (unsigned physical = 0; physical < 16; ++physical) {
            const unsigned index = unsigned(activeBank.load()) * 16u + physical;
            lights.pad(physical, slots[index].muted.load() ? Rgb {127, 0, 0} : Rgb {0, 0, 110});
        }
        return;
    }
    if (page.load() == 1 && editTab.load() == 1) {
        const std::unique_lock<std::recursive_mutex> lock(insertAutomationMutex, std::try_to_lock);
        if (!lock.owns_lock()) return;
        const bool manual = manualChopMode.load();
        const auto sourcePad = unsigned(std::clamp(manual ? manualChopSource.load() : selectedPad.load(), 0, 127));
        const auto& slot = slots[sourcePad];
        const auto source = manual ? manualSourceSample : std::atomic_load(&slot.sample);
        std::array<size_t, 17> edges {};
        const int count = !source ? 0 : manual ? manualSliceCount.load() :
            automaticChopFrames(sourcePad, *source, thresholdChopMode ? &thresholdBoundaries : nullptr, edges);
        const int selected = chopMarkerSelected.load() ? slot.chopMarker.load() : -1;
        const bool canCapture = source && manual && !recording.load() && (count == 0 || manualChopRunning.load());
        for (unsigned pad = 0; pad < 16; ++pad) {
            const int slice = int(pad);
            lights.pad(pad, slice < count ? (slice == selected ? Rgb {85, 120, 127} : Rgb {0, 100, 127})
                                         : slice == count && canCapture ? Rgb {42, 20, 0} : Rgb {});
        }
        return;
    }
    if (page.load() == 9) {
        for (unsigned pad = 0; pad < 16; ++pad)
            lights.pad(pad, int(pad) == levelsLastPad.load() ? Rgb {127, 0, 0} : Rgb {0, 0, 55});
        return;
    }
    const uint32_t active = session().held.load();
    unsigned bankStart = unsigned(activeBank.load()) * 16;
    std::bitset<128> shownPianoPads;
    if (piano) {
        const std::unique_lock<std::mutex> lock(editMutex, std::try_to_lock);
        if (!lock.owns_lock()) return;
        shownPianoPads = pickingPianoPads ? pianoPadDraft : pianoVisiblePads;
        if (pickingPianoPads) {
            bankStart = unsigned(pianoDraftBank) * 16;
            for (unsigned i = 0; i < 8; ++i) lights.bank(i, i == bankStart / 16);
        }
    }
    const bool showPlayback = (screen == 0 || screen == 2 || screen == 7) && playing.load();
    // Main can keep the whole timeline audible, but its pad LEDs describe the
    // selected sequence. Arranger shows hits from all playing sequences.
    const auto& flashDeadlines = screen == 7 ? arrangementPadFlashUntilMs :
        sequencePadFlashUntilMs[size_t(activePattern.load())];
    const auto timeMs = padLightTimeMs(now);
    for (unsigned pad = 0; pad < 16; ++pad) {
        const unsigned index = bankStart + pad;
        const bool flashing = showPlayback &&
            flashDeadlines[index].load(std::memory_order_relaxed) > timeMs;
        const bool pressedOrPlaying = (active & (1u << pad)) || flashing;
        if (piano) {
            const bool shown = shownPianoPads.none() || shownPianoPads[index];
            const bool emphasize = !pickingPianoPads && pressedOrPlaying;
            const int level = !shown ? 22 : emphasize ? 127 : 72;
            const auto colour = pianoPadColour(int(index));
            const auto channel = [level](uint8_t value) { return uint8_t((value * level + 127) / 255); };
            lights.pad(pad, {channel(colour.getRed()), channel(colour.getGreen()), channel(colour.getBlue())});
            continue;
        }
        const auto& slot = slots[index];
        const int colour = slot.padColour.load();
        const Rgb bright = padColours[size_t(colour)].bright;
        Rgb light {};
        if (pressedOrPlaying) light = bright;
        else if (colour) light = {uint8_t(bright.r / 6), uint8_t(bright.g / 6), uint8_t(bright.b / 6)};
        else if (std::atomic_load(&slot.sample)) light = {0, 12, 22};
        lights.pad(pad, light);
    }
}

bool OpenSamplApp::projectSaveBusy() const {
    return projectSaveProgress.load(std::memory_order_acquire) >= 0 || saveRequested.load();
}

void OpenSamplApp::reportProjectSaveProgress(int progress) {
    if (projectSaveProgress.load(std::memory_order_relaxed) >= 0)
        projectSaveProgress.store(progress, std::memory_order_release);
}

void OpenSamplApp::drawProjectSaveProgress(juce::Graphics& g, int progress) const {
    const auto line = [&](const char* label, int y, int height, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size)));
        g.drawText(label, 20, y, 280, height, juce::Justification::centred);
    };
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {12.f, 49.f, 296.f, 145.f});
    line("Saving Project", 63, 29, 19.f, opensampl_popup::ink);
    const char* stage = progress < 20 ? "Preparing project..." :
                        progress < 55 ? "Writing project data to SD..." :
                        progress < 60 ? "Updating project file..." :
                        progress < 65 ? "Preparing audio preview..." :
                        progress < 99 ? "Rendering audio preview..." : "Finishing preview...";
    line(stage, 102, 22, 13.f, opensampl_popup::muted);
    if (mixExportPreview.load()) line("STOP skips the preview", 162, 18, 10.f, opensampl_popup::muted);
    g.setColour(opensampl_popup::background);
    g.fillRoundedRectangle(30.f, 142.f, 260.f, 12.f, 4.f);
    g.setColour(opensampl_popup::red);
    g.fillRoundedRectangle(30.f, 142.f, 260.f * float(std::clamp(progress, 0, 99)) / 100.f, 12.f, 4.f);
}

opensampl_fx::AnalogReadout OpenSamplApp::analogReadout(int type, int meterType) const {
    opensampl_fx::AnalogReadout result;
    if (insertVisualMeterType.load(std::memory_order_acquire) == (meterType < 0 ? type : meterType)) {
        result.input = insertVisualMeters[0].load(std::memory_order_relaxed);
        result.wet = insertVisualMeters[1].load(std::memory_order_relaxed);
        result.reduction = insertVisualMeters[2].load(std::memory_order_relaxed);
        if (type == opensampl_fx::arrangerAutoFilterEffect)
            result.frequencyOverride = insertVisualFilterFrequency.load(std::memory_order_relaxed);
        for (size_t band = 0; band < opensampl_fx::multibandBandCount; ++band) {
            result.bandInput[band] = insertVisualMeters[3 + band].load(std::memory_order_relaxed);
            result.bandReduction[band] = insertVisualMeters[3 + opensampl_fx::multibandBandCount + band].load(std::memory_order_relaxed);
        }
    }
    if (type != 1 && type != 5 && type != opensampl_fx::padLowPassPanel && type != opensampl_fx::padTiltPanel &&
        type != opensampl_fx::arrangerNotchEffect &&
        type != opensampl_fx::arrangerBandPassEffect && type != opensampl_fx::arrangerAutoFilterEffect) return result;
    const unsigned end = eqAnalyzerWrite.load(std::memory_order_acquire);
    if (end < eqAnalyzerSize) return result;
    constexpr float pi = juce::MathConstants<float>::pi;
    std::array<float, eqAnalyzerSize> samples {};
    for (unsigned i = 0; i < eqAnalyzerSize; ++i) {
        const float window = .5f - .5f * std::cos(2.f * pi * float(i) / float(eqAnalyzerSize - 1));
        samples[i] = window * eqAnalyzerAudio[(end - eqAnalyzerSize + i) & (eqAnalyzerSize - 1)].load(std::memory_order_relaxed);
    }
    for (size_t bin = 0; bin < result.spectrum.size(); ++bin) {
        const float frequency = 40.f * std::pow(400.f, float(bin) / float(result.spectrum.size() - 1));
        const float coefficient = 2.f * std::cos(2.f * pi * frequency / float(audio_rate));
        float previous = 0.f, before = 0.f;
        for (const float reading : samples) {
            const float current = reading + coefficient * previous - before;
            before = previous;
            previous = current;
        }
        const float power = std::max(0.f, previous * previous + before * before - coefficient * previous * before);
        const float amplitude = 4.f * std::sqrt(power) / float(eqAnalyzerSize);
        result.spectrum[bin] = std::clamp((20.f * std::log10(std::max(amplitude, 1.e-5f)) + 72.f) / 72.f, 0.f, 1.f);
    }
    return result;
}

void OpenSamplApp::openInputSourcePicker() {
    const int pending = arrangerInputSourceRequest.load(std::memory_order_acquire);
    const auto source = pending >= 0 ? ArrangerInputSource(pending) : arrangerInputSource.load();
    const auto choice = std::find(arrangerInputChoices.begin(), arrangerInputChoices.end(), source);
    arrangerInputSourceChoice = choice == arrangerInputChoices.end() ? 0 :
        int(choice - arrangerInputChoices.begin());
}

void OpenSamplApp::drawInputSourcePicker(juce::Graphics& g) {
    using namespace opensampl_popup;
    const auto text = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size, float(h))));
        g.drawFittedText(value, x, y, w, h, juce::Justification::centredLeft, 1);
    };
    opensampl_popup::screen(g);
    opensampl_popup::card(g, {12.f, 22.f, 296.f, 196.f});
    text("IN TRACK  /  INPUT SOURCE", 24, 31, 272, 22, 15, accent);
    for (int i = 0; i < int(arrangerInputChoices.size()); ++i) {
        const bool selected = i == arrangerInputSourceChoice;
        const int y = 56 + i * 19;
        if (selected) {
            g.setColour(accent.withAlpha(.18f));
            g.fillRoundedRectangle(22.f, float(y), 276.f, 18.f, 4.f);
        }
        text(arrangerInputLabels[size_t(arrangerInputChoices[size_t(i)])], 29, y, 261, 18, 12, selected ? accent : ink);
    }
    text(captureState.load() == 0 ? "B1 CANCEL    WHEEL SELECT    B3 / PUSH APPLY" :
         "STOP CAPTURE TO CHANGE INPUT", 24, 191, 272, 19, 10, muted);
}

void OpenSamplApp::draw(juce::Graphics& g) {
    drawContent(g);
    drawUsbMouse(g);
}

void OpenSamplApp::drawContent(juce::Graphics& g) {
    const juce::ScopedValueSetter<bool> textMode(opensampl_display::largeText, largeDisplayText.load());
    if (recoveryPrompt.load()) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {10.f, 48.f, 300.f, 144.f});
        g.setColour(opensampl_popup::ink);
        g.setFont(juce::Font(opensampl_display::type(19.f)));
        g.drawText("Recover unsaved work?", 15, 69, 290, 28, juce::Justification::centred);
        g.setColour(opensampl_popup::muted);
        g.setFont(juce::Font(opensampl_display::type(12.f)));
        g.drawText("Open the last recovery snapshot as a new project.", 15, 110, 290, 22,
                   juce::Justification::centred);
        g.setColour(opensampl_popup::accent);
        g.drawText("B1 RECOVER", 22, 155, 126, 22, juce::Justification::centred);
        g.setColour(opensampl_popup::ink);
        g.drawText("B3 DISCARD", 174, 155, 126, 22, juce::Justification::centred);
        return;
    }
    using namespace opensampl_remote;
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        if (arrangerInputSourceChoice >= 0) {
            drawingLayout = DisplayLayout::Overlay;
            drawInputSourcePicker(g);
            return;
        }
    }
    if (looperOpen.load(std::memory_order_acquire)) {
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        drawLooper(g);
        return;
    }
    const bool fromStudio = studioMode.load();
    const bool fullScreenInsert = !fromStudio && page.load() == 3 &&
        ((mixerInsertEditorOpen() && arrangerFxDetailOpen.load()) ||
         (!arrangerMixerOpen.load() && mixerInserts.load() && insertDetail.load()));
    const auto frameTime = opensampl_fx::TapeReelClock::Clock::now();
    if (!fullScreenInsert) tapeReelClock.update(frameTime, false);
    if (fullScreenInsert) {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        int artworkType = 0, meterType = -1;
        float rate = 0.f, depth = 0.f, delaySeconds = 0.f;
        bool enabled = false;
        opensampl_fx::AnalogReadout readout;
        struct Dial { juce::String name, display; float value = 0.f; };
        std::array<Dial, 3> dials;
        int selected = 0;
        juce::String pitchScale, pitchStatus, pitchRightAction;
        const bool shifted = shiftHeld.load();
        if (mixerInsertEditorOpen() && arrangerFxDetailOpen.load()) {
            const int channel = mixerInsertEditorChannel();
            const bool input = channel == 32;
            const size_t index = input ? 33 : mixerInsertEditorIndex(channel);
            const size_t slot = size_t(std::clamp(
                (input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, inputSlotCount - 1));
            artworkType = input ? arrangerInputFxType[slot].load() : arrangerChannelFxType[index][slot].load();
            enabled = input ? !arrangerInputFxBypass[slot].load() : !arrangerChannelFxBypass[index][slot].load();
            depth = input ? arrangerInputFxAmount[slot].load() : arrangerChannelFxAmount[index][slot].load();
            rate = artworkType == 5 ? arrangerTimeFxParams[index][slot][0].load() :
                arrangerAdvancedParams[index][slot][0].load();
            if (enabled) {
                readout = analogReadout(artworkType);
                if (artworkType == opensampl_fx::arrangerPitchEffect) {
                    const auto& processor = input ? arrangerInputFx.states[slot].pitch :
                        channel == instrumentFxChannel ? instrumentFxDisplayState(slot).pitch : arrangerChannelFx[index].states[slot].pitch;
                    const auto pitch = processor.meter();
                    readout.note = pitch.inputNote;
                    readout.targetNote = pitch.targetNote;
                    readout.correctionCents = pitch.cents;
                }
            }
            readout.filterMix = input ? arrangerInputFxMix[slot].load() : arrangerChannelFxMix[index][slot].load();
            if (artworkType == opensampl_fx::arrangerAmpEffect)
                readout.ampCabinetIndex = opensampl_fx::ampCabinet(rate);
            if (enabled && artworkType == opensampl_fx::arrangerNoiseSuppressorEffect) {
                const auto& processor = input ? arrangerInputFx.states[slot].advanced :
                    channel == instrumentFxChannel ? instrumentFxDisplayState(slot).advanced : arrangerChannelFx[index].states[slot].advanced;
                const float ratio = processor.noiseGainRatio();
                if (ratio > 0.f)
                    readout.noiseReductionDb = -20.f * std::log10(std::max(.06f, 1.f - readout.filterMix * (1.f - ratio)));
            }
            readout.bitcrusherSampleRate = juce::roundToInt(float(audio_rate) / opensampl_fx::bitcrusherHold(rate));
            if (opensampl_fx::isAdvancedDelay(artworkType)) {
                const bool sync = arrangerAdvancedParams[index][slot][1].load() >= .5f;
                readout.digitalValue = advancedValueLabel(artworkType, 0, depth, sync);
                const float tempo = (playlistMode.load() || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(audibleSequence());
                delaySeconds = sync ? opensampl_fx::delayDivision(depth).quarterNotes * 60.f / float(std::max(30.f, tempo)) :
                    opensampl_fx::freeDelaySeconds(depth);
            }
            using namespace opensampl_fx;
            const int count = arrangerParameterCount(artworkType);
            selected = std::clamp(arrangerFxParameter.load(), 0, count - 1);
            const int first = selected / 3 * 3;
            if (artworkType == arrangerPitchEffect) {
                using namespace opensampl_pitch;
                const auto& params = arrangerPitchParams[index][slot];
                static constexpr const char* keys[] = {"C", "C#", "D", "D#", "E", "F",
                                                       "F#", "G", "G#", "A", "A#", "B"};
                const auto root = keys[key(params[0].load())];
                const auto scaleName = scaleDefinition(params[1].load()).name;
                const float formant = formantSemitones(params[3].load());
                const std::array<juce::String, 6> values {{
                    juce::String(juce::roundToInt(depth * 100.f)) + "%",
                    juce::String(juce::roundToInt(readout.filterMix * 100.f)) + "%",
                    root, scaleName, juce::String(speedMs(params[2].load()), 1) + " ms",
                    formant == 0.f ? juce::String("Live") : juce::String(formant, 1) + " st"
                }};
                for (size_t knob = 0; knob < dials.size(); ++knob) {
                    const int param = panelParameters[knob + (shifted ? 3 : 0)];
                    const float value = param == 0 ? depth : param == 1 ? readout.filterMix : param == 3 ?
                        (float(scale(params[1].load())) + .5f) / opensampl_scales::selectableLevelScales.size() :
                        params[size_t(param - 2)].load();
                    const auto label = juce::String(shifted ? "S+K" : "K") + juce::String(int(knob) + 1) +
                        " " + arrangerParameterLabel(artworkType, param);
                    dials[knob] = {label, values[size_t(param)], value};
                }
                pitchScale = juce::String(root) + " " + scaleName;
                if (pitchKeyChannel == channel && pitchKeySlot == int(slot) &&
                    (channel != instrumentFxChannel || activePattern.load() == pitchKeyInstrumentSequence))
                    pitchStatus = pitchKeyMessage;
                pitchRightAction = input ? (arrangerInputMonitor.load() ? "B3 MON ON" : "B3 MON OFF") :
                    (enabled ? "B3 BYPASS" : "B3 ENABLE");
            } else for (int i = 0; i < 3 && first + i < count; ++i) {
                const int param = first + i;
                const float value = param == 0 ? depth :
                    param == 1 ? (input ? arrangerInputFxMix[slot].load() : arrangerChannelFxMix[index][slot].load()) :
                    isAdvancedArrangerEffect(artworkType) ? arrangerAdvancedParams[index][slot][size_t(param - 2)].load() :
                    arrangerTimeFxParams[index][slot][size_t(param - 2)].load();
                const auto display = artworkType == 8 && param == 0 ?
                    juce::String(opensampl_input_fx::limiterCeilingDb(value), 1) + " dB" :
                    isAdvancedArrangerEffect(artworkType) ? advancedValueLabel(artworkType, param, value,
                        arrangerAdvancedParams[index][slot][1].load() >= .5f) :
                    juce::String(juce::roundToInt(value * 100.f)) + "%";
                dials[size_t(i)] = {arrangerParameterLabel(artworkType, param), display, value};
            }
        } else if (!arrangerMixerOpen.load() && mixerInserts.load() && insertDetail.load()) {
            const size_t pad = size_t(std::clamp(selectedPad.load(), 0, 127));
            const size_t slot = size_t(std::clamp(insertSlot.load(), 0, padInsertSlots - 1));
            const int type = insertType[pad][slot].load();
            const auto canonical = opensampl_fx::Effect(type);
            if (opensampl_fx::extendedPadEffect(type)) {
                drawingTab = 3;
                drawingLayout = DisplayLayout::Main;
                drawPage(g, fromStudio);
                displayLayout.store(DisplayLayout::Main, std::memory_order_release);
                return;
            }
            for (int i = 1; i <= 9; ++i)
                if (opensampl_fx::arrangerCanonicalEffect(i) == canonical) { artworkType = i; break; }
            if (canonical == opensampl_fx::Effect::LowPass) artworkType = opensampl_fx::padLowPassPanel;
            if (canonical == opensampl_fx::Effect::TiltEq) artworkType = opensampl_fx::padTiltPanel;
            meterType = 100 + type;
            enabled = insertEnabled[pad][slot].load();
            if (enabled) readout = analogReadout(artworkType, meterType);
            depth = insertAmount[pad][slot].load();
            rate = insertExtra[pad][slot][0].load();
            readout.padFilter = true;
            readout.filterMix = insertMix[pad][slot].load();
            if (artworkType == 1) readout.frequencyOverride = 30.f * std::pow(250.f, depth);
            const int count = opensampl_fx::padParameterCount(type);
            selected = std::clamp(insertParameter.load(), 0, count - 1);
            const int first = selected / 3 * 3;
            for (int i = 0; i < 3 && first + i < count; ++i) {
                const int param = first + i;
                const float value = param == 0 ? depth : param == 1 ? insertMix[pad][slot].load()
                    : insertExtra[pad][slot][size_t(param - 2)].load();
                dials[size_t(i)] = {opensampl_fx::padParameterLabel(type, param), fxParameterDisplay(type, param, value), value};
            }
        }
        if (artworkType == 6) {
            delaySeconds = .020f + depth * .320f;
            readout.digitalValue = juce::String(juce::roundToInt(delaySeconds * 1000.f)) + " ms";
        }
        const bool animateReels = enabled && playing.load(std::memory_order_relaxed) &&
            (artworkType == 6 || artworkType == opensampl_fx::arrangerVocalDelayEffect);
        readout.tapeReelFrame = tapeReelClock.update(frameTime, animateReels, delaySeconds);
        readout.filterSampleRate = float(audio_rate);
        readout.tempo = usesArrangerPlayback(3) ? bpm.load() : tempoForSequence(audibleSequence());
        readout.bank = activeBank.load();
        if (artworkType > 0 && opensampl_fx::drawOriginalFxPanel(g, artworkType,
                readout, depth, rate, enabled)) {
            const auto brass = juce::Colour(0xffdfb076);
            if (!opensampl_fx::hasDedicatedRackFaceplate(artworkType))
                opensampl_fx::drawRackControls(g);
            const bool pitchRack = artworkType == opensampl_fx::arrangerPitchEffect;
            for (size_t i = 0; i < dials.size(); ++i) {
                const auto& dial = dials[i];
                if (dial.name.isEmpty()) continue;
                const bool twoKnobs = artworkType == 3 && dials[1].name.isNotEmpty() && dials[2].name.isEmpty();
                const int x = twoKnobs ? 99 + int(i) * 122 : 57 + int(i) * 103;
                const bool active = pitchRack ?
                    opensampl_pitch::panelParameters[i + (shifted ? 3 : 0)] == selected : int(i) == selected % 3;
                opensampl_fx::drawReferenceKnob(g, float(x), pitchRack ? 193.f : 197.f, dial.value, active, artworkType == 3 ? int(i) : -1);
                g.setColour(active ? juce::Colours::white : brass);
                g.setFont(juce::Font(opensampl_display::type(10.f)));
                g.drawFittedText(dial.name, x - 49, pitchRack ? 164 : 166, 98, 13, juce::Justification::centred, 1);
                g.drawFittedText(dial.display, x - 49, pitchRack ? 209 : 215,
                                 98, 16, juce::Justification::centred, 1);
            }
            if (pitchRack) {
                g.setColour(brass);
                g.setFont(juce::Font(opensampl_display::type(9.f)));
                g.drawFittedText(pitchScale, 21, 152, pitchStatus.isEmpty() ? 278 : 133, 13,
                                 pitchStatus.isEmpty() ? juce::Justification::centred : juce::Justification::centredLeft, 1);
                if (pitchStatus.isNotEmpty())
                    g.drawFittedText(pitchStatus, 154, 152, 146, 13, juce::Justification::centredRight, 1);
                g.setFont(juce::Font(opensampl_display::type(8.f)));
                g.drawFittedText("B1 BACK", 26, 223, 63, 10, juce::Justification::centred, 1);
                g.drawFittedText(shifted ? "B2 PRESET" : "B2 AUTO KEY", 108, 223, 104, 10,
                                 juce::Justification::centred, 1);
                g.drawFittedText(pitchRightAction, 225, 223, 74, 10, juce::Justification::centred, 1);
            }
            displayLayout.store(DisplayLayout::Main, std::memory_order_release);
            return;
        }
    }
    if (pageFrame.isNull()) pageFrame = juce::Image(juce::Image::ARGB, 320, 240, true);
    const int pg = fromStudio ? studioPage() : std::clamp(page.load(), 0, 9);
    constexpr int tabs[] = {0, 0, 1, 3, 5, 5, 0, 2, 4, 0};
    drawingTab = pg == 9 && levelsFromArranger.load() ? 2 : tabs[pg];
    drawingLayout = DisplayLayout::Overlay;
    {
        juce::Graphics content(pageFrame);
        content.fillAll(juce::Colours::black);
        drawPage(content, fromStudio);
    }
    g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
    if (fullScreenInsert || (manualOpen && manualZoom)) {
        g.drawImageAt(pageFrame, 0, 0);
        displayLayout.store(DisplayLayout::Main, std::memory_order_release);
        return;
    }
    if (drawingLayout == DisplayLayout::Main) {
        g.drawImageAt(pageFrame, 0, 0);
    } else if (drawingLayout == DisplayLayout::Page) {
        g.drawImage(pageFrame, 0, 0, 320, 29, 0, 0, 320, 29);
        g.drawImage(pageFrame, 0, navigationBottom, 320, 240 - navigationBottom, 0, 29, 320, 211);
    } else {
        g.fillAll(juce::Colour(0xff08090d));
        g.setColour(juce::Colour(0xfffafbff));
        g.setFont(juce::Font(opensampl_display::type(17.f)));
        g.drawText("SamplOS", 9, 0, 103, 29, juce::Justification::centredLeft);
        g.setFont(juce::Font(opensampl_display::type(12.f)));
        g.drawText(tempoText((playlistMode.load() || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(audibleSequence())) + " BPM",
                   117, 0, 85, 29, juce::Justification::centred);
        g.drawImage(pageFrame, 0, navigationBottom, 320, 240 - navigationBottom, 0, 0, 320, 240);
    }
    drawNavigation(g, drawingTab);
    if (fromStudio) {
        g.setColour(juce::Colour(0xff111116));
        g.fillRect(236, 0, 84, 28);
        g.setColour(studioConnected.load() ? juce::Colour(0xffff5269) : juce::Colours::white);
        g.setFont(opensampl_display::type(9.f));
        g.drawText(studioConnected.load() ? "STUDIO   S+STOP" : "WAITING   S+STOP",
                   239, 1, 77, 26, juce::Justification::centredRight);
    }
    displayLayout.store(drawingLayout, std::memory_order_release);
}

int OpenSamplApp::displayContentY(int y) const {
    using namespace opensampl_remote;
    const auto layout = displayLayout.load(std::memory_order_acquire);
    if (layout == DisplayLayout::Main) return y;
    if (y < navigationBottom) return -1;
    const int start = layout == DisplayLayout::Page ? 29 : 0;
    return start + (2 * (y - navigationBottom) + 1) * (240 - start) / (2 * (240 - navigationBottom));
}

void OpenSamplApp::drawNavigation(juce::Graphics& g, int tab) {
    using namespace opensampl_remote;
    const auto mainWhite = juce::Colour(0xfffafbff);
    const auto mainGradient = [&](juce::Rectangle<float> rect, float radius, uint32_t top, uint32_t bottom) {
        g.setGradientFill(juce::ColourGradient(juce::Colour(top), rect.getX(), rect.getY(),
                                             juce::Colour(bottom), rect.getX(), rect.getBottom(), false));
        g.fillRoundedRectangle(rect, radius);
    };
    const auto drawFolder = [&](float x, float y) {
        g.drawRoundedRectangle(x, y + 2.f, 8.f, 5.5f, 1.f, .85f);
        g.drawLine(x, y + 2.f, x + 3.f, y, .85f);
        g.drawLine(x + 3.f, y, x + 5.f, y + 2.f, .85f);
    };
    const auto text = [&](const char* value, int x, int y, int w, int h, float size, juce::Colour colour) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(size, float(h))));
        g.drawText(value, x, y, w, h, juce::Justification::centredLeft);
    };
    int64_t length = std::max(1, sequenceLengthTicks(audibleSequence()));
    int64_t position = std::max(0, midiTick.load());
    if (studioMode.load()) {
        length = 4096;
        if (const auto clips = std::atomic_load(&studioClips))
            for (unsigned i = 0; i < clips->count; ++i)
                length = std::max(length, int64_t(clips->clips[i].position) + clips->clips[i].length);
        position = studioTick.load();
    } else if (playlistMode.load() || classicSongOpen.load()) {
        position = std::max(0, midiAbsoluteTick.load());
        if (classicSongOpen.load()) {
            const auto song = std::atomic_load(&classicSongPlayback);
            length = song && !song->empty() ? song->back().position + song->back().length : projectBarTicks();
        } else if (arrangerLoopEnabled.load()) {
            const auto start = arrangerLoopStartTick();
            length = arrangerLoopEndTick() - start;
            position -= start;
        } else {
            length = projectBarTicks();
            const auto clips = publishedPlaylist();
            for (const auto& clip : *clips) length = std::max(length, clip.position + clip.length);
        }
    }
    const auto cursor = std::clamp(position, int64_t(0), length);
    const int progress = int(cursor * 319 / std::max<int64_t>(1, length));
    g.setColour(juce::Colour(0xff631b28));
    g.fillRect(0, 29, 320, 2);
    g.setColour(juce::Colour(0xffff203b));
    g.fillRect(0, 29, progress, 2);
    g.setColour(juce::Colour(0xffff7582));
    g.fillRect(progress, 29, std::min(2, 320 - progress), 2);
    constexpr const char* pages[] = {"MAIN", "SEQ", "ARR", "MIX", "FX", "BROWSE", "SET"};
    mainGradient({0.f, 31.f, 320.f, 14.f}, 0.f, 0xff191920, 0xff07070a);
    juce::Path active;
    const float left = float(tab * 320 / navigationTabs);
    const float right = float((tab + 1) * 320 / navigationTabs);
    active.startNewSubPath(left + 3.f, 32.f);
    active.lineTo(right - 1.f, 32.f);
    active.lineTo(right - 6.f, 44.f);
    active.lineTo(left + 2.f, 44.f);
    active.closeSubPath();
    g.setGradientFill(juce::ColourGradient(juce::Colour(0xff380b15), 0.f, 31.f,
                                         juce::Colour(0xffc91532), 0.f, 44.f, false));
    g.fillPath(active);
    g.setColour(juce::Colour(0xffff7582));
    g.drawLine(left + 4.f, 43.5f, right - 7.f, 43.5f, 1.f);
    for (int i = 0; i < navigationTabs; ++i) {
        const int x = i * 320 / navigationTabs;
        const float cx = float(x + 9), cy = 38.f;
        if (i) {
            g.setColour(juce::Colour(0xff34323b));
            g.drawVerticalLine(x, 34.f, 42.f);
        }
        g.setColour(i == tab ? mainWhite : juce::Colour(0xffc4cad6));
        if (i < 2) {
            for (int r = 0; r < 2; ++r)
                for (int c = 0; c < 2; ++c) {
                    const juce::Rectangle<float> square(cx - 4 + c * 4.3f, cy - 4 + r * 4.3f, 3.f, 3.f);
                    if (i == 0) g.fillRoundedRectangle(square, .6f);
                    else g.drawRoundedRectangle(square, .6f, .8f);
                }
        } else if (i == 2 || i == 3) {
            for (int j = -1; j <= 1; ++j) {
                const float px = cx + j * 3.1f;
                g.drawLine(px, cy - 4.f, px, cy + 4.f, .85f);
                g.fillRect(px - 1.1f, cy + j * 1.7f - 1.f, 2.2f, 2.f);
            }
        } else if (i == 4) {
            juce::Path cube;
            cube.startNewSubPath(cx, cy - 4);
            cube.lineTo(cx + 4, cy - 2); cube.lineTo(cx + 4, cy + 2);
            cube.lineTo(cx, cy + 4); cube.lineTo(cx - 4, cy + 2); cube.lineTo(cx - 4, cy - 2);
            cube.closeSubPath();
            cube.startNewSubPath(cx - 4, cy - 2); cube.lineTo(cx, cy);
            cube.lineTo(cx + 4, cy - 2); cube.startNewSubPath(cx, cy); cube.lineTo(cx, cy + 4);
            g.strokePath(cube, juce::PathStrokeType(.85f));
        } else if (i == 5) drawFolder(cx - 4.f, cy - 4.f);
        else {
            for (int j = 0; j < 8; ++j) {
                const float angle = float(j) * juce::MathConstants<float>::pi / 4.f;
                g.drawLine(cx + 3.f * std::cos(angle), cy + 3.f * std::sin(angle),
                           cx + 4.1f * std::cos(angle), cy + 4.1f * std::sin(angle), 1.1f);
            }
            g.drawEllipse(cx - 3.1f, cy - 3.1f, 6.2f, 6.2f, 1.f);
            g.drawEllipse(cx - 1.1f, cy - 1.1f, 2.2f, 2.2f, .8f);
        }
        text(i == 5 && opensampl_display::largeText ? "FILES" : pages[i],
             x + 15, 31, (i + 1) * 320 / navigationTabs - x - 15, 13,
             i == 5 ? 7.f : 8.f, i == tab ? mainWhite : juce::Colour(0xffc4cad6));
    }

}

void OpenSamplApp::drawPage(juce::Graphics& g, bool fromStudio) {
    // Draw from atomics before taking the UI lock. Save serialization can hold it.
    const int saving = projectSaveProgress.load(std::memory_order_acquire);
    if (!fromStudio && (saving >= 0 || saveRequested.load())) {
        drawProjectSaveProgress(g, std::max(5, saving));
        return;
    }
    std::lock_guard<std::recursive_mutex> automationGuard(insertAutomationMutex);
    if (!fromStudio) {
    if (smartKitController.active() && deviceDialog == DeviceDialog::None) { smartKitController.draw(g); return; }
    if (page.load() == 1 && editTab.load() == 2 && padLayersOpen && deviceDialog == DeviceDialog::None) {
        drawPadLayers(g);
        return;
    }
    if (page.load() == 5 && sampleMatchController.active() && deviceDialog == DeviceDialog::None) {
        sampleMatchController.draw(g);
        return;
    }
    if (page.load() == 5 && browserSearchController.active() && deviceDialog == DeviceDialog::None) {
        browserSearchController.draw(g);
        return;
    }
    if (page.load() == 5 && expansionBrowserOpen && deviceDialog == DeviceDialog::None) {
        drawExpansionBrowser(g);
        return;
    }
    if (timeCorrectPattern >= 0 && deviceDialog == DeviceDialog::None) { drawTimeCorrect(g); return; }
    if (clipEditor.active() && deviceDialog == DeviceDialog::None) { drawClipEditor(g); return; }
    if (settingsOpen || manualOpen) drawingTab = 6;
    if (deviceDialog != DeviceDialog::None) {
        drawDeviceDialog(g);
        return;
    }
    if (projectReplacementConfirm != ProjectReplacement::None) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {10.f, 47.f, 300.f, 150.f});
        g.setColour(opensampl_popup::ink);
        g.setFont(juce::Font(opensampl_display::type(17.f)));
        g.drawText("Project has unsaved changes", 15, 66, 290, 25, juce::Justification::centred);
        g.setColour(opensampl_popup::muted);
        g.setFont(juce::Font(opensampl_display::type(12.f)));
        g.drawFittedText(projectReplacementConfirm == ProjectReplacement::New ?
                         juce::String("Start a new project?") : projectLoadTarget.getFileName(),
                         20, 109, 280, 22, juce::Justification::centred, 1);
        g.setColour(opensampl_popup::accent);
        g.drawFittedText("B1 SAVE & CONTINUE", 17, 158, 114, 22, juce::Justification::centred, 1);
        g.setColour(opensampl_popup::ink);
        g.drawText("B2 DISCARD", 130, 158, 88, 22, juce::Justification::centred);
        g.drawText("B3 CANCEL", 220, 158, 84, 22, juce::Justification::centred);
        return;
    }
    std::shared_ptr<const Sample> normalizingSample;
    {
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        if (normalizeTarget) normalizingSample = normalizeTarget->sample;
    }
    if (normalizingSample) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {12.f, 48.f, 296.f, 146.f});
        g.setColour(opensampl_popup::ink);
        g.setFont(juce::Font(opensampl_display::type(20.f)));
        g.drawText("Normalize sample?", 20, 65, 280, 27, juce::Justification::centred);
        g.setColour(opensampl_popup::muted);
        g.setFont(juce::Font(opensampl_display::type(13.f)));
        g.drawFittedText(normalizingSample->name, 22, 100, 276, 20,
                         juce::Justification::centred, 1);
        g.setFont(juce::Font(opensampl_display::type(10.f)));
        g.drawFittedText("Whole sample  /  New WAV at -0.1 dBFS", 22, 121, 276, 18,
                         juce::Justification::centred, 1);
        g.setColour(opensampl_popup::accent);
        g.drawText("B1 NORMALIZE", 25, 157, 124, 24, juce::Justification::centred);
        g.setColour(opensampl_popup::ink);
        g.drawText("B3 CANCEL", 171, 157, 124, 24, juce::Justification::centred);
        return;
    }
    if (pendingArrangerPlacement) {
        const auto& incoming = *pendingArrangerPlacement;
        const int empty = emptyArrangerPlacementTrack(incoming.track);
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {12.f, 42.f, 296.f, 157.f});
        const auto label = [&](const juce::String& text, int x, int y, int width, float font, juce::Colour colour) {
            g.setColour(colour);
            g.setFont(juce::Font(opensampl_display::type(font)));
            g.drawFittedText(text, x, y, width, 23, juce::Justification::centred, 1);
        };
        label("Clip already in this region", 20, 62, 280, 18.f, opensampl_popup::ink);
        label("Replace only the overlap?", 20, 94, 280, 13.f, opensampl_popup::muted);
        label(empty >= 0 ? "Or place on empty track " + juce::String(empty + 1) :
                          juce::String("No empty MIDI-capable track"), 20, 120, 280, 12.f, opensampl_popup::muted);
        label("B1 CANCEL", 18, 164, 84, 11.f, opensampl_popup::ink);
        label("B2 EMPTY TRACK", 102, 164, 116, 11.f, empty >= 0 ? opensampl_popup::ink : opensampl_popup::border);
        label("B3 REPLACE", 219, 164, 84, 11.f, opensampl_popup::accent);
        return;
    }
    if (pianoPadPickerOpen.load() && page.load() == 2 && gridMode.load()) { drawPianoPadPicker(g); return; }
    if (gridEditPattern >= 0) { drawGridEditTool(g); return; }
    if (gridHumanizePattern >= 0) { drawGridHumanize(g); return; }
    if (mixerPresetsController.isOpen()) { mixerPresetsController.draw(g); return; }
    if (classicSongOpen.load() && page.load() == 7) { drawClassicSong(g); return; }
    if (generateController.active()) {
        generateController.draw(g);
        return;
    }
    if (manualOpen) {
        drawManual(g);
        return;
    }
    if (page.load() == 4 && projectNaming.load() && !projectNamePresetsOpen.load() && !projectNameClearConfirm.load()) {
        drawProjectNameEditor(g);
        return;
    }
    if (padMuteTargetsOpen) {
        drawPadMuteTargets(g);
        return;
    }
    if (flattenController.active()) { flattenController.draw(g); return; }
    if (sampleEditToolsOpen.load()) {
        drawSampleEditTools(g);
        return;
    }
    if (rollingCapture.stage() != RollingCaptureController::Stage::Closed) {
        rollingCapture.draw(g);
        return;
    }
    if (arrangerRoutingOpen && page.load() == 3 && arrangerMixerOpen.load()) {
        drawArrangerRouting(g);
        return;
    }
    if (drumIconPickerOpen && page.load() == 2) {
        drawDrumIconPicker(g);
        return;
    }
    if (arrangerAutomationCopy && page.load() == 7) { drawArrangerAutomationCopy(g); return; }
    if (sectionEditorOpen) { drawSectionEditor(g); return; }
    if (timingEditor != TimingEditor::Closed) {
        drawTimingMarkerEditor(g);
        return;
    }
    if (lyricsOpen && !arrangerRecordWarning.load()) {
        drawLyrics(g);
        return;
    }
    if (motherDuckyOpen) {
        drawMotherDucky(g);
        return;
    }
    if (settingsOpen) {
        drawSettings(g);
        return;
    }
    if (!fromStudio && page.load() == 3 && !arrangerMixerOpen.load() && !instrumentInsertsVisible()) {
        const auto instrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]);
        if (instrument) {
            drawingLayout = DisplayLayout::Main;
            drawingTab = mixerInserts.load() ? 4 : 3;
            drawInstrumentMixer(g, *instrument);
            return;
        }
    }
    if (instrumentPage.load()) {
        drawInstrument(g);
        return;
    }

    if (flexerOpen.load()) {
        const int w = g.getClipBounds().getWidth(), h = g.getClipBounds().getHeight();
        const juce::Colour purple(0xffc849f7), pale(0xfff5e4ff);
        g.fillAll(juce::Colour(0xff110b1a));
        // Compact one-line status leaves room for the Arranger's real FLEXER clips.
        g.setColour(pale);
        g.setFont(juce::Font(opensampl_display::type(10.f).withStyle("Bold")));
        const juce::String source = flexerSampleMode.load(std::memory_order_acquire) ?
            ("SAMPLE P" + juce::String(flexerScratchSourcePad + 1)) : "MASTER";
        const juce::String status = "FLEXER  " +
            juce::String::charToString(juce::juce_wchar('A' + flexerBank)) +
            "  |  " + source + (flexerPerformanceRecording ? "  |  REC" : "");
        const bool bypassed = flexerBypassed.load(std::memory_order_acquire);
        g.drawFittedText(status, 8, 3, w-16, 19, juce::Justification::centredLeft, 1);
        g.setColour(bypassed ? juce::Colour(0xffffcf7c) : purple);
        g.drawText(bypassed ? "BYPASSED" : "ACTIVE", w - 90, 3, 82, 19,
                   juce::Justification::centredRight);

        if (!flexerPatternEditor) {
            g.setColour(pale);
            g.drawText(flexerQuantize.load() ? "QUANT ON" : "QUANT OFF",
                       w/2 - 12, 3, 72, 19, juce::Justification::centred);
        }
        const std::array<juce::String, 6> controls = flexerPatternEditor
            ? std::array<juce::String, 6> {"B1 LANE", "B2 INIT", "B3 CLEAR", "K1 STEP", "K2 VALUE", "WHEEL STEP"}
            : std::array<juce::String, 6> {"B1 BACK", bypassed ? "B2 ENABLE" : "B2 BYPASS", "B3 SOURCE",
                                          "SLIDER AMT", "PUSH QUANT",
                                          "+/- CLIPS"};
        const std::array<const char*, 6> shortcuts = flexerPatternEditor
            ? std::array<const char*, 6> {"", "S+B2 CLOSE", "", "PAD AUDITION", "SLIDER AMT", ""}
            : std::array<const char*, 6> {"S+B1 DELETE", "S+B2 EDIT", "S+ERASE COPY", "PAD BANK", "SEQ REC", "K1-3 OFF"};
        g.setColour(juce::Colour(0xff2a1936));
        g.fillRect(0, 23, w, 23);
        g.setFont(juce::Font(opensampl_display::type(8.f)));
        for (size_t i = 0; i < controls.size(); ++i) {
            const int left = int(i) * w / int(controls.size());
            const int width = int(i + 1) * w / int(controls.size()) - left;
            g.setColour(pale);
            g.drawFittedText(controls[i], left, 24, width, 10, juce::Justification::centred, 1);
            g.setColour(purple);
            g.drawFittedText(shortcuts[i], left, 35, width, 10, juce::Justification::centred, 1);
        }
        if (flexerPatternEditor) {
            const int index = flexerBank * 16 + flexerLastTouchedPad;
            const auto& slot = flexerPatterns.slot(size_t(index));
            const int left = 12, right = w - 12;
            const float width = float(right - left);
            g.setColour(pale);
            g.setFont(juce::Font(opensampl_display::type(11.f).withStyle("Bold")));
            g.drawText("EDIT " + juce::String::charToString(juce::juce_wchar('A'+flexerBank)) +
                       juce::String(flexerLastTouchedPad+1) + "  STEP " + juce::String(flexerEditStep+1) +
                       "  " + (flexerEditLane == 0 ? "PLATTER" : "FADER"), left, 47, right-left, 17,
                       juce::Justification::centredLeft);
            for (int lane=0; lane<2; ++lane) {
                const float top = lane == 0 ? 76.f : 148.f;
                g.setColour(juce::Colour(0xff2a1936));
                g.fillRoundedRectangle(float(left), top, width, 61.f, 3.f);
                g.setColour(lane == 0 ? pale : purple);
                juce::Path curve;
                for (int step=0; step<16; ++step) {
                    const float value = lane == 0 ?
                        std::clamp(slot.platter[size_t(step)].load() / 2.2f, -1.f, 1.f) :
                        ((slot.fader.load() & (1u << unsigned(step))) ? 1.f : -1.f);
                    const float x = float(left+8) + float(step) * (width-16.f)/15.f;
                    const float y = top + 30.f - value * 25.f;
                    if (step == 0) curve.startNewSubPath(x,y);
                    else curve.lineTo(x,y);
                    if (step == flexerEditStep) {
                        g.fillEllipse(x-3.f,y-3.f,6.f,6.f);
                        if (lane == flexerEditLane)
                            g.drawEllipse(x-5.f,y-5.f,10.f,10.f,1.2f);
                    }
                }
                g.strokePath(curve,juce::PathStrokeType(1.7f));
            }
            return;
        }
        const int active = flexerPad.load();
        const int queued = flexerQueuedPad.load();
        const int gridTop = 50, gridBottom = h-55;
        // Reserve the left column for the live Flexer amount meter.
        const int amountLeft = 9, amountWidth = 27;
        const int gridLeft = 43;
        const int cellW = (w-gridLeft-9)/4, cellH = (gridBottom-gridTop)/4;
        const float wet = std::clamp(flexerWet.load(std::memory_order_acquire), 0.f, 1.f);
        const int meterTop = gridTop + 10, meterBottom = gridBottom - 10;
        const int meterHeight = std::max(1, meterBottom-meterTop);
        g.setColour(juce::Colour(0xff2a1936));
        g.fillRoundedRectangle(float(amountLeft),float(meterTop),float(amountWidth),
                               float(meterHeight),3.f);
        g.setColour(purple);
        g.drawRoundedRectangle(float(amountLeft)+.5f,float(meterTop)+.5f,
                               float(amountWidth)-1.f,float(meterHeight)-1.f,3.f,1.f);
        const float filled = wet*float(meterHeight-4);
        g.setColour(juce::Colour(0xffa32ad9));
        g.fillRoundedRectangle(float(amountLeft+3),float(meterBottom-2)-filled,
                               float(amountWidth-6),filled,2.f);
        g.setColour(pale);
        g.setFont(juce::Font(opensampl_display::type(8.f)));
        g.drawFittedText(juce::String(juce::roundToInt(wet*100.f))+"%",
                         amountLeft,meterTop-11,amountWidth,11,juce::Justification::centred,1);
        g.drawText("AMT",amountLeft,meterBottom+1,amountWidth,10,
                   juce::Justification::centred);

        for (int i=0;i<16;++i) {
            // MPC pad layout: pads 1-4 on bottom row, pads 13-16 on top.
            const int x=gridLeft+(i%4)*cellW, y=gridTop+(3-i/4)*cellH;
            const bool selected=flexerBank*16+i==active;
            const bool waiting=flexerBank*16+i==queued;
            g.setColour(selected ? juce::Colour(0xff54216c) : juce::Colour(0xff24152d));
            g.fillRoundedRectangle(float(x),float(y),float(cellW-3),float(cellH-3),3.f);
            g.setColour(waiting ? juce::Colour(0xffffcf7c) : (selected ? pale : purple));
            g.drawRoundedRectangle(float(x)+.5f,float(y)+.5f,float(cellW-4),float(cellH-4),3.f,1.f);
            // Both mini-curves are generated from the exact same data as DSP.
            // Dashed white = platter velocity; solid purple = fader amplitude.
            const float curveLeft=float(x+5), curveRight=float(x+cellW-9);
            const float curveTop=float(y+6), curveHeight=float(std::max(8,cellH-26));
            const float curveWidth=curveRight-curveLeft;
            juce::Path faderCurve, platterCurve;
            constexpr int previewSamples=65;
            for (int sample=0; sample<previewSamples; ++sample) {
                const float pos=16.f*float(sample)/float(previewSamples-1);
                const float px=curveLeft+curveWidth*float(sample)/float(previewSamples-1);
                const float faderY=curveTop+curveHeight*(1.f-flexerPatterns.faderAt(flexerBank*16+i,pos));
                const float platterY=curveTop+curveHeight*(0.5f-0.21f*flexerPatterns.platterAt(flexerBank*16+i,pos));
                if (sample==0) {
                    faderCurve.startNewSubPath(px,faderY);
                    platterCurve.startNewSubPath(px,platterY);
                } else {
                    faderCurve.lineTo(px,faderY);
                    platterCurve.lineTo(px,platterY);
                }
            }
            g.setColour(purple);
            g.strokePath(faderCurve,juce::PathStrokeType(1.5f));
            g.setColour(pale);
            const float dashPattern[]={3.f,2.f};
            juce::Path dashedPlatter;
            juce::PathStrokeType(1.1f).createDashedStroke(dashedPlatter,platterCurve,
                dashPattern,2);
            g.fillPath(dashedPlatter);
            g.setColour(pale);
            g.setFont(juce::Font(opensampl_display::type(8.f)));
            static constexpr const char* names[16] = {"BABY", "CHIRP", "1-CLICK", "2-CLICK", "TRANS", "CRAB", "TEAR", "MILITARY", "STAB", "SCRIBBLE", "REV CHIRP", "FLARE", "SWING", "TRIPLET", "BATTLE", "FREESTYLE"};
            g.drawText(juce::String(i+1)+" "+(flexerPatterns.slot(size_t(flexerBank*16+i)).populated.load() ? (flexerBank < 4 ? juce::String(names[i]) : juce::String("USER")) : juce::String("EMPTY")),x+3,y+cellH-16,
                cellW-9,12,juce::Justification::centred,true);
        }
        if (flexerCopySource != -1) {
            opensampl_popup::card(g, {float(w / 2 - 139), float(h / 2 - 39), 278.f, 78.f});
            g.setColour(opensampl_popup::ink);
            g.setFont(juce::Font(opensampl_display::type(12.f).withStyle("Bold")));
            const juce::String message = flexerCopySource == -2 ?
                "COPY PATTERN - TAP DESTINATION PAD" :
                "COPY TO " + juce::String::charToString(juce::juce_wchar('A' + flexerCopyDestination/16)) +
                    juce::String(flexerCopyDestination%16+1) + "? OVERWRITE?";
            g.drawFittedText(message,w/2-132,h/2-31,264,28,juce::Justification::centred,2);
            g.setFont(juce::Font(opensampl_display::type(10.f)));
            g.drawText(flexerCopySource == -2 ? "PAD BANK: CHANGE BANK   B3: CANCEL" :
                "B1: YES                         B3: NO",w/2-132,h/2+5,264,17,juce::Justification::centred);
        }
        // Mini Arranger: render the same FLEXER takes as the dedicated Arranger
        // lane, using absolute transport ticks. No duplicate clip state.
        const int timelineTop = h - 50;
        const int timelineBottom = h - 8;
        const int timelineLeft = 43, timelineRight = w - 9;
        const int timelineWidth = std::max(1, timelineRight - timelineLeft);
        const int64_t nowTick = midiAbsoluteTick.load(std::memory_order_acquire);
        const int64_t ticksPerBar = projectBarTicks();
        constexpr int64_t visibleBars = 4;
        int64_t startTick = (std::max<int64_t>(0, nowTick) / ticksPerBar) * ticksPerBar;
        if (flexerSelectedTake >= 0 && flexerSelectedTake < int(flexerTakes.size())) {
            const auto& selected = flexerTakes[size_t(flexerSelectedTake)];
            if (selected.end <= startTick || selected.start >= startTick + visibleBars * ticksPerBar)
                startTick = (selected.start / ticksPerBar) * ticksPerBar;
        }
        const int64_t endTick = startTick + visibleBars * ticksPerBar;
        g.setColour(juce::Colour(0xff24122f));
        g.fillRoundedRectangle(float(timelineLeft), float(timelineTop),
                               float(timelineWidth), float(timelineBottom-timelineTop), 2.f);
        g.setColour(pale);
        g.setFont(juce::Font(opensampl_display::type(8.f).withStyle("Bold")));
        g.drawText("CLIPS", 8, timelineTop+11, 33, 12, juce::Justification::centredLeft);
        for (int bar=0; bar<=int(visibleBars); ++bar) {
            const float x = float(timelineLeft) + float(bar)*float(timelineWidth)/float(visibleBars);
            g.setColour(juce::Colour(0xff624475));
            g.drawVerticalLine(juce::roundToInt(x), float(timelineTop+12), float(timelineBottom));
            if (bar < int(visibleBars)) {
                g.setColour(juce::Colour(0xffcbb3da));
                g.setFont(juce::Font(opensampl_display::type(7.f)));
                g.drawText(juce::String(startTick/ticksPerBar+bar+1),
                           juce::roundToInt(x)+2, timelineTop+1, 26, 10,
                           juce::Justification::centredLeft);
            }
        }
        for (size_t i=0; i<flexerTakes.size(); ++i) {
            const auto& take = flexerTakes[i];
            if (take.end <= startTick || take.start >= endTick) continue;
            const float x0 = float(timelineLeft) +
                float(std::max(take.start,startTick)-startTick)*float(timelineWidth)/float(endTick-startTick);
            const float x1 = float(timelineLeft) +
                float(std::min(take.end,endTick)-startTick)*float(timelineWidth)/float(endTick-startTick);
            const bool selected = int(i) == flexerSelectedTake;
            const float y = float(timelineTop + 15 + int(i%2)*11);
            const float clipWidth = std::max(2.f,x1-x0);
            g.setColour(selected ? juce::Colour(0xff7535b0) : juce::Colour(0xff4c206d));
            g.fillRoundedRectangle(x0,y,clipWidth,9.f,1.f);
            g.setColour(selected ? juce::Colour(0xff65efff) : purple);
            g.drawRoundedRectangle(x0,y,clipWidth,9.f,1.f,1.f);
        }
        if (playing.load(std::memory_order_acquire) && nowTick >= startTick && nowTick < endTick) {
            const float x = float(timelineLeft) +
                float(nowTick-startTick)*float(timelineWidth)/float(endTick-startTick);
            g.setColour(juce::Colour(0xffffd37e));
            g.drawVerticalLine(juce::roundToInt(x),float(timelineTop),float(timelineBottom));
        }
        if (flexerClipDeleteConfirm) {
            opensampl_popup::card(g, {float(w / 2 - 125), float(h / 2 - 28), 250.f, 58.f});
            g.setColour(opensampl_popup::ink);
            g.setFont(juce::Font(opensampl_display::type(11.f).withStyle("Bold")));
            g.drawText("DELETE SELECTED FLEXER CLIP?",w/2-120,h/2-22,240,19,
                       juce::Justification::centred);
            g.setFont(juce::Font(opensampl_display::type(9.f)));
            g.drawText("B1: DELETE       B2/B3: CANCEL",w/2-120,h/2+2,240,17,
                       juce::Justification::centred);
        }
        return;
    }

    if (page.load() == 7 && automationEditorOpen) {
        const auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
        if (clip != insertAutomationClips.end()) {
            const float width = float(g.getClipBounds().getWidth());
            const float height = float(g.getClipBounds().getHeight());
            g.fillAll(juce::Colour(0xff101723));
            g.setColour(juce::Colours::white);
            g.setFont(juce::Font(opensampl_display::type(13.0f).withStyle("Bold")));
            g.drawText(automationEditorReplaceRecording ? "AUTOMATION EDITOR  [REPLACE REC]" :
                       "AUTOMATION EDITOR",8,2,int(width)-16,20,juce::Justification::centredLeft);
            g.setFont(juce::Font(opensampl_display::type(10.0f)));
            g.setColour(juce::Colour(0xffc5a4ff));
            const auto owner = clip->channel == 32 ? juce::String("IN") :
                clip->channel == 33 ? juce::String("MSTR") : "TRACK " + juce::String(int(clip->channel) + 1);
            g.drawText(clip->slot == mixerAutomationSlot ? owner + "  MIXER" :
                       owner + "  FX " + juce::String(int(clip->slot)+1) +
                       "  PARAM " + juce::String(int(clip->parameter)+1),
                       8,23,int(width)-16,15,juce::Justification::centredLeft);
            // Resolve the same legacy-to-canonical FX and parameter metadata used
            // by the Arranger Mixer; never guess labels from numeric IDs.
            const int channel = int(clip->channel);
            const int slot = std::clamp(int(clip->slot), 0, inputSlotCount - 1);
            const int fxType = opensampl_fx::normalizeArrangerEffect(channel == 32 ? arrangerInputFxType[size_t(slot)].load() :
                arrangerChannelFxType[routing::fxIndex(channel)][size_t(slot)].load());
            const int param = int(clip->parameter);
            const juce::String effectLabel = opensampl_fx::arrangerEffectName(fxType);
            const juce::String parameterLabel = param >= 0 && param < opensampl_fx::arrangerParameterCount(fxType)
                ? juce::String(opensampl_fx::arrangerAutomationParameterName(fxType, param))
                : juce::String("Unknown parameter");
            g.setColour(juce::Colour(0xffe5e9f4));
            g.setFont(juce::Font(opensampl_display::type(11.0f)));
            static constexpr const char* mixerLabels[] = {"Volume", "Pan", "Mute", "Solo"};
            g.drawFittedText(clip->slot == mixerAutomationSlot ? juce::String(mixerLabels[clip->parameter]) :
                effectLabel + "  -  " + parameterLabel, 8, 37,
                int(width)-16, 16, juce::Justification::centredLeft, 1);
            const float x0=27.f, y0=60.f, w=std::max(20.f,width-38.f), h=std::max(30.f,height-99.f);
            g.setColour(juce::Colour(0xff1c2637)); g.fillRect(x0,y0,w,h);
            for (int i=0;i<=4;++i) {
                g.setColour(juce::Colour(0xff384354));
                g.drawHorizontalLine(int(y0+h*i/4),x0,x0+w);
                g.drawVerticalLine(int(x0+w*i/4),y0,y0+h);
            }
            std::vector<const InsertAutomationPoint*> points;
            for (const auto& p : insertAutomationPoints)
                if (p.channel == clip->channel && p.slot == clip->slot &&
                    p.parameter == clip->parameter && p.tick >= clip->start && p.tick < clip->end)
                    points.push_back(&p);
            std::sort(points.begin(),points.end(),[](auto* a,auto* b){return a->tick<b->tick;});
            const int64_t span=std::max<int64_t>(1,clip->end-clip->start);
            const int64_t selected=selectedAutomationPointTick >= 0 ? selectedAutomationPointTick : clip->start;
            const int64_t transportTick=midiAbsoluteTick.load(std::memory_order_acquire);
            const bool transportPlaying=playing.load(std::memory_order_acquire);
            const int64_t visible=std::max<int64_t>(1,span >> automationEditorZoom);
            // Follow playback only when the playhead leaves the currently visible range.
            // Keep the manually selected point unchanged so fine edits remain possible.
            const int64_t viewFocus=transportPlaying && transportTick >= clip->start &&
                transportTick < clip->end ? transportTick : selected;
            const int64_t viewStart=std::clamp<int64_t>(viewFocus-visible/2,clip->start,
                std::max(clip->start,clip->end-visible));
            const auto pointX=[&](int64_t tick){return x0+w*float(tick-viewStart)/float(visible);};
            // Top timeline ruler and song playhead are independent of point selection.
            const float rulerY=y0-8.f;
            g.setColour(juce::Colour(0xff788ba6));
            g.drawHorizontalLine(int(rulerY),x0,x0+w);
            for (int i=0;i<=4;++i) {
                const float rulerX=x0+w*float(i)/4.f;
                g.drawVerticalLine(int(rulerX),rulerY-3.f,rulerY+2.f);
            }
            if (transportTick >= viewStart && transportTick <= viewStart+visible) {
                const float px=pointX(transportTick);
                g.setColour(juce::Colour(0xffffbd55));
                g.drawVerticalLine(int(px),rulerY-4.f,y0+h);
                juce::Path marker;
                marker.addTriangle(px-4.f,rulerY-5.f,px+4.f,rulerY-5.f,px,rulerY+1.f);
                g.fillPath(marker);
            }
            juce::Path curve;
            bool first=true;
            for (const auto* p : points) {
                if (p->tick < viewStart || p->tick > viewStart+visible) continue;
                const float x=pointX(p->tick), y=y0+h*(1.f-p->value);
                if (first) {curve.startNewSubPath(x,y);first=false;} else curve.lineTo(x,y);
            }
            g.setColour(juce::Colour(0xffb78cff));g.strokePath(curve,juce::PathStrokeType(2.f));
            // Active playback point = latest recorded point at or before the playhead.
            // This is distinct from the white, manually selected editing point.
            const InsertAutomationPoint* activePlaybackPoint=nullptr;
            if (transportPlaying && transportTick >= clip->start && transportTick < clip->end) {
                for (const auto* p : points) {
                    if (p->tick <= transportTick) {
                        activePlaybackPoint = p;
                    } else {
                        break;
                    }
                }
            }
            for (const auto* p : points) {
                if (p->tick < viewStart || p->tick > viewStart+visible) continue;
                const float x=pointX(p->tick),y=y0+h*(1.f-p->value);
                const bool focused=p->tick==selectedAutomationPointTick;
                g.setColour(focused ? juce::Colours::white : juce::Colour(0xffb78cff));
                g.fillEllipse(x-(focused?4.f:2.f),y-(focused?4.f:2.f),focused?8.f:4.f,focused?8.f:4.f);
                if (p == activePlaybackPoint) {
                    g.setColour(juce::Colour(0xffffbd55));
                    g.drawEllipse(x-6.f,y-6.f,12.f,12.f,1.5f);
                }
                if (focused) {
                    g.setColour(juce::Colour(0xfff5e5ff));
                    g.drawText(juce::String(p->value*100.f,2)+"%  T:"+juce::String(p->tick-clip->start),
                        7,int(height)-37,int(width)-14,14,juce::Justification::centredLeft);
                }
            }
            g.setColour(juce::Colour(0xffc8c8d2));g.setFont(juce::Font(opensampl_display::type(9.f)));
            g.drawText("PLAY/STOP TRANSPORT  B1 EXIT  WHEEL POINT",7,int(height)-21,int(width)-14,11,
                juce::Justification::centredLeft);
            g.drawText("SLIDER VALUE  SHIFT+SLIDER FINE  SHIFT+B3 DEL",7,int(height)-10,int(width)-14,10,
                juce::Justification::centredLeft);
            return;
        }
    }
    }
    // Shared compressor graph renderer. Both mixer pages use this exact drawing
    // implementation; channel-specific metering remains separate.
    auto drawCompressorGraph = [&](float x0, float y0, float w, float h,
                                   float threshold, float ratio, float knee,
                                   float makeup, juce::Colour theme) {
        g.setColour(juce::Colour(0xff0a1b29));
        g.fillRoundedRectangle(x0, y0, w, h, 5.0f);
        for (int i = 0; i <= 4; ++i) {
            g.setColour(juce::Colour(0xff2c4758));
            g.drawHorizontalLine(int(y0 + i*h/4), x0, x0+w);
            g.drawVerticalLine(int(x0 + i*w/4), y0, y0+h);
        }
        auto transfer = [&](float input) {
            const float over = input - threshold;
            float gr = 0.0f;
            if (knee > 0.01f && over > -knee*.5f && over < knee*.5f)
                gr = (1.0f/ratio-1.0f)*(over+knee*.5f)*(over+knee*.5f)/(2.0f*knee);
            else if (over > 0.0f)
                gr = (1.0f/ratio-1.0f)*over;
            return input + gr + makeup;
        };
        juce::Path unity, curve;
        unity.startNewSubPath(x0, y0+h);
        unity.lineTo(x0+w, y0);
        for (int i = 0; i <= 100; ++i) {
            const float input = -60.0f + float(i)*.6f;
            const float x = x0 + w*float(i)/100.0f;
            const float y = y0 + h*(1.0f-std::clamp((transfer(input)+60.0f)/60.0f,0.0f,1.0f));
            if (i == 0) curve.startNewSubPath(x,y);
            else curve.lineTo(x,y);
        }
        g.setColour(juce::Colour(0xff4b6879));
        g.strokePath(unity,juce::PathStrokeType(1.0f));
        g.setColour(theme);
        g.strokePath(curve,juce::PathStrokeType(2.0f));
    };

    // Shared compressor metering renderer.  The original Pad Mixer styling is
    // kept here so future arranger telemetry can use the identical visual path.
    auto drawCompressorMeters = [&](float mx, float y, float mh,
                                    float inDb, float outDb, float gr,
                                    juce::Colour labelColour) {
        constexpr float mw = 24.0f;
        auto drawLevel = [&](float x, float db, juce::Colour colour) {
            g.setColour(juce::Colour(0xff142938));
            g.fillRoundedRectangle(x, y, mw, mh, 3.0f);
            const float level = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
            g.setColour(colour);
            g.fillRoundedRectangle(x + 3.0f, y + mh * (1.0f - level),
                                   mw - 6.0f, mh * level, 2.0f);
        };
        drawLevel(mx, inDb, juce::Colour(0xff66c2ff));
        drawLevel(mx + 33.0f, outDb, juce::Colour(0xff66e3a3));
        g.setColour(juce::Colour(0xff142938));
        g.fillRoundedRectangle(mx + 66.0f, y, mw, mh, 3.0f);
        const float grLevel = std::clamp(gr / 24.0f, 0.0f, 1.0f);
        g.setColour(juce::Colour(0xffffb668));
        g.fillRoundedRectangle(mx + 69.0f, y, mw - 6.0f, mh * grLevel, 2.0f);
        auto meterLabel = [&](const char* label, float x) {
            g.setColour(labelColour);
            g.setFont(juce::Font(opensampl_display::type(font, 8.0f, 10.f)));
            g.drawText(label, int(x), int(y + mh + 2.0f), int(mw), 10,
                       juce::Justification::centred, true);
        };
        meterLabel("IN", mx);
        meterLabel("OUT", mx + 33.0f);
        meterLabel("GR", mx + 66.0f);
    };

    const auto files = std::atomic_load(&browserFiles);
    if (!font) font = load_typeface();
    const int pg = fromStudio ? studioPage() : std::clamp(page.load(), 0, 9);
    const auto studioArrangement = fromStudio && studioConnected.load() ? std::atomic_load(&studioClips) : nullptr;
    const auto studioNoteData = fromStudio && studioConnected.load() ? std::atomic_load(&studioNotes) : nullptr;
    const auto studioId = fromStudio ? studioSelection.load() : 0;
    drawingLayout = pg == 0 ? DisplayLayout::Main : DisplayLayout::Page;
    if (!fromStudio && pg == 3 && (arrangerMixerOpen.load() ? arrangerInputInsertsOpen.load() : mixerInserts.load()))
        drawingTab = 4;
    if (!fromStudio && knobFxOpen.load()) drawingTab = 4;
    const bool showManualChop = !fromStudio && pg == 1 && editTab.load() == 1 && manualChopMode.load();
    const int pad = std::clamp(showManualChop ? manualChopSource.load() : selectedPad.load(), 0, 127);
    const int bank = std::clamp(activeBank.load(), 0, 7);
    static const char* titles[] = {"MAIN", "SAMPLE EDIT", "", "MIXER", "PROJECTS", "BROWSER", "SAMPLER", "ARRANGER", "PAD FX", "16 LEVELS"};
    const auto bg = juce::Colour(0xff101216), panel = juce::Colour(0xff22262d);
    const auto line = juce::Colour(0xff8b3037), fg = juce::Colour(0xfff0f0eb);
    const auto dim = juce::Colour(opensampl_display::largeText ? 0xffc4cad3 : 0xffa3a9b0);
    const auto accent = opensampl_display::largeText ? opensampl_popup::accent : opensampl_popup::red;
    const auto blue = juce::Colour(0xff5db7d8);
    auto text = [&](const juce::String& value, int x, int y, int w, int h, float size, juce::Colour colour, juce::Justification align = juce::Justification::centredLeft) {
        g.setColour(colour);
        g.setFont(juce::Font(opensampl_display::type(font, size, float(h))));
        if (opensampl_display::largeText)
            g.drawFittedText(value, x, y, w, h, align, 1, .83f);
        else
            g.drawText(value, x, y, w, h, align, true);
    };
    auto box = [&](int x, int y, int w, int h, juce::Colour fill, bool selected = false) {
        g.setColour(fill); g.fillRoundedRectangle(float(x), float(y), float(w), float(h), 3.0f);
        g.setColour(selected ? accent : line); g.drawRoundedRectangle(float(x)+0.5f, float(y)+0.5f, float(w)-1.0f, float(h)-1.0f, 3.0f, 1.0f);
    };
    const auto browserList = [&](const std::vector<juce::File>& entries, int selectedIndex,
                                 const juce::String& location, const char* emptyText, const auto& label) {
        const int visible = pg == 5 ? soundBrowserVisibleRows : browserVisibleRows;
        box(9, browserPanelTop, 302, pg == 5 ? 169 : 143, panel);
        const int count = int(entries.size());
        const int chosen = count ? std::clamp(selectedIndex,0,count-1) : 0;
        // Folder glyph in the breadcrumb, with a compact position indicator.
        g.setColour(juce::Colour(0xffe9bb65));
        g.fillRoundedRectangle(17.0f,float(browserPanelTop + 9),12.0f,9.0f,1.5f);
        g.fillRect(18,browserPanelTop + 7,6,3);
        text(location,35,browserPanelTop + 5,205,18,11,fg);
        text(juce::String(count ? chosen+1 : 0)+"/"+juce::String(count),244,browserPanelTop + 5,56,18,10,dim,juce::Justification::centredRight);
        g.setColour(line); g.fillRect(17,browserRowsTop - 3,285,1);
        const int first = std::clamp(chosen-visible/2,0,std::max(0,count-visible));
        for (int row=0;row<visible && first+row<count;++row) {
            const int index=first+row;
            const auto& file=entries[size_t(index)];
            const bool selected=index==chosen;
            const int y=browserRowsTop + row * browserRowHeight;
            if(selected) {
                g.setColour(juce::Colour(0xff374956));
                g.fillRoundedRectangle(15.0f,float(y),288.0f,22.0f,2.0f);
                g.setColour(blue); g.fillRect(15,y,3,22);
            }
            const bool folder=file.isDirectory();
            if(folder) {
                g.setColour(juce::Colour(0xffe9bb65));
                g.fillRoundedRectangle(23.0f,float(y+7),16.0f,11.0f,2.0f);
                g.fillRect(25,y+5,8,4);
            } else {
                g.setColour(juce::Colour(0xff89c9dc));
                g.fillRoundedRectangle(25.0f,float(y+4),12.0f,15.0f,1.0f);
                g.setColour(panel);
                g.drawLine(28.0f,float(y+11),34.0f,float(y+11),1.0f);
                g.drawLine(28.0f,float(y+14),33.0f,float(y+14),1.0f);
            }
            juce::String name = label(file);
            // Long filenames move horizontally instead of being truncated.
            // Character-based marquee avoids allocations of image buffers.
            constexpr int maxChars=30;
            if(name.length()>maxChars && selected) {
                const juce::String cycle=name+"     ";
                const int offset=int((juce::Time::getMillisecondCounter()/240u)%unsigned(cycle.length()));
                name=(cycle+cycle).substring(offset,offset+maxChars);
            }
            text(name,46,y+2,247,18,11,selected?fg:dim);
        }
        if(!count) text(emptyText,22,browserRowsTop + 22,265,20,12,dim);
        if(count>visible) {
            const float railHeight = float(visible * browserRowHeight - 2);
            const float railTop = float(browserRowsTop + 1);
            g.setColour(juce::Colour(0xff333b44));
            g.fillRoundedRectangle(305.f, railTop, 3.f, railHeight, 1.f);
            g.setColour(blue);
            g.fillRoundedRectangle(305.f, railTop + float(chosen) * (railHeight - 22.f) / float(count - 1),
                                   3.f, 22.f, 1.f);
        }
    };

    auto meter = [&](int x, int y, int w, float value, juce::Colour colour) {
        value = std::clamp(value, 0.0f, 1.0f);
        g.setColour(line); g.fillRect(x,y,w,5);
        g.setColour(colour); g.fillRect(x,y,int(float(w)*value),5);
    };
    const bool referenceTheme = pg == 0 || pg == 7;
    const auto mainRed = juce::Colour(0xffff203b);
    const auto mainWhite = juce::Colour(0xfffafbff);
    const auto mainGradient = [&](juce::Rectangle<float> rect, float radius, uint32_t top, uint32_t bottom) {
        g.setGradientFill(juce::ColourGradient(juce::Colour(top), rect.getX(), rect.getY(),
                                             juce::Colour(bottom), rect.getX(), rect.getBottom(), false));
        g.fillRoundedRectangle(rect, radius);
    };
    const auto mainFolder = [&](float x, float y, float scale) {
        juce::Path folder;
        folder.startNewSubPath(x, y + 9 * scale);
        folder.lineTo(x, y + 2 * scale);
        folder.quadraticTo(x, y, x + 2 * scale, y);
        folder.lineTo(x + 6 * scale, y);
        folder.lineTo(x + 9 * scale, y + 3 * scale);
        folder.lineTo(x + 14 * scale, y + 3 * scale);
        folder.quadraticTo(x + 17 * scale, y + 3 * scale, x + 17 * scale, y + 6 * scale);
        folder.lineTo(x + 17 * scale, y + 12 * scale);
        folder.quadraticTo(x + 17 * scale, y + 14 * scale, x + 15 * scale, y + 14 * scale);
        folder.lineTo(x + 2 * scale, y + 14 * scale);
        folder.quadraticTo(x, y + 14 * scale, x, y + 12 * scale);
        folder.lineTo(x, y + 9 * scale);
        folder.quadraticTo(x + 1 * scale, y + 5 * scale, x + 4 * scale, y + 5 * scale);
        folder.lineTo(x + 17 * scale, y + 5 * scale);
        g.strokePath(folder, juce::PathStrokeType(std::max(.85f, 1.25f * scale), juce::PathStrokeType::curved));
    };
    g.fillAll(referenceTheme ? juce::Colour(0xff030305) : bg);
    if (arrangerRecordWarning.load(std::memory_order_acquire)) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {12.f, 48.f, 296.f, 176.f});
        text("HEADPHONES RECOMMENDED", 20, 66, 280, 30, 15, accent, juce::Justification::centred);
        const auto error = arrangerRecordError.load();
        text(error ? error : "USE HEADPHONES TO AVOID FEEDBACK", 18, 113, 284, 24, 11,
             error ? accent : fg, juce::Justification::centred);
        text(countInEnabled.load() ? "4-CLICK COUNT-IN" : "READY TO RECORD",
             20, 141, 280, 17, 10, fg, juce::Justification::centred);
        text("B1 LYRICS", 20, 171, 93, 24, 12, fg, juce::Justification::centred);
        text("B2 CANCEL", 113, 171, 94, 24, 12, fg, juce::Justification::centred);
        text("B3 RECORD", 207, 171, 93, 24, 12, accent, juce::Justification::centred);
        return;
    }
    if (referenceTheme) {
        mainGradient({0.f, 0.f, 320.f, 29.f}, 5.f, 0xff191219, 0xff030305);
        g.setColour(juce::Colour(0xff39282e));
        g.drawVerticalLine(111, 6.f, 23.f);
        g.drawVerticalLine(190, 6.f, 23.f);
    } else {
        g.setColour(juce::Colour(0xff1d2228)); g.fillRect(0,0,320,28);
    }
    g.setColour(accent); g.fillRect(0,27,320,2);
    // MAIN: edge-to-edge transport progress strip directly below the logo header.
    // Never place notifications or context text on this 320-pixel-wide strip.
    // A 1-bar sequence spans 16 steps; longer sequences use their full length.
    auto drawEq6Editor = [&](const auto& parameters, int selected, juce::Colour theme, bool sampleEdit = false) {
        const int type = 15;
        const auto& analyzerAudio = sampleEdit ? sampleEqAnalyzerAudio : eqAnalyzerAudio;
        const auto& analyzerWrite = sampleEdit ? sampleEqAnalyzerWrite : eqAnalyzerWrite;
        auto& analyzerDisplay = sampleEdit ? sampleEqAnalyzerDisplay : eqAnalyzerDisplay;
                    // Log-frequency response, six draggable-in-spirit encoder-selected nodes.
                    const float x0=24.0f, xw=270.0f, y0=85.0f, yh=91.0f;
                    g.setColour(juce::Colour(0xff101e2a));
                    g.fillRoundedRectangle(x0,y0,xw,yh,5.0f);
                    // Actual post-insert spectrum, calculated on the display
                    // thread. The audio callback only writes a 2048-sample ring.
                    // Hann-windowed radix-2 FFT; 48 kHz gives ~23 Hz/bin.
                    constexpr unsigned N = eqAnalyzerSize;
                    std::array<float,N> re {}, im {};
                    const unsigned end = analyzerWrite.load(std::memory_order_acquire);
                    if (end >= N) {
                        for (unsigned i=0;i<N;++i) {
                            const float sample=analyzerAudio[(end-N+i)&(N-1)].load(std::memory_order_relaxed);
                            const float window=0.5f-0.5f*std::cos(6.28318530718f*float(i)/float(N-1));
                            re[i]=sample*window;
                        }
                        for (unsigned i=1,j=0;i<N;++i) {
                            unsigned bit=N>>1;
                            for (;j&bit;bit>>=1) j^=bit;
                            j^=bit;
                            if (i<j) { std::swap(re[i],re[j]); std::swap(im[i],im[j]); }
                        }
                        for (unsigned len=2;len<=N;len<<=1) {
                            const float angle=-6.28318530718f/float(len);
                            const float wr=std::cos(angle), wi=std::sin(angle);
                            for (unsigned i=0;i<N;i+=len) {
                                float cr=1.0f, ci=0.0f;
                                for (unsigned j=0;j<len/2;++j) {
                                    const unsigned a=i+j,b=a+len/2;
                                    const float tr=cr*re[b]-ci*im[b],ti=cr*im[b]+ci*re[b];
                                    re[b]=re[a]-tr; im[b]=im[a]-ti;
                                    re[a]+=tr; im[a]+=ti;
                                    const float nr=cr*wr-ci*wi;
                                    ci=cr*wi+ci*wr; cr=nr;
                                }
                            }
                        }
                        for (size_t i=0;i<analyzerDisplay.size();++i) {
                            const float hz=30.0f*std::pow(600.0f,float(i)/float(analyzerDisplay.size()-1));
                            const float bin=hz*float(N)/float(audio_rate);
                            const int center=std::clamp(int(std::round(bin)),1,int(N/2)-2);
                            float magnitude=0.0f;
                            for (int j=std::max(1,center-1);j<=std::min(int(N/2)-1,center+1);++j)
                                magnitude=std::max(magnitude,std::hypot(re[size_t(j)],im[size_t(j)])*4.0f/float(N));
                            const float db=20.0f*std::log10(std::max(0.00001f,magnitude));
                            const float normalized=std::clamp((db+78.0f)/78.0f,0.0f,1.0f);
                            float& shown=analyzerDisplay[i];
                            shown=normalized>shown ? normalized*0.55f+shown*0.45f : normalized*0.16f+shown*0.84f;
                        }
                    }
                    if (sampleEdit && end < N)
                        for (auto& level : analyzerDisplay) level *= .6f;
                    juce::Path spectrum;
                    spectrum.startNewSubPath(x0,y0+yh);
                    for (size_t i=0;i<analyzerDisplay.size();++i) {
                        const float x=x0+xw*float(i)/float(analyzerDisplay.size()-1);
                        const float y=y0+yh*(1.0f-analyzerDisplay[i]*0.90f);
                        spectrum.lineTo(x,y);
                    }
                    spectrum.lineTo(x0+xw,y0+yh);
                    spectrum.closeSubPath();
                    g.setColour(juce::Colour(0xff50b9ec).withAlpha(0.28f));
                    g.fillPath(spectrum);
                    g.setColour(juce::Colour(0xff73cfee).withAlpha(0.72f));
                    g.strokePath(spectrum,juce::PathStrokeType(0.8f));
                    for (int i=0;i<=6;++i) {
                        const float y=y0+float(i)*yh/6.0f;
                        g.setColour(juce::Colour(0xff37525b).withAlpha(i==3?0.9f:0.35f));
                        g.drawHorizontalLine(int(y),x0,x0+xw);
                    }
                    for (int i=0;i<=6;++i) {
                        const float x=x0+float(i)*xw/6.0f;
                        g.setColour(juce::Colour(0xff37525b).withAlpha(0.35f));
                        g.drawVerticalLine(int(x),y0,y0+yh);
                    }
                    const juce::Colour bandColors[]={juce::Colour(0xffffb85c),juce::Colour(0xffffd46c),juce::Colour(0xff8ee985),juce::Colour(0xff55d9c5),juce::Colour(0xff6eafff),juce::Colour(0xffd69aff)};
                    juce::Path curve;
                    for (int px=0;px<=270;px+=2) {
                        const float hz=30.0f*std::pow(600.0f,float(px)/xw);
                        float response=0.0f;
                        for (int b=0;b<6;++b) {
                            const auto& pars=parameters;
                            const float f=eq6Frequency(pars[size_t(b*3)].load());
                            const float gain=eq6Gain(pars[size_t(b*3+1)].load());
                            const float q=eq6Q(pars[size_t(b*3+2)].load());
                            const float distance=std::log2(hz/f)*q;
                            const int shape=(b==0 || b==5) ? std::clamp(int(pars[size_t(b==0?18:19)].load()*3.0f),0,2) : 0;
                            if (shape==1) {
                                const float slope=std::clamp(distance*2.0f,-40.0f,40.0f);
                                response+=gain*(b==0 ? 1.0f/(1.0f+std::exp(slope)) : 1.0f/(1.0f+std::exp(-slope)));
                            } else if (shape==2) {
                                const float ratio=hz/f;
                                const float q2=std::max(0.1f,q);
                                const float magnitude=(b==0 ? ratio*ratio : 1.0f)/std::sqrt(std::pow(1.0f-ratio*ratio,2.0f)+ratio*ratio/(q2*q2));
                                response+=20.0f*std::log10(std::max(0.00001f,magnitude));
                            } else response+=gain/(1.0f+distance*distance*4.0f);
                        }
                        const float y=y0+yh*0.5f-std::clamp(response,-18.0f,18.0f)*(yh/36.0f);
                        if (px==0) curve.startNewSubPath(x0,y); else curve.lineTo(x0+float(px),y);
                    }
                    g.setColour(theme.withAlpha(0.20f));
                    juce::Path fillCurve(curve); fillCurve.lineTo(x0+xw,y0+yh*0.5f); fillCurve.lineTo(x0,y0+yh*0.5f); fillCurve.closeSubPath();
                    g.fillPath(fillCurve);
                    g.setColour(theme); g.strokePath(curve,juce::PathStrokeType(2.0f));
                    for (int b=0;b<6;++b) {
                        const auto& pars=parameters;
                        const float freq=pars[size_t(b*3)].load();
                        const float gain=eq6Gain(pars[size_t(b*3+1)].load());
                        const float x=x0+freq*xw;
                        const float y=y0+yh*0.5f-gain*(yh/36.0f);
                        g.setColour(bandColors[b]); g.fillEllipse(x-4.5f,y-4.5f,9.0f,9.0f);
                        if ((selected==18 ? 0 : selected==19 ? 5 : selected/3)==b) { g.setColour(juce::Colours::white); g.drawEllipse(x-7.0f,y-7.0f,14.0f,14.0f,1.5f); }
                    }
                    const int band=selected==18 ? 0 : selected==19 ? 5 : selected/3;
                    const float v=parameters[size_t(selected)].load();
                    text("B"+juce::String(band+1)+" "+opensampl_fx::padParameterLabel(type,selected)+": "+fxParameterDisplay(type,selected,v),20,181,284,15,11,bandColors[band],juce::Justification::centred);
                    text("WHEEL: PARAM   SHIFT+WHEEL: VALUE",20,197,284,12,9,fg,juce::Justification::centred);
    };
    // One editor surface for Pad and Arranger inserts. Never draw the slot list
    // behind an open editor: its labels otherwise bleed through transparent areas.
    auto drawInsertPresetLabel = [&](const juce::String& name, juce::Colour colour) {
        text("PRESET: " + name, 150, 228, 156, 11, 9, colour, juce::Justification::centredRight);
    };
    auto drawInsertEditorFrame = [&](juce::Colour theme) {
        opensampl_fx::drawRackFaceplate(g, theme);
    };
    auto drawInsertDial = [&](float x, float y, float value, juce::Colour theme,
                              bool active, float scale = 1.f) {
        opensampl_fx::drawAnalogKnob(g, x, y, value, theme, active, scale);
    };
    auto drawInsertParameterBank = [&](int count, int selected, juce::Colour theme,
                                       const auto& getValue, const auto& getLabel,
                                       const auto& getDisplay, int verticalOffset = 0) {
        const int first = (selected / 3) * 3;
        for (int column = 0; column < 3 && first + column < count; ++column) {
            const int i = first + column;
            const float value = std::clamp(getValue(i), 0.f, 1.f);
            const int x = 61 + column * 99;
            const bool active = selected == i;
            drawInsertDial(float(x), 115.f + verticalOffset, value, theme, active);
            text(getLabel(i), x - 45, 143 + verticalOffset, 90, 13, 9,
                 active ? theme : fg, juce::Justification::centred);
            text(getDisplay(i, value), x - 47, 156 + verticalOffset, 94, 14, 11,
                 fg, juce::Justification::centred);
        }
    };
    auto drawPitchCorrectionMeter = [&](opensampl_pitch::MeterReading reading, bool bypassed, bool dry) {
        constexpr float left = 48.f, right = 272.f, center = (left + right) * 0.5f;
        constexpr float meterY = 220.f;
        constexpr int scaleCents = 100;
        const juce::Colour correctionColour(0xffdfb076);
        const bool voiced = reading.inputNote >= 0;
        const auto noteName = [](int note) {
            static constexpr const char* names[] = {"C", "C#", "D", "D#", "E", "F",
                                                       "F#", "G", "G#", "A", "A#", "B"};
            return juce::String(names[note % 12]) + juce::String(note / 12 - 1);
        };

        g.setGradientFill({juce::Colour(0xff3c291b), 11.f, 192.f, juce::Colour(0xff191510), 11.f, 234.f, false});
        g.fillRoundedRectangle(11.f, 192.f, 298.f, 42.f, 5.f);
        g.setColour(correctionColour.withAlpha(.75f));
        g.drawRoundedRectangle(11.f, 192.f, 298.f, 42.f, 5.f, 1.f);
        text("CORRECTION", 19, 195, 76, 15, 9, dim);
        if (voiced) {
            text(noteName(reading.inputNote) + "  >  " + noteName(reading.targetNote),
                 98, 195, 120, 15, 12, fg, juce::Justification::centred);
            const auto cents = juce::String(reading.cents > 0 ? "+" : "") +
                juce::String(reading.cents) + " cents";
            text(cents, 220, 195, 81, 15, 11, correctionColour, juce::Justification::centredRight);
        } else {
            text(bypassed ? "BYPASSED" : dry ? "DRY" : "WAITING FOR PITCH",
                 97, 195, 207, 15, 10, dim, juce::Justification::centredRight);
        }

        g.setColour(juce::Colour(0xff384754));
        g.fillRoundedRectangle(left, meterY - 3.f, right - left, 6.f, 2.f);
        if (voiced) {
            const float position = center + (right - center) *
                float(std::clamp(reading.cents, -scaleCents, scaleCents)) / float(scaleCents);
            g.setColour(correctionColour.withAlpha(0.8f));
            g.fillRect(std::min(center, position), meterY - 3.f, std::abs(position - center), 6.f);
            g.setColour(correctionColour);
            g.fillEllipse(position - 2.5f, meterY - 2.5f, 5.f, 5.f);
        }
        g.setColour(fg.withAlpha(0.65f));
        g.drawVerticalLine(int(center), meterY - 5.f, meterY + 5.f);
        text("-100", 15, 213, 30, 14, 9, dim, juce::Justification::centred);
        text("+100", 275, 213, 30, 14, 9, dim, juce::Justification::centred);
    };
    auto drawCompressorEditor = [&](float threshold, float ratio, float knee, float makeup, float inDb, float outDb, float gr, juce::Colour theme, const juce::String& parameterLabel) {
                    const float x0=25.0f,y0=83.0f,w=174.0f,h=101.0f;
                    g.setColour(juce::Colour(0xff0a1b29));g.fillRoundedRectangle(x0,y0,w,h,5.0f);
                    for (int i=0;i<=4;++i) {
                        g.setColour(juce::Colour(0xff2c4758));
                        g.drawHorizontalLine(int(y0+i*h/4),x0,x0+w);
                        g.drawVerticalLine(int(x0+i*w/4),y0,y0+h);
                    }
                    auto transfer=[&](float input) {
                        const float over=input-threshold;
                        float gr=0.0f;
                        if (knee>0.01f && over>-knee*.5f && over<knee*.5f)
                            gr=(1.0f/ratio-1.0f)*(over+knee*.5f)*(over+knee*.5f)/(2.0f*knee);
                        else if (over>0.0f) gr=(1.0f/ratio-1.0f)*over;
                        return input+gr+makeup;
                    };
                    drawCompressorGraph(x0,y0,w,h,threshold,ratio,knee,makeup,theme);
                    const float px=x0+w*std::clamp((inDb+60.0f)/60.0f,0.0f,1.0f);
                    const float py=y0+h*(1.0f-std::clamp((transfer(inDb)+60.0f)/60.0f,0.0f,1.0f));
                    g.setColour(juce::Colours::white);g.fillEllipse(px-3.0f,py-3.0f,6.0f,6.0f);
                    drawCompressorMeters(214.0f, 88.0f, 89.0f, inDb, outDb, gr, fg);
                    text("GR "+juce::String(gr,1)+"dB  OUT "+juce::String(outDb,1)+"dB",17,191,290,12,10,theme);
                    text(parameterLabel,17,205,290,13,10,fg);
    };
    const auto drawTransportStrip = [&](int y, int height) {
        const int pattern = std::clamp(activePattern.load(), 0, 127);
        int64_t totalMicro = std::max(1, sequenceLengthTicks(pattern));
        int64_t position = std::max(0, midiTick.load(std::memory_order_relaxed));
        if (pg == 3 && usesArrangerPlayback(pg)) {
            position = std::max<int64_t>(0, midiAbsoluteTick.load(std::memory_order_relaxed));
            const auto arrangement = publishedPlaylist();
            const int ticksPerBar = projectBarTicks();
            totalMicro = int64_t(ticksPerBar) * (arrangerLoopEnabled.load() ? arrangerLoopBars.load() : 1);
            if (!arrangerLoopEnabled.load() && arrangement)
                for (const auto& clip : *arrangement)
                    totalMicro = std::max(totalMicro, clip.position + clip.length);
        }
        const int x = std::clamp(int(319.0 * double(std::min(position,totalMicro)) / double(totalMicro)), 0, 319);
        g.setColour(juce::Colour(0xff4b2026)); g.fillRect(0, y, 320, height);
        g.setColour(opensampl_popup::red); g.fillRect(0, y, x, height);
        g.setColour(opensampl_popup::accent); g.fillRect(x, y, std::min(2,320-x), height);
    };
    if (pg == 0 || pg == 9) {
        const int pattern = std::clamp(activePattern.load(), 0, 127);
        const int totalMicro = std::max(1, sequenceLengthTicks(pattern));
        const int position = std::clamp(midiTick.load(std::memory_order_relaxed), 0, totalMicro - 1);
        g.setColour(juce::Colour(0xff4b2026)); g.fillRect(0, 29, 320, 3);
        g.setColour(accent);
        g.fillRect(0, 29, std::clamp(int(320.0 * double(position) / double(totalMicro)), 0, 320), 3);
        g.fillRect(std::clamp(int(319.0 * double(position) / double(totalMicro)), 0, 319), 29, 2, 3);
    }
    if (pg == 3) drawTransportStrip(27, 2);
    if (referenceTheme) {
        g.setColour(mainRed);
        for (int i = 0; i < 7; ++i) {
            constexpr int heights[] = {3, 8, 14, 7, 12, 6, 3};
            const float height = float(heights[i]);
            g.fillRoundedRectangle(9.f + i * 2.3f, 14.f - height * .5f, 1.4f, height, .7f);
        }
        text("Sampl", 30, 1, 54, 25, 19, mainWhite);
        text("OS", 78, 1, 32, 25, 19, mainRed);
        g.setColour(mainRed.withAlpha(.85f));
        g.drawRoundedRectangle(260.f, 6.f, 52.f, 17.f, 4.f, 1.f);
    } else text("SamplOS", 9, 2, 105, 23, 15, accent);
    text(tempoText(fromStudio ? float(studioTempo.load()) : ((usesArrangerPlayback(pg) || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(audibleSequence()))) + " BPM", 117, 3, 73, 22, 12, referenceTheme ? mainWhite : dim, juce::Justification::centred);
    // Transport indicators occupy separate fixed slots: metronome 193-213,
    // count-in 214-221, transport 224-237, bank label 242-311.
    const bool isPlaying = playing.load();
    const bool isRecording = recording.load();
    opensampl_display::transportRhythm(g, metronomeEnabled.load(), isPlaying,
        countInEnabled.load(), countInRemaining.load(), bpm.load(), accent);
    if (isRecording) {
        g.setColour(juce::Colour(0xffed5754));
        g.fillEllipse(226.0f, 9.0f, 11.0f, 11.0f);
    } else if (isPlaying) {
        g.setColour(juce::Colour(0xff4bd475));
        juce::Path triangle;
        triangle.startNewSubPath(226.0f, 7.0f);
        triangle.lineTo(226.0f, 21.0f);
        triangle.lineTo(237.0f, 14.0f);
        triangle.closeSubPath();
        g.fillPath(triangle);
    }
    text("BANK " + juce::String::charToString(juce::juce_wchar('A' + bank)), referenceTheme ? 260 : 242, 3, referenceTheme ? 52 : 69, 22, referenceTheme ? 10 : 12,
         referenceTheme ? mainRed : accent, referenceTheme ? juce::Justification::centred : juce::Justification::centredRight);
    // The mixer uses a slim context bar, freeing vertical space for editing.
    if (pg == 3 && !fromStudio && instrumentInsertsVisible()) {
        const int slot = std::clamp(arrangerChannelFxSlot.load(), 0, inputSlotCount - 1);
        const int type = arrangerChannelFxType[instrumentFxIndex][size_t(slot)].load();
        text(arrangerFxDetailOpen.load() ? juce::String(opensampl_fx::arrangerEffectName(type)) :
             juce::String("INSERT EFFECTS"), 10, 29, 205, 15, 11, fg);
        text("SEQ " + juce::String(activePattern.load() + 1) + "  FX " + juce::String(slot + 1),
             211, 29, 99, 15, 10, accent, juce::Justification::centredRight);
        g.setColour(line); g.fillRect(9,44,302,1);
    } else if (pg == 3) {
        const bool inserts = mixerInserts.load();
        const int fxSlot = std::clamp(insertSlot.load(), 0, padInsertSlots - 1);
        const int fxType = insertType[size_t(pad)][size_t(fxSlot)].load();
        const juce::String name = opensampl_knob_fx::externalInsertType(fxType) ? externalKnobFx.insertName(fxType) :
            juce::String(opensampl_fx::padEffectName(fxType));
        const bool padChannels = !fromStudio && !arrangerMixerOpen.load();
        text(inserts ? (insertDetail.load() ? name + " PARAMETERS" : "INSERT EFFECTS") :
             (padChannels ? "PAD MIXER" : "MIXER"), 10, 29, 205, 15, 11, fg);
        const bool muteContext = !inserts && (mixerTab.load() == 2 || mixerControl.load() == 4);
        const juce::String padStatus = "PAD " + (padChannels ? pianoPadLabel(pad) : juce::String(pad % 16 + 1)) +
            (muteContext ? (slots[size_t(pad)].muted.load() ? "  MUTED" : "  UNMUTED") :
             (inserts ? "  FX " + juce::String(fxSlot+1) : ""));
        text(padStatus, muteContext ? 169 : 211, 29, muteContext ? 141 : 99, 15, 10,
             muteContext && slots[size_t(pad)].muted.load() ? juce::Colour(0xffff9472) : accent,
             juce::Justification::centredRight);
        g.setColour(line); g.fillRect(9,44,302,1);
    } else if (pg == 2) {
        // Sequencer context occupies a single slim line; the grid gets the space.
        // Keep the active editing tool in the fixed header. The previous
        // bottom-right label could be clipped/covered by the grid footer.
        static const char* gridToolLabels[] = {
            "COPY", "PASTE", "STRUM UP", "STRUM DOWN", "FLIP X", "FLIP Y",
            "FLIP XY", "CHOP 1/64", "CHOP 1/32", "CHOP 1/16",
            "RANDOM", "DELETE", "SELECT REGION", "CUT AT PLAYHEAD", "DRAW", "HUMANIZE", "SELECT ALL", "SELECT RANGE", "VELOCITY", "LEGATO", "PAN", "NOTE LENGTH", "MOVE"
        };
        text("TOOL: " + juce::String(gridToolLabels[std::clamp(gridTool.load(), 0, gridToolCount - 1)]),
             10, 27, 185, 17, 12, accent);
        if (!fromStudio && gridMode.load()) {
            std::lock_guard<std::mutex> lock(editMutex);
            const int count = int(pianoVisiblePads.count());
            const auto view = count == 0 ? juce::String("ALL PADS") :
                count == 1 ? "PAD " + pianoPadLabel(pianoTargetPad) :
                juce::String(count) + " PADS / " + pianoPadLabel(pianoTargetPad);
            text(view, 190, 29, 120, 14, 10, count ? pianoPadColour(pianoTargetPad) : dim,
                 juce::Justification::centredRight);
        } else {
            text("PAD " + juce::String(pad%16+1), 248, 29, 62, 14, 10, dim, juce::Justification::centredRight);
        }
    } else {
        if (pg == 0) {
            juce::Path footer;
            footer.startNewSubPath(1.f, 235.f);
            footer.lineTo(9.f, 224.f);
            footer.lineTo(142.f, 224.f);
            footer.lineTo(154.f, 230.f);
            footer.lineTo(308.f, 230.f);
            footer.lineTo(319.f, 238.f);
            auto footerFill = footer;
            footerFill.lineTo(319.f, 240.f);
            footerFill.lineTo(1.f, 240.f);
            footerFill.closeSubPath();
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff231219), 0.f, 224.f,
                                                 juce::Colour(0xff050506), 0.f, 240.f, false));
            g.fillPath(footerFill);
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff7d101f), 0.f, 226.f,
                                                 juce::Colour(0xff570c1d), 320.f, 234.f, false));
            g.strokePath(footer, juce::PathStrokeType(2.2f, juce::PathStrokeType::curved));
            g.setColour(mainRed.withAlpha(.9f));
            g.drawLine(154.f, 230.f, 308.f, 230.f, .85f);
            g.setColour(juce::Colour(0xff493039));
            g.drawVerticalLine(53, 228.f, 238.f);
            text("PAD " + juce::String(pad % 16 + 1), 9, 226, 47, 12, 9, mainWhite);
            text("MAIN", 61, 226, 42, 12, 9, mainRed);
        } else if (pg == 7) {
            mainGradient({0.f, 29.f, 320.f, 16.f}, 0.f, 0xff15151c, 0xff050507);
            juce::Path badge;
            badge.startNewSubPath(3.f, 30.f);
            badge.lineTo(105.f, 30.f);
            badge.lineTo(94.f, 44.f);
            badge.lineTo(3.f, 44.f);
            badge.closeSubPath();
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff25080f), 0.f, 29.f,
                                                 juce::Colour(0xff9f1027), 0.f, 44.f, false));
            g.fillPath(badge);
            g.setColour(mainRed);
            g.strokePath(badge, juce::PathStrokeType(.9f));
            g.setColour(mainWhite);
            for (int row = 0; row < 3; ++row)
                for (int column = 0; column < 3; ++column)
                    g.fillRoundedRectangle(12.f + column * 2.7f, 33.f + row * 2.7f, 1.8f, 1.8f, .4f);
            text("ARRANGER", 23, 29, 76, 15, 11, mainWhite);
        } else text(titles[pg], 10, 29, 220, 15, 12, fg);
        // MAIN notifications use the existing context row instead of floating
        // over the full-width transport strip or the waveform.
        if (pg == 0 && notice.load() != 0) {
            const int status = notice.load();
            const juce::String message = status == 1 ? "SAVED" :
                status == 4 ? "SLICES ON PADS" : status == 5 ? "PAD SAMPLE TRIMMED" :
                status == 6 ? "SET START / END FIRST" : "OPERATION FAILED";
            // The selected pad and waveform already show a successful assignment.
            if (status != 3 && !sequenceSelector.load())
                text(message, 124, 226, 186, 12, 10,
                     status == 2 ? juce::Colour(0xffff7777) : accent,
                     juce::Justification::centredRight);
        } else if (pg != 0) {
            const auto padId = pg == 1 && !fromStudio && tuningChops() ? "CHOP " + juce::String(chopTuneSelected + 1) :
                "PAD " + (pg == 1 ? juce::String::charToString(juce::juce_wchar('A' + pad / 16)) : juce::String{}) +
                    juce::String(pad % 16 + 1);
            text(padId, 240, 29, 70, 15, 10, dim, juce::Justification::centredRight);
        }
    }
    // On-screen hardware legend. A dash means that the control is not mapped
    // on this page; do not advertise unimplemented K3 or SHIFT functions.
    juce::String controls[6] = {"K1 -", "K2 -", "K3 -", "B1 -", "B2 -", "B3 -"};
    juce::String shifted[6] = {"", "", "", "", "", ""};
    if (pg == 2) {
        controls[0] = gridTool.load() == gridPanTool ? "K1 PAN" : "K1 NUDGE";
        shifted[0] = "S: TOOLS";
        controls[1] = sequenceArrangerMonitoring() ? "K2 SEQ BPM" : "K2 TEMPO"; controls[2] = "K3 LENGTH";
        shifted[2] = gridMode.load() && !fromStudio ? "S+FX PADS" : "S+P5 DUCK";
        controls[3] = gridTool.load() == gridHumanizeTool ? "B1 HUMANIZE" :
            gridTool.load() == gridSelectAllTool ? "B1 SELECT ALL" :
            gridTool.load() == gridMoveTool || gridTool.load() == gridLengthTool ? "B1 CLEAR" :
            gridTool.load() == gridPanTool ? "B1 PAN EDIT" :
            gridTool.load() == gridCutTool ? "B1 CUT" :
            gridTool.load() == gridDrawTool && gridMode.load() ? "B1 DRAW" : "B1 APPLY";
        controls[4] = "B2 ZOOM"; controls[5] = "B3 QUANT";
        shifted[3] = gridMode.load() ? "S: DRUM" : "S: PIANO";
        shifted[1] = gridMode.load() && gridTool.load() == gridCutTool ? "S+P13 DRAW" : "S+P13 CUT";
        shifted[5] = "S: REC Q";
        shifted[4] = "S: LANES";
    } else if (pg == 3) {
        if (arrangerMixerOpen.load() || instrumentInsertsVisible()) {
            const bool fx = mixerInsertEditorOpen();
            const int selected = mixerInsertEditorChannel();
            const bool input = selected == 32;
            controls[0] = fx ? "K1 -" : "K1 VOL";
            controls[1] = fx ? "K2 MIX" : "K2 PAN";
            controls[2] = fx ? "K3 FX" : "K3 -";
            controls[3] = "B1 BACK";
            controls[4] = fx ? "B2 -" : "B2 MUTE";
            controls[5] = fx ? "B3 -" : "B3 SOLO";
            if (input) {
                if (!fx) {
                    controls[2] = "K3 SOURCE";
                    shifted[4] = "S: SOURCE";
                }
                controls[4] = arrangerInputMute.load() ? "B2 UNMUTE" : "B2 MUTE";
                controls[5] = arrangerInputMonitor.load() ? "B3 MON ON" : "B3 MON OFF";
                shifted[5] = arrangerRecordWet.load() ? "S: REC WET" : "S: REC DRY";
            }
            shifted[3] = "S: INSERTS";
            if (!fx && selected < arrangerTrackCount) shifted[4] = "S: BOUNCE";
            if (!fx && routing::hasSends(selected)) shifted[5] = "S: ROUTING";
            if (fx && !arrangerFxDetailOpen.load()) {
                controls[4] = arrangerInsertMoving ? "B2 DONE" : "B2 MOVE";
                shifted[5] = "S: BYPASS";
            }
            shifted[1] = fx ? "S: MIX" : "";
            shifted[2] = fx ? "S: AMT" : "";
            if (selected == flexerMixerChannel) {
                controls[0] = "K1 MIX";
                controls[1] = "K2 -";
                controls[4] = "B2 -";
                controls[5] = "B3 -";
                shifted[3] = "";
            } else if (fx && arrangerFxDetailOpen.load()) {
                const size_t slot = size_t(std::clamp((input ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, inputSlotCount - 1));
                const int type = input ? arrangerInputFxType[slot].load() :
                    arrangerChannelFxType[mixerInsertEditorIndex(selected)][slot].load();
                if (type != 0 && type != opensampl_fx::arrangerTapeEffect) shifted[4] = "S: PRESET";
                if (input && type != 0) {
                    shifted[3] = arrangerInputFxBypass[slot].load() ? "S+PUSH ENABLE" : "S+PUSH BYPASS";
                } else if (type != 0) {
                    const auto channel = mixerInsertEditorIndex(selected);
                    controls[5] = arrangerChannelFxBypass[channel][slot].load() ? "B3 ENABLE" : "B3 BYPASS";
                }
                if (opensampl_knob_fx::externalInsertType(type)) {
                    controls[0] = "";
                    controls[1] = "K2 MIX";
                    controls[2] = "";
                    shifted[1] = shifted[2] = shifted[4] = "";
                } else if (type == int(opensampl_input_fx::Type::Eq6)) {
                    controls[0] = "K1 FREQ";
                    controls[1] = "K2 GAIN";
                    controls[2] = "K3 Q";
                    shifted[1] = "S: MIX";
                    shifted[2] = "S: EDGE TYPE";
                } else if (opensampl_fx::isAdvancedArrangerEffect(type)) {
                    const int count = opensampl_fx::arrangerParameterCount(type);
                    const int first = std::clamp(arrangerFxParameter.load(), 0, count - 1) / 3 * 3;
                    for (int knob = 0; knob < 3; ++knob) {
                        const int index = first + knob;
                        controls[size_t(knob)] = "K" + juce::String(knob + 1) + " " +
                            (index < count ? opensampl_fx::arrangerParameterLabel(type, index) : "-");
                    }
                    if (opensampl_fx::isAdvancedDelay(type))
                        controls[4] = arrangerAdvancedParams[input ? 33 : mixerInsertEditorIndex(selected)][slot][1].load() >= .5f ?
                            "B2 SYNC ON" : "B2 SYNC OFF";
                    shifted[1] = "";
                    shifted[2] = "";
                    if (type == opensampl_fx::arrangerTapeEffect) shifted[2] = "S: PRESET";
                    if (input && type == opensampl_fx::arrangerTapeEffect) {
                        controls[4] = arrangerInputFxBypass[slot].load() ? "B2 ENABLE" : "B2 BYPASS";
                        shifted[4] = "S: MUTE";
                    }
                } else if (type == 1 || (type >= 3 && type <= 8)) {
                    const int count = opensampl_fx::arrangerParameterCount(type);
                    const int first = arrangerFxParameter.load() / 3 * 3;
                    for (int knob = 0; knob < 3; ++knob) {
                        const int parameter = first + knob;
                        controls[size_t(knob)] = "K" + juce::String(knob + 1) + " " +
                            (parameter < count ? opensampl_fx::arrangerParameterLabel(type, parameter) : "-");
                    }
                } else if (type == opensampl_fx::arrangerPitchEffect) {
                    controls[4] = "B2 AUTO KEY";
                    controls[0] = "K1 KEY";
                    controls[1] = "K2 SPEED";
                    controls[2] = "K3 FORMANT";
                    shifted[0] = "S: SCALE";
                    shifted[1] = "S: MIX";
                    shifted[2] = "S: STRENGTH";
                }
            }
        } else {
        controls[0] = mixerInserts.load() ? "" : "K1 VOL";
        controls[1] = mixerInserts.load() ? "" : "K2 PAN";
        if (mixerInserts.load() && insertDetail.load()) {
            const int fx = std::clamp(insertSlot.load(), 0, padInsertSlots - 1);
            const int type = insertType[size_t(pad)][size_t(fx)].load();
            controls[0] = type == 15 ? "K1 FREQ" : type == 11 ? "K1 CEILING" : "K1 AMOUNT";
            controls[1] = type == 15 ? "K2 GAIN" : "K2 MIX";
            if (type == 15) shifted[1] = "S: MIX";
            controls[2] = opensampl_fx::extendedPadEffect(type) ? "K3 PARAM" : "K3 PRESET";
            if (opensampl_knob_fx::externalInsertType(type)) {
                controls[0] = controls[2] = "";
                controls[1] = "K2 MIX";
            }
        }
        controls[3] = mixerInserts.load() ? "B1 BACK" : "B1 PAD";
        controls[4] = mixerInserts.load() ? "B2 -" : "B2 MUTE";
        controls[5] = mixerInserts.load() ? "B3 BYPASS" : "B3 SOLO";
        shifted[3] = "S: INSERTS";
        }
    } else if (pg == 1) {
        if (editTab.load() == 9) {
            controls[3] = "B1 PREV"; controls[4] = "B2 NEXT";
            controls[5] = stemTask.valid() ? "B3 CANCEL" : "B3 SEPARATE";
        } else if (editTab.load() == 1) {
            controls[0] = thresholdChopMode ? "" : "K1 LEFT";
            controls[1] = thresholdChopMode ? "K2 SENS" : "K2 ZOOM";
            if (thresholdChopMode) shifted[1] = "S: ZOOM";
            shifted[0] = shifted[2] = "S: FINE";
            controls[2] = thresholdChopMode ? "" : "K3 RIGHT";
            controls[3] = "B1 PREV";
            shifted[3] = manualChopMode.load() ? "S: CLEAR" : "";
            controls[4] = "B2 NEXT";
            controls[5] = "B3 ASSIGN";
            shifted[4] = "S: MODE";
            shifted[5] = thresholdChopMode || manualChopMode.load() ? "" : "S: MERGE";
        } else {
            controls[3] = "B1 PREV"; controls[4] = "B2 NEXT";
            controls[5] = editTab.load() == 0 ? "B3 NORMALIZE" : editTab.load() == 3 ? "B3 RENDER PITCH" : "";
            if (editTab.load() == 3) {
                if (tuningChops()) controls[5] = "B3 CHOP";
                shifted[5] = "S: ANALYZE";
            }
            if (editTab.load() == 0) {
                controls[0] = "K1 START";
                controls[1] = "K2 ZOOM";
                controls[2] = "K3 END";
                shifted[0] = shifted[2] = "S: FRAME";
                shifted[5] = "S: CROP";
            }
            if (editTab.load() == 6) controls[5] = sampleLfoTiming ? "B3 LFO" : "B3 TIMING";
            if (editTab.load() == 2) {
                controls[0] = "K1 FADE IN";
                controls[1] = "K2 FADE OUT";
                controls[2] = "K3 COLOR";
                shifted[2] = "S: GLIDE";
                controls[5] = "B3 MUTE TARGETS";
                shifted[5] = "S: LAYERS";
            }
            if (editTab.load() >= 10) {
                controls[3] = "B1 TOOLS";
                controls[4] = "";
                controls[5] = editTab.load() == 12 ? "" : "B3 APPLY";
            }
            if (editTab.load() == 7) {
                shifted[4] = "S: MODE";
                if (sampleStretchMode == SampleStretchMode::Encoder) controls[0] = "K1 LENGTH";
                if (sampleStretchMode != SampleStretchMode::Varispeed) {
                    controls[5] = "B3 RENDER";
                    shifted[5] = "S: ANALYZE";
                }
            }
        }
    } else if (pg == 0) {
        controls[0] = "K1 START"; controls[1] = "K2 END";
        controls[2] = "K3 SWING";
        shifted[2] = juce::String(swingPercent.load()) + "%";
        const auto& trim = slots[size_t(pad)];
        const auto audio = std::atomic_load(&trim.sample);
        const double seconds = audio && audio->rate > 0.0 ? double(audio->frames()) / audio->rate : 0.0;
        shifted[0] = shiftHeld.load() ? juce::String("S: FINE IN") : juce::String(seconds * trim.start.load(), 3) + "s";
        shifted[1] = shiftHeld.load() ? juce::String("S: FINE OUT") : juce::String(seconds * trim.end.load(), 3) + "s";
        shifted[4] = "S+P13 TRIM";
        controls[4] = "B2 PROJECTS";
        controls[5] = "B3 FILES";
    } else if (pg == 4) {
        controls[0] = projectPreviewEnabled.load() ? "K1 PREV ON" : "K1 PREV OFF";
        controls[2] = "K3 PREV VOL"; controls[3] = "B1 BACK"; controls[4] = "B2 OPEN"; controls[5] = "B3 SAVE";
        shifted[3] = "COLLECT"; shifted[4] = "NEW"; shifted[5] = "SAVE AS";
        if (projectNaming.load()) { shifted[4] = "CLEAR NAME"; shifted[5] = "NAME PRESETS"; }
    } else if (pg == 5) {
        controls[0] = browserAutoPreview.load() ? "K1 PREV ON" : "K1 PREV OFF";
        controls[1] = "K2 -";
        controls[2] = "K3 PREV VOL";
        shifted[0] = "AUTO AUDITION";
        shifted[1] = browserForAudioTrack.load() ? "PAD 8 ORIGINAL" : "S+PAD PITCH";
        shifted[2] = browserAutoPreview.load() ? "AUTO PREVIEW" : "PREVIEW OFF";
        controls[3] = browserDirectory == juce::File() ? "B1 EXIT" : "B1 BACK";
        const bool inserting = browserForAudioTrack.load();
        controls[4] = inserting ? "B2 PICK" : "B2 OPEN";
        controls[5] = inserting ? "B3 INSERT" : "B3 LOAD";
    } else if (pg == 9) {
        // Advertise the actual knob mappings for the selected mode.
        controls[0] = "K1 ROOT";
        const bool arpScreen = levelsMode.load() == levelsArpMode;
        const bool scaleControls = levelsMode.load() == 0 || levelsMode.load() == 3 || arpScreen;
        controls[1] = scaleControls ? "K2 SCALE" : (levelsMode.load() == 5 ? "K2 GENRE" : "K2 MAJ/MIN");
        controls[2] = (levelsMode.load(std::memory_order_relaxed) == 0 || levelsMode.load(std::memory_order_relaxed) == 3 || levelsMode.load(std::memory_order_relaxed) == 4 || levelsMode.load(std::memory_order_relaxed) == 5 || arpScreen) ? "K3 OCTAVE" : "K3 -";
        controls[3] = levelsMode.load() == 5 ? "B1 STRUM" : "B1 BACK";
        controls[4] = "B2 -";
        controls[5] = "B3 -";
        shifted[0] = "KEY";
        shifted[1] = scaleControls ? "19 SCALES" : (levelsMode.load() == 5 ? "16 GENRES" : "TONALITY");
        shifted[2] = (levelsMode.load(std::memory_order_relaxed) == 0 || levelsMode.load(std::memory_order_relaxed) == 3 || levelsMode.load(std::memory_order_relaxed) == 4 || levelsMode.load(std::memory_order_relaxed) == 5 || arpScreen) ? "OCT " + juce::String(levelsOctave.load() >= 0 ? "+" : "") + juce::String(levelsOctave.load()) : "UNASSIGNED";
        shifted[3] = levelsMode.load() == 5 ? "S: BACK" : "";
        shifted[4] = "";
        shifted[5] = "";
    } else if (pg == 7) {
        controls[1] = arrangerFollowPlayhead.load() ? "K2 FOLLOW ON" : "K2 FOLLOW OFF";
        shifted[1] = "S: TRACK COLOR";
        const auto* activeClip = playlist.find(playlistSelected.load());
        const bool stretch = activeClip && activeClip->kind == opensampl_playlist::Kind::Audio && arrangerStretchTool;
        controls[2] = activeClip ? (stretch ? "K3 STRETCH END" : "K3 TRIM END") : "K3 -";
        controls[0] = "K1 FADE IN"; shifted[0] = "S: FADE OUT";
        shifted[2] = stretch ? "S: STRETCH START" : "S: TRIM START";
        controls[3] = "B1 ADD"; controls[4] = "B2 MOVE"; controls[5] = "B3 COPY"; shifted[3] = "S: DELETE"; shifted[4] = playlistLoopEditing.load() ? "S: LOOP EDIT" : "S: LOOP"; shifted[5] = "S: EXPORT";
        if (arrangerAudioSelection && !playlistMoving.load() && !playlistLoopEditing.load()) {
            const auto ids = audioClipsInCursorBar();
            if (std::find(ids.begin(), ids.end(), playlistSelected.load()) != ids.end()) {
                controls[3] = "B1 PREV"; controls[4] = "B2 NEXT";
            }
        }
        if (selectedInsertAutomationClip) {
            controls[0] = "K1 MOVE"; shifted[0].clear();
            controls[1] = "K2 POINT"; shifted[1] = "S: DELETE PT";
            controls[2] = "K3 TRIM END";
            // Automation focus changes the knobs and Shift+B2. A selected
            // parent clip still owns the unshifted Move and Copy buttons.
            controls[3] = allowsPattern(arrangerTrackType(playlistTrack.load())) ? "B1 ADD" : "B1 -";
            controls[4] = activeClip ? (playlistMoving.load() ? "B2 DROP" : "B2 MOVE") : "B2 -";
            controls[5] = activeClip ? "B3 COPY" : "B3 -";
            shifted[4] = "S: NEXT AUTO";
        } else if (playlistTrack.load() >= arrangerTrackCount && !knobFxLaneSelected && !flexerLaneSelected) {
            controls[0] = "K1 -"; shifted[0].clear();
            controls[2] = "K3 -"; shifted[2].clear();
            controls[3] = "B1 -"; controls[4] = "B2 -"; controls[5] = "B3 -";
        }
        if (knobFxLaneSelected) {
            controls[3] = "B1 -";
            controls[4] = "B2 EDIT";
            controls[5] = "B3 -";
        }
        if (!activeClip && !selectedInsertAutomationClip && !flexerLaneSelected && !knobFxLaneSelected)
            shifted[4] = "S: RIPPLE";
        if (arrangerMultiCopyOpen) {
            controls[0] = "PUSH SELECT";
            controls[1] = "S+WHEEL TRACK";
            controls[2] = "";
            controls[3] = "B1 BACK";
            controls[4] = "B2 NEXT CLIP";
            controls[5] = "B3 COPY";
            for (auto& label : shifted) label.clear();
            shifted[4] = "S: RIPPLE";
        }
    }
    const int repeatSelection = noteRepeatDivision.load(std::memory_order_relaxed);
    const int repeatButtonRate = shiftHeld.load() ? repeatTripletRate(repeatSelection) : repeatSelection;
    if (noteRepeatActive()) {
        const bool triplets = repeatIsTriplet(repeatButtonRate);
        for (int i=0; i<3; ++i) {
            const int division = repeatButtonDivision(i, repeatButtonRate);
            controls[i+3] = "B" + juce::String(i+1) + " 1/" + juce::String(triplets ? division * 2 / 3 : division) + (triplets ? "T" : "");
            shifted[i+3] = noteRepeatDivision.load() == division ? "SELECTED" : "TAP SELECT";
        }
    }
    const int stripY = pg == 7 ? opensampl_remote::arrangerControlsTop : 45;
    const float iconY = float(stripY - 45);
    const bool largeLegend = opensampl_display::largeText && !fromStudio;
    if (referenceTheme) {
        mainGradient({4.f, float(stripY + (pg == 7 ? 0 : 2)), 312.f, pg == 7 ? 21.f : 19.f}, 4.f, 0xff18141b, 0xff040405);
        g.setColour(pg == 7 ? juce::Colour(0xff525661) : mainRed.withAlpha(.65f));
        g.drawRoundedRectangle(4.5f, float(stripY) + (pg == 7 ? .5f : 2.5f), 311.f, pg == 7 ? 20.f : 18.f, 4.f, 1.f);
    } else {
        g.setColour(juce::Colour(0xff1d2228));
        g.fillRect(0,45,320,21);
    }
    for (int i=0;i<6;++i) {
        const int x = i*53+2;
        if (i) { g.setColour(referenceTheme ? mainRed.withAlpha(.56f) : line.withAlpha(.65f)); g.fillRect(x-2,stripY + 3,1,pg == 7 ? 16 : 15); }
        const int iconWidth = !largeLegend && pg == 7 && i >= 3 && !noteRepeatActive() ? 10 : 0;
        if (iconWidth) {
            const float iconX = float(x + 4);
            g.setColour(mainRed);
            if (i == 3) {
                g.drawRoundedRectangle(iconX, iconY + 49.f, 6.f, 6.f, 1.f, .85f);
                g.drawLine(iconX + 3.f, iconY + 50.f, iconX + 3.f, iconY + 54.f, .85f);
                g.drawLine(iconX + 1.f, iconY + 52.f, iconX + 5.f, iconY + 52.f, .85f);
            } else if (i == 4) {
                g.drawLine(iconX, iconY + 52.f, iconX + 3.f, iconY + 49.f, .85f);
                g.drawLine(iconX + 3.f, iconY + 49.f, iconX + 6.f, iconY + 52.f, .85f);
                g.drawLine(iconX, iconY + 53.f, iconX + 3.f, iconY + 56.f, .85f);
                g.drawLine(iconX + 3.f, iconY + 56.f, iconX + 6.f, iconY + 53.f, .85f);
            } else {
                g.drawRoundedRectangle(iconX + 1.5f, iconY + 48.f, 5.5f, 5.5f, .8f, .75f);
                g.setColour(juce::Colour(0xff111019));
                g.fillRect(iconX, iconY + 50.f, 5.5f, 5.5f);
                g.setColour(mainRed);
                g.drawRoundedRectangle(iconX, iconY + 50.f, 5.5f, 5.5f, .8f, .85f);
            }
        }
        const auto primary = fromStudio ? juce::String((pg == 2 && i == 0) ? "K1 ROW" :
            (pg == 2 && i == 3) ? "PADS STEPS" :
            (pg == 3 && i == 0) ? "K1 VOL" : (pg == 3 && i == 1) ? "K2 PAN" :
            (pg == 3 && i == 4) ? "B2 MUTE" : (pg == 3 && i == 5) ? "B3 SOLO" :
            (pg == 7 && i == 3) ? "PUSH SELECT" : (pg == 7 && i == 4) ? "B2 MOVE" :
            (pg == 7 && i == 5) ? "S+FADER ZOOM" : "") : pg == 7 && !largeLegend ? controls[i].replace("FOLLOW ", "FOL ") : controls[i];
        const bool selectedRate = noteRepeatActive() && i >= 3 &&
            noteRepeatDivision.load() == repeatButtonDivision(i - 3, repeatButtonRate);
        const auto actionColour = selectedRate ? juce::Colours::yellow :
            i >= 3 ? (opensampl_display::largeText ? opensampl_popup::accent :
            referenceTheme ? mainRed : accent) : (referenceTheme ? mainWhite : fg);
        const auto secondary = fromStudio ? juce::String{} : shifted[i];
        if (largeLegend) {
            const auto key = juce::String(i < 3 ? "K" : "B") + juce::String(i % 3 + 1);
            const auto action = primary.startsWith(key + " ") ? primary.substring(3) : primary;
            const bool shiftedAction = shiftHeld.load() && secondary.isNotEmpty() &&
                !selectedRate && !(noteRepeatActive() && i >= 3) &&
                !(pg == 0 && i == 2) && !(pg == 5 || (pg == 9 && i < 3));
            auto activeLabel = shiftedAction ? secondary : action;
            auto hint = shiftedAction ? key + " SHIFT" : secondary;
            if (shiftedAction && secondary.startsWith("S: ")) activeLabel = secondary.substring(3);
            if (shiftedAction && secondary.startsWith("S+")) hint = "SHIFT";
            if (!shiftedAction && hint.isNotEmpty() && action.isNotEmpty() && action != "-") {
                const bool shortcut = hint.startsWith("S:") || hint.startsWith("S+") ||
                    (i >= 4 && pg == 4);
                hint = key + (shortcut ? " SHIFT" : " " + hint);
            }
            if (hint.isEmpty()) hint = action.isNotEmpty() && action != "-" ? key : "";
            if (pg == 7 && i >= 3 && !shiftedAction && !noteRepeatActive() &&
                action.isNotEmpty() && action != "-") hint = key;
            if (pg == 5 && !noteRepeatActive()) {
                if (i == 0 || i == 2) hint = key; // The action row conveys preview state.
                if (i == 1) hint = browserForAudioTrack.load() ? "PAD 8 ROOT" : "S+PAD PITCH";
            }
            if (activeLabel == "-") activeLabel.clear();
            if (activeLabel == "MUTE TARGETS") activeLabel = "TARGETS";
            else if (activeLabel == "RENDER PITCH") activeLabel = "RENDER";
            else if (activeLabel == "PIANO/DRUM") activeLabel = "GRID TYPE";
            else if (activeLabel == "S: TRACK COLOR" || activeLabel == "TRACK COLOR") activeLabel = "COLOR";
            const int width = 51;
            g.setColour(actionColour);
            g.setFont(juce::Font(juce::FontOptions(font).withHeight(11.f)));
            g.drawFittedText(activeLabel, x, stripY + 1, width, 11, juce::Justification::centred, 1, .78f);
            text(hint, x, stripY + 12, width, 9, 8.f, dim, juce::Justification::centred);
        } else {
            text(primary, x + iconWidth, stripY + 1, 51 - iconWidth, 10, pg == 7 ? 8.5f : 7.f,
                 actionColour, juce::Justification::centred);
            text(secondary.isNotEmpty() ? secondary : juce::String("S: -"),
                 x, stripY + 11, 51, 9, pg == 7 ? 8.f : 7.f, dim, juce::Justification::centred);
        }
    }
    const bool sliceTune = !fromStudio && tuningChops();
    const auto& slot = sliceTune ? chopTuneSlots[size_t(chopTuneSelected)] : slots[size_t(pad)];
    const auto selectedSample = std::atomic_load(&slot.sample);
    const juce::String sample = selectedSample
        ? (sliceTune ? "CHOP " + juce::String(chopTuneSelected + 1) + "  " : juce::String{}) + selectedSample->name
        : juce::String("EMPTY PAD");
    if (pg == 9) {
        static const char* modes[] = {"PITCH", "VELOCITY", "RATCHET", "SCALES", "CHORDS", "PROGRESSIONS", "PATTERNS", "ARPEGGIATOR"};
        static const char* roots[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
        static constexpr int ratchets[] = {1,2,3,4,6,8,12,16,24,32,4,8,12,16,24,32};
        static const char* chordNames[] = {"MAJ","MIN","MAJ7","MIN7","SUS4","6","DIM","AUG", "5TH","MIN8","MAJ8","SUS2","DIM7","DOM7","M/M7","M7S4"};
        static const char* patternNames[] = {"1/4","1/8","1/16","OFF","TRAP","SYNC","DBL","ALT", "SPARSE","BACK","BOUNCE","FILL","ROLL","REV","SWING","BUSY"};
        const int mode = std::clamp(levelsMode.load(), 0, levelsModeCount - 1);
        const bool arpScreen = mode == levelsArpMode;
        const int source = std::clamp(levelsSourcePad.load(), 0, 127);
        const int root = std::clamp(levelsRoot.load(),0,11);
        const bool isMinor = levelsMinor.load();
        const auto& selectedScale = levelScales[mode == 0 ? levelsPitchScale.load() : levelsScale.load()];
        const auto instrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]);
        text("16 LEVELS / " + juce::String(modes[mode]), 9, 68, 302, 15, 12, accent);
        const int genre = progressionGenre.load(), progressionEntry = progressionIndex.load();
        const auto& progression = selectedProgression(genre, progressionEntry);
        const auto& category = harmony::genres[genre];
        text(mode == 5
                 ? juce::String(progression.name) + "  |  " + category.name + "  " +
                   juce::String(progressionEntry + 1) + "/" + juce::String(category.count) +
                   "  KEY " + roots[root]
                 : (mode == 0 || mode == 3 || arpScreen)
                    ? juce::String(roots[root]) + "  /  " + selectedScale.name
                 : instrument
                    ? instrumentDisplayName(*instrument) + "   /   SEQ " + juce::String(activePattern.load() + 1)
                    : "SOURCE " + juce::String(source % 16 + 1) + "  BANK " + juce::String::charToString(juce::juce_wchar('A' + source / 16)) +
                   "    K1 KEY " + juce::String(roots[root]) + "   K2 " + juce::String(mode == 3 ? selectedScale.name : (isMinor ? "MIN" : "MAJ")),
             9, 83, 302, 11, mode == 3 ? 11 : 8, fg);
        if (mode == 0 || mode == 3 || mode == 4 || mode == 5 || arpScreen) text("OCTAVE " + juce::String(levelsOctave.load() >= 0 ? "+" : "") + juce::String(levelsOctave.load()), 245, 68, 66, 15, 9, accent, juce::Justification::centredRight);
        // Standard MPC 4x4 arrangement: pad 1 at bottom-left, pad 16 at top-right.
        // Each square describes its audible action, not just the pad number.
        constexpr int gridX = 10, gridY = 96, cellW = 73, cellH = 25, gapX = 5, gapY = 4;
        for (int i = 0; i < 16; ++i) {
            const int col = i % 4, row = 3 - i / 4;
            const int x = gridX + col * (cellW + gapX), y = gridY + row * (cellH + gapY);
            const bool hasChord = mode != 5 || i % 8 < progression.count;
            const bool selected = hasChord && i == levelsLastPad.load();
            box(x, y, cellW, cellH, selected ? juce::Colour(0xff61242d) :
                hasChord ? panel : juce::Colour(0xff1b2027));
            juce::String value;
            if (mode == 0) {
                const int offset = levelPitchOffset(selectedScale, i);
                value = offset == 0 ? "ROOT" : (offset > 0 ? "+" : "") + juce::String(offset) + " ST";
            } else if (mode == 1) value = juce::String(8 + i * 119 / 15);
            else if (mode == 2) value = juce::String(ratchets[i]) + " HITS";
            else if (mode == 3 || arpScreen) {
                const int absolute = std::clamp(60 + root + 12 * levelsOctave.load() +
                                                levelScaleSemitone(levelsScale.load(), i), 0, 127);
                value = juce::String(roots[absolute % 12]) + juce::String(absolute / 12 - 1) + (i == 0 ? " ROOT" : "");
            } else if (mode == 4) value = chordNames[i];
            else if (mode == 5) {
                const int chordIndex = i % 8;
                if (chordIndex < progression.count) {
                    const auto& chord = harmony::chords[progression.chords[chordIndex]];
                    value = root == 0 ? juce::String(chord.reference) :
                        juce::String(roots[(root + chord.root) % 12]) + chord.suffix;
                    if (i >= 8) value += " INV";
                } else value = "-";
            }
            else value = patternNames[i];
            text(juce::String(i + 1), x+3, y+1, 19, 10, 8, selected ? accent : dim);
            text(value, x+3, y+10, cellW-6, 13, 9, selected ? juce::Colours::white :
                 hasChord ? fg : dim, juce::Justification::centred);
        }
        // Pad grid ends at y=208; reserve the clear row beneath it for status.
        // No diagnostic counters on this performance screen.
        text(mode == 5 ? "B1 STRUM " + juce::String(progressionStrumDown.load() ? "DOWN" : "UP") +
                          "  |  FADER " + juce::String(progressionStrum.load() * 100 / 127) + "%  |  WHEEL / +/- BROWSE"
                       : arpScreen ? "HOLD PADS   |   WHEEL: RATE 1/" +
                           juce::String(repeatIsTriplet(repeatSelection) ? repeatSelection * 2 / 3 : repeatSelection) +
                           (repeatIsTriplet(repeatSelection) ? "T" : "")
                       : mode == 3 ? "WHEEL: SCALE   |   SHIFT + WHEEL: KEY"
                       : (mode == 6 ? "HOLD PAD: LOOP PATTERN" : "PLAY PADS: PERFORM / RECORD TO PIANO ROLL"),
             9, 214, 302, 11, 8, blue, juce::Justification::centred);
    } else if (pg == 0) {
        // Selected pad overview: waveform, actual slice/trim boundaries, then filename.
        const juce::Rectangle<float> wavePanel(7.f, 70.f, 306.f, 77.f);
        g.setGradientFill(juce::ColourGradient(juce::Colour(0xff171b24), 160.f, 105.f,
                                             juce::Colour(0xff090a0f), 307.f, 140.f, true));
        g.fillRoundedRectangle(wavePanel, 7.f);
        g.setColour(mainRed.withAlpha(.26f));
        g.drawRoundedRectangle(wavePanel.expanded(1.3f), 8.f, 1.5f);
        g.setColour(mainRed);
        g.drawRoundedRectangle(wavePanel, 7.f, 1.2f);
        const auto instrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]);
        const bool showSample = !instrument && selectedSample && selectedSample->frames() > 0;
        constexpr int waveX = 43, waveW = 264;
        if (instrument) {
            text(instrumentDisplayName(*instrument) + "  /  " +
                     opensampl_instruments::presetName(instrument->type, size_t(instrument->presetIndex)),
                 18, 79, 284, 25, 17, fg, juce::Justification::centred);
            text("SLIDER OUTPUT " + juce::String(juce::roundToInt(
                     instrument->controls[opensampl_instruments::outputControl] * 100.f)) + "%",
                 16, 110, 288, 13, 10, accent, juce::Justification::centred);
            text("SHIFT + SAMPLE SELECT  INSTRUMENTS", 16, 127, 288, 12, 9, dim,
                 juce::Justification::centred);
        } else if (showSample) {
            const auto& pcm = selectedSample->stereo;
            const size_t frames = selectedSample->frames();
            const float padGain = std::clamp(slot.gain.load(), 0.f, 2.f);
            constexpr float faderTop = 78.f, faderBottom = 124.f;
            const float faderY = faderBottom - (faderBottom - faderTop) * opensampl_fader::position(padGain);
            const int unityY = int(faderBottom - (faderBottom - faderTop) * opensampl_fader::position(1.f));
            g.setColour(line);
            g.fillRoundedRectangle(23.f, faderTop, 4.f, faderBottom - faderTop, 2.f);
            g.drawHorizontalLine(unityY, 17.f, 33.f);
            g.setColour(accent);
            g.fillRoundedRectangle(23.f, faderY, 4.f, faderBottom - faderY, 2.f);
            g.setColour(fg);
            g.fillRoundedRectangle(17.f, faderY - 2.5f, 16.f, 5.f, 1.5f);
            text(padGain <= 0.f ? "-INF" : juce::String(20.f * std::log10(padGain), 1) + "dB", 8, 130, 34, 13, 8, dim,
                 juce::Justification::centred);
            constexpr float waveMid = 102.0f, waveHalf = 27.0f;
            g.setColour(line);
            g.drawHorizontalLine(int(waveMid),float(waveX),float(waveX+waveW));
            for (int x=0; x<waveW; ++x) {
                const size_t from = size_t((uint64_t(x)*frames)/waveW);
                const size_t to = std::max(from+1,size_t((uint64_t(x+1)*frames)/waveW));
                float peak = 0.0f;
                const size_t stride = std::max<size_t>(1,(to-from)/20);
                for (size_t f=from; f<std::min(to,frames); f+=stride)
                    peak = std::max(peak,std::max(std::abs(pcm[2*f]),std::abs(pcm[2*f+1])));
                // Serato-inspired spectral-color presentation: bright transients
                // and a distinct gradient make the sample shape easier to read.
                const float hue = std::clamp(0.66f - 0.60f * peak, 0.04f, 0.66f);
                g.setColour(juce::Colour::fromHSV(hue, 0.82f, 0.55f + 0.45f * peak, 1.0f));
                g.drawVerticalLine(waveX+x,waveMid-waveHalf*peak,waveMid+waveHalf*peak);
            }
            const float start = slot.start.load(), end = slot.end.load();
            const auto markerX = [](float pos) { return waveX + int(std::clamp(pos, 0.f, 1.f) * (waveW - 1)); };
            const bool manualOverview = manualChopMode.load() && manualChopSource.load() >= 0 && manualSourceSample == selectedSample;
            // Manual mode has one shared boundary per chop, not additional
            // trim markers inside the user's slices.
            if (!manualOverview) {
                g.setColour(accent);
                g.drawVerticalLine(markerX(start),74,130);
                g.drawVerticalLine(markerX(end),74,130);
            }
            const int count = manualOverview ? manualSliceCount.load() : std::clamp(slot.chopCount.load(),2,16);
            if (manualOverview) {
                const int selected = slots[size_t(manualChopSource.load())].chopMarker.load();
                for (int i = 0; i < count; ++i) {
                    g.setColour(i == selected ? juce::Colours::white : juce::Colour(0xfff4c0c0));
                    g.drawVerticalLine(markerX(manualSliceStarts[size_t(i)].load()),79,125);
                }
            } else {
                bool customChops = count != 16;
                for (int i=1; i<count && !customChops; ++i)
                    customChops = std::abs(slot.chopPositions[size_t(i)]-float(i)/16.0f)>0.0001f;
                if (customChops) for (int i=1;i<count;++i) {
                    const float pos = start+(end-start)*slot.chopPositions[size_t(i)];
                    g.setColour(i==slot.chopMarker.load()?juce::Colours::white:juce::Colour(0xfff4c0c0));
                    g.drawVerticalLine(markerX(pos),79,125);
                }
            }
            // Position is updated by the audio thread each rendered block.
            const float playback = manualChopMode.load() ? chopPlaybackPosition()
                : padPlayhead[size_t(pad)].load(std::memory_order_relaxed);
            if (playback >= 0.0f) {
                const int px = markerX(playback);
                g.setColour(juce::Colours::white);
                g.fillRect(px - 1, 72, 2, 59);
                juce::Path playheadTriangle;
                playheadTriangle.addTriangle(float(px - 4), 72.0f, float(px + 4), 72.0f, float(px), 78.0f);
                g.fillPath(playheadTriangle);
            }
        } else {
            for (int x = 11; x < 309; ++x) {
                const float distance = std::abs(x - 160.f);
                if (distance < 58.f) continue;
                const float fade = std::min(1.f, (distance - 58.f) / 24.f) * std::min(1.f, (151.f - distance) / 16.f);
                const float height = fade * (2.f + 18.f * std::abs(std::sin(x * .13f) * std::cos(x * 1.83f)));
                g.setColour(juce::Colour(0xff304052).withAlpha(.20f + .35f * fade));
                g.drawVerticalLine(x, 108.f - height, 108.f + height);
            }
            g.setColour(juce::Colour(0xffadb7cc));
            mainFolder(151.f, 81.f, 1.f);
            g.setColour(juce::Colour(0xffced5df));
            g.drawLine(129.f, 85.f, 129.f, 79.f, 1.f);
            g.drawLine(129.f, 79.f, 134.f, 79.f, 1.f);
            g.drawLine(191.f, 85.f, 191.f, 79.f, 1.f);
            g.drawLine(191.f, 79.f, 186.f, 79.f, 1.f);
            text("NO SAMPLE LOADED", 55, 100, 210, 25, 14, mainWhite, juce::Justification::centred);
            g.setColour(juce::Colour(0xff291119));
            g.fillRoundedRectangle(127.f, 128.f, 66.f, 14.f, 4.f);
            g.setColour(mainRed.withAlpha(.8f));
            g.drawRoundedRectangle(127.f, 128.f, 66.f, 14.f, 4.f, 1.f);
        }
        const auto fineTrimLabel = [&] {
            const int frames = int(selectedSample->frames());
            const int first = trimMarkerFrame(std::clamp(slot.start.load(), 0.f, 1.f), frames, true);
            const int last = std::clamp(trimMarkerFrame(slot.end.load(), frames, false), first + 1, frames);
            return "IN " + juce::String(first) + "   OUT " + juce::String(last) + "   FRAMES";
        };
        if (!instrument)
            text(showSample && shiftHeld.load() ? fineTrimLabel() : sample,
                 showSample ? waveX : 13, showSample ? 131 : 128, showSample ? waveW : 294, 14, 9,
                 selectedSample ? fg : dim, juce::Justification::centred);
        mainGradient({7.f, 150.f, 306.f, 70.f}, 6.f, 0xff14151c, 0xff030305);
        g.setColour(juce::Colour(0xff282d36));
        g.drawRoundedRectangle(7.f, 150.f, 306.f, 70.f, 6.f, 1.f);
        g.setColour(mainRed.withAlpha(.6f));
        g.drawVerticalLine(120, 154.f, 216.f);
        g.drawVerticalLine(196, 154.f, 216.f);
        for (int i=0;i<16;++i) {
            // Four-by-four square pad matrix, centered on the 320px screen.
            // Keep its original 153..219 vertical bounds and the footer clear.
            using namespace opensampl_remote;
            const int x = homePadX + (i % 4) * padStride;
            const int y = homePadY + (3 - i / 4) * padStride;
            const bool loaded = bool(std::atomic_load(&slots[size_t(bank*16+i)].sample));
            const bool selected = i == pad % 16;
            const juce::Rectangle<float> key {float(x), float(y), float(padSide), float(padSide)};
            if (selected) {
                g.setColour(mainRed.withAlpha(.30f));
                g.fillRoundedRectangle(key.expanded(1.3f), 4.f);
            }
            mainGradient(key, 3.f, selected ? 0xffe4314a : loaded ? 0xff303445 : 0xff21242c,
                         selected ? 0xff5c091b : 0xff08090c);
            g.setColour(selected ? juce::Colour(0xffff8795) : mainRed.withAlpha(loaded ? .95f : .65f));
            g.drawRoundedRectangle(key.reduced(.5f), 3.f, 1.f);
            text(juce::String(i + 1), x, y, padSide, padSide, 9,
                 selected || loaded ? fg : juce::Colour(0xffc0c7d5), juce::Justification::centred);
            if (loaded) {
                g.setColour(blue);
                g.fillEllipse(float(x + padSide - 4), float(y + 2), 2.0f, 2.0f);
            }
        }
        const auto percentText = [](int percent) {
            return percent < 0 ? juce::String("--%") : juce::String(percent) + "%";
        };
        const auto resourceBar = [&](const char* label, int percent, int y, juce::Colour colour) {
            constexpr int x = 204, width = 100, barHeight = 5;
            const bool cpuIcon = label[0] == 'C';
            const float chipX = float(x + 1), chipY = float(y + 3);
            const float chipW = cpuIcon ? 7.f : 9.f;
            g.setColour(mainWhite);
            g.drawRoundedRectangle(chipX, chipY, chipW, 6.f, .8f, .9f);
            for (int pin = 0; pin < 3; ++pin) {
                const float px = chipX + 1.5f + float(pin) * (chipW - 3.f) / 2.f;
                g.drawLine(px, chipY - 1.5f, px, chipY, .8f);
                g.drawLine(px, chipY + 6.f, px, chipY + 7.5f, .8f);
            }
            if (cpuIcon) g.drawRect(chipX + 2.f, chipY + 1.8f, 3.f, 2.4f, .75f);
            text(label, x + 14, y, 34, 12, 9, mainWhite);
            text(percentText(percent), x + 50, y, 50, 12, 10, fg, juce::Justification::centredRight);
            g.setColour(juce::Colour(0xff313b47));
            g.fillRoundedRectangle(float(x), float(y + 14), float(width), float(barHeight), 2.f);
            if (percent > 0) {
                g.setColour(colour);
                g.fillRoundedRectangle(float(x), float(y + 14), float(std::clamp(percent, 0, width)), float(barHeight), 2.f);
            }
        };
        const int cpu = mainCpuPercent.load(std::memory_order_relaxed);
        resourceBar("CPU", cpu, 163, cpu >= 85 ? juce::Colour(0xffed7b65) : juce::Colour(0xff75b9e9));
        resourceBar("MEM", mainMemoryPercent.load(std::memory_order_relaxed), 187, juce::Colour(0xff83d8a4));

        const auto meter = meters[size_t(sequenceMeter[size_t(activePattern.load())].load())];
        const auto green = juce::Colour(0xff83d8a4);
        const bool fullLevel = fullLevelEnabled.load(std::memory_order_relaxed);
        text("TIME SIGNATURE", 16, 151, 69, 12, 8, dim);
        text(juce::String(meter.beats) + "/" + juce::String(meter.unit), 16, 162, 65, 25, 22, fg);
        mainGradient({12.f, 190.f, 68.f, 15.f}, 3.f, fullLevel ? 0xff224436 : 0xff2a2d38, 0xff0e1015);
        g.setColour(fullLevel ? green : mainWhite);
        g.drawEllipse(15.f, 194.f, 6.f, 6.f, .95f);
        g.drawLine(18.f, 197.f, 20.f, 195.f, .9f);
        text(fullLevel ? "FULL LEVEL ON" : "FULL LEVEL OFF", 23, 190, 55, 15, 7.5f,
             fullLevel ? green : mainWhite, juce::Justification::centred);
        text("SHIFT+PAD 5", 16, 207, 67, 11, 8, dim);
        const bool quantize = recordQuantizeEnabled.load(std::memory_order_relaxed);
        bool timeCorrection;
        {
            std::lock_guard<std::mutex> lock(editMutex);
            timeCorrection = midiEditor.quantizeTicks != 0;
        }
        const auto statusBadge = [&](const char* name, bool on, int y) {
            mainGradient({83.f, float(y), 31.f, 15.f}, 3.f, on ? 0xff224436 : 0xff2a2d38, 0xff0e1015);
            g.setColour(on ? green : mainWhite);
            const float dy = float(y);
            g.drawEllipse(87.f, dy + 4.f, 7.f, 7.f, .95f);
            if (name[0] == 'T') {
                g.drawLine(90.5f, dy + 5.f, 90.5f, dy + 7.5f, 1.f);
                g.drawLine(90.5f, dy + 7.5f, 93.f, dy + 7.5f, 1.f);
            } else g.drawLine(91.5f, dy + 9.f, 94.f, dy + 11.5f, .9f);
            text(name, 96, y, 16, 15, 9, on ? green : mainWhite, juce::Justification::centred);
        };
        statusBadge("Q", quantize, 171);
        statusBadge("TC", timeCorrection, 190);
    } else if (pg == 1) {
        const char* tabs[] = {"TRIM","CHOP","PAD","TUNE","ENV","EQ","LFO","STRETCH","LOOP","STEMS"};
        const int tab = editTab.load(), ctl = editControl.load();
        if (tab >= 10) {
            const bool bits = tab == 10;
            text(bits ? "Bit Reduce" : tab == 11 ? "Channels" : "Articulations", 13, 74, 294, 25, 20, fg);
            text(sample, 13, 104, 294, 18, 11, dim);
            if (tab == 12) {
                static constexpr const char* modes[] = {"Off", "Retrigger", "Hold Stutter", "Velocity Repeat"};
                const juce::String labels[] = {"MODE", "HITS / BEAT", "MAX HITS"};
                const juce::String values[] = {modes[slot.articulation.load()],
                    juce::String(opensampl_sample_pad::repeatsPerBeat[size_t(slot.articulationRate.load())]),
                    juce::String(slot.articulationHits.load())};
                for (int i = 0; i < 3; ++i) {
                    const int x = 11 + i * 100;
                    box(x, 140, 97, 58, ctl == i ? opensampl_popup::selected : panel);
                    text(labels[i], x + 3, 145, 91, 14, 9, ctl == i ? accent : dim, juce::Justification::centred);
                    text(values[i], x + 3, 164, 91, 23, 13, fg, juce::Justification::centred);
                }
                text("WHEEL SELECT  /  FADER OR SHIFT+WHEEL SET", 11, 214, 299, 18, 9, dim, juce::Justification::centred);
            } else {
                const char* channels[] = {"Sum L + R", "Left Only", "Right Only"};
                box(12, 133, 296, 58, panel);
                text(bits ? juce::String(sampleBitDepth) + " bit" : juce::String(channels[sampleChannelMode]),
                     17, 140, 286, 43, 23, accent, juce::Justification::centred);
                const auto status = sampleEditStatusFor(bits ? SampleEditAction::BitDepth : SampleEditAction::Channels);
                text(status.isNotEmpty() ? status : "WHEEL OR FADER SET  /  B3 APPLY",
                     15, 209, 290, 21, 10, dim, juce::Justification::centred);
            }
            return;
        }
        constexpr int largeTabWidths[] = {30, 32, 27, 31, 27, 24, 29, 46, 31, 33};
        int tabX = 5;
        for (int i=0;i<10;++i) {
            const int width = (largeLegend ? largeTabWidths[i] : 31) - 1;
            box(tabX, 69, width, 14, i == tab ? (largeLegend ? opensampl_popup::selected : accent) : panel);
            text(tabs[i], tabX, 70, width, 12, i == 7 && !largeLegend ? 6.8f : 8.2f,
                 fg, juce::Justification::centred);
            tabX += width + 1;
        }
        if (tab == 9) {
            drawStems(g, sample);
            return;
        }
        if (tab == 5) {
            std::array<std::atomic<float>, 20> parameters;
            const auto values = sampleEq6Parameters(unsigned(pad));
            for (size_t i = 0; i < values.size(); ++i) parameters[i].store(values[i]);
            drawEq6Editor(parameters, sampleEq6Parameter, accent, true);
            text("FADER: VALUE", 20, 211, 284, 12, 9, dim, juce::Justification::centred);
            return;
        }
        text(sample, 10, 84, tab == 1 ? 134 : 300, 19, 11, selectedSample ? fg : dim);
        if (tab == 1) {
            static constexpr const char* modes[] = {"MANUAL", "REGIONS", "THRESHOLD"};
            const int activeMode = thresholdChopMode ? 2 : manualChopMode.load() ? 0 : 1;
            for (int mode = 0; mode < 3; ++mode) {
                const int x = 148 + mode * 54;
                if (mode == activeMode)
                    box(x, 87, 51, 14, opensampl_popup::selected, true);
                text(modes[mode], x, 87, 51, 14, 8, mode == activeMode ? fg : dim,
                     juce::Justification::centred);
            }
        }
        const bool chopManual = tab == 1 && manualChopMode.load();
        const bool chopThreshold = tab == 1 && thresholdChopMode;
        std::array<size_t, 17> displayedChopFrames {};
        const int playableChopSlices = tab != 1 || !selectedSample ? 0 : chopManual ? manualSliceCount.load() :
            automaticChopFrames(unsigned(pad), *selectedSample, chopThreshold ? &thresholdBoundaries : nullptr,
                                displayedChopFrames);
        box(8,105,304,87,panel);
        if (selectedSample && selectedSample->frames()>0) {
            using opensampl_sample_edit::waveformColumns;
            const size_t frames = selectedSample->frames();
            const float zoom = tab <= 1 ? std::clamp(slot.zoom.load(), 1.f, 16.f) : 1.f;
            double start = slot.start.load(), end = slot.end.load();
            if (tab == 0) {
                const auto [first, last] = trimMarkerRange(float(start), float(end), int(frames));
                start = double(first) / frames;
                end = double(last) / frames;
            }
            const double centre = tab == 0 ? (trimFocusEnd.load() ? end : start) : (start + end) * .5;
            const float span = 1.f / zoom;
            const double viewStart = tab == 1 ? chopViewStart(unsigned(pad), span) :
                std::clamp(centre - span * .5, 0., 1. - span);
            const double viewEnd = std::min(1., viewStart + span);
            const opensampl_sample_edit::WaveformView view {viewStart, viewEnd};
            const auto& peaks = sampleEditWaveform(selectedSample, view);
            constexpr int waveX = 13, waveRight = waveX + waveformColumns - 1;
            const auto marker = [&](double at) { return waveX + view.column(at); };
            const int beginX = marker(start), endX = marker(end);
            g.setColour(line);
            g.drawHorizontalLine(149, waveX, waveRight + 1);
            for (int x = 0; x < waveformColumns; ++x) {
                const float peak = peaks[size_t(x)];
                const float hue = std::clamp(.66f - .60f * peak, .04f, .66f);
                const double position = viewStart + (viewEnd - viewStart) * (x + .5) / waveformColumns;
                const bool inTrim = tab != 0 || (position >= start && position < end);
                g.setColour(inTrim ? juce::Colour::fromHSV(hue, .82f, .55f + .45f * peak, 1.f)
                                   : dim.withAlpha(.55f));
                g.drawVerticalLine(waveX + x, 149.f - 38.f * peak, 149.f + 38.f * peak);
            }
            if (!(tab == 1 && manualChopMode.load())) {
                const auto drawTrimEdge = [&](int x, bool focus) {
                    if (x < waveX || x > waveRight) return;
                    g.setColour(focus ? accent : fg);
                    g.fillRect(x, 108, focus ? 2 : 1, 81);
                };
                drawTrimEdge(beginX, tab == 0 && ctl == 0);
                drawTrimEdge(endX, tab == 0 && ctl == 1);
            }
            if (tab == 4 && !std::atomic_load(&slot.keygroup)) {
                // Draw the pad envelope over the playable region in source-frame
                // coordinates. Tuning and varispeed change how fast it is heard.
                const auto [first, last] = trimMarkerRange(float(start), float(end), int(frames));
                const bool reverse = slot.reverse.load();
                const double speed = selectedSample->rate * slot.stretch.load() *
                    std::exp2((slot.pitch.load() + slot.fineTune.load() / 100.) / 12.);
                const float attack = slot.attack.load(), decay = slot.decay.load(), sustain = slot.sustain.load();
                const float release = slot.release.load();
                const bool loop = slot.loop.load();
                const int x0 = marker(double(first) / frames);
                const int x1 = marker(double(last) / frames);
                juce::Path envelope;
                const int points = std::max(2, x1 - x0);
                for (int i = 0; i <= points; ++i) {
                    const double t = double(i) / points;
                    const double at = first + (reverse ? 1. - t : t) * (last - first);
                    const double played = t * (last - first);
                    const float level = opensampl_sample_pad::envelopeLevel(played / speed, attack, decay, sustain) *
                        opensampl_sample_pad::releaseTail(last - first - played, speed, 1., release, loop);
                    const float x = float(waveX + at / frames * (waveformColumns - 1));
                    const float y = 187.f - 76.f * level;
                    if (i == 0) envelope.startNewSubPath(x, y);
                    else envelope.lineTo(x, y);
                }
                g.setColour(juce::Colour(0xffffd45a));
                g.strokePath(envelope, juce::PathStrokeType(2.f));
            }
            if (chopManual) {
                const int count = playableChopSlices;
                const int selected = chopMarkerSelected.load() ? slot.chopMarker.load() : -1;
                const bool right = chopFocusRight.load();
                const auto drawEdge = [&](float position, bool focused) {
                    const int x = marker(position);
                    g.setColour(focused ? juce::Colours::white : juce::Colour(0xfff4c0c0));
                    if (x >= 13 && x <= 306) g.drawVerticalLine(x, 115, 185);
                };
                for (int i = 0; i < count; ++i) {
                    const float start = manualSliceStarts[size_t(i)].load();
                    const float end = manualSliceEnds[size_t(i)].load();
                    const bool sharedStart = i > 0 && start == manualSliceEnds[size_t(i - 1)].load();
                    drawEdge(start, (!right && selected == i) || (right && sharedStart && selected == i - 1));
                    if (i + 1 == count || end != manualSliceStarts[size_t(i + 1)].load())
                        drawEdge(end, right && selected == i);
                }
            } else if (tab == 1 && playableChopSlices > 0) {
                const int focus = chopMarkerSelected.load() ? slot.chopMarker.load() + int(chopFocusRight.load()) : -1;
                for (int i = 0; i <= playableChopSlices; ++i) {
                    if (i != focus && (i == 0 || i == playableChopSlices)) continue;
                    const int x = marker(float(double(displayedChopFrames[size_t(i)]) / frames));
                    g.setColour(i == focus ? juce::Colours::white :
                                juce::Colour(chopThreshold ? 0xffffa26f : 0xfff4c0c0));
                    if (x >= 13 && x <= 306) g.drawVerticalLine(x, 115, 185);
                }
            }
            // Follow the audio engine's actual pad playback position in Sample Edit.
            // Respect the current TRIM zoom viewport; hide the cursor when offscreen.
            const float playback = tab == 1 ? chopPlaybackPosition() :
                padPlayhead[size_t(pad)].load(std::memory_order_relaxed);
            if (playback >= viewStart && playback <= viewEnd) {
                const int px = marker(playback);
                if (px >= 13 && px <= 306) {
                    g.setColour(juce::Colours::white);
                    g.fillRect(px - 1, 107, 2, 83);
                    juce::Path playbackPointer;
                    playbackPointer.addTriangle(float(px - 4), 107.0f,
                                                float(px + 4), 107.0f,
                                                float(px), 113.0f);
                    g.fillPath(playbackPointer);
                }
            }
        } else text("NO SAMPLE LOADED",18,120,284,44,12,dim,juce::Justification::centred);
        if (tab == 0) {
            const bool hasSample = selectedSample && selectedSample->frames() > 0;
            const auto [first, last] = hasSample ?
                trimMarkerRange(slot.start.load(), slot.end.load(), int(selectedSample->frames())) :
                std::pair{0, 0};
            static constexpr const char* labels[] = {"START", "END", "ZOOM"};
            for (int i = 0; i < 3; ++i) {
                const int x = 8 + i * 102;
                const bool focused = ctl == i;
                const int frame = i == 0 ? first : last;
                box(x, 193, 100, 33, focused ? opensampl_popup::selected : panel);
                text(labels[i], x, 194, 100, 10, 8.5f, focused ? fg : dim,
                     juce::Justification::centred);
                const auto value = !hasSample ? juce::String("-") : i == 2 ?
                    juce::String(slot.zoom.load(), 1) + "x" :
                    juce::String(double(frame) / selectedSample->rate, 4) + " s";
                text(value, x, 203, 100, 13, 11.f, fg, juce::Justification::centred);
                if (hasSample) {
                    const auto detail = i != 2 ? "FRAME " + juce::String(frame) :
                        trimFocusEnd.load() ? juce::String("AT END") : juce::String("AT START");
                    text(detail, x, 215, 100, 10, 8.f, dim, juce::Justification::centred);
                }
            }
            auto status = sampleEditStatusFor(shiftHeld.load() ? SampleEditAction::Crop : SampleEditAction::Normalize);
            if (status.isEmpty()) status = sampleEditStatusFor(shiftHeld.load() ? SampleEditAction::Normalize : SampleEditAction::Crop);
            const auto guide = !hasSample ? juce::String("CHOOSE A PAD WITH A SAMPLE") :
                juce::String("WHEEL SELECT  /  FADER SET  /  SHIFT+TURN FINE");
            text(status.isNotEmpty() ? status : guide, 9, 227, 302, 12, 9.f,
                 status.isNotEmpty() ? accent : dim, juce::Justification::centred);
            return;
        }
        juce::String labels[4], values[4];
        juce::String chopGuide;
        if(tab==1) {
            labels[0] = "START"; labels[1] = "END";
            labels[2] = chopThreshold ? "SENSITIVITY" : "SLICES";
            labels[3] = chopThreshold ? "SLICES" : "SLICE";
            const int slice = std::clamp(slot.chopMarker.load(), 0, std::max(0, playableChopSlices - 1));
            const bool manualSlice = chopManual && playableChopSlices > 0;
            if (selectedSample) {
                values[0] = juce::String((manualSlice ? manualSliceStarts[size_t(slice)].load() : slot.start.load()) * 100, 1) + "%";
                values[1] = juce::String((manualSlice ? manualSliceEnds[size_t(slice)].load() : slot.end.load()) * 100, 1) + "%";
            }
            values[2] = chopThreshold ? juce::String(thresholdSensitivity) + "%" :
                juce::String(chopManual ? playableChopSlices : slot.chopCount.load());
            values[3] = chopMarkerSelected.load() && playableChopSlices ?
                juce::String(slice + 1) + " / " + juce::String(playableChopSlices) :
                chopThreshold ? juce::String(playableChopSlices) : juce::String("NONE");
            if (!selectedSample) chopGuide = "CHOOSE A SAMPLE";
            else if (chopManual && playableChopSlices == 0) chopGuide = "PAD 1 STARTS";
            else if (chopThreshold && playableChopSlices == 1) chopGuide = "NO CUTS  /  RAISE SENS";
            else if (chopThreshold && !playableChopSlices) chopGuide = "CHECKING TRANSIENTS";
            else if (!playableChopSlices) chopGuide = "WIDEN TRIM OR USE FEWER SLICES";
            else if (notice.load() == 2) chopGuide = chopManual && manualChopAssignError ?
                manualChopAssignError : "COULD NOT ASSIGN";
            else if (chopManual && playableChopSlices < 16 && !recording.load())
                chopGuide = manualChopRunning.load() ? "PAD " + juce::String(playableChopSlices + 1) + " SETS CUT" :
                    "PAD " + juce::String(playableChopSlices) + " RESUMES";
            else chopGuide = "PAD SELECT  /  B3 ASSIGN";
        } else if(tab==2) {
            labels[0]="PLAY MODE"; values[0]=slot.gated.load()?"PAD HOLD":"ONE SHOT";
            labels[1]="MUTE GROUP";
            const int group = slot.muteGroup.load();
            values[1]=group > 0 ? juce::String(group) : juce::String("OFF");
            labels[3] = "VOICE MODE"; values[3] = slot.mono.load() ? "MONO" : "POLY";
            labels[2] = "LINK TO";
            const int target = slot.linkedPad.load();
            values[2] = target < 0 ? juce::String("OFF") :
                juce::String::charToString(juce::juce_wchar('A' + target / 16)) + juce::String(target % 16 + 1);
        } else if(tab==3) {
            labels[0]="PITCH";labels[1]="REVERSE";labels[2]="FINE";
            values[0]=juce::String(slot.pitch.load())+" ST";
            values[1]=slot.reverse.load()?"ON":"OFF";
            values[2]=juce::String(slot.fineTune.load(),0)+"ct";
            labels[3] = "KEY / BPM";
            const bool matches = selectedSample && selectedSample == analyzedSample &&
                analyzedStart == slot.start.load() && analyzedEnd == slot.end.load();
            if (!matches) values[3] = "-";
            else if (tuneAnalysis.valid()) values[3] = "ANALYZING";
            else {
                static constexpr const char* notes[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
                using Tonality = opensampl_sample_analysis::Result::Tonality;
                juce::String key = analyzedTune.root >= 0 ? notes[analyzedTune.root] : "?";
                if (analyzedTune.tonality == Tonality::Major) key += " Maj";
                if (analyzedTune.tonality == Tonality::Minor) key += " Min";
                values[3] = key + " / " + (analyzedTune.bpm > 0 ? juce::String(analyzedTune.bpm) : juce::String("?"));
            }
        } else if(tab==4) {
            labels[0]="ATTACK";labels[1]="DECAY";labels[2]="SUSTAIN";labels[3]="RELEASE";
            values[0]=juce::String(slot.attack.load(),2)+"s";values[1]=juce::String(slot.decay.load(),2)+"s";
            values[2]=juce::String(slot.sustain.load()*100,0)+"%";values[3]=juce::String(slot.release.load(),2)+"s";
        } else if (tab == 6 && sampleLfoTiming) {
            labels[0] = "RATE MODE"; labels[1] = "PHASE";
            values[0] = slot.modDivision.load() ? "SYNC" : "HZ";
            values[1] = slot.modFree.load() ? "FREE" : "RETRIGGER";
        } else if(tab==6) {
            constexpr const char* shapes[] = {"SINE", "TRIANGLE", "SQUARE"};
            constexpr const char* targets[] = {"PITCH", "LEVEL", "PAN", "CUTOFF"};
            const int target = slot.modTarget.load();
            labels[0] = "RATE"; labels[1] = "DEPTH"; labels[2] = "SHAPE"; labels[3] = "TARGET";
            const int division = slot.modDivision.load();
            values[0] = division ? juce::String(opensampl_sample_lfo::divisions[division - 1])
                                 : juce::String(slot.modRate.load(), 1) + "Hz";
            const float depth = slot.modDepth.load();
            values[1] = target == opensampl_sample_lfo::Pitch ? juce::String(depth, 1) + "ST"
                : juce::String(depth * (100.f / 12.f), 0) + "%";
            values[2] = shapes[slot.modShape.load()];
            values[3] = targets[target];
        } else if(tab==7) {
            if (sampleStretchMode == SampleStretchMode::Varispeed) {
                labels[0]="SPEED"; values[0]=juce::String(slot.stretch.load(),2)+"x";
                labels[1]="MODE"; values[1]="VARISPEED";
            } else if (sampleStretchMode == SampleStretchMode::Encoder) {
                labels[0]="LENGTH"; values[0]=juce::String(sampleStretchPercent)+"%";
                labels[1]="MODE"; values[1]="LENGTH";
                if (selectedSample) {
                    labels[2]="NEW LENGTH";
                    const double duration = selectedSample->frames() / selectedSample->rate *
                        (slot.end.load() - slot.start.load()) * sampleStretchPercent / 100.0;
                    values[2]=juce::String(duration, 2)+"s";
                }
            } else {
                static constexpr const char* keys[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
                labels[0] = "FROM BPM"; labels[1] = "TO BPM"; labels[2] = "FROM KEY"; labels[3] = "TO KEY";
                const bool analyzed = selectedSample && selectedSample == analyzedSample &&
                    analyzedStart == slot.start.load() && analyzedEnd == slot.end.load() && !tuneAnalysis.valid();
                const auto& v = slot.stretchValues;
                values[0] = v[0] ? juce::String(v[0]+29) :
                    analyzed && analyzedTune.bpm ? "AUTO " + juce::String(analyzedTune.bpm) : "AUTO";
                values[1] = v[1] < 0 ? juce::String("KEEP") : v[1] ? juce::String(v[1]+29) : "PROJ " + tempoText(bpm.load());
                values[2] = v[2] >= 0 ? juce::String(keys[v[2]]) :
                    analyzed && analyzedTune.root >= 0 ? "AUTO " + juce::String(keys[analyzedTune.root]) : "AUTO";
                values[3] = v[3] >= 0 ? juce::String(keys[v[3]]) :
                    v[3] == -2 ? "SCALE " + juce::String(keys[std::clamp(levelsRoot.load(), 0, 11)]) : "KEEP";
            }
        } else {
            labels[0]="LOOP";values[0]=slot.loop.load()?"ON":"OFF";
        }
        for(int i=0;i<4;++i) {
            const int x=8+i*78;
            if(labels[i].isNotEmpty()) {
                text(labels[i],x,195,75,13,9,i==ctl?accent:dim,juce::Justification::centred);
                text(values[i],x,208,75,15,11,fg,juce::Justification::centred);
            }
        }
        if (tab == 1) {
            text("S+ERASE  ZERO " + juce::String(chopZeroSnap ? "ON" : "OFF"), 148, 225, 88, 12, 8.5f,
                 chopZeroSnap ? accent : dim, juce::Justification::centredRight);
            text("ZOOM " + juce::String(slot.zoom.load(), 1) + "x", 238, 225, 72, 12, 8.5f,
                 accent, juce::Justification::centredRight);
        }
        juce::String guide = "WHEEL SELECT  /  FADER SET";
        if (tab == 1) guide = chopGuide;
        else if (tab == 2) {
            guide = "IN " + juce::String(juce::roundToInt(slot.fadeIn.load() * 100.f)) + "%  /  OUT " +
                juce::String(juce::roundToInt(slot.fadeOut.load() * 100.f)) + "%  /  " +
                padColours[size_t(slot.padColour.load())].name + "  /  GLIDE " +
                (slot.portamentoMs.load() ? juce::String(slot.portamentoMs.load()) + " ms" : juce::String("OFF"));
        } else if (tab == 3) {
            guide = sampleEditStatusFor(SampleEditAction::Pitch);
            if (guide.isEmpty()) guide = sliceTune ? "SLICE TUNING  /  B3 BACK TO CHOP" :
                "PAD TUNING  /  B3 RENDER PITCH";
        } else if (tab == 7) {
            guide = sampleEditStatusFor(SampleEditAction::Stretch);
            if (guide.isEmpty()) {
                const bool analyzing = tuneAnalysis.valid() && selectedSample && analyzedSample == selectedSample &&
                    analyzedStart == slot.start.load() && analyzedEnd == slot.end.load();
                guide = analyzing ? "DETECTING KEY AND BPM..." :
                    sampleStretchMode == SampleStretchMode::Encoder ? "TURN LENGTH  /  PUSH BPM MODE" :
                    sampleStretchMode == SampleStretchMode::TempoKey ? "TURN FIELD  /  PUSH LENGTH MODE" :
                    "PUSH LENGTH MODE  /  SHIFT+B2 MODE";
            }
        }
        text(guide, 9, 225, tab == 1 ? 138 : 305, 12, 8.5f, dim);
    } else if (pg == 2) {
        const bool piano = fromStudio ? studioView.load() == 3 : gridMode.load() != 0;
        box(9,68,302,15,panel);
        text(piano ? "PIANO ROLL" : "DRUM GRID",12,68,110,15,10,accent);
        // The edit cursor can scroll independently of the transport. Always show its bar.
        const int editTick = fromStudio ? 0 : std::max(0, gridCursor.load());
        const auto meter = meters[size_t(fromStudio ? studioMeter.load() : unsigned(sequenceMeter[size_t(activePattern.load())].load()))];
        const int ticksPerBar = fromStudio ? std::max(16u, studioPatternLength.load() / 16) : sequenceBarTicks(activePattern.load()) / 16;
        const int editBar = editTick / ticksPerBar + 1;
        const int editBeat = (editTick % ticksPerBar) / (256 / meter.unit) + 1;
        // Keep sequence length in its own wide, explicit field. The global header
        // already displays BPM; combining both in a 77px slot hid the bar count.
        text(juce::String(editBar) + ":" + juce::String(editBeat) + "   " +
             juce::String(meter.beats) + "/" + juce::String(meter.unit),119,68,79,15,9,accent,juce::Justification::centred);
        const int patternBars = fromStudio ? 1 : sequenceBars[size_t(activePattern.load())].load();
        text("LEN " + juce::String(patternBars) + (patternBars == 1 ? " BAR" : " BARS"),192,68,115,15,10,fg,juce::Justification::centredRight);
        // Always-visible recording quantization status and division.
        int q = 16;
        { std::lock_guard<std::mutex> lock(editMutex); q = midiEditor.quantizeTicks; }
        const juce::String quantLabel = "REC " + juce::String(recordQuantizeEnabled.load() ? "ON" : "OFF")
            + (q ? "  TC 1/" + juce::String(midi_grid::divisionLabel(q)) + (q < 0 ? "T" : "") :
                   juce::String("  TC OFF"));
        text(quantLabel,10,215,145,10,8,recordQuantizeEnabled.load()?accent:dim);
        const auto tool = gridTool.load();
        const char* gesture = tool == gridCutTool ? "PUSH CUT  |  SHIFT+TURN ROW" :
            piano && tool == gridDrawTool ? "PUSH DRAW  |  HOLD+TURN LENGTH" :
            tool == gridMoveTool ? "TURN MOVE   |   SHIFT+TURN FINE   |   B1 CLEAR" :
            tool == gridLengthTool ? "SHIFT+TURN LENGTH   |   B1 CLEAR" :
            tool == gridPanTool ? "K1 / TURN PAN   |   SHIFT+TURN ROW" :
            "PUSH SELECT  |  SHIFT+PUSH MULTI  |  SHIFT+ERASE CLEAR";
        if (opensampl_display::largeText) {
            g.setColour(juce::Colour(0xff1d2228));
            g.fillRect(0, 227, 320, 13);
            text(gesture, 10, 227, 300, 13, 9, fg);
        } else {
            text(gesture, 10, 225, 300, 10, 8, dim);
        }
        const int left=53,top=85,cellW=16;
        const int visibleRows=fromStudio ? 8 : gridVisibleRows.load();
        const int cellH=128/visibleRows;
        const int pattern=activePattern.load();
        const int bankStart=activeBank.load()*16;
        const int zoom=fromStudio ? std::max(1, ticksPerBar / 16) : gridZoom.load();
        const int visibleTicks=16*zoom;
        const int startTick=fromStudio ? 0 : (gridCursor.load()/visibleTicks)*visibleTicks;
        const int focusRow=fromStudio ? int(studioNoteRow.load()) : gridRow.load();
        const bool padNotes = fromStudio ? !piano :
            !std::atomic_load(&sequenceInstruments[size_t(pattern)]);
        const auto labelsKit = std::atomic_load(&playbackSoundKits[size_t(pattern)]);
        std::lock_guard<std::mutex> gridDrawLock(editMutex);
        if (!fromStudio && tool == gridPanTool) {
            const auto selected = [pattern](const midi_grid::Note& note) { return note.pattern == pattern && note.selected; };
            const auto& notes = midiEditor.notes;
            const auto first = std::find_if(notes.begin(), notes.end(), selected);
            if (first != notes.end()) {
                const bool mixed = std::any_of(first, notes.end(), [&](const auto& note) {
                    return selected(note) && note.pan != first->pan;
                });
                const juce::String value = mixed ? "MIXED" : first->pan == 0 ? "CENTER" :
                    juce::String(first->pan < 0 ? "L " : "R ") + juce::String(std::abs(first->pan));
                text(value, 205, opensampl_display::largeText ? 214 : 225, 102, 11, 9,
                     accent, juce::Justification::centredRight);
            }
        }
        std::vector<midi_grid::Note> studioDisplayNotes;
        int highest = piano ? 60 : 0;
        if (studioNoteData) {
            for (unsigned i = 0; i < studioNoteData->count; ++i) {
                const auto& item = studioNoteData->clips[i];
                highest = std::max(highest, int(piano ? item.kind : item.track));
                if (item.position >= studioPatternLength.load()) continue;
                midi_grid::Note note;
                note.pattern = pattern;
                note.lane = item.track;
                note.pitch = item.kind;
                note.start = int(item.position / 16);
                note.fine = int(item.position % 16);
                note.durationMicro = int(item.length);
                note.velocity = item.velocity;
                studioDisplayNotes.push_back(note);
            }
        }
        // Split coincident pitches into coloured strips for the pads that actually
        // have notes on that row. A single pad gets the full row.
        const bool colourByPad = piano && !fromStudio;
        const int pitchTop = gridPitchTop.load();
        std::array<std::bitset<128>, 16> rowPads {};
        if (colourByPad) {
            for (const auto& note : midiEditor.notes) {
                const int row = pitchTop - note.pitch;
                if (row < 0 || row >= visibleRows || note.pattern != pattern || !gridShowsPad(note.lane)) continue;
                const int start = note.start * 16 + note.fine;
                const int length = note.durationMicro > 0 ? note.durationMicro : std::max(1, note.length) * 16;
                if (start < (startTick + visibleTicks) * 16 && start + length > startTick * 16)
                    rowPads[size_t(row)].set(size_t(note.lane));
            }
        }
        const int lowest = std::max(0, highest - 7);
        for(int row=0;row<visibleRows;++row) {
            const int lane=fromStudio ? lowest + row : gridLanePage.load()*8+row;
            const int pitch=fromStudio ? lowest + 7 - row : pitchTop - row;
            const int y=top+row*cellH;
            if (!fromStudio && !piano && lane >= 16) continue;
            const bool focused = row == focusRow;
            const bool accidental = piano && opensampl_grid_labels::blackKey(pitch);
            if (piano) {
                opensampl_grid_labels::drawPianoKey(g, {9, y, 42, cellH - 1}, pitch, focused);
            } else {
                using Icon = opensampl_grid_labels::DrumIcon;
                const size_t rowPad = size_t(fromStudio ? lane : bankStart + lane);
                const int icon = fromStudio ? int(Icon::Auto) : labelsKit ? (*labelsKit)[rowPad].drumIcon : slots[rowPad].drumIcon.load();
                const bool hasSound = fromStudio ? false : labelsKit ? bool((*labelsKit)[rowPad].sample) :
                    bool(std::atomic_load(&slots[rowPad].sample));
                box(9, y, 42, cellH - 1, focused ? juce::Colour(0xff43505e) : panel);
                text("P" + juce::String(lane + 1), 11, y, 22, cellH - 1, visibleRows == 16 ? 7 : 10,
                     focused ? accent : fg);
                if (icon != int(Icon::Auto) || hasSound)
                    opensampl_grid_labels::drawDrumIcon(g, icon != int(Icon::Auto) ? Icon(icon) : Icon::Sample,
                        {31.f, float(y), 17.f, float(cellH - 1)}, focused ? accent : fg);
            }
            for(int col=0;col<16;++col) {
                const int x=left+col*cellW;
                const int columnTick = startTick + col * zoom;
                const bool barBoundary = (columnTick % ticksPerBar) == 0;
                const auto shade = barBoundary ? juce::Colour(0xff3e4857) : (col % 4 == 0 ? juce::Colour(0xff303844) : panel);
                box(x, y, cellW - 1, cellH - 1, accidental ? shade.darker(.18f) : shade);
                if(barBoundary) { g.setColour(accent.withAlpha(0.7f)); g.fillRect(x,y,2,cellH-1); }
            }
            // Render musical time continuously, including the 1/16-tick microtiming
            // offset. Grid squares are guides, not snapping boundaries. At 1/256
            // zoom each fine step occupies one physical pixel on the 320px display.
            const float pixelsPerTick = float(cellW) / float(zoom);
            const float viewportLeft = float(left);
            const float viewportRight = float(left + 16 * cellW);
            const int noteHeight = cellH - 4;
            const int bandCount = colourByPad ? std::clamp(int(rowPads[size_t(row)].count()), 1, noteHeight) : 1;
            std::array<int, 128> padBands {};
            if (bandCount > 1) {
                int band = 0;
                for (size_t pad = 0; pad < padBands.size(); ++pad)
                    if (rowPads[size_t(row)][pad]) padBands[pad] = band++ % bandCount;
            }
            for (const auto& n : (fromStudio ? studioDisplayNotes : midiEditor.notes)) {
                if (n.pattern != pattern || (piano ? n.pitch != pitch : n.lane != (fromStudio ? lane : bankStart + lane)) ||
                    (colourByPad && !gridShowsPad(n.lane))) continue;
                const float start = float(n.start) + float(n.fine) / 16.0f;
                const float end = start + (n.durationMicro > 0 ? float(n.durationMicro) / 16.0f : float(std::max(1, n.length)));
                if (end <= float(startTick) || start >= float(startTick + visibleTicks)) continue;
                const float rawX0 = viewportLeft + (start - float(startTick)) * pixelsPerTick;
                const float rawX1 = viewportLeft + (end - float(startTick)) * pixelsPerTick;
                const float x0 = std::max(viewportLeft, rawX0);
                // Keep dense repeats proportional to their duration. A fixed
                // 1/32 minimum makes adjacent short hits overlap at any zoom.
                const float x1 = std::min(viewportRight, padNotes ? std::max(rawX1, x0 + 1.f) : rawX1);
                if (x1 <= x0) continue;
                const float noteWidth = x1 - x0;
                // Cool blue for quiet hits, through cyan/yellow to hot red.
                const float heat = float(std::clamp(n.velocity, 1, 127) - 1) / 126.0f;
                const juce::Colour cold(0xff247acb), mid(0xff39d8c3), warm(0xffffd45a), hot(0xfff04b43);
                const juce::Colour velocityColour = heat < 0.35f
                    ? cold.interpolatedWith(mid, heat / 0.35f)
                    : heat < 0.72f ? mid.interpolatedWith(warm, (heat - 0.35f) / 0.37f)
                                   : warm.interpolatedWith(hot, (heat - 0.72f) / 0.28f);
                const int band = colourByPad ? padBands[size_t(n.lane)] : 0;
                const int noteY = y + 2 + band * noteHeight / bandCount;
                const int height = y + 2 + (band + 1) * noteHeight / bandCount - noteY;
                const auto fill = colourByPad ? pianoPadColour(n.lane) : velocityColour;
                g.setColour(fill);
                g.fillRect(x0, float(noteY), noteWidth, float(height));
                if (colourByPad && height >= 6 && noteWidth >= 14.0f) {
                    text(pianoPadLabel(n.lane), int(std::ceil(x0)) + 1, noteY, int(noteWidth) - 3, height,
                         7, fill.contrasting());
                }
                if (!fromStudio && (n.selected || n.id == gridDrawNoteId)) {
                    g.setColour(juce::Colours::white);
                    g.drawRect(x0, float(noteY), noteWidth, float(height), 1.0f);
                }
                if (noteWidth >= 3.0f && height > 2) {
                    g.setColour(juce::Colours::black.withAlpha(0.5f));
                    g.fillRect(x1 - 1.0f, float(noteY + 1), 1.0f, float(height - 2));
                }
            }
            if(row==focusRow) {
                const int cx=fromStudio ? left : left+(gridCursor.load()-startTick)*cellW/zoom;
                g.setColour(juce::Colours::white);
                g.drawRect(cx,y,cellW,cellH-1,1);
            }
        }
        if(!fromStudio && gridSelecting.load()) {
            const int a=gridSelectAnchorTick.load(), b=gridCursor.load();
            const int r0=gridSelectAnchorRow.load();
            const int r1=piano?gridPitchTop.load()-gridRow.load():gridLanePage.load()*8+gridRow.load();
            const int t0=std::max(startTick,std::min(a,b));
            const int t1=std::min(startTick+visibleTicks,std::max(a,b)+zoom);
            const int x0=left+(t0-startTick)*cellW/zoom;
            const int x1=left+(t1-startTick)*cellW/zoom;
            for(int row=0;row<visibleRows;++row) {
                const int value=piano?gridPitchTop.load()-row:gridLanePage.load()*8+row;
                if(value<std::min(r0,r1)||value>std::max(r0,r1)||x1<=x0) continue;
                g.setColour(juce::Colours::white.withAlpha(0.18f));
                g.fillRect(x0,top+row*cellH,x1-x0,cellH);
                g.setColour(juce::Colours::white);
                g.drawRect(x0,top+row*cellH,x1-x0,cellH,1);
            }
        }
        if(!fromStudio && playing.load()) {
            const float playTick = float(midiTick.load()) / 16.0f;
            if(playTick>=startTick && playTick<startTick+visibleTicks) {
                g.setColour(juce::Colours::green.withAlpha(0.85f));
                g.fillRect(float(left) + (playTick - startTick) * cellW / zoom,
                           float(top), 1.0f, float(visibleRows * cellH));
            }
        }
        // The SEQ ONLY | S+PLAY label previously overlapped the QUANT button.
        // Move it to the right of the QUANT button (which is positioned at 215).
        // A 10‑pixel margin keeps the two labels separate.
        // Place SEQ label to the right of the FADER text (which ends at 172+139 = 311).
        const int seqX = 312; // 1‑pixel gap after FADER
        if (!fromStudio) text(sequenceArrangerMonitoring() ? "SEQ + ARR  |  S+PLAY" : "SEQ ONLY  |  S+PLAY",
             seqX, 214, 160, 11, 9, sequenceArrangerMonitoring() ? accent : dim);
        text("FADER " + juce::String(gridVisibleRows.load()) + " ROWS | Z 1/" + juce::String(256/gridZoom.load()),
             172,214,139,11,8,dim,juce::Justification::centredRight);
    } else if (pg == 3) {
        // Shared channel indicators for both mixers: labelled, high-contrast
        // buttons rather than tiny dots or punctuation below each fader.
        const auto drawMixerStatus = [&](int x, int y, bool muted, bool soloed) {
            const auto indicator = [&](int bx, const juce::String& label, bool active,
                                       juce::Colour activeColour) {
                g.setColour(active ? activeColour : juce::Colour(0xff343d49));
                g.fillRoundedRectangle(float(bx), float(y), 15.0f, 12.0f, 2.0f);
                text(label, bx, y, 15, 12, 9,
                     active ? juce::Colours::white : juce::Colour(0xffc3ccd5),
                     juce::Justification::centred);
            };
            indicator(x+2, "M", muted, juce::Colour(0xffd34d58));
            indicator(x+20, "S", soloed, juce::Colour(0xffc78d26));
        };
        // Shared stereo meter: bottom green, upper yellow, red at 0 dBFS.
        // Clip markers hold for three seconds after either channel reaches full scale.
        const auto drawChannelMeters = [&](int x, int top, int bottom, float leftPeak,
                                           float rightPeak, bool muted, int identity) {
            static std::array<uint32_t, 2 * (128 + routing::lastMixerChannel + 1)> clipUntil {};
            const uint32_t now = juce::Time::getMillisecondCounter();
            const int height = bottom - top;
            const auto drawSide = [&](int offset, float peak, int index) {
                const float level = std::clamp(peak, 0.0f, 1.0f);
                const int filled = std::clamp(int(level * float(height)), 0, height);
                g.setColour(juce::Colour(0xff30343b));
                g.fillRect(x + offset, top, 7, height);
                if (!muted) {
                    const int greenTop = top + height * 30 / 100;
                    const int yellowTop = top + height * 8 / 100;
                    const int fillTop = bottom - filled;
                    const auto band = [&](int y0, int y1, juce::Colour colour) {
                        const int start = std::max(fillTop, y0);
                        if (start < y1) { g.setColour(colour); g.fillRect(x + offset, start, 7, y1 - start); }
                    };
                    band(greenTop, bottom, juce::Colour(0xff36c876));
                    band(yellowTop, greenTop, juce::Colour(0xffefc849));
                    band(top, yellowTop, juce::Colour(0xffed444e));
                }
                if (peak >= 1.0f) clipUntil[size_t(index)] = now + 3000u;
                if (int32_t(clipUntil[size_t(index)] - now) > 0) {
                    g.setColour(juce::Colour(0xffff3545));
                    g.fillRect(x + offset - 1, top - 2, 9, 2);
                }
            };
            drawSide(9, leftPeak, identity * 2);
            drawSide(20, rightPeak, identity * 2 + 1);
        };
        const int tab = mixerTab.load();
        const bool inserts = mixerInserts.load();
        // The six hardware legends at y=45..65 are the only soft-key strip
        // for Arranger Mixer. Do not draw BACK/MUTE/SOLO over those legends.
        if (!fromStudio && mixerInsertEditorOpen()) {
            // Four slots per page and canonical FX labels; legacy
            // arranger IDs remain explicitly mapped to the common catalog.
            const int selected = std::clamp(mixerInsertEditorChannel(), 0, instrumentFxChannel);
            const bool input = selected == 32;
            const size_t channel = mixerInsertEditorIndex(selected);
            const int focused = input ? std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1)
                                      : std::clamp(arrangerChannelFxSlot.load(), 0, inputSlotCount - 1);
            const auto canonicalName = opensampl_fx::arrangerEffectName;
            const int firstSlot = focused / trackSlotCount * trackSlotCount;
            const bool instrumentFx = selected == instrumentFxChannel;
            const juce::String chain = instrumentFx ? "INSTRUMENT INSERTS" : input ? "INPUT INSERTS" : selected == 33 ? "MASTER INSERTS" :
                routing::isBus(selected) ? mixerBusName(selected) + " INSERTS" :
                "TRACK " + juce::String(selected+1) + " INSERTS";
            text(chain + "  " + juce::String(firstSlot + 1) + "-" + juce::String(firstSlot + trackSlotCount) +
                " / " + juce::String(inputSlotCount), 12, 73, 296, 14, 12, accent);
            if (!arrangerFxDetailOpen.load()) for (int i = 0; i < trackSlotCount; ++i) {
                const size_t fx = size_t(firstSlot + i);
                const int raw = input ? arrangerInputFxType[fx].load() : arrangerChannelFxType[channel][fx].load();
                const bool external = (selected < arrangerTrackCount || selected == 33) && opensampl_knob_fx::externalInsertType(raw);
                const int type = external ? raw : opensampl_fx::normalizeArrangerEffect(raw);
                const bool bypass = input ? arrangerInputFxBypass[fx].load() :
                    arrangerChannelFxBypass[channel][fx].load();
                const int y = 92 + i * 27;
                box(12, y, 296, 24, panel, int(fx) == focused);
                const juce::String effect = external ? externalKnobFx.insertName(type) : juce::String(canonicalName(type));
                text(juce::String(int(fx) + 1) + "   " + effect, 21, y+2, 216, 20, 13,
                     int(fx) == focused ? accent : fg);
                text(type == 0 ? "OFF" : bypass ? "OFF" : "ON", 262, y+2, 37, 20, 11,
                     type != 0 && !bypass ? accent : dim, juce::Justification::centredRight);
            }
            const size_t fx = size_t(focused);
            const float amount = input ? arrangerInputFxAmount[fx].load() : arrangerChannelFxAmount[channel][fx].load();
            const float mix = input ? arrangerInputFxMix[fx].load() : arrangerChannelFxMix[channel][fx].load();
            if (arrangerFxDetailOpen.load()) {
                const int raw = input ? arrangerInputFxType[fx].load() : arrangerChannelFxType[channel][fx].load();
                if ((selected < arrangerTrackCount || selected == 33) && opensampl_knob_fx::externalInsertType(raw)) {
                    const auto arrangement = performanceEditorFrame();
                    if (externalKnobFx.drawInsertPanel(g, raw, mix, bpm.load(), arrangerChannelFxBypass[channel][fx].load(), selected == 33 ? opensampl_knob_fx::ExternalFx::rackCount : channel, fx, &arrangement)) {
                        drawTransportStrip(0, 2);
                        return;
                    }
                    text(externalKnobFx.insertName(raw), 21, 98, 270, 24, 16, fg);
                    text("MIX  " + juce::String(juce::roundToInt(mix * 100.f)) + "%", 21, 134, 270, 18, 13, accent);
                    text("K2: MIX    RIGHT: BYPASS", 21, 177, 270, 18, 11, dim);
                    drawTransportStrip(0, 2);
                    return;
                }
                const int type = opensampl_fx::normalizeArrangerEffect(raw);
                const float peak = instrumentFx ? std::max(instrumentMixerPeakL.load(), instrumentMixerPeakR.load()) : input ? std::max(arrangerInputPeakL.load(), arrangerInputPeakR.load()) :
                    selected == 33 ? std::max(hardwareMasterPeakL.load(), hardwareMasterPeakR.load()) :
                    routing::isBus(selected) ? std::max(
                        arrangerBusPeakL[size_t(selected - routing::firstMixerBus)].load(),
                        arrangerBusPeakR[size_t(selected - routing::firstMixerBus)].load()) :
                    std::max(arrangerPeakL[channel].load(), arrangerPeakR[channel].load());
                const bool bypassed = input ? arrangerInputFxBypass[fx].load() : arrangerChannelFxBypass[channel][fx].load();
                const auto canonical = opensampl_fx::arrangerCanonicalEffect(type);
                const auto theme = opensampl_fx::insertVisualColour(canonical);
                const int presetTarget = (selected * inputSlotCount + focused) * opensampl_fx::arrangerEffectCount + type;
                const auto drawPreset = [&] {
                    if (arrangerPresetTarget == presetTarget)
                        drawInsertPresetLabel(type == 9 ? eq6PresetName(arrangerPresetIndex) :
                            arrangerFactoryPreset(type, arrangerPresetIndex).name, theme);
                };
                if (type == opensampl_fx::arrangerTapeEffect) {
                    std::array<float, 9> values {amount, mix};
                    for (size_t i = 2; i < values.size(); ++i)
                        values[i] = arrangerAdvancedParams[input ? 33 : channel][fx][i - 2].load();
                    const auto& tape = input ? arrangerInputFx.states[fx].advanced : (instrumentFx ? instrumentFxDisplayState(fx) : arrangerChannelFx[channel].states[fx]).advanced;
                    drawOpenSamplTapeDeck(g, values, arrangerFxParameter.load(), tape.tapeReelFrames(), float(audio_rate), peak, bypassed);
                    drawTransportStrip(0, 2);
                    drawPreset();
                    return;
                }
                const auto time = [&](size_t i) { return arrangerTimeFxParams[input ? 33 : channel][fx][i].load(); };
                const auto advanced = [&](size_t i) { return arrangerAdvancedParams[input ? 33 : channel][fx][i].load(); };
                const auto drawHardwarePanel = [&] {
                    const bool advancedDelay = opensampl_fx::isAdvancedDelay(type);
                    const float delaySeconds = advancedDelay ? (advanced(1) >= .5f ?
                        opensampl_fx::delayDivision(amount).quarterNotes * 60.f / float(std::max(30.f, bpm.load())) :
                        opensampl_fx::freeDelaySeconds(amount)) : .020f + amount * .320f;
                    const float setting = advancedDelay ? advanced(0) : type == 6 ? .05f + time(0) * .88f :
                        type >= opensampl_fx::arrangerNotchEffect && type <= opensampl_fx::arrangerAutoFilterEffect ? advanced(0) : time(0);
                    return opensampl_fx::drawAnalogInsert(g, type, analogReadout(type), amount, mix, setting,
                        delaySeconds, bypassed);
                };
                if (type >= opensampl_fx::arrangerUtilityEffect && type <= opensampl_fx::arrangerSpringReverbEffect) {
                    using namespace opensampl_fx;
                    const auto accent = opensampl_popup::accent;
                    const auto& extra = arrangerAdvancedParams[input ? 33 : channel][fx];
                    const auto value = [&](int param) {
                        return param == 0 ? amount : param == 1 ? mix : extra[size_t(param - 2)].load();
                    };
                    drawInsertEditorFrame(accent);
                    text(arrangerEffectName(type), 21, 78, 230, 15, 11, fg);
                    text(bypassed ? "BYPASS" : "ACTIVE", 233, 78, 65, 15, 9, bypassed ? dim : accent,
                         juce::Justification::centredRight);
                    g.setColour(dim.withAlpha(.45f));
                    g.drawHorizontalLine(118, 29.f, 291.f);
                    g.setColour(bypassed ? dim : accent);
                    if (drawHardwarePanel()) {
                        // The dedicated panel owns the instrument area.
                    } else if (type == arrangerNoiseSuppressorEffect) {
                        const auto& processor = input ? arrangerInputFx.states[fx].advanced :
                            (instrumentFx ? instrumentFxDisplayState(fx) : arrangerChannelFx[channel].states[fx]).advanced;
                        const float ratio = processor.noiseGainRatio();
                        const float reduction = bypassed || ratio <= 0.f ? 0.f :
                            -20.f * std::log10(std::max(.06f, 1.f - mix * (1.f - ratio)));
                        text("NOISE REDUCTION", 30, 95, 140, 15, 9, dim);
                        text(juce::String(reduction, 1) + " dB", 205, 95, 85, 15, 12, fg,
                             juce::Justification::centredRight);
                        g.setColour(dim.withAlpha(.25f));
                        g.fillRoundedRectangle(30.f, 118.f, 260.f, 11.f, 3.f);
                        g.setColour(accent);
                        g.fillRoundedRectangle(30.f, 118.f, 260.f * std::clamp(reduction / 24.f, 0.f, 1.f), 11.f, 3.f);
                    } else if (type == arrangerUtilityEffect) {
                        const auto polarity = advancedValueLabel(type, 2, value(2), false);
                        text("POLARITY  " + polarity, 30, 94, 160, 16, 9, fg);
                        text("MONO  " + advancedValueLabel(type, 3, value(3), false), 196, 94, 94, 16, 9, fg);
                        g.fillRect(29, 118, juce::roundToInt(std::clamp(peak, 0.f, 1.f) * 262.f), 3);
                        text("OUTPUT", 29, 124, 56, 12, 8, dim);
                    } else {
                        juce::Path curve;
                        for (int i = 0; i <= 128; ++i) {
                            const float u = float(i) / 128.f;
                            float y = 118.f;
                            if (type == arrangerExpanderEffect) {
                                const float t = 1.f - amount;
                                const float response = u - std::max(0.f, t - u) * value(2) * 2.f;
                                y = 140.f - 42.f * std::clamp(response, 0.f, 1.f);
                            } else if (type == arrangerRingModEffect || type == arrangerVibratoEffect) {
                                const float cycles = type == arrangerRingModEffect ? 3.f + 14.f * amount : 1.f + 3.f * value(2);
                                y -= (type == arrangerVibratoEffect ? 5.f + 12.f * amount : 15.f) *
                                    std::sin(u * cycles * juce::MathConstants<float>::twoPi);
                            } else if (type == arrangerDoublerEffect) {
                                const float second = .25f + .5f * amount;
                                const float pulse = std::max(0.f, 1.f - 15.f * std::abs(u - .2f));
                                const float doubled = std::max(0.f, 1.f - 15.f * std::abs(u - second)) * mix;
                                y -= 23.f * std::max(pulse, doubled);
                            } else if (type == arrangerPingPongEffect) {
                                const int echo = std::min(7, int(u * 8.f));
                                const float pulse = std::max(0.f, 1.f - std::abs(u * 8.f - float(echo) - .5f) * 4.f);
                                y -= (echo % 2 ? -1.f : 1.f) * 19.f * pulse * std::pow(.40f + .56f * value(2), float(echo));
                            } else if (type == arrangerPitchShiftEffect || type == arrangerHarmonizerEffect) {
                                const bool harmony = type == arrangerHarmonizerEffect;
                                const float first = float(harmony ? harmonyInterval(amount) : pitchShiftInterval(amount));
                                const float second = harmony ? float(harmonyInterval(value(2))) : 0.f;
                                const float pos = (u < .5f ? first : second) / 24.f;
                                y -= 19.f * pos;
                            } else if (type == arrangerSidechainEffect) {
                                const float threshold = amount;
                                const float response = u - std::max(0.f, u - threshold) * (.2f + .75f * value(3));
                                y = 139.f - 40.f * response;
                            } else if (type == arrangerConvolutionEffect) {
                                const float count = 12.f + 4.f * float(convolutionRoom(amount));
                                y -= 19.f * std::exp(-4.f * u) * std::sin(u * count * juce::MathConstants<float>::twoPi);
                            } else if (type == arrangerBeatRepeatEffect) {
                                const float cell = u * 8.f - std::floor(u * 8.f);
                                y -= cell < .1f + .9f * value(2) ? (value(3) >= .5f ? 18.f : 7.f) : 0.f;
                            } else if (type == arrangerVolumeShapeEffect) {
                                const float phase = u + value(4) - std::floor(u + value(4));
                                const float ramp = phase * phase * (3.f - 2.f * phase);
                                const float shape = (1.f - value(3)) * phase + value(3) * ramp;
                                y = 101.f + 35.f * amount * (1.f - shape * std::min(1.f, (1.f - phase) * 48.f));
                            } else {
                                const float d = (u - (.08f + .84f * amount)) * (7.f + 17.f * value(2));
                                const float peakShape = 1.f / (1.f + d * d);
                                if (type == arrangerNotchEffect) y = 100.f + 38.f * peakShape;
                                else if (type == arrangerBandPassEffect) y = 139.f - 37.f * peakShape;
                                else y = 100.f + 39.f / (1.f + std::exp(-d));
                            }
                            const float x = 30.f + 260.f * u;
                            if (i == 0) curve.startNewSubPath(x, y);
                            else curve.lineTo(x, y);
                        }
                        g.strokePath(curve, juce::PathStrokeType(1.7f));
                    }
                    drawInsertParameterBank(advancedParameterCount(type), arrangerFxParameter.load(), accent, value,
                        [&](int param) { return juce::String(advancedParameterLabel(type, param)); },
                        [&](int param, float v) { return advancedValueLabel(type, param, v, isAdvancedDelay(type) && value(3) >= .5f); }, 64);
                    drawTransportStrip(0, 2);
                    drawPreset();
                    return;
                }
                if (type == opensampl_fx::arrangerAmpEffect || type == opensampl_fx::arrangerRotaryEffect) {
                    using namespace opensampl_fx;
                    const auto accent = opensampl_popup::accent;
                    const bool rotary = type == arrangerRotaryEffect;
                    const auto& extra = arrangerAdvancedParams[input ? 33 : channel][fx];
                    const int parameter = arrangerFxParameter.load();
                    const int count = advancedParameterCount(type);
                    if (rotary) {
                        static const auto backplate = juce::ImageCache::getFromMemory(rotaryBackplateArt, sizeof(rotaryBackplateArt));
                        if (backplate.isValid())
                            g.drawImage(backplate, 5, 66, 310, 170, 0, 0, backplate.getWidth(), backplate.getHeight());
                        const auto lettering = juce::Colour(0xffead7b9);
                        text("ROTARY", 26, 89, 72, 13, 11, lettering);
                        text("SPEAKER", 26, 104, 72, 13, 11, lettering);
                        text(bypassed ? "BYPASSED" : "ACTIVE", 220, 89, 74, 13, 9, lettering,
                             juce::Justification::centredRight);
                        juce::Graphics::ScopedSaveState cabinetTransform(g);
                        constexpr int cabinetSide = 88, cabinetX = 0, cabinetY = 0;
                        constexpr float renderedSide = 112.f;
                        g.addTransform(juce::AffineTransform::scale(renderedSide / cabinetSide)
                            .translated((320.f - renderedSide) * .5f, 74.f));
                        static const auto cabinet = [] {
                            const auto source = juce::ImageCache::getFromMemory(rotaryCabinetArt, sizeof(rotaryCabinetArt));
                            if (source.isNull()) return source;
                            // Trace the cabinet and open doors in the 256 px source artwork.
                            // The horn and drum crops remain inside this silhouette.
                            juce::Path silhouette;
                            silhouette.startNewSubPath(8.f, 36.f);
                            silhouette.lineTo(40.f, 46.f);
                            silhouette.lineTo(40.f, 36.f);
                            silhouette.lineTo(48.f, 28.f);
                            silhouette.lineTo(207.f, 28.f);
                            silhouette.lineTo(215.f, 36.f);
                            silhouette.lineTo(215.f, 46.f);
                            silhouette.lineTo(247.f, 36.f);
                            silhouette.lineTo(249.f, 220.f);
                            silhouette.lineTo(214.f, 211.f);
                            silhouette.lineTo(214.f, 238.f);
                            silhouette.lineTo(200.f, 239.f);
                            silhouette.lineTo(198.f, 235.f);
                            silhouette.lineTo(56.f, 235.f);
                            silhouette.lineTo(55.f, 239.f);
                            silhouette.lineTo(41.f, 238.f);
                            silhouette.lineTo(40.f, 211.f);
                            silhouette.lineTo(7.f, 220.f);
                            silhouette.closeSubPath();
                            juce::Image cutout(juce::Image::ARGB, source.getWidth(), source.getHeight(), true);
                            juce::Graphics artwork(cutout);
                            artwork.reduceClipRegion(silhouette);
                            artwork.drawImageAt(source, 0, 0);
                            return cutout;
                        }();
                        const auto& dsp = input ? arrangerInputFx.states[fx].advanced :
                            (instrumentFx ? instrumentFxDisplayState(fx) : arrangerChannelFx[channel].states[fx]).advanced;
                        const auto phases = dsp.rotaryPhases();
                        if (cabinet.isValid()) {
                            g.drawImage(cabinet, cabinetX, cabinetY, cabinetSide, cabinetSide,
                                        0, 0, cabinet.getWidth(), cabinet.getHeight());
                            if (!bypassed) {
                                constexpr float turn = juce::MathConstants<float>::twoPi;
                                const float angle = phases[0] * turn;
                                // Replace the horn with the same artwork, foreshortened and
                                // mirrored as it turns. The wood and motor stay fixed.
                                const int hornWidth = juce::roundToInt(34.f * (.22f + .78f * std::abs(std::cos(angle))));
                                const int hornX = cabinetX + 50;
                                g.setColour(juce::Colour(0xff211a15));
                                g.fillRect(cabinetX + 32, cabinetY + 17, 36, 14);
                                {
                                    juce::Graphics::ScopedSaveState saved(g);
                                    if (std::cos(angle) < 0.f)
                                        g.addTransform(juce::AffineTransform::scale(-1.f, 1.f, float(hornX), 0.f));
                                    g.drawImage(cabinet, hornX - hornWidth / 2, cabinetY + 17, hornWidth, 14,
                                                97, 50, 100, 41);
                                }
                                // Slide the slotted drum texture inside the fixed rim.
                                constexpr int drumWidth = 41, drumHeight = 19;
                                const int offset = juce::roundToInt(phases[1] * drumWidth) % drumWidth;
                                const int drumX = cabinetX + 27, drumY = cabinetY + 41;
                                const int sourceOffset = offset * 119 / drumWidth;
                                g.drawImage(cabinet, drumX, drumY, drumWidth - offset, drumHeight,
                                            79 + sourceOffset, 119, 119 - sourceOffset, 55);
                                if (offset != 0)
                                    g.drawImage(cabinet, drumX + drumWidth - offset, drumY, offset, drumHeight,
                                                79, 119, sourceOffset, 55);
                            }
                        }
                    } else {
                        drawInsertEditorFrame(accent);
                        text("AMP SIM", 18, 76, 190, 15, 11, fg);
                        text(bypassed ? "BYPASS" : "ACTIVE", 215, 76, 87, 15, 9, bypassed ? dim : accent,
                             juce::Justification::centredRight);
                        const int cab = ampCabinet(extra[0].load());
                        for (int index = 0; index < 4; ++index) {
                            const int x = 16 + 73 * index;
                            drawAmpCabinet(g, index, {x, 98, 68, 68});
                            g.setColour(cab == index ? accent : dim);
                            g.drawRect(x, 98, 68, 68, cab == index ? 2 : 1);
                            text(ampCabinetNames[size_t(index)], x, 170, 68, 15, 8, cab == index ? accent : fg,
                                 juce::Justification::centred);
                        }
                        g.setColour(dim);
                        g.fillRect(18, 190, 284, 3);
                        g.setColour(accent);
                        g.fillRect(18, 190, juce::roundToInt(std::clamp(peak, 0.f, 1.f) * 284.f), 3);
                    }
                    const int first = std::clamp(parameter / 3 * 3, 0, count - 1);
                    for (int i = first; i < std::min(first + 3, count); ++i) {
                        const float value = i == 0 ? amount : i == 1 ? mix : extra[size_t(i - 2)].load();
                        const int x = 61 + (i - first) * 99;
                        if (rotary)
                            drawInsertDial(float(x), 199.f, std::clamp(value, 0.f, 1.f),
                                           juce::Colour(0xffd5a66d), i == parameter, .44f);
                        text(advancedParameterLabel(type, i), x - 45, rotary ? 209 : 200, 90, 12, 8,
                             (rotary && i == parameter) ? juce::Colour(0xffe2b778) : i == parameter ? accent : dim,
                             juce::Justification::centred);
                        text(advancedValueLabel(type, i, value, false), x - 45, rotary ? 219 : 212, 90, 12, 9,
                             fg, juce::Justification::centred);
                    }
                    drawTransportStrip(0, 2);
                    drawPreset();
                    return;
                }
                if (type == opensampl_fx::arrangerPitchEffect) {
                    using namespace opensampl_pitch;
                    drawInsertEditorFrame(theme);
                    const auto& params = arrangerPitchParams[input ? 33 : channel][fx];
                    static constexpr const char* roots[] = {"C", "C#", "D", "D#", "E", "F",
                                                            "F#", "G", "G#", "A", "A#", "B"};
                    const float formant = formantSemitones(params[3].load());
                    const std::array<juce::String, 6> values {{
                        juce::String(juce::roundToInt(amount * 100)) + "%",
                        juce::String(juce::roundToInt(mix * 100)) + "%",
                        roots[key(params[0].load())], scaleDefinition(params[1].load()).name,
                        juce::String(speedMs(params[2].load()), 1) + " ms",
                        formant == 0.f ? juce::String("Live") : juce::String(formant, 1) + " st"
                    }};
                    text("PITCH CORRECTION", 20, 78, 280, 14, 12, theme, juce::Justification::centred);
                    for (int cell = 0; cell < int(panelParameters.size()); ++cell) {
                        const int parameter = panelParameters[size_t(cell)];
                        const int x = 12 + cell % 3 * 99;
                        const int y = 95 + cell / 3 * 38;
                        const bool active = parameter == arrangerFxParameter.load();
                        const auto control = juce::String(cell >= 3 ? "S+K" : "K") + juce::String(cell % 3 + 1);
                        text(control + " " + opensampl_fx::arrangerParameterLabel(type, parameter),
                             x, y, 98, 13, 9, active ? theme : dim, juce::Justification::centred);
                        text(values[size_t(parameter)], x, y + 13, 98, 20, 13, fg, juce::Justification::centred);
                    }
                    const bool currentAnalysis = pitchKeyChannel == selected && pitchKeySlot == int(fx) &&
                        (!instrumentFx || activePattern.load() == pitchKeyInstrumentSequence);
                    const auto hint = currentAnalysis && pitchKeyMessage.isNotEmpty() ? pitchKeyMessage :
                        juce::String("PLAY THE BACKING TRACK");
                    text("B2 AUTO KEY", 18, 174, 89, 14, 10, theme);
                    text(hint, 109, 174, 193, 14, 9, fg);
                    const auto& pitch = input ? arrangerInputFx.states[fx].pitch :
                        (instrumentFx ? instrumentFxDisplayState(fx) : arrangerChannelFx[channel].states[fx]).pitch;
                    drawPitchCorrectionMeter(bypassed || mix <= 0.f ? MeterReading{} : pitch.meter(),
                                             bypassed, mix <= 0.f);
                    drawPreset();
                    return;
                }
                if (type == 9) opensampl_fx::drawEq6RackPlate(g);
                else if (type == 2) opensampl_fx::drawCompressorRackPlate(g);
                else drawInsertEditorFrame(theme);
                if (type != 9 && type != 2) {
                    const auto title = juce::String(canonicalName(type)) + "  /  SLOT " + juce::String(focused + 1);
                    text(title, 20, 79, 280, 10, 9, fg, juce::Justification::centred);
                }
                if (type == 9) {
                    const int selectedParam=std::clamp(arrangerFxParameter.load(),0,19);
                    drawEq6Editor(arrangerEq6Params[input ? 33 : channel][fx], selectedParam, juce::Colour(0xff55e8a5));
                    const bool bypassed = input ? arrangerInputFxBypass[fx].load() :
                        arrangerChannelFxBypass[channel][fx].load();
                    text(bypassed ? juce::String("BYPASSED") : "MIX " +
                         juce::String(juce::roundToInt(mix * 100.f)) + "%",
                         20, 212, 280, 13, 10, bypassed ? dim : theme, juce::Justification::centred);
                } else if (type == 2) {
                    const auto& cp=arrangerCompressorParams[input ? 33 : channel][fx];
                    const int param=std::clamp(arrangerFxParameter.load(),0,6);
                    const float values[]={amount,mix,cp[0].load(),cp[1].load(),cp[2].load(),cp[3].load(),cp[4].load()};
                    const float makeupDb=cp[2].load()*24.f;
                    drawCompressorEditor(-48.f+amount*42.f,1.f+cp[0].load()*19.f,
                        cp[1].load()*18.f,makeupDb,
                        20.f*std::log10(std::max(arrangerCompInput[input ? 33 : channel][fx].load(),1.e-6f)),
                        20.f*std::log10(std::max(arrangerCompOutput[input ? 33 : channel][fx].load(),1.e-6f)),
                        arrangerCompReduction[input ? 33 : channel][fx].load(),juce::Colour(0xff61d5e9),
                        juce::String(opensampl_fx::arrangerParameterLabel(type,param))+": "+fxParameterDisplay(4, (param==3 ? 6 : param==4 ? 3 : param==5 ? 4 : param==6 ? 5 : param), values[param]));
                } else {
                    const int selected = std::clamp(arrangerFxParameter.load(), 0, opensampl_fx::arrangerParameterCount(type)-1);
                    // Use the same encoder-selected, three-control bank
                    // presentation as Pad Inserts. Only live DSP parameters
                    // are included in the arranger adapter's count.
                    const int count = opensampl_fx::arrangerParameterCount(type);
                    const bool hardware = drawHardwarePanel();
                    if (!hardware)
                        opensampl_fx::drawInsertVisual(g, canonical, amount, mix, peak, bypassed);
                    drawInsertParameterBank(count, selected, theme,
                        [&](int i) -> float {
                            if (i == 0) return amount;
                            if (i == 1) return mix;
                            if (opensampl_fx::isAdvancedArrangerEffect(type))
                                return arrangerAdvancedParams[input ? 33 : channel][fx][size_t(i - 2)].load();
                            return arrangerTimeFxParams[input ? 33 : channel][fx][size_t(i-2)].load();
                        },
                        [&](int i) { return juce::String(opensampl_fx::arrangerParameterLabel(type,i)); },
                        [&](int i, float value) -> juce::String {
                            if (type == int(opensampl_input_fx::Type::Limiter) && i == 0)
                                return juce::String(opensampl_input_fx::limiterCeilingDb(value), 1) + " dB";
                            if (type == 5 && i == 2)
                                return juce::String(int(opensampl_fx::deEsserFrequency(value))) + " Hz";
                            if (opensampl_fx::isAdvancedArrangerEffect(type))
                                return advancedValueLabel(type, i, value,
                                    arrangerAdvancedParams[input ? 33 : channel][fx][1].load() >= .5f);
                            return juce::String(int(value * 100)) + "%";
                        }, hardware ? 65 : 44);
                }
                drawPreset();
            } else {
                text("AMT " + juce::String(int(amount*100)) + "%   MIX " +
                     juce::String(int(mix*100)) + "%", 13, 202, 294, 13, 10, dim);
                text(playing.load() ? "STOP TO REORDER" : "SHIFT + / -: MOVE INSERT",
                     161, 202, 146, 13, 9, accent, juce::Justification::centredRight);
                text(arrangerInsertMessage.isNotEmpty() ? arrangerInsertMessage :
                     "SHIFT+ERASE COPY  SHIFT+PUSH PASTE", 13, 215, 294, 12, 9, dim);
            }
        } else if (fromStudio || arrangerMixerOpen.load()) {
            const int selected = fromStudio ? int(studioMixerTrack.load()) : arrangerMixerChannel.load();
            const int pos = routing::position(selected);
            const int first = pos < 40 ? pos / 8 * 8 : pos < 44 ? 40 : 44;
            const int visible = first < 40 ? 8 : first == 40 ? 4 : 3;
            const juce::String title = first < 32 ? "ARRANGER MIXER  " + juce::String(first / 8 + 1) + "/4" :
                first == 32 ? "SUBMIXES" : first == 40 ? "FX RETURNS" : "INPUT / MASTER";
            text(title, 12,73,296,12,10,accent);
            if (!fromStudio && selected < arrangerTrackCount) {
                const int destination = arrangerTrackOutput[size_t(selected)].load();
                text("TO " + arrangerOutputLabel(destination),
                     214, 73, 94, 12, 9, dim, juce::Justification::centredRight);
            }
            if (!fromStudio && selected != flexerMixerChannel)
                text("SHIFT + SAMPLE SELECT  CHANNEL PRESETS", 12, 229, 296, 10, 8, dim,
                     juce::Justification::centred);
            for(int i=0;i<visible;++i) {
                const int ch = routing::channelAt(first + i);
                const int x=first == 40 ? 28 + i * 76 : 9 + i * 38;
                const bool chosen=ch==selected;
                if (ch == flexerMixerChannel) {
                    const float mix = arrangerFlexerMix.load();
                    text("FLEX", x, 89, 35, 12, 10, chosen ? accent : fg, juce::Justification::centred);
                    g.setColour(panel);
                    g.fillRoundedRectangle(float(x + 14), 103.f, 7.f, 92.f, 2.f);
                    g.setColour(chosen ? fg : juce::Colour(0xffd0d3d6));
                    g.fillRect(x + 7, 195 - juce::roundToInt(mix * 92.f), 22, 2);
                    text(juce::String(juce::roundToInt(mix * 100.f)) + "%", x, 201, 35, 12, 10,
                         chosen ? accent : fg, juce::Justification::centred);
                    continue;
                }
                const bool bus = routing::isBus(ch);
                const size_t bi = bus ? size_t(ch - routing::firstMixerBus) : 0;
                const auto mix = fromStudio ? studioMixer[size_t(ch)].load() : 0u;
                const auto peak = fromStudio ? studioPeaks[size_t(ch)].load() : 0u;
                const float gain=fromStudio ? float(mix & 127) / 63.5f : bus?arrangerBusGain[bi].load():ch<32?arrangerGain[size_t(ch)].load():(ch==32?arrangerInputGain.load():arrangerMasterGain.load());
                const float pan=fromStudio ? float((mix >> 7) & 127) / 63.5f - 1.f : bus?arrangerBusPan[bi].load():ch<32?arrangerPan[size_t(ch)].load():(ch==32?arrangerInputPan.load():0.f);
                const float l=fromStudio ? float(peak & 127) / 127.f : bus?arrangerBusPeakL[bi].load():ch<32?arrangerPeakL[size_t(ch)].load():(ch==32?arrangerInputPeakL.load():hardwareMasterPeakL.load());
                const float r=fromStudio ? float((peak >> 7) & 127) / 127.f : bus?arrangerBusPeakR[bi].load():ch<32?arrangerPeakR[size_t(ch)].load():(ch==32?arrangerInputPeakR.load():hardwareMasterPeakR.load());
                const bool muted=fromStudio ? bool(mix & (1u << 14)) : bus?arrangerBusMute[bi].load():ch<32?arrangerMuted[size_t(ch)].load():(ch==32&&arrangerInputMute.load());
                const bool isSolo=fromStudio ? bool(mix & (1u << 15)) : bus?arrangerBusSolo[bi].load():ch<32?arrangerSolo[size_t(ch)].load():(ch==32&&arrangerInputMonitor.load());
                text(bus ? mixerBusName(ch) : ch==32?"IN":ch==33?"MST":juce::String(ch+1),
                     x,89,35,12,9,chosen?accent:fg,juce::Justification::centred);
                // Same meter/fader geometry and status buttons as Pad Mixer.
                constexpr int meterTop = 103, meterBottom = 195;
                constexpr int meterHeight = meterBottom - meterTop;
                drawChannelMeters(x, meterTop, meterBottom, l, r, muted, 128 + ch);
                g.setColour(chosen?fg:juce::Colour(0xffd0d3d6));
                g.fillRect(x+7,meterBottom-int(float(meterHeight)*(fromStudio ? std::clamp(gain / 2.f, 0.f, 1.f) : opensampl_fader::position(gain))),22,2);
                g.setColour(line);g.fillRect(x+4,205,29,2);
                g.setColour(dim);g.fillRect(x+18,202,1,8);
                g.setColour(chosen?accent:fg);g.fillRect(x+16+int(pan*12.f),202,5,8);
                drawMixerStatus(x, 214, muted, isSolo);
            }
            if (selected == 32) {
                const auto source = arrangerInputSource.load();
                juce::String statusText(source == ArrangerInputSource::Line ? "LINE 1/L + 2/R" : arrangerInputLabels[size_t(source)]);
                if (arrangerInputRouteFailed.load()) statusText = "INPUT UNAVAILABLE";
                else if (source == ArrangerInputSource::Usb || source == ArrangerInputSource::Interface) {
                    switch (arrangerUsbInput.state()) {
                        case UsbStreamState::Running: break;
                        case UsbStreamState::Failed: statusText += "  /  UNAVAILABLE"; break;
                        default: statusText += "  /  WAITING FOR AUDIO"; break;
                    }
                }
                const auto fx = size_t(std::clamp(arrangerInputFxSlot.load(), 0, inputSlotCount - 1));
                const int type = opensampl_fx::normalizeArrangerEffect(arrangerInputFxType[fx].load());
                text("INPUT FX " + juce::String(int(fx) + 1) + "  " + opensampl_fx::arrangerEffectName(type) +
                     (arrangerInputFxBypass[fx].load() ? " BYPASS" : "") +
                     "  MIX " + juce::String(juce::roundToInt(arrangerInputFxMix[fx].load() * 100.f)) + "%",
                     126, 198, 184, 12, 9, dim);
                text(statusText + "    REC " + (arrangerRecordWet.load() ? "WET" : "DRY"),
                     126, 214, 184, 13, 9, accent);
            }
            // The hardware legend above the channels already shows these mappings.
        } else if (inserts) {
            const int slotIndex = std::clamp(insertSlot.load(), 0, padInsertSlots - 1);
            if (insertDetail.load()) {
                const int raw = insertType[size_t(pad)][size_t(slotIndex)].load();
                if (opensampl_knob_fx::externalInsertType(raw)) {
                    const auto name = externalKnobFx.insertName(raw);
                    const float mix = insertMix[size_t(pad)][size_t(slotIndex)].load();
                    const bool bypass = !insertEnabled[size_t(pad)][size_t(slotIndex)].load();
                    const auto arrangement = performanceEditorFrame();
                    if (!externalKnobFx.drawInsertPanel(g, raw, mix, bpm.load(), bypass, opensampl_knob_fx::ExternalFx::firstPad + size_t(pad), size_t(slotIndex), &arrangement)) {
                        text(name, 21, 98, 270, 24, 16, fg);
                        text("K2 MIX  " + juce::String(juce::roundToInt(mix * 100.f)) + "%", 21, 134, 270, 18, 13, accent);
                        text(bypass ? "B3 ENABLE" : "B3 BYPASS", 21, 177, 270, 18, 11, dim);
                    }
                    return;
                }
                if (opensampl_fx::extendedPadEffect(raw)) {
                    const int effect = opensampl_fx::padArrangerEffect(raw);
                    const auto value = [&](int param) {
                        return param == 0 ? insertAmount[size_t(pad)][size_t(slotIndex)].load() :
                            param == 1 ? insertMix[size_t(pad)][size_t(slotIndex)].load() :
                            eq6Params[size_t(pad)][size_t(slotIndex)][size_t(param - 2)].load();
                    };
                    const int count = opensampl_fx::padParameterCount(raw);
                    const int selected = std::clamp(insertParameter.load(), 0, count - 1);
                    const auto theme = opensampl_popup::accent;
                    drawInsertEditorFrame(theme);
                    text(opensampl_fx::padEffectName(raw), 21, 80, 270, 24, 15, fg);
                    text(insertEnabled[size_t(pad)][size_t(slotIndex)].load() ? "ACTIVE" : "BYPASS", 21, 113, 270, 16, 10, theme);
                    drawInsertParameterBank(count, selected, theme, value,
                        [&](int param) { return juce::String(opensampl_fx::padParameterLabel(raw, param)); },
                        [&](int param, float v) -> juce::String {
                            if (effect == opensampl_fx::arrangerPitchEffect) {
                                using namespace opensampl_pitch;
                                static constexpr const char* keys[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
                                if (param == 2) return keys[key(v)];
                                if (param == 3) return scaleDefinition(v).name;
                                if (param == 4) return juce::String(speedMs(v), 1) + " ms";
                                if (param == 5) return juce::String(formantSemitones(v), 1) + " st";
                            }
                            return advancedValueLabel(effect, param, v, opensampl_fx::isAdvancedDelay(effect) && value(3) >= .5f);
                        }, 44);
                    text("TURN PARAM  /  SHIFT+TURN VALUE  /  B1 BACK", 13, 217, 294, 10, 9, dim);
                    return;
                }
                const int type = std::clamp(raw, 0, 17);
                const int count = opensampl_fx::padParameterCount(type);
                const int selected = std::clamp(insertParameter.load(),0,count-1);
                const int presetIndex=insertPresetIndex[size_t(pad)][size_t(slotIndex)].load();
                const juce::String presetLabel=presetIndex>=0 ? (type==15 ? eq6PresetName(presetIndex) : factoryPreset(type,presetIndex).name) : "CUSTOM";
                const auto canonical = opensampl_fx::Effect(type);
                const auto theme = opensampl_fx::insertVisualColour(canonical);
                if (type == 15) opensampl_fx::drawEq6RackPlate(g);
                else if (type == 4) opensampl_fx::drawCompressorRackPlate(g);
                else drawInsertEditorFrame(theme);
                if (type == 15) {
                    drawEq6Editor(eq6Params[size_t(pad)][size_t(slotIndex)], selected, theme);
                } else if (type == 4) {
                    const auto& ex=insertExtra[size_t(pad)][size_t(slotIndex)];
                    const float v=selected==0 ? insertAmount[size_t(pad)][size_t(slotIndex)].load() :
                        selected==1 ? insertMix[size_t(pad)][size_t(slotIndex)].load() : ex[size_t(selected-2)].load();
                    drawCompressorEditor(-48.f+insertAmount[size_t(pad)][size_t(slotIndex)].load()*42.f,
                        1.f+ex[0].load()*19.f, ex[4].load()*18.f, ex[1].load()*24.f,
                        compressorInputDb[size_t(pad)][size_t(slotIndex)].load()-100.f,
                        compressorOutputDb[size_t(pad)][size_t(slotIndex)].load()-100.f,
                        compressorReductionDb[size_t(pad)][size_t(slotIndex)].load(), theme,
                        juce::String(opensampl_fx::padParameterLabel(type,selected))+": "+fxParameterDisplay(type,selected,v));
                } else {
                    const auto& amount = insertAmount[size_t(pad)][size_t(slotIndex)];
                    const auto& mix = insertMix[size_t(pad)][size_t(slotIndex)];
                    const float peak = std::max(meterPeakL[size_t(pad)].load(), meterPeakR[size_t(pad)].load());
                    const bool bypassed = !insertEnabled[size_t(pad)][size_t(slotIndex)].load();
                    int panelType = -1;
                    for (int i = 1; i <= 9; ++i)
                        if (opensampl_fx::arrangerCanonicalEffect(i) == canonical) { panelType = i; break; }
                    const float extra = insertExtra[size_t(pad)][size_t(slotIndex)][0].load();
                    const bool panelDrawn = panelType > 0 && opensampl_fx::drawAnalogInsert(g, panelType,
                        analogReadout(panelType, 100 + type), amount.load(), mix.load(),
                        panelType == 6 ? .05f + .88f * extra : extra, .020f + amount.load() * .320f, bypassed,
                        panelType == 1 ? 30.f * std::pow(250.f, amount.load()) : 0.f);
                    if (!panelDrawn) opensampl_fx::drawInsertVisual(g, canonical, amount.load(), mix.load(), peak, bypassed);
                    drawInsertParameterBank(count, selected, theme,
                        [&](int i) -> float {
                            return i==0 ? amount.load() : i==1 ? mix.load() :
                                insertExtra[size_t(pad)][size_t(slotIndex)][size_t(i-2)].load();
                        },
                        [&](int i) { return juce::String(opensampl_fx::padParameterLabel(type,i)); },
                        [&](int i, float value) { return fxParameterDisplay(type,i,value); }, panelDrawn ? 60 : 44);
                    if (type == 11) {
                        const float reduction = std::clamp(padLimiterReduction.load(), 0.f, .999f);
                        const auto label = "REDUCTION " + juce::String(-20.f * std::log10(1.f - reduction), 1) + " dB";
                        text(label, 168, 84, 135, 13, 9, theme, juce::Justification::centredRight);
                    }
                    if (!panelDrawn) text("TURN PARAM   SHIFT+TURN VALUE   PUSH BACK", 13, 217, 294, 10, 9, dim);
                }
                drawInsertPresetLabel(presetLabel, theme);
            } else {
                for (int i = 0; i < 4; ++i) {
                    const int y = 81 + i * 27;
                    const int type = insertType[size_t(pad)][size_t(slotIndex / 4 * 4 + i)].load();
                    const juce::String name = opensampl_knob_fx::externalInsertType(type) ? externalKnobFx.insertName(type) :
                        juce::String(opensampl_fx::padEffectName(type));
                    const bool on = insertEnabled[size_t(pad)][size_t(slotIndex / 4 * 4 + i)].load() && type != 0;
                    box(12, y, 296, 24, panel, i + slotIndex / 4 * 4 == slotIndex);
                    text(juce::String(i + slotIndex / 4 * 4 + 1) + "   " + name, 21, y+2, 227, 20, 13, i==slotIndex ? accent : fg);
                    text(on ? "ON" : "OFF", 262, y+2, 37, 20, 11, on ? accent : dim, juce::Justification::centredRight);
                }
                text("TURN: SLOT    SHIFT+TURN: FX",13,193,294,14,10,dim);
                text("PUSH: EDIT   RIGHT: BYPASS",13,207,150,13,9,dim);
                text(playing.load() ? "STOP TO REORDER" : "SHIFT + / -: MOVE INSERT",
                     161,207,146,13,9,accent,juce::Justification::centredRight);
                text("+/-: SELECT PAD    PAD BANK: NEXT BANK",13,222,294,12,9,dim);
            }
        } else if (tab == 1 || tab == 2) {
            // Eight channels per view. Show the selected pad's half of the bank.
            const int first = pad / 8 * 8;
            for (int i = 0; i < 8; ++i) {
                const int p = first + i;
                const int x = 9 + i * 38;
                const auto& ch = slots[size_t(p)];
                const bool chosen = p == pad;
                const float gain = opensampl_fader::position(ch.gain.load());
                const float panValue = std::clamp(ch.pan.load(),-1.0f,1.0f);
                text(pianoPadLabel(p), x, 71, 35, 12, 10, chosen ? accent : fg,juce::Justification::centred);
                // Two live, independent post-pan channel meters, plus a thin gain marker.
                // Reclaim the former tab/footer rows for taller pad faders.
                constexpr int meterTop = 82, meterBottom = 195, meterHeight = meterBottom-meterTop;
                const bool muted = ch.muted.load();
                const float l = meterPeakL[size_t(p)].load(std::memory_order_relaxed);
                const float r = meterPeakR[size_t(p)].load(std::memory_order_relaxed);
                drawChannelMeters(x, meterTop, meterBottom, l, r, muted, p);
                g.setColour(chosen ? fg : juce::Colour(0xffd0d3d6));
                const int gainY = meterBottom - int(float(meterHeight)*gain);
                g.fillRect(x+7,gainY,22,2);

                // Pan track: centre marker and actual pan position.
                g.setColour(line); g.fillRect(x+4,205,29,2);
                g.setColour(dim); g.fillRect(x+18,202,1,8);
                g.setColour(chosen ? accent : fg);
                g.fillRect(x+16+int(panValue*12.0f),202,5,8);
                drawMixerStatus(x, 214, ch.muted.load(), solo[size_t(p)].load());
            }
            text("TURN: SELECT PAD     PAD BANK: NEXT BANK", 12, 229, 296, 10, 9, dim, juce::Justification::centred);

        } else {
            text("PAD " + juce::String(pad%16+1) + "  /  BANK " + juce::String::charToString(juce::juce_wchar('A'+bank)), 16, 103, 280, 22, 15, fg);
            text("VOL " + juce::String(slot.gain.load(),2), 16, 130, 280, 19, 13, accent);
            meter(16,152,285,slot.gain.load()/2.0f,blue);
            text("K2 PAN " + juce::String(slot.pan.load(),2),16,168,280,20,13,fg);
            text("K1 VOLUME  /  K2 PAN  /  SELECTED PAD",16,196,288,13,10,dim);
        }
    } else if (pg == 5) {
        const bool sources = browserDirectory == juce::File();
        const auto browserRoots = browserStorageRoots();
        browserList(*files, browserIndex.load(), sources ? juce::String("STORAGE") : browserDirectory.getFileName(),
            "EMPTY FOLDER", [&](const juce::File& file) {
                if (sources) for (int root = 0; root < 3; ++root)
                    if (file == browserRoots[root]) return juce::String(browserRootNames[root]);
                return file.getFileName();
            });
        const int statusY = browserRowsTop + soundBrowserVisibleRows * browserRowHeight + 2;
        if (browserForAudioTrack.load()) {
            text(audioClipImportError ? juce::String(audioClipImportError) :
                     juce::String("PUSH OR B3 TO INSERT AT PLAYHEAD"),
                 17, statusY, 285, 12, 10, accent);
            text("S+B1 SEARCH  |  S+B3 MATCH  |  PAD 8 ORIGINAL", 17, statusY + 12, 285, 10, 9, dim);
        } else {
            const int destination = browserDestinationPad.load();
            const int result = browserAssignmentNotice.load();
            const auto padName = [](int p) {
                return "PAD " + juce::String(p % 16 + 1) + " / " +
                    juce::String::charToString(juce::juce_wchar('A' + p / 16));
            };
            text(padName(destination) + "  |  S+B2 EXPANSIONS", 17, statusY, 286, 12, 11, accent);
            if (!result) text("S+B1 SEARCH  |  S+B3 MATCH SAMPLES", 17, statusY + 12, 286, 10, 9, dim);
            if (result)
                text(padName(std::abs(result) - 1) + (result > 0 ? "  LOADED" : "  LOAD FAILED"),
                     17, statusY + 12, 286, 10, 9, result > 0 ? fg : juce::Colour(0xffff7777));
        }

    } else if (pg == 6) {
        box(9,69,302,121,panel);
        const int state=captureState.load();
        const bool recordingPad = state == 1 && rollingCapture.recording() && rollingCapture.activePad() >= 0;
        text(recordingPad ? "RECORDING PAD " + juce::String(rollingCapture.activePad() % 16 + 1) :
             state==1?"RECORDING INPUT":state==0?"READY TO SAMPLE":"PROCESSING TAKE",18,80,284,32,17,state==1?juce::Colour(0xffed5754):fg);
        text(juce::String(double(capturedFrames.load())/double(audio_rate),1)+" SEC",18,123,284,34,25,accent);
        text(rollingCapture.recording()
                 ? (state == 0 ? "TAP A PAD TO START  |  B1 CANCEL"
                               : state == 1 ? (rollingCapture.activePad() >= 0
                                    ? juce::String("TAP ANOTHER TO CHOP  |  SAME PAD OR STOP")
                                    : juce::String("PUSH WHEEL, STOP OR SAMPLE REC"))
                                    : juce::String("PREPARING PAD ASSIGNMENT"))
                 : "PUSH WHEEL: START / STOP",18,169,284,16,11,dim);
    } else if (pg == 7) {
        juce::Graphics::ScopedSaveState timelineDrawing(g);
        g.addTransform(juce::AffineTransform::translation(0.f, -float(opensampl_remote::arrangerTimelineLift)));
        const auto meter = meters[size_t(fromStudio ? studioMeter.load() : unsigned(projectMeter.load()))];
        const int ticksPerBar = fromStudio ? 4096 * meter.beats / meter.unit : projectBarTicks();
        const int focusedTrack = fromStudio ? studioCursorTrack.load() : playlistTrack.load();
        const int64_t playTick = fromStudio ? studioTick.load()
            : std::max<int64_t>(0, midiAbsoluteTick.load(std::memory_order_relaxed));
        const bool transportRunning = fromStudio ? studioConnected.load() && studioPlaying.load()
            : playing.load(std::memory_order_relaxed);
        const int cursorBar = fromStudio ? studioCursorBar.load() : playlistCursorBar.load();
        mainGradient({5.f, 69.f, 310.f, 170.f}, 5.f, 0xff15171f, 0xff040507);
        g.setColour(mainRed.withAlpha(.28f));
        g.drawRoundedRectangle(4.5f, 68.5f, 311.f, 170.5f, 5.f, 2.f);
        g.setColour(mainRed);
        g.drawRoundedRectangle(5.5f, 69.5f, 309.f, 169.f, 5.f, 1.f);
        mainGradient({7.f, 71.f, 306.f, 17.f}, 3.f, 0xff1b1d25, 0xff08090c);
        const int loopStart = arrangerLoopStartBar.load();
        const int loopEnd = arrangerLoopBars.load();
        const bool editLoop = !fromStudio && arrangerLoopEditing.load();
        const auto startLabel = "START " + juce::String(loopStart + 1);
        const auto endLabel = "END " + juce::String(loopEnd);
        const auto loopLabel = editLoop
            ? (arrangerLoopSelectEnd ? startLabel + "  [" + endLabel + "]" : "[" + startLabel + "]  " + endLabel)
                + "  PUSH"
            : juce::String("LOOP ") + (arrangerLoopEnabled.load() ? "ON" : "OFF") +
                "  " + juce::String(loopStart + 1) + "-" + juce::String(loopEnd) + " BARS";
        const auto timelineLabel = !fromStudio && arrangerMultiCopyOpen ?
            (arrangerMultiCopyStatus.isNotEmpty() ? arrangerMultiCopyStatus :
             "MULTI COPY  |  " + juce::String(int(arrangerMultiCopyClips.size())) + " SELECTED") :
            playlistTrackTypeEditing.load() ? juce::String("B1 UP  /  B3 DOWN") :
            arrangerCutTool ? (cutStatus.isEmpty() ? juce::String("PUSH CUT B3 EXPLODE B2 FOLD") : cutStatus) :
            loopLabel + (arrangerStretchTool ? " | S+P15 TRIM" : " | S+P15 RATE");
        g.setColour(mainRed);
        g.drawRoundedRectangle(11.f, 76.f, 9.f, 6.f, 2.5f, 1.f);
        g.drawLine(17.f, 74.f, 20.f, 76.f, 1.f);
        g.drawLine(14.f, 84.f, 11.f, 82.f, 1.f);
        juce::String clipSelectionLabel;
        if (!fromStudio && arrangerAudioSelection) {
            const auto ids = audioClipsInCursorBar();
            const auto selected = std::find(ids.begin(), ids.end(), playlistSelected.load());
            if (selected != ids.end())
                clipSelectionLabel = "AUDIO " + juce::String(int(selected - ids.begin()) + 1) +
                    "/" + juce::String(int(ids.size())) + " | S+PUSH MOVE";
        }
        const bool showTrackDelete = shiftHeld.load() && !arrangerMultiCopyOpen && playlistTrack.load() < arrangerTrackCount &&
            !flexerLaneSelected && !knobFxLaneSelected && !playlistTrackTypeEditing.load();
        const int countLeft = countInRemaining.load();
        const auto recordLabel = captureState.load() == 1 && arrangerCapture.load() ?
            (countLeft > 0 ? "COUNT-IN  " + juce::String(countLeft) : juce::String("RECORDING AUDIO")) : juce::String{};
        text(fromStudio ? juce::String(studioGrabbedClip.load() ? "MOVE CLIP  |  B2 DROP" : "STUDIO SESSION") :
             recordLabel.isNotEmpty() ? recordLabel : showTrackDelete ? juce::String("S+ERASE DELETE TRACK") :
             clipSelectionLabel.isEmpty() ? timelineLabel : clipSelectionLabel,25,72,173,16,9,mainRed);
        const char* typeNames[] = {"Drm", "Ins", "Aud", "Mix"};
        const int trackType = fromStudio ? flexibleTrack : arrangerTrackType(focusedTrack);
        const auto selectedTrackLabel = trackType >= 0 ? "T" + juce::String(playlistTrack.load()+1) + " " + typeNames[trackType] :
            juce::String(playlistTrack.load() == 32 ? "IN" : "MSTR");
        text(fromStudio ? "BAR " + juce::String(cursorBar + 1) + "  T" + juce::String(focusedTrack + 1) : playlistTrackTypeEditing.load() ? juce::String("PUSH ") + typeNames[std::clamp(playlistTypeChoice.load(),0,3)] : juce::String("BAR ") + juce::String(playing.load() && !arrangerMultiCopyOpen ? midiAbsoluteTick.load()/ticksPerBar+1 : playlistCursorBar.load()+1) + (knobFxLaneSelected ? "  KNOB FX" : flexerLaneSelected ? "  FLEXER" : "  " + selectedTrackLabel),177,72,130,16,9,mainWhite,juce::Justification::centredRight);
        // LOOP toggles arranger loop; SHIFT+LOOP enters/exits bar-length editing.
        auto arrangement = publishedPlaylist();
        if (fromStudio) {
            auto remote = std::make_shared<std::vector<opensampl_playlist::Clip>>();
            if (studioArrangement) {
                remote->reserve(studioArrangement->count);
                for (unsigned i = 0; i < studioArrangement->count; ++i) {
                    const auto& item = studioArrangement->clips[i];
                    opensampl_playlist::Clip clip;
                    clip.id = i + 1;
                    clip.track = item.track;
                    clip.kind = opensampl_playlist::Kind(item.kind);
                    clip.position = item.position;
                    clip.length = clip.sourceLength = clip.loopLength = item.length;
                    remote->push_back(std::move(clip));
                }
            }
            arrangement = std::move(remote);
        }
        const auto midiNotes = std::atomic_load(&midiPlayback);
        // Follow the audio transport only when arrangement playback is enabled.
        // In sequencer mode, keep the playlist edit viewport stationary and hide its playhead.
        // The Arranger must show the active playhead even when the transport
        // was started before Playlist Mode was explicitly enabled.
        const int playBar = int(playTick / ticksPerBar);
        const int barPixels = std::clamp(fromStudio ? studioPixelsPerBar.load() : playlistPixelsPerBar.load(), 16, 66);
        const int shownBars = std::max(1, (264 + barPixels - 1) / barPixels);
        const int firstBar = (!fromStudio && !arrangerMultiCopyOpen && transportRunning && arrangerFollowPlayhead.load())
            ? std::max(0, playBar - 2) : std::max(0, cursorBar - 2);
        // Keep the four visible track rows unique at the first and last track.
        const auto trackRows = arrangerTimelineRows(fromStudio);
        const int visibleTracks = std::min(int(trackRows.size()),
            std::clamp(fromStudio ? studioVisibleTracks.load() : playlistVisibleTracks.load(), 2, 8));
        const bool showFlexerLane = !flexerTakes.empty() || !flexerEvents.empty() ||
            flexerPerformanceRecording || flexerLaneSelected;
        const bool drawFlexerLane = !fromStudio && showFlexerLane;
        const auto knobTakes = std::atomic_load(&knobFxPlayback);
        const bool showKnobLane = !fromStudio && (knobFxOpen.load() || !knobTakes->empty());
        const int rowHeight = (133 - (drawFlexerLane ? 22 : 0) - (showKnobLane ? 20 : 0)) / visibleTracks;
        mainGradient({43.f, 89.f, 264.f, 16.f}, 0.f, 0xff191c25, 0xff090b10);
        g.setColour(juce::Colour(0xff3d424c));
        g.drawHorizontalLine(105, 8.f, 307.f);
        text("S+P5", 10, 89, 32, 15, 8, dim);
        auto firstMarker = arrangerMarkers.upper_bound(firstBar);
        if (firstMarker != arrangerMarkers.begin()) --firstMarker;
        for (auto marker = firstMarker;
             !fromStudio && marker != arrangerMarkers.end() && marker->first < firstBar + shownBars; ++marker) {
            const int x = 43 + std::max(0, marker->first - firstBar) * barPixels;
            const auto next = std::next(marker);
            const int right = next == arrangerMarkers.end() ? 307 :
                std::min(307, 43 + (next->first - firstBar) * barPixels);
            if (right - x < 5) continue;
            mainGradient({float(x), 89.f, float(right - x - 1), 9.f}, 0.f, 0xff632433, 0xff31121d);
            g.setColour(mainRed.withAlpha(.8f));
            g.fillRect(x, 89, 1, 9);
            text(juce::String::fromUTF8(marker->second.c_str()), x + 4, 89, right - x - 4, 9, 7, mainWhite);
        }
        for (int b = 0; b < shownBars; ++b) {
            const int x = 43 + b * barPixels;
            if (x + 5 >= 307) break;
            text(juce::String(firstBar + b + 1), x + 3, 98, std::min(barPixels - 4, 304 - x), 7, 6.5f, mainWhite);
            g.setColour(juce::Colour(0xff858895));
            g.drawVerticalLine(x, 101.f, 105.f);
        }
        const int beatsPerBar = meter.beats;
        const int cursorRow = arrangerTimelineRowIndex(trackRows, focusedTrack);
        const int firstTrack = std::clamp(cursorRow - (visibleTracks - 1), 0, int(trackRows.size()) - visibleTracks);
        const bool showLoop = !fromStudio && (arrangerLoopEnabled.load() || editLoop);
        const int loopLeft = std::clamp((loopStart - firstBar) * barPixels, 0, 264);
        const int loopRight = std::clamp((loopEnd - firstBar) * barPixels, 0, 264);
        for (int row=0;row<visibleTracks;++row) {
            const int track = trackRows[size_t(firstTrack + row)];
            const int y=106+row*rowHeight;
            const int laneHeight = rowHeight - 2;
            // Draw compact, font-independent track-type pictograms beside the
            // requested three-letter labels. Icons remain visible at 8-track zoom.
            const int laneType = fromStudio ? flexibleTrack : std::clamp(arrangerTrackType(track) < 0 ? flexibleTrack : arrangerTrackType(track), 0, 3);
            const bool trackMuted = fromStudio ? (track < 32 && (studioMixer[size_t(track)].load() & (1u << 14))) : track < arrangerTrackCount ? arrangerMuted[size_t(track)].load() : track == 32 && arrangerInputMute.load();
            const juce::Colour typeColour = trackMuted ? juce::Colour(0xff777b82) : laneType == 0 ? juce::Colour(0xffd99b5c) :
                                            laneType == 1 ? juce::Colour(0xff79baff) :
                                            laneType == 2 ? juce::Colour(0xff79d6a6) : juce::Colour(0xffc8a2f4);
            mainGradient({8.f, float(y), 34.f, float(laneHeight)}, 1.f,
                         trackMuted ? 0xff18191e : 0xff24262f, 0xff0a0c10);
            g.setColour(typeColour);
            g.fillRoundedRectangle(8.f, float(y + 2), 2.f, float(std::max(2, laneHeight - 4)), .8f);
            const float iy = float(y + std::max(1, (laneHeight - 11) / 2));
            g.setColour(typeColour);
            if (laneType == 0) { // drum with rim and two sticks
                g.drawEllipse(11.0f, iy+4.0f, 10.0f, 5.0f, 1.0f);
                g.drawLine(11.0f, iy+6.5f, 11.0f, iy+9.5f, 1.0f);
                g.drawLine(21.0f, iy+6.5f, 21.0f, iy+9.5f, 1.0f);
                g.drawLine(12.0f, iy+1.0f, 17.0f, iy+5.0f, 1.0f);
                g.drawLine(20.0f, iy+1.0f, 15.0f, iy+5.0f, 1.0f);
            } else if (laneType == 1) { // miniature piano keyboard
                g.drawRect(11.0f, iy+1.0f, 11.0f, 9.0f, 1.0f);
                g.drawVerticalLine(15, iy+5.0f, iy+10.0f);
                g.drawVerticalLine(19, iy+5.0f, iy+10.0f);
                g.fillRect(14.0f, iy+1.0f, 2.0f, 4.0f);
                g.fillRect(18.0f, iy+1.0f, 2.0f, 4.0f);
            } else if (laneType == 2) { // waveform
                juce::Path wave;
                wave.startNewSubPath(11.0f, iy+5.5f);
                wave.lineTo(13.0f, iy+5.5f); wave.lineTo(14.0f, iy+2.0f);
                wave.lineTo(16.0f, iy+9.0f); wave.lineTo(18.0f, iy+3.0f);
                wave.lineTo(20.0f, iy+5.5f); wave.lineTo(22.0f, iy+5.5f);
                g.strokePath(wave, juce::PathStrokeType(1.1f));
            } else { // automation graph with connecting points
                g.drawLine(11.0f, iy+9.0f, 11.0f, iy+1.0f, 1.0f);
                g.drawLine(11.0f, iy+9.0f, 22.0f, iy+9.0f, 1.0f);
                juce::Path graph;
                graph.startNewSubPath(12.0f, iy+7.0f);
                graph.lineTo(16.0f, iy+5.0f); graph.lineTo(19.0f, iy+6.0f);
                graph.lineTo(22.0f, iy+2.0f);
                g.strokePath(graph, juce::PathStrokeType(1.1f));
            }
            static const char* laneLabels[] = {"Drm", "Ins", "Aud", "Mix"};
            const int folder = !fromStudio && track < arrangerTrackCount ? arrangerFolderGroups[size_t(track)].load() : 0;
            const bool folderAnchor = folder && arrangerFolderAnchor(track) == track;
            const bool folded = folderAnchor && arrangerFolderCollapsed[size_t(folder - 1)].load();
            const juce::String laneLabel = folderAnchor ? (folded ? "F+" : "F-") :
                track == 32 ? "IN" : track == 33 ? "MSTR" : laneLabels[laneType];
            text(laneLabel,22,y,20,laneHeight,8,(!trackMuted && track==focusedTrack && !flexerLaneSelected && !knobFxLaneSelected)?accent:typeColour);
            mainGradient({42.f, float(y), 265.f, float(laneHeight)}, 0.f,
                         trackMuted ? 0xff151519 : 0xff12151d, 0xff080a0e);
            g.setColour(juce::Colour(0xff313541));
            g.drawHorizontalLine(y + laneHeight, 8.f, 307.f);
            if (showLoop && loopRight > loopLeft) {
                g.setColour(mainRed.withAlpha(0.11f));
                g.fillRect(43 + loopLeft, y, loopRight - loopLeft, laneHeight);
            }
            for (int b=0;b<shownBars;++b) {
                const int x=43+b*barPixels;
                if (x >= 307) break;
                g.setColour(juce::Colour(0xff343845));
                g.drawVerticalLine(x, float(y), float(y + laneHeight));
                g.setColour(juce::Colour(0xff191d26));
                for (int beat = 1; beat < beatsPerBar; ++beat) {
                    const int sub = x + beat * barPixels / beatsPerBar;
                    if (sub < 307) g.drawVerticalLine(sub, float(y), float(y + laneHeight));
                }
                if (firstBar + b == cursorBar) {
                    g.setColour(mainRed.withAlpha(.18f));
                    g.fillRect(x, y, std::min(barPixels, 307 - x), laneHeight);
                }
            }
            // Automation is NOT a mixer track. Its lanes are child rows of the
            // source track, keyed by the recorded insert slot and parameter.
            // Draw them after the parent MIDI/audio clip so the two never overlap.
            std::vector<std::pair<int,int>> automationKeys;
            for (const auto& region : insertAutomationClips) {
                if (fromStudio || region.channel != track) continue;
                const std::pair<int,int> key{region.slot,region.parameter};
                if (std::find(automationKeys.begin(),automationKeys.end(),key)==automationKeys.end())
                    automationKeys.push_back(key);
            }
            // The MPC Sample display is only 320x240. Show one or two compact
            // child lanes depending on vertical zoom; do not create audio buses.
            const auto selectedAutomation = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
                [&](const auto& region) { return region.channel == track && region.id == selectedInsertAutomationClip; });
            if (selectedAutomation != insertAutomationClips.end()) {
                const auto key = std::make_pair(int(selectedAutomation->slot), int(selectedAutomation->parameter));
                const auto found = std::find(automationKeys.begin(), automationKeys.end(), key);
                if (found != automationKeys.end()) std::rotate(automationKeys.begin(), found, std::next(found));
            }
            const int laneCount = std::min(int(automationKeys.size()), rowHeight >= 32 ? 2 : 1);
            const int childHeight = laneCount ? std::max(7, std::min(12,(rowHeight-10)/(laneCount+1))) : 0;
            const int parentHeight = std::max(7,laneHeight-laneCount*childHeight);
            if (folded) {
                g.setColour(typeColour.withAlpha(.5f));
                for (const auto& c : *arrangement) {
                    if (c.track == track || c.track < 0 || c.track >= arrangerTrackCount ||
                        arrangerFolderGroups[size_t(c.track)].load() != folder) continue;
                    const int x0 = 43 + int(std::clamp<int64_t>((c.position - int64_t(firstBar) * ticksPerBar) * barPixels / ticksPerBar, 0, 264));
                    const int x1 = 43 + int(std::clamp<int64_t>((c.position + c.length - int64_t(firstBar) * ticksPerBar) * barPixels / ticksPerBar, 0, 264));
                    if (x1 > x0) g.fillRect(x0, y + 1, x1 - x0, std::max(2, parentHeight / 3));
                }
            }
            for (const auto& c:*arrangement) {
                if (c.track!=track) continue;
                const int x0=43+int(std::clamp<int64_t>((c.position-int64_t(firstBar)*ticksPerBar)*barPixels/ticksPerBar,0,264));
                const int x1=43+int(std::clamp<int64_t>((c.position+c.length-int64_t(firstBar)*ticksPerBar)*barPixels/ticksPerBar,0,264));
                if (x1<=x0) continue;
                const bool groupSelected = !fromStudio && arrangerMultiCopyOpen &&
                    std::find(arrangerMultiCopyClips.begin(), arrangerMultiCopyClips.end(), c.id) != arrangerMultiCopyClips.end();
                const bool focused = !fromStudio && arrangerMultiCopyOpen && c.id == arrangerMultiCopyFocus;
                const bool isSelected = groupSelected || c.id == (fromStudio ? studioId : playlistSelected.load());
                const bool isDragging = isSelected && (fromStudio ? studioGrabbedClip.load() == c.id : playlistMoving.load());
                static constexpr uint32_t trackPalette[] = {
                    0xff287e73, 0xff3182ce, 0xffa05bd4, 0xffd35b70,
                    0xffd68b3d, 0xffb5a448, 0xff3e9c9a, 0xff5d73c7,
                    0xffb765a5, 0xffad754a, 0xff5e9e60, 0xffa6a6b3};
                const auto trackColour = juce::Colour(trackPalette[size_t(std::clamp(
                    fromStudio ? track % 12 : playlistTrackColors[size_t(track)].load(), 0, 11))]);
                const auto clipColour = trackMuted ? juce::Colour(isSelected ? 0xff686c72 : 0xff494c51) : isDragging ? juce::Colour(0xffffb347)
                                                 : (isSelected ? trackColour.brighter(0.35f) : trackColour);
                const float clipX = float(x0 + 1);
                const float clipY = float(y + 2);
                const float clipH = float(std::max(7, parentHeight - 4));
                const float clipW = float(x1 - x0 - 2);
                if (clipW > 0.f) {
                    const juce::Rectangle<float> body {clipX, clipY, clipW, clipH};
                    mainGradient(body, 2.5f, clipColour.brighter(.32f).getARGB(), clipColour.darker(.36f).getARGB());
                    g.setColour(clipColour.brighter(.48f).withAlpha(.9f));
                    g.drawRoundedRectangle(body.reduced(.35f), 2.5f, .75f);
                    if (groupSelected || focused) {
                        g.setColour(focused ? juce::Colours::white : mainWhite.withAlpha(.8f));
                        g.drawRoundedRectangle(body.reduced(.6f), 2.5f, focused ? 1.6f : 1.f);
                    }
                }
                bool audioWaveDrawn = false;
                const bool stackAudioLabel = clipH >= 20.f && clipW >= 48.f;
                if (!fromStudio && c.kind == opensampl_playlist::Kind::Audio && clipW >= 3.0f && clipH >= 6.0f) {
                    const auto previews = std::atomic_load(&waveformPreviews);
                    const auto found = previews->find(c.source);
                    if (found != previews->end() && found->second.frames > 0) {
                        const auto& preview = found->second;
                        audioWaveDrawn = true;
                        const float labelSpace = stackAudioLabel ? 9.f : 0.f;
                        const float center = clipY + labelSpace + (clipH - labelSpace) * .5f;
                        const float scale = std::max(1.f, (clipH - labelSpace - 4.f) * .48f);
                        const float pxPerTick = float(barPixels)/float(ticksPerBar);
                        const float timelineX = 43.0f + float(c.position-int64_t(firstBar)*ticksPerBar)*pxPerTick;
                        const int columns = std::max(1,int(clipW));
                        for (int col=0;col<columns;++col) {
                            const float x=clipX+float(col)+0.5f;
                            const int64_t localTick=int64_t((x-timelineX)/pxPerTick);
                            const double source=opensampl_playlist::audioSourceTick(c,double(localTick));
                            if (source<0) continue;
                            const double seconds=double(source)*60.0/(1024.0*double(std::max(1.f,bpm.load())));
                            const double frame=seconds*double(preview.sampleRate);
                            if (frame<0 || frame>=double(preview.frames)) continue;
                            const size_t index=std::min(preview.peaks.size()-1,
                                size_t(frame/double(preview.frames)*double(preview.peaks.size())));
                            const float amplitude=preview.peaks[index];
                            // A bright, level-sensitive gradient against the track tint.
                            const auto waveColour=amplitude>0.72f ? juce::Colour(0xffffd78a) :
                                                  amplitude>0.36f ? juce::Colour(0xff8cdbf5) :
                                                                    juce::Colour(0xff61b4dc);
                            g.setColour((trackMuted ? juce::Colour(0xffa2a5aa) : waveColour).withAlpha(isSelected?1.0f:0.92f));
                            g.drawVerticalLine(int(x),center-amplitude*scale,center+amplitude*scale);
                        }
                    }
                }

                if (isSelected) {
                    // Bright outline and edge grips make selection visible even
                    // on displays with limited colour fidelity.
                    g.setColour(juce::Colour(trackMuted ? 0xffaeb0b4 : 0xff79f1ff).withAlpha(.65f));
                    if (clipW > 0.f) g.drawRoundedRectangle(clipX, clipY, clipW, clipH, 2.f, 1.f);
                    g.fillRect(x0 + 2, y + 4, 2, std::max(3, parentHeight - 8));
                    g.fillRect(x1 - 4, y + 4, 2, std::max(3, parentHeight - 8));

                }
                // Draw the non-destructive fade envelope directly on the clip.
                // Clip edges can be outside the viewport, so derive endpoints
                // from the actual timeline positions and clip fade lengths.
                if (clipW >= 3.0f && clipH >= 7.0f) {
                    const float timelineLeft = 43.0f + float(c.position - int64_t(firstBar)*ticksPerBar) * (float(barPixels) / float(ticksPerBar));
                    const float timelineRight = timelineLeft + float(c.length) * (float(barPixels) / float(ticksPerBar));
                    const float top = clipY + 2.0f;
                    const float bottom = clipY + clipH - 2.0f;
                    const float leftEdge = std::max(clipX + 1.0f, timelineLeft);
                    const float rightEdge = std::min(clipX + clipW - 1.0f, timelineRight);
                    g.setColour(juce::Colours::white.withAlpha(0.92f));
                    if (c.fadeIn > 0) {
                        const float fadeEnd = timelineLeft + float(c.fadeIn) * (float(barPixels) / float(ticksPerBar));
                        const float a = std::max(leftEdge, timelineLeft);
                        const float b = std::min(rightEdge, fadeEnd);
                        if (b > a) {
                            const float ya = bottom - (a - timelineLeft) / std::max(1.0f, fadeEnd - timelineLeft) * (bottom - top);
                            const float yb = bottom - (b - timelineLeft) / std::max(1.0f, fadeEnd - timelineLeft) * (bottom - top);
                            g.drawLine(a, ya, b, yb, 1.4f);
                        }
                    }
                    if (c.fadeOut > 0) {
                        const float fadeStart = timelineRight - float(c.fadeOut) * (float(barPixels) / float(ticksPerBar));
                        const float a = std::max(leftEdge, fadeStart);
                        const float b = std::min(rightEdge, timelineRight);
                        if (b > a) {
                            const float ya = top + (a - fadeStart) / std::max(1.0f, timelineRight - fadeStart) * (bottom - top);
                            const float yb = top + (b - fadeStart) / std::max(1.0f, timelineRight - fadeStart) * (bottom - top);
                            g.drawLine(a, ya, b, yb, 1.4f);
                        }
                    }
                }
                // Draw real note positions from the same immutable MIDI snapshot used
                // by sequencer playback. Never generate decorative/fake notes.
                if (c.kind == opensampl_playlist::Kind::Pattern && clipW >= 7 && clipH >= 8) {
                    const int patternIndex = opensampl_playlist::sequenceIndex(c.source);
                    if (patternIndex >= 0) {
                        const int64_t barMicroticks = int64_t(midi_grid::ticks_per_bar) * 16;
                        const int64_t sourcePeriod = c.loop ? std::max<int64_t>(1,c.loopLength) : barMicroticks;
                        const float pixelsPerTick = float(barPixels) / float(ticksPerBar);
                        const bool padNotes = !fromStudio &&
                            !std::atomic_load(&sequenceInstruments[size_t(patternIndex)]);
                        const float minimumWidth = padNotes
                            ? std::max(2.f, float(midi_grid::Editor::grid(32) * 16) * pixelsPerTick) : 1.f;
                        g.setColour(trackMuted ? juce::Colour(0xffadb0b4) :
                            isDragging ? juce::Colours::black.withAlpha(0.8f) : juce::Colours::white.withAlpha(0.85f));
                        for (const auto& note : midiNotes->notes) {
                            if (note.pattern != patternIndex) continue;
                            const int64_t noteStart = int64_t(note.start)*16 + note.fine;
                            const int64_t noteDuration = note.durationMicro > 0 ? note.durationMicro : int64_t(note.length)*16;
                            if (noteDuration <= 0) continue;
                            // A looping clip may repeat the pattern within the same bar.
                            const int64_t repetitions = c.loop ? std::min<int64_t>(128, (c.length + sourcePeriod - 1)/sourcePeriod + 1) : 1;
                            for (int64_t repeat=0;repeat<repetitions;++repeat) {
                                const int64_t local = repeat*sourcePeriod + noteStart - c.sourceOffset;
                                if (local >= c.length || local+noteDuration <= 0) continue;
                                const float left = float(c.position + local - int64_t(firstBar)*ticksPerBar)*pixelsPerTick + 43.0f;
                                const float clippedLeft = std::max(clipX + 2.f, left);
                                const float actualRight = left + float(noteDuration) * pixelsPerTick;
                                // A downbeat falls under the clip border. Anchor
                                // its glyph to the inside edge before widening it.
                                const float right = padNotes ? std::max(actualRight, clippedLeft + minimumWidth) : actualRight;
                                const float clippedRight = std::min(clipX + clipW - 2.f, right);
                                if (actualRight <= float(x0) || clippedRight <= clippedLeft) continue;
                                const float pitchFraction = float(std::clamp(note.pitch,0,127))/127.0f;
                                const float noteY = clipY + 2.0f + (1.0f-pitchFraction)*std::max(1.0f,clipH-6.0f);
                                g.fillRect(clippedLeft,noteY,std::max(1.0f,clippedRight-clippedLeft),1.5f);
                            }
                        }
                    }
                } else if (!audioWaveDrawn || stackAudioLabel) {
                    text(fromStudio ? "CLIP " + juce::String(c.id) : (c.kind == opensampl_playlist::Kind::Audio ? "A:" : "P") + juce::String(c.source),
                         x0 + 5, y + 2, std::max(0, x1 - x0 - 9),
                         audioWaveDrawn ? 9 : std::max(7, parentHeight - 4), audioWaveDrawn ? 7 : 9,
                         isDragging ? juce::Colours::black : mainWhite);
                }
                // Selection reticle is the FINAL clip overlay: waveform, fades,
                // MIDI notes and labels must never paint over the corner brackets.
                if (isSelected && clipW >= 5.0f && clipH >= 7.0f) {
                    const float phase = float(juce::Time::getMillisecondCounter() % 1400u) / 1400.0f;
                    const float pulse = 0.5f + 0.5f * std::sin(phase * 6.2831853f);
                    const float inset = 0.6f + 0.7f * pulse;
                    const float l = clipX + inset, r = clipX + clipW - inset;
                    const float t = clipY + inset, b = clipY + clipH - inset;
                    const float arm = std::max(1.5f, std::min(7.0f, std::min((r-l)*0.35f, (b-t)*0.45f)));
                    const auto cyan = juce::Colour(trackMuted ? 0xffafb2b7 : 0xff65efff).withAlpha(0.82f + 0.18f*pulse);
                    const auto drawCorners = [&](float width) {
                        g.drawLine(l,t,l+arm,t,width); g.drawLine(l,t,l,t+arm,width);
                        g.drawLine(r-arm,t,r,t,width); g.drawLine(r,t,r,t+arm,width);
                        g.drawLine(l,b-arm,l,b,width); g.drawLine(l,b,l+arm,b,width);
                        g.drawLine(r-arm,b,r,b,width); g.drawLine(r,b-arm,r,b,width);
                    };
                    g.setColour(juce::Colours::black.withAlpha(0.75f));
                    drawCorners(3.3f);
                    g.setColour(cyan);
                    drawCorners(1.9f);
                }
            }
            // Separate automation child lanes. They control their parent's FX
            // parameters and never appear in playlistTrackTypes or the mixer.
            for (int lane=0; lane<laneCount; ++lane) {
                const auto key = automationKeys[size_t(lane)];
                const int childY = y + parentHeight + lane*childHeight;
                const bool focusedLane = std::any_of(insertAutomationClips.begin(), insertAutomationClips.end(),
                    [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip &&
                        c.channel == track && c.slot == key.first && c.parameter == key.second; });
                g.setColour(juce::Colour(trackMuted ? 0xff26282b : focusedLane ? 0xff493665 : 0xff242033));
                g.fillRect(42,childY,264,childHeight);
                g.setColour(juce::Colour(0xffb9a2da));
                static constexpr const char* mixerLabels[] = {"VOL", "PAN", "MUTE", "SOLO"};
                text(key.first == mixerAutomationSlot ? juce::String(mixerLabels[key.second]) :
                     "A" + juce::String(key.first+1) + ":" + juce::String(key.second+1),
                     11,childY,29,childHeight,7,juce::Colour(trackMuted ? 0xff777b82 : 0xffc8a2f4));
                const int64_t visibleStart = int64_t(firstBar)*ticksPerBar;
                const int64_t visibleEnd = visibleStart + int64_t(shownBars)*ticksPerBar;
                for (const auto& region : insertAutomationClips) {
                    if (region.channel != track || region.slot != key.first ||
                        region.parameter != key.second || region.end <= visibleStart ||
                        region.start >= visibleEnd) continue;
                    const float x0 = 43.f + float(std::max(region.start,visibleStart)-visibleStart)*barPixels/float(ticksPerBar);
                    const float x1 = 43.f + float(std::min(region.end,visibleEnd)-visibleStart)*barPixels/float(ticksPerBar);
                    const bool selected = region.id == selectedInsertAutomationClip;
                    g.setColour(juce::Colour(trackMuted ? 0xff8b8e93 : 0xffa77ad7).withAlpha(selected ? 0.55f : 0.32f));
                    g.fillRoundedRectangle(x0,float(childY+1),std::max(2.f,x1-x0),float(std::max(2,childHeight-2)),2.f);
                    juce::Path curve;
                    bool firstPoint=true;
                    for (const auto& point : insertAutomationPoints) {
                        if (point.channel != region.channel || point.slot != region.slot ||
                            point.parameter != region.parameter || point.tick < region.start ||
                            point.tick >= region.end || point.tick < visibleStart || point.tick > visibleEnd) continue;
                        const float px=43.f+float(point.tick-visibleStart)*barPixels/float(ticksPerBar);
                        const float py=float(childY+2)+(1.f-point.value)*float(std::max(1,childHeight-5));
                        if (firstPoint) { curve.startNewSubPath(px,py); firstPoint=false; }
                        else curve.lineTo(px,py);
                        if (selected && point.tick == selectedAutomationPointTick) {
                            g.setColour(juce::Colours::white);
                            g.fillEllipse(px-2.5f,py-2.5f,5.f,5.f);
                        }
                    }
                    g.setColour(trackMuted ? juce::Colour(0xffaeb0b4) :
                                selected ? juce::Colours::white : juce::Colour(0xffc8a2f4));
                    g.strokePath(curve,juce::PathStrokeType(1.2f));
                    if (selected) g.drawRoundedRectangle(x0,float(childY+1),std::max(2.f,x1-x0),float(std::max(2,childHeight-2)),2.f,1.f);
                }
            }
        }
        if (showKnobLane) {
            const int y = drawFlexerLane ? 198 : 218;
            box(10, y, 298, 19, juce::Colour(0xff391f22), knobFxEditing.load() || knobFxLaneSelected);
            text("KNOB FX", 11, y, 32, 19, 7, accent);
            const int64_t begin = int64_t(firstBar) * ticksPerBar;
            const int64_t end = begin + int64_t(shownBars) * ticksPerBar;
            const auto drawTake = [&](const opensampl_knob_fx::Take& take, bool selected, bool recordingTake) {
                if (take.end <= begin || take.start >= end) return;
                const int x = 43 + int(std::max<int64_t>(0, take.start - begin) * barPixels / ticksPerBar);
                const int right = 43 + int((std::min(end, take.end) - begin) * barPixels / ticksPerBar);
                const int width = std::min(307 - x, std::max(2, right - x));
                if (width <= 0) return;
                box(x, y + 3, width, 13, juce::Colour(recordingTake ? 0xffd34643 : 0xffa05257), selected);
            };
            for (size_t i = 0; i < knobTakes->size(); ++i)
                drawTake((*knobTakes)[i], (knobFxEditing.load() || knobFxLaneSelected) && int(i) == knobFxTake, false);
            if (knobFxRecording) {
                for (const auto& take : knobFxStaged) drawTake(take, false, false);
                if (!knobFxPending.points.empty()) drawTake(knobFxPending, true, true);
            }
        }
        // Dedicated master FX performance lane, outside the ordinary track list.
        if (!fromStudio) if (showFlexerLane) {
            const int laneY = 218;
            g.setColour(juce::Colour(0xff24122f));
            g.fillRect(10,laneY,298,20);
            if (flexerLaneSelected) {
                g.setColour(juce::Colour(0xffd58aff));
                g.drawRect(10,laneY,298,20,1);
                // The selected clip is highlighted below; no bar reticle on FLEXER.
            }
            g.setColour(juce::Colour(0xffd58aff));
            g.setFont(juce::Font(opensampl_display::type(8.f)));
            g.drawText(flexerBypassed.load() ? "FX OFF" : "FLEXER",
                       11, laneY+2, 31, 15, juce::Justification::centredLeft);
            const int64_t visibleStart = int64_t(firstBar) * ticksPerBar;
            const int64_t visibleEnd = visibleStart + int64_t(shownBars) * ticksPerBar;
            // Separate overlapping takes into two visible rows, with a gap,
            // contrasting outlines and take numbers. Keep their real timeline positions.
            for (size_t takeIndex = 0; takeIndex < flexerTakes.size(); ++takeIndex) {
                const auto& take = flexerTakes[takeIndex];
                const int64_t displayEnd = std::max(take.end, take.start + 1);
                if (displayEnd <= visibleStart || take.start >= visibleEnd) continue;
                const float rawX0 = 43.f + float(std::max(take.start, visibleStart)-visibleStart)*float(barPixels)/float(ticksPerBar);
                const float rawX1 = 43.f + float(std::min(displayEnd, visibleEnd)-visibleStart)*float(barPixels)/float(ticksPerBar);
                const float x0 = rawX0 + 1.f;
                const float width = std::max(4.f, rawX1 - rawX0 - 2.f);
                const float y = float(laneY + 2 + int(takeIndex % 2) * 9);
                const bool selected = flexerLaneSelected && int(takeIndex) == flexerSelectedTake;
                g.setColour(selected ? juce::Colour(0xff7535b0) : juce::Colour(0xff4c206d));
                g.fillRoundedRectangle(x0, y, width, 8.f, 1.f);
                g.setColour(selected ? juce::Colour(0xff65efff) : juce::Colour(0xffd58aff));
                g.drawRoundedRectangle(x0, y, width, 8.f, 1.f, selected ? 1.5f : 0.8f);
                if (width >= 10.f) {
                    g.setFont(juce::Font(opensampl_display::type(7.f)));
                    g.drawText(juce::String(int(takeIndex) + 1),
                               juce::Rectangle<float>(x0 + 2.f, y, width - 3.f, 8.f),
                               juce::Justification::centredLeft, true);
                }
            }
        }
        if (flexerDeleteAllConfirm) {
            opensampl_popup::card(g, {34.f, 86.f, 252.f, 63.f});
            g.setColour(opensampl_popup::ink);
            g.setFont(juce::Font(opensampl_display::type(11.f)));
            g.drawText("DELETE ALL FLEXER TAKES?",42,94,236,20,juce::Justification::centred);
            g.setFont(juce::Font(opensampl_display::type(9.f)));
            g.drawText("B1 YES        B2 CANCEL",42,120,236,18,juce::Justification::centred);
        }
        // Persistent edit-cell reticle at the cursor bar / active track intersection.
        // Unlike the clip reticle, this remains visible on an empty cell and
        // follows encoder navigation even when no clip is selected.
        {
            if ((fromStudio || (!flexerLaneSelected && !knobFxLaneSelected)) &&
                cursorBar >= firstBar && cursorBar < firstBar + shownBars &&
                cursorRow >= firstTrack && cursorRow < firstTrack + visibleTracks) {
                const float left = 43.0f + float(cursorBar - firstBar) * float(barPixels) + 1.5f;
                const float right = std::min(305.0f, left + float(barPixels) - 3.0f);
                const float top = 108.0f + float(cursorRow - firstTrack) * float(rowHeight);
                const float bottom = top + float(rowHeight - 6);
                if (right > left + 4.0f && bottom > top + 4.0f) {
                    const float phase = float(juce::Time::getMillisecondCounter() % 1400u) / 1400.0f;
                    const float pulse = 0.5f + 0.5f * std::sin(phase * 6.2831853f);
                    const float arm = std::min(7.0f, std::min((right-left)*0.35f, (bottom-top)*0.45f));
                    const auto corners = [&](float width) {
                        g.drawLine(left,top,left+arm,top,width); g.drawLine(left,top,left,top+arm,width);
                        g.drawLine(right-arm,top,right,top,width); g.drawLine(right,top,right,top+arm,width);
                        g.drawLine(left,bottom-arm,left,bottom,width); g.drawLine(left,bottom,left+arm,bottom,width);
                        g.drawLine(right-arm,bottom,right,bottom,width); g.drawLine(right,bottom-arm,right,bottom,width);
                    };
                    g.setColour(juce::Colours::black.withAlpha(0.85f));
                    corners(3.2f);
                    g.setColour(juce::Colour(0xff65efff).withAlpha(0.78f + 0.22f*pulse));
                    corners(1.8f);
                }
            }
        }
        if (showLoop) {
            for (const int boundary : {loopStart, loopEnd}) {
                const int x = (boundary - firstBar) * barPixels;
                if (x < 0 || x > 264) continue;
                const bool focused = editLoop && (boundary == loopEnd) == arrangerLoopSelectEnd;
                g.setColour(focused ? mainWhite : mainRed);
                g.fillRect(43 + std::clamp(x, 0, 262), 104, 2, 135);
            }
        }
        // Draw above the clips so the playback position is always visible.
        // The playhead and clips share the project bar scale.
        {
            const int64_t visibleStart = int64_t(firstBar) * ticksPerBar;
            const int64_t visibleEnd = visibleStart + int64_t(shownBars) * ticksPerBar;
            const int64_t indicatorTick = transportRunning ? playTick : int64_t(cursorBar) * ticksPerBar +
                (!fromStudio && arrangerCutTool ? playlistFineOffset.load() : 0);
            if (indicatorTick >= visibleStart && indicatorTick < visibleEnd) {
                const float px = 43.0f + float(double(indicatorTick - visibleStart) * double(barPixels) / double(ticksPerBar));
                g.setColour(juce::Colour(0xffffe26b));
                g.fillRect(px - 1.0f, 104.0f, 2.0f, 135.0f);
                juce::Path triangle;
                triangle.addTriangle(px - 5.0f, 104.0f, px + 5.0f, 104.0f, px, 110.0f);
                g.fillPath(triangle);
            }
        }
    } else if (pg == 8) {
        box(9,69,302,121,panel);
        text("DRIVE",18,80,100,22,13,fg);text(juce::String(drive.load(),2),243,80,55,22,13,accent,juce::Justification::centredRight);
        meter(18,107,282,drive.load(),accent);
        text("LOW PASS",18,125,100,22,13,fg);text(juce::String(cutoff.load(),2),243,125,55,22,13,accent,juce::Justification::centredRight);
        meter(18,152,282,cutoff.load(),blue);
        text("PUSH: SELECT  /  WHEEL: EDIT",18,172,284,17,11,dim);
    } else {
        if (projectDeleteConfirm.load() || projectLoadConfirm.load() || projectNewConfirm.load() ||
            projectOverwriteConfirm.load() || projectNaming.load())
            opensampl_popup::card(g, {9.f, 69.f, 302.f, 153.f});
        if (projectDeleteConfirm.load()) {
            text("DELETE PROJECT?",18,106,280,22,15,accent);
            text(projectDeleteTarget.getFileName(),18,134,280,18,11,fg);
            text("THIS CANNOT BE UNDONE",18,159,280,16,11,accent);
            text("B2 DELETE       B1 BACK",18,181,280,17,11,fg);
        } else if (projectLoadConfirm.load()) {
            text("OPEN SELECTED PROJECT?",18,110,280,22,14,accent);
            text(projectLoadTarget.getFileName(),18,140,280,20,11,fg);
            text("Unsaved changes will be replaced.",18,160,280,15,10,dim);
            text("B2 OPEN       B1 BACK",18,178,280,18,10,fg);
        } else if (projectNewConfirm.load()) {
            text("CREATE EMPTY PROJECT?",18,110,280,22,14,accent);
            text("UNSAVED CHANGES WILL BE LOST",18,140,280,20,10,fg);
            text("B2 NEW       B1 BACK",18,176,280,18,10,fg);
        } else if (projectOverwriteConfirm.load()) {
            text("OVERWRITE PROJECT?",18,110,280,22,15,accent);
            text(projectOverwriteTarget.getFileName(),18,140,280,20,11,fg);
            text("B3 OVERWRITE       B1 BACK",18,176,280,18,11,fg);
        } else if (projectNaming.load()) {
            if (projectNameClearConfirm.load()) {
                text("CLEAR ENTIRE NAME?",18,108,280,20,14,accent);
                text("B2 CLEAR / B1 BACK",18,155,280,17,11,fg);
            } else if (projectNamePresetsOpen.load()) {
                const auto& cat=projectPresetCategories[size_t(projectPresetCategory.load())];
                text("NAME PRESETS",18,102,280,19,13,accent);
                text("CATEGORY: " + juce::String(cat.label),18,125,280,18,11,projectPresetChooseCategory.load()?accent:fg);
                text("PRESET: " + juce::String(cat.names[size_t(projectPresetIndex.load())]),18,150,280,18,11,projectPresetChooseCategory.load()?fg:accent);
                text("PUSH SELECT  +/- CATEGORY/PRESET",18,181,285,13,9,dim);
                text("B1 BACK",18,201,280,13,10,fg);
            }
        } else {
            const auto projects = std::atomic_load(&projectFiles);
            const auto location = projectDirectory.isDirectory() ? projectDirectory.getFileName() : juce::String("PROJECTS");
            browserList(*projects, projectIndex.load(), location, "NO PROJECTS  |  SHIFT+B2 NEW",
                [](const juce::File& file) {
                    return file.isDirectory() ? file.getFileName() : file.getFileNameWithoutExtension();
                });
            const int previewY = browserRowsTop + browserVisibleRows * browserRowHeight + 4;
            text(projectPreviewEnabled.load() ? "AUTO PREVIEW ON" : "AUTO PREVIEW OFF",
                 18, previewY, 138, 13, 10, accent);
            const char* previewMessage = "";
            if (!projects->empty() && !projectPreviewAvailable()) previewMessage = "NO PREVIEW WAV";
            else {
                switch (projectPreviewStatus.load()) {
                    case ProjectPreviewStatus::Reading: previewMessage = "READING PREVIEW"; break;
                    case ProjectPreviewStatus::Ready: previewMessage = "PREVIEW READY"; break;
                    case ProjectPreviewStatus::Unreadable: previewMessage = "CANNOT READ PREVIEW"; break;
                    case ProjectPreviewStatus::Silent: previewMessage = "SILENT PREVIEW"; break;
                    case ProjectPreviewStatus::Idle: break;
                }
            }
            text(previewMessage, 160, previewY, 145, 13, 9, dim);
            text("ERASE: DELETE",18,215,284,11,9,accent);
        }
    }
    // Modal stays within the 320x240 screen; wrap destination list on rows.
    if (padCopyActive && pg == 0) {
        g.setColour(juce::Colour(0xe90d141b)); g.fillRoundedRectangle(12.0f,75.0f,296.0f,138.0f,7.0f);
        g.setColour(accent); g.drawRoundedRectangle(12.0f,75.0f,296.0f,138.0f,7.0f,1.0f);
        text("COPY PAD " + juce::String(padCopySource%16+1) + " (BANK " +
            juce::String::charToString(juce::juce_wchar('A'+padCopySource/16)) + ")",20,81,280,19,13,fg);
        text("TAP DESTINATION PADS",20,102,280,16,10,accent);
        juce::String destinations;
        for (int i=0;i<128;++i) if (padCopyDestinations[size_t(i)]) {
            if (destinations.isNotEmpty()) destinations += ", ";
            destinations += juce::String::charToString(juce::juce_wchar('A'+i/16)) +
                juce::String(i%16+1);
        }
        if (destinations.isEmpty()) destinations = "NONE SELECTED";
        // Fixed-width columns prevent long lists from overlapping the dialog.
        juce::StringArray entries;
        entries.addTokens(destinations, ",", "");
        for (int row=0;row<4;++row) {
            juce::String lineText;
            for (int col=0;col<8;++col) {
                const int index=row*8+col;
                if (index >= entries.size()) break;
                if (lineText.isNotEmpty()) lineText += ", ";
                lineText += entries[index].trim();
            }
            if (lineText.isNotEmpty()) text(lineText,20,122+row*16,280,15,10,fg);
        }
        if (entries.size()>32) text("+"+juce::String(entries.size()-32)+" MORE",222,184,77,13,9,accent,juce::Justification::centredRight);
        text("RELEASE SHIFT / ERASE TO COPY",20,195,280,14,9,dim);
    }
    if (pg == 1 && editTab.load() == 1 && manualChopClearConfirm.load()) {
        opensampl_popup::card(g, {12.f, 73.f, 296.f, 137.f});
        text("CLEAR ALL SLICES?",22,91,276,26,19,fg,juce::Justification::centred);
        text("THIS REMOVES ALL MANUAL CHOPS",22,127,276,20,11,dim,juce::Justification::centred);
        text("B1: YES",24,171,124,21,15,accent,juce::Justification::centred);
        text("B3: CANCEL",164,171,131,21,15,fg,juce::Justification::centred);
    }
    if (pg == 0 && clearPadConfirm.load() >= 0) {
        const int target = clearPadConfirm.load();
        opensampl_popup::card(g, {12.f, 73.f, 296.f, 137.f});
        const juce::String padLabel = juce::String::charToString(juce::juce_wchar('A' + target/16)) + juce::String(target%16+1);
        text("CLEAR PAD " + padLabel + "?",22,91,276,26,19,fg,juce::Justification::centred);
        text("REMOVE SAMPLE ASSIGNMENT",22,127,276,20,11,dim,juce::Justification::centred);
        text("B1: YES",24,171,124,21,15,accent,juce::Justification::centred);
        text("B2: CANCEL",164,171,131,21,15,fg,juce::Justification::centred);
    }
    if (sequenceSelector.load()) {
        opensampl_popup::card(g, {3.f, 44.f, 314.f, 183.f});
        text("SEQUENCES " + juce::String(sequenceSelectorBank.load()*16+1) + "-" + juce::String(sequenceSelectorBank.load()*16+16), 12, 54, 296, 22, 16, fg);
        text(sequenceCopyConfirm.load() >= 0 ? "REPLACE SEQUENCE? B1 YES / B3 NO" :
             sequenceCopySource.load() == -2 ? "COPY: SELECT LIT SOURCE PAD" :
             sequenceCopySource.load() >= 0 ? "COPY: SELECT DESTINATION PAD" :
             sequenceEraseArmed ? "ERASE: SELECT A LIT SEQUENCE PAD" :
             "WHEEL: BANK   ERASE: DELETE   SHIFT+ERASE: COPY", 12, 78, 296, 18, 9, dim);
        for (int i = 0; i < 16; ++i) {
            const int seq = sequenceSelectorBank.load() * 16 + i;
            const int x = 12 + (i % 4) * 76, y = 102 + (3 - i / 4) * 30;
            const bool selected = activePattern.load() == seq;
            const bool created = sequenceCreated[size_t(seq)].load();
            box(x, y, 68, 28, selected ? juce::Colour(0xffb52b38) :
                created ? juce::Colour(0xff205aaf) : panel, selected);
            text("SEQ " + juce::String(seq + 1), x, y+2, 68, 16, 11,
                 selected || created ? fg : dim, juce::Justification::centred);
            text(selected ? "ACTIVE" : created ? "READY" : "EMPTY", x, y+16, 68, 11, 8,
                 selected || created ? fg : dim, juce::Justification::centred);
        }
    }
    if (sequenceSelector.load() && sequenceDeleteTarget >= 0) {
        const auto number = std::to_string(sequenceDeleteTarget + 1);
        const auto& clips = playlist.clips();
        const int count = int(std::count_if(clips.begin(), clips.end(), [&](const auto& clip) {
            return clipUsesSequence(clip, number);
        }));
        opensampl_popup::card(g, {8.f, 80.f, 304.f, 108.f});
        text("DELETE SEQUENCE " + juce::String(number) + "?", 20, 91, 280, 23, 15, accent);
        text(juce::String(count) + (count == 1 ? " linked Arranger clip will be removed."
                                              : " linked Arranger clips will be removed."),
             20, 121, 280, 17, 11, fg);
        text(editTakeActive() ? "STOP RECORDING TO DELETE" : "B1 DELETE      B2/B3 CANCEL",
             20, 153, 280, 18, 11, fg);
    }
    const int footerTop = 227;
    const int footerHeight = 240 - footerTop;
    // The MAIN, Sample Edit, Piano Roll and Drum Grid already show their
    // control state in the upper hardware legend and page indicators.
    // Do not draw the redundant bottom soft-key strip over those screens.
    // The mixer, arranger and project browser also use their top legend.
    // Sequence Selector is modal over MAIN and must not inherit its footer.
    // Project progress/results must be drawn BEFORE the page-specific footer
    // returns. In v334 the Projects page (pg == 4) returned first, so the
    // dialog was never drawn on the actual MPC display.
    if (knobFxOpen.load()) drawKnobFx(g);
    if (const int track = arrangerTrackDeleteTarget; track >= 0) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {12.f, 64.f, 296.f, 124.f});
        text("DELETE TRACK " + juce::String(track + 1) + "?", 22, 76, 276, 22, 15, accent, juce::Justification::centred);
        text("Remove its clips, automation and mixer settings.", 22, 114, 276, 18, 11, fg, juce::Justification::centred);
        text(canDeleteArrangerTrack() ? "B1 DELETE" : "STOP TRANSPORT",
             24, 151, 132, 18, 11, dim, juce::Justification::centred);
        text("B2/B3 CANCEL", 164, 151, 132, 18, 11, dim, juce::Justification::centred);
        return;
    }
    if (const int track = bounceConfirmTrack.load(); track >= 0) {
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {12.f, 46.f, 296.f, 158.f});
        const uint32_t sources = bounceSelection.load();
        text("BOUNCE TRACKS  /  " + juce::String(__builtin_popcount(sources)) + " SELECTED",
             22, 55, 276, 23, 14, accent, juce::Justification::centred);
        text("TRACK " + juce::String(track + 1) +
             ((sources & (uint32_t(1) << track)) ? "   SELECTED" : "   UNSELECTED"), 25, 82, 270, 18, 12, fg);
        text("WHEEL SELECT   /   PUSH TO TOGGLE", 25, 102, 270, 18, 10, dim);
        text("B2  BOUNCE & MUTE ORIGINALS", 25, 129, 270, 18, 11, fg);
        text("B3  BOUNCE & REMOVE ORIGINALS", 25, 151, 270, 18, 11, fg);
        text("B1  CANCEL", 25, 176, 270, 18, 11, dim);
        return;
    }
    if (exportOptionsOpen.load()) {
        opensampl_popup::card(g, {12.f, 68.f, 296.f, 124.f});
        text("EXPORT ARRANGEMENT", 23, 78, 274, 20, 15, accent, juce::Justification::centred);
        text("B1 STEREO MIX", 24, 114, 128, 18, 11, fg, juce::Justification::centred);
        text("B2 ALIGNED TRACKS", 157, 114, 139, 18, 11, fg, juce::Justification::centred);
        text("B3 CANCEL", 23, 154, 274, 18, 11, dim, juce::Justification::centred);
        return;
    }
    if (mixExportActive.load(std::memory_order_acquire)) {
        opensampl_popup::card(g, {12.f, 72.f, 296.f, 119.f});
        const bool bouncing = mixExportTrack.load() >= 0;
        const bool aligned = alignedExport.load();
        text(bouncing ? "BOUNCING TRACK" : aligned ? "EXPORTING ALIGNED TRACKS" : "EXPORTING WAV + MP3",
             22, 85, 276, 24, 15, accent, juce::Justification::centred);
        text(bouncing ? "Printing track inserts to WAV" : aligned ? "Writing tracks, returns and reference mix" :
             "Recording the Arranger mix to the SD card", 22, 116, 276, 20, 10, fg,
             juce::Justification::centred);
        text("STOP: CANCEL", 22, 151, 276, 19, 11, dim, juce::Justification::centred);
    } else if (projectLoading.load(std::memory_order_acquire)) {
        const int pct = std::clamp(projectLoadPercent.load(std::memory_order_acquire), 0, 100);
        const auto stage = std::atomic_load(&projectLoadStage);
        opensampl_popup::card(g, {12.f, 72.f, 296.f, 145.f});
        text("OPENING PROJECT", 22, 82, 276, 22, 15, accent, juce::Justification::centred);
        text(projectLoadTarget.getFileName(), 22, 109, 276, 19, 11, fg, juce::Justification::centred);
        g.setColour(juce::Colour(0xff344451)); g.fillRoundedRectangle(24.0f, 139.0f, 272.0f, 12.0f, 3.0f);
        g.setColour(accent); g.fillRoundedRectangle(24.0f, 139.0f, 272.0f * float(pct) / 100.0f, 12.0f, 3.0f);
        text(juce::String(pct) + "%", 245, 156, 50, 17, 11, accent, juce::Justification::centredRight);
        text(stage ? *stage : juce::String("Preparing project"), 22, 177, 276, 24, 11, fg, juce::Justification::centred);
    } else if (projectOperationVisible.load(std::memory_order_acquire)) {
        const auto message = std::atomic_load(&projectOperationMessage);
        const juce::String msg = message ? *message : juce::String("Unknown project operation result");
        const bool failed = msg.containsIgnoreCase("FAILED");
        // This is a blocking, persistent on-device modal, drawn last over the
        // project browser and all other page content. Only B1 dismisses it.
        opensampl_popup::screen(g);
        opensampl_popup::card(g, {8.f, 45.f, 304.f, 171.f});
        if (msg == "New project created") {
            g.setColour(accent.withAlpha(.15f));
            g.fillEllipse(130.f, 60.f, 60.f, 60.f);
            g.setColour(accent);
            g.drawRoundedRectangle(142.f, 81.f, 36.f, 23.f, 3.f, 2.f);
            juce::Path tab;
            tab.startNewSubPath(143.f, 82.f);
            tab.lineTo(143.f, 76.f);
            tab.lineTo(154.f, 76.f);
            tab.lineTo(160.f, 81.f);
            g.strokePath(tab, juce::PathStrokeType(2.f));
            g.drawLine(155.f, 92.f, 165.f, 92.f, 2.f);
            g.drawLine(160.f, 87.f, 160.f, 97.f, 2.f);
            text(msg, 18, 126, 284, 30, 19, fg, juce::Justification::centred);
            text("B1 DISMISS", 24, 188, 272, 18, 12, accent, juce::Justification::centred);
            return;
        }
        const bool isSaveResult = msg.startsWithIgnoreCase("SAVE");
        const bool isBounceResult = msg.startsWithIgnoreCase("BOUNCE");
        const bool isExportResult = msg.startsWithIgnoreCase("EXPORT");
        text(isBounceResult ? "TRACK BOUNCE" :
             isExportResult ? "AUDIO EXPORT" :
             isSaveResult ? (msg.startsWithIgnoreCase("SAVED") ? "PROJECT SAVED" : "PROJECT SAVE FAILED") :
             (failed ? "PROJECT LOADING FAILED" : "PROJECT OPERATION COMPLETE"),
             16, 59, 288, 26, 15,
             failed ? juce::Colour(0xffff7777) : accent,
             juce::Justification::centred);
        if (!isSaveResult && !isBounceResult && !isExportResult)
            text(projectLoadTarget.getFileName(), 18, 91, 284, 18, 10, fg,
                 juce::Justification::centred);
        text(msg, 18, 115, 284, 65, 12, fg, juce::Justification::centred);
        text("B1: DISMISS", 24, 188, 272, 18, 12, accent,
             juce::Justification::centred);
    }

    if (pg == 0 || pg == 1 || pg == 2 || sequenceSelector.load()) return;
    if (pg == 7 || pg == 4 || pg == 3) return;
    if (pg == 5) return; // Sound Browser uses the full screen below its control legend.
    g.setColour(juce::Colour(0xff1d2228));g.fillRect(0,footerTop,320,footerHeight);
    g.setColour(line);g.fillRect(0,footerTop,320,1);
    const char* left="-", *middle="-", *right="-";
    if (pg == 0 && clearPadConfirm.load() >= 0) { left="YES"; middle="CANCEL"; right="-"; }
    if (sequenceSelector.load()) { left="BACK"; middle="CLOSE"; right="-"; }
    if (pg == 2 && !sequenceSelector.load()) { left="APPLY"; middle="ZOOM"; right="QUANT"; }
    if(pg==1) {
        if (editTab.load()==1 && shiftHeld.load()) {
            left="CLEAR"; middle="MODE"; right="MERGE";
        } else {
            left="PREV"; middle="NEXT"; right=editTab.load()==1 ? "CHOP" : "SAVE";
        }
    }
    else if(pg==0) right="FILES";
    else if(pg==6) right="RECORD";
    else if(pg==7) right="ARRANGER ON/OFF";
    if (pg == 3) { left = mixerInserts.load() ? "BACK" : (shiftHeld.load() ? "INSERTS" : "PAD"); middle = mixerInserts.load() ? "-" : "MUTE"; right = mixerInserts.load() ? "BYPASS" : "SOLO"; }
    text(left,6,footerTop+1,99,11,9,fg,juce::Justification::centred);
    text(middle,110,footerTop+1,100,11,9,fg,juce::Justification::centred);
    text(right,215,footerTop+1,99,11,9,accent,juce::Justification::centred);
    // Notifications on Sample Edit belong in the header, never over the
    // START/END/ZOOM/ACTION values at the bottom of the screen.
    // Show the outcome of SAVE / LOAD / ASSIGN instead of silently consuming the action.
    // Keep save/load/assign notices off the Sequencer (piano roll and drum grid),
    // Arranger and modal Sequence Selector: their bottom rows are editing UI.
    if (pg == 1 && !sequenceSelector.load() && notice.load() != 0) {
        const int status = notice.load();
        const juce::String message = status == 1 ? "SAVED" : status == 3 ? "LOADED / ASSIGNED" : status == 4 ? "SLICES ON PADS" : "OPERATION FAILED";
        const int noticeY = (pg == 1 || pg == 0) ? 28 : footerTop - 17;
        const int noticeX = (pg == 1 || pg == 0) ? 120 : 106;
        const int noticeW = (pg == 1 || pg == 0) ? 190 : 205;
        g.setColour(juce::Colour(0xff1d2228)); g.fillRect(noticeX,noticeY,noticeW,16);
        text(message,noticeX+2,noticeY,noticeW-4,16,10,status == 2 ? juce::Colour(0xffff7777) : accent,juce::Justification::centredRight);
    }
    g.setColour(line);g.fillRect(106,footerTop+1,1,12);g.fillRect(213,footerTop+1,1,12);
}

void OpenSamplApp::publishTypedArrangement() {
    // Control-thread only: a failed conversion never replaces the last valid snapshot.
    // The legacy audio path remains the playback owner until explicit activation.
    std::array<int, arrangerTrackCount> types{};
    for (size_t i = 0; i < types.size(); ++i)
        types[i] = arrangerTrackType(int(i)) == flexibleTrack ?
            int(opensampl_arrangement::TrackType::Mixed) : arrangerTrackType(int(i));
    const auto linkedNotes = notesWithPadLinks(midiEditor.notes);
    const auto result = opensampl_arrangement::publishLegacySong(
        arrangementBridge, playlist, types, linkedNotes.empty() ? midiEditor.notes : linkedNotes);
    typedArrangementSyncOk.store(result.ok, std::memory_order_release);
    if (result.ok) {
        typedArrangementSyncRevision.fetch_add(1, std::memory_order_release);
        publishTypedDrumKit();
    }
}

void OpenSamplApp::publishTypedDrumKit() {
    // Control thread only. Snapshot all pad pointers before copying PCM;
    // never read or mutate audio-owned DrumRenderer state here.
    std::array<int,arrangerTrackCount> types{};
    for (size_t i=0;i<types.size();++i)
        types[i]=playlistTrackTypes[i].load(std::memory_order_relaxed);
    // A global (track,pitch)->pad mapping is not valid across independent
    // sequences: two patterns can legitimately play the same pitch using
    // different pad lanes. Never let that optional fallback mapping prevent
    // publication of the authoritative (pattern,track,pitch) source kits.
    const auto mapping=opensampl_arrangement::legacyPadMapping(types,midiEditor.notes);
    std::array<opensampl_arrangement::PadSampleView,128> views{};
    std::array<std::shared_ptr<const Sample>,128> keepAlive{};
    for(size_t i=0;i<views.size();++i) {
        keepAlive[i]=std::atomic_load(&slots[i].sample);
        if(keepAlive[i]) {
            views[i].sampleRate=int(keepAlive[i]->rate);
            views[i].stereo=&keepAlive[i]->stereo;
            views[i].start=slots[i].start.load();views[i].end=slots[i].end.load();
            views[i].gain=slots[i].gain.load();views[i].pan=slots[i].pan.load();
            views[i].semitones=float(slots[i].pitch.load())+slots[i].fineTune.load()/100.f;
            views[i].speed=slots[i].stretch.load();
            views[i].attack=slots[i].attack.load();views[i].decay=slots[i].decay.load();
            views[i].sustain=slots[i].sustain.load();views[i].release=slots[i].release.load();
            views[i].eqLow=slots[i].eqLow.load();views[i].eqMid=slots[i].eqMid.load();
            views[i].eqHigh=slots[i].eqHigh.load();
            views[i].mono=slots[i].mono.load();
            views[i].muteGroup=slots[i].muteGroup.load();
            views[i].eq6=std::atomic_load(&sampleEq6Profiles[i]);
            views[i].modRate=slots[i].modRate.load(); views[i].modDepth=slots[i].modDepth.load();
            views[i].modShape=slots[i].modShape.load(); views[i].modTarget=slots[i].modTarget.load();
            views[i].modDivision=slots[i].modDivision.load(); views[i].modFree=slots[i].modFree.load();
            views[i].fadeIn=slots[i].fadeIn.load(); views[i].fadeOut=slots[i].fadeOut.load();
            for (size_t j = 0; j < views[i].muteTargets.size(); ++j)
                views[i].muteTargets[j]=slots[i].muteTargets[j].load();
            views[i].articulation=slots[i].articulation.load();
            views[i].articulationRate=slots[i].articulationRate.load();
            views[i].articulationHits=slots[i].articulationHits.load();
            views[i].reverse=slots[i].reverse.load();views[i].loop=slots[i].loop.load();
        }
    }
    if (mapping.ok) {
        auto kit=opensampl_arrangement::buildPadKit(views,mapping.trackPitch,mapping.pads);
        if(kit) arrangementBridge.publishDrumKit(std::move(kit));
    }
    // Typed clips identify their source as pattern-1 ... pattern-8. Publish
    // immutable per-pattern PCM snapshots instead of resolving every pattern
    // through the currently selected global pad assignments.
    auto sourceKit=std::make_shared<opensampl_arrangement::DrumRenderer::SourceKitMap>();
    // Resolve by the note's original pad lane, never by MIDI pitch. Multiple
    // pads can share a pitch, and each sequence owns independent assignments.
    std::map<std::tuple<int,int,int>,int> sourceMappings;
    for (int track=0;track<arrangerTrackCount;++track) {
        if (types[size_t(track)]!=0 && types[size_t(track)]!=flexibleTrack) continue;
        for (const auto& note:midiEditor.notes) {
            if (note.pattern<0 || note.pattern>=8 || note.lane<0 || note.lane>=128) continue;
            sourceMappings.emplace(std::make_tuple(note.pattern,track,note.lane),note.lane);
            const int target = linkedPadForNote(note);
            if (target >= 0) sourceMappings.emplace(std::make_tuple(note.pattern,track,target),target);
        }
    }
    std::map<std::pair<int,int>,std::shared_ptr<const opensampl_arrangement::DrumSample>> converted;
    for (const auto& [key,pad]:sourceMappings) {
        const auto [pattern,track,padLane]=key;
        const auto* assigned=sequenceKits[size_t(pattern)].get();
        if (!assigned) continue;
        const auto& src=(*assigned)[size_t(pad)];
        if (!src.sample || src.sample->stereo.size()<2) continue;
        const auto cacheKey=std::make_pair(pattern,pad);
        auto it=converted.find(cacheKey);
        if (it==converted.end()) {
            auto drum=std::make_shared<opensampl_arrangement::DrumSample>();
            drum->sourcePad=pad;drum->sourcePattern=pattern;drum->sampleRate=int(src.sample->rate);
            drum->stereo=src.sample->stereo;
            drum->start=src.start;drum->end=src.end;drum->gain=src.gain;drum->pan=src.pan;
            drum->semitones=float(src.pitch)+src.fineTune/100.f;drum->speed=src.stretch;
            drum->attack=src.attack;drum->decay=src.decay;drum->sustain=src.sustain;drum->release=src.release;
            drum->eqLow=src.eqLow;drum->eqMid=src.eqMid;drum->eqHigh=src.eqHigh;
            drum->mono=src.mono;
            drum->muteGroup=src.muteGroup;
            drum->eq6=src.eq6;
            drum->modRate=src.modRate; drum->modDepth=src.modDepth;
            drum->modShape=src.modShape; drum->modTarget=src.modTarget;
            drum->modDivision=src.modDivision; drum->modFree=src.modFree;
            drum->fadeIn=src.fadeIn; drum->fadeOut=src.fadeOut; drum->muteTargets=src.muteTargets;
            drum->articulation=src.articulation; drum->articulationRate=src.articulationRate;
            drum->articulationHits=src.articulationHits;
            drum->reverse=src.reverse;drum->loop=src.loop;
            it=converted.emplace(cacheKey,std::move(drum)).first;
        }
        (*sourceKit)[{pattern,track,padLane}]=it->second;
    }
    arrangementBridge.publishSourceDrumKit(std::move(sourceKit));
}

void OpenSamplApp::audioPlaybackWorker() {
    // Keep one bounded window per active audio clip. Disk reads stay off the
    // real-time callback; publishing a complete immutable snapshot is atomic.
    std::vector<std::shared_ptr<const std::vector<AudioWindow>>> retired;
    while (!audioWorkerStop.load(std::memory_order_acquire)) {
        std::unique_lock<std::mutex> diskGuard(audioWorkerDiskMutex);
        if (sdDiskPaused.load(std::memory_order_acquire)) {
            diskGuard.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(15));
            continue;
        }
        retired.erase(std::remove_if(retired.begin(), retired.end(),
            [](const auto& snapshot) { return snapshot.use_count() == 1; }), retired.end());
        const auto clips = publishedPlaylist();
        const int64_t tick = audioWantedTick.load(std::memory_order_acquire);
        const float tempo = std::max(30.f, bpm.load(std::memory_order_relaxed));
        const auto cached = std::atomic_load(&audioWindows);
        auto next = std::make_shared<std::vector<AudioWindow>>();
        for (const auto& clip : *clips) {
            if (clip.kind != opensampl_playlist::Kind::Audio || clip.track < 0 ||
                clip.track >= arrangerTrackCount ||
                !allowsAudio(arrangerTrackType(clip.track)) ||
                tick < clip.position - 512 || tick >= clip.position + clip.length) continue;
            const int64_t local = std::max<int64_t>(0, tick - clip.position);
            const double sourceTick = opensampl_playlist::audioSourceTick(clip, double(local));
            if (sourceTick < 0.0) continue;
            const auto frameAtRate = [&](uint32_t rate) {
                return int64_t(sourceTick * 60.0 * rate / (1024.0 * tempo));
            };
            bool reused = false;
            if (cached) for (const auto& window : *cached) {
                const auto frame = frameAtRate(window.sampleRate);
                const auto end = window.firstFrame + int64_t(window.pcm->size() / 2);
                if (window.clipId == clip.id && window.source == clip.source &&
                    frame >= window.firstFrame && frame < end &&
                    (frame + window.sampleRate / 2 < end || uint64_t(end) >= window.sourceFrames)) {
                    next->push_back(window);
                    reused = true;
                    break;
                }
            }
            if (reused) continue;
            opensampl_stream::WavDescriptor source;
            if (!opensampl_arrangement::describeWav(clip.source, source)) continue;
            const int64_t frame = frameAtRate(source.sampleRate);
            const int64_t first = std::max<int64_t>(0, frame - source.sampleRate / 8);
            if (uint64_t(first) >= source.frames()) continue;
            const size_t count = size_t(std::min<uint64_t>(uint64_t(source.sampleRate) * 2, source.frames() - uint64_t(first)));
            auto pcm = std::make_shared<std::vector<float>>();
            if (!opensampl_stream::readFrames(source, uint64_t(first), count, *pcm)) continue;
            AudioWindow window;
            window.clipId = clip.id;
            window.firstFrame = first;
            window.sourceFrames = source.frames();
            window.sampleRate = source.sampleRate;
            window.source = clip.source;
            window.pcm = std::move(pcm);
            next->push_back(std::move(window));
        }
        const bool unchanged = cached && cached->size() == next->size() &&
            std::equal(cached->begin(), cached->end(), next->begin(), [](const auto& a, const auto& b) {
                return a.pcm == b.pcm;
            });
        if (!unchanged) {
            // Keep the last owner of old PCM on this thread, including when the
            // callback is still reading the previous snapshot during a swap.
            if (cached) retired.push_back(cached);
            std::shared_ptr<const std::vector<AudioWindow>> ready = std::move(next);
            std::atomic_store(&audioWindows, std::move(ready));
        }
        diskGuard.unlock();
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
}

// Surface-thread only. Record can now prepare its own pattern clip instead
// of requiring the performer to place one manually with B1.
void OpenSamplApp::prepareArrangerMidiTake() {
    if (!usesArrangerPlayback(page.load())) return;
    discardEmptyArrangerMidiTake();
    levelsRecordClipId.store(0);
    pendingMidiTakeSeek.store(-1);
    const int track = playlistTrack.load();
    if (mixerAutomationTake || track < 0 || track >= arrangerTrackCount ||
        !allowsPattern(arrangerTrackType(track))) return;

    const int64_t cursor = int64_t(playlistCursorBar.load()) * projectBarTicks() + playlistFineOffset.load();
    const bool running = playing.load();
    const int64_t requestedTick = running ? midiAbsoluteTick.load() : cursor;
    const int64_t at = arrangerRecordStartTick(page.load() == 7 ? cursor : requestedTick);
    int64_t nextStart = arrangerLoopEnabled.load() ? arrangerLoopEndTick() : INT64_MAX;
    const opensampl_playlist::Clip* occupied = nullptr;
    const opensampl_playlist::Clip* preceding = nullptr;
    const opensampl_playlist::Clip* following = nullptr;
    for (const auto& clip : playlist.clips()) {
        if (clip.track != track) continue;
        if (clip.position <= at && at < clip.position + clip.length &&
            (!occupied || clip.id == playlistSelected.load() ||
             (occupied->id != playlistSelected.load() && clip.position >= occupied->position)))
            occupied = &clip;
        if (clip.position > at) nextStart = std::min(nextStart, clip.position);
        if (clip.kind != opensampl_playlist::Kind::Pattern ||
            opensampl_playlist::sequenceIndex(clip.source) < 0) continue;
        if (clip.position <= at && (!preceding || clip.position >= preceding->position)) preceding = &clip;
        if (clip.position > at && (!following || clip.position < following->position)) following = &clip;
    }

    uint64_t id = 0;
    int64_t clipStart = at;
    if (occupied) {
        if (occupied->kind != opensampl_playlist::Kind::Pattern) { notice.store(2); return; }
        const int sequence = opensampl_playlist::sequenceIndex(occupied->source);
        if (sequence < 0) { notice.store(2); return; }
        id = occupied->id;
        clipStart = occupied->position;
        chooseSequence(sequence, !running);
    } else {
        const int active = std::clamp(activePattern.load(), 0, 127);
        const auto* templateClip = preceding ? preceding : following;
        const int source = templateClip && manualArrangerRecordSequence != active ?
            opensampl_playlist::sequenceIndex(templateClip->source) : active;
        const int pattern = freeArrangerSequence();
        if (pattern < 0 || pattern == source || nextStart <= at) {
            notice.store(2);
            return;
        }

        opensampl_playlist::Clip clip;
        clip.kind = opensampl_playlist::Kind::Pattern;
        clip.source = std::to_string(pattern + 1);
        clip.track = track;
        clip.position = at;
        clip.sourceLength = sequenceBarTicks(source);
        clip.length = std::min(clip.sourceLength, nextStart - at);
        clip.loopLength = clip.sourceLength;
        id = playlist.add(std::move(clip));
        if (!id) { notice.store(2); return; }
        provisionalTakeClip = id;
        provisionalTakePreviousSequence = active;

        const auto src = size_t(source), dest = size_t(pattern);
        if (source == active) captureSoundKit(source);
        sequenceKits[dest] = sequenceKits[src] ? std::make_unique<SoundKit>(*sequenceKits[src]) :
            std::make_unique<SoundKit>();
        sequenceInsertKits[dest] = sequenceInsertKits[src] ? std::make_unique<InsertKit>(*sequenceInsertKits[src]) :
            std::make_unique<InsertKit>();
        std::atomic_store(&sequenceInstruments[dest], std::atomic_load(&sequenceInstruments[src]));
        sequenceBars[dest].store(1);
        sequenceSpeedPercent[dest].store(sequenceSpeedPercent[src].load());
        sequenceTempo[dest].store(sequenceTempo[src].load());
        sequenceMeter[dest].store(sequenceMeter[src].load());
        historySteps[dest].reset();
        for (auto& lane : patterns[dest])
            for (auto& step : lane) step.store(0);
        {
            std::lock_guard<std::mutex> lock(editMutex);
            auto& notes = midiEditor.notes;
            notes.erase(std::remove_if(notes.begin(), notes.end(),
                [pattern](const auto& note) { return note.pattern == pattern; }), notes.end());
            publishMidi();
        }
        // Live pads use restoreSoundKit, but the Arranger callback reads the
        // immutable per-sequence kit. Publish it before exposing the new clip.
        publishSequenceSoundKit(pattern);
        chooseSequence(pattern, !running);
        publishPlaylist();
    }

    manualArrangerRecordSequence = -1;
    playlistSelected.store(id);
    levelsRecordClipStart.store(clipStart);
    levelsRecordClipId.store(id, std::memory_order_release);
    if (!running) {
        midiAbsoluteTick.store(at);
        midiTick.store(int(at % projectBarTicks()));
    } else if (at != requestedTick) {
        pendingMidiTakeSeek.store(at, std::memory_order_release);
        arrangerSeekTick.store(at, std::memory_order_release);
    }
    playlistMode.store(true);
}

void OpenSamplApp::discardEmptyArrangerMidiTake() {
    if (!provisionalTakeClip || editTakeActive() ||
        repeatRead.load(std::memory_order_acquire) != repeatWrite.load(std::memory_order_acquire) ||
        levelRecordRead.load(std::memory_order_acquire) != levelRecordWrite.load(std::memory_order_acquire)) return;
    const auto id = std::exchange(provisionalTakeClip, 0);
    const int previous = std::exchange(provisionalTakePreviousSequence, -1);
    const auto* clip = playlist.find(id);
    if (!clip || clip->kind != opensampl_playlist::Kind::Pattern) return;
    const int sequence = opensampl_playlist::sequenceIndex(clip->source);
    if (sequence < 0) return;
    const auto number = std::to_string(sequence + 1);
    if (std::any_of(playlist.clips().begin(), playlist.clips().end(), [&](const auto& other) {
        return other.id != id && clipUsesSequence(other, number);
    }) || std::any_of(classicSong.begin(), classicSong.end(),
        [sequence](const auto& entry) { return entry.sequence == sequence; })) return;
    {
        std::lock_guard<std::mutex> lock(editMutex);
        if (std::any_of(midiEditor.notes.begin(), midiEditor.notes.end(),
            [sequence](const auto& note) { return note.pattern == sequence; })) return;
    }
    for (const auto& lane : patterns[size_t(sequence)])
        for (const auto& step : lane) if (step.load()) return;
    if (activePattern.load() == sequence && previous >= 0 && sequenceCreated[size_t(previous)].load())
        chooseSequence(previous, !playing.load());
    deleteSequence(sequence);
    if (levelsRecordClipId.load() == id) levelsRecordClipId.store(0);
}

int64_t OpenSamplApp::arrangerLoopEndTick() const noexcept {
    return int64_t(std::clamp(arrangerLoopBars.load(std::memory_order_relaxed), 1, 256)) * projectBarTicks();
}

int64_t OpenSamplApp::arrangerLoopStartTick() const noexcept {
    const int barTicks = projectBarTicks();
    return std::clamp(int64_t(arrangerLoopStartBar.load(std::memory_order_relaxed)) * barTicks,
                      int64_t(0), arrangerLoopEndTick() - barTicks);
}

int64_t OpenSamplApp::arrangerRecordStartTick(int64_t tick) const noexcept {
    if (!arrangerLoopEnabled.load(std::memory_order_relaxed)) return tick;
    const auto start = arrangerLoopStartTick();
    return tick >= start && tick < arrangerLoopEndTick() ? tick : start;
}

void OpenSamplApp::extendArrangerMidiClip(uint64_t id, int pattern, int64_t sourceEnd, int64_t timelineEnd) {
    const auto* clip = playlist.find(id);
    if (!clip || !clipUsesSequence(*clip, std::to_string(pattern + 1))) return;
    auto extended = *clip;
    const int64_t lengthLimit = arrangerLoopEnabled.load()
        ? std::max<int64_t>(0, arrangerLoopEndTick() - clip->position) : INT64_MAX;
    if (lengthLimit == 0) return;
    if (!clip->loop && lengthLimit != INT64_MAX)
        sourceEnd = std::min(sourceEnd, clip->sourceOffset + lengthLimit);
    const int bar = sequenceBarTicks(pattern);
    const auto roundBar = [bar](int64_t end) {
        return std::clamp<int64_t>((end + bar - 1) / bar, 1, 256) * bar;
    };
    if (clip->loop) {
        if (timelineEnd > clip->position + clip->length)
            extended.length = std::max(extended.length, roundBar(timelineEnd - clip->position));
    } else {
        const auto end = roundBar(sourceEnd);
        auto& bars = sequenceBars[size_t(pattern)];
        bars.store(std::max(bars.load(), int(end / bar)));
        if (sourceEnd > clip->sourceOffset + clip->length)
            extended.length = std::max(extended.length, end - clip->sourceOffset);
        extended.sourceLength = std::max(extended.sourceLength, end);
        extended.loopLength = std::max(extended.loopLength, end);
    }
    extended.length = std::clamp(extended.length, clip->length, std::max(clip->length, lengthLimit));
    if ((extended.length != clip->length || extended.sourceLength != clip->sourceLength ||
         extended.loopLength != clip->loopLength) && playlist.update(id, extended))
        publishPlaylist();
}

bool OpenSamplApp::usesArrangerPlayback(int currentPage) const {
    if (playing.load(std::memory_order_relaxed)) {
        const auto take = std::atomic_load(&looperTake);
        if (take && take->arrangementTick >= 0 &&
            take->state.load(std::memory_order_relaxed) != LooperState::Paused) return true;
    }
    if (classicSongOpen.load(std::memory_order_relaxed)) return false;
    // The grid has its own sequence audition. 16 Levels inherits the source
    // it was opened with, including standalone sequence performances.
    if (currentPage == 2) return false;
    if (currentPage == 9) return levelsFromArranger.load(std::memory_order_relaxed);
    if (currentPage == 7 ||
        (currentPage == 3 && arrangerMixerOpen.load(std::memory_order_relaxed))) return true;
    if (currentPage == 5 &&
        (browserReturnPage == 7 || browserForAudioTrack.load(std::memory_order_relaxed) ||
         (browserReturnPage == 9 && levelsFromArranger.load(std::memory_order_relaxed))))
        return true;

    // Keep an existing timeline playing across utility screens, including
    // sample browsing. With no timeline, pad-only projects still audition
    // their current sequence from Main.
    return !publishedPlaylist()->empty() || !flexerTakes.empty() ||
        !std::atomic_load(&knobFxPlayback)->empty();
}

std::shared_ptr<const std::vector<opensampl_playlist::Clip>> OpenSamplApp::publishedPlaylist() const {
    const auto snapshot = std::atomic_load(&playlistPlayback);
    return {snapshot, &snapshot->clips};
}

SamplOSArrangementFrameV2 OpenSamplApp::performanceEditorFrame() const {
    const auto playback = std::atomic_load(&playlistPlayback);
    const int64_t bar = projectBarTicks();
    const int64_t last = playback->endTick > 0 ? ((playback->endTick - 1) / bar + 1) * bar : 0;
    const int64_t cursor = int64_t(playlistCursorBar.load()) * bar + playlistFineOffset.load();
    SamplOSArrangementFrameV2 frame {};
    frame.arrangement = {sizeof(frame.arrangement), SAMPLOS_ARRANGEMENT_API_V2, 1024, 1, last, cursor};
    frame.playing = playing.load();
    frame.playhead_tick = frame.playing ? midiAbsoluteTick.load() : cursor;
    return frame;
}

void OpenSamplApp::publishPlaylist() {
    arrangerMultiCopyClips.erase(std::remove_if(arrangerMultiCopyClips.begin(), arrangerMultiCopyClips.end(),
        [&](const auto id) { return !playlist.find(id); }), arrangerMultiCopyClips.end());
    if (!playlist.find(arrangerMultiCopyFocus)) arrangerMultiCopyFocus = 0;
    auto snapshot = std::make_shared<const opensampl_playlist::PlaybackIndex>(playlist.clips());
    std::atomic_store(&playlistPlayback, std::move(snapshot));
    publishTypedArrangement();
}

void OpenSamplApp::resetInputInserts(bool useDefaults) {
    using T = opensampl_input_fx::Type;
    constexpr std::array<T, inputSlotCount> types {
        T::Eq6, T::DeEsser, T::PitchCorrection, T::Reverb, T::Delay,
        T::Off, T::Off, T::Off
    };
    constexpr std::array<float, inputSlotCount> mixes {1.f, 1.f, 1.f, .15f, .10f, 1.f, 1.f, 1.f};
    constexpr std::array<float, 6> frequencies {80.f, 220.f, 600.f, 1700.f, 4700.f, 12000.f};
    arrangerInputFxSlot.store(0);
    for (size_t slot = 0; slot < types.size(); ++slot) {
        arrangerInputFxAmount[slot].store(.5f);
        arrangerInputFxMix[slot].store(mixes[slot]);
        arrangerInputFxBypass[slot].store(false);
        for (auto& value : arrangerCompressorParams[33][slot]) value.store(.5f);
        for (auto& value : arrangerTimeFxParams[33][slot]) value.store(.5f);
        for (auto& value : arrangerAdvancedParams[33][slot]) value.store(0.f);
        for (size_t p = 0; p < opensampl_pitch::defaultControls.size(); ++p)
            arrangerPitchParams[33][slot][p].store(opensampl_pitch::defaultControls[p]);
        auto& eq = arrangerEq6Params[33][slot];
        for (size_t b = 0; b < frequencies.size(); ++b) {
            eq[b * 3].store(std::log(frequencies[b] / 30.f) / std::log(600.f));
            eq[b * 3 + 1].store(.5f);
            eq[b * 3 + 2].store(.4f);
        }
        eq[18].store(0.f);
        eq[19].store(0.f);
        arrangerInputFxType[slot].store(int(useDefaults ? types[slot] : T::Off));
    }
}

void OpenSamplApp::serviceHeldPadErase() {
    if (!playing.load(std::memory_order_acquire) || !eraseHeld.load(std::memory_order_acquire)) {
        eraseLastTick = -1;
        for (auto& pad : erasePadHeld) pad.store(false, std::memory_order_release);
        return;
    }
    if (page.load() != 0 || shiftHeld.load() || playlistMode.load() || songMode.load()) {
        eraseLastTick = -1;
        return;
    }
    bool active = false;
    for (const auto& pad : erasePadHeld) if (pad.load(std::memory_order_acquire)) { active = true; break; }
    if (!active) { eraseLastTick = -1; return; }

    const int64_t now = midiAbsoluteTick.load(std::memory_order_acquire);
    const auto first = std::exchange(eraseLastTick, now);
    const int pattern = std::clamp(audibleSequence(), 0, 127);
    const int previous = std::exchange(eraseLastSequence, pattern);
    if (previous != pattern || first < 0 || now <= first) return;
    const int loopMicro = sequenceLengthTicks(pattern);
    const int swing = swingPercent.load(std::memory_order_relaxed);
    const int origin = int(first % loopMicro);
    constexpr int pair = midi_grid::swing_pair_microticks;
    const auto swungTick = [swing](int onset) {
        const int phase = onset % pair;
        return onset - phase + midi_grid::swing_phase(phase, swing);
    };
    const int bar = sequenceBarTicks(pattern);
    const int barOrigin = int(first % bar);
    for (size_t pad = 0; pad < erasePadHeld.size(); ++pad) {
        if (!erasePadHeld[pad].load(std::memory_order_relaxed)) continue;
        for (int step = 0; step < 16; ++step) {
            const int tick = swungTick(step * midi_grid::sixteenth_microticks);
            if (tick < bar && (tick - barOrigin + bar) % bar < now - first &&
                patterns[size_t(pattern)][pad][size_t(step)].exchange(0, std::memory_order_relaxed))
                historySteps[size_t(pattern)].reset();
        }
    }
    std::lock_guard<std::mutex> lock(editMutex);
    auto& notes = midiEditor.notes;
    const auto match = [&](const midi_grid::Note& note) {
        if (note.pattern != pattern || note.lane < 0 || note.lane >= 128 ||
            !erasePadHeld[size_t(note.lane)].load(std::memory_order_relaxed)) return false;
        const int onset = note.start * 16 + note.fine;
        const int tick = swungTick(onset);
        return tick >= 0 && tick < loopMicro && (tick - origin + loopMicro) % loopMicro < now - first;
    };
    if (std::any_of(notes.begin(), notes.end(), match)) {
        midiEditor.checkpoint();
        notes.erase(std::remove_if(notes.begin(), notes.end(), match), notes.end());
        publishMidi();
    }
}

// Keep the headphone signal live; only switch the separate built-in speaker.
// Jack callbacks run on the service thread after the kernel debounce, including
// an initial event when the sensor first becomes available. The hardware mixer
// handles codec startup holds and restores changed controls on shutdown.
void OpenSamplApp::jack(const JackEvent& event, Hardware& hardware) {
    if (event.jack == Jack::Headphones)
        hardware.mixer.speaker(!event.plugged);
}

bool OpenSamplApp::validAutomationTarget(int channel, int slot, int parameter) {
    if (channel < 0 || channel >= timelineTrackCount || parameter < 0) return false;
    if (slot != mixerAutomationSlot)
        return slot >= 0 && slot < inputSlotCount && parameter < 20;
    if (channel == 33) return parameter == Volume;
    if (channel == 32) return parameter <= Mute;
    return parameter <= Solo;
}

void OpenSamplApp::setMixerAutomation(int channel, int parameter, float value, bool capture) {
    if (!validAutomationTarget(channel, mixerAutomationSlot, parameter)) return;
    const auto track = size_t(channel);
    const float normalized = std::clamp(value, 0.f, 1.f);
    if (channel < arrangerTrackCount) {
        if (parameter == Volume) arrangerGain[track].store(2.f * normalized);
        else if (parameter == Pan) arrangerPan[track].store(2.f * normalized - 1.f);
        else if (parameter == Mute) arrangerMuted[track].store(normalized >= .5f);
        else if (parameter == Solo) arrangerSolo[track].store(normalized >= .5f);
    } else if (channel == 32) {
        if (parameter == Volume) arrangerInputGain.store(2.f * normalized);
        else if (parameter == Pan) arrangerInputPan.store(2.f * normalized - 1.f);
        else if (parameter == Mute) arrangerInputMute.store(normalized >= .5f);
    } else arrangerMasterGain.store(2.f * normalized);
    if (capture) captureInsertAutomation(channel, mixerAutomationSlot, parameter, normalized);
}

void OpenSamplApp::captureInsertAutomation(int channel, int slot, int parameter, float value) {
    // Insert gestures are independent of MIDI note capture. When REC is
    // engaged while the transport is already running (or before its first
    // audio callback), sequenceRecordReady can still be false. Only an
    // actual enabled count-in should defer automation until beat one.
    const bool waitingForCountIn = countInEnabled.load(std::memory_order_acquire) &&
        !sequenceRecordReady.load(std::memory_order_acquire);
    if (!insertAutomationArmed || !recording.load() || !playing.load() ||
        waitingForCountIn || !validAutomationTarget(channel, slot, parameter)) return;
    const int64_t tick = midiAbsoluteTick.load(std::memory_order_relaxed);
    if (tick < 0) return;
    const InsertAutomationPoint point {tick, static_cast<uint8_t>(channel),
        static_cast<uint8_t>(slot), static_cast<uint8_t>(parameter), std::clamp(value, 0.f, 1.f)};
    // Overdub replaces only points for this parameter at the same tick.
    auto existing = std::find_if(insertAutomationPoints.begin(), insertAutomationPoints.end(),
        [&](const InsertAutomationPoint& p) { return p.tick == tick && p.channel == point.channel &&
            p.slot == point.slot && p.parameter == point.parameter; });
    if (existing != insertAutomationPoints.end()) *existing = point;
    else if (insertAutomationPoints.size() < 65536) insertAutomationPoints.push_back(point);
    // One region per parameter/take. The region starts at the actual first
    // captured point and grows as the slider is moved during the take.
    auto region = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
        [&](const InsertAutomationClip& c) {
            return c.channel == point.channel && c.slot == point.slot &&
                c.parameter == point.parameter && c.id >= automationTakeFirstClipId;
        });
    if (region == insertAutomationClips.end()) {
        if (insertAutomationClips.size() >= 65536) return;
        insertAutomationClips.push_back({nextInsertAutomationClipId++, tick, tick + 1,
            point.channel, point.slot, point.parameter});
        selectedInsertAutomationClip = insertAutomationClips.back().id;
    } else {
        region->start = std::min(region->start, tick);
        region->end = std::max(region->end, tick + 1);
    }
}

// Continuously overwrite the elapsed playhead interval, rather than erasing
// between fader events. A stationary fader therefore records a held value,
// while each physical fader event is written at its exact transport tick.
void OpenSamplApp::writeAutomationEditorReplacePoint(int64_t tick, float value) {
    if (!automationEditorOpen || !automationEditorReplaceRecording ||
        !recording.load(std::memory_order_acquire) ||
        !playing.load(std::memory_order_acquire) || automationEditorFader < 0) return;
    const auto clip = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
        [&](const InsertAutomationClip& c) { return c.id == selectedInsertAutomationClip; });
    if (clip == insertAutomationClips.end() || tick < clip->start || tick >= clip->end) return;
    const int64_t previous = automationEditorLastWriteTick;
    // A loop or transport seek begins a new overwrite segment; do not erase
    // points across the discontinuity.
    const bool forward = previous >= 0 && tick >= previous;
    const int64_t from = forward ? previous : tick;
    // Only clear original points once per transport tick; newly recorded
    // points must survive subsequent service/fader events at that same tick.
    if (tick != previous) {
        insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(),
            insertAutomationPoints.end(), [&](const InsertAutomationPoint& p) {
                return p.channel == clip->channel && p.slot == clip->slot &&
                    p.parameter == clip->parameter &&
                    (forward && tick > previous ? p.tick > previous : p.tick >= from) &&
                    p.tick <= tick;
            }), insertAutomationPoints.end());
    }
    // Replace the point at this tick rather than accumulating duplicates.
    insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(),
        insertAutomationPoints.end(), [&](const InsertAutomationPoint& p) {
            return p.channel == clip->channel && p.slot == clip->slot &&
                p.parameter == clip->parameter && p.tick == tick;
        }), insertAutomationPoints.end());
    if (insertAutomationPoints.size() < 65536)
        insertAutomationPoints.push_back({tick, clip->channel, clip->slot,
            clip->parameter, std::clamp(value, 0.f, 1.f)});
    automationEditorLastWriteTick = tick;
    automationEditorLastWriteValue = value;
    selectedAutomationPointTick = tick;
}

void OpenSamplApp::extendMixerAutomationTake(int64_t tick) {
    if (!insertAutomationArmed || !recording.load() || automationEditorReplaceRecording) return;
    for (auto& clip : insertAutomationClips)
        if (clip.id >= automationTakeFirstClipId && clip.slot == mixerAutomationSlot)
            clip.end = std::max(clip.end, tick + 1);
}

void OpenSamplApp::applyInsertAutomation() {
    if (!playing.load() || insertAutomationPoints.empty()) return;
    const int64_t tick = midiAbsoluteTick.load(std::memory_order_relaxed);
    // Interpolate between neighboring points within each automation clip.
    // Do not overwrite a parameter being edited during recording.
    constexpr size_t mixerOffset = timelineTrackCount * inputSlotCount * 20;
    std::array<int, mixerOffset + timelineTrackCount * 4> latest {}, next {};
    latest.fill(-1); next.fill(-1);
    for (size_t i = 0; i < insertAutomationPoints.size(); ++i) {
        const auto& point = insertAutomationPoints[i];
        // Clip boundaries control whether a recorded point is active.
        const auto region = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
            [&](const InsertAutomationClip& c) { return c.channel == point.channel &&
                c.slot == point.slot && c.parameter == point.parameter &&
                point.tick >= c.start && point.tick < c.end && tick >= c.start && tick < c.end; });
        if (region == insertAutomationClips.end()) continue;
        const size_t key = point.slot == mixerAutomationSlot
            ? mixerOffset + size_t(point.channel) * 4 + point.parameter
            : (size_t(point.channel) * inputSlotCount + point.slot) * 20 + point.parameter;
        if (point.tick <= tick) {
            if (latest[key] < 0 || insertAutomationPoints[size_t(latest[key])].tick <= point.tick)
                latest[key] = int(i);
        } else if (next[key] < 0 || insertAutomationPoints[size_t(next[key])].tick > point.tick)
            next[key] = int(i);
    }
    for (size_t key = 0; key < latest.size(); ++key) {
        const int pointIndex = latest[key];
        if (pointIndex < 0) continue;
        const auto& point = insertAutomationPoints[size_t(pointIndex)];
        if (point.slot == mixerAutomationSlot) {
            if (!playlistMode.load() && !sequenceArrangerMonitoring()) continue;
            float value = point.value;
            if (point.parameter < Mute && next[key] >= 0) {
                const auto& following = insertAutomationPoints[size_t(next[key])];
                const float fraction = float(tick - point.tick) / float(following.tick - point.tick);
                value += (following.value - value) * std::clamp(fraction, 0.f, 1.f);
            }
            setMixerAutomation(point.channel, point.parameter, value, false);
            continue;
        }
        // During live replace, the newest recorded point must be applied to the
        // effect immediately. Skipping this key would mute audible fader changes
        // until recording stops. The service thread writes the held value before
        // calling applyInsertAutomation(), under insertAutomationMutex.
        // Protect the live slider only while its editor is actually open.
        // Otherwise playback automation must continue on the track, even
        // during a recording pass that has navigated away from the editor.
        if (insertAutomationArmed && recording.load() &&
            arrangerMixerOpen.load() && arrangerInputInsertsOpen.load() &&
            arrangerFxDetailOpen.load() &&
            point.channel == std::clamp(arrangerMixerChannel.load(), 0, 33) &&
            point.slot == std::clamp((point.channel == 32 ? arrangerInputFxSlot : arrangerChannelFxSlot).load(), 0, inputSlotCount - 1) &&
            point.parameter == arrangerFxParameter.load()) continue;
        const size_t channel = point.channel == 32 ? 33 : point.channel == 33 ? 32 : point.channel;
        const size_t slot = point.slot;
        const int type = point.channel == 32 ? arrangerInputFxType[slot].load() :
            arrangerChannelFxType[point.channel == 33 ? 32 : point.channel][slot].load();
        std::atomic<float>* target = nullptr;
        if (type == 9 && point.parameter < 20) target = &arrangerEq6Params[point.channel == 32 ? 33 : channel][slot][point.parameter];
        else if (point.parameter == 0) target = point.channel == 32 ? &arrangerInputFxAmount[slot] :
            &arrangerChannelFxAmount[point.channel == 33 ? 32 : point.channel][slot];
        else if (point.parameter == 1) target = point.channel == 32 ? &arrangerInputFxMix[slot] :
            &arrangerChannelFxMix[point.channel == 33 ? 32 : point.channel][slot];
        else if (opensampl_fx::isAdvancedArrangerEffect(type) && point.parameter >= 2 &&
                 point.parameter < opensampl_fx::arrangerParameterCount(type))
            target = &arrangerAdvancedParams[channel][slot][point.parameter - 2];
        else if (type == 2 && point.parameter >= 2 && point.parameter < 7)
            target = &arrangerCompressorParams[channel][slot][point.parameter - 2];
        else if (type == opensampl_fx::arrangerPitchEffect && point.parameter >= 2 && point.parameter < 6)
            target = &arrangerPitchParams[point.channel == 32 ? 33 : point.channel == 33 ? 32 : channel]
                                         [slot][point.parameter - 2];
        else if ((type == 5 || type == 6 || type == 7) && point.parameter >= 2 && point.parameter < 5)
            target = &arrangerTimeFxParams[channel][slot][point.parameter - 2];
        if (target) {
            float value = point.value;
            if (next[key] >= 0 && !(type == opensampl_fx::arrangerPitchEffect && point.parameter == 3)) {
                const auto& following = insertAutomationPoints[size_t(next[key])];
                if (following.tick > point.tick) {
                    const float fraction = float(tick - point.tick) / float(following.tick - point.tick);
                    value += (following.value - value) * std::clamp(fraction, 0.f, 1.f);
                }
            }
            target->store(value, std::memory_order_relaxed);
        }
    }
}

bool OpenSamplApp::unusedArrangerTrack(int track) const {
    const auto index = size_t(track);
    const int type = playlistTrackTypes[index].load();
    if ((type != flexibleTrack && type != 0) || playlistTrackColors[index].load() != 0 ||
        arrangerGain[index].load() != 1.f || arrangerPan[index].load() != 0.f ||
        arrangerMuted[index].load() || arrangerSolo[index].load() || arrangerTrackOutput[index].load() != 0 ||
        arrangerTrackMidi[index].load() != 0 || arrangerTrackMidiInput[index].load() != 0 ||
        arrangerTrackMidiSource[index].load() != 0 ||
        std::any_of(arrangerSends[index].begin(), arrangerSends[index].end(),
                    [](const auto& value) { return value.load() != 0.f; })) return false;
    if (std::any_of(arrangerChannelFxType[index].begin(), arrangerChannelFxType[index].end(),
                    [](const auto& effect) { return effect.load() != 0; })) return false;
    if (std::any_of(playlist.clips().begin(), playlist.clips().end(),
                    [track](const auto& clip) { return clip.track == track; })) return false;
    if (std::any_of(insertAutomationClips.begin(), insertAutomationClips.end(),
                    [track](const auto& clip) { return clip.channel == track; })) return false;
    if (std::any_of(insertAutomationPoints.begin(), insertAutomationPoints.end(),
                    [track](const auto& point) { return point.channel == track; })) return false;
    return true;
}

int OpenSamplApp::findBounceTrackSpace(int source) const {
    for (int track = source + 1; track < arrangerTrackCount; ++track)
        if (unusedArrangerTrack(track)) return track;
    return -1;
}

bool OpenSamplApp::insertBouncedTrack(int source, const juce::File& wav) {
    const bool replace = bounceReplaceOriginal.load(std::memory_order_relaxed);
    const int dest = replace ? source : source + 1;
    auto updated = playlist;
    for (const auto& clip : playlist.clips()) {
        if (replace && clip.track == source) updated.erase(clip.id);
        else if (!replace && clip.track >= dest && clip.track < bounceEmptyTrack &&
                 !updated.move(clip.id, clip.position, clip.track + 1)) return false;
    }
    opensampl_playlist::Clip rendered;
    rendered.kind = opensampl_playlist::Kind::Audio;
    rendered.track = dest;
    rendered.source = wav.getFullPathName().toStdString();
    rendered.position = bounceStartTick;
    rendered.length = rendered.sourceLength = rendered.loopLength = bounceLengthTicks;
    const uint64_t id = updated.add(std::move(rendered));
    if (!id) return false;

    EditHistoryScope history(*this);
    const auto copyValues = [](auto& values, size_t to, size_t from) {
        for (size_t i = 0; i < values[to].size(); ++i) values[to][i].store(values[from][i].load());
    };
    for (int track = bounceEmptyTrack; track > dest; --track) {
        const size_t to = size_t(track), from = to - 1;
        playlistTrackTypes[to].store(playlistTrackTypes[from].load());
        playlistTrackColors[to].store(playlistTrackColors[from].load());
        arrangerFolderGroups[to].store(arrangerFolderGroups[from].load());
        arrangerGain[to].store(arrangerGain[from].load());
        arrangerPan[to].store(arrangerPan[from].load());
        arrangerMuted[to].store(arrangerMuted[from].load());
        arrangerSolo[to].store(arrangerSolo[from].load());
        arrangerTrackOutput[to].store(arrangerTrackOutput[from].load());
        arrangerTrackMidi[to].store(arrangerTrackMidi[from].load());
        arrangerTrackMidiInput[to].store(arrangerTrackMidiInput[from].load());
        arrangerTrackMidiSource[to].store(arrangerTrackMidiSource[from].load());
        arrangerTrackMidiArmed[to].store(arrangerTrackMidiArmed[from].load());
        copyValues(arrangerSends, to, from);
        copyValues(arrangerChannelFxType, to, from);
        copyValues(arrangerChannelFxAmount, to, from);
        copyValues(arrangerChannelFxMix, to, from);
        copyValues(arrangerChannelFxBypass, to, from);
        for (size_t fx = 0; fx < opensampl_input_fx::inputSlots; ++fx) {
            const auto copyParameters = [to, from, fx](auto& values) {
                for (size_t p = 0; p < values[to][fx].size(); ++p)
                    values[to][fx][p].store(values[from][fx][p].load());
            };
            copyParameters(arrangerEq6Params);
            copyParameters(arrangerCompressorParams);
            copyParameters(arrangerTimeFxParams);
            copyParameters(arrangerPitchParams);
            copyParameters(arrangerAdvancedParams);
        }
    }
    if (replace) {
        const auto onSource = [source](const auto& automation) { return automation.channel == source; };
        insertAutomationPoints.erase(std::remove_if(insertAutomationPoints.begin(), insertAutomationPoints.end(), onSource),
                                     insertAutomationPoints.end());
        insertAutomationClips.erase(std::remove_if(insertAutomationClips.begin(), insertAutomationClips.end(), onSource),
                                    insertAutomationClips.end());
    } else {
        for (auto& point : insertAutomationPoints)
            if (point.channel >= dest && point.channel < bounceEmptyTrack) ++point.channel;
        for (auto& clip : insertAutomationClips)
            if (clip.channel >= dest && clip.channel < bounceEmptyTrack) ++clip.channel;
    }

    const auto target = size_t(dest), original = size_t(source);
    playlistTrackTypes[target].store(2);
    arrangerFolderGroups[target].store(0);
    playlistTrackColors[target].store(playlistTrackColors[original].load());
    arrangerGain[target].store(1.f);
    arrangerPan[target].store(0.f);
    arrangerMuted[target].store(false);
    if (!replace) {
        arrangerSolo[target].store(arrangerSolo[original].exchange(false));
        arrangerMuted[original].store(true);
    }
    arrangerTrackOutput[target].store(arrangerTrackOutput[original].load());
    arrangerTrackMidi[target].store(0);
    arrangerTrackMidiInput[target].store(0);
    arrangerTrackMidiSource[target].store(0);
    arrangerTrackMidiArmed[target].store(false);
    copyValues(arrangerSends, target, original);
    if (!replace)
        for (auto& bypass : arrangerChannelFxBypass[original]) bypass.store(true);
    resetArrangerTrackInserts(target);
    playlist = std::move(updated);
    playlistSelected.store(id);
    playlistTrack.store(dest);
    playlistCursorBar.store(int(std::min<int64_t>(255, bounceStartTick / projectBarTicks())));
    arrangerMixerOpen.store(false);
    page.store(7);
    publishPlaylist();
    return true;
}

void OpenSamplApp::serviceMixExport() {
    const bool aligned = alignedExport.load(std::memory_order_relaxed);
    const int track = mixExportTrack.load(std::memory_order_relaxed);
    const bool bouncing = track >= 0;
    const uint32_t sources = bouncing ? mixBounceTracks.load(std::memory_order_relaxed) : 0;
    const bool condensing = (sources & (sources - 1)) != 0;
    const auto includesTrack = [track, sources](int row) {
        return row >= 0 && row < arrangerTrackCount &&
            (sources ? (sources & (uint32_t(1) << row)) != 0 : row == track);
    };
    const bool preview = mixExportPreview.load(std::memory_order_relaxed);
    const auto failure = [&](const char* reason) {
        return juce::String(preview ? "PREVIEW FAILED: " : bouncing ? "BOUNCE FAILED: " : "EXPORT FAILED: ") + reason;
    };
    const auto complete = [&](const juce::String& message) {
        if (preview) {
            mixExportActive.store(false, std::memory_order_release);
            mixExportPreview.store(false, std::memory_order_relaxed);
            projectPreviewRenderFailed.store(!message.isEmpty());
            const auto error = projectCurrentFile.getSiblingFile(
                projectCurrentFile.getFileNameWithoutExtension() + ".preview-error.txt");
            if (message.isEmpty()) error.deleteFile();
            else error.replaceWithText(message + "\n");
            finishProjectSave(true);
            return;
        }
        std::atomic_store(&mixExportResult, std::make_shared<const juce::String>(message));
        std::atomic_store(&projectOperationMessage, std::make_shared<const juce::String>(message));
        projectOperationVisible.store(true, std::memory_order_release);
        mixExportTrack.store(-1, std::memory_order_relaxed);
        mixBounceTracks.store(0, std::memory_order_relaxed);
        alignedExport.store(false, std::memory_order_relaxed);
        mixExportActive.store(false, std::memory_order_release);
    };
    if (mixExportRequested.exchange(false, std::memory_order_acquire)) {
        if (playing.load() || recording.load() || captureState.load() == 1 ||
            projectNewRequested.load() || loadRequested.load() || typedArrangementEnabled.load()) {
            complete(failure("STOP PLAYBACK OR RECORDING"));
            return;
        }
        alignedWriteFailed = false;
        opensampl_export::AlignedWriter::Channels alignedChannels {};
        bounceEmptyTrack = -1;
        if (condensing) {
            // One destination can reproduce a common output and sends. Distinct
            // downstream routes cannot be represented by one printed track.
            for (int row = 0; row < arrangerTrackCount; ++row) {
                if (!includesTrack(row)) continue;
                if (arrangerTrackOutput[size_t(row)].load() != arrangerTrackOutput[size_t(track)].load()) {
                    complete(failure("TRACK OUTPUTS MUST MATCH"));
                    return;
                }
                for (size_t send = 0; send < arrangerSends[size_t(row)].size(); ++send)
                    if (arrangerSends[size_t(row)][send].load() != arrangerSends[size_t(track)][send].load()) {
                        complete(failure("TRACK SENDS MUST MATCH"));
                        return;
                    }
            }
        }
        if (bouncing && !bounceReplaceOriginal.load(std::memory_order_relaxed)) {
            bounceEmptyTrack = findBounceTrackSpace(track);
            if (condensing && bounceEmptyTrack < 0)
                for (int row = 0; row < track; ++row)
                    if (unusedArrangerTrack(row)) { bounceEmptyTrack = row; break; }
            if (bounceEmptyTrack < 0) {
                complete(failure(condensing ? "NEED AN EMPTY TRACK" : "NEED AN EMPTY TRACK BELOW"));
                return;
            }
        }
        const bool boundedBounce = bouncing && !condensing && arrangerLoopEnabled.load();
        const int64_t bounceEnd = boundedBounce ? arrangerLoopEndTick() : INT64_MAX;
        int64_t end = 0, start = INT64_MAX;
        for (const auto& clip : playlist.clips()) {
            if (clip.track < 0 || clip.track >= arrangerTrackCount) continue;
            if (bouncing && (!includesTrack(clip.track) || clip.position >= bounceEnd)) continue;
            const auto type = playlistTrackTypes[size_t(std::clamp(clip.track, 0, arrangerTrackCount - 1))].load();
            if ((clip.kind == opensampl_playlist::Kind::Pattern && !allowsPattern(type)) ||
                (clip.kind == opensampl_playlist::Kind::Audio && !allowsAudio(type))) continue;
            if (clip.kind == opensampl_playlist::Kind::Audio &&
                !juce::File(clip.source).existsAsFile()) {
                complete(failure("ARRANGER AUDIO IS MISSING"));
                return;
            }
            if (clip.position > INT64_MAX - clip.length) {
                complete(failure("ARRANGEMENT IS TOO LONG"));
                return;
            }
            end = std::max(end, clip.position + clip.length);
            start = std::min(start, clip.position);
            alignedChannels[size_t(clip.track)] = true;
        }
        if (aligned && start == INT64_MAX) {
            complete(failure("NO ARRANGER TRACKS"));
            return;
        }
        if (!bouncing) {
            for (const auto& take : flexerTakes) end = std::max(end, take.end);
            const auto takes = std::atomic_load(&knobFxPlayback);
            for (const auto& take : *takes) end = std::max(end, take.end);
        }
        if (!end) {
            complete(failure(boundedBounce ? "NO CLIPS BEFORE LOOP END" :
                bouncing ? "TRACK IS EMPTY" : "ARRANGER IS EMPTY"));
            return;
        }
        const float tempo = std::clamp(bpm.load(), 30.f, 300.f);
        const double framesPerTick = double(audio_rate) * 60.0 / (1024.0 * tempo);
        const auto effectTail = [&](size_t index) {
            double tail = 0.0;
            for (size_t fx = 0; fx < opensampl_input_fx::inputSlots; ++fx) {
                if (arrangerChannelFxBypass[index][fx].load() ||
                    arrangerChannelFxMix[index][fx].load() <= 0.f) continue;
                const int type = arrangerChannelFxType[index][fx].load();
                const float amount = arrangerChannelFxAmount[index][fx].load();
                double repeat = 0.0, feedback = 0.0;
                const auto& settings = arrangerTimeFxParams[index][fx];
                if (type == int(opensampl_input_fx::Type::Delay)) {
                    repeat = .020 + amount * .320 + settings[1].load() * .018;
                    feedback = .05 + .88 * settings[0].load();
                } else if (type == int(opensampl_input_fx::Type::Reverb)) {
                    repeat = .113 + settings[0].load() * .100;
                    feedback = .35 + .60 * amount;
                } else if (opensampl_fx::isAdvancedDelay(type)) {
                    const auto& delay = arrangerAdvancedParams[index][fx];
                    repeat = delay[1].load() >= .5f ?
                        opensampl_fx::delayDivision(amount).quarterNotes * 60.0 / tempo :
                        opensampl_fx::freeDelaySeconds(amount);
                    repeat *= std::max(1.f, .5f + delay[2].load());
                    feedback = .93 * delay[0].load();
                }
                if (type == opensampl_fx::arrangerSpringReverbEffect) tail += 2.0;
                if (type == opensampl_fx::arrangerConvolutionEffect) {
                    const auto& reverb = arrangerAdvancedParams[index][fx];
                    tail += opensampl_fx::convolutionDurations[size_t(opensampl_fx::convolutionRoom(amount))] +
                        .021 + .100 * reverb[0].load();
                }
                if (repeat > 0.0)
                    tail += std::min(30.0, repeat * (feedback > 0.0 ?
                        std::ceil(std::log(.001) / std::log(feedback)) : 1.0));
            }
            return tail;
        };
        double tailSeconds = 2.0;
        if (bouncing) {
            double longest = 0.;
            for (int row = 0; row < arrangerTrackCount; ++row)
                if (includesTrack(row)) longest = std::max(longest, effectTail(size_t(row)));
            tailSeconds += longest;
        }
        else {
            const auto state = captureArrangerRouting();
            std::array<bool, routing::subs> usedSubs {};
            std::array<bool, routing::returns> usedReturns {};
            double trackTail = 0.;
            for (size_t trackIndex = 0; trackIndex < state.output.size(); ++trackIndex) {
                if (!state.sourceEnabled[trackIndex] || (aligned && !alignedChannels[trackIndex])) continue;
                if (aligned) trackTail = std::max(trackTail, effectTail(trackIndex));
                const int sub = state.output[trackIndex];
                if (routing::isSubOutput(sub)) usedSubs[size_t(sub - 1)] = true;
                for (size_t r = 0; r < usedReturns.size(); ++r)
                    usedReturns[r] |= state.sends[trackIndex][r] > 0.f;
            }
            double subTail = 0.0, returnTail = 0.0;
            for (size_t sub = 0; sub < usedSubs.size(); ++sub) if (usedSubs[sub] && !state.bus[sub].muted) {
                subTail = std::max(subTail, effectTail(routing::legacyFxChannels + sub));
                for (size_t r = 0; r < usedReturns.size(); ++r)
                    usedReturns[r] |= state.sends[routing::tracks + sub][r] > 0.f;
            }
            for (size_t r = 0; r < usedReturns.size(); ++r) {
                const auto& bus = state.bus[routing::subs + r];
                if (aligned && bus.hasEffects)
                    alignedChannels[opensampl_export::AlignedWriter::returnBase + r] = true;
                if (usedReturns[r] && !bus.muted)
                    returnTail = std::max(returnTail, effectTail(routing::legacyFxChannels + routing::subs + r));
            }
            tailSeconds += std::min(30.0, trackTail + subTail + returnTail);
        }
        const double unboundedFrames = double(end) * framesPerTick + tailSeconds * audio_rate;
        const double arrangementFrames = boundedBounce
            ? std::min(unboundedFrames, double(bounceEnd) * framesPerTick) : unboundedFrames;
        const double arrangementSeconds = arrangementFrames / audio_rate;
        const double seconds = preview ? std::min(30.0, arrangementSeconds) : arrangementSeconds;
        if (seconds * audio_rate > (UINT32_MAX - 36) / (aligned ? 8 : 4)) {
            complete(failure("ARRANGEMENT IS TOO LONG"));
            return;
        }
        struct stat card {}, parent {};
        const auto root = sdRoot();
        const auto folder = preview ? projectCurrentFile.getParentDirectory() :
            bouncing ? root.getChildFile("SamplOS").getChildFile("Recordings") : root.getChildFile("Exported");
        if (stat(root.getFullPathName().toRawUTF8(), &card) || stat("/media", &parent) ||
            card.st_dev == parent.st_dev || folder.isSymbolicLink() || !folder.createDirectory()) {
            complete(failure("CHECK THE SD CARD"));
            return;
        }
        const auto stem = preview ? ".opensampl-preview-" + juce::Uuid().toString() :
            condensing ? juce::String("Condensed Tracks") : bouncing ? "Track " + juce::String(track + 1) + " Bounce" :
            projectCurrentFile.existsAsFile() ? projectCurrentFile.getFileNameWithoutExtension() :
            juce::String("SamplOS Mix");
        mixExportTotalFrames = uint64_t(std::ceil(seconds * audio_rate));
        const uint64_t lead = bouncing ? uint64_t(std::ceil(double(start) * framesPerTick)) : 0;
        const auto path = folder.getFullPathName().toStdString();
        const bool opened = aligned
            ? alignedWriter.open(path, stem.toStdString() + " Tracks", audio_rate, mixExportTotalFrames,
                                 audio_frames, alignedChannels)
            : mixWriter.open(path, stem.toStdString(), audio_rate, mixExportTotalFrames - lead,
                             !bouncing && !preview, condensing);
        if (!opened) {
            complete(failure("CHECK SD CARD SPACE"));
            return;
        }
        if (bouncing) {
            mixBouncePeak.store(0.f, std::memory_order_relaxed);
            bounceDirectory = folder;
            bounceStartTick = start;
            bounceLengthTicks = std::clamp<int64_t>(
                std::llround(double(mixExportTotalFrames - lead) / framesPerTick), 1, bounceEnd - start);
            bounceLeadFrames.store(lead, std::memory_order_relaxed);
        }
        projectOperationVisible.store(false, std::memory_order_release);
        if (preview) reportProjectSaveProgress(65);
        mixExportActive.store(true, std::memory_order_release);
        midiAbsoluteTick.store(0);
        midiTick.store(0);
        flexerPad.store(-1);
        flexerActiveLivePad = -1;
        flexerLastPlaybackTick = -1;
        audioWantedTick.store(0);
        stopGeneration.fetch_add(1, std::memory_order_release);
        waitingForExportAudio = true;
        mixExportStartDeadline = Clock::now() + std::chrono::seconds(3);
    }
    if (!mixExportActive.load(std::memory_order_acquire)) return;

    if (waitingForExportAudio) {
        const auto windows = std::atomic_load(&audioWindows);
        const bool ready = std::all_of(playlist.clips().begin(), playlist.clips().end(),
            [this, &windows, bouncing, &includesTrack](const auto& clip) {
                if ((bouncing && !includesTrack(clip.track)) || clip.kind != opensampl_playlist::Kind::Audio || clip.position > 512 ||
                    !allowsAudio(arrangerTrackType(clip.track)))
                    return true;
                return windows && std::any_of(windows->begin(), windows->end(),
                    [&clip](const auto& window) { return window.clipId == clip.id; });
            });
        if (mixExportCancel.load() || (!ready && Clock::now() >= mixExportStartDeadline)) {
            waitingForExportAudio = false;
            mixWriter.discard();
            alignedWriter.discard();
            complete(mixExportCancel.load() ? juce::String(preview ? "PREVIEW CANCELED" : bouncing ? "BOUNCE CANCELED" : "EXPORT CANCELED") :
                failure("CANNOT READ ARRANGER AUDIO"));
            return;
        }
        if (!ready) return;
        waitingForExportAudio = false;
        if (aligned) alignedWriter.start();
        else mixExportCapture.start();
        mixExportFramesLeft.store(mixExportTotalFrames);
        mixExportStart.store(true, std::memory_order_release);
        return;
    }

    std::array<int32_t, 4096> stereo {};
    // Read completion before draining. The final device block is published
    // to the capture queue before the callback clears the frame count.
    const bool finished = mixExportFramesLeft.load(std::memory_order_acquire) == 0;
    if (aligned) {
        if (!alignedWriteFailed && !alignedWriter.drain()) {
            alignedWriteFailed = true;
            mixExportCancel.store(true, std::memory_order_release);
        }
        if (!finished) return;
        juce::String result;
        if (alignedWriteFailed) result = failure("AUDIO OR SD WRITE ERROR");
        else if (mixExportCancel.load()) result = "EXPORT CANCELED";
        else if (alignedWriter.finish()) result = "EXPORTED TRACKS: " + juce::String(alignedWriter.name());
        else result = failure("COULD NOT SAVE TRACKS");
        alignedWriter.discard();
        stopGeneration.fetch_add(1, std::memory_order_release);
        complete(result);
        return;
    }
    for (size_t count = mixExportCapture.pop(stereo.data(), stereo.size() / 2); count;
         count = mixExportCapture.pop(stereo.data(), stereo.size() / 2)) {
        if (!mixWriter.write(stereo.data(), count)) {
            mixWriter.discard();
            mixExportCancel.store(true, std::memory_order_release);
            break;
        }
    }
    if (!finished) {
        if (preview) reportProjectSaveProgress(65 + int(33 * (mixExportTotalFrames -
            mixExportFramesLeft.load(std::memory_order_acquire)) / mixExportTotalFrames));
        return;
    }
    mixExportCapture.stop();
    const float peak = condensing ? mixBouncePeak.load(std::memory_order_relaxed) : 0.f;
    const double trim = peak > 1.f ? .99 / peak : 1.;
    juce::String result;
    if (mixWriter.name().empty() || mixExportCapture.didOverflow())
        result = failure("AUDIO OR SD WRITE ERROR");
    else if (mixExportCancel.load())
        result = preview ? "PREVIEW CANCELED" : bouncing ? "BOUNCE CANCELED" : "EXPORT CANCELED";
    else if (mixWriter.finish(condensing ? mixBounceHeadroom * trim : 1.0)) {
        if (preview) {
            const auto wav = projectCurrentFile.getSiblingFile(juce::String(mixWriter.name()) + ".wav");
            const auto target = projectCurrentFile.getSiblingFile(
                projectCurrentFile.getFileNameWithoutExtension() + ".wav");
            if (!wav.replaceFileIn(target)) {
                wav.deleteFile();
                result = failure("COULD NOT SAVE PREVIEW WAV");
            }
        } else if (bouncing) {
            const auto wav = bounceDirectory.getChildFile(juce::String(mixWriter.name()) + ".wav");
            const bool inserted = condensing ?
                insertCondensedTrack(sources, bounceReplaceOriginal.load() ? track : bounceEmptyTrack, wav) :
                insertBouncedTrack(track, wav);
            if (inserted) {
                result = "BOUNCED TO TRACK " + juce::String(playlistTrack.load() + 1);
                if (trim < 1.)
                    result += "  (TRIM " + juce::String(20.0 * std::log10(trim), 1) + " dB)";
            } else {
                wav.deleteFile();
                result = failure("COULD NOT INSERT AUDIO TRACK");
            }
        } else result = "EXPORTED: " + juce::String(mixWriter.name()) + " (.WAV + .MP3)";
    } else result = failure(bouncing || preview ? "COULD NOT SAVE WAV" : "COULD NOT SAVE BOTH FILES");
    mixWriter.discard();
    stopGeneration.fetch_add(1, std::memory_order_release);
    complete(result);
}

void OpenSamplApp::serviceInputSource(Hardware& hardware) {
    if (!arrangerInputSourceInitialized) {
        arrangerInputSourceInitialized = true;
        if (hardware.mixer.switch_value("Builtin Microphone Switch") == 1)
            arrangerInputSource.store(ArrangerInputSource::Mic, std::memory_order_release);
        else if (hardware.mixer.switch_value("TRS Switch") != 1)
            arrangerInputSource.store(ArrangerInputSource::Off, std::memory_order_release);
    }

    if (captureState.load(std::memory_order_acquire) != 0) return;
    if (arrangerInputSourceRequest.load(std::memory_order_relaxed) < 0) return;
    const auto loop = std::atomic_load(&looperTake);
    if (loop) {
        const auto state = loop->state.load(std::memory_order_acquire);
        if (state == LooperState::CountIn || state == LooperState::Recording ||
            state == LooperState::Overdub || state == LooperState::ManualOverdub) return;
    }
    const int request = arrangerInputSourceRequest.exchange(-1, std::memory_order_acq_rel);
    if (request < 0) return;
    const auto source = ArrangerInputSource(request);
    const auto previous = arrangerInputSource.load(std::memory_order_relaxed);
    if (previous == source && !arrangerInputRouteFailed.load()) return;

    arrangerInputSource.store(ArrangerInputSource::Off, std::memory_order_release);
    if (previous == ArrangerInputSource::Usb || previous == ArrangerInputSource::Interface) arrangerUsbInput.stop();
    const bool line = source == ArrangerInputSource::Line || source == ArrangerInputSource::LineLeft ||
        source == ArrangerInputSource::LineRight;
    const char* profile = line ? "line" : source == ArrangerInputSource::Mic ? "mic" : "off";
    const bool usb = source == ArrangerInputSource::Usb || source == ArrangerInputSource::Interface;
    const bool routed = (usb && !hardware.mixer.available()) ||
        hardware.mixer.input(profile);
    arrangerInputRouteFailed.store(!routed);
    if (!routed) return;
    if (usb) {
        arrangerUsbInput.set_device_rate(audio_rate);
        arrangerUsbInput.start(source == ArrangerInputSource::Interface ? "usb-interface" : "usb-c");
    }
    if (source == ArrangerInputSource::Mic)
        arrangerInputMonitor.store(false, std::memory_order_relaxed);
    arrangerInputSource.store(source, std::memory_order_release);
}

void OpenSamplApp::serviceUsbInterfaceOutput(Hardware& hardware) {
    bool requested = false;
    {
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        requested = usbInterfaceOutputEnabled.load() && usbHost.phase() == UsbHostSession::Phase::Active;
    }
    if (requested != usbInterfaceOutputApplied) {
        usbInterfaceOutputApplied = requested;
        if (requested) {
            previousUsbOutput = hardware.usb_output.requested();
            hardware.usb_output.start("usb-interface");
        } else if (previousUsbOutput.empty() || previousUsbOutput == "off") {
            hardware.usb_output.stop();
        } else {
            hardware.usb_output.start(previousUsbOutput);
        }
    }
    const auto state = requested ? hardware.usb_output.state() : UsbStreamState::Stopped;
    if (usbInterfaceOutputStatus.exchange(state) != state) settingsDisplayRefresh.store(true);
}

void OpenSamplApp::sampleMainStatus(const Platform& platform) {
    const auto now = Clock::now();
    if (now < nextMainStatus) return;
    nextMainStatus = now + std::chrono::seconds(1);
    const auto times = platform.cpu_times();
    if (!times.empty()) {
        if (previousMainCpu.total && times.front().total > previousMainCpu.total)
            mainCpuPercent.store(int(std::lround(100.0 * cpu_load(previousMainCpu, times.front()))),
                                 std::memory_order_relaxed);
        previousMainCpu = times.front();
    } else {
        previousMainCpu = {};
        mainCpuPercent.store(-1, std::memory_order_relaxed);
    }
    const auto memory = platform.memory();
    const double used = memory.total_kb ? double(memory.total_kb - std::min(memory.total_kb, memory.available_kb)) /
        double(memory.total_kb) : -1.0;
    mainMemoryPercent.store(used < 0.0 ? -1 : int(std::lround(100.0 * used)), std::memory_order_relaxed);

}

void OpenSamplApp::service(Hardware& hardware) {
    serviceNetworkRemote();
    if (serviceDeviceDialogs(hardware)) return;
    serviceDisplayTextPreference();
    rollingCapture.service();
    serviceSampleEdit();
    flattenController.service();
    serviceClipEditor();
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        serviceKnobFxTake();
    }
    serviceLooper();
    serviceLooperExport();
    serviceInputSource(hardware);
    serviceUsbInterfaceOutput(hardware);
    if (eraseHeld.load()) {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        EditHistoryScope history(*this);
        serviceHeldPadErase();
    }
    serviceUsbMouse();
    serviceUsbHost();
    serviceProjectRecovery();
    sampleMainStatus(hardware.platform);
    prepareInstrumentMixers();
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        extendedPadFx.prepareRequested(float(audio_rate));
    }
    opensampl_knob_fx::ExternalFx::RackTypes externalTypes {};
    for (size_t track = 0; track < opensampl_knob_fx::ExternalFx::trackCount; ++track)
        for (size_t slot = 0; slot < externalTypes[track].size(); ++slot) {
            const int type = arrangerChannelFxType[track][slot].load(std::memory_order_relaxed);
            if (opensampl_knob_fx::externalInsertType(type)) externalTypes[track][slot] = type;
        }
    using ExternalFx = opensampl_knob_fx::ExternalFx;
    for (size_t pad = 0; pad < insertType.size(); ++pad)
        for (size_t slot = 0; slot < insertType[pad].size(); ++slot) {
            const int type = insertType[pad][slot].load(std::memory_order_relaxed);
            if (opensampl_knob_fx::externalInsertType(type)) externalTypes[ExternalFx::firstPad + pad][slot] = type;
        }
    const auto collectLooper = [&](size_t row, const auto& rack) {
        const auto settings = std::atomic_load(&rack);
        for (size_t slot = 0; slot < settings->size(); ++slot) {
            const int type = (*settings)[slot].type;
            if (opensampl_knob_fx::externalInsertType(type)) externalTypes[row][slot] = type;
        }
    };
    collectLooper(ExternalFx::looperInput, looperInputRack);
    collectLooper(ExternalFx::looperPlayback, looperRack);
    for (size_t slot = 0; slot < externalTypes[ExternalFx::masterRack].size(); ++slot) {
        const int type = arrangerChannelFxType[32][slot].load(std::memory_order_relaxed);
        if (opensampl_knob_fx::externalInsertType(type)) externalTypes[ExternalFx::masterRack][slot] = type;
    }
    externalKnobFx.prepareRacks(externalTypes, stopGeneration.load(std::memory_order_acquire));
    // FFT plans and history buffers are prepared once, off the audio thread.
    for (size_t slot = 0; slot < arrangerInputFxType.size(); ++slot) {
        const int type = arrangerInputFxType[slot].load(std::memory_order_relaxed);
        if (type == opensampl_fx::arrangerPitchEffect)
            arrangerInputFx.preparePitchInsert(slot, float(audio_rate));
        else if (opensampl_fx::needsAdvancedHistory(type))
            arrangerInputFx.states[slot].advanced.prepareDelay();
    }
    for (size_t ch = 0; ch < arrangerChannelFx.size(); ++ch) {
        for (size_t slot = 0; slot < opensampl_input_fx::inputSlots; ++slot) {
            const int type = arrangerChannelFxType[ch][slot].load(std::memory_order_relaxed);
            if (type == opensampl_fx::arrangerPitchEffect)
                arrangerChannelFx[ch].preparePitchInsert(slot, float(audio_rate));
            else if (opensampl_fx::needsAdvancedHistory(type))
                arrangerChannelFx[ch].states[slot].advanced.prepareDelay();
        }
    }
    // Replay recorded Flexer performance using transport position. Events are
    // independent of the master DSP and do not require extra mixer channels.
    {
        std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
        const int64_t tick = midiAbsoluteTick.load(std::memory_order_acquire);
        if (flexerPerformanceRecording &&
            playing.load(std::memory_order_acquire)) {
            if (flexerActiveRecordingPad >= 0 && !flexerTakes.empty() &&
                flexerLastRecordTick >= 0 && tick < flexerLastRecordTick) {
                // The Arranger loop returned to bar 1. Keep the preceding
                // take's true loop-end and start a new take at the new position.
                flexerTakes.back().end = std::max(flexerTakes.back().end, flexerLastRecordTick + 1);
                flexerTakes.push_back({tick, tick + 1});
                if (flexerPad.load(std::memory_order_acquire) == flexerActiveLivePad &&
                    flexerActiveLivePad >= 0 && flexerEvents.size() < 65536) {
                    flexerEvents.push_back({tick, flexerActiveLivePad,
                        flexerWet.load(std::memory_order_acquire)});
                }
                flexerSelectedTake = int(flexerTakes.size()) - 1;
            } else if (flexerActiveRecordingPad >= 0 && !flexerTakes.empty()) {
                flexerTakes.back().end = std::max(flexerTakes.back().end, tick + 1);
            }
            flexerLastRecordTick = tick;
        }
        if (!playing.load(std::memory_order_acquire) ||
            !playlistMode.load(std::memory_order_acquire)) {
            // Release timeline scratching when stopped or auditioning a
            // standalone sequence. A manually held pad can still play.
            if (flexerActiveLivePad < 0) {
                flexerPad.store(-1, std::memory_order_release);
                flexerQueuedPad.store(-1, std::memory_order_release);
            }
            flexerLastPlaybackTick = -1;
        } else if (!flexerPerformanceRecording && flexerActiveLivePad < 0 &&
                 tick != flexerLastPlaybackTick) {
            // Give overlapping takes precedence by start time, then recording order.
            const FlexerTake* activeTake = nullptr;
            for (const auto& take : flexerTakes) {
                if (tick >= take.start && tick < take.end &&
                    (!activeTake || take.start >= activeTake->start))
                    activeTake = &take;
            }
            int pad = -1;
            float amount = -1.f;
            // Events can be appended out of order due to quantized pad starts.
            // Resolve latest pad/amount by timestamp, not insertion order.
            int64_t padTime = -1, amountTime = -1;
            for (const auto& event : flexerEvents) {
                if (!activeTake || event.tick < activeTake->start || event.tick > tick) continue;
                if (event.pad != -2 && event.tick >= padTime) {
                    padTime = event.tick; pad = event.pad;
                }
                if (event.amount >= 0.f && event.tick >= amountTime) {
                    amountTime = event.tick; amount = event.amount;
                }
            }
            flexerPad.store(pad, std::memory_order_release);
            if (flexerOpen.load(std::memory_order_acquire) && pad >= 0 && pad < 128 &&
                !flexerPatternEditor && flexerCopySource == -1)
                flexerBank = pad / 16;
            if (amount >= 0.f) flexerWet.store(amount, std::memory_order_release);
            flexerLastPlaybackTick = tick;
        }
    }
    // Record the held fader value as the transport advances. This runs on the
    // service thread, not the audio callback, and does not create MIDI takes.
    {
        std::lock_guard<std::recursive_mutex> automationGuard(insertAutomationMutex);
        if (automationEditorOpen && automationEditorReplaceRecording && automationEditorFader >= 0)
            writeAutomationEditorReplacePoint(midiAbsoluteTick.load(std::memory_order_acquire),
                float(automationEditorFader) / 127.f);
    }

    // Grow the active Arranger MIDI take on the service thread, including
    // silent bars. The audio callback only advances the atomic playhead;
    // playlist edits and snapshot publication must not run there.
    if (recording.load(std::memory_order_acquire) &&
        playing.load(std::memory_order_acquire) &&
        playlistMode.load(std::memory_order_acquire) &&
        sequenceRecordReady.load(std::memory_order_acquire) &&
        !automationEditorReplaceRecording && !mixerAutomationTake) {
        const int track = std::clamp(playlistTrack.load(), 0, arrangerTrackCount - 1);
        if (allowsPattern(arrangerTrackType(playlistTrack.load()))) {
            const auto id = playlistSelected.load();
            if (const auto* selected = playlist.find(id)) {
                const int pattern = std::atoi(selected->source.c_str()) - 1;
                const int64_t position = midiAbsoluteTick.load(std::memory_order_acquire);
                if (selected->kind == opensampl_playlist::Kind::Pattern &&
                    selected->track == track && pattern == activePattern.load() &&
                    pattern >= 0 && pattern < 128 && position >= selected->position) {
                    const int64_t local = position - selected->position;
                    const int barTicks = sequenceBarTicks(pattern);
                    const int requiredBars = int(std::clamp<int64_t>(local / barTicks + 1, 1, 256));
                    const int currentBars = sequenceBars[size_t(pattern)].load();
                    if (requiredBars > currentBars ||
                        int64_t(requiredBars) * barTicks > selected->length) {
                        sequenceBars[size_t(pattern)].store(std::max(currentBars, requiredBars));
                        auto expanded = *selected;
                        const int64_t length = int64_t(requiredBars) * barTicks;
                        expanded.length = std::max(expanded.length, length);
                        expanded.sourceLength = std::max(expanded.sourceLength, length);
                        expanded.loopLength = std::max(expanded.loopLength, length);
                        if (playlist.update(expanded.id, expanded)) publishPlaylist();
                    }
                }
            }
        }
    }
    // Process project-open requests before any potentially blocking preview work.
    if (loadRequested.exchange(false)) {
        const auto target = projectLoadTarget;
        projectOpenTrace("SERVICE START " + target.getFullPathName());
        std::atomic_store(&projectLoadFailure, std::make_shared<const juce::String>("Invalid project file or format"));
        const bool loaded = target.existsAsFile() && target.hasFileExtension("osampl;osproj") &&
                            loadProjectFile(target);
        const auto failure = std::atomic_load(&projectLoadFailure);
        projectOpenTrace(loaded ? "SERVICE SUCCESS " + target.getFileName() :
                         "SERVICE FAILED " + (failure ? *failure : juce::String("Unknown error")));
        std::atomic_store(&projectOperationMessage, std::make_shared<const juce::String>(
            loaded ? "OPENED: " + target.getFileName() :
                     "OPEN FAILED: " + (failure ? *failure : juce::String("Unknown error"))));
        projectLoading.store(false, std::memory_order_release);
        projectOperationVisible.store(true, std::memory_order_release);
        projectOpenTrace("DIALOG QUEUED " + (loaded ? juce::String("SUCCESS") : juce::String("FAILED")));
        if (loaded) {
            clearProjectRecovery();
            projectCurrentFile = target;
            // A successful open must be visible immediately: show the restored
            // session rather than leaving the user on the project browser.
            page.store(7);
            notice.store(3);
        } else {
            std::fprintf(stderr, "OpenSampl: unable to open project %s\n",
                         target.getFullPathName().toRawUTF8());
            notice.store(2);
        }
        scanProjects();
    }
    {
        std::lock_guard<std::recursive_mutex> automationGuard(insertAutomationMutex);
        extendMixerAutomationTake(midiAbsoluteTick.load());
        applyInsertAutomation();
    }
                // Build cached real PCM peaks only when the immutable playlist changes.
    // Decode on the service thread, never on the display or audio callback.
    const auto previewPlaylist = publishedPlaylist();
    if (previewPlaylist != waveformPlaylistSeen) {
        waveformPlaylistSeen = previewPlaylist;
        auto previous = std::atomic_load(&waveformPreviews);
        auto next = std::make_shared<WaveformPreviews>();
        for (const auto& clip : *previewPlaylist) {
            if (clip.kind != opensampl_playlist::Kind::Audio || next->count(clip.source)) continue;
            const auto cached = previous->find(clip.source);
            if (cached != previous->end()) { next->emplace(*cached); continue; }
            opensampl_arrangement::AudioAsset asset;
            if (!opensampl_arrangement::loadWavAsset(clip.source, asset, 48000u*60u*5u)) continue;
            WaveformPreview preview;
            preview.sampleRate = asset.sampleRate;
            preview.frames = int64_t(asset.frames());
            constexpr size_t peakCount = 2048;
            preview.peaks.resize(peakCount);
            for (size_t i=0;i<peakCount;++i) {
                const size_t start = i*asset.frames()/peakCount;
                const size_t end = std::min(asset.frames(), (i+1)*asset.frames()/peakCount);
                float peak=0.f;
                for (size_t f=start;f<end;++f)
                    peak=std::max(peak, std::max(std::abs(asset.interleavedStereo[2*f]),
                                                 std::abs(asset.interleavedStereo[2*f+1])));
                preview.peaks[i]=std::clamp(peak,0.f,1.f);
            }
            next->emplace(clip.source,std::move(preview));
        }
        std::shared_ptr<const WaveformPreviews> published=next;
        std::atomic_store(&waveformPreviews,std::move(published));
    }
    {
        // A file browser opened over 16 Levels returns to the same recording
        // context along with its page, so retain the origin while browsing.
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        const int activePage = page.load(std::memory_order_relaxed);
        if (activePage != 9 && !(activePage == 5 && browserReturnPage == 9))
            levelsFromArranger.store(false, std::memory_order_relaxed);
        playlistMode.store(usesArrangerPlayback(activePage), std::memory_order_release);
    }

    // Coalesce UI pad edits into one immutable kit rebuild per service cycle.
    // Never rebuild/copy sample PCM in the audio callback.
    if (typedDrumParametersDirty.exchange(false, std::memory_order_acq_rel))
        publishTypedDrumKit();
    serviceRoutedMidiInput();
    // Transfer audio-thread repeat strikes into independent editable MIDI notes.
    // Consume before save requests so a saved project includes recent repeats.
    unsigned read = repeatRead.load(std::memory_order_relaxed);
    const unsigned write = repeatWrite.load(std::memory_order_acquire);
    if (read != write) {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        EditHistoryScope history(*this);
        std::lock_guard<std::mutex> lock(editMutex);
        while (read != write) {
            const auto event = repeatQueue[read % repeatQueueCapacity];
            ++read;
            const int micro = event.microtick;
            int maxMicro = sequenceLengthTicks(event.pattern);
            const auto* clip = event.clipId ? playlist.find(event.clipId) : nullptr;
            if (event.clipId && (!clip || !clipUsesSequence(*clip, std::to_string(event.pattern + 1)))) continue;
            if (clip) {
                const int64_t loopEnd = clip->loop
                    ? std::min(clip->sourceOffset + clip->loopLength, clip->sourceLength) : 0;
                extendArrangerMidiClip(event.clipId, event.pattern, int64_t(micro) + event.duration,
                                       event.absoluteTick + event.duration);
                maxMicro = sequenceLengthTicks(event.pattern);
                if (loopEnd > 0) maxMicro = std::min<int64_t>(maxMicro, loopEnd);
            }
            if (micro >= maxMicro) continue;
            if (std::any_of(midiEditor.notes.begin(), midiEditor.notes.end(), [&](const auto& note) {
                return note.pattern == event.pattern && note.lane == event.pad &&
                    note.pitch == event.pitch && note.start * 16 + note.fine == micro;
            })) continue;
            const int duration = std::max(1, std::min(event.duration, maxMicro - micro));
            const int id = midiEditor.add(event.pad, event.pitch, micro / 16,
                                          std::max(1, (duration + 15) / 16), event.velocity, event.pattern);
            for (auto& note : midiEditor.notes) if (note.id == id) {
                note.fine = micro % 16;
                note.durationMicro = duration;
                note.monitorUntil = event.renderTick;
                note.monitorStopGeneration = event.stopGeneration;
                break;
            }
        }
        repeatRead.store(read, std::memory_order_release);
        publishMidi();
    }
    // Drain performance recording into editable, pitch-aware MIDI events.
    unsigned levelRead = levelRecordRead.load(std::memory_order_relaxed);
    const unsigned levelWrite = levelRecordWrite.load(std::memory_order_acquire);
    if (levelRead != levelWrite) {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        EditHistoryScope history(*this);
        std::lock_guard<std::mutex> lock(editMutex);
        while (levelRead != levelWrite) {
            const auto e = levelRecorded[levelRead++ % levelRecordCapacity];
            const int pattern = std::clamp(e.pattern, 0, 127);
            int64_t sourceTick = e.microtick;
            int requestedDuration = std::max(1, e.duration);
            if (e.clipId) {
                const auto* target = playlist.find(e.clipId);
                if (!target || !clipUsesSequence(*target, std::to_string(pattern + 1))) continue;
                const auto loop = std::min(target->loopLength, target->sourceLength - target->sourceOffset);
                sourceTick = target->sourceOffset + (target->loop && loop > 0 ? (e.microtick + target->loopPhase) % loop : e.microtick);
                const int64_t onset = target->position + e.microtick;
                if (arrangerLoopEnabled.load()) {
                    if (!e.resize && onset >= arrangerLoopEndTick()) continue;
                    requestedDuration = int(std::clamp<int64_t>(requestedDuration, 1,
                        std::max<int64_t>(1, arrangerLoopEndTick() - onset)));
                }
                extendArrangerMidiClip(e.clipId, pattern, sourceTick + requestedDuration,
                    onset + requestedDuration);
            }
            const int limit = sequenceLengthTicks(pattern);
            const int at = int(std::clamp<int64_t>(sourceTick, 0, limit - 1));
            const int duration = std::max(1, std::min(requestedDuration, limit - at));
            const int pitch = std::atomic_load(&sequenceInstruments[size_t(pattern)]) ?
                e.pitch : midi_grid::drum_key_for_pad(e.pad) + e.pitch - 60;
            if (e.resize) {
                for (auto note = midiEditor.notes.rbegin(); note != midiEditor.notes.rend(); ++note) {
                    if (note->pattern != e.pattern || note->lane != e.pad || note->pitch != pitch ||
                        note->start * 16 + note->fine != at) continue;
                    note->length = (duration + 15) / 16;
                    note->durationMicro = duration;
                    break;
                }
                continue;
            }
            const int id = midiEditor.add(e.pad,pitch,at/16,std::max(1,(duration+15)/16),e.velocity,e.pattern);
            for (auto& n : midiEditor.notes) if (n.id == id) {
                n.fine = at % 16;
                n.durationMicro = duration;
                n.monitorUntil = e.renderTick + 1;
                n.monitorStopGeneration = e.stopGeneration;
                break;
            }
        }
        levelRecordRead.store(levelRead,std::memory_order_release);
        publishMidi();
    }
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        discardEmptyArrangerMidiTake();
    }
    const int undoRequest = pendingTakeUndo.exchange(0);
    if (undoRequest != 0) {
        // An undo during an active take ends recording before restoring the snapshot.
        if (recording.load()) recording.store(false);
        bool changed = false;
        { std::lock_guard<std::mutex> lock(editMutex);
          midiEditor.endRecordingTake();
          changed = midiEditor.undo(undoRequest > 0);
          if (changed) {
              if (page.load() == 2) prunePianoPadSelection();
              publishMidi();
          } }
        if (!changed) undoPatternStep(undoRequest > 0);
    }
    serviceExpansionBrowser();
    browserSearchController.service();
    sampleMatchController.service();
    servicePreview();
    serviceChopPreview();
    const auto files = std::atomic_load(&browserFiles);
    if (projectDeleteRequested.exchange(false)) notice.store(deleteSelectedProject() ? 1 : 2);
    if (projectCollectRequested.exchange(false)) {
        projectSaveProgress.store(5);
        const bool saved = saveProject(false, true);
        projectSaveProgress.store(-1);
        std::atomic_store(&projectOperationMessage, std::make_shared<const juce::String>(saved
            ? "COLLECTED: " + collectedProjectFolder.getFileName()
            : juce::String("COLLECT FAILED: STOP PLAYBACK AND CHECK MEDIA / SPACE")));
        projectOperationVisible.store(true);
        if (saved) scanProjects();
    }
    if (saveRequested.exchange(false)) {
        projectSaveProgress.store(5, std::memory_order_release);
        const bool saved=saveProject();
        if (!saved || !mixExportPreview.load()) finishProjectSave(saved);
    }
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        serviceMixExport();
    }
    if (projectNewRequested.exchange(false)) {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        if (resetEmptyProject()) {
            clearProjectRecovery();
            page.store(0);
            notice.store(0);
            std::atomic_store(&projectOperationMessage,
                std::make_shared<const juce::String>("New project created"));
            projectOperationVisible.store(true, std::memory_order_release);
        } else notice.store(2);
    }
    std::deque<BrowserAssignment> assignments;
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        assignments.swap(browserAssignments);
    }
    for (const auto& assignment : assignments) {
        bool loaded = false;
        if (assignment.pattern == activePattern.load()) {
            if (assignment.file.hasFileExtension("xpm")) {
                ExpansionRequest request;
                request.root = assignment.root;
                request.pack = keygroupPack(assignment.file, assignment.root);
                request.program = assignment.file;
                request.load = true;
                auto result = readExpansion(request);
                loaded = installKeygroup(unsigned(assignment.pad), assignment.pattern, std::move(result.keygroup));
            } else loaded = assignFile(unsigned(assignment.pad), assignment.file, true);
        }
        browserAssignmentNotice.store(loaded ? assignment.pad + 1 : -assignment.pad - 1);
        notice.store(loaded ? 3 : 2);
    }
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        if (auto request = std::exchange(audioClipImportRequest, std::nullopt);
            request && page.load() == 5 && browserForAudioTrack.load()) {
            const bool imported = importArrangerAudio(request->file, request->track, request->tick);
            notice.store(imported ? 3 : 2);
            if (imported) {
                requestFilePreview();
                browserForAudioTrack.store(false);
                page.store(7);
            }
        }
    }
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        serviceStemSeparation();
        smartKitController.service();
        generateController.service();
        serviceTempoHold();
        syncInstrumentInsertEditor();
        servicePitchKeyAnalysis();
        serviceXLandLoad();
        if (tuneAnalysis.valid() && tuneAnalysis.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            try {
                analyzedTune = tuneAnalysis.get();
            } catch (const std::exception&) {
                analyzedTune = {};
            }
        }
        serviceChopAssignment();
    }
    if (captureState.load(std::memory_order_acquire) == 3) {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        saveRecording();
        captureState.store(0, std::memory_order_release);
    }
    serviceEditHistory();
}

std::string OpenSamplApp::command(const std::string& action, const std::string& argument, Hardware&) {
    if (sdDiskPaused.load(std::memory_order_acquire)) return "ERR SD card access is active";
    if ((mixExportRequested.load() || mixExportActive.load()) && action != "os-export-status") {
        if (action == "os-stop") {
            mixExportCancel.store(true, std::memory_order_release);
            return "OK cancel requested";
        }
        return "ERR audio export in progress";
    }
    const auto files = std::atomic_load(&browserFiles);
    if (action == "os-midi") {
        std::istringstream args(argument);
        std::string op; args >> op;
        std::lock_guard<std::mutex> lock(editMutex);
        auto& e=midiEditor;
        struct PublishOnExit {
            OpenSamplApp* app;
            ~PublishOnExit() { app->publishMidi(); }
        } publish {this};
        if(op=="add") {int lane,pitch,start,length,velocity;
            if(!(args>>lane>>pitch>>start>>length>>velocity)) return "ERR add lane pitch tick length velocity";
            return "OK note " + std::to_string(e.add(lane,pitch,start,length,velocity,activePattern.load()));
        }
        if(op=="select") {int id; if(!(args>>id)) return "ERR select id"; e.selectOne(id); return "OK";}
        if(op=="region") {int a,b,lo,hi;if(!(args>>a>>b>>lo>>hi)) return "ERR region start end low high";e.selectRegion(a,b,lo,hi);return "OK";}
        if(op=="all") {for(auto& n:e.notes)n.selected=true;return "OK";}
        if(op=="clear-selection") {e.clearSelection();return "OK";}
        if(op=="copy") {e.copy();return "OK copied " + std::to_string(e.clipboard.size());}
        if(op=="paste") {e.paste(e.playhead);return "OK";}
        if(op=="playhead") {int tick;if(!(args>>tick))return "ERR playhead tick";e.playhead=std::max(0,tick);gridCursor.store(e.playhead);return "OK";}
        if(op=="nudge") {int ticks;if(!(args>>ticks))return "ERR nudge ticks";e.nudge(ticks);return "OK";}
        if(op=="resize") {int ticks;if(!(args>>ticks))return "ERR resize ticks";e.resize(ticks);return "OK";}
        if(op=="velocity") {int v;if(!(args>>v))return "ERR velocity 1..127";e.setVelocity(v);return "OK";}
        if(op=="strum") {int ticks,down=0;if(!(args>>ticks))return "ERR strum ticks [descending]";args>>down;e.strum(ticks,down!=0);return "OK";}
        if(op=="flip") {std::string axis;args>>axis;if(axis!="x"&&axis!="y"&&axis!="xy")return "ERR flip x|y|xy";e.flip(axis=="x"?midi_grid::Flip::X:axis=="y"?midi_grid::Flip::Y:midi_grid::Flip::XY);return "OK";}
        if(op=="chop") {int division;if(!(args>>division)||!midi_grid::Editor::grid(division))return "ERR chop 4|8|16|32|64";e.chop(division);return "OK";}
        if (op == "quantize") {
            std::string label;
            if (!(args >> label)) return "ERR quantize division";
            for (const int division : midi_grid::recordDivisions) {
                const auto choice = division ? std::to_string(midi_grid::divisionLabel(division)) +
                    (division < 0 ? "T" : "") : "0";
                if (label == choice) { setRecordGridTicks(division); return "OK"; }
            }
            return "ERR quantize division";
        }
        if(op=="key") {int root,scale;if(!(args>>root>>scale)||root<0||root>11||scale<0||scale>4)return "ERR key root(0..11) scale(0..4)";e.key=root;e.scale=static_cast<midi_grid::Scale>(scale);return "OK";}
        if(op=="randomize") {unsigned seed;int pitch,velocity,timing;if(!(args>>seed>>pitch>>velocity>>timing)||pitch<0||velocity<0||timing<0||pitch>127||velocity>127||timing>256)return "ERR randomize seed pitchRange velocityRange timingRange";e.randomize(seed,pitch,velocity,timing);return "OK";}
        if(op=="undo")return e.undo()?"OK":"ERR empty";
        if(op=="redo")return e.undo(true)?"OK":"ERR empty";
        if(op=="delete") {e.eraseSelected();return "OK";}
        if(op=="mode") {std::string mode;args>>mode;if(mode!="drum"&&mode!="piano")return "ERR mode drum|piano";gridMode.store(mode=="piano");return "OK";}
        if(op=="status")return "OK notes="+std::to_string(e.notes.size())+" playhead="+std::to_string(e.playhead);
        return "ERR midi operation";
    }
    if (action == "os-bank") {
        if (argument.size() != 1) return "ERR bank A..H";
        const char ch = char(std::toupper(static_cast<unsigned char>(argument[0])));
        if (ch < 'A' || ch > 'H') return "ERR bank A..H";
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        if (page.load() == 3 && !arrangerMixerOpen.load() &&
            !std::atomic_load(&sequenceInstruments[size_t(activePattern.load())]))
            selectPadMixerPad((ch - 'A') * 16);
        else { activeBank.store(ch - 'A'); selectedPad.store((ch - 'A') * 16); }
        return std::string("OK bank ") + ch;
    }
    if (action == "os-arrangement-owner") {
        // Explicit diagnostic switch only. Never change owners during transport,
        // capture or recording: the audio callback owns voices and transport.
        if (argument != "legacy" && argument != "arrangement")
            return "ERR usage: os-arrangement-owner legacy|arrangement";
        if (playing.load(std::memory_order_acquire) || recording.load(std::memory_order_acquire)
            || captureState.load(std::memory_order_acquire) != 0)
            return "ERR stop playback and capture before changing owner";
        if (argument == "arrangement") {
            if (!typedArrangementSyncOk.load(std::memory_order_acquire)
                || arrangementBridge.snapshots.revision() <= 0)
                return "ERR no valid arrangement snapshot";
            if (!opensampl_arrangement::queueStoppedHandoff(arrangementBridge, double(bpm.load(std::memory_order_acquire))))
                return "ERR arrangement command queue full or invalid tempo";
            stopGeneration.fetch_add(1, std::memory_order_release);
            typedArrangementEnabled.store(true, std::memory_order_release);
            return "OK owner=arrangement (experimental)";
        }
        if (!arrangementBridge.submit({opensampl_arrangement::TransportCommandType::Stop}))
            return "ERR arrangement command queue full";
        typedArrangementEnabled.store(false, std::memory_order_release);
        stopGeneration.fetch_add(1, std::memory_order_release);
        return "OK owner=legacy";
    }
    if (action == "os-arrangement-status") {
        // Read-only diagnostics: never switches playback ownership from the
        // existing sampler or accesses mutable arrangement objects.
        return "OK owner=" + std::string(typedArrangementEnabled.load(std::memory_order_acquire) ? "arrangement" : "legacy")
            + " sync=" + std::string(typedArrangementSyncOk.load(std::memory_order_acquire) ? "valid" : "invalid")
            + " successful_syncs=" + std::to_string(typedArrangementSyncRevision.load(std::memory_order_acquire))
            + " published=" + std::to_string(arrangementBridge.snapshots.revision())
            + " applied=" + std::to_string(arrangementBridge.snapshots.acknowledgedRevision());
    }
    if (action == "os-audio-perf") {
        const uint64_t budgetUs = uint64_t(audio_frames) * 1000000ULL / uint64_t(audio_rate);
        return "OK callbacks=" + std::to_string(callbackCount.load(std::memory_order_relaxed))
            + " peak_us=" + std::to_string(callbackPeakUs.load(std::memory_order_relaxed))
            + " budget_us=" + std::to_string(budgetUs)
            + " over_budget=" + std::to_string(callbackOverBudget.load(std::memory_order_relaxed))
            + " voice_limit=" + std::to_string(maxActiveVoices)
            + " peak_voices=" + std::to_string(peakPolyphony.load(std::memory_order_relaxed))
            + " voice_steals=" + std::to_string(voiceLimitSteals.load(std::memory_order_relaxed));
    }
    if (action == "os-mix-probe") {
        if (argument == "on" || argument == "off")
            mixProbeEnabled.store(argument == "on", std::memory_order_relaxed);
        else if (!argument.empty())
            return "ERR usage: os-mix-probe [on|off]";
        return "OK enabled=" + std::to_string(mixProbeEnabled.load(std::memory_order_relaxed))
            + " frames=" + std::to_string(mixProbeFrames.load(std::memory_order_relaxed))
            + " clamped=" + std::to_string(mixProbeClampedFrames.load(std::memory_order_relaxed))
            + " master_in_peak=" + std::to_string(mixProbeMasterInputPeak.load(std::memory_order_relaxed))
            + " pre_clamp_peak=" + std::to_string(mixProbeOutputPeak.load(std::memory_order_relaxed));
    }
    if (action == "os-mix-profile") {
        const auto count = mixProfileSamples.load(std::memory_order_relaxed);
        std::string result = "OK samples=" + std::to_string(count);
        const char* stages[] = {"voices_and_instrument_fx", "track_and_submix_fx", "master_fx"};
        for (size_t i = 0; i < mixProfileTotalNs.size(); ++i) {
            result += " " + std::string(stages[i]) + "_avg_ns="
                + std::to_string(mixProfileTotalNs[i].load(std::memory_order_relaxed) / std::max(1u, count))
                + " " + stages[i] + "_peak_ns=" + std::to_string(mixProfilePeakNs[i].load(std::memory_order_relaxed));
        }
        return result;
    }
    if (action == "os-audio-stages") {
        // Control thread only: format read-only snapshots of lock-free counters.
        // stage peak values are independent maxima, not additive per-callback timings.
        std::string result = "OK";
        constexpr const char* pathNames[2] = {"legacy", "typed"};
        constexpr const char* stageNames[3] = {"setup", "dsp", "post"};
        for (unsigned path = 0; path < 2; ++path) {
            const auto count = pathCallbackCount[path].load(std::memory_order_relaxed);
            result += " " + std::string(pathNames[path]) + "_callbacks=" + std::to_string(count);
            for (unsigned stage = 0; stage < 3; ++stage) {
                const std::string name = std::string(pathNames[path]) + "_" + stageNames[stage];
                result += " " + name + "_peak_us=" + std::to_string(stagePeakUs[path][stage].load(std::memory_order_relaxed));
                result += " " + name + "_total_us=" + std::to_string(stageTotalUs[path][stage].load(std::memory_order_relaxed));
            }
        }
        return result;
    }
    if (action == "os-export-status") {
        if (mixExportRequested.load() || mixExportActive.load()) return "OK exporting";
        const auto result = std::atomic_load(&mixExportResult);
        return result ? result->toStdString() : "OK idle";
    }
    if (action == "os-export") {
        if (!argument.empty() && argument != "tracks") return "ERR os-export [tracks]";
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        if (page.load() != 7 || mixExportRequested.load() || mixExportActive.load())
            return "ERR open the Arranger and stop any export";
        alignedExport.store(argument == "tracks", std::memory_order_relaxed);
        mixExportCancel.store(false, std::memory_order_release);
        mixExportRequested.store(true, std::memory_order_release);
        return "OK export queued";
    }
    if (action == "os-usb-host-status" || action == "os-usb-mouse-host-status") {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        std::string result = "OK " + std::string(usbHost.status());
        for (const auto& device : usbHost.devices())
            result += "\n" + device.address + "  " + device.type + "  " + device.name;
        return result;
    }
    if (action == "os-mouse-status") {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        return usbMouseConnected ? "OK connected " + std::to_string(mouseX) + " " + std::to_string(mouseY)
                                 : "OK disconnected";
    }
    if (action == "os-status") return "OK bpm=" + tempoText(bpm.load()).toStdString() + " bank=" + std::string(1, char('A' + activeBank.load())) + " pattern=" + std::to_string(activePattern.load()+1) + " files=" + std::to_string(files->size()) + " capture=" + std::to_string(captureState.load() == 1) + " song=" + std::to_string(songMode.load());
    if (action == "os-rescan") { scanBrowser(); return "OK files=" + std::to_string(std::atomic_load(&browserFiles)->size()); }
    if (action == "os-pitch") {
        std::istringstream args(argument); int pad = 0, semitones = 0; std::string extra;
        if (!(args >> pad >> semitones) || (args >> extra) || pad < 1 || pad > 16 || semitones < -24 || semitones > 24)
            return "ERR pitch: pad semitones(-24..24)";
        slots[size_t(activeBank.load()*16 + pad-1)].pitch.store(semitones);
        typedDrumParametersDirty.store(true, std::memory_order_release); return "OK pitch";
    }
    if (action == "os-reverse" || action == "os-loop") {
        std::istringstream args(argument); int pad = 0; std::string state, extra;
        if (!(args >> pad >> state) || (args >> extra) || pad < 1 || pad > 16 || (state != "on" && state != "off"))
            return "ERR usage: pad(1..16) on|off";
        auto& slot = slots[size_t(activeBank.load()*16 + pad - 1)];
        (action == "os-reverse" ? slot.reverse : slot.loop).store(state == "on");
        typedDrumParametersDirty.store(true, std::memory_order_release);
        return "OK " + action;
    }
    if (action == "os-browser-open") return browserEnter() ? "OK opened" : "ERR not a directory";
    if (action == "os-browser-back") return browserBack() ? "OK back" : "ERR at sources";
    if (action == "os-browser-home") { browserDirectory = juce::File(); browserRoot = juce::File(); scanBrowser(); return "OK sources"; }
    if (action == "os-browse") {
        try { const int index = std::stoi(argument); if (index < 1 || size_t(index) > files->size()) return "ERR file range"; browserIndex.store(index-1); return "OK " + (*files)[size_t(index-1)].getFileName().toStdString(); }
        catch (...) { return "ERR file index"; }
    }
    if (action == "os-assign") {
        try { const int pad = std::stoi(argument); if (pad < 1 || pad > 16 || !browserSelectedAudio()) return "ERR pad/file"; return assignFile(unsigned(activeBank.load()*16 + pad-1), (*files)[std::min(size_t(std::max(0, browserIndex.load())), files->size()-1)]) ? "OK assigned" : "ERR load audio"; }
        catch (...) { return "ERR pad"; }
    }
    if (action == "os-chop") {
        try { const int pad = std::stoi(argument); return pad >= 1 && pad <= 16 && chopSample(unsigned(activeBank.load()*16 + pad-1)) ? "OK chopped" : "ERR chop"; }
        catch (...) { return "ERR chop"; }
    }
    if (action == "os-input-source") {
        if (argument.empty()) {
            return std::string("OK source=") + arrangerInputNames[size_t(arrangerInputSource.load())] +
                " route_failed=" + (arrangerInputRouteFailed.load() ? "1" : "0") +
                " usb=" + arrangerUsbInput.json();
        }
        if (captureState.load(std::memory_order_acquire) != 0) return "ERR capture busy";
        for (const auto source : arrangerInputChoices) {
            if (argument == arrangerInputNames[size_t(source)]) {
                arrangerInputSourceRequest.store(int(source), std::memory_order_release);
                return "OK input source requested";
            }
        }
        return "ERR use os-input-source off|line|line-left|line-right|mic|usb|interface";
    }
    if (action == "os-capture") {
        if (argument == "start") { if (captureState.load() != 0) return "ERR capture busy"; capturedFrames.store(0); captureState.store(1, std::memory_order_release); return "OK capture started"; }
        if (argument == "stop") return requestCaptureStop() ? "OK saving pending" : "ERR not recording";
        return "ERR capture start|stop";
    }
    if (action == "os-song") { if (argument == "on") songMode.store(true); else if (argument == "off") songMode.store(false); else return "ERR song on|off"; return "OK song"; }
    if (action == "os-song-set") {
        std::istringstream args(argument); int bar=0, pat=0;
        if (!(args >> bar >> pat) || bar < 1 || bar > 16 || pat < 1 || pat > 128) return "ERR song-set bar pattern";
        song[size_t(bar-1)].store(uint8_t(pat-1)); songLength.store(std::max(songLength.load(), bar)); return "OK song-set";
    }
    if (action == "os-fx") {
        std::istringstream args(argument); std::string which; float value = -1;
        if (!(args >> which >> value) || !std::isfinite(value) || value < 0 || value > 1) return "ERR fx drive|cutoff 0..1";
        if (which == "drive") drive.store(value); else if (which == "cutoff") cutoff.store(value); else return "ERR fx name";
        return "OK fx";
    }
    if (action == "os-project-rescan") { scanProjects(); return "OK projects=" + std::to_string(std::atomic_load(&projectFiles)->size()); }
    if (action == "os-project-list") {
        scanProjects();
        std::string result = "OK";
        for (const auto& f : *std::atomic_load(&projectFiles)) result += "\n" + f.getFileName().toStdString();
        return result;
    }
    if (action == "os-project-select") {
        try {
            const int index = std::stoi(argument);
            const auto projects = std::atomic_load(&projectFiles);
            if (index < 1 || size_t(index) > projects->size()) return "ERR project index";
            projectIndex.store(index-1);
            return "OK selected " + (*projects)[size_t(index-1)].getFileName().toStdString();
        } catch (...) { return "ERR project index"; }
    }
    if (action == "os-project-name") {
        const juce::String name = juce::String::fromUTF8(argument.c_str()).trim();
        if (name.isEmpty() || name.length() > 64 || name.containsAnyOf("/\\")) return "ERR project name";
        projectNameDraft = name;
        return "OK project name";
    }
    if (action == "os-project-collect")
        return saveProject(false, true) ? "OK " + collectedProjectFolder.getFullPathName().toStdString() : "ERR collect";
    if (action == "os-save") return saveProject() ? "OK saved" : "ERR save";
    if (action == "os-load") {
        if (!loadProject()) return "ERR load";
        page.store(7, std::memory_order_release);
        playlistMode.store(true, std::memory_order_release);
        return "OK loaded";
    }
    if (action == "os-play" && typedArrangementEnabled.load(std::memory_order_acquire)) {
        if (!typedArrangementSyncOk.load(std::memory_order_acquire)) return "ERR arrangement sync invalid";
        if (!opensampl_arrangement::queuePlayAtTempo(arrangementBridge, double(bpm.load(std::memory_order_acquire))))
            return "ERR arrangement command queue full or invalid tempo";
        return "OK arrangement playing";
    }
    if (action == "os-stop" && typedArrangementEnabled.load(std::memory_order_acquire)) {
        if (!arrangementBridge.submit({opensampl_arrangement::TransportCommandType::Stop}))
            return "ERR arrangement command queue full";
        silenceMixFxRequested.store(true, std::memory_order_release);
        return "OK arrangement stopped";
    }
    if (action == "os-play") { playing.store(false); currentStep.store(0); songPosition.store(0); midiAbsoluteTick.store(0); midiTick.store(0); playing.store(true); return "OK playing"; }
    if (action == "os-stop") { stopMonitorRequested.store(true, std::memory_order_relaxed); silenceMixFxRequested.store(true, std::memory_order_release); playing.store(false); recording.store(false); { std::lock_guard<std::mutex> lock(editMutex); midiEditor.endRecordingTake(); } currentStep.store(0); songPosition.store(0); midiAbsoluteTick.store(0); midiTick.store(0); stopGeneration.fetch_add(1, std::memory_order_release); return "OK stopped"; }
    if (action == "os-pattern") {
        try { const int number = std::stoi(argument); if (number < 1 || number > 128) return "ERR pattern range"; chooseSequence(number - 1); return "OK pattern"; }
        catch (...) { return "ERR pattern"; }
    }
    if (action == "os-step") {
        std::istringstream args(argument); int pad = 0, step = 0, velocity = 0;
        if (!(args >> pad >> step >> velocity) || pad < 1 || pad > 16 || step < 1 || step > 16 || velocity < 0 || velocity > 127) return "ERR step: pad step velocity";
        historySteps[size_t(activePattern.load())].reset();
        patterns[size_t(activePattern.load())][size_t(activeBank.load()*16 + pad - 1)][size_t(step - 1)].store(uint8_t(velocity));
        return "OK step";
    }
    if (action == "os-clear-pattern") {
        historySteps[size_t(activePattern.load())].reset();
        for (auto& lane : patterns[size_t(activePattern.load())]) for (auto& step : lane) step.store(0);
        return "OK cleared";
    }
    if (action == "os-bpm") {
        try {
            size_t parsed = 0;
            const double tempo = std::stod(argument, &parsed);
            if (parsed != argument.size() || !std::isfinite(tempo)) return "ERR bpm";
            if (tempo < 30.0 || tempo > 300.0) return "ERR bpm range";
            bpm.store(float(std::round(tempo * 100.0) / 100.0));
            return "OK bpm";
        } catch (...) { return "ERR bpm"; }
    }
    return {};
}
