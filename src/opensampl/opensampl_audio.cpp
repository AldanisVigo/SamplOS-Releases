// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/flexer_patterns.h"
#include "opensampl/harmony_progressions.h"
#include "dsp/scoped_flush_to_zero.h"
#include "opensampl/arranger_input_capture.h"
#include "opensampl/shared_fx_drive.h"
#include "opensampl/shared_fx_limiter.h"
#include "opensampl/shared_fx_processor.h"
#include "opensampl/shared_fx_time.h"
#include "opensampl/shared_compressor.h"
#include "opensampl/sample_pad_playback.h"
#include "opensampl/arrangement_playback_handoff.h"
#include <cstdio>
#include <cstring>

using opensampl_scales::levelScales;
using opensampl_scales::levelPitchOffset;
using opensampl_scales::levelScaleSemitone;

namespace routing = opensampl_routing;
namespace harmony = opensampl_harmony;
using harmony::selectedProgression;
using routing::flexerMixerChannel;
using opensampl_flexer::flexerPatterns;

namespace {
constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);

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

void OpenSamplApp::render(const AudioBlock& input, AudioBlock& output) {
    opensampl_knob_fx::ExternalFx::setEffectTransport({});
    // Recursive filters and pitch detection can decay into subnormal floats.
    // Flush those inaudible values on the render thread to avoid CPU spikes.
    const dsp::ScopedFlushToZero noDenormals;
    usbTracksActive = false;
    if (clearPadLfoClocks.exchange(false, std::memory_order_acquire)) {
        for (auto& kit : padLfoClocks) kit.fill({});
    }
    if (studioMode.load(std::memory_order_acquire)) {
        output.fill(0);
        return;
    }
    // Scope guard also records the typed-arranger early-return path.
    // Timings measure processing cost, not kernel-reported XRUN counts.
    struct CallbackTiming {
        OpenSamplApp& app;
        AudioBlock& output;
        std::chrono::steady_clock::time_point begin {std::chrono::steady_clock::now()};
        ~CallbackTiming() {
            app.rollingAudio.push(output.data(), audio_frames);
            // Measure the final stereo output for the hardware meter, including
            // the typed arrangement's early-return path. No locks or allocation.
            float l = 0.f, r = 0.f;
            constexpr float scale = 1.f / 2147483647.f;
            for (size_t i = 0; i < output.size(); i += 2) {
                l = std::max(l, std::abs(float(output[i]) * scale));
                r = std::max(r, std::abs(float(output[i + 1]) * scale));
            }
            app.hardwareMasterPeakL.store(std::max(l, app.hardwareMasterPeakL.load(std::memory_order_relaxed) * .82f), std::memory_order_relaxed);
            app.hardwareMasterPeakR.store(std::max(r, app.hardwareMasterPeakR.load(std::memory_order_relaxed) * .82f), std::memory_order_relaxed);
            const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - begin).count();
            const auto us = static_cast<uint64_t>(std::max<int64_t>(0, elapsed));
            app.callbackCount.fetch_add(1, std::memory_order_relaxed);
            auto peak = app.callbackPeakUs.load(std::memory_order_relaxed);
            while (us > peak && !app.callbackPeakUs.compare_exchange_weak(
                peak, us, std::memory_order_relaxed, std::memory_order_relaxed)) {}
            const uint64_t budgetUs = uint64_t(audio_frames) * 1000000ULL / uint64_t(audio_rate);
            if (us >= budgetUs) app.callbackOverBudget.fetch_add(1, std::memory_order_relaxed);
        }
    } callbackTiming {*this, output};
    // Profiling timestamps are taken only at stage boundaries. No allocations,
    // locks, or text formatting are performed on the audio thread.
    using ProfileClock = std::chrono::steady_clock;
    auto stageStart = ProfileClock::now();
    auto recordStage = [&](unsigned path, unsigned stage) {
        const auto now = ProfileClock::now();
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(now - stageStart).count();
        const uint64_t us = static_cast<uint64_t>(std::max<int64_t>(0, elapsed));
        stageTotalUs[path][stage].fetch_add(us, std::memory_order_relaxed);
        auto peak = stagePeakUs[path][stage].load(std::memory_order_relaxed);
        while (us > peak && !stagePeakUs[path][stage].compare_exchange_weak(
            peak, us, std::memory_order_relaxed, std::memory_order_relaxed)) {}
        stageStart = now;
    };
    // A cleared pad must stop legacy voices even when the typed renderer owns output.
    const int clearedPad = clearPadStop.exchange(-1, std::memory_order_acq_rel);
    if (clearedPad >= 0 && clearedPad < 128) {
        for (auto& voice : voices) if (voice.pad == unsigned(clearedPad)) voice.active = false;
        for (auto pending = activeExtendedPadBuses; pending; pending &= pending - 1) {
            const auto index = unsigned(__builtin_ctzll(pending));
            if (extendedPadBuses[index].pad == clearedPad) {
                extendedPadBuses[index].release(extendedPadFx);
                activeExtendedPadBuses &= ~(uint64_t(1) << index);
            }
        }
    }
    const bool stoppedThisBlock = silenceMixFxRequested.exchange(false, std::memory_order_acquire);
    if (stoppedThisBlock) {
        mixFxStopped = true;
        for (auto& bus : extendedPadBuses) if (bus.pad >= 0) bus.release(extendedPadFx);
        activeExtendedPadBuses = 0;
        if (stopMonitorRequested.exchange(false, std::memory_order_acq_rel)) stopMonitorUntilActivity = true;
        opensampl_knob_fx::reset(knobFxMaster);
        opensampl_knob_fx::reset(knobFxPads);
        for (auto& track : knobFxTrackPads) opensampl_knob_fx::reset(track);
        knobFxTrackTail = {};
        knobFxTailTracks = 0;
        knobFxPrevious = {};
        knobFxReleaseBlocks = {};
        for (auto& chain : arrangerChannelFx) chain.clearTails();
        for (auto& bus : instrumentMixerBuses) {
            if (bus.sequence < 0) continue;
            bus.chain.clearTails();
            bus.tail = 0;
            bus.sequence = -1;
            bus.left = bus.right = 0.f;
        }
        if (stopMonitorUntilActivity || !arrangerInputMonitor.load(std::memory_order_relaxed)) arrangerInputFx.clearTails();
        for (auto& pad : insertTimeState) for (auto& slot : pad) {
            if (const auto state = std::atomic_load(&slot)) {
                state->timeHistory = 0;
                state->lowL = state->lowR = 0.f;
            }
        }
        eq6State = {};
        postPadHasSignal.fill(false);
        insertGateState = {};
        insertDeEsserState = {};
        for (auto& value : arrangerPeakL) value.store(0.f, std::memory_order_relaxed);
        for (auto& value : arrangerPeakR) value.store(0.f, std::memory_order_relaxed);
        for (auto& value : arrangerBusPeakL) value.store(0.f, std::memory_order_relaxed);
        for (auto& value : arrangerBusPeakR) value.store(0.f, std::memory_order_relaxed);
        for (auto& value : padPlayhead) value.store(-1.f, std::memory_order_relaxed);
        if (stopMonitorUntilActivity || !arrangerInputMonitor.load(std::memory_order_relaxed) ||
            arrangerInputMute.load(std::memory_order_relaxed)) {
            arrangerInputPeakL.store(0.f, std::memory_order_relaxed);
            arrangerInputPeakR.store(0.f, std::memory_order_relaxed);
        }
        previewAudioVoice = std::atomic_load(&previewPublished);
        previewPlaying = false;
        previewTailFrames = 0;
        previewLast = {};
    }
    if (!stoppedThisBlock && playing.load(std::memory_order_relaxed)) mixFxStopped = false;
    namespace external = opensampl_knob_fx;
    const auto externalMasterInserts = [&] {
        external::ExternalFx::Inserts inserts {};
        for (size_t slot = 0; slot < inserts.size(); ++slot) {
            const int type = arrangerChannelFxType[32][slot].load(std::memory_order_relaxed);
            if (external::externalInsertType(type) &&
                !arrangerChannelFxBypass[32][slot].load(std::memory_order_relaxed))
                inserts[slot] = {type, arrangerChannelFxMix[32][slot].load(std::memory_order_relaxed)};
        }
        return inserts;
    }();
    const bool externalMixerFx = externalKnobFx.active(externalMasterInserts);
    const auto externalTracks = externalKnobFx.rackState();
    const bool transportPlaying = playing.load(std::memory_order_relaxed);
    // Both playback engines and the input use the same insert controls.
    using InsertType = opensampl_input_fx::Type;
    const auto snapshotInsert = [&](opensampl_input_fx::Slot& slot, size_t ch, size_t fx,
                                    const std::atomic<float>& amount, const std::atomic<float>& mix,
                                    const std::atomic<bool>& bypass) {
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
    };
    const auto snapshotChannelInserts = [&] {
        for (size_t ch = 0; ch < arrangerChannelFx.size(); ++ch) {
            if (ch == 33) continue; // The input has its own chain.
            auto& chain = arrangerChannelFx[ch];
            chain.transportPlaying = transportPlaying;
            for (size_t fx = 0; fx < chain.slots.size(); ++fx) {
                auto& slot = chain.slots[fx];
                const int type = arrangerChannelFxType[ch][fx].load(std::memory_order_relaxed);
                slot.type = static_cast<InsertType>(opensampl_fx::normalizeArrangerEffect(type));
                opensampl_input_fx::ExternalFrameInsert plugin;
                if (ch < external::ExternalFx::trackCount && type && slot.type == InsertType::Off)
                    plugin = externalKnobFx.rackInsert(externalTracks.get(), ch, fx, type);
                chain.setExternalInsert(fx, plugin);
                if (slot.type != InsertType::Off || plugin.process)
                    snapshotInsert(slot, ch, fx, arrangerChannelFxAmount[ch][fx],
                                   arrangerChannelFxMix[ch][fx], arrangerChannelFxBypass[ch][fx]);
            }
        }
    };
    // Exclusive ownership boundary: typed arrangement OR legacy sampler.
    // Never run both sequencers in one callback (duplicate notes). This flag
    // remains disabled until the control thread has published a valid snapshot.
    levelAudioOwner.store(typedArrangementEnabled.load(std::memory_order_relaxed) ? 1 : 0, std::memory_order_relaxed);
    if (typedArrangementEnabled.load(std::memory_order_acquire) && !sequenceArrangerMonitoring()) {
        if (mixFxStopped) {
            arrangementBridge.commands.drain(arrangementBridge.transport);
            if (!arrangementBridge.transport.isPlaying()) {
                output.fill(0);
                mixBrowserPreview(output.data(), audio_frames);
                return;
            }
            mixFxStopped = false;
        }
        snapshotChannelInserts();
        ++instrumentMixerBlock;
        for (auto pending = activeExtendedPadBuses; pending; pending &= pending - 1) {
            const auto index = unsigned(__builtin_ctzll(pending));
            auto& bus = extendedPadBuses[index];
            if (!bus.typed || bus.block + 1 < instrumentMixerBlock) {
                bus.release(extendedPadFx);
                activeExtendedPadBuses &= ~(uint64_t(1) << index);
            }
        }
        recordStage(1, 0); // typed setup / channel snapshots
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
        if (externalMixerFx) {
            std::array<float, audio_frames> left, right;
            constexpr float fullScale = 2147483647.f;
            for (size_t frame = 0; frame < audio_frames; ++frame) {
                left[frame] = float(output[2 * frame]) / fullScale;
                right[frame] = float(output[2 * frame + 1]) / fullScale;
            }
            externalKnobFx.process(externalMasterInserts, left.data(), right.data(), audio_frames,
                                   effectTempo, playing.load(std::memory_order_relaxed));
            for (size_t frame = 0; frame < audio_frames; ++frame) {
                output[2 * frame] = int32_t(std::clamp(left[frame], -.95f, .95f) * fullScale);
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

        recordStage(1, 1); // typed DSP
        mixBrowserPreview(output.data(), audio_frames);
        recordStage(1, 2); // typed preview/post
        pathCallbackCount[1].fetch_add(1, std::memory_order_relaxed);
        return;
    }

    // Drain arrangement STOP commands even while legacy owns output. Otherwise a
    // queued Play could survive a switch back and unexpectedly resume later.
    arrangementBridge.commands.drain(arrangementBridge.transport);

    // STOP is processed on the audio thread, avoiding races with voice playback.
    // Discard triggers already pending at the moment STOP was pressed.
    const unsigned requestedStop = stopGeneration.load(std::memory_order_acquire);
    const int64_t vocalStart = arrangerVocalStartTick.exchange(-1, std::memory_order_acq_rel);
    const bool startingVocal = vocalStart >= 0 && captureState.load(std::memory_order_acquire) == 1;
    const int64_t seek = arrangerSeekTick.exchange(-1, std::memory_order_acq_rel);
    const auto looperForBlock = std::atomic_load(&looperTake);
    const bool startingLooperArrangement = looperForBlock && playing.load(std::memory_order_acquire) &&
        looperForBlock->arrangementStartPending.exchange(false, std::memory_order_acq_rel);
    const int64_t position = startingVocal ? vocalStart :
        startingLooperArrangement ? looperForBlock->arrangementTick : seek;
    const bool midiOutputStopped = requestedStop != lastStopGeneration;
    if (midiOutputStopped || position >= 0) {
        lastStopGeneration = requestedStop;
        // STOP may still be pending when the performer presses REC and strikes
        // the first 16 Levels chord before the next audio callback. Do not
        // erase that newly queued performance while acknowledging old STOP.
        // Normal STOP (no new recording) still flushes all pending gestures.
        const bool restartedLevelsTake = page.load(std::memory_order_relaxed) == 9 &&
            recording.load(std::memory_order_acquire) && playing.load(std::memory_order_acquire);
        if (!restartedLevelsTake) {
            levelHitMask = 0;
            for (auto& heldPad : levelsPadHeld) heldPad.store(false, std::memory_order_release);
            levelGestureRead.store(levelGestureWrite.load(std::memory_order_acquire), std::memory_order_release);
        }
        ratchetPadArmed.fill(false);
        stolenVoiceTailCount = 0;
        for (auto& voice : voices) {
            if (voice.externalNote >= 0) finishVoiceRecording(voice);
            voice.active = false;
            opensampl_knob_fx::ExternalFx::stopInstrument(voice.pluginVoice);
        }
        const bool restartingMidiTake = recording.load(std::memory_order_acquire) &&
            playing.load(std::memory_order_acquire) && playlistMode.load(std::memory_order_relaxed);
        for (unsigned pad = 0; pad < 128; ++pad) {
            const unsigned pending = trigger[pad].load(std::memory_order_acquire);
            if (!restartingMidiTake || midiTakePadTrigger[pad].load(std::memory_order_relaxed) != pending)
                lastTrigger[pad] = pending;
            meterPeakL[pad].store(0.0f, std::memory_order_relaxed);
            meterPeakR[pad].store(0.0f, std::memory_order_relaxed);
            for (int fx = 0; fx < padInsertSlots; ++fx) {
                insertFilterL[pad][size_t(fx)] = 0.0f;
                insertFilterR[pad][size_t(fx)] = 0.0f;
                insertLimiterEnvelope[pad][size_t(fx)] = 0.0f;
            }
        }
        filterL = 0.0f;
        filterR = 0.0f;
        midiPhase = 0.0;
        // The surface has already published the start position when PLAY or
        // REC follows a pending STOP. Only a seek owns a new position here.
        if (position >= 0 || !playing.load(std::memory_order_acquire)) {
            const int64_t target = std::max<int64_t>(0, position);
            midiTick.store(int(target % projectBarTicks()), std::memory_order_relaxed);
            midiAbsoluteTick.store(target, std::memory_order_relaxed);
        }
        if (position >= 0) {
            auto expected = position;
            pendingMidiTakeSeek.compare_exchange_strong(expected, -1, std::memory_order_release,
                                                       std::memory_order_relaxed);
        }
        transportWasPlaying = false;
        countInBeats = 0;
        // The external transport's first pulse is already the downbeat.
        sequenceRecordReady.store(midiClockRunning.load(std::memory_order_acquire) &&
                                  playing.load(std::memory_order_acquire), std::memory_order_release);
        countInGraceWindow.store(false, std::memory_order_release);
        countInRemaining.store(0, std::memory_order_relaxed);
        beatFramesLeft = 0.0;
        clickSamplesLeft = 0;
    }
    if (startingVocal) arrangerVocalPositioned.store(true, std::memory_order_release);
    if (mixExportStart.exchange(false, std::memory_order_acquire))
        playing.store(true, std::memory_order_release);
    const bool exportForBlock = mixExportActive.load(std::memory_order_acquire) &&
        mixExportFramesLeft.load(std::memory_order_acquire) != 0 &&
        playing.load(std::memory_order_relaxed);
    const bool previewForBlock = exportForBlock && mixExportPreview.load(std::memory_order_relaxed);
    const int bounceTrack = exportForBlock ? mixExportTrack.load(std::memory_order_relaxed) : -1;
    const uint32_t bounceSelectionMask = bounceTrack >= 0 ? mixBounceTracks.load(std::memory_order_relaxed) : 0;
    const uint32_t bounceTracks = bounceTrack >= 0 && !bounceSelectionMask ?
        uint32_t(1) << bounceTrack : bounceSelectionMask;
    uint32_t bounceKeyTracks = 0;
    const bool groupBounce = (bounceTracks & (bounceTracks - 1)) != 0;
    float groupPeak = 0.f;
    AudioBlock bouncedAudio;
    if (exportForBlock && mixExportCancel.load(std::memory_order_acquire)) {
        playing.store(false, std::memory_order_release);
        mixExportFramesLeft.store(0, std::memory_order_release);
    }
    const bool alignedForBlock = exportForBlock && alignedExport.load(std::memory_order_relaxed) &&
        mixExportFramesLeft.load(std::memory_order_relaxed) != 0;
    if (alignedForBlock) alignedWriter.clearBlock();
    // Cut the previous chop audition at the audio-block boundary. Never
    // mutate Voice objects on the surface/MIDI thread.
    const unsigned auditionSerial = manualAuditionSerial.load(std::memory_order_acquire);
    if (auditionSerial != lastManualAuditionSerial) {
        lastManualAuditionSerial = auditionSerial;
        const int keep = manualAuditionPad.load(std::memory_order_relaxed);
        const int bank = activeBank.load(std::memory_order_relaxed);
        for (int i = 0; i < 16; ++i) {
            const unsigned pad = unsigned(bank * 16 + i);
            if (int(pad) != keep) voices[pad].active = false;
        }
    }
    const auto blockTime = std::chrono::duration_cast<std::chrono::nanoseconds>(callbackTiming.begin.time_since_epoch()).count();
    const auto outRoute = midiOutRoute.load(std::memory_order_acquire);
    const auto outChannel = midiOutChannel.load(std::memory_order_acquire);
    const bool liveOut = liveMidiOutEnabled.load(std::memory_order_acquire) &&
        outRoute != MidiRoute::Off && !exportForBlock;
    const int livePage = page.load(std::memory_order_relaxed);
    const bool livePadPage = livePage == 0 || livePage == 2 || livePage == 7;
    const int liveLevelMode = livePage == 9 ? levelsMode.load(std::memory_order_relaxed) : -1;
    const int livePattern = activePattern.load(std::memory_order_relaxed);
    const auto liveBase = midiOutLiveFrame;
    midiOutLiveFrame += audio_frames;
    const auto outputTime = [&](unsigned frame) {
        return blockTime + int64_t(midiOutLatencyFrames + frame) * 1'000'000'000 / audio_rate;
    };
    const auto liveWhen = outputTime(0);
    if (outRoute != midiOutRenderRoute || outChannel != midiOutRenderChannel || midiOutputStopped) {
        midiNoteOutput.reset();
        midiOutRenderRoute = outRoute;
        midiOutRenderChannel = outChannel;
    } else if (midiOutRenderLive && (!liveOut || liveLevelMode != midiOutLevelMode || livePattern != midiOutLivePattern)) {
        midiNoteOutput.releaseLive(liveWhen);
    }
    midiOutRenderLive = liveOut;
    midiOutLevelMode = liveLevelMode;
    midiOutLivePattern = livePattern;
    if (midiOutRenderPlaying && (position >= 0 || !playing.load(std::memory_order_relaxed))) {
        midiNoteOutput.releaseSequence(liveWhen);
        midiOutRenderPlaying = false;
    }
    const bool readyOut = !exportForBlock && outRoute != MidiRoute::Off &&
        (liveOut || playing.load(std::memory_order_relaxed));
    midiOutReadyConfig.store(readyOut ? unsigned(outRoute) * 32 + outChannel : 0, std::memory_order_release);
    if (liveOut) {
        midiNoteOutput.releaseLiveDue(liveBase, liveWhen);
        for (unsigned key = 0; key < levelsPadHeld.size(); ++key) {
            const unsigned owner = opensampl_midi_link::NoteOutput::padOwners + key;
            if (midiNoteOutput.hasOwner(owner) &&
                (liveLevelMode < 0 || !levelsPadHeld[key].load(std::memory_order_acquire)))
                midiNoteOutput.releaseOwner(owner, liveWhen);
        }
    }

    const int repeatDivisionForBlock = activeNoteRepeatDivision();
    const bool normalPadRepeat = repeatDivisionForBlock > 0 && page.load(std::memory_order_relaxed) != 9;
    const bool repeatTransportRunning = playing.load(std::memory_order_relaxed) &&
        (!arrangerCapture.load(std::memory_order_relaxed) || arrangerVocalPositioned.load(std::memory_order_relaxed));
    for (unsigned pad = 0; pad < 128; ++pad) {
        const unsigned event = trigger[pad].load(std::memory_order_acquire);
        const bool livePadHeld = liveOut && livePadPage && held[pad].load(std::memory_order_acquire);
        if (liveOut && !livePadHeld && midiNoteOutput.hasOwner(pad))
            midiNoteOutput.releaseOwner(pad, liveWhen);
        if (event != lastTrigger[pad]) {
            lastTrigger[pad] = event;
            // An active repeat uses the transport scheduler for its initial
            // strike as well, including count-in, to avoid a doubled attack.
            if (!(normalPadRepeat && (repeatTransportRunning || held[pad].load(std::memory_order_relaxed)))) {
                const int track = playlistMode.load(std::memory_order_relaxed) ? liveUsbTrack() : -1;
                const int pitch = triggerPitch[pad].load(std::memory_order_relaxed);
                if (liveOut && livePadPage && (event & 0xffu)) {
                    const int note = pitch < 0 ? -pitch - 1 : midi_grid::drum_key_for_pad(int(pad)) + pitch - 60;
                    midiNoteOutput.releaseOwner(pad, liveWhen);
                    if (livePadHeld) midiNoteOutput.hold(pad, note, int(event & 0xffu), liveWhen);
                    else midiNoteOutput.liveStrike(note, int(event & 0xffu), liveBase + audio_rate / 100, liveWhen);
                }
                // The instrument editor encodes an absolute MIDI note in the
                // negative range. Positive pitches retain the sampler mapping.
                startVoice(pad, event & 0xffu, false, pitch < 0 ? 60 : pitch, 0, 0,
                           track, track >= 0 ? activePattern.load(std::memory_order_relaxed) : -1,
                           0, false, pitch < 0 ? -pitch - 1 : -1);
            }
        }
    }
    renderExternalMidi(mixExportActive.load(std::memory_order_relaxed));
    // 16 Levels schedules independent hits; source pads set to Mono choke prior hits.
    auto scheduleLevelGesture = [&](const LevelGesture& gesture, int maxGrid = midi_grid::microticks_per_bar,
                                    bool firstRepeat = false) {
        levelAudioGestures.fetch_add(1, std::memory_order_relaxed);
        const int mode = gesture.mode;
        const int key = std::clamp(gesture.key, 0, 15);
        const int velocity = std::clamp(gesture.velocity, 1, 127);
        const float tempo = (playlistMode.load() || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(audibleSequence());
        const double quarterFrames = double(audio_rate) * 60.0 / double(tempo);
        const int root = levelsRoot.load(std::memory_order_relaxed);
        // Keep the next free slot and only visit pending hits in the callback.
        bool firstStrike = true;
        bool firstMidiTone = true;
        auto schedule = [&](double frames, int pitch, int vel, int duration) {
            const uint64_t free = ~levelHitMask;
            if (!free) return;
            const size_t index = size_t(__builtin_ctzll(free));
            auto& hit = levelHits[index];
            hit = {frames, pitch, std::clamp(vel,1,127), duration, firstStrike && mode != 3 && mode != 4 && mode != 5, mode == 6, mode == 5, mode == 6 ? key : -1};
            hit.physicalKey = key;
            hit.followPad = mode == 0 || mode == 1;
            hit.pitchedPad = mode == 0 || mode == 3;
            hit.quantizeOffset = int(std::lround(frames * 1024.0 / quarterFrames));
            hit.maxGrid = maxGrid;
            hit.firstRepeat = firstRepeat;
            hit.mode = mode;
            hit.press = gesture.press ? gesture.press : levelsPadPress[size_t(key)].load(std::memory_order_relaxed);
            hit.delayed = frames > 0.0;
            hit.firstTone = firstMidiTone && !hit.delayed;
            if (hit.firstTone) firstMidiTone = false;
            hit.repeating = firstRepeat || maxGrid < midi_grid::microticks_per_bar;
            levelHitMask |= uint64_t(1) << index;
            firstStrike = false;
        };
        static constexpr int chords[][4] = {
            {0,4,7,-1},{0,3,7,-1},{0,4,7,11},{0,3,7,10},
            {0,5,7,-1},{0,4,7,9},{0,3,6,-1},{0,4,8,-1},
            {0,7,12,-1},{0,3,7,12},{0,4,7,12},{0,5,9,-1},
            {0,3,6,9},{0,4,7,10},{0,3,7,11},{0,5,7,10}
        };
        if (mode == 0) {
            const auto& scale = levelScales[levelsPitchScale.load(std::memory_order_relaxed)];
            schedule(0, 60 + root + 12 * levelsOctave.load(std::memory_order_relaxed) + levelPitchOffset(scale, key),
                     fullLevelEnabled.load(std::memory_order_relaxed) ? 127 : velocity, -1);
        }
        else if (mode == 1) schedule(0, 60, 8 + key * 119 / 15, -1);
        else if (mode == 2) {
            // Ratchet is a momentary roll. The per-frame audio scheduler below
            // generates hits only while the physical pad remains held.
        } else if (mode == 3) {
            schedule(0, 60 + root + 12 * levelsOctave.load(std::memory_order_relaxed) + levelScaleSemitone(levelsScale.load(std::memory_order_relaxed), key),velocity,-1);
        } else if (mode == 4) {
            for (int n=0;n<4;++n) if (chords[key][n]>=0)
                schedule(0,60+root+12 * levelsOctave.load(std::memory_order_relaxed)+chords[key][n],velocity,-1);
        } else if (mode == 5) {
            // Pads 1–8 are the supplied chords. Pads 9–16 raise each chord's root.
            const auto& progression = selectedProgression(
                progressionGenre.load(std::memory_order_relaxed),
                progressionIndex.load(std::memory_order_relaxed));
            const int slot = key % 8;
            if (slot >= progression.count) return;
            const auto& chord = harmony::chords[progression.chords[slot]];
            std::array<int, 6> intervals {};
            std::copy_n(chord.intervals, chord.count, intervals.begin());
            if (key >= 8) {
                intervals[0] += 12;
                for (int i = 1; i < chord.count && intervals[i - 1] > intervals[i]; ++i)
                    std::swap(intervals[i - 1], intervals[i]);
            }
            int chordRoot = 60 + root + 12 * levelsOctave.load(std::memory_order_relaxed) + chord.root;
            while (chordRoot + intervals[chord.count - 1] > 127) chordRoot -= 12;

            const double strumFrames = double(audio_rate) * 0.180 *
                double(std::clamp(gesture.strum, 0, 127)) / 127.0;
            const bool down = progressionStrumDown.load(std::memory_order_relaxed);
            for (int tone = 0; tone < chord.count; ++tone) {
                const int order = down ? chord.count - 1 - tone : tone;
                schedule(strumFrames * double(order) / double(chord.count - 1),
                         chordRoot + intervals[tone], velocity, -1);
            }
        } else if (mode == 6) {
            // Sixteen distinct one-bar rhythmic masks, including straight,
            // offbeat, syncopated, and fills. Pad selection changes the mask.
            static constexpr unsigned masks[16] = {
                0x1111,0x5555,0xffff,0xaaaa,0x9249,0x2492,0x3333,0xcccc,
                0x8888,0x2222,0x4924,0x8421,0x0f0f,0xf0f0,0x5a5a,0xf777
            };
            for (int step=0;step<16;++step) if (masks[key] & (1u<<step))
                schedule(quarterFrames*double(step)/4.0,60,velocity,128);
            levelLoopKey = key;
            levelLoopFrames = quarterFrames * 4.0;
        }
    };
    unsigned gestureRead = levelGestureRead.load(std::memory_order_relaxed);
    const unsigned gestureEnd = levelGestureWrite.load(std::memory_order_acquire);
    while (gestureRead != gestureEnd) {
        const LevelGesture gesture = levelGestures[gestureRead % levelGestureCapacity];
        ++gestureRead;
        levelGestureRead.store(gestureRead, std::memory_order_release);
        // A released pattern pad must not queue a bar of future strikes.
        if (gesture.mode == 6 && levelsHeldPattern.load(std::memory_order_acquire) != gesture.key) continue;
        scheduleLevelGesture(gesture);
    }
    const int capture = captureState.load(std::memory_order_acquire);
    // A stop request is acknowledged at the audio callback boundary, after the
    // previous callback has finished writing. Never reset the buffer mid-callback.
    if (capture == 2) captureState.store(3, std::memory_order_release);
    bool capturing = capture == 1;
    const bool captureArrangerForBlock = capturing && arrangerCapture.load(std::memory_order_relaxed);
    size_t takeFrames = capturing ? capturedFrames.load(std::memory_order_relaxed) : 0;
    const size_t padTakeLimit = std::min(captureBuffer.size() / 2, size_t(audio_rate) * 30);
    std::array<int16_t, audio_frames * 2> streamBlock;
    size_t streamFrames = 0;
    bool padTakeFinished = false;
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
    const auto inputSource = arrangerInputSource.load(std::memory_order_acquire);
    const bool padRecorderActive = page.load(std::memory_order_relaxed) == 6 &&
        rollingCapture.recording() && captureState.load(std::memory_order_relaxed) <= 1;
    // The built-in mic can feed back through the speaker. Only the IN
    // channel's explicit monitor switch may route it to the output.
    const bool autoMonitor = padRecorderActive && inputSource != ArrangerInputSource::Mic;
    const bool inputMonitorEnabled = (arrangerInputMonitor.load(std::memory_order_relaxed) || autoMonitor) &&
        !arrangerInputMute.load(std::memory_order_relaxed);
    const bool arpMode = page.load(std::memory_order_relaxed) == 9 &&
        levelsMode.load(std::memory_order_relaxed) == levelsArpMode;
    const int arpRate = noteRepeatDivision.load(std::memory_order_relaxed);
    const bool arpHeld = arpMode && std::any_of(levelsPadHeld.begin(), levelsPadHeld.end(),
        [](const auto& pad) { return pad.load(std::memory_order_relaxed); });
    if (!arpHeld) lastArpPad = -1;
    const bool idleRepeat = !exportForBlock && !repeatTransportRunning &&
        (arpHeld || (normalPadRepeat && std::any_of(held.begin(), held.end(),
            [](const auto& pad) { return pad.load(std::memory_order_relaxed); })));
    if (!idleRepeat) {
        idleRepeatPhase = 0.0;
        idleRepeatTick = 0;
    }
    const bool trackMidiActive = !exportForBlock && (playlistMode.load(std::memory_order_relaxed) || sequenceArrangerMonitoring()) &&
        playing.load(std::memory_order_relaxed) &&
        std::any_of(arrangerTrackMidi.begin(), arrangerTrackMidi.end(), [](const auto& route) {
            return opensampl_midi_link::TrackRoute(unsigned(route.load(std::memory_order_relaxed))).destination() != 0;
        });
    const bool mixHasActivity = survivingVoices || startingVocal || exportForBlock || idleRepeat ||
        trackMidiActive || (readyOut && playing.load(std::memory_order_relaxed)) || levelHitMask != 0 || flexerPad.load(std::memory_order_relaxed) >= 0 ||
        (inputMonitorEnabled && (!stopMonitorUntilActivity || padRecorderActive));
    if (startingLooperArrangement || (mixFxStopped && !stoppedThisBlock && mixHasActivity))
        mixFxStopped = false;
    if (!mixFxStopped) stopMonitorUntilActivity = false;
    // A published take can arrive before the surface has started transport.
    // Only capture it after this callback has applied its Arranger seek.
    const auto loopTake = exportForBlock || (looperForBlock &&
        looperForBlock->arrangementStartPending.load(std::memory_order_relaxed)) ? nullptr : looperForBlock;
    const auto loopState = loopTake ? loopTake->state.load(std::memory_order_relaxed) : LooperState::Paused;
    const bool loopCountIn = loopState == LooperState::CountIn;
    const bool arrangerLoopCountIn = loopCountIn && loopTake->arrangementTick >= 0;
    const bool looperArrangement = loopTake && loopTake->arrangementTick >= 0 &&
        loopState != LooperState::Paused && playing.load(std::memory_order_relaxed);
    const bool renderLoop = loopTake && (loopState != LooperState::Paused ||
        loopTake->undoRequested.load(std::memory_order_relaxed) || loopTake->exportFreeze.load(std::memory_order_relaxed));
    const bool resampleLooperInstrument = renderLoop && looperResampleInstrument.load(std::memory_order_acquire);
    const int looperInstrumentSequence = resampleLooperInstrument ? activePattern.load(std::memory_order_relaxed) : -1;
    const auto looperInstrument = resampleLooperInstrument
        ? std::atomic_load(&sequenceInstruments[size_t(looperInstrumentSequence)]) : nullptr;
    const bool monitorLooper = !exportForBlock &&
        !(padRecorderActive && inputSource == ArrangerInputSource::Mic) &&
        !looperResampleInstrument.load(std::memory_order_relaxed) && looperMonitor.load(std::memory_order_relaxed) &&
        (looperOpen.load(std::memory_order_relaxed) || renderLoop);
    const bool processLooper = renderLoop || monitorLooper;
    const bool loopClickOn = renderLoop && loopState != LooperState::Paused &&
        metronomeEnabled.load(std::memory_order_relaxed);
    const bool looperOwnsClick = !exportForBlock &&
        (looperOpen.load(std::memory_order_relaxed) || loopClickOn || loopCountIn);
    const bool tickLooper = renderLoop;
    const bool monitorForBlock = (!stopMonitorUntilActivity || padRecorderActive) && inputMonitorEnabled && !monitorLooper;
    const bool recordWetForBlock = arrangerRecordWet.load(std::memory_order_relaxed);
    const bool processInputFx = monitorForBlock || (capturing && recordWetForBlock);
    if (mixFxStopped && !capturing && !monitorForBlock && !processLooper) {
        const float lfoTempo = (playlistMode.load() || sequenceArrangerMonitoring()) ? bpm.load() : tempoForSequence(audibleSequence());
        sampleLfoFrame += audio_frames;
        sampleLfoBeats += double(audio_frames) * lfoTempo / (60. * audio_rate);
        sampleEqAnalyzerCursor = 0;
        sampleEqAnalyzerWrite.store(0, std::memory_order_release);
        padLimiterReduction.store(0.f, std::memory_order_relaxed);
        output.fill(0);
        mixBrowserPreview(output.data(), audio_frames);
        return;
    }
    // Refresh the free pool once per block, not for every chord tone.
    // All voice mutations and these masks belong to the audio thread.
    idleMidiVoiceMask = {0, 0};
    for (unsigned i = 128; i < 256; ++i) {
        if (!voices[i].active)
            idleMidiVoiceMask[(i - 128) / 64] |= uint64_t(1) << ((i - 128) % 64);
    }
    // Lazy per-block EQ coefficient cache: only pads with audible voices
    // pay for dB conversion. Newly scheduled voices are handled too.
    std::array<std::array<float, 3>, 128> voiceEqGains{};
    std::array<bool, 128> voiceEqReady{};
    // Cache insert parameters once per audio block. Previously every active
    // voice reloaded four insert slots for every rendered sample frame.
    // Snapshots also keep an insert configuration consistent within a block.
    struct VoiceInsertSnapshot {
        int type;
        float amount, wet;
        const InsertCoeffs* prepared;
        std::array<float, 3> timeExtras;
        opensampl_fx::AdvancedControls advanced {};
        opensampl_input_fx::ExternalFrameInsert plugin;
    };
    std::array<uint8_t, 128> voiceInsertMask{}, postInsertMask{}, extendedPadMask{};
    std::array<bool, 128> postAdvancesInSilence {};
    std::array<uint8_t, 128> externalPadMask {};
    std::array<std::array<VoiceInsertSnapshot, padInsertSlots>, 128> voiceInsertSnapshot;
    const auto liveKit = std::atomic_load(&playbackInsertKits[size_t(activePattern.load(std::memory_order_relaxed))]);
    for (unsigned pad = 0; pad < 128; ++pad) {
        for (size_t fx = 0; fx < padInsertSlots; ++fx) {
            if (!insertEnabled[pad][fx].load(std::memory_order_relaxed)) continue;
            auto& state = voiceInsertSnapshot[pad][fx];
            state.type = insertType[pad][fx].load(std::memory_order_relaxed);
            state.amount = insertAmount[pad][fx].load(std::memory_order_relaxed);
            state.wet = insertMix[pad][fx].load(std::memory_order_relaxed);
            if (external::externalInsertType(state.type) && state.wet > 0.f) {
                state.plugin = externalKnobFx.rackInsert(externalTracks.get(),
                    external::ExternalFx::firstPad + pad, fx, state.type);
                if (state.plugin.process) externalPadMask[pad] |= uint8_t(1u << fx);
            }
            if (state.type >= 11 && state.type <= 17) {
                postInsertMask[pad] |= uint8_t(1u << fx);
                if (state.type != 11 && state.type != 15) postAdvancesInSilence[pad] = true;
            } else if (state.type >= 1 && state.type <= 10) voiceInsertMask[pad] |= uint8_t(1u << fx);
            else if (opensampl_fx::extendedPadEffect(state.type)) {
                extendedPadMask[pad] |= uint8_t(1u << fx);
                for (size_t i = 0; i < state.advanced.size(); ++i)
                    state.advanced[i] = eq6Params[pad][fx][i].load(std::memory_order_relaxed);
            }
            const int type = state.type;
            if (type < 4 || (type > 6 && type < 10) || (type > 15 && type != 17)) continue;
            PadInsertAssignment key;
            key.type = type;
            key.amount = state.amount;
            if (type == 15) {
                for (size_t i = 0; i < key.eq.size(); ++i)
                    key.eq[i] = eq6Params[pad][fx][i].load(std::memory_order_relaxed);
            } else if (type != 10) {
                const size_t count = type >= 11 ? 3 : type == 4 ? 5 : type == 5 ? 3 : 4;
                for (size_t i = 0; i < count; ++i)
                    key.extra[i] = insertExtra[pad][fx][i].load(std::memory_order_relaxed);
                std::copy_n(key.extra.begin(), state.timeExtras.size(), state.timeExtras.begin());
            }
            const auto matches = [&](const PadInsertAssignment& other) {
                if (type != other.type || key.amount != other.amount) return false;
                if (type == 15) return key.eq == other.eq;
                if (type == 10) return true;
                const size_t count = type >= 11 ? 3 : type == 4 ? 5 : type == 5 ? 3 : 4;
                return std::equal(key.extra.begin(), key.extra.begin() + count, other.extra.begin());
            };
            const auto* saved = liveKit ? &(*liveKit)[pad][fx] : nullptr;
            if (saved && saved->prepared && matches(*saved)) {
                state.prepared = saved->prepared.get();
            } else {
                // Live command/automation updates can precede publication.
                // Rebuild only the changed slot and reuse it on later buffers.
                auto& cache = liveInsertCache[pad][fx];
                if (!matches(cache.key)) {
                    cache.key = key;
                    cache.coefficients = preparePadInsert(key);
                }
                state.prepared = &cache.coefficients;
            }
        }
    }

    const auto refreshExtendedBus = [&](auto& bus, const InsertKit* kit) {
        const auto pad = size_t(bus.pad);
        bus.tailLength = int(audio_rate / 20);
        for (size_t fx = 0; fx < bus.slots.size(); ++fx) {
            auto& setting = bus.slots[fx];
            const auto* saved = kit ? &(*kit)[pad][fx] : nullptr;
            const auto& live = voiceInsertSnapshot[pad][fx];
            setting.type = saved ? (saved->enabled ? saved->type : 0) :
                (extendedPadMask[pad] & (1u << fx) ? live.type : 0);
            if (!opensampl_fx::extendedPadEffect(setting.type)) {
                setting.type = 0;
                extendedPadFx.release(setting.instance);
                continue;
            }
            setting.amount = saved ? saved->amount : live.amount;
            setting.mix = saved ? saved->mix : live.wet;
            if (saved) std::copy_n(saved->eq.begin(), setting.controls.size(), setting.controls.begin());
            else setting.controls = live.advanced;
            bus.tailLength = std::max(bus.tailLength, opensampl_fx::extendedPadTailFrames(setting.type, float(audio_rate)));
        }
    };
    // Checkpoint 160: compact, allocation-free per-pad voice controls.
    // Capture once per callback rather than reloading atomics for each voice
    // on every output frame. Reciprocals avoid per-voice divisions.
    struct VoicePadControl {
        float attack, decay, sustain, release, gain, pan, stretch;
        float fadeIn, fadeOut;
        bool loop, gated;
    };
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

    // Filter coefficients depend only on the fixed device sample rate.
    // Keep them out of the inner voice-by-frame loop.
    const float voiceEqLowCoeff = std::min(1.0f, 1570.8f / float(audio_rate));
    const float voiceEqHighCoeff = std::min(1.0f, 21991.1f / float(audio_rate));
    const int duckSource = motherDuckySource.load(std::memory_order_relaxed);
    const std::array<uint64_t, 2> duckTargets {{
        motherDuckyTargets[0].load(std::memory_order_relaxed), motherDuckyTargets[1].load(std::memory_order_relaxed)
    }};
    const int duckTrackSource = duckSource >= duckTrackSourceBase ? duckSource - duckTrackSourceBase : -1;
    const uint32_t duckTrackTargets = motherDuckyTrackTargets.load(std::memory_order_relaxed);
    const bool duckActive = duckSource >= 0 && (duckTargets[0] || duckTargets[1] || duckTrackTargets) &&
        motherDuckyEnabled.load(std::memory_order_relaxed) && !mixFxStopped;
    const float duckDepth = float(motherDuckyDepth.load(std::memory_order_relaxed)) / 127.f;
    const float duckColor = motherDuckyColor.load(std::memory_order_relaxed) * (1.f / 127.f);
    const float duckAttack = 1000.f / (float(audio_rate) * (1.f + motherDuckyAttack.load(std::memory_order_relaxed) * (49.f / 127.f)));
    const float duckRelease = 1000.f / (float(audio_rate) * (20.f + motherDuckyRelease.load(std::memory_order_relaxed) * (980.f / 127.f)));
    const auto duckTarget = [&](unsigned pad) {
        return int(pad) != duckSource && (duckTargets[pad / 64] & (uint64_t(1) << (pad % 64)));
    };
    if (!duckActive) {
        motherDuckyEnvelope = motherDuckyPreviousPeak = motherDuckyColorSlew = 0.f;
        motherDuckyMasterGuard = 1.f;
    }
    std::array<float,128> blockPeakL {}, blockPeakR {};
    const int meteredInstrument = activePattern.load(std::memory_order_relaxed);
    float instrumentBlockL = 0.f, instrumentBlockR = 0.f;
    int instrumentDisplayBus = -1;
    const bool instrumentFxAnalyzing = page.load(std::memory_order_relaxed) == 3 &&
        !arrangerMixerOpen.load(std::memory_order_relaxed) && mixerInserts.load(std::memory_order_relaxed) &&
        arrangerFxDetailOpen.load(std::memory_order_relaxed);
    const int instrumentAnalyzedSlot = std::clamp(arrangerChannelFxSlot.load(std::memory_order_relaxed), 0, inputSlotCount - 1);
    const bool trackFxAnalyzing = page.load(std::memory_order_relaxed) == 3 &&
        arrangerMixerOpen.load(std::memory_order_relaxed) && arrangerInputInsertsOpen.load(std::memory_order_relaxed) &&
        arrangerFxDetailOpen.load(std::memory_order_relaxed);
    const int visualChannel = trackFxAnalyzing ? arrangerMixerChannel.load(std::memory_order_relaxed) : -1;
    const int visualIndex = visualChannel >= 0 && visualChannel != 32 &&
        visualChannel <= routing::lastMixerChannel && visualChannel != flexerMixerChannel
        ? int(routing::fxIndex(visualChannel)) : -1;
    arrangerInputFx.visualizedSlot = visualChannel == 32 ?
        std::clamp(arrangerInputFxSlot.load(std::memory_order_relaxed), 0, inputSlotCount - 1) : -1;
    for (size_t ch = 0; ch < arrangerChannelFx.size(); ++ch)
        arrangerChannelFx[ch].visualizedSlot = int(ch) == visualIndex ? instrumentAnalyzedSlot : -1;
    const auto showsSpectrum = [](int type) {
        return type == 1 || type == 5 || type == 9 || type == opensampl_fx::arrangerNotchEffect ||
            type == opensampl_fx::arrangerBandPassEffect || type == opensampl_fx::arrangerAutoFilterEffect;
    };
    const auto meterInstrument = [&](int sequence, float l, float r) {
        if (sequence != meteredInstrument) return;
        instrumentBlockL = std::max(instrumentBlockL, std::abs(l));
        instrumentBlockR = std::max(instrumentBlockR, std::abs(r));
    };
    float compInput = 0.f, compOutput = 0.f, compReduction = 0.f;
    // Snapshot state once per callback, not for every sample.
    std::array<std::array<std::shared_ptr<FxTimeState>,padInsertSlots>,128> timeStates;
    for (unsigned pad = 0; pad < 128; ++pad) {
        for (unsigned mask = postInsertMask[pad]; mask; mask &= mask - 1) {
            const size_t fx = size_t(__builtin_ctz(mask));
            const int type = voiceInsertSnapshot[pad][fx].type;
            if (type >= 12 && type <= 14) timeStates[pad][fx] = std::atomic_load(&insertTimeState[pad][fx]);
        }
    }
    // Snapshot UI-owned atomics once per buffer. DSP state never crosses threads.
    for (size_t fx = 0; fx < arrangerInputFx.slots.size(); ++fx) {
        auto& slot = arrangerInputFx.slots[fx];
        const int type = arrangerInputFxType[fx].load(std::memory_order_relaxed);
        slot.type = static_cast<InsertType>(opensampl_fx::normalizeArrangerEffect(type));
        if (slot.type != InsertType::Off)
            snapshotInsert(slot, 33, fx, arrangerInputFxAmount[fx], arrangerInputFxMix[fx], arrangerInputFxBypass[fx]);
    }
    snapshotChannelInserts();
    ++instrumentMixerBlock;
    for (auto pending = activeExtendedPadBuses; pending; pending &= pending - 1) {
        const auto i = unsigned(__builtin_ctzll(pending));
        if (extendedPadBuses[i].typed) {
            extendedPadBuses[i].release(extendedPadFx);
            activeExtendedPadBuses &= ~(uint64_t(1) << i);
        }
    }
    for (auto pending = activeExtendedPadBuses; pending; pending &= pending - 1) {
        auto& bus = extendedPadBuses[size_t(__builtin_ctzll(pending))];
        const auto kit = bus.saved && bus.sequence >= 0 && bus.sequence < 128
            ? std::atomic_load(&playbackInsertKits[size_t(bus.sequence)]) : nullptr;
        refreshExtendedBus(bus, kit.get());
        bus.block = instrumentMixerBlock;
    }
    const bool followMidiClock = midiClockEnabled.load(std::memory_order_acquire) && !exportForBlock;
    const auto clockSample = followMidiClock ? midiClock.read() : opensampl_midi_link::ClockSnapshot{};
    const auto syncTempo = clockSample.renderTempo(blockTime, midiRenderTick.load(std::memory_order_relaxed));
    const double projectTempo = syncTempo > 0. ? clockSample.tempo() : bpm.load(std::memory_order_relaxed);
    if (processLooper) prepareLooperFx(float(projectTempo), externalTracks.get());
    const bool sequenceMonitorForBlock = !exportForBlock && !looperArrangement && sequenceArrangerMonitoring() &&
        !playlistMode.load(std::memory_order_relaxed);
    const float effectTempo = float(syncTempo > 0. || playlistMode.load() || sequenceMonitorForBlock || mixExportActive.load()
        ? projectTempo : tempoForSequence(audibleSequence()));
    const auto rackHasSignal = [](const opensampl_instruments::MixerInserts& rack) {
        return std::any_of(rack.begin(), rack.end(), [](const auto& insert) {
            return insert.type && !insert.bypass && insert.mix > 0.f;
        });
    };
    const auto configureInstrumentBus = [&](InstrumentMixerBus& bus, const opensampl_instruments::MixerInserts& rack) {
        bus.configuredBlock = instrumentMixerBlock;
        bus.chain.tempo = effectTempo;
        for (size_t i = 0; i < rack.size(); ++i) {
            loadInstrumentFxSlot(bus.chain.slots[i], rack[i]);
            if (rack[i].bypass || rack[i].mix <= 0.f) continue;
            const auto& state = bus.chain.states[i];
            unsigned needed = 0;
            if (rack[i].type == opensampl_fx::arrangerPitchEffect && !state.pitch.isPrepared()) needed |= 1u;
            if (opensampl_fx::needsAdvancedHistory(rack[i].type) && !state.advanced.delayReady()) needed |= 2u;
            if (needed) bus.prepare[i].fetch_or(needed, std::memory_order_release);
        }
        bus.chain.setSidechainFrame(&arrangerSidechainFrame);
        bus.chain.updateEqCoefficients(float(audio_rate));
        const bool hasTail = std::any_of(rack.begin(), rack.end(), [](const auto& slot) {
            return !slot.bypass && slot.mix > 0.f &&
                (slot.type == int(opensampl_input_fx::Type::Delay) || slot.type == int(opensampl_input_fx::Type::Reverb) ||
                 opensampl_fx::isAdvancedDelay(slot.type) || slot.type == opensampl_fx::arrangerConvolutionEffect ||
                 slot.type == opensampl_fx::arrangerSpringReverbEffect ||
                 slot.type == opensampl_fx::arrangerPitchEffect);
        });
        unsigned tail = hasTail ? 3 * audio_rate : 64;
        for (const auto& slot : rack) {
            if (slot.bypass || slot.mix <= 0.f || !opensampl_fx::isAdvancedDelay(slot.type)) continue;
            const float seconds = slot.advanced[1] >= .5f
                ? opensampl_fx::delayDivision(slot.amount).quarterNotes * 60.f / effectTempo
                : opensampl_fx::freeDelaySeconds(slot.amount);
            tail = std::max(tail, unsigned(seconds * 1.5f * float(audio_rate)) + 3 * audio_rate);
        }
        bus.tailFrames = tail;
    };
    uint32_t activeInstrumentBuses = 0;
    for (size_t i = 0; i < instrumentMixerBuses.size(); ++i) {
        auto& bus = instrumentMixerBuses[i];
        if (!bus.tail) continue;
        const auto current = std::atomic_load(&sequenceInstruments[size_t(bus.sequence)]);
        if (current && rackHasSignal(current->mixerInserts)) {
            configureInstrumentBus(bus, current->mixerInserts);
            activeInstrumentBuses |= uint32_t(1) << i;
        } else {
            bus.chain.clearTails();
            bus.sequence = -1;
            bus.tail = 0;
        }
    }
    arrangerInputFx.tempo = effectTempo;
    for (auto& chain : arrangerChannelFx) chain.tempo = effectTempo;
    if (processInputFx) arrangerInputFx.updateEqCoefficients(float(audio_rate));
    arrangerSidechainSources = processInputFx ? arrangerInputFx.sidechainSources : 0;
    if (extendedPadFx.hasSidechain()) arrangerSidechainSources |= ~uint32_t(0);
    if (processLooper) arrangerSidechainSources |= looperFx.sidechainSources | looperInputFx.sidechainSources;
    arrangerSidechainFrame.fill(0.f);
    if (!mixFxStopped || processLooper) {
        for (auto& chain : arrangerChannelFx) {
            chain.updateEqCoefficients(float(audio_rate));
            arrangerSidechainSources |= chain.sidechainSources;
        }
    }
    const auto songClips = !looperArrangement && !arrangerCapture.load(std::memory_order_relaxed) &&
        classicSongOpen.load(std::memory_order_relaxed) && !mixExportActive.load()
        ? std::atomic_load(&classicSongPlayback) : nullptr;
    const auto playback = std::atomic_load(&playlistPlayback);
    const auto& playbackClips = playback->clips;
    const bool playlistModeForBlock = exportForBlock || looperArrangement || (!songClips && playlistMode.load(std::memory_order_relaxed));
    // The selected sequence keeps its own loop and recording destination while
    // the Arranger supplies the backing tracks on the same quarter-note clock.
    const bool arrangerForBlock = playlistModeForBlock || sequenceMonitorForBlock;
    if (sequenceArrangerWasActive && !arrangerForBlock) {
        for (size_t track = 0; track < arrangerTrackCount; ++track) arrangerChannelFx[track].clearTails();
        for (size_t bus = routing::legacyFxChannels; bus < arrangerChannelFx.size(); ++bus)
            arrangerChannelFx[bus].clearTails();
    }
    sequenceArrangerWasActive = sequenceMonitorForBlock;
    const auto midiNotesForBlock = std::atomic_load(&midiPlayback);
    const int sequenceOutTrack = playlistModeForBlock ? playlistTrack.load(std::memory_order_relaxed) : -1;
    std::array<opensampl_midi_link::TrackRoute, arrangerTrackCount> trackMidi {};
    uint32_t activeMidiTracks = 0;
    const bool arrangerMidiPlaying = arrangerForBlock && !exportForBlock && playing.load(std::memory_order_relaxed);
    const bool anyMidiSolo = arrangerMidiPlaying && std::any_of(arrangerSolo.begin(), arrangerSolo.end(),
        [](const auto& soloed) { return soloed.load(std::memory_order_relaxed); });
    for (size_t track = 0; track < trackMidi.size(); ++track) {
        auto& config = trackMidi[track];
        config = opensampl_midi_link::TrackRoute(unsigned(arrangerTrackMidi[track].load(std::memory_order_relaxed)));
        const bool audible = arrangerMidiPlaying && allowsPattern(arrangerTrackType(int(track))) &&
            !arrangerMuted[track].load(std::memory_order_relaxed) &&
            (!anyMidiSolo || arrangerSolo[track].load(std::memory_order_relaxed));
        const unsigned destination = audible ? config.destination() : 0;
        if (destination != arrangerMidiRenderRoute[track] || midiOutputStopped || position >= 0)
            arrangerMidiNotes[track].reset();
        arrangerMidiRenderRoute[track] = destination;
        arrangerMidiReady[track].store(destination, std::memory_order_release);
        if (destination) activeMidiTracks |= uint32_t(1) << track;
    }
    const auto trackPlaysLocally = [&](int track) { return track < 0 || trackMidi[size_t(track)].local(); };
    const bool sequenceOut = outRoute != MidiRoute::Off && !exportForBlock &&
        sequenceOutTrack < arrangerTrackCount && playing.load(std::memory_order_relaxed) &&
        (sequenceOutTrack < 0 || (trackMidi[size_t(sequenceOutTrack)].mode == opensampl_midi_link::TrackRoute::Global &&
         !arrangerMuted[size_t(sequenceOutTrack)].load(std::memory_order_relaxed) &&
         (!anyMidiSolo || arrangerSolo[size_t(sequenceOutTrack)].load(std::memory_order_relaxed))));
    if (midiOutRenderPlaying && (!sequenceOut || sequenceOutTrack != midiOutRenderTrack))
        midiNoteOutput.releaseSequence(liveWhen);
    midiOutRenderPlaying = sequenceOut;
    midiOutRenderTrack = sequenceOutTrack;
    int64_t midiOutWhen = 0;
    uint64_t midiOutTick = 0;
    int midiOutDurationLimit = midi_grid::max_record_microticks;
    const auto sendSequencedNote = [&](int track, int pitch, int velocity, int duration) {
        const auto end = midiOutTick + uint64_t(std::clamp(duration, 1, midiOutDurationLimit));
        if (track >= 0 && (activeMidiTracks & (uint32_t(1) << track)))
            arrangerMidiNotes[size_t(track)].strike(pitch, velocity, end, midiOutWhen);
        else if (sequenceOut && track == sequenceOutTrack)
            midiNoteOutput.strike(pitch, velocity, end, midiOutWhen);
    };
    const int swing = swingPercent.load(std::memory_order_relaxed);
    const bool straight = swing == midi_grid::straight_swing;
    const bool livePadErase = !exportForBlock && !playlistModeForBlock &&
        !songMode.load(std::memory_order_relaxed) && page.load(std::memory_order_relaxed) == 0 &&
        eraseHeld.load(std::memory_order_relaxed) && !shiftHeld.load(std::memory_order_relaxed);
    const auto noteAtTick = [straight, swing](const midi_grid::Note& note, int tick,
                                             uint64_t renderedTick, uint64_t generation) {
        const int onset = note.start * 16 + note.fine;
        if (straight) return onset == tick && !note.alreadyMonitored(renderedTick, generation);
        constexpr int pair = midi_grid::swing_pair_microticks;
        if (onset / pair != tick / pair) return false;
        const int swungOnset = onset - onset % pair + midi_grid::swing_phase(onset % pair, swing);
        if (swungOnset != tick) return false;
        const auto delay = uint64_t(swungOnset - onset);
        return !note.alreadyMonitored(renderedTick - std::min(renderedTick, delay), generation);
    };
    std::array<int, 128> repeatedPitches;
    repeatedPitches.fill(-1);
    uint64_t repeatRenderTick = 0, repeatClipId = 0;
    int repeatedPattern = -1;
    const auto triggerMidiNotes = [&](int pattern, int tick, int track, uint64_t clipId, uint64_t renderedTick,
                                      int64_t songSegmentStart = -1) {
        if (pattern < 0 || size_t(pattern) >= midiNotesForBlock->byPattern.size()) return false;
        const auto& onsets = midiNotesForBlock->byPattern[size_t(pattern)];
        const int pair = tick / midi_grid::swing_pair_microticks;
        auto onset = std::lower_bound(onsets.begin(), onsets.end(), pair,
                                      [](const auto& note, int value) { return note.pair < value; });
        for (; onset != onsets.end() && onset->pair == pair; ++onset) {
            const auto& note = midiNotesForBlock->notes[onset->noteIndex];
            if (note.lane < 0 || note.lane >= 128) continue;
            // When overdubbing an existing hit, the live strike already
            // sounded at this boundary. Leave the stored note unchanged.
            if (renderedTick == repeatRenderTick && pattern == repeatedPattern && clipId == repeatClipId &&
                !note.chop.active() && repeatedPitches[size_t(note.lane)] == note.pitch) continue;
            if (noteAtTick(note, tick, renderedTick, requestedStop)) {
                if (track < 0 && livePadErase && erasePadHeld[size_t(note.lane)].load(std::memory_order_relaxed))
                    continue;
                if (trackPlaysLocally(track))
                    startVoice(unsigned(note.lane), unsigned(note.velocity), true,
                               midi_grid::sampler_pitch_for_note(note.lane, note.pitch), note.length,
                               note.durationMicro, track, pattern, clipId, false, note.pitch, -1, note.pan, note.chop,
                               songSegmentStart);
                sendSequencedNote(track, note.pitch, note.velocity,
                                  note.durationMicro > 0 ? note.durationMicro : note.length * 16);
            }
        }
        return !onsets.empty();
    };
    const auto stepAtTick = [swing](int tick) {
        constexpr int pair = midi_grid::swing_pair_microticks;
        const int phase = tick % pair;
        if (phase == 0) return (tick / pair * 2) % 16;
        if (phase == midi_grid::swing_phase(midi_grid::sixteenth_microticks, swing))
            return (tick / pair * 2 + 1) % 16;
        return -1;
    };
    const auto playbackWindows = std::atomic_load(&audioWindows);
    const bool cueLooperArrangement = !playing.load(std::memory_order_relaxed) &&
        looperOpen.load(std::memory_order_relaxed) && looperArrangementEnabled.load(std::memory_order_relaxed);
    audioWantedTick.store(cueLooperArrangement ? looperArrangementStartTick() :
        midiAbsoluteTick.load(std::memory_order_relaxed), std::memory_order_release);
    bool anySolo = false;
    for (const auto& channel : solo) if (channel.load(std::memory_order_relaxed)) { anySolo = true; break; }
    recordStage(0, 0); // legacy triggers, scheduling, and parameter snapshots
    // Block-rate control snapshot: avoid repeated atomic loads on every audio
    // sample. No allocation, locks, or change to the signal-processing math.
    std::array<float, audio_frames * 2> usbInput;
    bool usbReady = false;
    if (inputSource == ArrangerInputSource::Usb || inputSource == ArrangerInputSource::Interface) {
        arrangerUsbInput.set_device_rate(audio_rate);
        if (arrangerUsbInput.state() == UsbStreamState::Running)
            usbReady = arrangerUsbInput.pull(usbInput.data(), audio_frames);
    }
    const float inputGainForBlock = arrangerInputGain.load(std::memory_order_relaxed);
    const float monitorPanForBlock = arrangerInputPan.load(std::memory_order_relaxed);
    const float masterGainForBlock = arrangerMasterGain.load(std::memory_order_relaxed);
    const float listeningVolume = master.load(std::memory_order_relaxed);
    const float volumeForBlock = exportForBlock ? 1.f : listeningVolume;
    namespace kfx = opensampl_knob_fx;
    std::array<kfx::Setting, kfx::knobCount> knobFxForBlock {};
    if (arrangerForBlock && playing.load(std::memory_order_relaxed)) {
        const auto automation = std::atomic_load(&knobFxPlayback);
        knobFxForBlock = kfx::at(*automation, midiAbsoluteTick.load(std::memory_order_relaxed));
    }
    if (knobFxOpen.load(std::memory_order_relaxed) && !knobFxEditing.load(std::memory_order_relaxed) &&
        !exportForBlock) {
        const auto touched = knobFxTouched.load(std::memory_order_relaxed);
        for (size_t i = 0; i < knobFxForBlock.size(); ++i)
            if ((touched & (1u << i)) || knobFxForBlock[i].effect == kfx::Off)
                knobFxForBlock[i] = kfx::Setting::unpack(knobFxSettings[i].load(std::memory_order_relaxed));
    }
    for (size_t i = 0; i < knobFxForBlock.size(); ++i) {
        auto& setting = knobFxForBlock[i];
        if (setting.effect >= kfx::externalBase) setting.target = kfx::master;
        if (setting.effect != kfx::Off) {
            knobFxPrevious[i] = setting;
            knobFxReleaseBlocks[i] = 16; // About 46 ms for the wet level to return to zero.
        } else if (knobFxReleaseBlocks[i] > 0) {
            --knobFxReleaseBlocks[i];
            knobFxForBlock[i] = knobFxPrevious[i];
            knobFxForBlock[i].amount = 0;
        }
    }
    std::array<int, kfx::knobCount> knobFxPadTargets {{-1, -1, -1}};
    for (size_t i = 0; i < knobFxForBlock.size(); ++i) {
        const auto setting = knobFxForBlock[i];
        if (setting.effect != kfx::Off && setting.target != kfx::master &&
            std::find(knobFxPadTargets.begin(), knobFxPadTargets.end(), setting.target) == knobFxPadTargets.end()) knobFxPadTargets[i] = setting.target;
    }
    const bool masterKnobFx = std::any_of(knobFxForBlock.begin(), knobFxForBlock.end(), [](const auto& setting) {
        return setting.target == kfx::master && setting.effect > kfx::Off && setting.effect < kfx::Count;
    });
    std::array<bool, kfx::knobCount> knobPadCanTail {};
    for (size_t slot = 0; slot < knobFxPadTargets.size(); ++slot)
        for (const auto setting : knobFxForBlock)
            if (setting.target == knobFxPadTargets[slot] && kfx::hasTail(setting.effect))
                knobPadCanTail[slot] = true;
    // Each knob owns one processor per destination family and track. A
    // second knob on the same pad shares its bus and retains its own state.
    for (size_t i = 0; i < knobFxForBlock.size(); ++i) {
        const auto setting = knobFxForBlock[i];
        if (setting.effect == kfx::Off || setting.target != kfx::master) knobFxMaster[i].reset();
        if (setting.effect == kfx::Off || setting.target == kfx::master) {
            knobFxPads[i].reset();
            for (auto& track : knobFxTrackPads) track[i].reset();
        }
    }
    std::array<int8_t, 128> knobFxPadSlot;
    knobFxPadSlot.fill(-1);
    for (size_t i = 0; i < knobFxPadTargets.size(); ++i)
        if (knobFxPadTargets[i] >= 0) knobFxPadSlot[size_t(knobFxPadTargets[i])] = int8_t(i);
    std::array<float, 128> processedSequencePadL {}, processedSequencePadR {};
    const int sampleEqPad = page.load(std::memory_order_relaxed) == 1 &&
        editTab.load(std::memory_order_relaxed) == 5 && !sampleEditToolsOpen.load(std::memory_order_relaxed)
        ? std::clamp(selectedPad.load(std::memory_order_relaxed), 0, 127) : -1;
    if (sampleEqPad != sampleEqAnalyzerPad) {
        sampleEqAnalyzerPad = sampleEqPad;
        sampleEqAnalyzerCursor = 0;
        sampleEqAnalyzerWrite.store(0, std::memory_order_release);
    }
    const int analyzedPad = page.load(std::memory_order_relaxed) == 3 &&
        mixerInserts.load(std::memory_order_relaxed) && insertDetail.load(std::memory_order_relaxed)
        ? std::clamp(selectedPad.load(std::memory_order_relaxed), 0, 127) : -1;
    const int analyzedSlot = std::clamp(insertSlot.load(std::memory_order_relaxed), 0, padInsertSlots-1);
    const int analyzedType = analyzedPad >= 0 ? insertType[size_t(analyzedPad)][size_t(analyzedSlot)]
        .load(std::memory_order_relaxed) : 0;
    const bool padEqAnalyzer = !trackFxAnalyzing && !instrumentFxAnalyzing &&
        (analyzedType == 2 || analyzedType == 3 || analyzedType == 15 || analyzedType == 10 || analyzedType == 17);
    const int analyzerContext = instrumentFxAnalyzing ? 2000 + meteredInstrument : trackFxAnalyzing ?
        1000 + visualChannel : padEqAnalyzer ? analyzedPad : -1;
    const auto focus = std::pair{analyzerContext, instrumentFxAnalyzing || trackFxAnalyzing
        ? (visualChannel == 32 ? arrangerInputFx.visualizedSlot : instrumentAnalyzedSlot) : analyzedSlot};
    if (focus != insertAnalyzerFocus) {
        insertAnalyzerFocus = focus;
        eqAnalyzerCursor = 0;
        eqAnalyzerWrite.store(0, std::memory_order_release);
    }
    float padInsertInput = 0.f, padInsertWet = 0.f, padInsertReduction = 0.f;
    const auto measurePadInsert = [&](float dryL, float dryR, float wetL, float wetR, float mix) {
        const float input = std::max(std::abs(dryL), std::abs(dryR));
        const float output = std::max(std::abs(wetL), std::abs(wetR));
        padInsertInput = std::max(padInsertInput, input);
        const bool reflection = analyzedType == 13 || analyzedType == 14;
        const float displayed = reflection ? output * mix :
            std::max(std::abs(dryL + (wetL - dryL) * mix), std::abs(dryR + (wetR - dryR) * mix));
        padInsertWet = std::max(padInsertWet, displayed);
        if (analyzedType != 5 && input > 1.e-5f)
            padInsertReduction = std::max(padInsertReduction, mix * (1.f - output / input));
    };
    float limiterReduction = 0.f;
    const bool livePadMixer = page.load(std::memory_order_relaxed) == 3 &&
        !arrangerMixerOpen.load(std::memory_order_relaxed);
    const int playingPadKit = activePattern.load(std::memory_order_relaxed);
    const float gainBoost = 1.0f + drive.load(std::memory_order_relaxed) * 8.0f;
    const float driveNorm = std::tanh(gainBoost);
    const float filterCoeff = std::clamp(cutoff.load(std::memory_order_relaxed), 0.002f, 1.0f);
    const auto applyKnobFx = [&](int target, auto& states, float& left, float& right) {
        for (size_t i = 0; i < knobFxForBlock.size(); ++i) {
            const auto setting = knobFxForBlock[i];
            if (setting.target == target && setting.effect != kfx::Off)
                kfx::process(setting, states[i], left, right, audio_rate, effectTempo);
        }
    };
    const auto routingState = arrangerForBlock && bounceTrack < 0 ? captureArrangerRouting() : routing::Routing{};
    const bool routeMix = !mixFxStopped && arrangerForBlock && bounceTrack < 0 && routingState.active;
    usbTracksActive = routeMix && routingState.hasUsbRoutes && !exportForBlock;
    if (usbTracksActive) usbTracks = {};
    const int performanceUsbTrack = usbTracksActive && !sequenceMonitorForBlock ? liveUsbTrack() : -1;
    const int performanceUsbSequence = performanceUsbTrack >= 0 ? activePattern.load(std::memory_order_relaxed) : -1;
    std::array<float, arrangerTrackCount> trackPeakL {}, trackPeakR {};
    std::array<float, routing::buses> busPeakL {}, busPeakR {};
    int trackEqAnalyzer = -1;
    if (arrangerForBlock) {
        for (size_t ch = 0; ch < trackPeakL.size(); ++ch) {
            trackPeakL[ch] = arrangerPeakL[ch].load(std::memory_order_relaxed);
            trackPeakR[ch] = arrangerPeakR[ch].load(std::memory_order_relaxed);
        }
        if (arrangerMixerOpen.load(std::memory_order_relaxed) &&
            arrangerInputInsertsOpen.load(std::memory_order_relaxed) &&
            arrangerFxDetailOpen.load(std::memory_order_relaxed)) {
            const int channel = arrangerMixerChannel.load(std::memory_order_relaxed);
            const auto slot = size_t(std::clamp(arrangerChannelFxSlot.load(std::memory_order_relaxed), 0, inputSlotCount - 1));
            if ((channel >= 0 && channel < arrangerTrackCount) || channel == 33 || routing::isBus(channel)) {
                const size_t index = routing::fxIndex(channel);
                if (showsSpectrum(int(arrangerChannelFx[index].slots[slot].type)))
                    trackEqAnalyzer = int(index);
            }
        }
    }
    // Retain the dedicated scratch WAV for the whole callback, not per frame.
    const auto scratchSampleForBlock = std::atomic_load(&flexerScratchSample);
    const float flexerBypassTarget = flexerBypassed.load(std::memory_order_acquire) ?
        0.f : arrangerFlexerMix.load(std::memory_order_relaxed);
    const float flexerBypassStep = 1.f / (0.004f * float(audio_rate));
    const float flexerSpeedSlew = 1.f - std::exp(-1.f / (0.0035f * float(audio_rate)));
    const double audioClipRateDenominator = 1024.0 * double(effectTempo);
    const double audioClipTicksPerFrame = (syncTempo > 0. ? syncTempo : double(effectTempo)) *
        1024.0 / (60.0 * double(audio_rate));
    // Match decoded windows to their clips once per callback. The nominal
    // path never walks the entire timeline or looks up a window per sample.
    struct ReadyAudioClip { const opensampl_playlist::Clip* clip; const AudioWindow* window; };
    std::array<ReadyAudioClip, 64> readyAudioClips;
    size_t readyAudioCount = 0;
    const bool cacheAudioClips = playbackWindows && playbackWindows->size() <= readyAudioClips.size();
    for (uint32_t selected = bounceTracks; selected; selected &= selected - 1)
        bounceKeyTracks |= arrangerChannelFx[size_t(__builtin_ctz(selected))].sidechainSources;
    if (duckActive && duckTrackSource >= 0 && (duckTrackTargets & bounceTracks))
        bounceKeyTracks |= uint32_t(1) << duckTrackSource;
    uint32_t instrumentSidechainKeys = 0;
    for (uint32_t pending = activeInstrumentBuses; pending; pending &= pending - 1)
        instrumentSidechainKeys |= instrumentMixerBuses[size_t(__builtin_ctz(pending))].chain.sidechainSources;
    if (bounceTrack >= 0) {
        for (const auto& clip : playbackClips) {
            if (clip.kind != opensampl_playlist::Kind::Pattern || clip.track < 0 ||
                clip.track >= arrangerTrackCount || !(bounceTracks & (uint32_t(1) << clip.track))) continue;
            const int sequence = opensampl_playlist::sequenceIndex(clip.source);
            if (sequence < 0 || sequence >= 128) continue;
            const auto instrument = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
            if (!instrument) continue;
            for (const auto& fx : instrument->mixerInserts)
                if (fx.type == opensampl_fx::arrangerSidechainEffect && !fx.bypass && fx.mix > 0.f)
                    instrumentSidechainKeys |= uint32_t(1) << opensampl_fx::sidechainTrack(fx.advanced[0]);
        }
        bounceKeyTracks |= instrumentSidechainKeys;
    }
    uint32_t mixTrackMask = 0;
    for (unsigned track = 0; track < arrangerTrackCount; ++track)
        if (routingState.sourceEnabled[track]) mixTrackMask |= uint32_t(1) << track;
    if (bounceTrack >= 0) mixTrackMask = bounceTracks;
    // The mixer still advances active insert tails and meters during silence.
    // Other tracks enter the per-frame worklist only when they receive audio.
    uint32_t trackServiceMask = 0, trackSilentFxMask = 0;
    for (unsigned track = 0; track < arrangerTrackCount; ++track) {
        const uint32_t bit = uint32_t(1) << track;
        if (!(mixTrackMask & bit)) continue;
        if (arrangerChannelFx[track].needsSilentFrames()) trackSilentFxMask |= bit;
        if ((trackSilentFxMask & bit) || trackEqAnalyzer == int(track) ||
            trackPeakL[track] != 0.f || trackPeakR[track] != 0.f)
            trackServiceMask |= bit;
    }
    if (!mixFxStopped && arrangerForBlock) {
        const float meterDecay = std::pow(.999f, float(audio_frames));
        for (unsigned track = 0; track < arrangerTrackCount; ++track) {
            if (mixTrackMask & (uint32_t(1) << track)) continue;
            trackPeakL[track] *= meterDecay;
            trackPeakR[track] *= meterDecay;
        }
    }
    const auto renderTrackForBounce = [&](int track) {
        return bounceTrack < 0 || (track >= 0 && track < arrangerTrackCount &&
            ((bounceTracks | bounceKeyTracks) & (uint32_t(1) << track)));
    };
    const uint32_t trackKeys = arrangerSidechainSources | instrumentSidechainKeys |
        (duckActive && duckTrackSource >= 0 ? uint32_t(1) << duckTrackSource : 0);
    const auto trackNeedsSignal = [&](int track) {
        if (track < 0 || track >= arrangerTrackCount) return false;
        return bounceTrack >= 0 ? renderTrackForBounce(track) :
            routingState.sourceEnabled[size_t(track)] || (trackKeys & (uint32_t(1) << track));
    };
    const auto canMixAudioClip = [&](const opensampl_playlist::Clip& clip) {
        return clip.kind == opensampl_playlist::Kind::Audio && renderTrackForBounce(clip.track) &&
            clip.track >= 0 && clip.track < arrangerTrackCount && allowsAudio(arrangerTrackType(clip.track));
    };
    const auto audioWindowFor = [&](const opensampl_playlist::Clip& clip) -> const AudioWindow* {
        if (!canMixAudioClip(clip)) return nullptr;
        for (const auto& window : *playbackWindows)
            if (window.clipId == clip.id) return &window;
        return nullptr;
    };
    if (arrangerForBlock && cacheAudioClips) {
        for (const auto& window : *playbackWindows) {
            const auto* clip = playback->find(window.clipId);
            if (clip && canMixAudioClip(*clip))
                readyAudioClips[readyAudioCount++] = {clip, &window};
        }
        auto first = readyAudioClips.begin();
        auto end = first + readyAudioCount;
        std::sort(first, end, [](const ReadyAudioClip& a, const ReadyAudioClip& b) {
            return a.clip == b.clip ? a.window < b.window : a.clip < b.clip;
        });
        readyAudioCount = size_t(std::unique(first, end, [](const auto& a, const auto& b) {
            return a.clip == b.clip;
        }) - first);
    }
    const bool scratchSampleModeForBlock = flexerSampleMode.load(std::memory_order_acquire) &&
        scratchSampleForBlock && scratchSampleForBlock->frames() >= 4;
    routing::Frame routed;
    std::array<std::array<routing::Stereo, kfx::knobCount>, arrangerTrackCount> knobFxTrackBus {};
    struct VoiceClipCache {
        uint64_t id = 0;
        const opensampl_playlist::Clip* clip = nullptr;
    };
    std::array<VoiceClipCache, std::tuple_size<decltype(voices)>::value> voiceClipCache {};
    const auto voiceClip = [&](unsigned voiceIndex) -> const opensampl_playlist::Clip* {
        const auto id = voices[voiceIndex].arrangerClipId;
        auto& cached = voiceClipCache[voiceIndex];
        if (cached.id != id) {
            cached = {id, nullptr};
            if (const auto* clip = playback->find(id); clip && clip->kind == opensampl_playlist::Kind::Pattern)
                cached.clip = clip;
        }
        return cached.clip;
    };
    // Resolve routing only on a voice's first frame in this block or when
    // its slot is reused at a note boundary. A bus reclaimed by another
    // instrument invalidates the cached route through its sequence/track key.
    struct InstrumentVoiceRoute {
        const opensampl_instruments::Assignment* instrument = nullptr;
        int track = -2;
        int bus = -1;
        bool inserts = false;
    };
    std::array<InstrumentVoiceRoute, std::tuple_size<decltype(voices)>::value> instrumentRoutes {};
    std::array<uint64_t, 2> padServiceMask {};
    const auto markPad = [](auto& mask, unsigned pad) {
        mask[pad / 64u] |= uint64_t(1) << (pad % 64u);
    };
    for (unsigned pad = 0; pad < 128; ++pad)
        if (postInsertMask[pad] || externalPadMask[pad] || knobFxPadSlot[pad] >= 0) markPad(padServiceMask, pad);
    if (padEqAnalyzer && analyzedPad >= 0) markPad(padServiceMask, unsigned(analyzedPad));
    uint32_t touchedKnobTracks = 0;
    int transportPattern = sequenceMonitorForBlock ? activePattern.load(std::memory_order_relaxed) : audibleSequence();
    Meter meter {};
    int barTicks = 0, transportLength = 0;
    double transportTempo = 0.;
    const auto updateTiming = [&] {
        meter = playlistModeForBlock ? meters[size_t(projectMeter.load())] : meters[size_t(sequenceMeter[size_t(transportPattern)].load())];
        barTicks = meter.beats * 4096 / meter.unit;
        transportTempo = (syncTempo > 0. || arrangerForBlock || songClips)
            ? projectTempo : tempoForSequence(transportPattern);
        transportLength = playlistModeForBlock ? barTicks : sequenceLengthTicks(transportPattern);
    };
    updateTiming();
    constexpr float outputCeiling = .95f;
    const int repeatTrack = playlistModeForBlock ? liveUsbTrack() : -1;
    const auto* repeatClip = playlistModeForBlock
        ? playback->find(levelsRecordClipId.load(std::memory_order_relaxed)) : nullptr;
    const auto sendTimedLive = [&](unsigned frame, int pitch, int velocity, int duration, int owner) {
        const auto gateFrames = uint64_t(std::max(1., double(duration) * 60. * audio_rate /
            (double(transportTempo) * 1024.)));
        midiNoteOutput.liveStrike(pitch, velocity, liveBase + frame + gateFrames, outputTime(frame), owner);
    };
    const auto playPadRepeats = [&](unsigned frame, midi_grid::RepeatHit hit, bool writeNotes, uint64_t renderedTick,
                                    uint64_t clipId, int64_t absoluteTick, unsigned ratchetVelocity = 0, int ratchetKey = -1) {
        if (hit.tick < 0) return;
        const int pattern = activePattern.load(std::memory_order_relaxed);
        if (writeNotes) {
            repeatRenderTick = renderedTick;
            repeatClipId = clipId;
            repeatedPattern = pattern;
            repeatedPitches.fill(-1);
        }
        const bool ratchet = ratchetVelocity != 0;
        const bool levelStrike = ratchet || arpMode;
        const auto strike = [&](unsigned pad, unsigned velocity, int instrumentNote, int padPitch, int owner) {
            auto* voice = startVoice(pad, velocity, levelStrike, padPitch,
                                     levelStrike ? (hit.duration + 15) / 16 : 0, levelStrike ? hit.duration : 0,
                                     repeatTrack, repeatTrack >= 0 ? pattern : -1,
                                     0, false, instrumentNote, -1, 0, {}, -1,
                                     nullptr, false, true, 0, PadNoteOrigin::Other);
            if (voice && (voice->instrument || slots[pad].gated.load(std::memory_order_relaxed)))
                forVoiceStrike(*voice, [&](Voice& member) {
                    member.durationSeconds = double(hit.duration) * 60.0 / (double(transportTempo) * 1024.0);
                });
            if (levelStrike) {
                if (voice) levelVoiceStarts.fetch_add(1, std::memory_order_relaxed);
                else levelMissingSamples.fetch_add(1, std::memory_order_relaxed);
            }
            const int pitch = instrumentNote >= 0 ? instrumentNote :
                std::clamp(midi_grid::drum_key_for_pad(int(pad)) + padPitch - 60, 0, 127);
            if (liveOut && (levelStrike || livePadPage)) sendTimedLive(frame, pitch, int(velocity), hit.duration, owner);
            if (!writeNotes) return;
            if (voice || liveOut) repeatedPitches[pad] = pitch;
            const auto w = repeatWrite.load(std::memory_order_relaxed);
            if (w - repeatRead.load(std::memory_order_acquire) >= repeatQueueCapacity) return;
            repeatQueue[w % repeatQueueCapacity] = {
                int(pad), int(velocity), hit.tick, pattern, hit.duration, pitch,
                renderedTick, requestedStop, clipId, absoluteTick
            };
            repeatWrite.store(w + 1, std::memory_order_release);
        };
        if (ratchet) {
            const auto source = unsigned(std::clamp(levelsSourcePad.load(std::memory_order_relaxed), 0, 127));
            const bool instrument = bool(std::atomic_load(&sequenceInstruments[size_t(pattern)]));
            strike(source, ratchetVelocity, instrument ? 60 : -1, 60,
                   int(opensampl_midi_link::NoteOutput::padOwners) + ratchetKey);
            return;
        }
        if (arpMode) {
            // Advance to the next held scale key, wrapping to the lowest.
            const int count = int(levelsPadHeld.size());
            for (int offset = 1; offset <= count; ++offset) {
                const int key = (lastArpPad + offset) % count;
                if (!levelsPadHeld[size_t(key)].load(std::memory_order_acquire)) continue;
                lastArpPad = key;
                levelsLastPad.store(key, std::memory_order_relaxed);
                const auto source = unsigned(std::clamp(levelsSourcePad.load(std::memory_order_relaxed), 0, 127));
                const bool instrument = bool(std::atomic_load(&sequenceInstruments[size_t(pattern)]));
                const int note = std::clamp(60 + levelsRoot.load(std::memory_order_relaxed) +
                    12 * levelsOctave.load(std::memory_order_relaxed) +
                    levelScaleSemitone(levelsScale.load(std::memory_order_relaxed), key), 0, 127);
                const auto velocity = unsigned(std::clamp(levelsPadVelocity[size_t(key)].load(std::memory_order_relaxed), 1, 127));
                strike(source, velocity, instrument ? note : -1, instrument ? 60 :
                    midi_grid::sampler_pitch_for_note(int(source), std::clamp(
                        midi_grid::drum_key_for_pad(int(source)) + note - 60, 0, 127)),
                       int(opensampl_midi_link::NoteOutput::padOwners) + key);
                return;
            }
            lastArpPad = -1;
            return;
        }
        for (unsigned pad = 0; pad < held.size(); ++pad) {
            if (!held[pad].load(std::memory_order_relaxed)) continue;
            const auto velocity = padVelocity[pad].load(std::memory_order_relaxed);
            if (!velocity) continue;
            const int triggerNote = triggerPitch[pad].load(std::memory_order_relaxed);
            const int instrumentNote = triggerNote < 0 ? -triggerNote - 1 : -1;
            strike(pad, velocity, instrumentNote, 60, int(pad));
        }
    };
    const bool probeMix = mixProbeEnabled.load(std::memory_order_relaxed) && !exportForBlock;
    const unsigned profileFrame = probeMix ? callbackCount.load(std::memory_order_relaxed) % audio_frames : audio_frames;
    std::array<ProfileClock::duration, 3> profileTimes {};
    bool profiledFrame = false;
    unsigned probeFrames = 0, clampedFrames = 0;
    float masterInputPeak = 0.f, outputPeak = 0.f;
    const auto loopMeter = meters[size_t(projectMeter.load(std::memory_order_relaxed))];
    const double looseLoopBeatFrames = double(audio_rate) * 240.0 / (std::max(30.0, projectTempo) * loopMeter.unit);
    const bool externalMasterFx = !mixFxStopped && (externalMixerFx || externalKnobFx.active(knobFxForBlock));
    std::array<float, audio_frames> externalLeft {}, externalRight {}, externalClick;
    std::array<bool, audio_frames> externalFrame {};
    const bool externalTimeline = arrangerForBlock &&
        (externalMasterFx || external::ExternalFx::hasPerformanceRacks(externalTracks.get()));
    const int64_t arrangementEnd = playback->endTick == 0 ? 0 :
        ((playback->endTick-1) / std::max(1, barTicks)+1) * int64_t(std::max(1, barTicks));
    const int64_t arrangerCursor = int64_t(playlistCursorBar.load(std::memory_order_relaxed)) *
        projectBarTicks() + playlistFineOffset.load(std::memory_order_relaxed);
    const bool externalCycle = externalTimeline && !exportForBlock &&
        arrangerLoopEnabled.load(std::memory_order_relaxed);
    const double externalCycleStart = externalCycle ? arrangerLoopStartTick() / 1024.0 : 0;
    const double externalCycleEnd = externalCycle ? arrangerLoopEndTick() / 1024.0 : 0;
    external::ExternalFx::EffectTransport externalBlockTransport;
    const auto writeMasterFrame = [&](unsigned frame, float left, float right, float loopClickSignal) {
        left *= masterGainForBlock;
        right *= masterGainForBlock;
        const float volume = volumeForBlock;
        if (duckActive) {
            // Leave headroom after the last master effect, even if attenuating
            // one pad exposes a peak that other signals had partly cancelled.
            const float peak = std::max(std::abs(left), std::abs(right)) * volume;
            if (peak * motherDuckyMasterGuard > .93f) motherDuckyMasterGuard = .93f / peak;
            else motherDuckyMasterGuard = std::min(1.f, std::min(
                    motherDuckyMasterGuard + .00025f, .93f / std::max(.93f, peak)));
            left *= motherDuckyMasterGuard;
            right *= motherDuckyMasterGuard;
        }
        const float outL = (left + loopClickSignal) * volume, outR = (right + loopClickSignal) * volume;
        if (probeMix) {
            const float peak = std::max(std::abs(outL), std::abs(outR));
            outputPeak = std::max(outputPeak, peak);
            clampedFrames += peak > outputCeiling;
            ++probeFrames;
        }
        output[2 * frame] = int32_t(std::clamp(outL, -outputCeiling, outputCeiling) * 2147483647.0f);
        output[2 * frame + 1] = int32_t(std::clamp(outR, -outputCeiling, outputCeiling) * 2147483647.0f);
    };
    const bool analyzeInput = arrangerInputFx.visualizedSlot >= 0 &&
        showsSpectrum(int(arrangerInputFx.slots[size_t(arrangerInputFx.visualizedSlot)].type));
    const bool processInputSignal = processInputFx || analyzeInput || captureArrangerForBlock;
    const bool useInput = processInputSignal || capturing || processLooper;
    for (unsigned frame = 0; frame < audio_frames; ++frame) {
        if (liveOut) midiNoteOutput.releaseLiveDue(liveBase + frame, outputTime(frame));
        int32_t inputL = 0, inputR = 0;
        if (useInput) switch (inputSource) {
            case ArrangerInputSource::Line:
                inputL = input[2 * frame];
                inputR = input[2 * frame + 1];
                break;
            case ArrangerInputSource::LineLeft:
                inputL = inputR = input[2 * frame];
                break;
            case ArrangerInputSource::LineRight:
                inputL = inputR = input[2 * frame + 1];
                break;
            case ArrangerInputSource::Mic:
                inputL = inputR = int32_t((int64_t(input[2 * frame]) + input[2 * frame + 1]) / 2);
                break;
            case ArrangerInputSource::Usb:
            case ArrangerInputSource::Interface:
                if (usbReady) {
                    constexpr double scale = 2147483648.0;
                    const auto pcm = [](float sample) {
                        return int32_t(std::clamp(double(sample) * scale, -scale, scale - 1.));
                    };
                    inputL = pcm(usbInput[2 * frame]);
                    inputR = pcm(usbInput[2 * frame + 1]);
                }
                break;
            default: break;
        }
        // A single DSP pass supplies monitoring, the analyzer and wet recording.
        const auto captureFrame = processInputSignal ? opensampl_input_capture::process(
            inputL, inputR, inputGainForBlock, captureArrangerForBlock && recordWetForBlock,
            arrangerInputFx, float(audio_rate), processInputFx, true) : opensampl_input_capture::Frame{};
        if (analyzeInput) {
            eqAnalyzerAudio[eqAnalyzerCursor & (eqAnalyzerSize - 1)].store(
                .5f * (captureFrame.monitorL + captureFrame.monitorR), std::memory_order_relaxed);
            ++eqAnalyzerCursor;
        }
        const float processedInputL = captureFrame.monitorL;
        const float processedInputR = captureFrame.monitorR;

        if (capturing) {
            if (captureArrangerForBlock) {
                if (arrangerVocalPositioned.load(std::memory_order_acquire) &&
                    playing.load(std::memory_order_relaxed) && sequenceRecordReady.load(std::memory_order_acquire)) {
                    if (takeFrames == 0 && streamFrames == 0)
                        arrangerCaptureTick.store(midiAbsoluteTick.load(std::memory_order_relaxed));
                    streamBlock[streamFrames * 2] = captureFrame.recordL;
                    streamBlock[streamFrames * 2 + 1] = captureFrame.recordR;
                    ++streamFrames;
                }
            } else if (takeFrames < padTakeLimit) {
                captureBuffer[takeFrames * 2] = float(double(inputL) / 2147483648.0);
                captureBuffer[takeFrames * 2 + 1] = float(double(inputR) / 2147483648.0);
                capturedFrames.store(++takeFrames, std::memory_order_relaxed);
            } else {
                capturing = false;
                padTakeFinished = true;
            }
        }
        const bool running = playing.load(std::memory_order_relaxed) &&
            (!followMidiClock || midiClockRunning.load(std::memory_order_acquire)) &&
            (!arrangerCapture.load(std::memory_order_relaxed) ||
             arrangerVocalPositioned.load(std::memory_order_relaxed));
        if (running && !transportWasPlaying) {
            currentStep.store(0);
            // Preserve the Arranger's selected absolute start position.
            // Resetting to zero here made REC from a later bar play the wrong
            // local pattern tick after the transport was armed.
            midiTick.store(int(midiAbsoluteTick.load(std::memory_order_relaxed) % (playlistModeForBlock ? barTicks : sequenceLengthTicks(transportPattern))), std::memory_order_relaxed);
            midiPhase = 0.0;
            beatFramesLeft = 0.0;
            // A count-in is for recording, not ordinary playback.
            const bool audioTake = arrangerCapture.load(std::memory_order_relaxed) &&
                captureState.load(std::memory_order_relaxed) == 1;
            const bool countIn = !followMidiClock && (arrangerLoopCountIn ||
                (countInEnabled.load(std::memory_order_relaxed) && (audioTake || recording.load(std::memory_order_relaxed))));
            countInBeats = countIn ? (audioTake ? 4 : meter.beats) : 0;
            sequenceRecordReady.store(countInBeats == 0, std::memory_order_release);
            countInGraceWindow.store(false, std::memory_order_release);
            countInRemaining.store(countInBeats, std::memory_order_relaxed);
        }
        if (!running) {
            sequenceRecordReady.store(false, std::memory_order_release);
            countInGraceWindow.store(false, std::memory_order_release);
        }
        transportWasPlaying = running;
        // 16 Levels performance runs independently of transport and count-in.
        // While a Patterns pad is held, schedule another bar at each bar boundary.
        // Releasing the pad stops future bars (already-triggered sample tails ring out).
        const int heldPattern = levelsHeldPattern.load(std::memory_order_relaxed);
        if (heldPattern < 0 || levelsMode.load(std::memory_order_relaxed) != 6 || page.load(std::memory_order_relaxed) != 9) {
            levelLoopKey = -1;
        } else if (levelLoopKey == heldPattern) {
            levelLoopFrames -= 1.0;
            if (levelLoopFrames <= 0.0) {
                static constexpr unsigned masks[16] = {
                    0x1111,0x5555,0xffff,0xaaaa,0x9249,0x2492,0x3333,0xcccc,
                    0x8888,0x2222,0x4924,0x8421,0x0f0f,0xf0f0,0x5a5a,0xf777
                };
                const double beat = double(audio_rate) * 60.0 / double(transportTempo);
                for (int step=0; step<16; ++step) if (masks[heldPattern] & (1u << step)) {
                    const uint64_t free = ~levelHitMask;
                    if (!free) break;
                    const size_t index = size_t(__builtin_ctzll(free));
                    auto& hit = levelHits[index];
                    hit = {beat * double(step) / 4.0, 60, 100, 128, step == 0, true, heldPattern != 0, heldPattern};
                    hit.quantizeOffset = step * 256;
                    hit.mode = 6;
                    hit.physicalKey = heldPattern;
                    hit.press = levelsPadPress[size_t(heldPattern)].load(std::memory_order_relaxed);
                    levelHitMask |= uint64_t(1) << index;
                }
                levelLoopFrames += beat * 4.0;
            }
        }
        static constexpr int ratchetDivisions[] {1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 80, 96, 112, 128};
        const bool ratchetMode = page.load(std::memory_order_relaxed) == 9 &&
            levelsMode.load(std::memory_order_relaxed) == 2;
        const int selectedRepeat = repeatDivisionForBlock;
        const bool syncedRatchet = ratchetMode && running && selectedRepeat > 0;
        // Ratchet alone and stopped audition keep the existing pad-relative rolls.
        if (ratchetMode && !syncedRatchet) {
            const double beat = double(audio_rate) * 60.0 /
                double(transportTempo);
            for (int key = 0; key < 16; ++key) {
                const size_t pad = size_t(key);
                if (!levelsPadHeld[pad].load(std::memory_order_acquire)) {
                    ratchetPadArmed[pad] = false;
                    continue;
                }
                const bool first = !ratchetPadArmed[pad];
                if (first) {
                    ratchetPadFramesLeft[pad] = 0.0;
                    ratchetPadArmed[pad] = true;
                }
                // Pad 1 follows Note Repeat exactly; higher pads double/triple/
                // quadruple/etc. the density, capped at 1/128-note resolution.
                const int count = selectedRepeat > 0
                    ? std::min(128, selectedRepeat * ratchetDivisions[key])
                    : ratchetDivisions[key];
                if (ratchetPadFramesLeft[pad] <= 0.0) {
                    if (const uint64_t free = ~levelHitMask) {
                        const size_t index = size_t(__builtin_ctzll(free));
                        auto& hit = levelHits[index];
                        hit = {0.0,60,std::clamp(levelsPadVelocity[pad].load(std::memory_order_relaxed),1,127),
                               std::max(1,4096/count/2),false};
                        if (!first) hit.maxGrid = 4096 / count;
                        hit.firstRepeat = first && selectedRepeat > 0;
                        hit.mode = 2;
                        hit.physicalKey = key;
                        hit.press = levelsPadPress[pad].load(std::memory_order_relaxed);
                        levelHitMask |= uint64_t(1) << index;
                    }
                    ratchetPadFramesLeft[pad] += beat * 4.0 / double(count);
                }
                ratchetPadFramesLeft[pad] -= 1.0;
            }
        } else {
            ratchetPadArmed.fill(false);
        }
        // 16 Levels note repeat follows the selected global Note Repeat rate.
        // Ratchet uses that rate when enabled, otherwise its pad-specific division.
        // Patterns intentionally retain their own rhythmic masks.
        const int repeatMode = levelsMode.load(std::memory_order_relaxed);
        const int repeatDivision = repeatDivisionForBlock;
        if (page.load(std::memory_order_relaxed) == 9 && repeatDivision > 0 &&
            (repeatMode == 3 || repeatMode == 4 || repeatMode == 5)) {
            const double interval = double(audio_rate) * 60.0 * 4.0 /
                (double(transportTempo) * double(repeatDivision));
            for (int key = 0; key < 16; ++key) {
                if (!levelsPadHeld[size_t(key)].load(std::memory_order_acquire)) {
                    levelsRepeatArmed[size_t(key)] = false;
                    continue;
                }
                const bool first = !levelsRepeatArmed[size_t(key)];
                if (first) {
                    levelsRepeatFramesLeft[size_t(key)] = 0.0;
                    levelsRepeatArmed[size_t(key)] = true;
                }
                if (levelsRepeatFramesLeft[size_t(key)] <= 0.0) {
                    scheduleLevelGesture({repeatMode, key, levelsPadVelocity[size_t(key)].load(std::memory_order_relaxed),
                                          progressionStrum.load(std::memory_order_relaxed)},
                                         first ? midi_grid::microticks_per_bar : 4096 / repeatDivision, first);
                    levelsRepeatFramesLeft[size_t(key)] += interval;
                }
                levelsRepeatFramesLeft[size_t(key)] -= 1.0;
            }
        } else {
            levelsRepeatArmed.fill(false);
        }
        // Performance hits are scheduled in audio frames, not UI-thread timers.
        for (uint64_t pending = levelHitMask; pending; pending &= pending - 1) {
            const size_t index = size_t(__builtin_ctzll(pending));
            auto& hit = levelHits[index];
            if (hit.pattern && (levelsHeldPattern.load(std::memory_order_acquire) != hit.patternKey ||
                levelsMode.load(std::memory_order_relaxed) != 6 || page.load(std::memory_order_relaxed) != 9)) {
                levelHitMask &= ~(uint64_t(1) << index);
                continue;
            }
            if (hit.frames <= 0.0) {
                const int source = std::clamp(levelsSourcePad.load(std::memory_order_relaxed),0,127);
                const auto levelInstrument = std::atomic_load(&sequenceInstruments[size_t(activePattern.load(std::memory_order_relaxed))]);
                const bool liveHit = liveOut && liveLevelMode >= 0 && hit.mode == liveLevelMode &&
                    hit.physicalKey >= 0 && hit.press == levelsPadPress[size_t(hit.physicalKey)].load(std::memory_order_relaxed);
                if (liveHit) {
                    const int pitch = levelInstrument ? hit.pitch : midi_grid::drum_key_for_pad(source) + hit.pitch - 60;
                    const bool padDown = levelsPadHeld[size_t(hit.physicalKey)].load(std::memory_order_acquire);
                    const int owner = padDown ? int(opensampl_midi_link::NoteOutput::padOwners) + hit.physicalKey : -1;
                    if (hit.duration > 0) sendTimedLive(frame, pitch, hit.velocity, hit.duration, owner);
                    else if (hit.repeating && padDown && repeatDivisionForBlock > 0)
                        sendTimedLive(frame, pitch, hit.velocity, 2048 / repeatDivisionForBlock, owner);
                    else if (!hit.repeating && padDown) {
                        if (hit.firstTone) midiNoteOutput.releaseOwner(unsigned(owner), outputTime(frame));
                        midiNoteOutput.hold(unsigned(owner), pitch, hit.velocity, outputTime(frame));
                    } else if (!hit.repeating && !hit.delayed) {
                        midiNoteOutput.liveStrike(pitch, hit.velocity, liveBase + frame + audio_rate / 100, outputTime(frame));
                    }
                }
                Voice* sounding = nullptr;
                if (hit.direct && !levelInstrument) {
                    // The normal pad's voice index is known to work on the
                    // device. Preserve the performance pitch and MIDI gate.
                    sounding = startVoice(unsigned(source), unsigned(hit.velocity), true, hit.pitch,
                                          0, 0, performanceUsbTrack, performanceUsbSequence, 0, false, -1, -1, 0, {}, -1,
                                          nullptr, false, true, 0, hit.pitchedPad ? PadNoteOrigin::Levels : PadNoteOrigin::Other);
                    if (sounding) forVoiceStrike(*sounding, [&](Voice& member) {
                        member.durationSeconds = hit.duration < 0 ? -1.0 : double(hit.duration) * 60.0 /
                            (double(transportTempo) * 1024.0);
                    });
                } else {
                    sounding = startVoice(unsigned(source),unsigned(hit.velocity),true,hit.pitch,
                               std::max(1,(hit.duration+15)/16),std::max(1,hit.duration),
                               performanceUsbTrack, performanceUsbSequence, 0, hit.progression, -1, -1, 0, {}, -1,
                               nullptr, false, true, 0, hit.pitchedPad ? PadNoteOrigin::Levels : PadNoteOrigin::Other);
                    if (sounding) {
                        if (hit.duration < 0) forVoiceStrike(*sounding, [](Voice& member) { member.durationSeconds = -1.0; });
                        if (sounding->instrument) sounding->synthLevelKey = hit.physicalKey;
                    }
                }
                // Every tone of a held keygroup chord shares the physical
                // trigger's gate. Keep this independent of the single-note
                // origin used for portamento.
                const bool keygroupGate = sounding && sounding->nativeKeygroup &&
                    hit.duration < 0 && hit.physicalKey >= 0;
                const bool followsNote = hit.followPad || keygroupGate ||
                    (sounding && sounding->noteOrigin == PadNoteOrigin::Levels);
                if (sounding && followsNote) forVoiceStrike(*sounding, [&](Voice& member) {
                    member.synthLevelKey = hit.physicalKey;
                });
                if (sounding)
                    levelVoiceStarts.fetch_add(1, std::memory_order_relaxed);
                else levelMissingSamples.fetch_add(1, std::memory_order_relaxed);
                // The first 16 Levels gesture can arrive in the same audio block
                // as REC starts the transport. With count-in OFF, it must not
                // be discarded while the transport publishes its ready flag.
                // With count-in ON, preserve the one-bar pre-roll gate.
                const bool earlyLevelDownbeat = countInGraceWindow.load(std::memory_order_acquire) &&
                    countInEnabled.load(std::memory_order_relaxed);
                const bool levelTakeReady = sequenceRecordReady.load(std::memory_order_acquire) ||
                    earlyLevelDownbeat ||
                    (!countInEnabled.load(std::memory_order_relaxed) &&
                     recording.load(std::memory_order_relaxed) &&
                     playing.load(std::memory_order_relaxed));
                if (recording.load(std::memory_order_relaxed) && playing.load(std::memory_order_relaxed)
                    && levelTakeReady) {
                    const unsigned w = levelRecordWrite.load(std::memory_order_relaxed);
                    if (w - levelRecordRead.load(std::memory_order_acquire) < levelRecordCapacity) {
                        const bool arranger = levelsFromArranger.load(std::memory_order_relaxed);
                        const auto clipId = arranger ? levelsRecordClipId.load(std::memory_order_relaxed) : 0;
                        const int64_t clipStart = levelsRecordClipStart.load(std::memory_order_relaxed);
                        const int64_t absolute = midiAbsoluteTick.load(std::memory_order_relaxed);
                        const int64_t localTick = arranger ? absolute - clipStart : midiTick.load(std::memory_order_relaxed);
                        if (arranger && (!clipId || localTick < 0)) {
                            levelHitMask &= ~(uint64_t(1) << index);
                            continue;
                        }
                        const int microtick = int(std::clamp<int64_t>(localTick, 0, midi_grid::max_record_microticks - 1));
                        const int pattern = activePattern.load(std::memory_order_relaxed);
                        const int grid = (hit.firstRepeat || recordQuantizeEnabled.load(std::memory_order_relaxed))
                            ? midi_grid::recordGrid(recordGridTicks.load(std::memory_order_relaxed)) : 0;
                        const int loopLength = clipId ? 0 :
                            sequenceLengthTicks(pattern);
                        auto timing = earlyLevelDownbeat ? midi_grid::RecordOnset{arranger ? microtick : 0, 0} :
                            midi_grid::record_onset(microtick, midi_grid::gridStep(grid) <= hit.maxGrid ? grid : 0,
                                                   loopLength, hit.quantizeOffset);
                        if (arranger && arrangerLoopEnabled.load(std::memory_order_relaxed) &&
                            clipStart + timing.tick >= arrangerLoopEndTick()) timing = {microtick, 0};
                        const int onset = timing.tick;
                        levelRecorded[w % levelRecordCapacity] = {source, hit.pitch, hit.velocity,
                            onset, pattern, std::max(256, hit.duration), clipId, false,
                            midiRenderTick.load(std::memory_order_relaxed) + uint64_t(timing.forward), requestedStop};
                        const bool padHold = keygroupGate || (sounding && !levelInstrument && followsNote &&
                            (sounding->soundKit ? (*sounding->soundKit)[size_t(source)].gated :
                                                 slots[size_t(source)].gated.load(std::memory_order_relaxed)));
                        if (sounding && (levelInstrument || padHold || sounding->noteOrigin == PadNoteOrigin::Levels) && hit.duration < 0) {
                            sounding->levelRecordPitch = sounding->instrument ? sounding->synthNote : hit.pitch;
                            sounding->synthRecordOnset = onset;
                            sounding->synthRecordPattern = pattern;
                            sounding->synthRecordClip = clipId;
                            sounding->synthRecordAge = sounding->age;
                            sounding->synthRecordTempo = transportTempo;
                        }
                        levelRecordWrite.store(w+1,std::memory_order_release);
                    }
                }
                levelHitMask &= ~(uint64_t(1) << index);
            } else hit.frames -= 1.0;
        }
        if (running) {
            if (countInBeats != 0) {
                const double framesPerBeat = double(audio_rate) * 60.0 / double(transportTempo) * 4.0 / meter.unit;
                if (beatFramesLeft <= 0.0) {
                    if (countInBeats > 0) {
                        clickSamplesLeft = std::max(1, int(audio_rate / 45));
                        clickPhase = 0.0;
                        clickAccent = countInBeats == (capturing && arrangerCapture.load(std::memory_order_relaxed)
                            ? 4 : meter.beats);
                        --countInBeats;
                        countInRemaining.store(countInBeats + 1, std::memory_order_relaxed);
                        if (countInBeats == 0) countInBeats = -1;
                    } else {
                        countInBeats = 0;
                        countInRemaining.store(0, std::memory_order_relaxed);
                        midiPhase = 0.0;
                        if (arrangerLoopCountIn) {
                            auto expected = LooperState::CountIn;
                            loopTake->state.compare_exchange_strong(expected, LooperState::Recording,
                                                                    std::memory_order_release);
                        } else {
                            midiTick.store((playlistModeForBlock || sequenceMonitorForBlock) ?
                                int(midiAbsoluteTick.load(std::memory_order_relaxed) % transportLength) : 0,
                                std::memory_order_relaxed);
                        }
                        sequenceRecordReady.store(true, std::memory_order_release);
                    }
                    beatFramesLeft += framesPerBeat;
                }
                beatFramesLeft -= 1.0;
            }
            // Accept slightly early first-chord strikes in the final 150 ms before beat one.
            // This flag is published by the audio clock, not a UI wall timer.
            countInGraceWindow.store(countInBeats == -1 && beatFramesLeft <= double(audio_rate) * 0.150,
                                     std::memory_order_release);
            if (countInBeats != 0) {
                // Count-in occupies one bar before sequence playback.
                if (clickSamplesLeft > 0) {
                    const float progress = float(clickSamplesLeft) / float(std::max(1u, audio_rate / 45));
                    const float click = std::sin(float(clickPhase)) * progress * (clickAccent ? 0.32f : 0.22f);
                    output[2 * frame] = int32_t(click * 2147483647.0f);
                    output[2 * frame + 1] = output[2 * frame];
                    clickPhase += 6.283185307179586 * (clickAccent ? 1450.0 : 1000.0) / double(audio_rate);
                    --clickSamplesLeft;
                } else { output[2 * frame] = 0; output[2 * frame + 1] = 0; }
                if (arrangerLoopCountIn && monitorLooper) {
                    float left = float(output[2 * frame]) / 2147483648.0f;
                    float right = left;
                    mixLooper(*loopTake, float(inputL) / 2147483648.f, float(inputR) / 2147483648.f,
                              true, left, right);
                    output[2 * frame] = int32_t(double(std::clamp(left, -1.f, 1.f)) * 2147483647.0);
                    output[2 * frame + 1] = int32_t(double(std::clamp(right, -1.f, 1.f)) * 2147483647.0);
                }
                continue;
            }
            // The Arranger and sequences share quarter-note ticks. Each transport
            // converts those ticks to samples using its current tempo.
            const double framesPerMidiTick = double(audio_rate) * 60.0 /
                ((syncTempo > 0. ? syncTempo : double(transportTempo)) * 1024.0);
            if (midiPhase <= 0.0) {
                const uint64_t renderedTick = midiRenderTick.fetch_add(1, std::memory_order_relaxed) + 1;
                const int tick = midiTick.load(std::memory_order_relaxed);
                if (sequenceOut || activeMidiTracks) {
                    midiOutTick = renderedTick;
                    midiOutWhen = outputTime(unsigned(frame));
                    midiOutDurationLimit = std::max(1, transportLength - tick);
                    if (sequenceOut) midiNoteOutput.releaseDue(midiOutTick, midiOutWhen);
                    for (auto pending = activeMidiTracks; pending; pending &= pending - 1)
                        arrangerMidiNotes[size_t(__builtin_ctz(pending))].releaseDue(midiOutTick, midiOutWhen);
                }
                if ((normalPadRepeat || syncedRatchet || arpHeld) && !exportForBlock) {
                    const int64_t absolute = midiAbsoluteTick.load(std::memory_order_relaxed);
                    const bool record = recording.load(std::memory_order_relaxed) &&
                        (!playlistModeForBlock || (repeatClip && absolute >= repeatClip->position));
                    int repeatTick = playlistModeForBlock ? int(absolute) : tick;
                    int loopRemaining = transportLength - tick;
                    if (record && repeatClip) {
                        const auto local = absolute - repeatClip->position;
                        const auto loopLength = repeatClip->loop
                            ? std::min(repeatClip->loopLength, repeatClip->sourceLength - repeatClip->sourceOffset) : 0;
                        repeatTick = int(repeatClip->sourceOffset +
                            (loopLength > 0 ? (local + repeatClip->loopPhase) % loopLength : local));
                        loopRemaining = loopLength > 0
                            ? int(repeatClip->sourceOffset + loopLength - repeatTick) : midi_grid::max_record_microticks;
                        if (arrangerLoopEnabled.load(std::memory_order_relaxed))
                            loopRemaining = std::min<int64_t>(loopRemaining, arrangerLoopEndTick() - absolute);
                    }
                    auto hit = midi_grid::RepeatHit{};
                    unsigned ratchetVelocity = 0;
                    int ratchetKey = -1;
                    if (syncedRatchet) {
                        for (size_t key = 0; key < levelsPadHeld.size(); ++key) {
                            if (!levelsPadHeld[key].load(std::memory_order_acquire)) continue;
                            const int division = std::min(128, selectedRepeat * ratchetDivisions[key]);
                            const auto candidate = midi_grid::repeatHitAt(repeatTick, division, swing, 2);
                            if (candidate.tick < 0) continue;
                            // All Ratchet pads play the same source. Coincident subdivisions
                            // produce one strike, with the shorter gate of the overlapping rolls.
                            if (hit.tick < 0 || candidate.duration < hit.duration) hit = candidate;
                            const int velocity = std::clamp(levelsPadVelocity[key].load(std::memory_order_relaxed), 1, 127);
                            if (unsigned(velocity) > ratchetVelocity) {
                                ratchetVelocity = unsigned(velocity);
                                ratchetKey = int(key);
                            }
                        }
                    } else {
                        hit = midi_grid::repeatHitAt(repeatTick, arpMode ? arpRate : repeatDivisionForBlock, swing);
                    }
                    hit.duration = std::clamp(hit.duration, 1, std::max(1, loopRemaining));
                    playPadRepeats(frame, hit, record, renderedTick, record && repeatClip ? repeatClip->id : 0,
                                   absolute, ratchetVelocity, ratchetKey);
                }

                const bool clickEnabled = !exportForBlock && !looperOwnsClick &&
                    metronomeEnabled.load(std::memory_order_relaxed);
                const auto absolute = midiAbsoluteTick.load(std::memory_order_relaxed);
                auto clickMeter = meter;
                int64_t clickTick = playlistModeForBlock ? absolute : tick;
                int clickTrack = int(playlistTrackTypes.size());
                if (!playlistModeForBlock) {
                    int pattern = transportPattern;
                    int sourceTick = tick;
                    int64_t songSegmentStart = -1;
                    if (songClips) {
                        const auto after = std::upper_bound(songClips->begin(), songClips->end(), absolute,
                            [](int64_t position, const auto& clip) { return position < clip.position; });
                        if (after != songClips->begin()) {
                            const auto& clip = *std::prev(after);
                            pattern = opensampl_playlist::sequenceIndex(clip.source);
                            const int64_t local = absolute - clip.position;
                            sourceTick = int(opensampl_playlist::sourceTick(clip, local));
                            if (sourceTick >= 0 && pattern >= 0) {
                                const int64_t repeatTick = local % clip.loopLength;
                                songSegmentStart = absolute - repeatTick;
                                midiOutDurationLimit = int(std::min<int64_t>(clip.loopLength - repeatTick,
                                                                            midi_grid::max_record_microticks));
                                if (repeatTick == 0) {
                                    // Retire only the outgoing Song voices, before striking the new downbeat.
                                    for (unsigned i = 0; i < activeVoiceCount; ++i) {
                                        const unsigned index = activeVoiceIndices[i];
                                        if (voices[index].active && voices[index].songSegmentStart >= 0)
                                            retireVoice(index, true);
                                    }
                                }
                                if (clickEnabled) {
                                    clickMeter = meters[size_t(sequenceMeter[size_t(pattern)].load(std::memory_order_relaxed))];
                                    clickTick = sourceTick;
                                }
                            }
                        }
                    }
                    if (sourceTick >= 0) {
                        const bool hasNotes = triggerMidiNotes(pattern, sourceTick, -1, 0, renderedTick, songSegmentStart);
                        const int step = stepAtTick(sourceTick % (songClips ? sequenceBarTicks(pattern) : barTicks));
                        if (step >= 0 && !hasNotes) {
                            for (unsigned pad = 0; pad < 128; ++pad) {
                                if (livePadErase && erasePadHeld[pad].load(std::memory_order_relaxed)) continue;
                                const auto velocity = patterns[size_t(pattern)][pad][size_t(step)].load(std::memory_order_relaxed);
                                if (velocity) {
                                    const int pitch = midi_grid::drum_key_for_pad(int(pad));
                                    startVoice(pad, velocity, true, 60, 16, 0, -1, pattern, 0, false, pitch, -1, 0, {},
                                               songSegmentStart);
                                    sendSequencedNote(-1, pitch, velocity, 256);
                                }
                            }
                        }
                    }
                }
                // Playlist timeline is independent of the pattern loop. Each
                // clip can start at any bar and references an existing pattern.
                if (arrangerForBlock) {
                    playback->visitPatterns(absolute, [&](const auto& clip, int pattern) {
                        // A placed copy of the auditioned sequence must not double its notes.
                        if (sequenceMonitorForBlock && pattern == transportPattern) return;
                        // The legacy sampler is the sole owner of pattern playback.
                        // Audio and automation tracks must never trigger drum voices;
                        // their renderers will be connected through the typed engine.
                        if (clip.track < 0 || clip.track >= int(playlistTrackTypes.size()) ||
                            (!trackNeedsSignal(clip.track) && !(activeMidiTracks & (uint32_t(1) << clip.track)))) return;
                        const int type = playlistTrackTypes[size_t(clip.track)].load(std::memory_order_relaxed);
                        if (!allowsPattern(type)) return;
                        const int64_t local = absolute - clip.position;
                        const int64_t source = opensampl_playlist::sourceTick(clip, local);
                        if (source < 0) return;
                        const int64_t patternLength = int64_t(sequenceLengthTicks(pattern));
                        const int64_t patternTick = source % patternLength;
                        // A single click follows the uppermost audible pattern
                        // track when clips overlap, including trims and loops.
                        if (!sequenceMonitorForBlock && clickEnabled && clip.track < clickTrack) {
                            clickTrack = clip.track;
                            clickMeter = meters[size_t(sequenceMeter[size_t(pattern)].load(std::memory_order_relaxed))];
                            clickTick = patternTick;
                        }
                        if ((activeMidiTracks & (uint32_t(1) << clip.track)) || (sequenceOut && clip.track == sequenceOutTrack)) {
                            int64_t remaining = clip.length - local;
                            if (arrangerLoopEnabled.load(std::memory_order_relaxed))
                                remaining = std::min(remaining, arrangerLoopEndTick() - absolute);
                            midiOutDurationLimit = int(std::clamp<int64_t>(remaining, 1, midi_grid::max_record_microticks));
                        }
                        if (triggerMidiNotes(pattern, int(patternTick), clip.track, clip.id, renderedTick)) return;
                        if (const int step = stepAtTick(int(patternTick) % sequenceBarTicks(pattern)); step >= 0) {
                            for (unsigned pad = 0; pad < 128; ++pad) {
                                const auto velocity = patterns[size_t(pattern)][pad][step].load(std::memory_order_relaxed);
                                if (velocity) {
                                    const int pitch = midi_grid::drum_key_for_pad(int(pad));
                                    if (trackPlaysLocally(clip.track))
                                        startVoice(pad, velocity, true, 60, 16, 0, clip.track, pattern, clip.id, false, pitch);
                                    sendSequencedNote(clip.track, pitch, velocity, 256);
                                }
                            }
                        }
                    });
                }
                if (clickEnabled) {
                    const int beatTicks = 4 * opensampl_playlist::ticksPerBeat / clickMeter.unit;
                    if (clickTick % beatTicks == 0) {
                        clickSamplesLeft = std::max(1, int(audio_rate / 45));
                        clickPhase = 0.0;
                        clickAccent = clickTick % (beatTicks * clickMeter.beats) == 0;
                    }
                }
                midiPhase += framesPerMidiTick;
                const int nextTick = (tick + 1) % transportLength;
                midiTick.store(nextTick, std::memory_order_relaxed);
                if (nextTick % 256 == 0) currentStep.store(nextTick / 256, std::memory_order_relaxed);
                if (!songClips && !arrangerForBlock && nextTick == 0 && songMode.load(std::memory_order_relaxed)) {
                    songPosition.store((songPosition.load(std::memory_order_relaxed) + 1) %
                                       std::max(1, songLength.load()), std::memory_order_relaxed);
                    transportPattern = audibleSequence();
                    updateTiming();
                    beatFramesLeft = 0.0;
                        }
                const bool vocalTake = capturing && captureArrangerForBlock;
                const int64_t nextAbsoluteTick = midiAbsoluteTick.load(std::memory_order_relaxed) + 1;
                const int64_t vocalEnd = vocalTake ? arrangerCaptureEndTick.load(std::memory_order_relaxed) : 0;
                if (vocalEnd > 0 && nextAbsoluteTick >= vocalEnd) {
                    // A WAV is linear. Close it at the boundary and let the transport loop.
                    capturing = false;
                    requestCaptureStop();
                }
                if (!exportForBlock && arrangerForBlock &&
                    arrangerLoopEnabled.load(std::memory_order_relaxed) &&
                    (!vocalTake || vocalEnd > 0)) {
                    midiAbsoluteTick.store(nextAbsoluteTick >= arrangerLoopEndTick() ? arrangerLoopStartTick() : nextAbsoluteTick,
                                           std::memory_order_relaxed);
                } else {
                    const auto nextAbsolute = midiAbsoluteTick.fetch_add(1, std::memory_order_relaxed) + 1;
                    if (songClips && nextAbsolute >= songClips->back().position + songClips->back().length) {
                        playing.store(false, std::memory_order_relaxed);
                        stopGeneration.fetch_add(1, std::memory_order_release);
                        silenceMixFxRequested.store(true, std::memory_order_release);
                    }
                }
            }
            midiPhase -= 1.0;

        }
        if (idleRepeat && !running) {
            if (idleRepeatPhase <= 0.0) {
                playPadRepeats(frame, midi_grid::repeatHitAt(idleRepeatTick, arpMode ? arpRate : repeatDivisionForBlock, swing),
                               false, 0, 0, 0);
                idleRepeatTick = (idleRepeatTick + 1) % midi_grid::microticks_per_bar;
                idleRepeatPhase += double(audio_rate) * 60.0 / (double(transportTempo) * 1024.0);
            }
            idleRepeatPhase -= 1.0;
        }
        arrangerPadTimeFxPool[arrangerPadTimeFxClearIndex].clearStep();
        arrangerPadTimeFxClearIndex = (arrangerPadTimeFxClearIndex + 1) % arrangerPadTimeFxPool.size();
        float left = 0.0f, right = 0.0f;
        std::array<float,128> padMixL {}, padMixR {};
        auto activePadMask = padServiceMask;
        float duckPeak = 0.f, duckGain = 1.f, sampleEqMono = 0.f;
        bool hasProcessedSequencePads = false;
        if (duckActive) {
            const float next = std::min(1.f, 4.f * motherDuckyPreviousPeak);
            motherDuckyEnvelope += (next - motherDuckyEnvelope) *
                (next > motherDuckyEnvelope ? duckAttack : duckRelease);
            duckGain -= duckDepth * motherDuckyEnvelope;
            motherDuckyColorSlew += std::clamp(duckColor - motherDuckyColorSlew, -.004f, .004f);
        }
        const auto duckAndColor = [this, duckGain](float& l, float& r) {
            if (motherDuckyColorSlew > 0.f) {
                // The soft knee adds harmonics without boosting the target peak.
                const float color = 1.25f * motherDuckyColorSlew;
                l /= 1.f + color * std::abs(l);
                r /= 1.f + color * std::abs(r);
            }
            l *= duckGain;
            r *= duckGain;
        };
        float looperInstrumentL = 0.f, looperInstrumentR = 0.f;
        ++instrumentMixerFrame;
        const double lfoBeatsPerFrame = effectTempo / (60. * audio_rate);
        // Fixed-size per-frame Arranger buses: no callback allocations.
        std::array<float, arrangerTrackCount> clipBusL {}, clipBusR {};
        uint32_t activeTrackMask = trackServiceMask;
        const auto addClipBus = [&](size_t track, float l, float r) {
            activeTrackMask |= uint32_t(1) << track;
            clipBusL[track] += l;
            clipBusR[track] += r;
        };
        const double currentArrangerTick = arrangerForBlock
            ? double(midiAbsoluteTick.load(std::memory_order_relaxed)) -
                  std::max(0.0, midiPhase) * audioClipTicksPerFrame
            : 0.0;
        if (externalTimeline) {
            // The MIDI counter points at the next tick while midiPhase counts down to it.
            double tick = currentArrangerTick;
            if (externalCycle && midiPhase > 0 && tick < externalCycleStart * 1024.0 &&
                midiAbsoluteTick.load(std::memory_order_relaxed) == int64_t(externalCycleStart * 1024.0))
                tick += (externalCycleEnd - externalCycleStart) * 1024.0;
            const double ppq = std::max(0.0, tick / 1024.0);
            const double bar = double(sequenceMonitorForBlock ? projectBarTicks() : barTicks) / 1024.0;
            const external::ExternalFx::EffectTransport transport {
                true, playing.load(std::memory_order_relaxed), externalCycle,
                ppq, double(transportTempo), bar * std::floor(ppq / bar),
                externalCycleStart, externalCycleEnd,
                sequenceMonitorForBlock ? loopMeter.beats : meter.beats,
                sequenceMonitorForBlock ? loopMeter.unit : meter.unit,
                arrangementEnd, arrangerCursor
            };
            external::ExternalFx::setEffectTransport(transport);
            if (frame == 0) externalBlockTransport = transport;
        }
        const bool profileThisFrame = frame == profileFrame;
        auto mixStageStart = profileThisFrame ? ProfileClock::now() : ProfileClock::time_point {};
        const auto finishMixStage = [&](unsigned stage) {
            if (!profileThisFrame) return;
            const auto now = ProfileClock::now();
            profileTimes[stage] = now - mixStageStart;
            mixStageStart = now;
        };
        for (unsigned activeIndex = 0; activeIndex < activeVoiceCount; ++activeIndex) {
            const unsigned voiceIndex = activeVoiceIndices[activeIndex];
            auto& voice = voices[voiceIndex];
            const unsigned pad = voice.pad;
            const auto& control = voicePadControls[pad];
            const PadAssignment* sound = voice.soundKit ? &(*voice.soundKit)[pad] : nullptr;
            if (!voice.active || (!voice.sample && !voice.instrument)) continue;
            const bool useSavedMixer = sound && !(livePadMixer && voice.soundSequence == playingPadKit);
            if (!voice.instrument && ((useSavedMixer ? sound->muted : slots[pad].muted.load(std::memory_order_relaxed)) ||
                (anySolo && !solo[pad].load(std::memory_order_relaxed)))) {
                voice.active = false;
                continue;
            }
            const auto* patternClip = voice.arrangerClipId ? voiceClip(voiceIndex) : nullptr;
            if (voice.arrangerClipId &&
                (!arrangerForBlock || !trackNeedsSignal(voice.arrangerTrack) || !patternClip ||
                 (sequenceMonitorForBlock && voice.soundSequence == transportPattern))) {
                voice.active = false;
                opensampl_knob_fx::ExternalFx::stopInstrument(voice.pluginVoice);
                if (voice.instrument) {
                    voice.xland.reset();
                    voice.instrument.reset();
                }
                releaseArrangerPadTimeFx(voice);
                continue;
            }
            const auto& slot = slots[pad];
            const double stretch = voice.chop ? 1.0 : sound ? sound->stretch : control.stretch;
            const double ageSeconds = voice.age / double(audio_rate);
            const float basePan = (useSavedMixer ? sound->pan : control.pan) + voice.notePan;
            // A live voice can follow edits to its own kit. Once another
            // sequence is selected, keep the sounding pad's captured settings.
            const bool liveLfo = !voice.chop && !voice.instrument && !sound &&
                voice.lfoSequence == playingPadKit;
            const auto lfo = liveLfo ? readPadLfo(slot) : voice.lfo;
            const float depth = lfo.depth;
            const int modTarget = lfo.target;
            float modulation = 0.f;
            if (depth > 0.f) {
                const double cycles = opensampl_sample_lfo::cycles(lfo.rate, lfo.division,
                    lfo.free ? double(sampleLfoFrame - voice.lfoOrigin.frame) / audio_rate : ageSeconds,
                    lfo.free ? sampleLfoBeats - voice.lfoOrigin.beats : voice.lfoBeats);
                modulation = depth * opensampl_sample_lfo::value(lfo.shape, cycles);
            }
            const float pan = std::clamp(basePan +
                (modTarget == opensampl_sample_lfo::Pan ? modulation / 12.f : 0.f), -1.f, 1.f);
            const float padGain = useSavedMixer ? sound->gain : control.gain;
            float voiceL = 0.f, voiceR = 0.f;
            if (voice.articulationHits > 0) {
                if (voice.articulationGate && !held[voice.gatePad].load(std::memory_order_relaxed))
                    voice.articulationHits = 0;
                else if (voice.age >= voice.articulationNext) {
                    voice.position = voice.reverse ? double(voice.end - 1) : double(voice.begin);
                    voice.articulationNext += voice.articulationPeriod;
                    --voice.articulationHits;
                }
            }
            const bool zoneLoop = voice.sampleLoopEnd > voice.sampleLoopBegin + 1;
            if (zoneLoop && !voice.reverse && voice.position >= double(voice.sampleLoopEnd)) {
                const auto restart = voice.sampleLoopBegin + voice.sampleLoopCrossfade;
                const double length = double(voice.sampleLoopEnd - restart);
                voice.position = double(restart) + std::fmod(voice.position - double(voice.sampleLoopEnd), length);
            } else if (zoneLoop && voice.reverse && voice.position < double(voice.sampleLoopBegin)) {
                const double length = double(voice.sampleLoopEnd - voice.sampleLoopBegin);
                voice.position = double(voice.sampleLoopEnd - 1) -
                    std::fmod(double(voice.sampleLoopBegin) - voice.position, length);
            }
            const bool sampleEnded = !voice.instrument &&
                (voice.position < double(voice.begin) || voice.position >= double(voice.end)) &&
                (voice.chop || !(sound ? sound->loop : control.loop));
            const bool gatedPad = !voice.instrument && (sound ? sound->gated : control.gated);
            bool padReleased = false;
            if (!voice.instrument && voice.muteGroupFade < 0 && (voice.nativeKeygroup || ageSeconds >= .004) &&
                (gatedPad || voice.nativeKeygroup || voice.noteOrigin == PadNoteOrigin::Levels)) {
                const int levelKey = voice.synthLevelKey;
                const bool released = levelKey >= 0 && voice.durationSeconds < 0.0
                    ? page.load(std::memory_order_relaxed) != 9 ||
                        !levelsPadHeld[size_t(levelKey)].load(std::memory_order_relaxed)
                    : !voice.sequenced && !held[voice.gatePad].load(std::memory_order_relaxed);
                padReleased = released;
                if (released && !voice.nativeKeygroup) {
                    finishVoiceRecording(voice);
                    if (gatedPad) voice.muteGroupFade = opensampl_mute_group::fadeFrames;
                }
            }
            const bool sampleGateEnded = !voice.instrument &&
                voice.durationSeconds >= 0.0 && ageSeconds >= voice.durationSeconds;
            bool sourceEnded = sampleEnded || (sampleGateEnded && !voice.nativeKeygroup);
            float keygroupAmplitude = 1.f;
            if (voice.nativeKeygroup) {
                const auto& envelope = voice.keygroupEnvelope;
                keygroupAmplitude = opensampl_keygroup::heldLevel(envelope, float(ageSeconds));
                const bool released = padReleased || sampleGateEnded ||
                    (voice.externalGateReleased && !voice.keygroupPedalHeld);
                if (!envelope.oneShot && released && voice.releaseStarted < 0.0) {
                    voice.releaseStarted = ageSeconds;
                    voice.releaseLevel = keygroupAmplitude;
                    finishVoiceRecording(voice);
                }
                if (voice.releaseStarted >= 0.0) {
                    keygroupAmplitude = opensampl_keygroup::releaseLevel(envelope, float(voice.releaseLevel),
                        float(ageSeconds - voice.releaseStarted));
                    sourceEnded |= keygroupAmplitude <= 0.f;
                } else if (envelope.oneShot && keygroupAmplitude <= 0.f &&
                           ageSeconds >= envelope.attack + envelope.hold + envelope.decay) {
                    sourceEnded = true;
                }
            }
            if (voice.instrument) {
                const bool gateEnded = voice.durationSeconds >= 0.0 && ageSeconds >= voice.durationSeconds;
                // A tap released between callbacks must still reach the amp
                // envelope before the direct-play voice starts its release.
                const bool padReleased = !voice.sequenced && ageSeconds >= .012 &&
                    !held[pad].load(std::memory_order_relaxed);
                const bool levelReleased = voice.externalNote < 0 && voice.sequenced && voice.durationSeconds < 0.0 &&
                    (page.load(std::memory_order_relaxed) != 9 ||
                     voice.synthLevelKey < 0 ||
                     !levelsPadHeld[size_t(voice.synthLevelKey)].load(std::memory_order_relaxed));
                if (!voice.synthReleased && (gateEnded || padReleased || levelReleased || voice.externalGateReleased)) {
                    if (voice.pluginVoice) opensampl_knob_fx::ExternalFx::releaseInstrument(voice.pluginVoice);
                    else if (!voice.instrument->xland) voice.synth.noteOff(voice.synthNote);
                    voice.synthReleased = true;
                    finishVoiceRecording(voice);
                }
                if (voice.pluginVoice) {
                    sourceEnded = !opensampl_knob_fx::ExternalFx::renderInstrument(
                        voice.pluginVoice, voiceL, voiceR, effectTempo, playing.load(std::memory_order_relaxed));
                    const float level = voice.instrument->controls[opensampl_instruments::outputControl];
                    voiceL *= level;
                    voiceR *= level;
                } else if (voice.instrument->xland) {
                    const auto& controls = voice.instrument->controls;
                    sourceEnded = !voice.xland.mix(*voice.instrument->xland, controls.data(),
                                                   voice.synthReleased, voiceL, voiceR);
                    float output = voice.instrument->xland->outputTrim;
                    const float peak = std::max(std::abs(voiceL), std::abs(voiceR)) * output;
                    constexpr float knee = .45f;
                    if (peak > knee) {
                        // Linked soft knee catches louder notes and tails without changing pan.
                        const float excess = peak - knee;
                        output *= (knee + excess / (1.f + excess / .35f)) / peak;
                    }
                    output *= controls[opensampl_instruments::outputControl];
                    voiceL *= output;
                    voiceR *= output;
                } else {
                    if (frame == 0 && voice.synthReleased && voice.instrument->patch.bell.bank)
                        voice.synth.reclaimQuietBellReleases();
                    voiceL = voiceR = voice.synth.next() * voice.gain;
                    sourceEnded = voice.synth.activeVoices() == 0;
                }
            } else if (!sourceEnded) {
                if (voice.position < double(voice.begin) || voice.position >= double(voice.end)) {
                    voice.position = voice.reverse ? double(voice.end - 1) : double(voice.begin);
                }
                const size_t index = size_t(voice.position);
                const size_t next = zoneLoop && !voice.reverse && index + 1 == voice.sampleLoopEnd ?
                    voice.sampleLoopBegin : std::min(index + 1, voice.end - 1);
                const float fraction = float(voice.position - double(index));
                const auto& data = voice.sample->stereo;
                const float attack = sound ? sound->attack : control.attack;
                const float env = voice.nativeKeygroup ? keygroupAmplitude : opensampl_sample_pad::envelopeLevel(
                    ageSeconds, attack, sound ? sound->decay : control.decay,
                    sound ? sound->sustain : control.sustain);
                const bool liveOnset = !voice.sequenced || voice.externalNote >= 0;
                const float onset = liveOnset && !voice.nativeKeygroup ?
                    opensampl_sample_pad::liveOnsetGain(ageSeconds, attack) : 1.f;
                const double remaining = voice.reverse ? (voice.position - double(voice.begin)) : (double(voice.end) - voice.position);
                const float release = sound ? sound->release : control.release;
                const float tail = opensampl_sample_pad::releaseTail(remaining,
                    std::max(.0001, voice.increment * stretch), audio_rate, release,
                    zoneLoop || (!voice.chop && (sound ? sound->loop : control.loop)));
                const float fadeIn = sound ? sound->fadeIn : control.fadeIn;
                const float fadeOut = sound ? sound->fadeOut : control.fadeOut;
                float fade = 1.f;
                if (fadeIn > 0.f || fadeOut > 0.f) {
                    const double length = double(voice.end - voice.begin - 1);
                    const double elapsed = voice.reverse ? double(voice.end - 1) - voice.position :
                                                           voice.position - double(voice.begin);
                    fade = opensampl_sample_pad::fadeGain(elapsed, length, fadeIn, fadeOut);
                }
                float articulationFade = 1.f;
                if (voice.articulation) {
                    const double since = voice.age - (voice.articulationNext - voice.articulationPeriod);
                    articulationFade = std::clamp(float(since / 24.), 0.f, 1.f);
                    if (voice.articulationHits > 0)
                        articulationFade *= std::clamp(float((voice.articulationNext - voice.age) / 24.), 0.f, 1.f);
                    if (voice.articulation == 2 && voice.articulationHits > 0)
                        articulationFade *= std::clamp(float((voice.articulationPeriod * .5 - since) / 24.), 0.f, 1.f);
                }
                const float gain = voice.gain * padGain * env * onset * tail * fade * articulationFade;
                if (voice.nativeKeygroup) {
                    const auto renderChannel = [&](unsigned channel) {
                        const size_t end = zoneLoop && !voice.reverse ? voice.sampleLoopEnd : voice.end;
                        const float sample = opensampl_keygroup::cubic(data, voice.position, voice.begin, end, channel);
                        if (!zoneLoop || voice.reverse || !voice.sampleLoopCrossfade) return sample;
                        const double offset = voice.position - double(end - voice.sampleLoopCrossfade);
                        if (offset < 0.) return sample;
                        const float blend = float(offset / double(voice.sampleLoopCrossfade));
                        const float incoming = opensampl_keygroup::cubic(data,
                            double(voice.sampleLoopBegin) + offset, voice.sampleLoopBegin, end, channel);
                        return sample + blend * (incoming - sample);
                    };
                    voiceL = renderChannel(0) * gain;
                    voiceR = renderChannel(1) * gain;
                } else {
                    voiceL = (data[2 * index] + (data[2 * next] - data[2 * index]) * fraction) * gain;
                    voiceR = (data[2 * index + 1] + (data[2 * next + 1] - data[2 * index + 1]) * fraction) * gain;
                }
            }
            if (voice.muteGroupFade == 0 ||
                (sourceEnded && voice.articulationHits == 0 && (!voice.hasTimeFx || voice.timeFxTailFrames-- <= 0))) {
                if (!voice.instrument && voice.synthRecordOnset >= 0) finishVoiceRecording(voice);
                voice.active = false;
                opensampl_knob_fx::ExternalFx::stopInstrument(voice.pluginVoice);
                releaseArrangerPadTimeFx(voice);
                continue;
            }
            if (modTarget == opensampl_sample_lfo::Cutoff && depth > 0.f)
                voice.lfoFilter.process(voiceL, voiceR, modulation, depth, float(audio_rate));
            voice.age += 1.0;
            voice.lfoBeats += lfoBeatsPerFrame;
            float clipEnvelope = voice.arrangerClipId == 0 ? 1.f : 0.f;
            const bool routed = arrangerForBlock && voice.arrangerTrack >= 0 &&
                voice.arrangerTrack < arrangerTrackCount;
            if (routed && patternClip) {
                const int64_t localTick = int64_t(std::floor(currentArrangerTick - double(patternClip->position)));
                clipEnvelope = float(opensampl_playlist::envelope(*patternClip, localTick));
            }
            if (voice.instrument) {
                const int track = routed ? voice.arrangerTrack : -1;
                const int sequence = voice.instrumentSequence;
                const float l = voiceL * clipEnvelope * (1.f - std::max(0.f, voice.notePan));
                const float r = voiceR * clipEnvelope * (1.f + std::min(0.f, voice.notePan));
                // Tap live notes before shared mixer inserts, where Arranger
                // playback can share the same instrument and track.
                if (sequence == looperInstrumentSequence && voice.instrument == looperInstrument &&
                    !voice.arrangerClipId && (!voice.sequenced || voice.externalNote >= 0 || voice.synthLevelKey >= 0)) {
                    looperInstrumentL += l;
                    looperInstrumentR += r;
                }
                const auto& rack = voice.instrument->mixerInserts;
                auto& route = instrumentRoutes[voiceIndex];
                if (route.instrument != voice.instrument.get() || route.track != track)
                    route = {voice.instrument.get(), track, -1, rackHasSignal(rack)};
                auto* bus = route.bus < 0 ? nullptr : &instrumentMixerBuses[size_t(route.bus)];
                if (bus && (bus->sequence != sequence || bus->track != track)) bus = nullptr;
                if (!bus && route.inserts) {
                    auto* available = static_cast<InstrumentMixerBus*>(nullptr);
                    for (auto& candidate : instrumentMixerBuses) {
                        if (candidate.sequence == sequence && candidate.track == track) { bus = &candidate; break; }
                        if (!candidate.tail || candidate.lastInputFrame != instrumentMixerFrame) {
                            if (!available || candidate.tail < available->tail) available = &candidate;
                        }
                    }
                    if (!bus && available) {
                        bus = available;
                        bus->chain.clearTails();
                        bus->sequence = sequence;
                        bus->track = track;
                        bus->configuredBlock = instrumentMixerBlock - 1;
                    }
                    route.bus = bus ? int(bus - instrumentMixerBuses.data()) : -1;
                }
                if (bus) {
                    if (bus->configuredBlock != instrumentMixerBlock)
                        configureInstrumentBus(*bus, rack);
                    bus->lastInputFrame = instrumentMixerFrame;
                    bus->left += l;
                    bus->right += r;
                    bus->tail = bus->tailFrames;
                    activeInstrumentBuses |= uint32_t(1) << (bus - instrumentMixerBuses.data());
                } else if (routed) {
                    meterInstrument(sequence, l, r);
                    const auto row = size_t(track);
                    const float gain = arrangerGain[row].load(std::memory_order_relaxed);
                    const float pan = arrangerPan[row].load(std::memory_order_relaxed);
                    voice.lastLeft = l * gain * std::min(1.f, 1.f - pan);
                    voice.lastRight = r * gain * std::min(1.f, 1.f + pan);
                    addClipBus(row, voice.lastLeft, voice.lastRight);
                } else {
                    meterInstrument(sequence, l, r);
                    voice.lastLeft = l;
                    voice.lastRight = r;
                    left += l;
                    right += r;
                }
                voice.lastInstrumentBus = bus ? int(bus - instrumentMixerBuses.data()) : -1;
                if (bus) {
                    voice.lastLeft = l;
                    voice.lastRight = r;
                }
                voice.lastTrack = routed ? track : -2;
                continue;
            }
            if (routed && voice.hasTimeFx) {
                voiceL *= clipEnvelope;
                voiceR *= clipEnvelope;
            }
            // Dedicated per-pad three-band EQ (low/mid/high).
            voice.eqLpL += voiceEqLowCoeff * (voiceL - voice.eqLpL);
            voice.eqLpR += voiceEqLowCoeff * (voiceR - voice.eqLpR);
            voice.eqHpL += voiceEqHighCoeff * (voiceL - voice.eqHpL);
            voice.eqHpR += voiceEqHighCoeff * (voiceR - voice.eqHpR);
            if (!sound && !voiceEqReady[pad]) {
                voiceEqGains[pad][0] = std::pow(10.0f, slot.eqLow.load(std::memory_order_relaxed) / 20.0f);
                voiceEqGains[pad][1] = std::pow(10.0f, slot.eqMid.load(std::memory_order_relaxed) / 20.0f);
                voiceEqGains[pad][2] = std::pow(10.0f, slot.eqHigh.load(std::memory_order_relaxed) / 20.0f);
                voiceEqReady[pad] = true;
            }
            const auto& gains = sound ? voice.sequenceEqGains : voiceEqGains[pad];
            const float gl = gains[0];
            const float gm = gains[1];
            const float gh = gains[2];
            voiceL = voice.eqLpL * gl + (voice.eqHpL - voice.eqLpL) * gm + (voiceL - voice.eqHpL) * gh;
            voiceR = voice.eqLpR * gl + (voice.eqHpR - voice.eqLpR) * gm + (voiceR - voice.eqHpR) * gh;
            if (voice.sampleEq6) for (auto& band : voice.sampleEq6Bands) band.process(voiceL, voiceR);
            if (int(pad) == sampleEqPad) sampleEqMono += .5f * (voiceL + voiceR);
            // Traverse only enabled per-voice inserts. Time-based bus inserts
            // are deliberately excluded; their processing remains unchanged.
            uint8_t pendingInserts = voice.insertKit ? voice.sequenceInsertMask : voiceInsertMask[pad];
            while (pendingInserts != 0) {
                const unsigned fx = unsigned(__builtin_ctz(unsigned(pendingInserts)));
                pendingInserts &= uint8_t(pendingInserts - 1u);
                const auto& insert = voiceInsertSnapshot[pad][fx];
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
                    if (int(pad) == analyzedPad && int(fx) == analyzedSlot) {
                        compInput = std::max(compInput, envelope);
                        compReduction = std::max(compReduction, processorState.reductionDb);
                        compOutput = std::max(compOutput, std::max(std::abs(voiceL), std::abs(voiceR)));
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
                    if (!trackFxAnalyzing && !instrumentFxAnalyzing && int(pad) == analyzedPad && int(fx) == analyzedSlot) {
                        static constexpr float slopes[] {1.05f, .85f, 1.f, 1.f, 1.f, 1.f, 1.f, 1.f};
                        const auto load = [&](float driven, float shaped) {
                            const float slope = kind == 4 ? (driven > 0.f ? 1.4f : .8f) : slopes[kind];
                            return opensampl_fx::saturationLoad(driven * slope, shaped + (kind == 2 ? .015f : 0.f), wet * tone);
                        };
                        padInsertReduction = std::max({padInsertReduction, load(drivenL, shapedL), load(drivenR, shapedR)});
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
                if (!trackFxAnalyzing && !instrumentFxAnalyzing && int(pad) == analyzedPad && int(fx) == analyzedSlot)
                    measurePadInsert(dryL, dryR, voiceL, voiceR, wet);
                voiceL = dryL + (voiceL - dryL) * wet;
                voiceR = dryR + (voiceR - dryR) * wet;
                if (type == 11 && int(pad) == analyzedPad && int(fx) == analyzedSlot) {
                    const float before = std::max(std::abs(dryL), std::abs(dryR));
                    const float after = std::max(std::abs(voiceL), std::abs(voiceR));
                    if (before > 1.e-5f) limiterReduction = std::max(limiterReduction, 1.f - after / before);
                }
            }
            const float muteGroupGain = opensampl_mute_group::fadeGain(voice.muteGroupFade) *
                opensampl_sample_lfo::levelGain(modTarget, modulation, depth);
            float channelL = voiceL * muteGroupGain * (1.0f - std::max(0.0f, pan));
            float channelR = voiceR * muteGroupGain * (1.0f + std::min(0.0f, pan));
            blockPeakL[pad] = std::max(blockPeakL[pad], std::abs(channelL));
            blockPeakR[pad] = std::max(blockPeakR[pad], std::abs(channelR));
            bool extendedBus = false;
            if (voice.insertKit ? voice.hasExtendedFx : extendedPadMask[pad] != 0) {
                const int source = voice.insertKit ? voice.soundSequence : -1;
                const int track = routed ? voice.arrangerTrack : -1;
                int busIndex = -1;
                for (auto pending = activeExtendedPadBuses; pending; pending &= pending - 1) {
                    const auto index = unsigned(__builtin_ctzll(pending));
                    const auto& bus = extendedPadBuses[index];
                    if (bus.sequence == source && bus.track == track && bus.pad == int(pad)) {
                        busIndex = int(index); break;
                    }
                }
                if (busIndex < 0 && activeExtendedPadBuses != ~uint64_t(0)) {
                    busIndex = int(__builtin_ctzll(~activeExtendedPadBuses));
                    auto& bus = extendedPadBuses[size_t(busIndex)];
                    bus.sequence = source; bus.track = track; bus.pad = int(pad); bus.saved = bool(voice.insertKit);
                    activeExtendedPadBuses |= uint64_t(1) << unsigned(busIndex);
                }
                if (busIndex >= 0) {
                    auto& bus = extendedPadBuses[size_t(busIndex)];
                    if (bus.block != instrumentMixerBlock) {
                        bus.block = instrumentMixerBlock;
                        refreshExtendedBus(bus, voice.insertKit.get());
                    }
                    const float envelope = routed && !voice.hasTimeFx ? clipEnvelope : 1.f;
                    bus.left += channelL * envelope;
                    bus.right += channelR * envelope;
                    bus.tail = bus.tailLength;
                    extendedBus = true;
                }
            }
            if (extendedBus) {
                voice.lastLeft = voice.lastRight = 0.f;
            } else if (routed) {
                if (duckActive) {
                    if (int(pad) == duckSource)
                        duckPeak = std::max(duckPeak, std::max(std::abs(channelL), std::abs(channelR)));
                    else if (duckTarget(pad)) duckAndColor(channelL, channelR);
                }
                const size_t track = size_t(voice.arrangerTrack);
                const float envelope = voice.hasTimeFx ? 1.f : clipEnvelope;
                const float gain = arrangerGain[track].load(std::memory_order_relaxed);
                const float trackPan = arrangerPan[track].load(std::memory_order_relaxed);
                voice.lastLeft = channelL * (gain * envelope) * std::min(1.0f, 1.0f-trackPan);
                voice.lastRight = channelR * (gain * envelope) * std::min(1.0f, 1.0f+trackPan);
                voice.lastTrack = voice.arrangerTrack;
                const int target = knobFxPadSlot[pad];
                if (target >= 0) {
                    const auto slot = size_t(target);
                    auto& bus = knobFxTrackBus[track][slot];
                    bus.l += channelL * envelope;
                    bus.r += channelR * envelope;
                    touchedKnobTracks |= uint32_t(1) << track;
                    if (knobPadCanTail[slot]) knobFxTrackTail[track][slot] = 2 * audio_rate;
                } else {
                    addClipBus(track, voice.lastLeft, voice.lastRight);
                }
            } else {
                voice.lastLeft = channelL;
                voice.lastRight = channelR;
                voice.lastTrack = -1;
                if (voice.insertKit) {
                    hasProcessedSequencePads = true;
                    markPad(activePadMask, pad);
                    processedSequencePadL[pad] += channelL;
                    processedSequencePadR[pad] += channelR;
                } else {
                    markPad(activePadMask, pad);
                    padMixL[pad] += channelL;
                    padMixR[pad] += channelR;
                }
            }
            if (voice.instrument || sourceEnded) continue;
            if (voice.glideFrames)
                voice.increment = --voice.glideFrames ? voice.increment * voice.glideFactor : voice.glideTarget;
            double speed = voice.increment * stretch;
            if (modTarget == opensampl_sample_lfo::Pitch && modulation != 0.f)
                speed *= std::exp2(double(modulation) / 12.);
            if (voice.nativeKeygroup) speed *= voice.keygroupBend;
            voice.position += voice.reverse ? -speed : speed;
        }
        // New effects process the summed pad signal once per output frame and
        // retain their independent histories through overlapping pad strikes.
        for (auto pending = activeExtendedPadBuses; pending; pending &= pending - 1) {
            const auto index = unsigned(__builtin_ctzll(pending));
            auto& bus = extendedPadBuses[index];
            if (mixFxStopped || bus.tail <= 0 || (bus.track >= 0 && !arrangerForBlock) ||
                (sequenceMonitorForBlock && bus.track >= 0 && bus.sequence == transportPattern)) {
                bus.release(extendedPadFx);
                activeExtendedPadBuses &= ~(uint64_t(1) << index);
                continue;
            }
            float l = std::exchange(bus.left, 0.f), r = std::exchange(bus.right, 0.f);
            bus.process(extendedPadFx, float(audio_rate), effectTempo, instrumentMixerBlock, transportPlaying,
                &arrangerSidechainFrame, l, r);
            --bus.tail;
            const auto pad = unsigned(bus.pad);
            if (bus.track >= 0) {
                if (duckActive) {
                    if (int(pad) == duckSource) duckPeak = std::max(duckPeak, std::max(std::abs(l), std::abs(r)));
                    else if (duckTarget(pad)) duckAndColor(l, r);
                }
                const auto track = size_t(bus.track);
                const int target = knobFxPadSlot[pad];
                if (target >= 0) {
                    auto& targetBus = knobFxTrackBus[track][size_t(target)];
                    targetBus.l += l; targetBus.r += r;
                    touchedKnobTracks |= uint32_t(1) << track;
                    if (knobPadCanTail[size_t(target)]) knobFxTrackTail[track][size_t(target)] = 2 * audio_rate;
                } else {
                    const float gain = arrangerGain[track].load(std::memory_order_relaxed);
                    const float pan = arrangerPan[track].load(std::memory_order_relaxed);
                    addClipBus(track, l * gain * std::min(1.f, 1.f - pan), r * gain * std::min(1.f, 1.f + pan));
                }
            } else {
                markPad(activePadMask, pad);
                if (bus.saved) {
                    hasProcessedSequencePads = true;
                    processedSequencePadL[pad] += l; processedSequencePadR[pad] += r;
                } else { padMixL[pad] += l; padMixR[pad] += r; }
            }
        }
        ++sampleLfoFrame;
        sampleLfoBeats += lfoBeatsPerFrame;
        // Fade a stolen instrument's last dry sample through its own chain.
        // Sending it straight to the track would bypass gain staging and FX.
        for (unsigned index = 0; index < stolenVoiceTailCount;) {
            auto& tail = stolenVoiceTails[index];
            if (tail.instrumentBus < 0) {
                ++index;
                continue;
            }
            auto& bus = instrumentMixerBuses[size_t(tail.instrumentBus)];
            if (bus.sequence == tail.instrumentSequence && bus.track == (tail.track >= 0 ? tail.track : -1)) {
                const float gain = float(tail.frames--) / float(stealFadeFrames);
                bus.left += tail.left * gain;
                bus.right += tail.right * gain;
                bus.lastInputFrame = instrumentMixerFrame;
                bus.tail = std::max(bus.tail, 1u);
                activeInstrumentBuses |= uint32_t(1) << unsigned(tail.instrumentBus);
            } else {
                tail.frames = 0;
            }
            if (!tail.frames) tail = stolenVoiceTails[--stolenVoiceTailCount];
            else ++index;
        }
        for (uint32_t pending = activeInstrumentBuses; pending; pending &= pending - 1) {
            const auto index = unsigned(__builtin_ctz(pending));
            auto& bus = instrumentMixerBuses[index];
            if (bus.track >= 0 && (!arrangerForBlock || !trackNeedsSignal(bus.track))) {
                bus.chain.clearTails();
                bus.tail = 0;
                activeInstrumentBuses &= ~(uint32_t(1) << index);
                bus.left = bus.right = 0.f;
                continue;
            }
            float l = std::exchange(bus.left, 0.f), r = std::exchange(bus.right, 0.f);
            bus.chain.visualizedSlot = instrumentFxAnalyzing && bus.sequence == meteredInstrument ? instrumentAnalyzedSlot : -1;
            bus.chain.processPrepared(l, r, float(audio_rate));
            meterInstrument(bus.sequence, l, r);
            if (instrumentFxAnalyzing && bus.sequence == meteredInstrument) {
                instrumentDisplayBus = int(index);
                if (showsSpectrum(int(bus.chain.slots[size_t(instrumentAnalyzedSlot)].type))) {
                    eqAnalyzerAudio[eqAnalyzerCursor++ & (eqAnalyzerSize - 1)].store(.5f * (l + r), std::memory_order_relaxed);
                }
            }
            if (!--bus.tail) activeInstrumentBuses &= ~(uint32_t(1) << index);
            if (bus.track >= 0) {
                const auto row = size_t(bus.track);
                const float gain = arrangerGain[row].load(std::memory_order_relaxed);
                const float pan = arrangerPan[row].load(std::memory_order_relaxed);
                addClipBus(row, l * gain * std::min(1.f, 1.f - pan), r * gain * std::min(1.f, 1.f + pan));
            } else {
                left += l;
                right += r;
            }
        }
        finishMixStage(0);
        touchedKnobTracks |= knobFxTailTracks;
        knobFxTailTracks = 0;
        while (touchedKnobTracks) {
            const size_t track = size_t(__builtin_ctz(touchedKnobTracks));
            touchedKnobTracks &= touchedKnobTracks - 1;
            const float gain = arrangerGain[track].load(std::memory_order_relaxed);
            const float pan = arrangerPan[track].load(std::memory_order_relaxed);
            for (size_t target = 0; target < knobFxPadTargets.size(); ++target) {
                auto& bus = knobFxTrackBus[track][target];
                auto& tail = knobFxTrackTail[track][target];
                if (!knobPadCanTail[target]) tail = 0;
                if (knobFxPadTargets[target] >= 0 && (bus.l != 0.f || bus.r != 0.f || tail)) {
                    applyKnobFx(knobFxPadTargets[target], knobFxTrackPads[track], bus.l, bus.r);
                    if (tail && --tail) knobFxTailTracks |= uint32_t(1) << track;
                    addClipBus(track, bus.l * gain * std::min(1.f, 1.f-pan), bus.r * gain * std::min(1.f, 1.f+pan));
                }
                bus = {};
            }
        }
        for (unsigned index = 0; index < stolenVoiceTailCount;) {
            auto& tail = stolenVoiceTails[index];
            if (tail.instrumentBus >= 0) {
                ++index;
                continue;
            }
            const float gain = float(tail.frames--) / float(stealFadeFrames);
            if (tail.track >= 0) {
                addClipBus(size_t(tail.track), tail.left * gain, tail.right * gain);
            } else if (tail.track == -2) {
                left += tail.left * gain;
                right += tail.right * gain;
            } else {
                markPad(activePadMask, tail.pad);
                padMixL[tail.pad] += tail.left * gain;
                padMixR[tail.pad] += tail.right * gain;
            }
            if (!tail.frames) tail = stolenVoiceTails[--stolenVoiceTailCount];
            else ++index;
        }
        // Post-voice processors ring out until transport STOP.
        if (!mixFxStopped) for (unsigned word = 0; word < activePadMask.size(); ++word) {
            for (auto pending = activePadMask[word]; pending; pending &= pending - 1) {
                const unsigned pad = word * 64u + unsigned(__builtin_ctzll(pending));
                float l = padMixL[pad], r = padMixR[pad];
                unsigned mask = postInsertMask[pad];
                if (mask && !postAdvancesInSilence[pad] && !postPadHasSignal[pad]) {
                    if (l != 0.f || r != 0.f) postPadHasSignal[pad] = true;
                    else mask = 0;
                } else if (mask && (l != 0.f || r != 0.f)) postPadHasSignal[pad] = true;
                for (unsigned slots = mask; slots; slots &= slots - 1) {
                    const size_t slotIndex = size_t(__builtin_ctz(slots));
                    const auto& settings = voiceInsertSnapshot[pad][slotIndex];
                    const int type = settings.type;
                    const float amountFx = std::clamp(settings.amount, 0.0f, 1.0f);
                    const float mix = std::clamp(settings.wet, 0.0f, 1.0f);
                    const float dryL = l, dryR = r;
                    if (type == 16) { // Shared stereo-linked gate on the pad insert bus.
                        opensampl_fx::processGate(l, r, insertGateState[pad][slotIndex], amountFx);
                    } else if (type == 17) { // Shared stereo-linked de-esser on the pad insert bus.
                        opensampl_fx::processDeEsserWithCoefficient(l, r, insertDeEsserState[pad][slotIndex], settings.prepared->deEsserCoefficient, amountFx);
                    } else if (type == 15) { // Six cascaded stereo peaking biquads (transposed direct form II).
                        for (int band=0;band<6;++band) {
                            const auto [b0,b1,b2,a1,a2] = settings.prepared->eq[size_t(band)];
                            auto& st=eq6State[pad][slotIndex][size_t(band)];
                            const float yl=b0*l+st.z1L;
                            st.z1L=b1*l-a1*yl+st.z2L; st.z2L=b2*l-a2*yl;
                            const float yr=b0*r+st.z1R;
                            st.z1R=b1*r-a1*yr+st.z2R; st.z2R=b2*r-a2*yr;
                            l=yl; r=yr;
                        }
                    } else if (type == 11) { // Linked peak limiter, ~2ms attack / 80ms release.
                        auto& env = insertLimiterEnvelope[pad][slotIndex];
                        const auto& cached = *settings.prepared;
                        opensampl_fx::ProcessorState processorState {env};
                        opensampl_fx::ProcessorParameters processorParams {};
                        processorParams.ceiling = cached.limiterCeiling;
                        processorParams.limiterAttack = 1.0f / (0.002f * float(audio_rate));
                        processorParams.limiterRelease = cached.limiterRelease;
                        opensampl_fx::processShared(opensampl_fx::Effect::Limiter,
                            l, r, processorState, processorParams);
                        env = processorState.envelope;
                    } else if (type == 12) { // Equal-power auto-pan, ~0.15-8Hz.
                        auto& state = timeStates[pad][slotIndex];
                        if (!state) continue;
                        state->phase += settings.prepared->autoPanStep;
                        if (state->phase >= 1.0f) state->phase -= 1.0f;
                        const float depth = settings.timeExtras[0];
                        const float p = std::sin(6.28318530718f * state->phase)*depth;
                        const float gl = std::sqrt(std::max(0.0f, (1.0f - p) * 0.5f));
                        const float gr = std::sqrt(std::max(0.0f, (1.0f + p) * 0.5f));
                        const float mono = (l + r) * 0.5f;
                        l = mono * gl * 1.41421356f;
                        r = mono * gr * 1.41421356f;
                    } else { // Feedback delay / diffuse multitap reverb.
                        auto& state = timeStates[pad][slotIndex];
                        if (!state) continue;
                        opensampl_fx::processTimeFx(type == 14, l, r, *state,
                            float(audio_rate), amountFx,
                            settings.timeExtras[0],
                            settings.timeExtras[1],
                            settings.timeExtras[2]);
                    }
                    if (!trackFxAnalyzing && !instrumentFxAnalyzing && int(pad) == analyzedPad && int(slotIndex) == analyzedSlot)
                        measurePadInsert(dryL, dryR, l, r, mix);
                    l = dryL + (l - dryL) * mix;
                    r = dryR + (r - dryR) * mix;
                    if (type == 11 && int(pad) == analyzedPad && int(slotIndex) == analyzedSlot) {
                        const float before = std::max(std::abs(dryL), std::abs(dryR));
                        const float after = std::max(std::abs(l), std::abs(r));
                        if (before > 1.e-5f) limiterReduction = std::max(limiterReduction, 1.f - after / before);
                    }
                }
                if (hasProcessedSequencePads) {
                    l += std::exchange(processedSequencePadL[pad], 0.f);
                    r += std::exchange(processedSequencePadR[pad], 0.f);
                }
                for (unsigned pendingFx = externalPadMask[pad]; pendingFx; pendingFx &= pendingFx - 1) {
                    const auto fx = size_t(__builtin_ctz(pendingFx));
                    const auto& settings = voiceInsertSnapshot[pad][fx];
                    const auto& plugin = settings.plugin;
                    plugin.process(plugin.context, l, r, std::clamp(settings.wet, 0.f, 1.f), effectTempo, transportPlaying);
                }
                if (knobFxPadSlot[pad] >= 0)
                    applyKnobFx(int(pad), knobFxPads, l, r);
                // Tap the selected pad AFTER its insert chain (before master FX).
                // Capture only while its EQ 6 detail screen is open.
                if (padEqAnalyzer && int(pad) == analyzedPad) {
                    eqAnalyzerAudio[eqAnalyzerCursor & (eqAnalyzerSize-1)]
                        .store(0.5f*(l+r), std::memory_order_relaxed);
                    ++eqAnalyzerCursor;
                    eqAnalyzerWrite.store(eqAnalyzerCursor, std::memory_order_release);
                }
                if (duckActive) {
                    if (int(pad) == duckSource) duckPeak = std::max(duckPeak, std::max(std::abs(l), std::abs(r)));
                    else if (duckTarget(pad)) duckAndColor(l, r);
                }
                left += l;
                right += r;
            }
        }
        if (sampleEqPad >= 0)
            sampleEqAnalyzerAudio[sampleEqAnalyzerCursor++ & (eqAnalyzerSize - 1)].store(sampleEqMono, std::memory_order_relaxed);
        left = std::tanh(left * gainBoost) / driveNorm;
        right = std::tanh(right * gainBoost) / driveNorm;
        filterL += filterCoeff * (left - filterL);
        filterR += filterCoeff * (right - filterR);
        left = filterL; right = filterR;
        if (looperOwnsClick) clickSamplesLeft = 0;
        if (clickSamplesLeft > 0) {
            const float progress = float(clickSamplesLeft) / float(std::max(1u, audio_rate / 45));
            const float click = std::sin(float(clickPhase)) * progress * (clickAccent ? 0.32f : 0.22f);
            left += click;
            right += click;
            clickPhase += 6.283185307179586 * (clickAccent ? 1450.0 : 1000.0) / double(audio_rate);
            --clickSamplesLeft;
        }
        // Disk-backed Arranger audio: timeline position determines source position,
        // so starting in the middle of a clip seeks correctly. No file I/O here.
        if (arrangerForBlock &&
            playing.load(std::memory_order_relaxed) && playbackWindows) {
            const auto mixClip = [&](const auto& clip, const AudioWindow* playbackWindow) {
                const double local = currentArrangerTick - double(clip.position);
                if (local < 0.0 || local >= double(clip.length)) return;
                const double sourceTick = opensampl_playlist::audioSourceTick(clip, local);
                if (sourceTick < 0) return;
                const double position = sourceTick * 60.0 * double(playbackWindow->sampleRate) / audioClipRateDenominator;
                const int64_t index = int64_t(position) - playbackWindow->firstFrame;
                const auto& pcm = *playbackWindow->pcm;
                if (index < 0 || size_t(index)*2 >= pcm.size()) return;
                const float fraction = float(position - std::floor(position));
                const size_t at = size_t(index)*2;
                const size_t next = std::min(at + 2, pcm.size() - 2);
                // Keep source audio flowing into the channel FX even when the
                // channel is muted or another channel is soloed. The post-FX
                // bus gate below is the single point of mute/solo enforcement.
                // This preserves delay/reverb state during temporary muting.
                const size_t channel=size_t(clip.track);
                const float gain = float(opensampl_playlist::envelope(clip,int64_t(local))) * arrangerGain[channel].load(std::memory_order_relaxed);
                const float pan=arrangerPan[channel].load(std::memory_order_relaxed);
                const float l=(float(pcm[at])*(1.f-fraction) + pcm[next]*fraction)*gain*std::min(1.f,1.f-pan);
                const float r=(float(pcm[at+1])*(1.f-fraction) + pcm[next+1]*fraction)*gain*std::min(1.f,1.f+pan);
                addClipBus(channel, l, r);
            };
            if (cacheAudioClips) {
                for (size_t i = 0; i < readyAudioCount; ++i)
                    mixClip(*readyAudioClips[i].clip, readyAudioClips[i].window);
            } else {
                for (const auto& clip : playbackClips)
                    if (const auto* window = audioWindowFor(clip)) mixClip(clip, window);
            }
        }
        if (profileThisFrame) mixStageStart = ProfileClock::now();
        // Process each active track once per frame. Tracks with inserts remain
        // scheduled through silence so their delay and reverb tails can ring.
        if (!mixFxStopped && arrangerForBlock) {
            if (duckActive && duckTrackSource >= 0) {
                const size_t key = size_t(duckTrackSource);
                duckPeak = std::max(std::abs(clipBusL[key]), std::abs(clipBusR[key]));
            }
            if (routeMix) routed = {};
            for (uint32_t remaining = arrangerSidechainSources; remaining; remaining &= remaining - 1) {
                const size_t key = size_t(__builtin_ctz(remaining));
                arrangerSidechainFrame[key] = std::max(std::abs(clipBusL[key]), std::abs(clipBusR[key]));
            }
            float stemL = 0.f, stemR = 0.f;
            for (uint32_t pending = mixTrackMask & activeTrackMask; pending; pending &= pending - 1) {
                const size_t channel = size_t(__builtin_ctz(pending));
                const bool audible = routingState.sourceEnabled[channel];
                // Pattern voices and audio clips share the same track FX bus.
                float fxL=clipBusL[channel], fxR=clipBusR[channel];
                auto& chain = arrangerChannelFx[channel];
                if (chain.hasActiveSlots) {
                    const uint32_t bit = uint32_t(1) << channel;
                    const bool hasInput = fxL != 0.f || fxR != 0.f;
                    if (hasInput && chain.silenceSensitiveSlots)
                        trackSilentFxMask |= bit;
                    if (trackSilentFxMask & bit) trackServiceMask |= bit;
                    if (hasInput || (trackSilentFxMask & bit))
                        chain.processPrepared(fxL, fxR, float(audio_rate));
                }
                if (duckActive && int(channel) != duckTrackSource && (duckTrackTargets & (uint32_t(1) << channel)))
                    duckAndColor(fxL, fxR);
                if (bounceTrack >= 0) {
                    stemL += fxL;
                    stemR += fxR;
                }
                if (alignedForBlock) alignedWriter.tap(channel, frame, fxL, fxR);
                if (trackEqAnalyzer == int(channel)) {
                    eqAnalyzerAudio[eqAnalyzerCursor & (eqAnalyzerSize-1)].store(.5f*(fxL+fxR),std::memory_order_relaxed);
                    ++eqAnalyzerCursor;
                }
                constexpr float peakDecay = .999f;
                if (fxL != 0.f || fxR != 0.f) trackServiceMask |= uint32_t(1) << channel;
                trackPeakL[channel] = std::max(audible ? std::abs(fxL) : 0.f, trackPeakL[channel] * peakDecay);
                trackPeakR[channel] = std::max(audible ? std::abs(fxR) : 0.f, trackPeakR[channel] * peakDecay);
                if (routeMix) routed.addTrack(routingState, channel, fxL, fxR);
                else if (audible) { left+=fxL; right+=fxR; }
            }
            if (bounceTrack >= 0) {
                if (groupBounce) groupPeak = std::max({groupPeak, std::abs(stemL), std::abs(stemR)});
                const double headroom = groupBounce ? mixBounceHeadroom : 1.;
                const double scale = 2147483647.0;
                bouncedAudio[2 * frame] = int32_t(std::clamp(double(stemL) / headroom, -1., 1.) * scale);
                bouncedAudio[2 * frame + 1] = int32_t(std::clamp(double(stemR) / headroom, -1., 1.) * scale);
            }
            if (routeMix) {
                routed.finish(routingState, [&](size_t bus, float& l, float& r) {
                    const size_t channel = routing::legacyFxChannels + bus;
                    arrangerChannelFx[channel].processPrepared(l, r, float(audio_rate));
                    if (trackEqAnalyzer == int(channel))
                        eqAnalyzerAudio[eqAnalyzerCursor++ & (eqAnalyzerSize - 1)].store(.5f * (l + r), std::memory_order_relaxed);
                });
                if (alignedForBlock) {
                    for (size_t i = 0; i < routing::returns; ++i) {
                        const auto index = routing::subs + i;
                        const auto& control = routingState.bus[index];
                        if (control.hasEffects && !control.muted && (!routingState.soloReturn || control.solo)) {
                            const auto& signal = routed.bus[index];
                            alignedWriter.tap(opensampl_export::AlignedWriter::returnBase + i, frame, signal.l, signal.r);
                        }
                    }
                }
                if (usbTracksActive) writeUsbTrackFrame(routed, frame);
                left += routed.master.l;
                right += routed.master.r;
                for (size_t bus = 0; bus < routed.bus.size(); ++bus) {
                    busPeakL[bus] = std::max(busPeakL[bus], std::abs(routed.bus[bus].l));
                    busPeakR[bus] = std::max(busPeakR[bus], std::abs(routed.bus[bus].r));
                }
            }
        }
        finishMixStage(1);
        if (duckActive) motherDuckyPreviousPeak = duckPeak;
        if (bounceTrack >= 0) {
            // A stem taps the post-insert track bus before master, Flexer,
            // monitoring, and metronome. A muted source can still be bounced.
            output[2 * frame] = output[2 * frame + 1] = 0;
            continue;
        }
        // Optional monitoring uses the same FX render as wet recording.
        // No allocations, filesystem calls or locks in the audio callback.
        if (monitorForBlock && !exportForBlock) {
            const float pan = monitorPanForBlock;
            float inL = processedInputL;
            float inR = processedInputR;
            inL *= std::min(1.f,1.f-pan);
            inR *= std::min(1.f,1.f+pan);
            left += inL; right += inR;
            arrangerInputPeakL.store(std::max(std::abs(inL),arrangerInputPeakL.load(std::memory_order_relaxed)*.999f),std::memory_order_relaxed);
            arrangerInputPeakR.store(std::max(std::abs(inR),arrangerInputPeakR.load(std::memory_order_relaxed)*.999f),std::memory_order_relaxed);
        }
        const float loopClickSignal = tickLooper &&
            (!arrangerLoopCountIn || loopTake->state.load(std::memory_order_relaxed) != LooperState::CountIn)
            ? looperClick(loopTake.get(), looseLoopBeatFrames, loopMeter.beats, loopClickOn) : 0.f;
        if (processLooper && loopTake) {
            const float sourceL = resampleLooperInstrument ? looperInstrumentL : float(inputL) / 2147483648.f;
            const float sourceR = resampleLooperInstrument ? looperInstrumentR : float(inputR) / 2147483648.f;
            mixLooper(*loopTake, sourceL, sourceR, monitorLooper, left, right);
        } else if (monitorLooper) {
            float monitorL = float(inputL) / 2147483648.f;
            float monitorR = float(inputR) / 2147483648.f;
            processLooperInput(monitorL, monitorR);
            left += monitorL;
            right += monitorR;
        }
        if (probeMix) masterInputPeak = std::max({masterInputPeak, std::abs(left), std::abs(right)});
        if (profileThisFrame) mixStageStart = ProfileClock::now();
        if ((!mixFxStopped || processLooper) && arrangerChannelFx[32].hasActiveSlots)
            arrangerChannelFx[32].processPrepared(left, right, float(audio_rate));
        finishMixStage(2);
        profiledFrame |= profileThisFrame;
        if (trackEqAnalyzer == 32)
            eqAnalyzerAudio[eqAnalyzerCursor++ & (eqAnalyzerSize - 1)].store(.5f * (left + right), std::memory_order_relaxed);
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
        if (!mixFxStopped && masterKnobFx) applyKnobFx(kfx::master, knobFxMaster, left, right);
        if (externalMasterFx) {
            externalLeft[frame] = left;
            externalRight[frame] = right;
            externalClick[frame] = loopClickSignal;
            externalFrame[frame] = true;
        } else {
            writeMasterFrame(frame, left, right, loopClickSignal);
        }
    }
    if (analyzeInput) eqAnalyzerWrite.store(eqAnalyzerCursor, std::memory_order_release);
    if (captureArrangerForBlock) {
        if (streamFailed.load(std::memory_order_relaxed) || !streamRing.push(streamBlock.data(), streamFrames)) {
            streamFailed.store(true, std::memory_order_release);
            captureState.store(3, std::memory_order_release);
        } else {
            capturedFrames.store(takeFrames + streamFrames, std::memory_order_relaxed);
        }
    } else if (padTakeFinished) {
        captureState.store(3, std::memory_order_release);
    }
    if (externalMasterFx) {
        external::ExternalFx::setEffectTransport(externalBlockTransport);
        if (externalMixerFx)
            externalKnobFx.process(externalMasterInserts, externalLeft.data(), externalRight.data(),
                                   audio_frames, effectTempo, playing.load(std::memory_order_relaxed));
        externalKnobFx.process(knobFxForBlock, externalLeft.data(), externalRight.data(),
                               audio_frames, effectTempo, playing.load(std::memory_order_relaxed));
        for (unsigned frame = 0; frame < audio_frames; ++frame)
            if (externalFrame[frame])
                writeMasterFrame(frame, externalLeft[frame], externalRight[frame], externalClick[frame]);
    }
    if (profiledFrame) {
        for (size_t i = 0; i < profileTimes.size(); ++i) {
            const auto ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(profileTimes[i]).count());
            mixProfileTotalNs[i].fetch_add(ns, std::memory_order_relaxed);
            if (ns > mixProfilePeakNs[i].load(std::memory_order_relaxed))
                mixProfilePeakNs[i].store(ns, std::memory_order_relaxed);
        }
        mixProfileSamples.fetch_add(1, std::memory_order_relaxed);
    }
    if (probeFrames) {
        mixProbeFrames.fetch_add(probeFrames, std::memory_order_relaxed);
        if (clampedFrames) mixProbeClampedFrames.fetch_add(clampedFrames, std::memory_order_relaxed);
        if (masterInputPeak > mixProbeMasterInputPeak.load(std::memory_order_relaxed))
            mixProbeMasterInputPeak.store(masterInputPeak, std::memory_order_relaxed);
        if (outputPeak > mixProbeOutputPeak.load(std::memory_order_relaxed))
            mixProbeOutputPeak.store(outputPeak, std::memory_order_relaxed);
    }
    if (arrangerForBlock) {
        for (size_t ch = 0; ch < trackPeakL.size(); ++ch) {
            arrangerPeakL[ch].store(trackPeakL[ch], std::memory_order_relaxed);
            arrangerPeakR[ch].store(trackPeakR[ch], std::memory_order_relaxed);
        }
        if (trackEqAnalyzer >= 0)
            eqAnalyzerWrite.store(eqAnalyzerCursor, std::memory_order_release);
    }
    // Publish smoothed per-insert metering once per audio block, not per sample.
    for (size_t bus = 0; bus < busPeakL.size(); ++bus) {
        arrangerBusPeakL[bus].store(std::max(busPeakL[bus], arrangerBusPeakL[bus].load(std::memory_order_relaxed) * .92f),
                                   std::memory_order_relaxed);
        arrangerBusPeakR[bus].store(std::max(busPeakR[bus], arrangerBusPeakR[bus].load(std::memory_order_relaxed) * .92f),
                                   std::memory_order_relaxed);
    }
    for (size_t channel=0;channel<arrangerChannelFx.size();++channel) {
        for (int slot=0; slot<inputSlotCount; ++slot) {
            const auto& state = channel==33 ? arrangerInputFx.states[size_t(slot)] :
                arrangerChannelFx[channel].states[size_t(slot)];
            arrangerCompInput[channel][slot].store(state.compInputPeak,std::memory_order_relaxed);
            arrangerCompOutput[channel][slot].store(state.compOutputPeak,std::memory_order_relaxed);
            arrangerCompReduction[channel][slot].store(state.compReductionDb,std::memory_order_relaxed);
        }
    }
    instrumentFxMeterBus.store(instrumentDisplayBus, std::memory_order_release);
    const auto publishInsertMeter = [&](const auto& chain) {
        if (chain.visualizedSlot < 0) return;
        const auto index = size_t(chain.visualizedSlot);
        const auto& state = chain.states[index];
        const auto& setting = chain.slots[index];
        if (setting.bypass || setting.mix <= 0.f) return;
        insertVisualMeters[0].store(state.insertInput, std::memory_order_relaxed);
        insertVisualMeters[1].store(state.insertWet, std::memory_order_relaxed);
        insertVisualMeters[2].store(state.insertReduction, std::memory_order_relaxed);
        for (size_t band = 0; band < opensampl_fx::multibandBandCount; ++band) {
            insertVisualMeters[3 + band].store(state.advanced.bandInput(band), std::memory_order_relaxed);
            insertVisualMeters[3 + opensampl_fx::multibandBandCount + band].store(state.advanced.bandReduction(band) * setting.mix, std::memory_order_relaxed);
        }
        if (int(setting.type) == opensampl_fx::arrangerAutoFilterEffect)
            insertVisualFilterFrequency.store(state.advanced.filterFrequencyHz(), std::memory_order_relaxed);
        insertVisualMeterType.store(int(setting.type), std::memory_order_release);
    };
    insertVisualMeterType.store(0, std::memory_order_release);
    if (instrumentDisplayBus >= 0) publishInsertMeter(instrumentMixerBuses[size_t(instrumentDisplayBus)].chain);
    else if (visualIndex >= 0) publishInsertMeter(arrangerChannelFx[size_t(visualIndex)]);
    else if (visualChannel == 32) publishInsertMeter(arrangerInputFx);
    else if (!instrumentFxAnalyzing && analyzedPad >= 0) {
        const auto decay = [&](size_t index, float next) {
            insertVisualMeters[index].store(std::max(next, insertVisualMeters[index].load(std::memory_order_relaxed) * .98f),
                                            std::memory_order_relaxed);
        };
        decay(0, padInsertInput);
        decay(1, padInsertWet);
        decay(2, padInsertReduction);
        // Pad effect IDs use a separate range from Arranger IDs.
        insertVisualMeterType.store(100 + analyzedType, std::memory_order_release);
    }

    if (instrumentFxAnalyzing) {
        eqAnalyzerWrite.store(eqAnalyzerCursor, std::memory_order_release);
        for (size_t slot = 0; slot < size_t(inputSlotCount); ++slot) {
            const auto* state = instrumentDisplayBus >= 0 ?
                &instrumentMixerBuses[size_t(instrumentDisplayBus)].chain.states[slot] : nullptr;
            arrangerCompInput[instrumentFxIndex][slot].store(state ? state->compInputPeak : 0.f, std::memory_order_relaxed);
            arrangerCompOutput[instrumentFxIndex][slot].store(state ? state->compOutputPeak : 0.f, std::memory_order_relaxed);
            arrangerCompReduction[instrumentFxIndex][slot].store(state ? state->compReductionDb : 0.f, std::memory_order_relaxed);
        }
    }
    if (sampleEqPad >= 0) sampleEqAnalyzerWrite.store(sampleEqAnalyzerCursor, std::memory_order_release);
    padLimiterReduction.store(limiterReduction, std::memory_order_relaxed);
    recordStage(0, 1); // legacy DSP and mixing
    if (exportForBlock) {
        if (groupBounce && groupPeak > mixBouncePeak.load(std::memory_order_relaxed))
            mixBouncePeak.store(groupPeak, std::memory_order_relaxed);
        const uint64_t left = mixExportFramesLeft.load(std::memory_order_relaxed);
        if (left) {
            const size_t count = size_t(std::min<uint64_t>(left, audio_frames));
            bool captured = true;
            if (alignedForBlock) captured = alignedWriter.push(output.data(), count);
            else if (bounceTrack >= 0) {
                const uint64_t lead = bounceLeadFrames.load(std::memory_order_relaxed);
                const auto skip = size_t(std::min<uint64_t>(lead, count));
                bounceLeadFrames.store(lead - skip, std::memory_order_relaxed);
                if (count > skip) mixExportCapture.push(bouncedAudio.data() + 2 * skip, count - skip);
            } else mixExportCapture.push(output.data(), count);
            const bool finished = left == count || !captured ||
                (!alignedForBlock && mixExportCapture.didOverflow());
            if (finished) playing.store(false, std::memory_order_release);
            mixExportFramesLeft.store(finished ? 0 : left - count, std::memory_order_release);
        }
    }
    // Store the master mix at unity listening gain. Physical volume affects
    // the speaker and preview audition, never the rendered file.
    if (previewForBlock) output.fill(0);
    else {
        if (exportForBlock && listeningVolume != 1.f)
            for (auto& sample : output) sample = int32_t(double(sample) * listeningVolume);
        mixBrowserPreview(output.data(), audio_frames);
    }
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
    // Publish compressor envelope, reduction and output levels with release ballistics.
    // A displayed meter corresponds to the selected pad and insert slot only.
    if (analyzedPad >= 0 && analyzedType == 4) {
        const auto pad = size_t(analyzedPad), fx = size_t(analyzedSlot);
        const auto smooth = [](std::atomic<float>& dst, float current, float decay) {
            dst.store(std::max(current, dst.load(std::memory_order_relaxed)*decay),std::memory_order_relaxed);
        };
        const auto db = [](float amplitude) {
            return amplitude <= 1.0e-5f ? 0.f : 100.f + 20.f * std::log10(amplitude);
        };
        smooth(compressorInputDb[pad][fx], db(compInput), 0.90f);
        smooth(compressorOutputDb[pad][fx], db(compOutput), 0.90f);
        smooth(compressorReductionDb[pad][fx], compReduction, 0.88f);
    }
    for (unsigned n = 0; n < activeVoiceCount; ++n) voices[activeVoiceIndices[n]].xland.endBlock();
    motherDuckyReduction.store(duckActive ? duckDepth * motherDuckyEnvelope : 0.f, std::memory_order_relaxed);
    // Fast attack and gradual release; retain activity across short audio blocks.
    for (size_t pad = 0; pad < 128; ++pad) {
        const float previousL = meterPeakL[pad].load(std::memory_order_relaxed);
        const float previousR = meterPeakR[pad].load(std::memory_order_relaxed);
        meterPeakL[pad].store(std::max(blockPeakL[pad], previousL * 0.88f), std::memory_order_relaxed);
        meterPeakR[pad].store(std::max(blockPeakR[pad], previousR * 0.88f), std::memory_order_relaxed);
    }
    instrumentMixerPeakL.store(std::max(instrumentBlockL, instrumentMixerPeakL.load(std::memory_order_relaxed) * .88f),
                               std::memory_order_relaxed);
    instrumentMixerPeakR.store(std::max(instrumentBlockR, instrumentMixerPeakR.load(std::memory_order_relaxed) * .88f),
                               std::memory_order_relaxed);
    recordStage(0, 2); // legacy UI meter/playhead publication
    pathCallbackCount[0].fetch_add(1, std::memory_order_relaxed);
}
