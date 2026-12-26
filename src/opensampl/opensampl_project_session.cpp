// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/sample_browser_files.h"

using opensampl_browser::browserWithin;
using opensampl_scales::selectableLevelScales;

void OpenSamplApp::projectOpenTrace(const juce::String& message) {
    const auto root = sdRoot();
    if (!root.isDirectory()) return;
    const auto file = root.getChildFile("opensampl-project-open.log");
    if (auto stream = std::unique_ptr<juce::FileOutputStream>(file.createOutputStream(16384))) {
        stream->setPosition(file.getSize());
        stream->writeText(juce::Time::getCurrentTime().toISO8601(true) + " " + message + "\n", false, false, "\n");
        stream->flush();
    }
}

bool OpenSamplApp::isWritableProjectFile(const juce::File& file) const {
    return file.existsAsFile() && file.hasFileExtension("osampl;osproj") &&
        !file.isSymbolicLink() && file.isAChildOf(sdRoot());
}

bool OpenSamplApp::deleteSelectedProject() {
    const juce::File target = projectDeleteTarget;
    const auto root = sdRoot();
    if (!target.existsAsFile() || target.isSymbolicLink() ||
        !browserWithin(target, root) || !target.hasFileExtension("osampl;osproj")) return false;
    if (!target.deleteFile()) return false;
    if (projectCurrentFile == target) projectCurrentFile = juce::File();
    scanProjects();
    return true;
}

juce::File OpenSamplApp::recoveryProjectFile() const {
    const auto folder = sdRoot().getChildFile("SamplOS/Recovery");
    if (folder.isSymbolicLink() || folder.getParentDirectory().isSymbolicLink()) return {};
    const auto file = folder.getChildFile("session.osampl");
    return file.isSymbolicLink() ? juce::File() : file;
}

bool OpenSamplApp::clearProjectRecovery() {
    const auto file = recoveryProjectFile();
    if (file != juce::File() && !file.deleteFile()) return false;
    recoverySnapshotState.reset();
    nextRecoveryCheck = Clock::now() + std::chrono::seconds(30);
    return true;
}

void OpenSamplApp::serviceProjectRecovery() {
    if (sdDiskPaused.load()) return;
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    const auto now = Clock::now();
    if (!recoveryChecked) {
        recoveryChecked = true;
        nextRecoveryCheck = now + std::chrono::seconds(30);
        if (recoveryProjectFile().existsAsFile()) {
            recoveryPrompt.store(true);
            settingsDisplayRefresh.store(true);
        }
    }
    if (recoveryPrompt.load()) {
        const auto action = std::exchange(recoveryAction, RecoveryAction::None);
        if (action == RecoveryAction::None) return;
        if (action == RecoveryAction::Discard && !clearProjectRecovery()) {
            notice.store(2);
            return;
        }
        if (action == RecoveryAction::Recover) {
            if (!loadProjectFile(recoveryProjectFile())) {
                std::atomic_store(&projectOperationMessage,
                    std::make_shared<const juce::String>("RECOVERY COULD NOT BE OPENED"));
                projectOperationVisible.store(true);
                // Keep the saved snapshot available for inspection or retry.
                nextRecoveryCheck = Clock::time_point::max();
            } else {
                projectCurrentFile = juce::File();
                projectNameDraft = "RECOVERED PROJECT";
                projectRecovered = true;
                recoverySnapshotState = savedProjectState;
                page.store(7);
            }
        }
        recoveryPrompt.store(false);
        settingsDisplayRefresh.store(true);
        return;
    }
    if (now < nextRecoveryCheck || playing.load() || editTakeActive() || projectLoading.load() ||
        projectSaveBusy() || mixExportActive.load() || mixExportRequested.load() ||
        captureState.load() != 0 || sampleEditTask.valid() || clipEditJob.valid()) return;
    nextRecoveryCheck = now + std::chrono::seconds(30);
    const auto state = captureEditState();
    if (!projectRecovered && savedProjectState && sameEditState(*savedProjectState, *state)) {
        if (recoverySnapshotState) clearProjectRecovery();
        return;
    }
    if (recoverySnapshotState && sameEditState(*recoverySnapshotState, *state)) return;
    if (saveProject(true)) recoverySnapshotState = state;
}

