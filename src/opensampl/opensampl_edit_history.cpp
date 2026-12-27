// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/arranger_interaction.h"
#include <tuple>
#include <utility>

namespace {
template<class T, class Visit>
void visitAtoms(std::atomic<T>& value, const Visit& visit) {
    visit(value);
}

template<class T, size_t N, class Visit>
void visitAtoms(std::array<T, N>& values, const Visit& visit) {
    for (auto& value : values) visitAtoms(value, visit);
}

auto noteFields(const midi_grid::Note& note) {
    return std::tie(note.id, note.lane, note.pitch, note.start, note.length, note.velocity,
                    note.pattern, note.fine, note.durationMicro, note.pan,
                    note.chop.start, note.chop.end, note.chop.semitones, note.chop.reverse);
}

auto clipFields(const opensampl_playlist::Clip& clip) {
    return std::tie(clip.id, clip.kind, clip.track, clip.source, clip.position, clip.length,
                    clip.sourceOffset, clip.sourceLength, clip.loop, clip.loopLength, clip.fadeIn,
                    clip.fadeOut, clip.fadeInCurve, clip.fadeOutCurve, clip.gain, clip.loopPhase,
                    clip.playbackRate, clip.sourceFraction, clip.muted);
}

template<class T, class Fields>
bool equalItems(const std::vector<T>& a, const std::vector<T>& b, Fields fields) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(),
        [&](const auto& left, const auto& right) { return fields(left) == fields(right); });
}
} // namespace

struct OpenSamplApp::EditSnapshot {
    opensampl_playlist::Playlist timeline;
    decltype(classicSong) songRows;
    std::shared_ptr<const std::vector<midi_grid::Note>> notes;
    decltype(historySteps) steps;
    decltype(playbackSoundKits) pads;
    decltype(playbackInsertKits) padInserts;
    decltype(savedManualChops) manualChops;
    std::array<std::shared_ptr<const InstrumentAssignment>, 128> instruments;
    decltype(insertAutomationPoints) automation;
    decltype(insertAutomationClips) automationClips;
    decltype(arrangerMarkers) markers;
    decltype(flexerEvents) flexer;
    decltype(flexerTakes) flexerRegions;
    std::shared_ptr<const opensampl_knob_fx::Timeline> knobFx;
    std::array<int64_t, opensampl_knob_fx::knobCount> knobFxAssignments {};
    std::array<opensampl_knob_fx::ExternalFx::InsertParameters, opensampl_knob_fx::knobCount>
        knobFxParameters {};
    std::shared_ptr<const Sample> flexerSample;
    std::string lyrics;
    std::vector<int> integers;
    std::vector<float> parameters;
    std::vector<bool> switches;
    int midiKey = 0, lastDivision = 16;
    midi_grid::Scale midiScale = midi_grid::Scale::Chromatic;
    int sequence = 0, bank = 0, pad = 0;
    int track = 0, bar = 0, offset = 0, scratchPad = -1;
    uint64_t selectedClip = 0, nextAutomationId = 1;
    uint32_t duckTrackTargets = 0;
};

