// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/arrangement_midi_extract.h"
#include "opensampl/arrangement_transport.h"
#include "opensampl/instrument_library.h"
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>

namespace studio {
using namespace opensampl_arrangement;
using Kits = DrumRenderer::SourceKitMap;

struct SavedPad {
    std::string path;
    DrumSample settings;
    bool muted = false;
    int linked = -1;
};

struct SequenceData {
    std::array<int,128> bars{}, meters{};
    std::array<Track,32> mixer{};
    std::array<std::array<int,4>,33> inserts{};
    std::array<std::optional<triad3::Patch>,128> patches;
    std::array<bool,128> xland{};
    std::array<std::vector<SavedPad>,128> pads;
    std::vector<midi_grid::Note> notes;
    int swing = 50;
};

inline void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

inline SavedPad readPad(std::istream& in, int version) {
    SavedPad pad;
    auto& p = pad.settings;
    float zoom, fine, ignored;
    int pitch, chops, marker, gated, muted, reversed, loop, icon;
    require(bool(in >> std::quoted(pad.path) >> p.start >> p.end >> p.gain >> p.pan
        >> p.attack >> p.decay >> p.sustain >> p.release >> p.eqLow >> p.eqMid >> p.eqHigh
        >> p.modRate >> p.modDepth >> zoom >> fine >> p.speed >> pitch
        >> chops >> marker >> gated >> muted >> reversed >> loop), "Invalid sequence pad");
    p.semitones = float(pitch) + fine / 100.f;
    p.reverse = reversed != 0;
    p.loop = loop != 0;
    pad.muted = muted != 0;
    for (int i = 0; i < 17; ++i) require(bool(in >> ignored), "Invalid chop markers");
    if (version >= 34) require(bool(in >> p.muteGroup), "Invalid mute group");
    if (version >= 42) require(bool(in >> icon), "Invalid pad icon");
    if (version >= 45) require(bool(in >> pad.linked) && pad.linked >= -1 && pad.linked < 128, "Invalid pad link");
    if (version >= 46) {
        int hasEq;
        require(bool(in >> hasEq) && (hasEq == 0 || hasEq == 1), "Invalid pad EQ");
        if (hasEq) {
            std::array<float,20> parameters{};
            for (auto& value : parameters)
                require(bool(in >> value) && value >= 0 && value <= 1, "Invalid pad EQ");
            p.eq6 = std::make_shared<const opensampl_input_fx::PadEq6>(parameters, 44100.f);
        }
        for (int i = 0; i < 4; ++i) require(bool(in >> ignored), "Invalid stretch settings");
    }
    if (version >= 48)
        require(bool(in >> p.fadeIn >> p.fadeOut >> p.muteTargets[0] >> p.muteTargets[1]
            >> p.articulation >> p.articulationRate >> p.articulationHits), "Invalid pad performance");
    if (version >= 53) require(bool(in >> p.mono), "Invalid pad voice mode");
    return pad;
}

inline SequenceData readSequences(const std::filesystem::path& path, int version) {
    require(version >= 28, "Sequence playback requires a project with saved sequence kits");
    std::ifstream in(path);
    SequenceData data;
    std::string line;
    std::string magic;
    int fileVersion, tempo, active, bank;
    require(bool(in >> magic >> fileVersion >> tempo >> active >> bank) &&
            magic == "OPENSAMPL" && fileVersion == version, "Invalid project header");
    for (auto& bars : data.bars)
        require(bool(in >> bars) && bars >= 1 && bars <= 256, "Invalid sequence length");
    bool sawNotes = false, sawKits = false;
    while (std::getline(in, line)) {
        if (line.rfind("MIDI ", 0) == 0) {
            std::istringstream header(line.substr(5));
            size_t count;
            require(bool(header >> count) && count <= 262144, "Invalid MIDI count");
            for (size_t i = 0; i < count; ++i) {
                midi_grid::Note n;
                require(bool(in >> n.lane >> n.pitch >> n.start >> n.length >> n.velocity
                                >> n.pattern >> n.fine >> n.durationMicro) &&
                    n.pattern >= 0 && n.pattern < 128 && n.lane >= 0 && n.lane < 128 &&
                    n.fine >= 0 && n.fine < 16 && n.start >= 0 &&
                    n.start < midi_grid::max_record_microticks / 16 && n.length > 0 &&
                    n.length <= midi_grid::max_record_microticks / 16 &&
                    n.durationMicro >= 0 && n.durationMicro <= midi_grid::max_record_microticks,
                    "Invalid MIDI note");
                if (version >= 54) require(bool(in >> n.pan) && n.pan >= -100 && n.pan <= 100, "Invalid note pan");
                data.notes.push_back(n);
            }
            sawNotes = true;
        } else if (line == "SEQUENCE_KITS_V28") {
            for (auto& kit : data.pads) {
                bool present;
                require(bool(in >> present), "Invalid kit marker");
                if (present) for (int pad = 0; pad < 128; ++pad) kit.push_back(readPad(in, version));
            }
            sawKits = true;
        } else if (line == "SEQUENCE_INSTRUMENTS_V33") {
            for (size_t i = 0; i < data.patches.size(); ++i) {
                int type;
                require(bool(in >> type) && type >= 0 && type < 6, "Invalid sequence instrument");
                if (type == 0) continue;
                opensampl_instruments::Assignment patch;
                patch.type = opensampl_instruments::Instrument(type);
                require(bool(in >> patch.presetIndex), "Invalid instrument preset");
                for (auto& knob : patch.controls)
                    require(bool(in >> knob) && knob >= 0 && knob <= 1, "Invalid instrument control");
                if (patch.type == opensampl_instruments::Instrument::XLand) data.xland[i] = true;
                else {
                    patch.updatePatch();
                    data.patches[i] = patch.patch;
                }
            }
        } else if (line == "SEQUENCE_TIMING_V1") {
            int tempo;
            for (auto& meter : data.meters)
                require(bool(in >> tempo >> meter) && meter >= 0 && meter <= 8, "Invalid sequence meter");
        } else if (line == "ARRANGER_INSERTS_V24") {
            for (auto& channel : data.inserts) for (auto& type : channel) {
                float amount, mix;
                bool bypass;
                require(bool(in >> type >> amount >> mix >> bypass), "Invalid arrangement inserts");
                if (bypass) type = 0;
            }
        } else if (line == "ARRANGER_MIXER_V21") {
            for (auto& track : data.mixer)
                require(bool(in >> track.gain >> track.pan >> track.mute >> track.solo), "Invalid track mixer");
        } else if (line.rfind("SWING_V1 ", 0) == 0) {
            std::istringstream swing(line.substr(9));
            require(bool(swing >> data.swing) && data.swing >= 50 && data.swing <= 75, "Invalid swing");
        }
    }
    require(sawNotes && sawKits, "Project sequence data is incomplete");
    return data;
}
}