bool OpenSamplApp::resetEmptyProject() {
    mouseDrag.reset();
    sectionEditorOpen = false;
    closeArrangerMultiCopy();
    externalKnobFx.restorePerformanceState({});
    manualArrangerRecordSequence = -1;
    xlandDiscard = true;
    resetMotherDucky();
    padMuteTargetsOpen.store(false);
    sampleEditToolsOpen.store(false);
    instrumentPage.store(0);
    for (auto& entry : sequenceInstruments)
        std::atomic_store(&entry, std::shared_ptr<const InstrumentAssignment>{});
    resetInputInserts(false);
    resetArrangerRouting();
    restoreExtendedArrangerInserts({}, true);
    arrangerInputMonitor.store(false);
    arrangerInputMute.store(false);
    arrangerInputGain.store(1.f);
    arrangerInputPan.store(0.f);
    arrangerMasterGain.store(1.f);
    flexerBypassed.store(false, std::memory_order_release);
    flexerSampleMode.store(false, std::memory_order_release);
    std::atomic_store(&flexerScratchSample, std::shared_ptr<const Sample>{});
    flexerScratchSourcePad = -1;
    flexerQuantize.store(false, std::memory_order_release);
    flexerWet.store(0.85f, std::memory_order_release);
    arrangerFlexerMix.store(1.f);
    arrangerRecordWet.store(true);
    playing.store(false);
    recording.store(false);
    stopGeneration.fetch_add(1, std::memory_order_release);
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        lyricsEditor.reset();
        arrangerMarkers.clear();
        timingEditor = TimingEditor::Closed;
        swingPercent.store(midi_grid::straight_swing);
        lyricsOpen = false;
        lyricsReadMode = false;
        lyricsVocalReady = false;
        arrangerSeekTick.store(-1);
        arrangerVocalStartTick.store(-1);
        lyricsScroll = 0;
    }
    resetKnobFx();
    projectCurrentFile = juce::File();
    projectNameDraft = "NEW PROJECT";
    bpm.store(defaultProjectBpm);
    metronomeEnabled.store(true);
    countInEnabled.store(true);
    projectMeter.store(0);
    activePattern.store(0);
    activeBank.store(0);
    selectedPad.store(0);
    levelsPitchScale.store(selectableLevelScales.front());
    classicSong.clear();
    classicSongOpen.store(false);
    classicSongRow = 0;
    std::atomic_store(&classicSongPlayback, decltype(classicSongPlayback){});
    songMode.store(false);
    songLength.store(1);
    songPosition.store(0);
    currentStep.store(0);
    midiAbsoluteTick.store(0);
    midiTick.store(0);
    for (auto& kit : sequenceKits) kit.reset();
    for (auto& snapshot : playbackSoundKits) std::atomic_store(&snapshot, std::shared_ptr<const SoundKit>{});
    for (auto& snapshot : playbackInsertKits) std::atomic_store(&snapshot, std::shared_ptr<const InsertKit>{});
    for (auto& kit : sequenceInsertKits) kit.reset();
    for (auto& seq : sequenceBars) seq.store(1);
    for (auto& tempo : sequenceTempo) tempo.store(0);
    for (auto& meter : sequenceMeter) meter.store(0);
    for (auto& speed : sequenceSpeedPercent) speed.store(100);
    fullLevelEnabled.store(false);
    for (auto& padSolo : solo) padSolo.store(false);
    for (auto& seq : sequenceCreated) seq.store(false);
    sequenceCreated[0].store(true);
    for (auto& pattern : patterns) for (auto& pad : pattern) for (auto& step : pad) step.store(0);
    sequenceKits[0] = std::make_unique<SoundKit>();
    restoreSoundKit(0);
    drumIconPickerOpen = false;
    {
        std::lock_guard<std::mutex> lock(editMutex);
        pianoPadPickerOpen.store(false);
        pianoVisiblePads.reset();
        midiEditor.notes.clear();
        midiEditor.nextId = 1;
        setRecordGridTicks(defaultRecordGridTicks);
        recordQuantizeEnabled.store(true);
        midiEditor.undoStack.clear();
        midiEditor.redoStack.clear();
        undoSteps.clear();
        redoSteps.clear();
        publishMidi();
    }
    gridHumanizePattern = -1;
    gridEditPattern = -1;
    arrangerTrackDeleteTarget = -1;
    pendingArrangerPlacement.reset();
    provisionalTakeClip = 0;
    provisionalTakePreviousSequence = -1;
    clearChopTune();
    chopWorkspaceSequence = -1;
    chopRequested.reset();
    manualChopTunings = {};
    manualChopMode.store(false);
    manualChopRunning.store(false);
    manualChopClearConfirm.store(false);
    chopWheelHeld = false;
    assignedChopSamples.clear();
    savedManualChops.clear();
    playlist = opensampl_playlist::Playlist{};
    insertAutomationClips.clear();
    selectedInsertAutomationClip = 0;
    flexerTakes.clear();
    flexerSelectedTake = -1;
    levelsRecordClipId.store(0);
    insertAutomationPoints.clear();
    insertAutomationArmed = false;
    playlistMode.store(false);
    arrangerLoopEnabled.store(false); arrangerLoopStartBar.store(0); arrangerLoopBars.store(8); arrangerLoopEditing.store(false); arrangerFollowPlayhead.store(true); arrangerFollowK2Last = -1;
    playlistSelected.store(0);
    playlistTrack.store(0);
    for (auto& color : playlistTrackColors) color.store(0);
    for (auto& group : arrangerFolderGroups) group.store(0);
    for (auto& collapsed : arrangerFolderCollapsed) collapsed.store(false);
    playlistCursorBar.store(0);
    for (auto& gain : arrangerGain) gain.store(1.0f);
    for (auto& pan : arrangerPan) pan.store(0.0f);
    for (auto& type : playlistTrackTypes) type.store(flexibleTrack);
    mixerAutomationTake = false;
    for (auto& mute : arrangerMuted) mute.store(false);
    for (auto& route : arrangerTrackMidi) route.store(0);
    for (auto& route : arrangerTrackMidiInput) route.store(0);
    for (auto& source : arrangerTrackMidiSource) source.store(0);
    for (auto& arm : arrangerTrackMidiArmed) arm.store(false);
    routedInputTake.store(0);
    routedInputRead.store(routedInputWrite.load(std::memory_order_acquire), std::memory_order_release);
    routedInputNotes.clear();
    routedInputClips.fill({});
    for (auto& solo : arrangerSolo) solo.store(false);
    publishPlaylist();
    clearEditHistory();
    clearPadLfoClocks.store(true, std::memory_order_release);
    // A fresh project needs an authoritative empty kit for its first sequence.
    // Assigning a sample later republishes this snapshot for MIDI playback.
    captureSoundKit(0);
    publishTypedDrumKit();
    markProjectClean();
    return true;
}