void OpenSamplApp::visitEditControls(const std::function<void(std::atomic<int>&)>& integer,
                                   const std::function<void(std::atomic<float>&)>& parameter,
                                   const std::function<void(std::atomic<bool>&)>& toggle,
                                   const std::function<void(std::atomic<uint8_t>&)>& byte) {
    visitAtoms(sequenceBars, integer);
    visitAtoms(sequenceTempo, parameter);
    visitAtoms(sequenceMeter, integer);
    visitAtoms(sequenceSpeedPercent, integer);
    visitAtoms(sequenceCreated, toggle);
    visitAtoms(song, byte);
    integer(songLength);
    toggle(songMode);
    parameter(bpm);
    integer(projectMeter);
    integer(recordGridTicks);
    integer(swingPercent);
    integer(levelsRoot);
    integer(levelsScale);
    integer(levelsOctave);
    toggle(levelsMinor);
    integer(progressionGenre);
    integer(progressionIndex);
    integer(progressionStrum);
    toggle(progressionStrumDown);
    integer(noteRepeatDivision);
    toggle(recordQuantizeEnabled);
    toggle(countInEnabled);
    toggle(metronomeEnabled);
    toggle(fullLevelEnabled);
    visitAtoms(solo, toggle);
    integer(arrangerLoopBars);
    toggle(arrangerLoopEnabled);
    visitAtoms(playlistTrackTypes, integer);
    visitAtoms(playlistTrackColors, integer);
    visitAtoms(arrangerFolderGroups, integer);
    visitAtoms(arrangerFolderCollapsed, toggle);
    integer(motherDuckySource);
    visitAtoms(arrangerTrackOutput, integer);
    visitAtoms(arrangerTrackMidi, integer);
    visitAtoms(arrangerTrackMidiInput, integer);
    visitAtoms(arrangerTrackMidiSource, integer);
    visitAtoms(arrangerSends, parameter);
    visitAtoms(arrangerBusGain, parameter);
    visitAtoms(arrangerBusPan, parameter);
    visitAtoms(arrangerBusMute, toggle);
    visitAtoms(arrangerBusSolo, toggle);
    visitAtoms(arrangerMuted, toggle);
    visitAtoms(arrangerSolo, toggle);
    visitAtoms(arrangerGain, parameter);
    visitAtoms(arrangerPan, parameter);
    parameter(arrangerInputGain);
    parameter(arrangerInputPan);
    parameter(arrangerMasterGain);
    toggle(arrangerInputMonitor);
    toggle(arrangerInputMute);
    toggle(arrangerRecordWet);
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) visitAtoms(arrangerChannelFxType[channel], integer);
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) visitAtoms(arrangerChannelFxAmount[channel], parameter);
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) visitAtoms(arrangerChannelFxMix[channel], parameter);
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) visitAtoms(arrangerChannelFxBypass[channel], toggle);
    visitAtoms(arrangerInputFxType, integer);
    visitAtoms(arrangerInputFxAmount, parameter);
    visitAtoms(arrangerInputFxMix, parameter);
    visitAtoms(arrangerInputFxBypass, toggle);
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) visitAtoms(arrangerCompressorParams[channel], parameter);
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) visitAtoms(arrangerTimeFxParams[channel], parameter);
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) visitAtoms(arrangerEq6Params[channel], parameter);
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) visitAtoms(arrangerPitchParams[channel], parameter);
    for (size_t channel = 0; channel < instrumentFxIndex; ++channel) visitAtoms(arrangerAdvancedParams[channel], parameter);
    toggle(flexerQuantize);
    toggle(flexerBypassed);
    toggle(flexerSampleMode);
    parameter(flexerWet);
    parameter(arrangerFlexerMix);
}

OpenSamplApp::EditState OpenSamplApp::captureEditState() {
    auto state = std::make_shared<EditSnapshot>();
    state->timeline = playlist;
    state->songRows = classicSong;
    const auto midi = std::atomic_load(&midiPlayback);
    state->notes = std::shared_ptr<const std::vector<midi_grid::Note>>(midi, &midi->notes);
    {
        std::lock_guard<std::mutex> lock(editMutex);
        state->midiKey = midiEditor.key;
        state->midiScale = midiEditor.scale;
        state->lastDivision = lastRecordGridTicks;
    }
    for (size_t sequence = 0; sequence < historySteps.size(); ++sequence) {
        if (!historySteps[sequence]) {
            auto snapshot = std::make_shared<LegacySteps>();
            for (size_t pad = 0; pad < snapshot->size(); ++pad)
                for (size_t step = 0; step < (*snapshot)[pad].size(); ++step)
                    (*snapshot)[pad][step] = patterns[sequence][pad][step].load(std::memory_order_relaxed);
            historySteps[sequence] = std::move(snapshot);
        }
        state->pads[sequence] = std::atomic_load(&playbackSoundKits[sequence]);
        state->padInserts[sequence] = std::atomic_load(&playbackInsertKits[sequence]);
        const auto instrument = std::atomic_load(&sequenceInstruments[sequence]);
        if (instrument && instrument->xland) {
            auto settings = std::make_shared<InstrumentAssignment>(*instrument);
            settings->xland.reset();
            state->instruments[sequence] = std::move(settings);
        } else state->instruments[sequence] = instrument;
    }
    state->steps = historySteps;
    if (manualChopMode.load()) rememberManualChops();
    for (const auto& [key, workspace] : savedManualChops) {
        const auto& [sequence, pad] = key;
        const auto& kit = sequenceKits[size_t(sequence)];
        const auto sample = workspace.sample.lock();
        if (kit && sample && (*kit)[pad].sample == sample) state->manualChops.emplace(key, workspace);
    }
    state->automation = insertAutomationPoints;
    state->automationClips = insertAutomationClips;
    state->markers = arrangerMarkers;
    state->flexer = flexerEvents;
    state->flexerRegions = flexerTakes;
    state->knobFx = std::atomic_load(&knobFxPlayback);
    for (size_t i = 0; i < knobFxSettings.size(); ++i) {
        const auto setting = knobFxSettings[i].load(std::memory_order_relaxed);
        state->knobFxAssignments[i] = setting;
        state->knobFxParameters[i] = knobFxParameters[i].read(opensampl_knob_fx::Setting::unpack(setting).effect);
    }
    state->flexerSample = std::atomic_load(&flexerScratchSample);
    state->lyrics = lyricsEditor.text;
    state->sequence = activePattern.load();
    state->bank = activeBank.load();
    state->pad = selectedPad.load();
    state->track = playlistTrack.load();
    state->bar = playlistCursorBar.load();
    state->offset = playlistFineOffset.load();
    state->selectedClip = playlistSelected.load();
    state->duckTrackTargets = motherDuckyTrackTargets.load();
    state->nextAutomationId = nextInsertAutomationClipId;
    state->scratchPad = flexerScratchSourcePad;
    state->integers.reserve(850);
    state->parameters.reserve(10000);
    state->switches.reserve(650);
    visitEditControls([&](auto& value) { state->integers.push_back(value.load(std::memory_order_relaxed)); },
                      [&](auto& value) { state->parameters.push_back(value.load(std::memory_order_relaxed)); },
                      [&](auto& value) { state->switches.push_back(value.load(std::memory_order_relaxed)); },
                      [&](auto& value) { state->integers.push_back(value.load(std::memory_order_relaxed)); });
    visitFlexerEditControls([&](auto& value) { state->integers.push_back(int(value.load())); },
                            [&](auto& value) { state->parameters.push_back(value.load()); },
                            [&](auto& value) { state->switches.push_back(value.load()); });
    return state;
}

