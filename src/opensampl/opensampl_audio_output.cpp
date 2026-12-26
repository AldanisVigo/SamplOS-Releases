// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"


void OpenSamplApp::publishMixProfiling(bool profiledFrame, const std::array<std::chrono::steady_clock::duration, 3>& profileTimes,
                                         unsigned probeFrames, unsigned clampedFrames, float masterInputPeak, float outputPeak) {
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
}

void OpenSamplApp::publishInsertMeters(bool arrangerForBlock, const std::array<float, arrangerTrackCount>& trackPeakL,
                                         const std::array<float, arrangerTrackCount>& trackPeakR,
                                         const std::array<float, opensampl_routing::buses>& busPeakL,
                                         const std::array<float, opensampl_routing::buses>& busPeakR,
                                         int trackEqAnalyzer, int instrumentDisplayBus, int visualIndex, int visualChannel,
                                         int sampleEqPad, const VoiceInsertMeters& insertMeters) {
    if (arrangerForBlock) {
        for (size_t ch = 0; ch < trackPeakL.size(); ++ch) {
            arrangerPeakL[ch].store(trackPeakL[ch], std::memory_order_relaxed);
            arrangerPeakR[ch].store(trackPeakR[ch], std::memory_order_relaxed);
        }
        if (trackEqAnalyzer >= 0)
            eqAnalyzerWrite.store(eqAnalyzerCursor, std::memory_order_release);
    }
    // Publish smoothed per-insert metering once per audio block, not per sample.
    constexpr int inputSlotCount = int(opensampl_input_fx::inputSlots);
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
    else if (!insertMeters.instrumentFxAnalyzing && insertMeters.analyzedPad >= 0) {
        const auto decay = [&](size_t index, float next) {
            insertVisualMeters[index].store(std::max(next, insertVisualMeters[index].load(std::memory_order_relaxed) * .98f),
                                            std::memory_order_relaxed);
        };
        decay(0, insertMeters.padInsertInput);
        decay(1, insertMeters.padInsertWet);
        decay(2, insertMeters.padInsertReduction);
        // Pad effect IDs use a separate range from Arranger IDs.
        insertVisualMeterType.store(100 + insertMeters.analyzedType, std::memory_order_release);
    }

    if (insertMeters.instrumentFxAnalyzing) {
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
    padLimiterReduction.store(insertMeters.limiterReduction, std::memory_order_relaxed);
}

void OpenSamplApp::publishMixOutput(AudioBlock& output, bool exportForBlock, bool previewForBlock, bool groupBounce, float groupPeak,
                                      bool alignedForBlock, int bounceTrack, const AudioBlock& bouncedAudio, float listeningVolume) {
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
}