bool OpenSamplApp::loadProject() {
    const auto file = projectSelectedFile();
    if (!file.existsAsFile() || !file.hasFileExtension("osampl;osproj")) return false;
    if (!loadProjectFile(file)) return false;
    clearProjectRecovery();
    projectCurrentFile = file;
    // Legacy import is non-destructive: convert to a new .osampl file.
    if (file.hasFileExtension("osproj")) {
        projectNameDraft = file.getFileNameWithoutExtension();
        if (!saveProject()) return false;
    }
    return true;
}

juce::File OpenSamplApp::resolveProjectMedia(const std::string& path, const juce::File& projectDirectory) const {
    const auto stored = juce::String::fromUTF8(path.c_str());
    if (stored.startsWith("@PROJECT/")) {
        if (projectDirectory == juce::File()) return {};
        const auto media = projectDirectory.getChildFile("Media");
        const auto file = projectDirectory.getChildFile(stored.substring(9));
        if (!file.isAChildOf(media)) return {};
        for (auto entry = file; entry != projectDirectory; entry = entry.getParentDirectory())
            if (entry.isSymbolicLink()) return {};
        return file;
    }
    for (const juce::String& prefix : {juce::String("/media/SamplOS/"), juce::String("/media/OPENSAMPLOS/"),
                                       juce::String("/media/OpenSamplOS/"), storageRoot.getFullPathName() + "/"}) {
        if (!stored.startsWith(prefix)) continue;
        const auto relative = stored.substring(prefix.length());
        auto file = storageRoot.getChildFile(relative);
        if (!file.exists() && relative.startsWith("OpenSampl/"))
            file = storageRoot.getChildFile("SamplOS/" + relative.substring(10));
        if (!file.isAChildOf(storageRoot)) return {};
        for (auto entry = file; entry != storageRoot; entry = entry.getParentDirectory())
            if (entry.isSymbolicLink()) return {};
        return file;
    }
    return juce::File(stored);
}

std::string OpenSamplApp::serializeProjectMedia(const std::string& path) const {
    if (!juce::File::isAbsolutePath(path)) return path;
    const juce::File file(path);
    // Store card-relative media under a stable mount prefix.
    if (file.isAChildOf(storageRoot))
        return ("/media/SamplOS/" + file.getRelativePathFrom(storageRoot)).toStdString();
    return path;
}

void OpenSamplApp::finishProjectSave(bool saved) {
    std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
    const auto next = std::exchange(projectAfterSave, ProjectReplacement::None);
    if (saved && next != ProjectReplacement::None) {
        projectSaveProgress.store(-1, std::memory_order_release);
        performProjectReplacement(next);
        return;
    }
    std::atomic_store(&projectOperationMessage, std::make_shared<const juce::String>(
        saved ? (projectPreviewRenderFailed.load() ? "SAVED, PREVIEW FAILED: " : "SAVED: ") +
                    projectCurrentFile.getFileName() : "SAVE FAILED: CHECK SD CARD / SPACE"));
    projectOperationVisible.store(true);
    notice.store(saved && !projectPreviewRenderFailed.load() ? 1 : 2);
    scanProjects();
    if (saved) {
        // Newly saved projects must become the selected entry so the
        // preview indicator and audition refer to the saved file.
        const auto entries=std::atomic_load(&projectFiles);
        for (size_t i=0;i<entries->size();++i)
            if ((*entries)[i]==projectCurrentFile) {projectIndex.store(int(i));break;}
        if (projectPreviewEnabled.load() && !projectPreviewRenderFailed.load()) {
            const auto wav=projectCurrentFile.getSiblingFile(projectCurrentFile.getFileNameWithoutExtension()+".wav");
            if (wav.existsAsFile()) {
                requestFilePreview(wav);
            }
        }
    }
    projectSaveProgress.store(-1, std::memory_order_release);
}
