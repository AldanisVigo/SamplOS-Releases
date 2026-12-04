// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Native Triad-3 event-to-audio bridge. Owned by the audio thread.
// This is independent of the legacy sampler callback until the transport is integrated.
#include "opensampl/arrangement_scheduler.h"
#include "opensampl/triad3_engine.h"
#include <array>
#include <algorithm>
#include <cmath>
#include <functional>
#include <string>
#include <vector>

namespace opensampl_arrangement {
class InstrumentRenderer {
public:
    static constexpr int maxTracks = 64;
    void setSampleRate(float sr) {
        sampleRate = std::max(8000.f, sr);
        for (auto& e : engines) e.setSampleRate(sampleRate);
        for (auto& source : sources) source.engine.setSampleRate(sampleRate);
    }
    void reset() {
        for (auto& e : engines) e.allNotesOff();
        for (auto& source : sources) source.engine.allNotesOff();
    }
    // Register immutable sequence patches before offline rendering begins.
    void addSourceInstrument(int track, const std::string& id, const triad3::Patch& patch) {
        if (std::any_of(sources.begin(), sources.end(), [&](const auto& source) {
            return source.track == track && source.id == id;
        })) return;
        auto& source = sources.emplace_back();
        source.track = track;
        source.id = id;
        source.engine.setSampleRate(sampleRate);
        source.engine.patch = patch;
    }
    void addExternalSource(int track, const std::string& id,
                           std::function<void(int, int)> note,
                           std::function<void(float&, float&)> render) {
        if (std::any_of(sources.begin(), sources.end(), [&](const auto& source) {
            return source.track == track && source.id == id;
        })) return;
        auto& source = sources.emplace_back();
        source.track = track;
        source.id = id;
        source.note = std::move(note);
        source.render = std::move(render);
    }
    // Dispatch on the audio thread at the precise sample boundary determined by the host.
    // CLAP tracks are intentionally ignored until a real host is implemented.
    void dispatch(const Arrangement& arrangement, const Event& event) {
        const Track* track = arrangement.track(event.trackId);
        if (!track || track->id < 0 || track->id >= maxTracks ||
            (track->type != TrackType::Mixed && (track->type != TrackType::Instrument ||
             track->instrument != InstrumentType::Triad3))) return;
        auto* engine = &engines[size_t(track->id)];
        if (event.source)
            for (auto& source : sources)
                if (source.track == track->id && source.id == event.source) {
                    if (source.note) {
                        if (event.kind == EventKind::NoteOn) source.note(event.pitch, event.velocity);
                        else if (event.kind == EventKind::NoteOff) source.note(event.pitch, 0);
                        return;
                    }
                    engine = &source.engine;
                    break;
                }
        if (track->type == TrackType::Mixed && engine == &engines[size_t(track->id)]) return;
        if (event.kind == EventKind::NoteOn) {
            if (engine->patch.bassDrum.enabled)
                for (auto& source : sources)
                    if (source.track == track->id && &source.engine != engine && source.engine.patch.bassDrum.enabled)
                        source.engine.allNotesOff();
            engine->noteOn(event.pitch, std::clamp(event.velocity / 127.f, 0.f, 1.f));
        } else if (event.kind == EventKind::NoteOff)
            engine->noteOff(event.pitch);
    }
    // Isolated per-track stereo buses; caller supplies 64 zeroed stereo pairs.
    // Muted voices still advance to keep envelope timing deterministic.
    void nextBuses(const Arrangement& arrangement, std::array<std::array<float,2>,64>& buses,
                   const std::array<float,64>* gains=nullptr) {
        for (const auto& t : arrangement.tracks) {
            if (t.id < 0 || t.id >= maxTracks ||
                (t.type != TrackType::Mixed && (t.type != TrackType::Instrument ||
                 t.instrument != InstrumentType::Triad3))) continue;
            float sample = engines[size_t(t.id)].next(), left = 0.f, right = 0.f;
            for (auto& source : sources) {
                if (source.track != t.id) continue;
                if (source.render) {
                    float l = 0.f, r = 0.f;
                    source.render(l, r);
                    left += l;
                    right += r;
                } else if (source.engine.activeVoices() != 0) sample += source.engine.next();
            }
            const float gain = std::clamp(t.gain * (gains ? (*gains)[size_t(t.id)] : 1.f), 0.f, 8.f);
            const float pan = std::clamp(t.pan, -1.f, 1.f);
            buses[size_t(t.id)][0] += (sample + left) * gain * std::sqrt((1.f - pan) * .5f);
            buses[size_t(t.id)][1] += (sample + right) * gain * std::sqrt((1.f + pan) * .5f);
        }
    }
    void next(const Arrangement& arrangement, float& left, float& right, const std::array<float,64>* gains=nullptr) {
        std::array<std::array<float,2>,64> buses{};
        nextBuses(arrangement,buses,gains);
        for (const auto& bus:buses) { left+=bus[0]; right+=bus[1]; }
    }
    triad3::Engine& engine(int trackId) { return engines.at(size_t(trackId)); }
private:
    struct SourceInstrument {
        int track = -1;
        std::string id;
        triad3::Engine engine;
        std::function<void(int, int)> note;
        std::function<void(float&, float&)> render;
    };
    std::vector<SourceInstrument> sources;
    float sampleRate = 48000.f;
    std::array<triad3::Engine, maxTracks> engines {};
};
} // namespace opensampl_arrangement
