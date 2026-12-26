// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/shared_arranger_fx_parameters.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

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
