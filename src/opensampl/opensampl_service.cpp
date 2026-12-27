// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "drivers/mixer.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <cctype>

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
    servicePluginManager();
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