bool OpenSamplApp::sameSoundKit(const SoundKit& a, const SoundKit& b) {
    const auto fields = [](const PadAssignment& p) {
        return std::tie(p.sample, p.eq6, p.stretchValues, p.fadeIn, p.fadeOut, p.muteTargets,
                        p.articulation, p.articulationRate, p.articulationHits, p.start, p.end, p.gain, p.pan, p.attack, p.decay, p.sustain, p.release,
                        p.eqLow, p.eqMid, p.eqHigh, p.modRate, p.modDepth, p.modShape, p.modTarget, p.modDivision, p.modFree, p.zoom, p.fineTune, p.stretch,
                        p.pitch, p.chopCount, p.chopMarker, p.muteGroup, p.drumIcon, p.linkedPad, p.gated, p.mono, p.muted, p.reverse,
                        p.loop, p.chopPositions, p.padColour, p.portamentoMs, p.layers, p.keygroup, p.keygroupEnvelopeEdits);
    };
    return std::equal(a.begin(), a.end(), b.begin(),
        [&](const auto& left, const auto& right) { return fields(left) == fields(right); });
}

bool OpenSamplApp::sameInsertKit(const InsertKit& a, const InsertKit& b) {
    const auto fields = [](const PadInsertAssignment& fx) {
        return std::tie(fx.enabled, fx.type, fx.preset, fx.amount, fx.mix, fx.extra, fx.eq);
    };
    for (size_t pad = 0; pad < a.size(); ++pad)
        for (size_t fx = 0; fx < a[pad].size(); ++fx) {
            const auto& left = a[pad][fx];
            const auto& right = b[pad][fx];
            if (!left.enabled && !right.enabled && left.type == 0 && right.type == 0) continue;
            if (fields(left) != fields(right)) return false;
        }
    return true;
}

bool OpenSamplApp::sameEditState(const EditSnapshot& a, const EditSnapshot& b) const {
    if (a.midiKey != b.midiKey || a.midiScale != b.midiScale || a.lastDivision != b.lastDivision ||
        a.duckTrackTargets != b.duckTrackTargets || a.integers != b.integers || a.parameters != b.parameters || a.switches != b.switches ||
        a.songRows != b.songRows || a.knobFx != b.knobFx || a.knobFxAssignments != b.knobFxAssignments ||
        a.knobFxParameters != b.knobFxParameters || a.markers != b.markers ||
        a.manualChops != b.manualChops ||
        a.flexerSample != b.flexerSample || a.scratchPad != b.scratchPad || a.lyrics != b.lyrics ||
        !equalItems(a.timeline.clips(), b.timeline.clips(), clipFields) ||
        (a.notes != b.notes && !equalItems(*a.notes, *b.notes, noteFields))) return false;
    static const SoundKit emptyPads {};
    static const InsertKit emptyInserts {};
    for (size_t i = 0; i < a.steps.size(); ++i) {
        const auto& left = a.instruments[i];
        const auto& right = b.instruments[i];
        if (left != right && (!left || !right || left->type != right->type ||
            left->presetIndex != right->presetIndex || left->controls != right->controls ||
            left->mixerInserts != right->mixerInserts)) return false;
        if (a.steps[i] != b.steps[i] && *a.steps[i] != *b.steps[i]) return false;
        if (a.pads[i] != b.pads[i] &&
            !sameSoundKit(a.pads[i] ? *a.pads[i] : emptyPads, b.pads[i] ? *b.pads[i] : emptyPads))
            return false;
        if (a.padInserts[i] != b.padInserts[i] &&
            !sameInsertKit(a.padInserts[i] ? *a.padInserts[i] : emptyInserts,
                           b.padInserts[i] ? *b.padInserts[i] : emptyInserts))
            return false;
    }
    return equalItems(a.automation, b.automation, [](const auto& p) {
               return std::tie(p.tick, p.channel, p.slot, p.parameter, p.value);
           }) && equalItems(a.automationClips, b.automationClips, [](const auto& c) {
               return std::tie(c.id, c.start, c.end, c.channel, c.slot, c.parameter);
           }) && equalItems(a.flexer, b.flexer, [](const auto& event) {
               return std::tie(event.tick, event.pad, event.amount);
           }) && equalItems(a.flexerRegions, b.flexerRegions, [](const auto& take) {
               return std::tie(take.start, take.end);
           });
}

