// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/harmony_progressions.h"
#include "opensampl/project_format.h"
#include "opensampl/sample_browser_files.h"
#include <fstream>
#include <iomanip>
#include "opensampl/project_recovery.h"
#include "opensampl/flexer_patterns.h"
#include <limits>

namespace routing = opensampl_routing;
using opensampl_browser::browserWithin;
using opensampl_project::legacyArrangerSlotCount;
using opensampl_project::savedChopRegionCount;
using opensampl_scales::selectableLevelScales;
using opensampl_harmony::selectedProgression;
using opensampl_project::trackSlotCount;

bool OpenSamplApp::saveProject(bool recovery, bool collect) {
    juce::File target, bundle;
    struct StagingDirectory {
        juce::File path;
        ~StagingDirectory() { if (path != juce::File()) path.deleteRecursively(); }
    } stage;
    if (collect) {
        if (playing.load() || editTakeActive() || captureState.load() != 0 || sdDiskPaused.load()) return false;
        const auto directory = sdRoot().getChildFile("SamplOS/Projects");
        if (!sdRoot().isDirectory() || directory.isSymbolicLink() ||
            directory.getParentDirectory().isSymbolicLink() || !directory.createDirectory()) return false;
        const auto name = projectCurrentFile.existsAsFile() ? projectCurrentFile.getFileNameWithoutExtension()
                                                           : projectNameDraft.trim().replaceCharacters("/\\", "__");
        const auto stem = name.isEmpty() ? juce::String("Project") : name;
        bundle = directory.getNonexistentChildFile(stem + " Collected", "", false);
        stage.path = directory.getParentDirectory().getChildFile(".collect-" + juce::Uuid().toString());
        if (!stage.path.createDirectory()) return false;
        target = stage.path.getChildFile(stem + ".osampl");
    } else if (recovery) {
        target = recoveryProjectFile();
        if (target == juce::File() || !sdRoot().isDirectory() || !target.getParentDirectory().createDirectory())
            return false;
    } else {
        // Consume the confirmed overwrite even if storage is unavailable.
        const bool overwrite = projectOverwriteRequested.exchange(false);
        const juce::File directory = sdRoot().getChildFile("SamplOS/Projects");
        if (!directory.createDirectory()) return false;
        juce::String stem = projectNameDraft.trim().replaceCharacters("/\\", "__");
        if (stem.isEmpty()) stem = "NEW PROJECT";
        const auto destination = projectDirectory.isDirectory() ? projectDirectory : directory;
        if (!browserWithin(destination, sdRoot())) return false;
        target = overwrite ? projectOverwriteTarget : destination.getChildFile(stem + ".osampl");
        if (overwrite && !isWritableProjectFile(target)) return false;
        if (!overwrite && target.existsAsFile()) {
            int suffix = 2;
            while (target.existsAsFile() && suffix < 1000000)
                target = destination.getChildFile(stem + " " + juce::String(suffix++) + ".osampl");
            if (target.existsAsFile()) return false;
        }
    }
    const auto temp = target.getSiblingFile(target.getFileName() + ".tmp");
    if (recovery && temp.isSymbolicLink()) return false;
    // Saving must not replace the authoritative sequence kit with the transient
    // live pad bank. CHOP audition and screen transitions may temporarily leave
    // those pads empty or pointing at slices. Explicit pad edits already publish
    // their own sequence snapshots via captureSoundKitPad().
    const int savingSequence = activePattern.load(std::memory_order_relaxed);
    if (!sequenceKits[size_t(savingSequence)])
        captureSoundKit(savingSequence); // Initial migration only, never overwrite an existing kit.
    if (chopWorkspaceMode == 0) rememberManualChops();
    if (!recovery) reportProjectSaveProgress(20);
    std::ofstream out(temp.getFullPathName().toStdString(), std::ios::trunc);
    if (!out) return false;
    out << std::setprecision(std::numeric_limits<float>::max_digits10);
    const auto projectParent = target.getParentDirectory();
    const auto mediaFolder = projectParent.getChildFile("Media");
    const bool portable = collect || (!recovery && mediaFolder.isDirectory() && !mediaFolder.isSymbolicLink());
    bool mediaFailed = false;
    std::map<juce::File, juce::File> collectedSamples, collectedKeygroups;
    const auto copySample = [&](const juce::File& source) -> juce::File {
        if (const auto found = collectedSamples.find(source); found != collectedSamples.end()) return found->second;
        if (!source.existsAsFile()) return {};
        auto destination = mediaFolder.getChildFile("Samples");
        if (!destination.createDirectory()) return {};
        destination = destination.getChildFile(juce::String(int(collectedSamples.size() + 1)) + "-" + source.getFileName());
        if (!source.copyFileTo(destination) || source.getSize() != destination.getSize()) return {};
        collectedSamples.emplace(source, destination);
        return destination;
    };
    const auto relativeMedia = [&](const juce::File& file) {
        return "@PROJECT/" + file.getRelativePathFrom(projectParent).toStdString();
    };
    const ProjectMediaWriter mediaPath = [&](const std::string& path) {
        if (path.empty()) return path;
        const auto source = resolveProjectMedia(path, projectCurrentFile.getParentDirectory());
        if (collect) {
            const auto copy = copySample(source);
            if (copy != juce::File()) return relativeMedia(copy);
            mediaFailed = true;
            return path;
        }
        if (portable && source.isAChildOf(mediaFolder)) return relativeMedia(source);
        return serializeProjectMedia(path);
    };
    const auto keygroupPath = [&](const KeygroupProgram& keygroup) {
        if (!collect) return mediaPath(keygroup.program.getFullPathName().toStdString());
        if (const auto found = collectedKeygroups.find(keygroup.program); found != collectedKeygroups.end())
            return relativeMedia(found->second);
        const auto folder = mediaFolder.getChildFile("Keygroups").getChildFile(
            juce::String(int(collectedKeygroups.size() + 1)));
        const auto copy = folder.getChildFile(keygroup.program.getFileName());
        if (!writeCollectedKeygroup(keygroup, copy, copySample)) {
            mediaFailed = true;
            return std::string();
        }
        collectedKeygroups.emplace(keygroup.program, copy);
        return relativeMedia(copy);
    };
    const auto containsTape = [](const auto& effects) {
        return std::any_of(effects.begin(), effects.end(),
            [](const auto& effect) { return effect.load() == opensampl_fx::arrangerTapeEffect; });
    };
    const bool usesTape = containsTape(arrangerInputFxType) ||
        std::any_of(arrangerChannelFxType.begin(), arrangerChannelFxType.begin() + instrumentFxIndex, containsTape);
    const int savedProjectMeter = projectMeter.load();
    const int savedDuckColor = motherDuckyColor.load();
    const int savedDuckSource = motherDuckySource.load();
    const uint32_t savedDuckTracks = motherDuckyTrackTargets.load();
    const bool savesPadMono = std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) { return pad.mono; });
    });
    const auto midiSnapshot = std::atomic_load(&midiPlayback);
    const auto isAssignedChop = [&](int sequence, unsigned pad, const auto& sample) {
        const auto found = assignedChopSamples.find({sequence, pad});
        return sample && !sample->path.isEmpty() && found != assignedChopSamples.end() &&
            found->second.lock() == sample;
    };
    const bool savesAssignedChops = std::any_of(assignedChopSamples.begin(), assignedChopSamples.end(),
        [&](const auto& entry) {
            const auto [sequence, pad] = entry.first;
            const auto& kit = sequenceKits[size_t(sequence)];
            return kit && !(*kit)[pad].keygroup && isAssignedChop(sequence, pad, (*kit)[pad].sample);
        });
    const auto manualChopsForPad = [&](int sequence, unsigned pad, const PadAssignment& assignment)
        -> const SavedManualChops* {
        const auto found = savedManualChops.find({sequence, pad});
        if (!assignment.sample || assignment.sample->path.isEmpty() || assignment.keygroup ||
            found == savedManualChops.end() || found->second.sample.lock() != assignment.sample)
            return nullptr;
        return &found->second;
    };
    const bool savesTripletGrid = recordGridTicks.load() < 0 || lastRecordGridTicks < 0;
    const int savedPitchScale = levelsPitchScale.load();
    const bool savesPitchScale = savedPitchScale != selectableLevelScales.front();
    std::array<int, arrangerTrackCount> savedMidiRoutes {};
    for (size_t track = 0; track < savedMidiRoutes.size(); ++track)
        savedMidiRoutes[track] = arrangerTrackMidi[track].load();
    std::array<std::pair<int, int>, arrangerTrackCount> savedMidiInput {};
    for (size_t track = 0; track < savedMidiInput.size(); ++track)
        savedMidiInput[track] = {arrangerTrackMidiInput[track].load(), arrangerTrackMidiSource[track].load()};
    const bool savesTrackMidiInput = std::any_of(savedMidiInput.begin(), savedMidiInput.end(),
        [](const auto& route) { return route.first != 0 || route.second != 0; });
    const bool savesTrackMidi = savesTrackMidiInput || std::any_of(savedMidiRoutes.begin(), savedMidiRoutes.end(),
        [](int route) { return route != 0; });
    const bool savesManualTuning = savesTripletGrid || savesPitchScale || savesTrackMidi || std::any_of(savedManualChops.begin(), savedManualChops.end(),
        [&](const auto& entry) {
            const auto [sequence, pad] = entry.first;
            const auto& kit = sequenceKits[size_t(sequence)];
            const auto* workspace = kit ? manualChopsForPad(sequence, pad, (*kit)[pad]) : nullptr;
            return workspace && std::any_of(workspace->markers.tunings.begin(),
                workspace->markers.tunings.begin() + workspace->markers.count,
                [](const auto& tune) { return tune.has_value(); });
        });
    const bool savesLfoTiming = portable || savesManualTuning || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) {
            return pad.modDivision || pad.modFree || pad.modTarget == opensampl_sample_lfo::Cutoff;
        });
    });
    const bool savesSampleLfo = savesLfoTiming || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) {
            return pad.modShape || pad.modTarget;
        });
    });
    const bool savesManualChops = savesSampleLfo || std::any_of(savedManualChops.begin(), savedManualChops.end(),
        [&](const auto& entry) {
            const auto [sequence, pad] = entry.first;
            const auto& kit = sequenceKits[size_t(sequence)];
            return kit && manualChopsForPad(sequence, pad, (*kit)[pad]);
        });
    const bool savesKeygroups = savesManualChops || savesAssignedChops || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) { return bool(pad.keygroup); });
    });
    const bool savesKeygroupEnvelopeEdits = savesManualChops || savesAssignedChops || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) {
            return pad.keygroup && pad.keygroupEnvelopeEdits;
        });
    });
    const bool savesPortamento = savesKeygroups || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) { return pad.portamentoMs > 0; });
    });
    const bool savesLayers = savesPortamento || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) { return bool(pad.layers); });
    });
    const bool savesPadColours = savesLayers || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) {
            return pad.padColour != 0;
        });
    });
    const bool savesChopNotes = savesPadColours || std::any_of(midiSnapshot->notes.begin(), midiSnapshot->notes.end(),
        [](const auto& note) { return note.chop.active(); });
    const bool savesExternalInstrument = std::any_of(sequenceInstruments.begin(), sequenceInstruments.end(), [](const auto& entry) {
        const auto instrument = std::atomic_load(&entry);
        return instrument && instrument->externalUid != 0;
    });
    const bool savesInstrumentMixer = savesChopNotes || savesExternalInstrument || std::any_of(sequenceInstruments.begin(), sequenceInstruments.end(), [](const auto& entry) {
        const auto instrument = std::atomic_load(&entry);
        return instrument && std::any_of(instrument->mixerInserts.begin(), instrument->mixerInserts.end(),
            [](const auto& fx) { return fx.type != 0; });
    });
    const bool savesGridV54 = savesChopNotes || savesInstrumentMixer || recordGridTicks.load() == 2 || lastRecordGridTicks == 2 ||
        std::any_of(midiSnapshot->notes.begin(), midiSnapshot->notes.end(),
        [](const auto& note) { return note.pan != 0; });
    const bool savesDuckyRouting = savesGridV54 || savesPadMono || savedDuckSource >= duckTrackSourceBase || savedDuckTracks != 0;
    const bool savesFlexible = std::any_of(playlistTrackTypes.begin(), playlistTrackTypes.end(),
        [](const auto& type) { return type.load() == flexibleTrack; }) ||
        std::any_of(insertAutomationClips.begin(), insertAutomationClips.end(),
        [](const auto& clip) { return clip.slot == mixerAutomationSlot; });
    const bool savesClassicSong = savesDuckyRouting || savesFlexible || savedDuckColor || !classicSong.empty();
    const bool savesPadPerformance = savesClassicSong || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) {
            return pad.fadeIn > 0.f || pad.fadeOut > 0.f || pad.muteTargets[0] || pad.muteTargets[1] ||
                pad.articulation || pad.articulationRate != 3 || pad.articulationHits != 3;
        });
    });
    const bool savesMotherDucky = savesPadPerformance || motherDuckySource.load() >= 0 || motherDuckyTargets[0].load() ||
        motherDuckyTargets[1].load() || !motherDuckyEnabled.load() || motherDuckyDepth.load() != 80 ||
        motherDuckyAttack.load() != 8 || motherDuckyRelease.load() != 45;
    const bool savesSampleEditV46 = savesMotherDucky || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) { return pad.eq6 || pad.stretchValues != defaultStretchValues; });
    });
    const bool savesPadLinks = savesSampleEditV46 || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) { return pad.linkedPad >= 0; });
    });
    const bool savesExtendedInserts = savesPadLinks || hasExtendedArrangerInserts() ||
        std::any_of(sequenceInsertKits.begin(), sequenceInsertKits.end(), [](const auto& kit) {
            return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) {
                return std::any_of(pad.begin() + 4, pad.end(), [](const auto& fx) { return fx.type != 0; });
            });
        });
    const bool savesDrumIcons = savesExtendedInserts || savedProjectMeter != 0 || std::any_of(sequenceKits.begin(), sequenceKits.end(), [](const auto& kit) {
        return kit && std::any_of(kit->begin(), kit->end(), [](const auto& pad) { return pad.drumIcon != 0; });
    });
    const bool savesRouting = hasSavedRouting() || savesDrumIcons;
    if (savesTrackMidiInput) out << "OPENSAMPL 73\n";
    else if (savesTrackMidi) out << "OPENSAMPL 72\n";
    else if (savesPitchScale) out << "OPENSAMPL 71\n";
    else if (savesTripletGrid) out << "OPENSAMPL 70\n";
    else if (savesManualTuning) out << "OPENSAMPL 69\n";
    else if (portable) out << "OPENSAMPL 68\n";
    else if (savesLfoTiming) out << "OPENSAMPL 67\n";
    else if (savesSampleLfo) out << "OPENSAMPL 66\n";
    else if (savesManualChops) out << "OPENSAMPL 65\n";
    else if (savesAssignedChops) out << "OPENSAMPL 64\n";
    else if (savesKeygroupEnvelopeEdits) out << "OPENSAMPL 63\n";
    else if (savesKeygroups) out << "OPENSAMPL 62\n";
    else if (savesPortamento) out << "OPENSAMPL 61\n";
    else if (savesLayers) out << "OPENSAMPL 60\n";
    else if (savesPadColours) out << "OPENSAMPL 59\n";
    else if (savesChopNotes) out << "OPENSAMPL 58\n";
    else if (savesExternalInstrument) out << "OPENSAMPL 57\n";
    else if (savesInstrumentMixer) out << "OPENSAMPL 56\n";
    else if (savesGridV54) out << "OPENSAMPL 54\n";
    else if (savesPadMono) out << "OPENSAMPL 53\n";
    else if (savesDuckyRouting) out << "OPENSAMPL 52\n";
    else if (savesFlexible) out << "OPENSAMPL 51\n";
    else if (savedDuckColor) out << "OPENSAMPL 50\n";
    else if (savesClassicSong) out << "OPENSAMPL 49\n";
    else if (savesPadPerformance) out << "OPENSAMPL 48\n";
    else if (savesMotherDucky) out << "OPENSAMPL 47\n";
    else if (savesSampleEditV46) out << "OPENSAMPL 46\n";
    else if (savesPadLinks) out << "OPENSAMPL 45\n";
    else if (savesExtendedInserts) out << "OPENSAMPL 44\n";
    else if (savedProjectMeter) out << "OPENSAMPL 43\n";
    else if (savesDrumIcons) out << "OPENSAMPL 42\n";
    else if (savesRouting) out << "OPENSAMPL 41\n";
    else if (usesTape) out << "OPENSAMPL 40\n";
    else out << "OPENSAMPL 39\n";
    out << tempoText(bpm.load()).toStdString() << ' ' << activePattern.load() << ' ' << activeBank.load() << '\n';
    for (int i=0;i<128;++i) out << sequenceBars[size_t(i)].load() << (i==127 ? '\n' : ' ');
    for (int i=0;i<128;++i) out << int(sequenceCreated[size_t(i)].load()) << (i==127 ? '\n' : ' ');
    for (int pad = 0; pad < 128; ++pad) {
        const auto& slot = (*sequenceKits[size_t(savingSequence)])[size_t(pad)];
        out << slot.start << ' ' << slot.end << ' ' << slot.gain << ' '
            << slot.pan << ' ' << slot.gated << ' ' << slot.muted << ' ' << slot.pitch
            << ' ' << slot.reverse << ' ' << slot.loop;
        const auto sample = slot.sample;
        auto regions = slot.chopPositions;
        int regionCount = savedChopRegionCount(regions);
        if (!regionCount) {
            regionCount = std::clamp(slot.chopCount, 2, 16);
            for (int i = 0; i <= 16; ++i)
                regions[size_t(i)] = float(std::min(i, regionCount)) / float(regionCount);
        }
        out << ' ' << std::quoted(sample && !slot.keygroup ? mediaPath(sample->path.toStdString()) : std::string{})
            // The legacy row accepts at most three seconds. The sequence
            // kit below carries the full envelope for either sample type.
            << ' ' << std::clamp(slot.attack, .001f, 3.f) << ' ' << std::clamp(slot.decay, .001f, 3.f)
            << ' ' << slot.sustain << ' ' << std::clamp(slot.release, .001f, 3.f)
            << ' ' << slot.eqLow << ' ' << slot.eqMid << ' ' << slot.eqHigh
            << ' ' << slot.modRate << ' ' << slot.modDepth << ' ' << slot.stretch
            << ' ' << regionCount << ' ' << slot.zoom << ' ' << slot.fineTune
            << ' ' << std::clamp(slot.chopMarker, 0, regionCount - 1);
        for (float position : regions) out << ' ' << position;
        out << '\n';
    }
    for (int pattern = 0; pattern < 128; ++pattern)
        for (int pad = 0; pad < 128; ++pad) {
            for (int step = 0; step < 16; ++step)
                out << unsigned(patterns[size_t(pattern)][size_t(pad)][size_t(step)].load()) << (step == 15 ? '\n' : ' ');
        }
    out << songMode.load() << ' ' << songLength.load() << ' ' << drive.load() << ' ' << cutoff.load() << '\n';
    for (int i = 0; i < 16; ++i) out << unsigned(song[size_t(i)].load()) << (i == 15 ? '\n' : ' ');
    {
        std::lock_guard<std::mutex> lock(editMutex);
        out << "MIDI " << midiEditor.notes.size() << ' ' << midiEditor.quantizeTicks
            << ' ' << midiEditor.key << ' ' << int(midiEditor.scale) << ' ' << int(recordQuantizeEnabled.load()) << '\n';
        for (const auto& n : midiEditor.notes) {
            out << n.lane << ' ' << n.pitch << ' ' << n.start << ' ' << n.length << ' ' << n.velocity
                << ' ' << n.pattern << ' ' << n.fine << ' ' << n.durationMicro;
            if (savesGridV54) out << ' ' << n.pan;
            if (savesChopNotes)
                out << ' ' << n.chop.start << ' ' << n.chop.end << ' ' << n.chop.semitones << ' ' << int(n.chop.reverse);
            out << '\n';
        }
    }
    out << "PLAYLIST_MODE " << int(playlistMode.load()) << '\n';
    auto persistedPlaylist = playlist;
    for (const auto& clip : playlist.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Audio) continue;
        auto persisted = clip;
        persisted.source = mediaPath(clip.source);
        if (!persistedPlaylist.update(clip.id, persisted)) return false;
    }
    if (!persistedPlaylist.save(out)) return false;
    out << "ARRANGER_LOOP " << int(arrangerLoopEnabled.load()) << ' ' << arrangerLoopBars.load() << ' ' << arrangerLoopStartBar.load() << '\n';
    out << "TRACK_TYPES";
    for (const auto& type : playlistTrackTypes) out << ' ' << type.load();
    out << '\n' << "TRACK_COLORS_V30";
    for (const auto& color : playlistTrackColors) out << ' ' << color.load();
    out << '\n' << "ARRANGER_MIXER_V21\n";
    for (size_t i=0;i<playlistTrackTypes.size();++i)
        out << arrangerGain[i].load() << ' ' << arrangerPan[i].load() << ' '
            << int(arrangerMuted[i].load()) << ' ' << int(arrangerSolo[i].load()) << '\n';
    out << "INPUT_FX_V22 " << arrangerInputGain.load() << ' ' << arrangerInputPan.load() << ' '
        << int(arrangerInputMonitor.load()) << ' ' << int(arrangerInputMute.load()) << ' '
        << arrangerMasterGain.load() << '\n';
    for (size_t fx=0; fx<trackSlotCount; ++fx)
        out << arrangerInputFxType[fx].load() << ' ' << arrangerInputFxAmount[fx].load() << ' '
            << arrangerInputFxMix[fx].load() << ' ' << int(arrangerInputFxBypass[fx].load()) << '\n';
    out << "INPUT_RECORD_V23 " << int(arrangerRecordWet.load()) << '\n';
    out << "ARRANGER_INSERTS_V24\n";
    for (size_t ch=0;ch<33;++ch) for (size_t fx=0;fx<trackSlotCount;++fx)
        out << arrangerChannelFxType[ch][fx].load() << ' ' << arrangerChannelFxAmount[ch][fx].load()
            << ' ' << arrangerChannelFxMix[ch][fx].load() << ' ' << int(arrangerChannelFxBypass[ch][fx].load()) << '\n';
    // Version 25: persist the five compressor-specific controls for all
    // arranger tracks, master, and input. Values are normalized [0,1].
    out << "ARRANGER_COMPRESSOR_V25\n";
    for (size_t ch = 0; ch < routing::legacyFxChannels; ++ch)
        for (size_t fx = 0; fx < opensampl_input_fx::trackSlots; ++fx) {
            for (const auto& parameter : arrangerCompressorParams[ch][fx]) out << parameter.load() << ' ';
            out << '\n';
        }
    out << "ARRANGER_TIME_FX_V26\n";
    for (size_t ch = 0; ch < routing::legacyFxChannels; ++ch)
        for (size_t fx = 0; fx < opensampl_input_fx::trackSlots; ++fx) {
            for (const auto& parameter : arrangerTimeFxParams[ch][fx]) out << parameter.load() << ' ';
            out << '\n';
        }
    out << "ARRANGER_EQ6_V27\n";
    for (size_t ch = 0; ch < routing::legacyFxChannels; ++ch) for (size_t fx = 0; fx < opensampl_input_fx::trackSlots; ++fx) {
        for (const auto& param : arrangerEq6Params[ch][fx]) out << param.load() << ' ';
        out << '\n';
    }
    out << "INPUT_INSERTS_V31\n";
    for (size_t fx = opensampl_input_fx::trackSlots; fx < arrangerInputFxType.size(); ++fx) {
        out << arrangerInputFxType[fx].load() << ' ' << arrangerInputFxAmount[fx].load() << ' '
            << arrangerInputFxMix[fx].load() << ' ' << int(arrangerInputFxBypass[fx].load());
        const auto append = [&](const auto& values) {
            for (const auto& value : values) out << ' ' << value.load();
        };
        append(arrangerCompressorParams[33][fx]);
        append(arrangerTimeFxParams[33][fx]);
        append(arrangerEq6Params[33][fx]);
        append(arrangerPitchParams[33][fx]);
        out << '\n';
    }
    out << "ARRANGER_ADVANCED_FX_V32\n";
    for (size_t ch = 0; ch < routing::legacyFxChannels; ++ch) {
        for (int fx = 0; fx < legacyArrangerSlotCount(ch == 33); ++fx) {
            for (const auto& value : arrangerAdvancedParams[ch][size_t(fx)]) out << value.load() << ' ';
            out << '\n';
        }
    }
    // Version 18: full mixer insert state, including per-slot EQ6 and presets.
    out << "INSERTS_V18\n";
    for (size_t pad=0; pad<128; ++pad) for (size_t fx=0; fx<4; ++fx) {
        out << int(insertEnabled[pad][fx].load()) << ' ' << insertType[pad][fx].load() << ' '
            << insertAmount[pad][fx].load() << ' ' << insertMix[pad][fx].load() << ' '
            << insertPresetIndex[pad][fx].load();
        for (const auto& v : insertExtra[pad][fx]) out << ' ' << v.load();
        for (const auto& v : eq6Params[pad][fx]) out << ' ' << v.load();
        out << '\n';
    }
    // Sequence-specific kits are appended after the legacy sections.
    out << "SEQUENCE_KITS_V28\n";
    for (size_t seq=0;seq<sequenceKits.size();++seq) {
        const auto* kit=sequenceKits[seq].get();
        out << int(kit != nullptr) << '\n';
        if (!kit) continue;
        for (const auto& pad : *kit) {
            out << std::quoted(pad.sample && !pad.keygroup ? mediaPath(pad.sample->path.toStdString()) : std::string{})
                << ' ' << pad.start << ' ' << pad.end << ' ' << pad.gain << ' ' << pad.pan
                << ' ' << pad.attack << ' ' << pad.decay << ' ' << pad.sustain << ' ' << pad.release
                << ' ' << pad.eqLow << ' ' << pad.eqMid << ' ' << pad.eqHigh
                << ' ' << pad.modRate << ' ' << pad.modDepth << ' ' << pad.zoom
                << ' ' << pad.fineTune << ' ' << pad.stretch << ' ' << pad.pitch
                << ' ' << pad.chopCount << ' ' << pad.chopMarker
                << ' ' << int(pad.gated) << ' ' << int(pad.muted)
                << ' ' << int(pad.reverse) << ' ' << int(pad.loop);
            for (float pos : pad.chopPositions) out << ' ' << pos;
            out << ' ' << pad.muteGroup;
            if (savesDrumIcons) out << ' ' << pad.drumIcon;
            if (savesPadLinks) out << ' ' << pad.linkedPad;
            if (savesSampleEditV46) {
                out << ' ' << bool(pad.eq6);
                if (pad.eq6) for (float value : pad.eq6->parameters) out << ' ' << value;
                for (int value : pad.stretchValues) out << ' ' << value;
            }
            if (savesPadPerformance)
                out << ' ' << pad.fadeIn << ' ' << pad.fadeOut << ' ' << pad.muteTargets[0] << ' '
                    << pad.muteTargets[1] << ' ' << pad.articulation << ' ' << pad.articulationRate << ' ' << pad.articulationHits;
            if (savesGridV54 || savesPadMono) out << ' ' << int(pad.mono);
            if (savesPadColours) out << ' ' << pad.padColour;
            if (savesLayers) writePadLayers(out, pad.layers.get(), mediaPath);
            if (savesPortamento) out << ' ' << pad.portamentoMs;
            if (savesKeygroups) out << ' ' << std::quoted(pad.keygroup ?
                keygroupPath(*pad.keygroup) : std::string{});
            if (savesKeygroupEnvelopeEdits) out << ' ' << (pad.keygroup ? pad.keygroupEnvelopeEdits : 0u);
            if (savesAssignedChops || savesManualChops)
                out << ' ' << int(!pad.keygroup && isAssignedChop(int(seq), unsigned(&pad - kit->data()), pad.sample));
            if (savesManualChops) {
                const auto* workspace = manualChopsForPad(int(seq), unsigned(&pad - kit->data()), pad);
                out << ' ' << (workspace ? workspace->markers.count : -1);
                if (workspace) {
                    out << ' ' << workspace->sourceStart << ' ' << workspace->sourceEnd;
                    for (int i = 0; i < workspace->markers.count; ++i) {
                        const auto index = size_t(i);
                        out << ' ' << workspace->markers.starts[index] << ' ' << workspace->markers.ends[index];
                        if (savesManualTuning) {
                            const auto& tune = workspace->markers.tunings[index];
                            out << ' ' << int(tune.has_value());
                            if (tune) out << ' ' << tune->pitch << ' ' << tune->fine << ' ' << int(tune->reverse);
                        }
                    }
                }
            }
            if (savesSampleLfo) out << ' ' << pad.modShape << ' ' << pad.modTarget;
            if (savesLfoTiming) out << ' ' << pad.modDivision << ' ' << int(pad.modFree);
            out << '\n';
        }
    }
    out << "SEQUENCE_INSERT_KITS_V29\n";
    for (const auto& kit : sequenceInsertKits) {
        out << int(kit != nullptr) << '\n';
        if (!kit) continue;
        for (const auto& pad : *kit) for (size_t slot = 0; slot < 4; ++slot) {
            const auto& fx = pad[slot];
            out << int(fx.enabled) << ' ' << fx.type << ' ' << fx.amount << ' '
                << fx.mix << ' ' << fx.preset;
            for (float v : fx.extra) out << ' ' << v;
            for (float v : fx.eq) out << ' ' << v;
            out << '\n';
        }
    }
    out << "SEQUENCE_INSTRUMENTS_V33\n";
    for (const auto& entry : sequenceInstruments) {
        const auto instrument = std::atomic_load(&entry);
        out << (instrument ? int(instrument->type) : 0);
        if (instrument) {
            out << ' ' << instrument->presetIndex;
            if (instrument->externalUid) out << ' ' << instrument->externalUid;
            for (float control : instrument->controls) out << ' ' << control;
            if (savesInstrumentMixer) for (const auto& fx : instrument->mixerInserts) {
                out << ' ' << fx.type << ' ' << fx.amount << ' ' << fx.mix << ' ' << fx.bypass;
                const auto write = [&](const auto& values) { for (float value : values) out << ' ' << value; };
                write(fx.compressor);
                write(fx.eq);
                write(fx.time);
                write(fx.pitch);
                write(fx.advanced);
            }
        }
        out << '\n';
    }
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        out << "LYRICS_V1 " << std::quoted(lyricsEditor.text) << '\n';
    }
    out << "SWING_V1 " << swingPercent.load() << '\n';
    const int requestedInput = arrangerInputSourceRequest.load();
    out << "PERFORMANCE_V1 " << int(metronomeEnabled.load()) << ' ' << int(countInEnabled.load())
        << ' ' << int(fullLevelEnabled.load()) << ' ' << noteRepeatDivision.load() << ' '
        << (requestedInput >= 0 ? requestedInput : int(arrangerInputSource.load())) << '\n';
    const int savedGenre = progressionGenre.load();
    const auto& savedProgression = selectedProgression(savedGenre, progressionIndex.load());
    out << "LEVELS_V2 " << levelsMode.load() << ' ' << levelsSourcePad.load() << ' '
        << levelsRoot.load() << ' ' << int(levelsMinor.load()) << ' ' << levelsScale.load() << ' '
        << levelsOctave.load() << ' ' << savedGenre << ' ' << savedProgression.id << ' '
        << int(progressionStrumDown.load()) << ' ' << progressionStrum.load() << '\n';
    if (savesPitchScale || savesTrackMidi) out << "LEVELS_PITCH_SCALE " << savedPitchScale << '\n';
    if (savesTrackMidi) {
        out << "TRACK_MIDI_V1";
        for (const int route : savedMidiRoutes) out << ' ' << route;
        out << '\n';
    }
    if (savesTrackMidiInput) {
        out << "TRACK_MIDI_INPUT_V1";
        for (const auto& [route, source] : savedMidiInput) out << ' ' << route << ' ' << source;
        out << '\n';
    }
    out << "PAD_SOLO_V1";
    for (const auto& padSolo : solo) out << ' ' << int(padSolo.load());
    out << '\n';
    out << "SEQUENCE_TIMING_V1\n";
    for (size_t i = 0; i < sequenceTempo.size(); ++i)
        out << tempoText(sequenceTempo[i].load()).toStdString() << ' ' << sequenceMeter[i].load() << '\n';
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        out << "ARRANGER_MARKERS_V1 " << arrangerMarkers.size() << '\n';
        for (const auto& [bar, name] : arrangerMarkers) out << bar << ' ' << std::quoted(name) << '\n';
    }
    {
        std::lock_guard<std::mutex> lock(editMutex);
        out << "TC_DIVISION_V1 " << lastRecordGridTicks << '\n';
    }
    if (savesRouting) saveArrangerRouting(out);
    if (savedProjectMeter || savesExtendedInserts) out << "PROJECT_METER_V1 " << savedProjectMeter << '\n';
    if (savesExtendedInserts) {
        saveExtendedArrangerInserts(out);
        out << "EXTENDED_PAD_INSERTS_V1\n";
        for (size_t sequence = 0; sequence < sequenceInsertKits.size(); ++sequence) {
            const auto& kit = sequenceInsertKits[sequence];
            if (!kit) continue;
            for (size_t pad = 0; pad < kit->size(); ++pad) for (int slot = 4; slot < padInsertSlots; ++slot) {
                const auto& fx = (*kit)[pad][size_t(slot)];
                if (!fx.type) continue;
                out << sequence << ' ' << pad << ' ' << slot << ' ' << int(fx.enabled) << ' '
                    << fx.type << ' ' << fx.amount << ' ' << fx.mix << ' ' << fx.preset;
                for (float value : fx.extra) out << ' ' << value;
                for (float value : fx.eq) out << ' ' << value;
                out << '\n';
            }
        }
        out << "END_EXTENDED_PAD_INSERTS\n";
    }
    if (savesMotherDucky)
        out << "MOTHER_DUCKY_V1 " << (savedDuckSource < duckTrackSourceBase ? savedDuckSource : -1) << ' ' << int(motherDuckyEnabled.load()) << ' '
            << motherDuckyDepth.load() << ' ' << motherDuckyAttack.load() << ' ' << motherDuckyRelease.load()
            << ' ' << motherDuckyTargets[0].load() << ' ' << motherDuckyTargets[1].load() << '\n';
    if (savesClassicSong) {
        out << "CLASSIC_SONG_V1 " << classicSong.size() << '\n';
        for (const auto& entry : classicSong)
            out << entry.sequence << ' ' << entry.firstBar << ' ' << entry.lastBar << ' ' << entry.repeats << '\n';
    }
    if (savesDuckyRouting || savesFlexible || savedDuckColor) out << "MOTHER_DUCKY_COLOR_V1 " << savedDuckColor << '\n';
    if (savesDuckyRouting)
        out << "MOTHER_DUCKY_TRACKS_V1 " << (savedDuckSource >= duckTrackSourceBase ? savedDuckSource - duckTrackSourceBase : -1)
            << ' ' << savedDuckTracks << '\n';
    // Optional versioned extension: old v30 projects remain readable.
    out << "INSERT_AUTOMATION_V1 " << insertAutomationPoints.size() << '\n';
    for (const auto& point : insertAutomationPoints)
        out << point.tick << ' ' << unsigned(point.channel) << ' ' << unsigned(point.slot)
            << ' ' << unsigned(point.parameter) << ' ' << point.value << '\n';
    out << "INSERT_AUTOMATION_CLIPS_V1 " << insertAutomationClips.size() << '\n';
    for (const auto& c : insertAutomationClips)
        out << c.id << ' ' << c.start << ' ' << c.end << ' ' << unsigned(c.channel)
            << ' ' << unsigned(c.slot) << ' ' << unsigned(c.parameter) << '\n';
    out << "FLEXER_PERFORMANCE_V1 " << flexerEvents.size() << '\n';
    for (const auto& event : flexerEvents)
        out << event.tick << ' ' << event.pad << ' ' << event.amount << '\n';
    out << "FLEXER_TAKES_V1 " << flexerTakes.size() << '\n';
    for (const auto& take : flexerTakes)
        out << take.start << ' ' << take.end << '\n';
    out << "FLEXER_PATTERNS_V1 " << opensampl_flexer::PatternBank::size << '\n';
    for (size_t i = 0; i < opensampl_flexer::PatternBank::size; ++i) {
        const auto pattern = opensampl_flexer::flexerPatterns.snapshot(i);
        out << (pattern.populated ? 1 : 0) << ' ' << pattern.fader;
        for (float point : pattern.platter) out << ' ' << point;
        out << '\n';
    }
    if (flexerBypassed.load()) out << "FLEXER_BYPASS_V1 1\n";
    const auto scratch = flexerSampleMode.load() ? std::atomic_load(&flexerScratchSample) : nullptr;
    out << "FLEXER_SETTINGS_V1 " << int(flexerQuantize.load()) << ' '
        << (scratch ? flexerScratchSourcePad : -1) << ' ' << flexerWet.load() << ' '
        << std::quoted(scratch ? mediaPath(scratch->path.toStdString()) : std::string{}) << '\n';
    const float flexerMix = arrangerFlexerMix.load();
    if (flexerMix != 1.f) out << "FLEXER_MIX_V1 " << flexerMix << '\n';
    // Sparse extension. Existing effect IDs and unrelated project rows stay intact.
    std::vector<std::pair<size_t, std::array<float, 4>>> pitchSettings;
    for (size_t ch = 0; ch < routing::legacyFxChannels; ++ch)
        for (size_t fx = 0; fx < opensampl_input_fx::trackSlots; ++fx) {
            std::array<float, 4> values {};
            for (size_t param = 0; param < values.size(); ++param)
                values[param] = arrangerPitchParams[ch][fx][param].load();
            if (values != opensampl_pitch::defaultControls)
                pitchSettings.emplace_back(ch * 4 + fx, values);
        }
    if (!pitchSettings.empty()) {
        out << "ARRANGER_PITCH_V1 " << pitchSettings.size() << '\n';
        for (const auto& [id, values] : pitchSettings) {
            out << id;
            for (const auto value : values) out << ' ' << value;
            out << '\n';
        }
    }
    if (!externalKnobFx.writePerformanceState(out)) return false;
    if (std::any_of(arrangerFolderGroups.begin(), arrangerFolderGroups.end(), [](const auto& group) { return group.load() != 0; })) {
        out << "TRACK_FOLDERS_V1";
        for (const auto& group : arrangerFolderGroups) out << ' ' << group.load();
        for (const auto& collapsed : arrangerFolderCollapsed) out << ' ' << int(collapsed.load());
        out << '\n';
    }
    {
        namespace kfx = opensampl_knob_fx;
        std::array<kfx::Setting, kfx::knobCount> settings {};
        std::array<kfx::ExternalFx::InsertParameters, kfx::knobCount> parameters {};
        for (size_t i = 0; i < settings.size(); ++i) {
            settings[i] = kfx::Setting::unpack(knobFxSettings[i].load());
            parameters[i] = knobFxParameters[i].read(settings[i].effect);
        }
        if (std::any_of(parameters.begin(), parameters.end(), [](const auto& p) { return p.edited; })) {
            out << "KNOB_FX_PARAMETERS_V1\n";
            for (size_t i = 0; i < settings.size(); ++i) {
                out << (parameters[i].edited ? settings[i].effect : int64_t(kfx::Off));
                if (parameters[i].edited)
                    for (const auto value : parameters[i].values) out << ' ' << value;
                out << '\n';
            }
        }
        const auto takes = std::atomic_load(&knobFxPlayback);
        if (!takes->empty() || std::any_of(settings.begin(), settings.end(), [](const auto setting) {
            return setting.packed() != kfx::Setting{}.packed();
        })) kfx::write(out, settings, *takes);
    }
    out.close();
    if (collect) {
        if (mediaFailed || !out.good() || !temp.replaceFileIn(target) || bundle.exists() ||
            std::rename(projectParent.getFullPathName().toRawUTF8(), bundle.getFullPathName().toRawUTF8()) != 0)
            return false;
        collectedProjectFolder = bundle;
        return true;
    }
    if (recovery) {
        return out.good() && opensampl_project_recovery::replaceSnapshot(
            temp.getFullPathName().toRawUTF8(), target.getFullPathName().toRawUTF8(),
            target.getParentDirectory().getFullPathName().toRawUTF8());
    }
    reportProjectSaveProgress(55);
    const bool ok = out.good() && temp.replaceFileIn(target);
    if (ok) {
        projectCurrentFile = target;
        markProjectClean();
        clearProjectRecovery();
        reportProjectSaveProgress(60);
        // The project is durable even if WAV rendering fails; surface a separate error.
        projectPreviewRenderFailed.store(false);
        if (playlist.clips().empty()) {
            if (!renderProjectPreview(target)) projectPreviewRenderFailed.store(true);
        } else {
            // Capture the same Arranger mix as the master over the next audio callbacks.
            playing.store(false, std::memory_order_release);
            recording.store(false, std::memory_order_release);
            mixExportTrack.store(-1, std::memory_order_relaxed);
            mixExportCancel.store(false, std::memory_order_relaxed);
            mixExportPreview.store(true, std::memory_order_relaxed);
            mixExportRequested.store(true, std::memory_order_release);
        }
    }
    return ok;
}
