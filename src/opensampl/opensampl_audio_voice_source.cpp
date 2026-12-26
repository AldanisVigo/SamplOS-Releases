// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_audio_block.h"
#include "opensampl/sample_pad_playback.h"


bool OpenSamplApp::renderVoiceSource(Voice& voice, const VoicePadControl& control, const PadAssignment* sound,
                                       unsigned frame, float effectTempo, double stretch, double ageSeconds,
                                       float padGain, float& voiceL, float& voiceR, bool& sourceEnded) {
    const unsigned pad = voice.pad;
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
    sourceEnded = sampleEnded || (sampleGateEnded && !voice.nativeKeygroup);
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
        return false;
    }
    return true;
}
