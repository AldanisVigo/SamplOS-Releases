// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"


bool OpenSamplApp::prepareRenderStop() {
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
    return stoppedThisBlock;
}

OpenSamplApp::LegacyTransportStart OpenSamplApp::beginLegacyTransport() {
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
    return {requestedStop, startingVocal, looperForBlock, startingLooperArrangement, position, midiOutputStopped};
}