OpenSamplApp::EditHistoryScope::EditHistoryScope(OpenSamplApp& owner, bool enabled, int gestureKey)
    : app(owner), gesture(gestureKey) {
    if (enabled && !app.takeHistoryBefore) before = app.captureEditState();
}

OpenSamplApp::EditHistoryScope::~EditHistoryScope() {
    if (!before) return;
    if (app.editTakeActive()) app.takeHistoryBefore = std::move(before);
    else app.recordEdit(std::move(before), app.captureEditState(), gesture);
}

bool OpenSamplApp::editTakeActive() const {
    return knobFxRecording || gridDrawNoteId || recording.load() || flexerPerformanceRecording || automationEditorReplaceRecording ||
           playlistMoving.load() || (arrangerCapture.load() && captureState.load() != 0) ||
           std::any_of(erasePadHeld.begin(), erasePadHeld.end(), [](const auto& pad) { return pad.load(); });
}

void OpenSamplApp::recordEdit(EditState before, EditState after, int gesture) {
    if (sameEditState(*before, *after)) return;
    const auto now = Clock::now();
    if (gesture >= 0 && !editUndo.empty() && editRedo.empty() &&
        editUndo.back().gesture == gesture && now - editUndo.back().lastChange < std::chrono::milliseconds(450)) {
        if (sameEditState(*editUndo.back().before, *after)) editUndo.pop_back();
        else {
            editUndo.back().after = std::move(after);
            editUndo.back().lastChange = now;
        }
        return;
    }
    constexpr size_t historyLimit = 48;
    if (editUndo.size() >= historyLimit) editUndo.pop_front();
    editUndo.push_back({std::move(before), std::move(after), gesture, now});
    editRedo.clear();
}

