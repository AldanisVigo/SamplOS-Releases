// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"

bool OpenSamplApp::display_changed() {
    const auto now = Clock::now();
    const bool input = displayInputChanged.exchange(false, std::memory_order_acq_rel);
    const int currentPage = page.load(std::memory_order_relaxed);
    const int pad = std::clamp(selectedPad.load(std::memory_order_relaxed), 0, 127);

    const bool instrumentEditor = instrumentPage.load(std::memory_order_relaxed) == 2 &&
        !looperOpen.load(std::memory_order_relaxed);
    bool instrumentLive = false;
    if (instrumentEditor) {
        const int sequence = std::clamp(activePattern.load(std::memory_order_relaxed), 0, 127);
        const auto instrument = std::atomic_load(&sequenceInstruments[size_t(sequence)]);
        instrumentLive = instrument && instrument->externalUid &&
            externalKnobFx.instrumentHasActivity(instrument->externalUid, sequence);
    }

    // Keep fast frames for transport and waveform motion. The recorder, mixer
    // and inserts also have meters or animations driven by incoming audio.
    const bool live = instrumentLive || playing.load(std::memory_order_relaxed) || recording.load(std::memory_order_relaxed) ||
        captureState.load(std::memory_order_relaxed) != 0 ||
        padPlayhead[size_t(pad)].load(std::memory_order_relaxed) >= 0.f ||
        (currentPage == 1 && editTab.load(std::memory_order_relaxed) == 1 && chopPlaybackPosition() >= 0.f) ||
        (currentPage == 3 && insertVisualMeterType.load(std::memory_order_relaxed) != 0 &&
         insertVisualMeters[1].load(std::memory_order_relaxed) > .001f) ||
        ((currentPage == 3 || currentPage == 6 || currentPage == 8 || looperOpen.load(std::memory_order_relaxed)) &&
         (hardwareMasterPeakL.load(std::memory_order_relaxed) > .001f ||
          hardwareMasterPeakR.load(std::memory_order_relaxed) > .001f ||
          arrangerInputPeakL.load(std::memory_order_relaxed) > .001f ||
          arrangerInputPeakR.load(std::memory_order_relaxed) > .001f));

    const bool stoppedAnimating = std::exchange(wasDisplayLive, live) && !live;

    // The non-Main editors and overlays include worker progress and timers.
    // Retain a low-rate check for those screens between inputs.
    const bool idleMain = currentPage == 0 && !instrumentEditor && displayLayout.load(std::memory_order_relaxed) == DisplayLayout::Main &&
        !looperOpen.load(std::memory_order_relaxed) && !projectLoading.load(std::memory_order_relaxed) && !projectOperationVisible.load(std::memory_order_relaxed) &&
        !projectSaveBusy() && !projectNewRequested.load(std::memory_order_relaxed) &&
        generateStage.load(std::memory_order_relaxed) == GenerateStage::Closed;
    const bool mainChanged = idleMain != wasIdleMain;
    wasIdleMain = idleMain;
    if (live || !idleMain) {
        if (input || live || mainChanged || stoppedAnimating || now >= nextFallbackDraw) {
            nextFallbackDraw = now + std::chrono::milliseconds(125);
            return true;
        }
        return false;
    }

    // Avoid touching any sample buffers or constructing display strings here.
    // Slow probes catch asynchronous pad loads and update CPU/MEM only when the
    // displayed number has changed.
    if (!input && !mainChanged && !stoppedAnimating && now < nextDisplayProbe) return false;
    nextDisplayProbe = now + std::chrono::milliseconds(45);
    const int bank = std::clamp(activeBank.load(std::memory_order_relaxed), 0, 7);
    const int sequence = std::clamp(activePattern.load(std::memory_order_relaxed), 0, 127);
    IdleDisplay state;
    state.values = {mainCpuPercent.load(), mainMemoryPercent.load(), pad, bank, sequence,
        int(std::lround(tempoForSequence(audibleSequence()) * 100.f)), sequenceMeter[size_t(sequence)].load(),
        fullLevelEnabled.load(), recordQuantizeEnabled.load(), recordGridTicks.load(),
        notice.load(), metronomeEnabled.load(), countInEnabled.load()};
    state.sample = reinterpret_cast<uintptr_t>(std::atomic_load(&slots[size_t(pad)].sample).get());
    state.instrument = reinterpret_cast<uintptr_t>(std::atomic_load(&sequenceInstruments[size_t(sequence)]).get());
    for (unsigned i = 0; i < 16; ++i)
        if (std::atomic_load(&slots[size_t(bank) * 16 + i].sample)) state.assigned |= uint16_t(1u << i);
    const auto previous = std::exchange(lastIdleDisplay, state);
    return input || mainChanged || stoppedAnimating || state.values != previous.values || state.sample != previous.sample ||
        state.instrument != previous.instrument || state.assigned != previous.assigned;
}
