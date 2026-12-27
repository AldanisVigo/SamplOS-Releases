// SPDX-License-Identifier: AGPL-3.0-only
#include "opensampl/opensampl_app.h"
#include "opensampl/harmony_progressions.h"
#include "opensampl/project_format.h"
#include "opensampl/sample_browser_files.h"
#include "opensampl/flexer_patterns.h"
#include "opensampl/pad_colours.h"
#include "opensampl/sequencer_row_labels.h"
#include <fstream>
#include <iomanip>

namespace routing = opensampl_routing;
using opensampl_browser::browserWithin;
using opensampl_project::legacyArrangerSlotCount;
using opensampl_project::savedChopRegionCount;
using opensampl_scales::selectableLevelScales;
using opensampl_scales::levelScaleCount;
using opensampl::padColours;
namespace harmony = opensampl_harmony;
using harmony::harmonyGenreCount;
using harmony::progressionIndexForId;
using opensampl_project::inputSlotCount;
using opensampl_project::trackSlotCount;

namespace {
constexpr int legacyProgressionCount = 192;
}

bool OpenSamplApp::loadProjectFile(const juce::File& projectFile) {
    const auto projectMediaDirectory = projectFile.getParentDirectory();
    auto progress = [this](int percent, const juce::String& stage) {
        std::atomic_store(&projectLoadStage, std::make_shared<const juce::String>(stage));
        projectLoadPercent.store(percent, std::memory_order_release);
        projectOpenTrace("STAGE " + juce::String(percent) + "% " + stage);
    };
    progress(5, "Reading project header");
    std::atomic_store(&projectLoadFailure, std::make_shared<const juce::String>("Invalid or unsupported project data"));
    if (projectFile.isSymbolicLink() || !browserWithin(projectFile, sdRoot())) return false;
    std::ifstream in(projectFile.getFullPathName().toStdString());
    std::string magic;
    int version = 0, chosen = 0, loadedBank = 0;
    float tempo = 0.f;
    if (!(in >> magic >> version >> tempo >> chosen >> loadedBank) ||
        magic != "OPENSAMPL" || version < 7 || version > 73 || !std::isfinite(tempo) || tempo < 30 || tempo > 300 ||
        chosen < 0 || chosen >= (version >= 20 ? 128 : 8) || loadedBank < 0 || loadedBank >= 8) return false;

    progress(12, "Validating project data");
    std::array<int,128> loadedBars {};
    loadedBars.fill(1);
    if (version >= 14) for (int i=0;i<(version >= 20 ? 128 : 8);++i) { int& bars = loadedBars[size_t(i)];
        if (!(in >> bars) || bars < 1 || bars > 256) return false; }

    std::array<int,128> loadedCreated {};
    loadedCreated[size_t(chosen)] = 1;
    if (version >= 19) for (int i=0;i<(version >= 20 ? 128 : 8);++i) { int& created = loadedCreated[size_t(i)];
        if (!(in >> created) || (created != 0 && created != 1)) return false; }

    struct Row {
        float start = 0, end = 1, gain = 1, pan = 0;
        int gated = 0, muted = 0, pitch = 0, reverse = 0, loop = 0;
        std::string path;
        float attack=.005f, decay=.12f, sustain=.8f, release=.12f;
        float eqLow=0, eqMid=0, eqHigh=0, modRate=2, modDepth=0, stretch=1, zoom=1, fineTune=0;
        int chopCount=16, chopMarker=1;
        std::array<float,17> chopPositions {};
    };
    std::array<Row,128> rows {};
    std::array<std::array<std::array<uint8_t,16>,128>,128> loaded {};
    for (auto& row : rows) {
        if (!(in >> row.start >> row.end >> row.gain >> row.pan >> row.gated >> row.muted
                 >> row.pitch >> row.reverse >> row.loop >> std::quoted(row.path))) return false;
        if (version >= 8 && !(in >> row.attack >> row.decay >> row.sustain >> row.release
            >> row.eqLow >> row.eqMid >> row.eqHigh >> row.modRate >> row.modDepth >> row.stretch)) return false;
        if (version >= 9 && !(in >> row.chopCount >> row.zoom >> row.fineTune)) return false;
        if(version >= 10) {
            if(!(in >> row.chopMarker)) return false;
            for(float& pos : row.chopPositions) if(!(in >> pos)) return false;
            if (row.chopCount < 2 || row.chopCount > 16 || row.chopMarker < 0 ||
                row.chopMarker >= row.chopCount) return false;
            const int regionCount = savedChopRegionCount(row.chopPositions);
            if (!regionCount) return false;
            row.chopCount = regionCount;
            row.chopMarker = std::min(row.chopMarker, regionCount - 1);
        }
        if (version >= 9 && (row.chopCount<2 || row.chopCount>16 || !std::isfinite(row.zoom) || row.zoom<1 || row.zoom>16 || !std::isfinite(row.fineTune) || std::abs(row.fineTune)>100)) return false;
        if (version >= 8 && (!std::isfinite(row.attack) || row.attack<.001f || row.attack>3 ||
            !std::isfinite(row.decay) || row.decay<.001f || row.decay>3 ||
            !std::isfinite(row.sustain) || row.sustain<0 || row.sustain>1 ||
            !std::isfinite(row.release) || row.release<.001f || row.release>3 ||
            !std::isfinite(row.eqLow) || std::abs(row.eqLow)>12 ||
            !std::isfinite(row.eqMid) || std::abs(row.eqMid)>12 ||
            !std::isfinite(row.eqHigh) || std::abs(row.eqHigh)>12 ||
            !std::isfinite(row.modRate) || row.modRate<.1f || row.modRate>20 ||
            !std::isfinite(row.modDepth) || row.modDepth<0 || row.modDepth>12 ||
            !std::isfinite(row.stretch) || row.stretch<.25f || row.stretch>4)) return false;
        if (!std::isfinite(row.start) || !std::isfinite(row.end) ||
            !std::isfinite(row.gain) || !std::isfinite(row.pan) ||
            row.start < 0 || row.end > 1 || row.start >= row.end ||
            row.gain < 0 || row.gain > 2 || row.pan < -1 || row.pan > 1 ||
            row.gated < 0 || row.gated > 1 || row.muted < 0 || row.muted > 1 ||
            row.pitch < -24 || row.pitch > 24 || row.reverse < 0 || row.reverse > 1 ||
            row.loop < 0 || row.loop > 1) return false;
    }
    for (int p=0; p<(version >= 20 ? 128 : 8); ++p)
        for (auto& lane : loaded[size_t(p)])
            for (auto& step : lane) {
                int value = -1;
                if (!(in >> value) || value < 0 || value > 127) return false;
                step = uint8_t(value);
            }
    int loadedSongMode = 0, loadedLength = 0;
    float loadedDrive = 0, loadedCutoff = 1;
    std::array<int,16> loadedSong {};
    if (!(in >> loadedSongMode >> loadedLength >> loadedDrive >> loadedCutoff) ||
        loadedSongMode < 0 || loadedSongMode > 1 || loadedLength < 1 || loadedLength > 16 ||
        !std::isfinite(loadedDrive) || !std::isfinite(loadedCutoff) ||
        loadedDrive < 0 || loadedDrive > 1 || loadedCutoff < 0 || loadedCutoff > 1) return false;
    for (int& value : loadedSong)
        if (!(in >> value) || value < 0 || value >= (version >= 20 ? 128 : 8)) return false;

    std::vector<midi_grid::Note> loadedMidi;
    int loadedQuantize=16, loadedKey=0, loadedScale=0, loadedRecordQuantize=1;
    if (version >= 11) {
        std::string marker;
        size_t count=0;
        if (!(in >> marker >> count >> loadedQuantize >> loadedKey >> loadedScale) ||
            marker != "MIDI" || count > 262144 || loadedKey < 0 || loadedKey > 11 ||
            loadedScale < 0 || loadedScale > 4 ||
            !midi_grid::validRecordDivision(loadedQuantize, version >= 70)) return false;
        if (version >= 15 && (!(in >> loadedRecordQuantize) ||
            (loadedRecordQuantize != 0 && loadedRecordQuantize != 1))) return false;
        for (size_t i=0;i<count;++i) {
            midi_grid::Note n;
            if (!(in >> n.lane >> n.pitch >> n.start >> n.length >> n.velocity) ||
                n.lane < 0 || n.lane >= 128 || n.pitch < 0 || n.pitch > 127 ||
                n.start < 0 || n.start >= midi_grid::max_record_microticks / 16 ||
                n.length < 1 || n.length > midi_grid::max_record_microticks / 16 ||
                n.velocity < 1 || n.velocity > 127) return false;
            if (version >= 12 && (!(in >> n.pattern) || n.pattern < 0 || n.pattern >= (version >= 20 ? 128 : 8))) return false;
            if (version >= 13 && (!(in >> n.fine) || n.fine < 0 || n.fine >= 16)) return false;
            if (version >= 16 && (!(in >> n.durationMicro) || n.durationMicro < 0 || n.durationMicro > midi_grid::max_record_microticks)) return false;
            if (version >= 54 && (!(in >> n.pan) || n.pan < -100 || n.pan > 100)) return false;
            if (version >= 58) {
                int reverse = 0;
                if (!(in >> n.chop.start >> n.chop.end >> n.chop.semitones >> reverse) ||
                    (reverse != 0 && reverse != 1)) return false;
                n.chop.reverse = reverse != 0;
                if (!n.chop.valid()) return false;
            }
            n.id = int(i)+1;
            loadedMidi.push_back(n);
        }
    }
    // Old projects without playlist blocks remain loadable. A malformed
    // playlist rejects the load before applying any project changes.
    opensampl_playlist::Playlist loadedPlaylist;
    bool loadedLoopEnabled = false;
    int loadedLoopBars = 8, loadedLoopStartBar = 0;
    std::string playlistMarker;
    if (in >> playlistMarker) {
        int enabled = 0;
        if (playlistMarker != "PLAYLIST_MODE" || !(in >> enabled) || (enabled != 0 && enabled != 1) || !loadedPlaylist.load(in)) return false;
    } else if (!in.eof()) return false;
    for (const auto& clip : loadedPlaylist.clips()) {
        if (clip.kind != opensampl_playlist::Kind::Audio) continue;
        const auto media = resolveProjectMedia(clip.source, projectMediaDirectory);
        if (media == juce::File()) return false;
        auto resolved = clip;
        resolved.source = media.getFullPathName().toStdString();
        if (!loadedPlaylist.update(clip.id, resolved)) return false;
    }
    // Parse track designations before mutating live project state.
    std::array<int, arrangerTrackCount> loadedTrackTypes {};
    loadedTrackTypes.fill(flexibleTrack);
    if (version >= 17) {
        std::string marker;
        if (!(in >> marker)) return false;
        if (marker == "ARRANGER_LOOP") {
            int enabled = 0;
            if (!(in >> enabled >> loadedLoopBars) || (enabled != 0 && enabled != 1) || loadedLoopBars < 1 || loadedLoopBars > 256) return false;
            loadedLoopEnabled = enabled != 0;
            std::string rangeSuffix;
            std::getline(in, rangeSuffix);
            std::istringstream range(rangeSuffix);
            range >> std::ws;
            if (!range.eof()) {
                if (!(range >> loadedLoopStartBar) || loadedLoopStartBar < 0 ||
                    loadedLoopStartBar >= loadedLoopBars) return false;
                range >> std::ws;
                if (!range.eof()) return false;
            }
            if (!(in >> marker)) return false;
        }
        if (marker != "TRACK_TYPES") return false;
        for (int i=0;i<(version>=21 ? arrangerTrackCount : 8);++i)
            if (!(in >> loadedTrackTypes[size_t(i)]) || loadedTrackTypes[size_t(i)] < 0 || loadedTrackTypes[size_t(i)] > 3) return false;
    }
    std::array<int, arrangerTrackCount> loadedTrackColors {};
    if (version >= 30) {
        std::string colorMarker;
        if (!(in >> colorMarker) || colorMarker != "TRACK_COLORS_V30") return false;
        for (auto& color : loadedTrackColors)
            if (!(in >> color) || color < 0 || color >= 12) return false;
    }
    struct MixerRow {float gain=1.f, pan=0.f; int mute=0, solo=0;};
    std::array<MixerRow, arrangerTrackCount> loadedMixer {};
    if (version>=21) {
        std::string mixerMarker;
        if (!(in >> mixerMarker) || mixerMarker!="ARRANGER_MIXER_V21") return false;
        for (auto& m:loadedMixer)
            if (!(in>>m.gain>>m.pan>>m.mute>>m.solo) || !std::isfinite(m.gain) || m.gain<0.f || m.gain>2.f ||
                !std::isfinite(m.pan) || m.pan< -1.f || m.pan>1.f || (m.mute!=0 && m.mute!=1) || (m.solo!=0 && m.solo!=1)) return false;
    }
    constexpr int maxArrangerFxType = opensampl_fx::arrangerEffectCount - 1;
    struct InputFxRow {int type=0, bypass=0; float amount=.5f, mix=1.f;};
    std::array<InputFxRow,opensampl_input_fx::inputSlots> loadedInputFx {};
    float loadedInputGain=1.f, loadedInputPan=0.f, loadedMasterGain=1.f;
    int loadedInputMonitor=0, loadedInputMute=0;
    if (version>=22) {
        std::string marker;
        if (!(in >> marker >> loadedInputGain >> loadedInputPan >> loadedInputMonitor >> loadedInputMute >> loadedMasterGain) ||
            marker!="INPUT_FX_V22" || !std::isfinite(loadedInputGain) || loadedInputGain<0 || loadedInputGain>2 ||
            !std::isfinite(loadedInputPan) || loadedInputPan< -1 || loadedInputPan>1 ||
            !std::isfinite(loadedMasterGain) || loadedMasterGain<0 || loadedMasterGain>2 ||
            (loadedInputMonitor!=0 && loadedInputMonitor!=1) || (loadedInputMute!=0 && loadedInputMute!=1)) return false;
        for (size_t slot = 0; slot < opensampl_input_fx::trackSlots; ++slot) {
            auto& fx = loadedInputFx[slot];
            if (!(in >> fx.type >> fx.amount >> fx.mix >> fx.bypass) || fx.type<0 || fx.type>maxArrangerFxType ||
                !std::isfinite(fx.amount) || fx.amount<0 || fx.amount>1 ||
                !std::isfinite(fx.mix) || fx.mix<0 || fx.mix>1 ||
                (fx.bypass!=0 && fx.bypass!=1)) return false;
        }
    }
    int loadedRecordWet=1;
    if (version>=23) {
        std::string marker;
        if (!(in >> marker >> loadedRecordWet) || marker!="INPUT_RECORD_V23" || (loadedRecordWet!=0 && loadedRecordWet!=1)) return false;
    }
    std::array<std::array<InputFxRow,4>,33> loadedChannelFx {};
    if (version>=24) {
        std::string marker;
        if (!(in >> marker) || marker!="ARRANGER_INSERTS_V24") return false;
        for (auto& ch:loadedChannelFx) for (auto& fx:ch)
            if (!(in >> fx.type >> fx.amount >> fx.mix >> fx.bypass) || fx.type<0 ||
                (fx.type>maxArrangerFxType && !opensampl_knob_fx::externalInsertType(fx.type)) ||
                !std::isfinite(fx.amount) || fx.amount<0 || fx.amount>1 ||
                !std::isfinite(fx.mix) || fx.mix<0 || fx.mix>1 || (fx.bypass!=0 && fx.bypass!=1)) return false;
    }
    std::array<std::array<std::array<float,5>,4>,34> loadedCompressorParams {};
    if (version >= 25) {
        std::string marker;
        if (!(in >> marker) || marker != "ARRANGER_COMPRESSOR_V25") return false;
        for (auto& channel : loadedCompressorParams)
            for (auto& slot : channel)
                for (auto& parameter : slot)
                    if (!(in >> parameter) || !std::isfinite(parameter) || parameter < 0.f || parameter > 1.f)
                        return false;
    }
    std::array<std::array<std::array<float,3>,4>,34> loadedTimeFxParams {};
    if (version >= 26) {
        std::string marker;
        if (!(in >> marker) || marker != "ARRANGER_TIME_FX_V26") return false;
        for (auto& channel : loadedTimeFxParams)
            for (auto& slot : channel)
                for (auto& parameter : slot)
                    if (!(in >> parameter) || !std::isfinite(parameter) || parameter < 0.f || parameter > 1.f)
                        return false;
    }
    std::array<std::array<std::array<float,20>,4>,34> loadedArrangerEq6 {};
    if (version >= 27) {
        std::string marker;
        if (!(in >> marker) || marker != "ARRANGER_EQ6_V27") return false;
        for (auto& channel : loadedArrangerEq6) for (auto& slot : channel)
            for (auto& param : slot)
                if (!(in >> param) || !std::isfinite(param) || param < 0.f || param > 1.f) return false;
    }
    struct ExtendedInputParameters {
        std::array<float, 5> compressor;
        std::array<float, 3> time;
        std::array<float, 20> eq;
        std::array<float, 4> pitch;
    };
    std::array<ExtendedInputParameters, inputSlotCount - trackSlotCount> extendedInput {};
    if (version >= 31) {
        std::string marker;
        if (!(in >> marker) || marker != "INPUT_INSERTS_V31") return false;
        const auto readNormalized = [&](auto& values) {
            for (auto& value : values)
                if (!(in >> value) || !std::isfinite(value) || value < 0.f || value > 1.f) return false;
            return true;
        };
        for (size_t index = 0; index < extendedInput.size(); ++index) {
            auto& fx = loadedInputFx[opensampl_input_fx::trackSlots + index];
            auto& params = extendedInput[index];
            if (!(in >> fx.type) || fx.type < 0 || fx.type > maxArrangerFxType) return false;
            std::array<float, 2> amountMix {};
            if (!readNormalized(amountMix) || !(in >> fx.bypass) || (fx.bypass != 0 && fx.bypass != 1) ||
                !readNormalized(params.compressor) || !readNormalized(params.time) ||
                !readNormalized(params.eq) || !readNormalized(params.pitch)) return false;
            fx.amount = amountMix[0];
            fx.mix = amountMix[1];
        }
    }
    std::array<std::array<opensampl_fx::AdvancedControls, inputSlotCount>, 34> loadedAdvancedFx {};
    if (version >= 32) {
        std::string marker;
        if (!(in >> marker) || marker != "ARRANGER_ADVANCED_FX_V32") return false;
        for (size_t ch = 0; ch < loadedAdvancedFx.size(); ++ch)
            for (int fx = 0; fx < legacyArrangerSlotCount(ch == 33); ++fx)
                for (auto& value : loadedAdvancedFx[ch][size_t(fx)])
                    if (!(in >> value) || !std::isfinite(value) || value < 0.f || value > 1.f) return false;
    }
    struct InsertRow {
        int enabled=0, type=0, preset=-1;
        float amount=.5f, mix=1.0f;
        std::array<float, 6> extra {};
        std::array<float, 20> eq {};
    };
    std::array<std::array<InsertRow,padInsertSlots>,128> loadedInserts {};
    if (version >= 18) {
        std::string marker;
        if (!(in >> marker) || marker != "INSERTS_V18") return false;
        for (auto& pad : loadedInserts) for (size_t slot = 0; slot < 4; ++slot) {
            auto& fx = pad[slot];
            if (!(in >> fx.enabled >> fx.type >> fx.amount >> fx.mix >> fx.preset) ||
                (fx.enabled != 0 && fx.enabled != 1) || fx.type < 0 || (fx.type >= opensampl_fx::padEffectCount && !opensampl_knob_fx::externalInsertType(fx.type)) ||
                !std::isfinite(fx.amount) || fx.amount < 0 || fx.amount > 1 ||
                !std::isfinite(fx.mix) || fx.mix < 0 || fx.mix > 1 ||
                fx.preset < -1 || fx.preset > 7) return false;
            for (auto& v : fx.extra) if (!(in >> v) || !std::isfinite(v) || v < 0 || v > 1) return false;
            for (auto& v : fx.eq) if (!(in >> v) || !std::isfinite(v) || v < 0 || v > 1) return false;
        }
    }
    ProjectSampleCache samples;
    std::array<std::unique_ptr<SoundKit>,128> loadedKits {};
    decltype(assignedChopSamples) loadedAssignedChops;
    decltype(savedManualChops) loadedManualChops;
    std::map<juce::File, std::shared_ptr<const KeygroupProgram>> loadedKeygroups;
    if (version >= 28) {
        std::string marker;
        if (!(in >> marker) || marker != "SEQUENCE_KITS_V28") return false;
        for (auto& kit : loadedKits) {
            int present=0;
            if (!(in >> present) || (present!=0 && present!=1)) return false;
            if (!present) continue;
            kit=std::make_unique<SoundKit>();
            for (auto& pad : *kit) {
                std::string path;
                int gated=0,muted=0,reverse=0,loop=0;
                if (!(in >> std::quoted(path) >> pad.start >> pad.end >> pad.gain >> pad.pan
                    >> pad.attack >> pad.decay >> pad.sustain >> pad.release
                    >> pad.eqLow >> pad.eqMid >> pad.eqHigh >> pad.modRate >> pad.modDepth
                    >> pad.zoom >> pad.fineTune >> pad.stretch >> pad.pitch
                    >> pad.chopCount >> pad.chopMarker >> gated >> muted >> reverse >> loop)) return false;
                pad.gated=gated!=0; pad.muted=muted!=0; pad.reverse=reverse!=0; pad.loop=loop!=0;
                for (auto& pos : pad.chopPositions) if (!(in >> pos) || !std::isfinite(pos)) return false;
                if (version >= 34 && (!(in >> pad.muteGroup) ||
                    pad.muteGroup < 0 || pad.muteGroup > opensampl_mute_group::maxGroup)) return false;
                if (version >= 42 && (!(in >> pad.drumIcon) ||
                    !opensampl_grid_labels::validDrumIcon(pad.drumIcon))) return false;
                if (version >= 45 && (!(in >> pad.linkedPad) || pad.linkedPad < -1 ||
                    pad.linkedPad >= 128 || pad.linkedPad == int(&pad - kit->data()))) return false;
                if (version >= 46) {
                    int presentEq = 0;
                    if (!(in >> presentEq) || (presentEq != 0 && presentEq != 1)) return false;
                    if (presentEq) {
                        std::array<float, 20> parameters {};
                        for (auto& value : parameters)
                            if (!(in >> value) || !std::isfinite(value) || value < 0.f || value > 1.f) return false;
                        pad.eq6 = std::make_shared<const opensampl_input_fx::PadEq6>(parameters, float(audio_rate));
                    }
                    for (auto& value : pad.stretchValues) if (!(in >> value)) return false;
                    const auto& v = pad.stretchValues;
                    if (v[0] < 0 || v[0] > 271 || v[1] < -1 || v[1] > 271 ||
                        v[2] < -1 || v[2] > 11 || v[3] < -2 || v[3] > 11) return false;
                }
                if (version >= 48) {
                    if (!(in >> pad.fadeIn >> pad.fadeOut >> pad.muteTargets[0] >> pad.muteTargets[1]
                          >> pad.articulation >> pad.articulationRate >> pad.articulationHits) ||
                        !std::isfinite(pad.fadeIn) || pad.fadeIn < 0.f || pad.fadeIn > 1.f ||
                        !std::isfinite(pad.fadeOut) || pad.fadeOut < 0.f || pad.fadeOut > 1.f ||
                        pad.articulation < 0 || pad.articulation > 3 || pad.articulationRate < 0 ||
                        pad.articulationRate > 5 || pad.articulationHits < 2 || pad.articulationHits > 8) return false;
                }
                pad.mono = false; // Projects saved before voice mode used polyphonic playback.
                if (version >= 53) {
                    int mono = 0;
                    if (!(in >> mono) || (mono != 0 && mono != 1)) return false;
                    pad.mono = mono != 0;
                }
                if (version >= 59 && (!(in >> pad.padColour) ||
                    pad.padColour < 0 || size_t(pad.padColour) >= padColours.size())) return false;
                if (version >= 60 && !readPadLayers(in, pad.layers, projectMediaDirectory, samples)) return false;
                if (version >= 61 && (!(in >> pad.portamentoMs) ||
                    pad.portamentoMs < 0 || pad.portamentoMs > maxPortamentoMs)) return false;
                if (version >= 62) {
                    std::string path;
                    if (!(in >> std::quoted(path))) return false;
                    if (!path.empty()) {
                        const auto file = resolveProjectMedia(path, projectMediaDirectory);
                        juce::File sourceRoot;
                        for (const auto& root : browserStorageRoots())
                            if (opensampl_browser::withinSource(file, root)) {
                                sourceRoot = root;
                                break;
                            }
                        if (sourceRoot == juce::File() || !isKeygroupProgram(file)) return false;
                        auto& program = loadedKeygroups[file];
                        if (!program) {
                            ExpansionRequest request;
                            request.root = sourceRoot;
                            request.pack = keygroupPack(file, sourceRoot);
                            request.program = file;
                            request.load = true;
                            program = readExpansion(request).keygroup;
                        }
                        if (!program) return false;
                        pad.keygroup = program;
                        pad.sample = program->firstSample;
                    }
                    if (version >= 63 && (!(in >> pad.keygroupEnvelopeEdits) ||
                        pad.keygroupEnvelopeEdits > 15 || (!pad.keygroup && pad.keygroupEnvelopeEdits))) return false;
                    if (pad.keygroup) {
                        const auto& envelope = pad.keygroup->defaultEnvelope();
                        const auto mask = pad.keygroupEnvelopeEdits;
                        if (!(mask & 1u)) pad.attack = envelope.attack;
                        if (!(mask & 2u)) pad.decay = envelope.decay;
                        if (!(mask & 4u)) pad.sustain = envelope.sustain;
                        if (!(mask & 8u)) pad.release = envelope.release;
                        const auto valid = [](float value, float min, float max) {
                            return std::isfinite(value) && value >= min && value <= max;
                        };
                        if (!valid(pad.attack, .001f, 10.f) || !valid(pad.decay, 0.f, 10.f) ||
                            !valid(pad.sustain, 0.f, 1.f) || !valid(pad.release, .001f, 10.f)) return false;
                    }
                }
                if (!std::isfinite(pad.start) || !std::isfinite(pad.end) ||
                    pad.start<0 || pad.end>1 || pad.start>=pad.end ||
                    pad.chopCount<0 || pad.chopCount>16) return false;
                int assignedChop = 0;
                if (version >= 64 && (!(in >> assignedChop) || (assignedChop != 0 && assignedChop != 1) ||
                    (assignedChop && (path.empty() || pad.keygroup)))) return false;
                if (!path.empty()) {
                    const auto file = resolveProjectMedia(path, projectMediaDirectory);
                    bool permitted=false;
                    for (const auto& root : std::array<juce::File,4>{{
                        sdRoot(),juce::File("/content/Samples"),
                        juce::File("/data/UserContent/Samples"),juce::File("/data/UserContent/Projects")}})
                        if (file.isAChildOf(root)) { permitted=true; break; }
                    if (!permitted || !file.existsAsFile()) return false;
                    pad.sample = loadProjectPadSample(file, samples);
                    if (!pad.sample) return false;
                }
                const auto key = std::make_pair(int(&kit - loadedKits.data()), unsigned(&pad - kit->data()));
                if (assignedChop) loadedAssignedChops.emplace(key, pad.sample);
                if (version >= 65) {
                    int count = -1;
                    if (!(in >> count) || count < -1 || count > 16) return false;
                    if (count >= 0) {
                        SavedManualChops workspace;
                        workspace.sample = pad.sample;
                        workspace.markers.count = count;
                        const auto validRange = [](float lo, float hi) {
                            return std::isfinite(lo) && std::isfinite(hi) && lo >= 0.f && lo < hi && hi <= 1.f;
                        };
                        if (!pad.sample || pad.keygroup || !(in >> workspace.sourceStart >> workspace.sourceEnd) ||
                            !validRange(workspace.sourceStart, workspace.sourceEnd)) return false;
                        for (int i = 0; i < count; ++i) {
                            auto& start = workspace.markers.starts[size_t(i)];
                            auto& end = workspace.markers.ends[size_t(i)];
                            if (!(in >> start >> end) || !validRange(start, end) ||
                                (i > 0 && start <= workspace.markers.starts[size_t(i - 1)])) return false;
                            if (version >= 69) {
                                int hasTune = 0;
                                if (!(in >> hasTune) || (hasTune != 0 && hasTune != 1)) return false;
                                if (hasTune) {
                                    ChopTuning tune{};
                                    int reverse = 0;
                                    if (!(in >> tune.pitch >> tune.fine >> reverse) ||
                                        tune.pitch < -24 || tune.pitch > 24 ||
                                        !std::isfinite(tune.fine) || std::abs(tune.fine) > 100.f ||
                                        (reverse != 0 && reverse != 1)) return false;
                                    tune.reverse = reverse != 0;
                                    workspace.markers.tunings[size_t(i)] = tune;
                                }
                            }
                        }
                        loadedManualChops.emplace(key, std::move(workspace));
                    }
                }
                if (version >= 66 && (!(in >> pad.modShape >> pad.modTarget) ||
                    pad.modShape < 0 || pad.modShape > 2 || pad.modTarget < 0 || pad.modTarget > (version >= 67 ? 3 : 2)))
                    return false;
                if (version >= 67) {
                    int free = 0;
                    if (!(in >> pad.modDivision >> free) || pad.modDivision < 0 ||
                        pad.modDivision > opensampl_sample_lfo::divisionCount || (free != 0 && free != 1))
                        return false;
                    pad.modFree = free != 0;
                }
            }
        }
    }
    std::array<std::unique_ptr<InsertKit>,128> loadedInsertKits {};
    if (version >= 29) {
        std::string marker;
        if (!(in >> marker) || marker != "SEQUENCE_INSERT_KITS_V29") return false;
        for (auto& kit : loadedInsertKits) {
            int present=0;
            if (!(in >> present) || (present!=0 && present!=1)) return false;
            if (!present) continue;
            kit=std::make_unique<InsertKit>();
            for (auto& pad : *kit) for (size_t slot = 0; slot < 4; ++slot) {
                auto& fx = pad[slot];
                int enabled=0;
                if (!(in >> enabled >> fx.type >> fx.amount >> fx.mix >> fx.preset) ||
                    (enabled!=0 && enabled!=1) || fx.type<0 || (fx.type>=opensampl_fx::padEffectCount && !opensampl_knob_fx::externalInsertType(fx.type)) ||
                    fx.preset< -1 || fx.preset>7 ||
                    !std::isfinite(fx.amount) || fx.amount<0 || fx.amount>1 ||
                    !std::isfinite(fx.mix) || fx.mix<0 || fx.mix>1) return false;
                fx.enabled=enabled!=0;
                for (auto& v : fx.extra) if (!(in >> v) || !std::isfinite(v) || v<0 || v>1) return false;
                for (auto& v : fx.eq) if (!(in >> v) || !std::isfinite(v) || v<0 || v>1) return false;
            }
        }
    }
    std::array<std::shared_ptr<const InstrumentAssignment>, 128> loadedInstruments {};
    if (version >= 33) {
        std::string marker;
        if (!(in >> marker) || marker != "SEQUENCE_INSTRUMENTS_V33") return false;
        for (auto& entry : loadedInstruments) {
            int type = 0;
            constexpr int externalType = int(opensampl_instruments::Instrument::External);
            if (!(in >> type) || type < 0 || type > externalType || (type == externalType && version < 57))
                return false;
            if (type == 0) continue;
            auto assignment = std::make_shared<InstrumentAssignment>();
            assignment->type = opensampl_instruments::Instrument(type);
            if (!(in >> assignment->presetIndex) || assignment->presetIndex < 0 ||
                assignment->presetIndex >= (type == externalType ? 128 :
                    int(opensampl_instruments::presetCount(assignment->type)))) return false;
            if (type == externalType && (!(in >> assignment->externalUid) || !assignment->externalUid)) return false;
            for (auto& value : assignment->controls)
                if (!(in >> value) || !std::isfinite(value) || value < 0.f || value > 1.f) return false;
            if (version >= 55) {
                const auto valid = [](float value) { return std::isfinite(value) && value >= 0.f && value <= 1.f; };
                const auto read = [&](auto& values) {
                    for (float& value : values) if (!(in >> value) || !valid(value)) return false;
                    return true;
                };
                const size_t count = version == 55 ? 4 : assignment->mixerInserts.size();
                for (size_t i = 0; i < count; ++i) {
                    auto& fx = assignment->mixerInserts[i];
                    if (!(in >> fx.type >> fx.amount >> fx.mix >> fx.bypass) ||
                        fx.type < 0 || fx.type >= (version == 55 ? 9 : opensampl_fx::arrangerEffectCount) ||
                        !valid(fx.amount) || !valid(fx.mix) || fx.bypass < 0 || fx.bypass > 1) return false;
                    if (version >= 56 && (!read(fx.compressor) || !read(fx.eq) || !read(fx.time) ||
                                          !read(fx.pitch) || !read(fx.advanced))) return false;
                }
            }
            if (assignment->type == opensampl_instruments::Instrument::XLand)
                assignment->xland = loadXLandProgram(assignment->presetIndex);
            else if (!assignment->externalUid) assignment->updatePatch();
            entry = std::move(assignment);
        }
    }
    std::string loadedLyrics;
    if (version >= 35) {
        std::string marker;
        if (!(in >> marker >> std::quoted(loadedLyrics)) || marker != "LYRICS_V1" ||
            loadedLyrics.size() > opensampl_lyrics::Editor::maxLength) return false;
    }
    int loadedSwing = midi_grid::straight_swing;
    if (version >= 36) {
        std::string marker;
        if (!(in >> marker >> loadedSwing) || marker != "SWING_V1" ||
            loadedSwing < midi_grid::straight_swing || loadedSwing > midi_grid::max_swing) return false;
    }
    int loadedMetronome = 0, loadedCountIn = 0, loadedFullLevel = 0, loadedRepeat = 0, loadedInputSource = -1;
    int loadedLevelsMode = 0, loadedLevelsPad = 0, loadedRoot = 0, loadedMinor = 0, loadedLevelsScale = 0;
    int loadedPitchScale = selectableLevelScales.front();
    std::array<int, arrangerTrackCount> loadedMidiRoutes {}, loadedMidiInputs {}, loadedMidiSources {};
    int loadedOctave = 0, loadedGenre = 0, loadedProgression = 0, loadedStrumDown = 0, loadedStrum = 0;
    std::array<int, 128> loadedPadSolo {};
    if (version >= 37) {
        const auto isFlag = [](int value) { return value == 0 || value == 1; };
        std::string marker;
        if (!(in >> marker >> loadedMetronome >> loadedCountIn >> loadedFullLevel >> loadedRepeat >> loadedInputSource) ||
            marker != "PERFORMANCE_V1" || !isFlag(loadedMetronome) || !isFlag(loadedCountIn) ||
            !isFlag(loadedFullLevel) ||
            (loadedRepeat != 0 && loadedRepeat != 12 && loadedRepeat != 24 && loadedRepeat != 48 && loadedRepeat != 96 &&
             (loadedRepeat < 4 || loadedRepeat > 128 || (loadedRepeat & (loadedRepeat - 1)))) ||
            loadedInputSource < 0 || loadedInputSource >= int(arrangerInputChoices.size())) return false;
        if (!(in >> marker >> loadedLevelsMode >> loadedLevelsPad >> loadedRoot >> loadedMinor >>
              loadedLevelsScale >> loadedOctave >> loadedGenre >> loadedProgression >> loadedStrumDown >> loadedStrum) ||
            (marker != "LEVELS_V1" && marker != "LEVELS_V2") || loadedLevelsMode < 0 || loadedLevelsMode >= levelsModeCount ||
            loadedLevelsPad < 0 || loadedLevelsPad >= 128 || loadedRoot < 0 || loadedRoot > 11 ||
            !isFlag(loadedMinor) || loadedLevelsScale < 0 || loadedLevelsScale >= levelScaleCount ||
            loadedOctave < -3 || loadedOctave > 3 || loadedGenre < 0 || loadedGenre >= harmonyGenreCount ||
            !isFlag(loadedStrumDown) || loadedStrum < 0 || loadedStrum > 127) return false;
        if (marker == "LEVELS_V1") {
            if (loadedGenre >= 4 || loadedProgression < 0 || loadedProgression >= legacyProgressionCount)
                return false;
            loadedProgression = std::min(loadedProgression, harmony::genres[loadedGenre].count - 1);
        } else {
            loadedProgression = progressionIndexForId(loadedGenre, loadedProgression);
            if (loadedProgression < 0) return false;
        }
        if (version >= 71 && (!(in >> marker >> loadedPitchScale) || marker != "LEVELS_PITCH_SCALE" ||
            std::find(selectableLevelScales.begin(), selectableLevelScales.end(), loadedPitchScale) ==
                selectableLevelScales.end())) return false;
        if (version >= 72) {
            if (!(in >> marker) || marker != "TRACK_MIDI_V1") return false;
            for (auto& route : loadedMidiRoutes)
                if (!(in >> route) || route < 0 || route > int(opensampl_midi_link::TrackRoute::maxPacked)) return false;
        }
        if (version >= 73) {
            if (!(in >> marker) || marker != "TRACK_MIDI_INPUT_V1") return false;
            for (size_t track = 0; track < loadedMidiInputs.size(); ++track)
                if (!(in >> loadedMidiInputs[track] >> loadedMidiSources[track]) ||
                    !opensampl_midi_link::TrackInput::valid(loadedMidiInputs[track]) ||
                    loadedMidiSources[track] < 0 || loadedMidiSources[track] > 128) return false;
        }
        if (!(in >> marker) || marker != "PAD_SOLO_V1") return false;
        for (auto& setting : loadedPadSolo)
            if (!(in >> setting) || !isFlag(setting)) return false;
    }
    std::array<float, 128> loadedSequenceTempo {};
    std::array<int, 128> loadedSequenceMeter {};
    std::map<int, std::string> loadedMarkers;
    if (version >= 38) {
        std::string marker;
        if (!(in >> marker) || marker != "SEQUENCE_TIMING_V1") return false;
        for (size_t i = 0; i < loadedSequenceTempo.size(); ++i) {
            float& tempo = loadedSequenceTempo[i];
            int& meter = loadedSequenceMeter[i];
            if (!(in >> tempo >> meter) || (!std::isfinite(tempo) || (tempo != 0 && (tempo < 30 || tempo > 300))) ||
                meter < 0 || meter >= int(meters.size())) return false;
        }
        size_t count = 0;
        if (!(in >> marker >> count) || marker != "ARRANGER_MARKERS_V1" || count > 256) return false;
        for (size_t i = 0; i < count; ++i) {
            int bar = -1;
            std::string name;
            if (!(in >> bar >> std::quoted(name)) || bar < 0 || bar >= 256 ||
                name.empty() || name.size() > 24 || !loadedMarkers.emplace(bar, std::move(name)).second) return false;
        }
    }
    int loadedLastDivision = loadedQuantize ? loadedQuantize : 16;
    if (version >= 39) {
        std::string marker;
        if (!(in >> marker >> loadedLastDivision) || marker != "TC_DIVISION_V1" ||
            (!loadedLastDivision || !midi_grid::validRecordDivision(loadedLastDivision, version >= 70))) return false;
    }
    SavedArrangerRouting loadedRouting;
    if (version >= 41 && !readArrangerRouting(in, loadedRouting)) return false;
    int loadedProjectMeter = 0;
    if (version >= 43) {
        std::string marker;
        if (!(in >> marker >> loadedProjectMeter) || marker != "PROJECT_METER_V1" ||
            loadedProjectMeter < 0 || loadedProjectMeter >= int(meters.size())) return false;
    }
    std::vector<ExtendedArrangerInsert> extendedArrangerInserts;
    if (version >= 44 && !readExtendedArrangerInserts(in, extendedArrangerInserts)) return false;
    if (version >= 44) {
        std::string marker;
        if (!(in >> marker) || marker != "EXTENDED_PAD_INSERTS_V1") return false;
        const auto valid = [](float value) { return std::isfinite(value) && value >= 0.f && value <= 1.f; };
        while (in >> marker && marker != "END_EXTENDED_PAD_INSERTS") {
            if (marker.empty() || marker.size() > 3 || marker.find_first_not_of("0123456789") != std::string::npos)
                return false;
            const size_t sequence = size_t(std::stoi(marker));
            size_t pad = 0, slot = 0;
            int enabled = 0;
            PadInsertAssignment fx;
            if (sequence >= loadedInsertKits.size() || !loadedInsertKits[sequence] ||
                !(in >> pad >> slot >> enabled >> fx.type >> fx.amount >> fx.mix >> fx.preset) ||
                pad >= 128 || slot < 4 || slot >= padInsertSlots || (enabled != 0 && enabled != 1) ||
                fx.type < 1 || (fx.type >= opensampl_fx::padEffectCount && !opensampl_knob_fx::externalInsertType(fx.type)) || fx.preset < -1 || fx.preset > 7 ||
                !valid(fx.amount) || !valid(fx.mix)) return false;
            auto& destination = (*loadedInsertKits[sequence])[pad][slot];
            if (destination.type) return false;
            for (auto& value : fx.extra) if (!(in >> value) || !valid(value)) return false;
            for (auto& value : fx.eq) if (!(in >> value) || !valid(value)) return false;
            fx.enabled = enabled != 0;
            destination = fx;
        }
        if (marker != "END_EXTENDED_PAD_INSERTS") return false;
    }
    int duckSource = -1, duckEnabled = 1, duckDepth = 80, duckAttack = 8, duckRelease = 45;
    std::array<uint64_t, 2> duckTargets {};
    if (version >= 47) {
        std::string marker;
        if (!(in >> marker >> duckSource >> duckEnabled >> duckDepth >> duckAttack >> duckRelease >>
              duckTargets[0] >> duckTargets[1]) || marker != "MOTHER_DUCKY_V1" ||
            duckSource < -1 || duckSource >= 128 || (duckEnabled != 0 && duckEnabled != 1) ||
            duckDepth < 0 || duckDepth > 127 || duckAttack < 0 || duckAttack > 127 ||
            duckRelease < 0 || duckRelease > 127) return false;
    }
    std::vector<SongEntry> loadedClassicSong;
    if (version >= 49) {
        std::string marker;
        int count;
        if (!(in >> marker >> count) || marker != "CLASSIC_SONG_V1" ||
            count < 0 || count > classicSongLimit) return false;
        for (int i = 0; i < count; ++i) {
            SongEntry entry {};
            if (!(in >> entry.sequence >> entry.firstBar >> entry.lastBar >> entry.repeats) ||
                entry.sequence < 0 || entry.sequence >= 128 || entry.firstBar < 1 ||
                entry.lastBar < entry.firstBar || entry.lastBar > 256 ||
                entry.repeats < 1 || entry.repeats > 64) return false;
            loadedClassicSong.push_back(entry);
        }
    }
    int duckColor = 0;
    if (version >= 50) {
        std::string marker;
        if (!(in >> marker >> duckColor) || marker != "MOTHER_DUCKY_COLOR_V1" ||
            duckColor < 0 || duckColor > 127) return false;
    }
    uint32_t duckTrackTargets = 0;
    if (version >= 52) {
        std::string marker;
        int track = -1;
        uint64_t mask = 0;
        if (!(in >> marker >> track >> mask) || marker != "MOTHER_DUCKY_TRACKS_V1" ||
            track < -1 || track >= arrangerTrackCount || mask > UINT32_MAX) return false;
        duckTrackTargets = uint32_t(mask);
        if (track >= 0) {
            if (duckSource != -1 || (duckTrackTargets & (uint32_t(1) << track))) return false;
            duckSource = duckTrackSourceBase + track;
        }
    }
    int loadedFlexerBypass = 0;
    int loadedFlexerQuantize = 0;
    int loadedFlexerSourcePad = -1;
    float loadedFlexerAmount = 0.85f;
    float loadedFlexerMix = 1.f;
    std::string loadedFlexerSourcePath;
    std::array<std::array<float, 4>, 34 * 4> loadedPitchParams;
    loadedPitchParams.fill(opensampl_pitch::defaultControls);
    // Parse the optional automation extension before mutating the active project.
    // Missing extension means an older v30 project with no automation.
    std::vector<InsertAutomationPoint> loadedAutomation;
    std::vector<InsertAutomationClip> loadedAutomationClips;
    std::vector<FlexerEvent> loadedFlexerEvents;
    std::array<opensampl_flexer::Pattern, opensampl_flexer::PatternBank::size> loadedFlexerPatterns {};
    bool hasLoadedFlexerPatterns = false;
    std::vector<FlexerTake> loadedFlexerTakes;
    std::array<opensampl_knob_fx::Setting, opensampl_knob_fx::knobCount> loadedKnobSettings {};
    opensampl_knob_fx::Timeline loadedKnobTakes;
    std::array<int64_t, opensampl_knob_fx::knobCount> loadedKnobParameterEffects {};
    std::array<opensampl_knob_fx::ExternalFx::InsertParameters, opensampl_knob_fx::knobCount>
        loadedKnobParameters {};
    std::vector<opensampl_knob_fx::ExternalFx::SavedChunk> loadedPerformanceChunks;
    std::array<int, arrangerTrackCount> loadedFolderGroups {}, loadedFolderCollapsed {};
    {
        std::string marker;
        if (in >> marker) {
            if (marker != "INSERT_AUTOMATION_V1") return false;
            size_t count = 0;
            if (!(in >> count) || count > 65536) return false;
            loadedAutomation.reserve(count);
            for (size_t i = 0; i < count; ++i) {
                int64_t tick = -1;
                int channel = -1, slot = -1, parameter = -1;
                float value = -1.f;
                if (!(in >> tick >> channel >> slot >> parameter >> value) ||
                    tick < 0 || !validAutomationTarget(channel, slot, parameter) || !std::isfinite(value) ||
                    value < 0.f || value > 1.f) return false;
                loadedAutomation.push_back({tick, static_cast<uint8_t>(channel),
                    static_cast<uint8_t>(slot), static_cast<uint8_t>(parameter), value});
            }
            if (in >> marker) {
                if (marker != "INSERT_AUTOMATION_CLIPS_V1") return false;
                size_t regions = 0;
                if (!(in >> regions) || regions > 65536) return false;
                loadedAutomationClips.reserve(regions);
                for (size_t i = 0; i < regions; ++i) {
                    InsertAutomationClip c;
                    int channel = -1, slot = -1, parameter = -1;
                    if (!(in >> c.id >> c.start >> c.end >> channel >> slot >> parameter) ||
                        !c.id || c.start < 0 || c.end <= c.start ||
                        !validAutomationTarget(channel, slot, parameter)) return false;
                    c.channel = uint8_t(channel); c.slot = uint8_t(slot); c.parameter = uint8_t(parameter);
                    loadedAutomationClips.push_back(c);
                }
                if (in >> marker) {
                    if (marker != "FLEXER_PERFORMANCE_V1") return false;
                    size_t count = 0;
                    if (!(in >> count) || count > 65536) return false;
                    loadedFlexerEvents.reserve(count);
                    for (size_t i = 0; i < count; ++i) {
                        FlexerEvent event;
                        if (!(in >> event.tick >> event.pad >> event.amount) ||
                            event.tick < 0 || event.pad < -2 || event.pad > 127 ||
                            !std::isfinite(event.amount) || event.amount < -1.f ||
                            event.amount > 1.f) return false;
                        loadedFlexerEvents.push_back(event);
                    }
                    if (in >> marker) {
                        if (marker != "FLEXER_TAKES_V1") return false;
                        size_t takeCount = 0;
                        if (!(in >> takeCount) || takeCount > 65536) return false;
                        for (size_t i = 0; i < takeCount; ++i) {
                            FlexerTake take;
                            if (!(in >> take.start >> take.end) ||
                                take.start < 0 || take.end <= take.start) return false;
                            loadedFlexerTakes.push_back(take);
                        }
                        if (in >> marker) {
                            if (marker != "FLEXER_PATTERNS_V1") return false;
                            size_t slotCount = 0;
                            if (!(in >> slotCount) || slotCount != 128) return false;
                            for (auto& slot : loadedFlexerPatterns) {
                                int populated = 0;
                                if (!(in >> populated >> slot.fader) ||
                                    (populated != 0 && populated != 1) || slot.fader > 65535u) return false;
                                slot.populated = populated != 0;
                                for (auto& point : slot.platter)
                                    if (!(in >> point) || !std::isfinite(point) ||
                                        point < -2.2f || point > 2.2f) return false;
                            }
                            hasLoadedFlexerPatterns = true;
                            if (in >> marker) {
                                if (marker == "FLEXER_BYPASS_V1") {
                                    if (!(in >> loadedFlexerBypass) ||
                                        (loadedFlexerBypass != 0 && loadedFlexerBypass != 1)) return false;
                                    marker.clear();
                                    in >> marker;
                                }
                                if (marker == "FLEXER_SETTINGS_V1") {
                                    if (!(in >> loadedFlexerQuantize >> loadedFlexerSourcePad
                                             >> loadedFlexerAmount >> std::quoted(loadedFlexerSourcePath)) ||
                                        (loadedFlexerQuantize != 0 && loadedFlexerQuantize != 1) ||
                                        loadedFlexerSourcePad < -1 || loadedFlexerSourcePad >= 128 ||
                                        (loadedFlexerSourcePad < 0) != loadedFlexerSourcePath.empty() ||
                                        !std::isfinite(loadedFlexerAmount) ||
                                        loadedFlexerAmount < 0.f || loadedFlexerAmount > 1.f) return false;
                                    marker.clear();
                                    in >> marker;
                                }
                                if (marker == "FLEXER_MIX_V1") {
                                    if (!(in >> loadedFlexerMix) || !std::isfinite(loadedFlexerMix) ||
                                        loadedFlexerMix < 0.f || loadedFlexerMix > 1.f) return false;
                                    marker.clear();
                                    in >> marker;
                                }
                                if (marker == "ARRANGER_PITCH_V1") {
                                    size_t count = 0;
                                    if (!(in >> count) ||
                                        count > loadedPitchParams.size()) return false;
                                    std::array<bool, 34 * 4> seen {};
                                    for (size_t i = 0; i < count; ++i) {
                                        size_t id = 0;
                                        if (!(in >> id) || id >= seen.size() || seen[id]) return false;
                                        seen[id] = true;
                                        for (auto& value : loadedPitchParams[id])
                                            if (!(in >> value) || !std::isfinite(value) ||
                                                value < 0.f || value > 1.f) return false;
                                    }
                                    marker.clear();
                                    in >> marker;
                                }
                                if (marker == "PERFORMANCE_INSERTS_V1") {
                                    if (!opensampl_knob_fx::ExternalFx::readPerformanceState(in, loadedPerformanceChunks))
                                        return false;
                                    marker.clear();
                                    in >> marker;
                                }
                                if (marker == "TRACK_FOLDERS_V1") {
                                    for (auto& group : loadedFolderGroups)
                                        if (!(in >> group) || group < 0 || group > arrangerTrackCount) return false;
                                    for (auto& collapsed : loadedFolderCollapsed)
                                        if (!(in >> collapsed) || (collapsed != 0 && collapsed != 1)) return false;
                                    marker.clear();
                                    in >> marker;
                                }
                                if (marker == "KNOB_FX_PARAMETERS_V1") {
                                    for (size_t i = 0; i < loadedKnobParameters.size(); ++i) {
                                        auto& effect = loadedKnobParameterEffects[i];
                                        if (!(in >> effect)) return false;
                                        if (effect == opensampl_knob_fx::Off) continue;
                                        if (effect < opensampl_knob_fx::externalBase ||
                                            effect >= 2 * opensampl_knob_fx::externalBase) return false;
                                        auto& params = loadedKnobParameters[i];
                                        params.edited = true;
                                        for (auto& value : params.values)
                                            if (!(in >> value) || !std::isfinite(value) ||
                                                value < 0.f || value > 1.f) return false;
                                    }
                                    if (!(in >> marker)) return false;
                                }
                                if (!marker.empty()) {
                                    const int savedKnobs = marker == "KNOB_FX_V1" ? 2 :
                                        marker == "KNOB_FX_V2" ? opensampl_knob_fx::knobCount : 0;
                                    if (!opensampl_knob_fx::read(in, loadedKnobSettings, loadedKnobTakes, savedKnobs) ||
                                        (in >> marker)) return false;
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    for (size_t i = 0; i < loadedKnobParameters.size(); ++i)
        if (loadedKnobParameters[i].edited &&
            loadedKnobParameterEffects[i] != loadedKnobSettings[i].effect) return false;
    // Resolve and decode every referenced sample BEFORE touching the live session.
    // Project paths can refer to SD, factory, or internal user storage.
    // Reject missing/undecodable assets rather than silently clearing pads.
    const std::array<juce::File, 4> allowedRoots {{
        sdRoot(),
        juce::File("/content/Samples"),
        juce::File("/data/UserContent/Samples"),
        juce::File("/data/UserContent/Projects")
    }};
    progress(45, "Restoring pad samples");
    std::array<std::shared_ptr<const Sample>, 128> restoredSamples {};
    for (size_t pad = 0; pad < rows.size(); ++pad) {
        if (rows[pad].path.empty()) continue;
        const auto file = resolveProjectMedia(rows[pad].path, projectMediaDirectory);
        bool permitted = false;
        for (const auto& root : allowedRoots)
            if (file.isAChildOf(root)) { permitted = true; break; }
        if (!permitted || !file.existsAsFile()) {
            std::atomic_store(&projectLoadFailure, std::make_shared<const juce::String>(
                "MISSING PAD " + juce::String(int(pad + 1)) + ": " + file.getFileName()));
            std::fprintf(stderr, "OpenSampl: project sample missing or outside allowed roots (pad %zu): %s\n",
                         pad + 1, file.getFullPathName().toRawUTF8());
            return false;
        }
        progress(45 + int((pad * 45) / rows.size()), "Loading pad " + juce::String(int(pad + 1)) + ": " + file.getFileName());
        restoredSamples[pad] = loadProjectPadSample(file, samples);
        if (!restoredSamples[pad]) {
            std::atomic_store(&projectLoadFailure, std::make_shared<const juce::String>(
                "BAD AUDIO PAD " + juce::String(int(pad + 1)) + ": " + file.getFileName()));
            std::fprintf(stderr, "OpenSampl: project sample decode failed (pad %zu): %s\n",
                         pad + 1, file.getFullPathName().toRawUTF8());
            return false;
        }
    }
    // A scratch source can belong to a different sequence or to a pad
    // whose assignment changed after the sample was selected.
    std::shared_ptr<const Sample> restoredScratchSample;
    if (!loadedFlexerSourcePath.empty()) {
        const auto source = resolveProjectMedia(loadedFlexerSourcePath, projectMediaDirectory);
        const bool permitted = std::any_of(allowedRoots.begin(), allowedRoots.end(),
            [&source](const juce::File& root) { return source.isAChildOf(root); });
        if (permitted && source.existsAsFile()) {
            restoredScratchSample = loadProjectPadSample(source, samples);
        }
        if (!restoredScratchSample || restoredScratchSample->frames() < 4) {
            std::atomic_store(&projectLoadFailure, std::make_shared<const juce::String>(
                "FLEXER SAMPLE UNAVAILABLE: " + source.getFileName()));
            return false;
        }
    }
    xlandDiscard = true;
    progress(92, "Restoring project state");
    {
        std::lock_guard<std::recursive_mutex> guard(insertAutomationMutex);
        lyricsEditor.reset(std::move(loadedLyrics));
        swingPercent.store(loadedSwing);
        arrangerMarkers = std::move(loadedMarkers);
        timingEditor = TimingEditor::Closed;
        lyricsOpen = false;
        lyricsReadMode = false;
        lyricsVocalReady = false;
        arrangerSeekTick.store(-1);
        arrangerVocalStartTick.store(-1);
        lyricsScroll = 0;
    }
    playing.store(false);
    recording.store(false);
    stopGeneration.fetch_add(1, std::memory_order_release);
    metronomeEnabled.store(loadedMetronome != 0);
    countInEnabled.store(loadedCountIn != 0);
    fullLevelEnabled.store(loadedFullLevel != 0);
    noteRepeatDivision.store(loadedRepeat > 0 ? loadedRepeat : 16);
    noteRepeatLatched.store(false);
    manualArrangerRecordSequence = -1;
    if (loadedInputSource >= 0) arrangerInputSourceRequest.store(loadedInputSource);
    routedInputTake.store(0);
    routedInputRead.store(routedInputWrite.load(std::memory_order_acquire), std::memory_order_release);
    routedInputNotes.clear();
    routedInputClips.fill({});
    levelsMode.store(loadedLevelsMode);
    levelsSourcePad.store(loadedLevelsPad);
    levelsRoot.store(loadedRoot);
    levelsMinor.store(loadedMinor != 0);
    levelsScale.store(loadedLevelsScale);
    levelsPitchScale.store(loadedPitchScale);
    levelsOctave.store(loadedOctave);
    progressionGenre.store(loadedGenre);
    progressionIndex.store(loadedProgression);
    progressionStrumDown.store(loadedStrumDown != 0);
    progressionStrum.store(loadedStrum);
    for (size_t pad = 0; pad < slots.size(); ++pad) {
        solo[pad].store(loadedPadSolo[pad] != 0);
        auto& slot = slots[pad];
        const auto& row = rows[pad];
        std::atomic_store(&slot.sample, restoredSamples[pad]);
        std::atomic_store(&slot.keygroup, std::shared_ptr<const KeygroupProgram>{});
        std::atomic_store(&slot.layers, std::shared_ptr<const PadLayers>{});
        slot.start.store(row.start); slot.end.store(row.end);
        slot.gain.store(row.gain); slot.pan.store(row.pan); slot.pitch.store(row.pitch);
        slot.gated.store(row.gated != 0); slot.muted.store(row.muted != 0); slot.mono.store(false);
        slot.reverse.store(row.reverse != 0); slot.loop.store(row.loop != 0);
        slot.attack.store(row.attack); slot.decay.store(row.decay); slot.sustain.store(row.sustain); slot.release.store(row.release);
        slot.eqLow.store(row.eqLow); slot.eqMid.store(row.eqMid); slot.eqHigh.store(row.eqHigh);
        slot.modRate.store(row.modRate); slot.modDepth.store(row.modDepth);
        slot.modShape.store(0); slot.modTarget.store(0);
        slot.modDivision.store(0); slot.modFree.store(false); slot.stretch.store(row.stretch);
        slot.chopCount.store(row.chopCount); slot.zoom.store(row.zoom); slot.fineTune.store(row.fineTune);
        slot.chopMarker.store(row.chopMarker);
        slot.muteGroup.store(0); slot.linkedPad.store(-1); slot.stretchValues = defaultStretchValues;
        slot.fadeIn.store(0.f); slot.fadeOut.store(0.f);
        slot.articulation.store(0); slot.articulationRate.store(3); slot.articulationHits.store(3);
        for (auto& mask : slot.muteTargets) mask.store(0);
        std::atomic_store(&sampleEq6Profiles[size_t(&slot - slots.data())], std::shared_ptr<const opensampl_input_fx::PadEq6>{});
        slot.drumIcon.store(0);
        slot.padColour.store(0);
        slot.portamentoMs.store(0);
        for(int i=0;i<=16;++i) slot.chopPositions[size_t(i)].store(version>=10 ? row.chopPositions[size_t(i)] : float(i)/float(row.chopCount));
    }
    for (size_t i = 0; i < loadedInstruments.size(); ++i)
        std::atomic_store(&sequenceInstruments[i], std::move(loadedInstruments[i]));
    instrumentPage.store(0);
    arrangerRecordWet.store(loadedRecordWet!=0);
    arrangerInputGain.store(loadedInputGain);
    arrangerInputPan.store(loadedInputPan);
    // Monitoring always starts disabled on project load to prevent unexpected feedback.
    arrangerInputMonitor.store(false);
    arrangerInputMute.store(loadedInputMute!=0);
    arrangerMasterGain.store(loadedMasterGain);
    resetInputInserts(); // Also initializes the unused extra slots in old projects.
    for (size_t fx=0; fx<loadedInputFx.size(); ++fx) {
        arrangerInputFxType[fx].store(loadedInputFx[fx].type);
        arrangerInputFxAmount[fx].store(loadedInputFx[fx].amount);
        arrangerInputFxMix[fx].store(loadedInputFx[fx].mix);
        arrangerInputFxBypass[fx].store(loadedInputFx[fx].bypass!=0);
    }
    for (size_t ch=0;ch<33;++ch) for (size_t fx=0;fx<4;++fx) {
        const auto& row=loadedChannelFx[ch][fx];
        arrangerChannelFxType[ch][fx].store(row.type);
        arrangerChannelFxAmount[ch][fx].store(row.amount);
        arrangerChannelFxMix[ch][fx].store(row.mix);
        arrangerChannelFxBypass[ch][fx].store(row.bypass!=0);
    }
    for (size_t ch=0;ch<routing::legacyFxChannels;++ch)
        for (size_t fx=0;fx<4;++fx)
            for (size_t param=0;param<5;++param)
                arrangerCompressorParams[ch][fx][param].store(
                    version >= 25 ? loadedCompressorParams[ch][fx][param] : 0.5f);
    for (size_t ch=0;ch<routing::legacyFxChannels;++ch)
        for (size_t fx=0;fx<4;++fx)
            for (size_t param=0;param<3;++param)
                arrangerTimeFxParams[ch][fx][param].store(
                    version >= 26 ? loadedTimeFxParams[ch][fx][param] : 0.5f);
    for (size_t ch = 0; ch < routing::legacyFxChannels; ++ch)
        for (size_t fx = 0; fx < opensampl_input_fx::trackSlots; ++fx)
            for (size_t param = 0; param < loadedPitchParams[ch * 4 + fx].size(); ++param)
                arrangerPitchParams[ch][fx][param].store(loadedPitchParams[ch * 4 + fx][param]);
    // A project predating Arranger EQ6 uses the same neutral Pad EQ6 defaults.
    const float eq6DefaultFrequencies[6]={80,220,600,1700,4700,12000};
    for (size_t ch=0;ch<34;++ch) for (size_t fx=0;fx<4;++fx) for (size_t k=0;k<20;++k) {
        const float neutral = k>=18 ? 0.0f : k%3==0 ?
            std::log(eq6DefaultFrequencies[k/3]/30.0f)/std::log(600.0f) :
            k%3==1 ? 0.5f : 0.4f;
        arrangerEq6Params[ch][fx][k].store(version>=27 ? loadedArrangerEq6[ch][fx][k] : neutral);
    }
    if (version >= 31) {
        for (size_t index = 0; index < extendedInput.size(); ++index) {
            const size_t fx = opensampl_input_fx::trackSlots + index;
            const auto& params = extendedInput[index];
            const auto restore = [](auto& dest, const auto& values) {
                for (size_t i = 0; i < values.size(); ++i) dest[i].store(values[i]);
            };
            restore(arrangerCompressorParams[33][fx], params.compressor);
            restore(arrangerTimeFxParams[33][fx], params.time);
            restore(arrangerEq6Params[33][fx], params.eq);
            restore(arrangerPitchParams[33][fx], params.pitch);
        }
    }
    for (size_t ch = 0; ch < loadedAdvancedFx.size(); ++ch)
        for (int fx = 0; fx < legacyArrangerSlotCount(ch == 33); ++fx)
            for (size_t p = 0; p < opensampl_fx::advancedControlCount; ++p)
                arrangerAdvancedParams[ch][size_t(fx)][p].store(loadedAdvancedFx[ch][size_t(fx)][p]);
    if (version >= 41) applyArrangerRouting(loadedRouting);
    else resetArrangerRouting();
    restoreExtendedArrangerInserts(extendedArrangerInserts);
    // Older projects have no insert block; initialize their inserts to defaults.
    for (size_t pad=0; pad<128; ++pad) for (size_t fx=0; fx<padInsertSlots; ++fx) {
        const auto& row = loadedInserts[pad][fx];
        insertEnabled[pad][fx].store(version >= 18 && row.enabled != 0);
        insertType[pad][fx].store(version >= 18 ? row.type : 0);
        insertAmount[pad][fx].store(version >= 18 ? row.amount : .5f);
        insertMix[pad][fx].store(version >= 18 ? row.mix : 1.0f);
        insertPresetIndex[pad][fx].store(version >= 18 ? row.preset : -1);
        for (size_t i=0;i<6;++i) insertExtra[pad][fx][i].store(version >= 18 ? row.extra[i] : .5f);
        for (size_t i=0;i<20;++i) if (version >= 18) eq6Params[pad][fx][i].store(row.eq[i]);
    }
    for (size_t pattern = 0; pattern < 128; ++pattern)
        for (size_t pad = 0; pad < 128; ++pad)
            for (size_t step = 0; step < 16; ++step)
                patterns[pattern][pad][step].store(loaded[pattern][pad][step]);
    {
        std::lock_guard<std::mutex> lock(editMutex);
        undoSteps.clear(); redoSteps.clear();
        pianoPadPickerOpen.store(false);
        pianoVisiblePads.reset();
        midiEditor.notes = std::move(loadedMidi);
        midiEditor.nextId = int(midiEditor.notes.size()) + 1;
        setRecordGridTicks(loadedQuantize);
        lastRecordGridTicks = loadedLastDivision;
        recordQuantizeEnabled.store(loadedRecordQuantize != 0);
        midiEditor.key = loadedKey;
        midiEditor.scale = static_cast<midi_grid::Scale>(loadedScale);
        midiEditor.undoStack.clear(); midiEditor.redoStack.clear();
        publishMidi();
    }
    for (int i=0;i<128;++i) {
        sequenceBars[size_t(i)].store(loadedBars[size_t(i)]);
        sequenceTempo[size_t(i)].store(std::round(loadedSequenceTempo[size_t(i)] * 100.f) / 100.f);
        sequenceMeter[size_t(i)].store(loadedSequenceMeter[size_t(i)]);
        sequenceCreated[size_t(i)].store(loadedCreated[size_t(i)] != 0);
    }
    if (version < 19) {
        for (int i=0; i<8; ++i) {
            bool used = i == chosen;
            for (const auto& note : midiEditor.notes) if (note.pattern == i) { used = true; break; }
            if (!used) for (const auto& lane : patterns[size_t(i)]) {
                for (const auto& step : lane) if (step.load() != 0) { used = true; break; }
                if (used) break;
            }
            sequenceCreated[size_t(i)].store(used);
        }
    }
    for (auto& kit : sequenceKits) kit.reset();
    for (auto& snapshot : playbackSoundKits) std::atomic_store(&snapshot, std::shared_ptr<const SoundKit>{});
    for (auto& snapshot : playbackInsertKits) std::atomic_store(&snapshot, std::shared_ptr<const InsertKit>{});
    for (auto& kit : sequenceInsertKits) kit.reset();
    if (version >= 28) {
        sequenceKits = std::move(loadedKits);
        if (version >= 29) sequenceInsertKits = std::move(loadedInsertKits);
        for (int sequence=0;sequence<128;++sequence) publishSequenceSoundKit(sequence);
        restoreSoundKit(chosen);
    } else {
        // Pre-v28 projects saved one shared pad setup, not per-sequence kits.
        // Preserve that original setup for every existing sequence when loading.
        // Otherwise the legacy Arranger sees null snapshots and goes silent;
        // allowing a live-pad fallback instead would play newly assigned chops.
        captureSoundKit(chosen);
        for (int sequence = 0; sequence < 128; ++sequence) {
            if (sequence == chosen || !sequenceCreated[size_t(sequence)].load()) continue;
            sequenceKits[size_t(sequence)] = std::make_unique<SoundKit>(*sequenceKits[size_t(chosen)]);
            if (sequenceInsertKits[size_t(chosen)])
                sequenceInsertKits[size_t(sequence)] = std::make_unique<InsertKit>(*sequenceInsertKits[size_t(chosen)]);
            publishSequenceSoundKit(sequence);
        }
    }
    resetMotherDucky();
    padMuteTargetsOpen.store(false);
    sampleEditToolsOpen.store(false);
    motherDuckySource.store(duckSource);
    motherDuckyTrackTargets.store(duckTrackTargets);
    motherDuckyEnabled.store(duckEnabled != 0);
    motherDuckyDepth.store(duckDepth);
    motherDuckyAttack.store(duckAttack);
    motherDuckyRelease.store(duckRelease);
    motherDuckyColor.store(duckColor);
    for (size_t i = 0; i < duckTargets.size(); ++i) motherDuckyTargets[i].store(duckTargets[i]);
    projectMeter.store(loadedProjectMeter);
    bpm.store(std::round(tempo * 100.f) / 100.f); activePattern.store(chosen); activeBank.store(loadedBank);
    // The saved bank can be empty even though the chosen sequence has sounds.
    // Keep the bank when populated; otherwise show the first populated bank.
    if (sequenceKits[size_t(chosen)]) {
        const auto& kit = *sequenceKits[size_t(chosen)];
        bool occupied = false;
        for (int p=loadedBank*16; p<(loadedBank+1)*16; ++p)
            occupied |= bool(kit[size_t(p)].sample);
        if (!occupied) for (int b=0;b<8;++b) {
            bool found=false;
            for (int p=b*16;p<(b+1)*16;++p) found |= bool(kit[size_t(p)].sample);
            if (found) { activeBank.store(b); break; }
        }
    }
    selectedPad.store(activeBank.load()*16); currentStep.store(0);
    classicSong = std::move(loadedClassicSong);
    classicSongOpen.store(false);
    classicSongRow = 0;
    std::atomic_store(&classicSongPlayback, decltype(classicSongPlayback){});
    songMode.store(loadedSongMode != 0); songLength.store(loadedLength);
    songPosition.store(0); drive.store(loadedDrive); cutoff.store(loadedCutoff);
    for (int i = 0; i < 16; ++i) song[size_t(i)].store(uint8_t(loadedSong[size_t(i)]));
    if (hasLoadedFlexerPatterns) {
        for (size_t i = 0; i < loadedFlexerPatterns.size(); ++i)
            opensampl_flexer::flexerPatterns.replace(i, loadedFlexerPatterns[i]);
    }
    flexerBypassed.store(loadedFlexerBypass != 0, std::memory_order_release);
    flexerQuantize.store(loadedFlexerQuantize != 0, std::memory_order_release);
    flexerWet.store(loadedFlexerAmount, std::memory_order_release);
    arrangerFlexerMix.store(loadedFlexerMix);
    std::atomic_store(&flexerScratchSample, restoredScratchSample);
    flexerScratchSourcePad = loadedFlexerSourcePad;
    flexerSampleMode.store(restoredScratchSample != nullptr, std::memory_order_release);
    flexerPad.store(-1, std::memory_order_release);
    flexerQueuedPad.store(-1, std::memory_order_release);
    flexerQueuedTick.store(-1, std::memory_order_release);
    flexerActiveLivePad = -1;
    flexerEvents = std::move(loadedFlexerEvents);
    flexerTakes = std::move(loadedFlexerTakes);
    // Older Stage 39 projects have events but no explicit clip metadata.
    if (flexerTakes.empty() && !flexerEvents.empty()) {
        int64_t lo = flexerEvents.front().tick, hi = lo;
        for (const auto& e : flexerEvents) { lo = std::min(lo,e.tick); hi = std::max(hi,e.tick); }
        flexerTakes.push_back({lo,hi+1});
    }
    flexerSelectedTake = flexerTakes.empty() ? -1 : 0;
    flexerClipDeleteConfirm = false;
    flexerRecordingStartTick = -1;
    flexerLastRecordTick = -1;
    flexerPerformanceRecording = false;
    flexerLastPlaybackTick = -1;
    resetKnobFx();
    for (size_t i = 0; i < loadedKnobSettings.size(); ++i) {
        knobFxParameters[i].store(loadedKnobSettings[i].effect, loadedKnobParameters[i]);
        knobFxSettings[i].store(loadedKnobSettings[i].packed());
    }
    knobFxParamEditing.store(false);
    publishKnobFx(std::move(loadedKnobTakes));
    externalKnobFx.restorePerformanceState(std::move(loadedPerformanceChunks));
    insertAutomationPoints = std::move(loadedAutomation);
    insertAutomationClips = std::move(loadedAutomationClips);
    nextInsertAutomationClipId = 1;
    for (const auto& c : insertAutomationClips)
        nextInsertAutomationClipId = std::max(nextInsertAutomationClipId, c.id + 1);
    selectedInsertAutomationClip = 0;
    automationTakeFirstClipId = nextInsertAutomationClipId;
    // Older projects contain automation points without clip metadata.
    // Reconstruct one region per track/slot/parameter for editing.
    if (insertAutomationClips.empty()) {
        for (const auto& point : insertAutomationPoints) {
            auto it = std::find_if(insertAutomationClips.begin(), insertAutomationClips.end(),
                [&](const InsertAutomationClip& c) { return c.channel == point.channel &&
                    c.slot == point.slot && c.parameter == point.parameter; });
            if (it == insertAutomationClips.end())
                insertAutomationClips.push_back({nextInsertAutomationClipId++, point.tick,
                    point.tick + 1, point.channel, point.slot, point.parameter});
            else { it->start = std::min(it->start, point.tick); it->end = std::max(it->end, point.tick + 1); }
        }
    }
    insertAutomationArmed = false;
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
    assignedChopSamples = std::move(loadedAssignedChops);
    savedManualChops = std::move(loadedManualChops);
    playlist = std::move(loadedPlaylist); playlistMode.store(page.load() == 7 || (page.load() == 3 && arrangerMixerOpen.load())); arrangerLoopEnabled.store(loadedLoopEnabled); arrangerLoopStartBar.store(loadedLoopStartBar); arrangerLoopBars.store(loadedLoopBars); arrangerLoopEditing.store(false); arrangerFollowPlayhead.store(true); arrangerFollowK2Last = -1;
    for (size_t i = 0; i < playlistTrackTypes.size(); ++i)
        playlistTrackTypes[i].store(loadedTrackTypes[i]);
    for (size_t i=0; i<playlistTrackColors.size(); ++i)
        playlistTrackColors[i].store(loadedTrackColors[i]);
    for (size_t i = 0; i < arrangerFolderGroups.size(); ++i) {
        arrangerFolderGroups[i].store(loadedFolderGroups[i]);
        arrangerFolderCollapsed[i].store(loadedFolderCollapsed[i] != 0);
    }
    for (size_t i=0;i<playlistTrackTypes.size();++i) {
        arrangerGain[i].store(loadedMixer[i].gain);
        arrangerPan[i].store(loadedMixer[i].pan);
        arrangerMuted[i].store(loadedMixer[i].mute!=0);
        arrangerTrackMidi[i].store(loadedMidiRoutes[i]);
        arrangerTrackMidiInput[i].store(loadedMidiInputs[i]);
        arrangerTrackMidiSource[i].store(loadedMidiSources[i]);
        arrangerTrackMidiArmed[i].store(false);
        arrangerSolo[i].store(loadedMixer[i].solo!=0);
    }
    playlistTrackTypeEditing.store(false);
    mouseDrag.reset();
    sectionEditorOpen = false;
    closeArrangerMultiCopy();
    playlistSelected.store(0); playlistMoving.store(false); playlistFineOffset.store(0); playlistCursorBar.store(0); playlistTrack.store(0);
    publishPlaylist();
    clearEditHistory();
    clearPadLfoClocks.store(true, std::memory_order_release);
    drumIconPickerOpen = false;
    markProjectClean();
    progress(100, "Project ready");
    return true;
}