void OpenSamplApp::restoreEditState(const EditSnapshot& state) {
    const bool resume = playing.load();
    const bool restoreManualTune = tuningChops() && chopTuneMode == 0;
    const int selectedSlice = chopTuneSelected;
    const int64_t resumeTick = playlistMode.load() ? midiAbsoluteTick.load() : midiTick.load();
    playing.store(false);
    recording.store(false);
    stopGeneration.fetch_add(1, std::memory_order_release);
    arrangementBridge.submit({opensampl_arrangement::TransportCommandType::Stop});
    arrangerSeekTick.store(-1);
    arrangerVocalStartTick.store(-1);
    insertAutomationArmed = false;
    insertAutomationLastTick = -1;
    nextInsertAutomationClipId = state.nextAutomationId;
    insertAutomationPoints = state.automation;
    insertAutomationClips = state.automationClips;
    selectedInsertAutomationClip = 0;
    selectedAutomationPointTick = -1;
    arrangerMarkers = state.markers;
    lyricsEditor.reset(state.lyrics);
    flexerEvents = state.flexer;
    flexerTakes = state.flexerRegions;
    knobFxRecording = knobFxDelete = false;
    knobFxPending = {};
    knobFxStaged.clear();
    knobFxTouched.store(0);
    if (state.knobFx->empty()) knobFxLaneSelected = false;
    knobFxTake = state.knobFx->empty() ? -1 : std::clamp(knobFxTake, 0, int(state.knobFx->size()) - 1);
    knobFxPoint = 0;
    std::atomic_store(&knobFxPlayback, state.knobFx);
    for (size_t i = 0; i < knobFxSettings.size(); ++i) {
        const auto setting = state.knobFxAssignments[i];
        knobFxParameters[i].store(opensampl_knob_fx::Setting::unpack(setting).effect, state.knobFxParameters[i]);
        knobFxSettings[i].store(setting, std::memory_order_relaxed);
    }
    knobFxParamEditing.store(false);
    flexerScratchSourcePad = state.scratchPad;
    std::atomic_store(&flexerScratchSample, state.flexerSample);
    flexerSelectedTake = flexerTakes.empty() ? -1 : 0;
    flexerActiveLivePad = -1;
    flexerPad.store(-1);
    flexerQueuedPad.store(-1);
    flexerQueuedTick.store(-1);
    flexerLastPlaybackTick = -1;

    size_t integer = 0, parameter = 0, toggle = 0;
    const auto restoreInteger = [&](auto& value) { value.store(state.integers[integer++]); };
    const auto restoreParameter = [&](auto& value) { value.store(state.parameters[parameter++]); };
    const auto restoreToggle = [&](auto& value) { value.store(state.switches[toggle++]); };
    visitEditControls(restoreInteger, restoreParameter, restoreToggle, restoreInteger);
    visitFlexerEditControls(restoreInteger, restoreParameter, restoreToggle);
    activePattern.store(state.sequence);
    activeBank.store(state.bank);
    selectedPad.store(state.pad);
    playlistTrack.store(state.track);
    playlistCursorBar.store(state.bar);
    playlistFineOffset.store(state.offset);
    playlistSelected.store(state.selectedClip);
    motherDuckyTrackTargets.store(state.duckTrackTargets);
    if (playlistTrackTypeEditing.load()) playlistTypeChoice.store(arrangerTrackType(state.track));
    gridCursor.store(std::min(gridCursor.load(), sequenceLengthTicks(state.sequence) / 16 - 1));
    playlistMoving.store(false);
    for (size_t i = 0; i < state.steps.size(); ++i) {
        if (historySteps[i] != state.steps[i]) {
            for (size_t pad = 0; pad < (*state.steps[i]).size(); ++pad)
                for (size_t step = 0; step < (*state.steps[i])[pad].size(); ++step)
                    patterns[i][pad][step].store((*state.steps[i])[pad][step]);
        }
        if (state.pads[i] != std::atomic_load(&playbackSoundKits[i])) {
            sequenceKits[i] = state.pads[i] ? std::make_unique<SoundKit>(*state.pads[i]) : nullptr;
            std::atomic_store(&playbackSoundKits[i], state.pads[i]);
        }
        if (state.padInserts[i] != std::atomic_load(&playbackInsertKits[i])) {
            sequenceInsertKits[i] = state.padInserts[i] ? std::make_unique<InsertKit>(*state.padInserts[i]) : nullptr;
            std::atomic_store(&playbackInsertKits[i], state.padInserts[i]);
        }
        auto instrument = state.instruments[i];
        if (instrument && instrument->type == opensampl_instruments::Instrument::XLand) {
            const auto current = std::atomic_load(&sequenceInstruments[i]);
            auto restored = std::make_shared<InstrumentAssignment>(*instrument);
            restored->xland = current && current->type == restored->type &&
                current->presetIndex == restored->presetIndex && current->xland ?
                current->xland : loadXLandProgram(restored->presetIndex);
            instrument = std::move(restored);
        }
        std::atomic_store(&sequenceInstruments[i], std::move(instrument));
    }
    historySteps = state.steps;
    if (!sequenceKits[size_t(state.sequence)]) sequenceKits[size_t(state.sequence)] = std::make_unique<SoundKit>();
    restoreSoundKit(state.sequence);
    playlist = state.timeline;
    classicSong = state.songRows;
    std::atomic_store(&audioWindows, std::shared_ptr<const std::vector<AudioWindow>>{});
    {
        std::lock_guard<std::mutex> lock(editMutex);
        midiEditor.endRecordingTake();
        midiEditor.notes = *state.notes;
        if (page.load() == 2) prunePianoPadSelection();
        midiEditor.nextId = 1;
        for (auto& note : midiEditor.notes) {
            midiEditor.nextId = std::max(midiEditor.nextId, note.id + 1);
            note.monitorUntil = 0;
        }
        setRecordGridTicks(recordGridTicks.load());
        midiEditor.key = state.midiKey;
        midiEditor.scale = state.midiScale;
        lastRecordGridTicks = state.lastDivision;
        recordedNoteId.fill(0);
        publishMidi();
    }
    savedManualChops = state.manualChops;
    chopRequested.reset();
    chopWorkspaceSequence = -1;
    manualChopMode.store(false);
    manualChopRunning.store(false);
    manualEdgeGesture = -1;
    manualChopTunings = {};
    clearChopTune();
    if (page.load() == 1 && (editTab.load() == 1 || restoreManualTune)) {
        openSampleEditTool(1);
        if (restoreManualTune) {
            leaveManualChopAudition();
            editTab.store(3);
            chopTuneSelected = std::clamp(selectedSlice, 0, std::max(0, chopTuneCount - 1));
        }
    }
    publishPlaylist();
    if (resume) {
        arrangerSeekTick.store(resumeTick, std::memory_order_release);
        playing.store(true, std::memory_order_release);
    }
}

void OpenSamplApp::markProjectClean() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    savedProjectState = captureEditState();
    projectRecovered = false;
}

bool OpenSamplApp::projectHasUnsavedChanges() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    return projectRecovered || editTakeActive() || (savedProjectState && !sameEditState(*savedProjectState, *captureEditState()));
}

void OpenSamplApp::clearEditHistory() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    editUndo.clear();
    editRedo.clear();
    editUndoRequests.clear();
    takeHistoryBefore.reset();
    historySteps.fill(nullptr);
}

