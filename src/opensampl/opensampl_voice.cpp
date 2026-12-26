// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/sample_pad_playback.h"
#include "opensampl/shared_fx_limiter.h"
#include "opensampl/shared_fx_drive.h"
#include "opensampl/mute_group.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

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
