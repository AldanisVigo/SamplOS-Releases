// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"
#include "opensampl/legacy_level_frame.h"
#include "opensampl/legacy_sequencer_frame.h"
#include "opensampl/legacy_voice_mix_frame.h"
#include "opensampl/legacy_pad_mix_frame.h"
#include "opensampl/legacy_clip_mix_frame.h"
#include "opensampl/legacy_track_mix_frame.h"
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

namespace { constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots); }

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
    RenderStageTimer stageTimer(*this);
    const bool stoppedThisBlock = prepareRenderStop();
    namespace external = opensampl_knob_fx;
    const auto externalMasterInserts = [&] {
        external::ExternalFx::Inserts inserts {};
        for (size_t slot = 0; slot < inserts.size(); ++slot) {
            const int type = arrangerChannelFxType[32][slot].load(std::memory_order_relaxed);
            if (external::externalInsertType(type) &&
                !arrangerChannelFxBypass[32][slot].load(std::memory_order_relaxed))
                inserts[slot] = {type, arrangerChannelFxMix[32][slot].load(std::memory_order_relaxed),
                                 external::ExternalFx::readInsertParameters(arrangerEq6Params[32][slot])};
        }
        return inserts;
    }();
    const bool externalMixerFx = externalKnobFx.active(externalMasterInserts);
    const auto externalTracks = externalKnobFx.rackState();
    const bool transportPlaying = playing.load(std::memory_order_relaxed);
    // Both playback engines and the input use the same insert controls.
    using InsertType = opensampl_input_fx::Type;
    // Exclusive ownership boundary: typed arrangement OR legacy sampler.
    // Never run both sequencers in one callback (duplicate notes). This flag
    // remains disabled until the control thread has published a valid snapshot.
    levelAudioOwner.store(typedArrangementEnabled.load(std::memory_order_relaxed) ? 1 : 0, std::memory_order_relaxed);
    if (typedArrangementEnabled.load(std::memory_order_acquire) && !sequenceArrangerMonitoring()) {
        renderTypedArrangement(output, stageTimer, transportPlaying, externalMixerFx, externalMasterInserts, externalTracks.get());
        return;
    }

    const auto [requestedStop, startingVocal, looperForBlock, startingLooperArrangement, position, midiOutputStopped] = beginLegacyTransport();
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
    drainLevelGestures();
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
    const unsigned survivingVoices = compactActiveVoices();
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
                const auto parameters = external::ExternalFx::readInsertParameters(eq6Params[pad][fx]);
                state.plugin = externalKnobFx.rackInsert(externalTracks.get(),
                    external::ExternalFx::firstPad + pad, fx, state.type, &parameters);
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
    const auto voicePadControls = snapshotVoicePadControls();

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
    snapshotChannelInserts(transportPlaying, externalTracks.get());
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
    if (arrangerForBlock && playback->hasMutedPatterns) {
        const auto muted = [&](uint64_t id) {
            const auto* clip = id ? playback->find(id) : nullptr;
            return clip && clip->muted;
        };
        if (sequenceOut) midiNoteOutput.releaseSequenceIf(liveWhen, muted);
        for (uint32_t pending = activeMidiTracks; pending; pending &= pending - 1)
            arrangerMidiNotes[size_t(__builtin_ctz(pending))].releaseSequenceIf(liveWhen, muted);
    }
    int64_t midiOutWhen = 0;
    uint64_t midiOutTick = 0;
    int midiOutDurationLimit = midi_grid::max_record_microticks;
    const auto sendSequencedNote = [&](int track, int pitch, int velocity, int duration, uint64_t clipId = 0) {
        const auto end = midiOutTick + uint64_t(std::clamp(duration, 1, midiOutDurationLimit));
        if (track >= 0 && (activeMidiTracks & (uint32_t(1) << track)))
            arrangerMidiNotes[size_t(track)].strike(pitch, velocity, end, midiOutWhen, clipId);
        else if (sequenceOut && track == sequenceOutTrack)
            midiNoteOutput.strike(pitch, velocity, end, midiOutWhen, clipId);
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
                                  note.durationMicro > 0 ? note.durationMicro : note.length * 16, clipId);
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
    stageTimer.record(0, 0); // legacy triggers, scheduling, and parameter snapshots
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
    const auto knobFxForBlock = knobFxBlockSettings(
        arrangerForBlock && playing.load(std::memory_order_relaxed),
        midiAbsoluteTick.load(std::memory_order_relaxed), !exportForBlock);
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
    VoiceInsertMeters insertMeters {analyzedPad, analyzedSlot, analyzedType, trackFxAnalyzing, instrumentFxAnalyzing};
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
        return !clip.muted && clip.kind == opensampl_playlist::Kind::Audio && renderTrackForBounce(clip.track) &&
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
        LevelFrame<decltype(outputTime), decltype(sendTimedLive)> levelFrame {
            liveOut, liveLevelMode, liveBase, outputTime, repeatDivisionForBlock, performanceUsbTrack,
            performanceUsbSequence, transportTempo, sendTimedLive, frame, running, requestedStop
        };
        const bool syncedRatchet = renderLevelFrame(levelFrame);
        const int selectedRepeat = repeatDivisionForBlock;
        SequencerFrame<decltype(outputTime), decltype(trackPlaysLocally), decltype(sendSequencedNote), decltype(triggerMidiNotes), decltype(stepAtTick), decltype(trackNeedsSignal), decltype(updateTiming), decltype(playPadRepeats)> sequencerFrame {
            output, exportForBlock, outputTime, repeatDivisionForBlock, normalPadRepeat, capturing,
            captureArrangerForBlock, arpMode, arpRate, arpHeld, idleRepeat, loopTake, arrangerLoopCountIn,
            monitorLooper, looperOwnsClick, syncTempo, sequenceMonitorForBlock, songClips, playback,
            playlistModeForBlock, arrangerForBlock, sequenceOutTrack, activeMidiTracks, trackPlaysLocally,
            sequenceOut, midiOutWhen, midiOutTick, midiOutDurationLimit, sendSequencedNote, swing,
            livePadErase, triggerMidiNotes, stepAtTick, trackNeedsSignal, transportPattern, meter,
            transportLength, barTicks, transportTempo, updateTiming, repeatClip, playPadRepeats, frame,
            inputL, inputR, running, selectedRepeat, syncedRatchet
        };
        if (!renderSequencerFrame(sequencerFrame)) continue;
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
        VoiceMixFrame<decltype(refreshExtendedBus), decltype(duckTarget), decltype(meterInstrument), decltype(rackHasSignal), decltype(configureInstrumentBus), decltype(trackNeedsSignal), decltype(voiceClip), decltype(markPad), decltype(duckAndColor), decltype(addClipBus)> voiceMixFrame {
            looperInstrumentSequence, looperInstrument, voiceEqGains, voiceEqReady, voiceInsertMask,
            extendedPadMask, voiceInsertSnapshot, refreshExtendedBus, voicePadControls, voiceEqLowCoeff,
            voiceEqHighCoeff, duckSource, duckActive, duckTarget, blockPeakL, blockPeakR, meterInstrument,
            sequenceMonitorForBlock, effectTempo, rackHasSignal, configureInstrumentBus,
            activeInstrumentBuses, arrangerForBlock, anySolo, knobPadCanTail, knobFxPadSlot,
            processedSequencePadL, processedSequencePadR, sampleEqPad, insertMeters, livePadMixer,
            playingPadKit, trackNeedsSignal, knobFxTrackBus, voiceClip, instrumentRoutes, markPad,
            touchedKnobTracks, transportPattern, frame, left, right, padMixL, padMixR, activePadMask,
            sampleEqMono, duckPeak, hasProcessedSequencePads, duckAndColor, looperInstrumentL,
            looperInstrumentR, lfoBeatsPerFrame, addClipBus, currentArrangerTick
        };
        mixVoiceFrame(voiceMixFrame);
        PadMixFrame<decltype(duckTarget), decltype(showsSpectrum), decltype(meterInstrument), decltype(applyKnobFx), decltype(trackNeedsSignal), decltype(markPad), decltype(duckAndColor), decltype(addClipBus), decltype(finishMixStage)> padMixFrame {
            transportPlaying, looperOwnsClick, postInsertMask, postAdvancesInSilence, externalPadMask,
            voiceInsertSnapshot, duckSource, duckActive, duckTarget, meteredInstrument,
            instrumentDisplayBus, instrumentFxAnalyzing, instrumentAnalyzedSlot, trackFxAnalyzing,
            showsSpectrum, meterInstrument, timeStates, sequenceMonitorForBlock, effectTempo,
            activeInstrumentBuses, arrangerForBlock, knobFxPadTargets, knobPadCanTail, knobFxPadSlot,
            processedSequencePadL, processedSequencePadR, sampleEqPad, analyzedPad, analyzedSlot,
            padEqAnalyzer, insertMeters, gainBoost, driveNorm, filterCoeff, applyKnobFx, trackNeedsSignal,
            knobFxTrackBus, markPad, touchedKnobTracks, transportPattern, left, right, padMixL, padMixR,
            activePadMask, duckPeak, sampleEqMono, hasProcessedSequencePads, duckAndColor,
            lfoBeatsPerFrame, addClipBus, finishMixStage
        };
        mixPadFrame(padMixFrame);
        ClipMixFrame<decltype(audioWindowFor), decltype(addClipBus)> clipMixFrame {
            playbackClips, arrangerForBlock, playbackWindows, audioClipRateDenominator, readyAudioClips,
            readyAudioCount, cacheAudioClips, audioWindowFor, addClipBus, currentArrangerTick
        };
        mixClipFrame(clipMixFrame);
        if (profileThisFrame) mixStageStart = ProfileClock::now();
        TrackMixFrame<decltype(duckAndColor)> trackMixFrame {
            bounceTrack, groupBounce, groupPeak, bouncedAudio, alignedForBlock, duckTrackSource,
            duckTrackTargets, duckActive, arrangerForBlock, routingState, routeMix, trackPeakL,
            trackPeakR, busPeakL, busPeakR, trackEqAnalyzer, mixTrackMask, trackSilentFxMask,
            trackServiceMask, routed, frame, left, right, duckPeak, duckAndColor, clipBusL, clipBusR,
            activeTrackMask
        };
        mixTrackFrame(trackMixFrame);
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
        processFlexerFrame(left, right, scratchSampleForBlock.get(), scratchSampleModeForBlock,
                               flexerBypassTarget, flexerBypassStep, flexerSpeedSlew);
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
    publishCapturedFrames(captureArrangerForBlock, takeFrames, streamBlock.data(), streamFrames, padTakeFinished);
    if (externalMasterFx) {
        external::ExternalFx::setEffectTransport(externalBlockTransport);
        if (externalMixerFx)
            externalKnobFx.process(externalMasterInserts, externalLeft.data(), externalRight.data(),
                                   audio_frames, effectTempo, playing.load(std::memory_order_relaxed));
        externalKnobFx.process(knobFxForBlock, knobFxParameters, externalLeft.data(),
                               externalRight.data(), audio_frames, effectTempo,
                               playing.load(std::memory_order_relaxed));
        for (unsigned frame = 0; frame < audio_frames; ++frame)
            if (externalFrame[frame])
                writeMasterFrame(frame, externalLeft[frame], externalRight[frame], externalClick[frame]);
    }
    publishMixProfiling(profiledFrame, profileTimes, probeFrames, clampedFrames, masterInputPeak, outputPeak);
    publishInsertMeters(arrangerForBlock, trackPeakL, trackPeakR, busPeakL, busPeakR,
                       trackEqAnalyzer, instrumentDisplayBus, visualIndex, visualChannel, sampleEqPad, insertMeters);
    stageTimer.record(0, 1); // legacy DSP and mixing
    publishMixOutput(output, exportForBlock, previewForBlock, groupBounce, groupPeak,
                    alignedForBlock, bounceTrack, bouncedAudio, listeningVolume);
    publishVoicePlayheads();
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
        smooth(compressorInputDb[pad][fx], db(insertMeters.compInput), 0.90f);
        smooth(compressorOutputDb[pad][fx], db(insertMeters.compOutput), 0.90f);
        smooth(compressorReductionDb[pad][fx], insertMeters.compReduction, 0.88f);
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
    stageTimer.record(0, 2); // legacy UI meter/playhead publication
    pathCallbackCount[0].fetch_add(1, std::memory_order_relaxed);
}

std::array<opensampl_knob_fx::Setting, opensampl_knob_fx::knobCount>
OpenSamplApp::knobFxBlockSettings(bool playAutomation, int64_t tick, bool live) noexcept {
    namespace kfx = opensampl_knob_fx;
    std::array<kfx::Setting, kfx::knobCount> knobFxForBlock {};
    if (playAutomation) {
        const auto automation = std::atomic_load(&knobFxPlayback);
        knobFxForBlock = kfx::at(*automation, tick);
    }
    if (knobFxOpen.load(std::memory_order_relaxed) && !knobFxEditing.load(std::memory_order_relaxed) &&
        live) {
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
    return knobFxForBlock;
}