void OpenSamplApp::serviceEditHistory() {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    if (editTakeActive()) return;
    if (takeHistoryBefore) recordEdit(std::exchange(takeHistoryBefore, {}), captureEditState());
    while (!editUndoRequests.empty()) {
        const bool redo = editUndoRequests.front();
        editUndoRequests.pop_front();
        auto& from = redo ? editRedo : editUndo;
        auto& to = redo ? editUndo : editRedo;
        if (from.empty()) continue;
        auto entry = std::move(from.back());
        from.pop_back();
        restoreEditState(*(redo ? entry.after : entry.before));
        entry.gesture = -1;
        to.push_back(std::move(entry));
    }
}

void OpenSamplApp::surface(const SurfaceEvent& event) {
    std::lock_guard<std::recursive_mutex> lock(insertAutomationMutex);
    displayInputChanged.store(true, std::memory_order_release);
    if (event.syncing && page.load() == 1 && event.input.kind == SurfaceInput::Kind::Button &&
        !is_button(event.input, SurfaceButton::Shift)) return;
    if (externalKnobFx.consumeCapturedPadRelease(event)) return;
    if (event.input.pressed && (is_button(event.input, SurfaceButton::TopLeft) ||
        is_button(event.input, SurfaceButton::Stop))) externalKnobFx.clearPerformanceFocus();
    if (!looperReplayPress && looperSurface(event)) return;
    if (studioMode.load(std::memory_order_acquire)) {
        using opensampl_controller::Op;
        using opensampl_controller::MixerAction;
        const auto mixEdit = [&](MixerAction action, unsigned value) {
            studioCommand = opensampl_controller::Message{Op::MixerEdit, false,
                opensampl_controller::packMixerEdit(studioMixerTrack.load(), action, value)};
        };
        if (event.syncing) return;
        const auto view = studioView.load();
        if (studioConnected.load() && (view == 2 || view == 3 || view == 4)) {
            if (is_control(event.input, SurfaceControl::K1)) {
                studioNoteRow.store(unsigned(event.input.value) / 16);
                return;
            }
            if (event.pad >= 0 && event.pad < 16 &&
                (event.midi.status & 0xf0) == 0x90 && event.midi.value) {
                studioCommand = opensampl_controller::Message{Op::ToggleNote, false,
                    studioNoteRow.load() * 16 + unsigned(event.pad)};
                return;
            }
        }
        if (is_button(event.input, SurfaceButton::Shift)) studioShift = event.input.pressed;
        if (studioConnected.load() && view == 1 && is_control(event.input, SurfaceControl::Fader)) {
            if (studioShift) studioPixelsPerBar.store(opensampl_controller::arrangerPixelsForFader(event.input.value));
            else studioVisibleTracks.store(opensampl_controller::arrangerLanesForFader(event.input.value));
            return;
        }
        if (studioConnected.load() && view == 5) {
            if (is_control(event.input, SurfaceControl::K1)) { mixEdit(MixerAction::Level, event.input.value); return; }
            if (is_control(event.input, SurfaceControl::K2)) { mixEdit(MixerAction::Pan, event.input.value); return; }
            if (event.input.pressed && is_button(event.input, SurfaceButton::TopMiddle)) {
                mixEdit(MixerAction::Mute, 0); return;
            }
            if (event.input.pressed && is_button(event.input, SurfaceButton::TopRight)) {
                mixEdit(MixerAction::Solo, 0); return;
            }
            if (is_control(event.input, SurfaceControl::Wheel) && event.input.delta) {
                const auto track = unsigned(std::clamp(int(studioMixerTrack.load()) + event.input.delta, 0, 31));
                studioMixerTrack.store(track);
                studioCommand = opensampl_controller::Message{Op::MixerTrack, false, track};
                return;
            }
        }
        if (studioConnected.load() && view == 1) {
            const auto place = [&] {
                if (const auto id = studioGrabbedClip.load()) {
                    studioPlacement = opensampl_controller::Message{Op::ClipPlacement, false,
                        opensampl_controller::packClipPlacement(id, studioCursorTrack.load(), studioCursorBar.load())};
                }
            };
            if (is_control(event.input, SurfaceControl::Wheel) && event.input.delta) {
                if (studioShift) studioCursorTrack.store(opensampl_arranger::trackAfterTurn(
                    studioCursorTrack.load(), event.input.delta, arrangerTrackCount));
                else studioCursorBar.store(opensampl_arranger::cursorBarAfterTurn(
                    studioCursorBar.load(), event.input.delta));
                place();
                return;
            }
            if (event.input.pressed && is_button(event.input, SurfaceButton::WheelPush)) {
                if (studioGrabbedClip.exchange(0)) return;
                if (studioShift) return;
                if (const auto clips = std::atomic_load(&studioClips)) {
                    const auto meter = meters[size_t(studioMeter.load())];
                    const int ticks = 4096 * meter.beats / meter.unit;
                    const auto id = opensampl_arranger::clipAtBar(clips->clips.begin(),
                        clips->clips.begin() + clips->count, studioCursorTrack.load(),
                        int64_t(studioCursorBar.load()) * ticks, ticks,
                        [&](const auto& item) { return uint64_t(item - clips->clips.begin()) + 1; });
                    // A selection under the cursor can start in an earlier bar.
                    // Keep the cursor at the chosen cell when Studio echoes it.
                    studioSelection.store(unsigned(id));
                    studioCommand = opensampl_controller::Message{Op::Select, false, uint32_t(id)};
                }
                return;
            }
            if (event.input.pressed && !studioShift && is_button(event.input, SurfaceButton::TopMiddle)) {
                if (studioGrabbedClip.exchange(0)) return;
                studioGrabbedClip.store(studioSelection.load());
                return;
            }
        }
        if (studioConnected.load() && is_control(event.input, SurfaceControl::Wheel) && event.input.delta) {
            studioCommand = opensampl_controller::Message{Op::Step, false, uint32_t(event.input.delta > 0)};
            return;
        }
        if (!event.input.pressed) return;
        if (is_button(event.input, SurfaceButton::Stop) && studioShift) {
            studioExitPending = studioConnected.exchange(false);
            studioCommand.reset();
            studioPlacement.reset();
            studioMode.store(false, std::memory_order_release);
        } else if (studioConnected.load()) {
            if (is_button(event.input, SurfaceButton::Play)) studioCommand = opensampl_controller::Message{Op::Play};
            else if (is_button(event.input, SurfaceButton::Stop)) studioCommand = opensampl_controller::Message{Op::Stop};
            else if (is_button(event.input, SurfaceButton::Sample))
                studioCommand = opensampl_controller::Message{Op::View, false, 0};
            else if (is_button(event.input, SurfaceButton::Seq))
                studioCommand = opensampl_controller::Message{Op::View, false, studioShift ? 1u : 2u};
            else if (is_button(event.input, SurfaceButton::Mute))
                studioCommand = opensampl_controller::Message{Op::View, false, 5};
            else if (is_button(event.input, SurfaceButton::SampleSelect))
                studioCommand = opensampl_controller::Message{Op::View, false, 7};
            else if (is_button(event.input, SurfaceButton::WheelPush))
                studioCommand = opensampl_controller::Message{Op::View, false, 3};
        }
        return;
    }
    if (clipEditorSurface(event) || (deviceDialog == DeviceDialog::None && sectionEditorSurface(event))) return;
    const int currentPage = page.load();
    const int previousTab = editTab.load();
    const int sampleEditContext = currentPage == 1 ? sampleEditControlContext() : -1;
    const bool wasTuningChops = tuningChops();
    const bool wasChopping = currentPage == 1 && previousTab == 1 && !sampleEditToolsOpen.load();
    const bool wasManualChop = wasChopping && manualChopMode.load();
    const int chopSource = wasManualChop ? manualChopSource.load() : selectedPad.load();
    const bool pianoWasOpen = currentPage == 2 && gridMode.load();
    const int previousPattern = activePattern.load();
    if (gridDrawNoteId && (currentPage != 2 ||
        (is_button(event.input, SurfaceButton::WheelPush) && !event.input.pressed)))
        gridDrawNoteId = 0;
    const bool historyScreen = currentPage == 0 || (currentPage == 1 && editTab.load() != 1) || currentPage == 2 || currentPage == 3 ||
                               currentPage == 5 || currentPage == 7 || currentPage == 9;
    const bool undo = is_button(event.input, SurfaceButton::Minus);
    const bool redo = is_button(event.input, SurfaceButton::Plus);
    const bool projectBusy = projectLoading.load() || projectSaveBusy() || projectOperationVisible.load();
    const bool exporting = mixExportActive.load() || mixExportRequested.load();
    const auto historyReady = [&] {
        return !editTakeActive() && repeatRead.load() == repeatWrite.load() &&
               levelRecordRead.load() == levelRecordWrite.load() && routedInputRead.load() == routedInputWrite.load();
    };
    if ((takeHistoryBefore || !editUndoRequests.empty()) && historyReady()) serviceEditHistory();
    if (historyScreen && !pianoPadPickerOpen.load() && !arrangerAutomationCopy && gridHumanizePattern < 0 && smartKitController.closed() && timeCorrectPattern < 0 && !normalizeTarget && !flattenController.active() && projectReplacementConfirm == ProjectReplacement::None && !pendingArrangerPlacement && arrangerTrackDeleteTarget < 0 && !projectBusy && !exporting && deviceDialog == DeviceDialog::None &&
        generateController.closed() &&
        !settingsOpen && rollingCapture.stage() == RollingCaptureController::Stage::Closed && !arrangerRecordWarning.load() && shiftHeld.load() &&
        event.input.pressed && (undo || redo) && !isInsertReorderGesture(event)) {
        if (classicSongOpen.load() && playing.load()) stopClassicSong();
        if (playlistMoving.load()) playlistMoving.store(false);
        gridDrawNoteId = 0;
        if (editTakeActive()) {
            const MidiEvent stop {0x90, surface_buttons[size_t(SurfaceButton::Stop)].number, 127};
            surfaceImpl({stop, surface_input(stop)});
            for (auto& pad : erasePadHeld) pad.store(false);
        }
        if (editUndoRequests.size() < 48) editUndoRequests.push_back(redo);
        if (historyReady()) serviceEditHistory();
        return;
    }
    const auto kind = event.midi.status & 0xf0;
    const bool isEditEvent = event.input.kind != SurfaceInput::Kind::None || kind == 0x90 || kind == 0x80;
    const bool authoring = !manualOpen && (historyScreen || currentPage == 1 || currentPage == 5) &&
                           !projectBusy && !exporting && !event.syncing && isEditEvent &&
                           rollingCapture.stage() == RollingCaptureController::Stage::Closed &&
                           !is_button(event.input, SurfaceButton::Shift) &&
                           !is_control(event.input, SurfaceControl::MainVolume);
    // Controls emit a stream of absolute values. One turn is one undo step.
    int gesture = -1;
    if (event.input.kind == SurfaceInput::Kind::Control) {
        const int control = int(event.input.index) * 2 + int(shiftHeld.load());
        if (currentPage == 1) {
            // Each parameter has its own undo gesture even if every edit uses
            // the same physical fader.
            gesture = (1 << 30) + sampleEditContext * 16 + control;
        } else {
            gesture = (((currentPage * 128 + activePattern.load()) * 34 + arrangerMixerChannel.load()) * 128 +
                       selectedPad.load()) * 16 + control;
        }
    }
    if (gesture < 0 && event.input.pressed && !editUndo.empty()) editUndo.back().gesture = -1;
    EditHistoryScope history(*this, authoring, gesture);
    syncInstrumentInsertEditor();
    surfaceImpl(event);
    const bool effectEditorOpen = page.load() == 3 &&
        (arrangerMixerOpen.load() ? mixerInsertEditorOpen() && arrangerFxDetailOpen.load()
                                 : mixerInserts.load() && insertDetail.load());
    if (!effectEditorOpen) externalKnobFx.clearPerformanceFocus();
    publishInstrumentInsertEdits();
    syncInstrumentInsertEditor();
    const int nextPage = page.load();
    const int nextTab = editTab.load();
    if (nextPage != 1 || sampleEditToolsOpen.load() || previousPattern != activePattern.load())
        chopTuneInEditor = false;
    if (nextPage == 1 && (currentPage != 1 || previousTab != nextTab)) {
        const int field = editControl.load();
        editControl.store(std::clamp(field, 0, sampleEditFieldCount(nextTab) - 1));
    }
    if (currentPage == 1 && (nextPage != 1 || sampleEditContext != sampleEditControlContext()))
        sampleEditFaderContext = -1;
    if (nextPage == 1 && editTab.load() == 0 && editControl.load() < 2)
        trimFocusEnd = editControl.load() == 1;
    if (currentPage == 2 && nextPage != 2) gridSelecting.store(false);
    if (wasChopping && (nextPage != 1 || editTab.load() != 1 || sampleEditToolsOpen.load())) {
        chopWheelHeld = false;
        manualEdgeGesture = -1;
        chopRequested.reset();
        std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>{});
        std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
        chopPreviewPlayhead.store(-1.f, std::memory_order_relaxed);
        if (previousPattern == activePattern.load()) {
            if (nextPage == 1 && !sampleEditToolsOpen.load() && chopSource >= 0 && chopSource < 128) {
                refreshChopTune(unsigned(chopSource), wasManualChop);
                chopTuneInEditor = true;
            }
            if (wasManualChop) leaveManualChopAudition();
        }
    }
    if (wasTuningChops && (nextPage != 1 || editTab.load() != 3 || sampleEditToolsOpen.load())) {
        std::atomic_store(&previewRequested, std::shared_ptr<const PreviewRequest>{});
        std::atomic_store(&previewPublished, std::shared_ptr<const PreviewVoice>{});
    }
    if (previousPattern != activePattern.load() && chopTuneSequence != activePattern.load()) clearChopTune();
    if (nextPage == 2 && gridMode.load() && (!pianoWasOpen || activePattern.load() != previousPattern))
        focusPianoRoll();
    const bool returnedFromLevels = currentPage == 9 && nextPage == levelsReturnPage;
    if (classicSongOpen.load() && nextPage != currentPage && !returnedFromLevels &&
        !is_button(event.input, SurfaceButton::SixteenLevels)) {
        stopClassicSong();
        classicSongOpen.store(false);
    }
}
