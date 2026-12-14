// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "opensampl/sample_lfo.h"
#include "opensampl/arranger_input_fx.h"
#include "opensampl/mute_group.h"
#include "opensampl/sample_pad_playback.h"
#include <charconv>
#include <string_view>
// Host-side drum voice renderer for typed arrangement patterns.
// All samples must be loaded before render(); no disk I/O on the render path.
#include "opensampl/arrangement_scheduler.h"
#include <array>
#include <map>
#include <string>
#include <tuple>
#include <memory>
#include <vector>
#include <cmath>
namespace opensampl_arrangement {
struct DrumSample {
    int sourcePad=-1; // Original pad identity; -1 for non-pad samples.
    int sourcePattern=-1; // Typed pattern index; -1 for legacy/live samples.
    int sampleRate=48000;
    std::vector<float> stereo;
    float start=0.f, end=1.f, gain=1.f, pan=0.f;
    float semitones=0.f, speed=1.f;
    float attack=0.005f, decay=0.12f, sustain=0.8f, release=0.12f;
    float eqLow=0.f, eqMid=0.f, eqHigh=0.f; // dB, legacy pad EQ
    float modRate=2.f, modDepth=0.f;
    int modShape=0, modTarget=0, modDivision=0;
    bool modFree=false;
    bool reverse=false, loop=false, mono=false;
    int muteGroup=0;
    float fadeIn=0.f, fadeOut=0.f;
    std::array<uint64_t, 2> muteTargets {};
    int articulation=0, articulationRate=3, articulationHits=3;
    std::shared_ptr<const opensampl_input_fx::PadEq6> eq6;
};
class DrumRenderer {
public:
    // Optional allocation-free per-voice pad stage. Called before track summation.
    // The callback must be real-time safe; persistent FX tails require a later bus stage.
    using PadVoiceProcessor = void (*)(void*, int, int, float&, float&);
    void setPadVoiceProcessor(PadVoiceProcessor fn, void* context=nullptr) noexcept {
        padVoiceProcessor=fn; padVoiceContext=context;
    }
    // Optional persistent pad/track bus stage. Runs once per active pad/track
    // per frame, including silent frames for FX tails. No allocations in nextBuses.
    using PadBusProcessor = void (*)(void*, int, int, float&, float&);
    using SourcePadBusProcessor = void (*)(void*, int, int, int, float&, float&);
    void setSourcePadBusProcessor(SourcePadBusProcessor fn, void* context=nullptr) noexcept {
        sourcePadBusProcessor=fn; sourcePadBusContext=context; clearPadBusTails();
    }
    void setPadBusProcessor(PadBusProcessor fn, void* context=nullptr) noexcept {
        if (padBusProcessor != fn || padBusContext != context) clearPadBusTails();
        padBusProcessor=fn; padBusContext=context;
    }
    // Optional bounded silence retirement. Zero keeps the legacy persistent-tail policy.
    void setPadBusSilenceRetirement(size_t frames, float threshold=1e-6f) noexcept {
        silenceRetirementFrames=frames; silenceThreshold=std::max(0.f,threshold);
    }
    void clearPadBusTails() noexcept {
        for (size_t i=0;i<activePadBusCount;++i) {
            const size_t index=activePadBusIndices[i];
            padBusActive[index]=false; padBusSilentFrames[index]=0;
        }
        activePadBusCount=0;
    }
private:
    static constexpr size_t padCount=128, trackCount=64, sourceCount=9;
    // Source slot zero is legacy; slots 1..8 are pattern-1..pattern-8.
    static constexpr size_t busCount=padCount*trackCount*sourceCount;
    static size_t busIndex(int source,int track,int pad) noexcept {
        return (size_t(source+1)*trackCount+size_t(track))*padCount+size_t(pad);
    }
    SourcePadBusProcessor sourcePadBusProcessor=nullptr;
    void* sourcePadBusContext=nullptr;
    PadBusProcessor padBusProcessor=nullptr;
    void* padBusContext=nullptr;
    std::array<std::array<float,2>,busCount> padBusSamples{};
    std::array<bool,busCount> padBusActive{};
    std::array<size_t,busCount> activePadBusIndices{};
    size_t activePadBusCount=0;
    std::array<size_t,busCount> padBusSilentFrames{};
    size_t silenceRetirementFrames=0;
    float silenceThreshold=1e-6f;
    PadVoiceProcessor padVoiceProcessor=nullptr;
    void* padVoiceContext=nullptr;
public:
    static constexpr size_t maxVoices=32;
    void setSampleRate(int rate) {
        outputRate = std::max(8000, rate);
        eqLowCoeff = std::min(1.f, 1570.8f / float(outputRate));
        eqHighCoeff = std::min(1.f, 21991.1f / float(outputRate));
    }
    void assign(int trackId,int pitch,std::shared_ptr<const DrumSample> sample) {
        if(trackId>=0 && trackId<64 && pitch>=0 && pitch<128) kits[{trackId,pitch}]=std::move(sample);
    }
    // Callback-safe: immutable registry built and published by the control thread.
    void setKitSnapshot(std::shared_ptr<const std::map<std::pair<int,int>,std::shared_ptr<const DrumSample>>> snapshot) {
        publishedKits=std::move(snapshot);
    }
    using SourceKitMap = std::map<std::tuple<int,int,int>,std::shared_ptr<const DrumSample>>; // (sequence, track, source pad)
    void setSourceKitSnapshot(std::shared_ptr<const SourceKitMap> snapshot) { publishedSourceKits=std::move(snapshot); }
    void reset() {
        for (auto& v : voices) v.active = false;
        for (auto& bank : padLfoClocks) bank.fill({});
        lfoFrame = 0;
        lfoBeats = 0.;
        clearPadBusTails();
    }
    void trigger(const Event& e, double bpm = 120.) {
        if (e.kind != EventKind::NoteOn || e.trackId < 0 || e.trackId >= int(trackCount)) return;
        const auto& registry=publishedKits ? *publishedKits : kits;
        std::shared_ptr<const DrumSample> selected;
        if (publishedSourceKits && e.source) {
            // Parse the fixed legacy pattern ID without allocating on the audio thread.
            const std::string_view id(e.source);
            int pattern = -1;
            if (id.substr(0, 8) == "pattern-") {
                int number = 0;
                const auto parsed = std::from_chars(id.data() + 8, id.data() + id.size(), number);
                if (parsed.ec == std::errc{} && parsed.ptr == id.data() + id.size() && number >= 1 && number <= 128)
                    pattern = number - 1;
            }
            const auto sourceIt=publishedSourceKits->find({pattern,e.trackId,e.sourcePad >= 0 ? e.sourcePad : e.pitch});
            if (sourceIt!=publishedSourceKits->end()) selected=sourceIt->second;
        }
        // Source-scoped snapshots are authoritative: never fall back to the
        // global pad kit for a source that has its own sound mapping.
        if (!selected && (!publishedSourceKits || !e.source)) {
            const auto it=registry.find({e.trackId,e.pitch});
            if(it!=registry.end()) selected=it->second;
        }
        if (!selected || selected->stereo.size()<2)return;
        if (e.chop.active() || selected->mono || selected->muteGroup > 0 || selected->muteTargets[0] || selected->muteTargets[1]) {
            for (auto& previous : voices) {
                if (!previous.active || previous.muteGroupFade >= 0 ||
                    previous.sample->sourcePattern != selected->sourcePattern) continue;
                if (selected->sourcePattern < 0 && previous.track != e.trackId) continue;
                const int pad = previous.sample->sourcePad;
                const bool target = pad >= 0 && pad < 128 && pad != selected->sourcePad &&
                    (selected->muteTargets[size_t(pad / 64)] & (uint64_t(1) << (pad % 64)));
                if (((e.chop.active() || selected->mono) && pad >= 0 && pad == selected->sourcePad) || target || (selected->muteGroup > 0 && previous.sample->muteGroup == selected->muteGroup)) {
                    previous.remainingHits = 0;
                    previous.muteGroupFade = opensampl_mute_group::fadeFrames;
                }
            }
        }
        Voice* dst=nullptr;
        for(auto& v:voices)if(!v.active){dst=&v;break;}
        if(!dst) {dst=&voices[nextSteal++%maxVoices];}
        const auto& sample=*selected;
        const size_t frames=sample.stereo.size()/2;
        const bool chop=e.chop.active();
        const size_t begin=chop ? std::min(frames-1,size_t(std::llround(e.chop.start*frames))) : std::min(frames-1,size_t(std::floor(std::clamp(sample.start,0.f,1.f)*(frames-1))));
        const size_t end=std::min(frames,std::max(begin+1,size_t(chop ? std::round(e.chop.end*frames) : std::ceil(std::clamp(sample.end,0.f,1.f)*frames))));
        const double semitones = chop ? e.chop.semitones + midi_grid::sampler_pitch_for_note(e.sourcePad, e.pitch) - 60 : sample.semitones;
        const double step=double(sample.sampleRate)/outputRate *
            std::exp2(semitones/12.) *
            (chop ? 1. : std::clamp(double(sample.speed),0.01,16.));
        const bool reverse=chop ? e.chop.reverse : sample.reverse;
        *dst={selected,reverse?double(end-1):double(begin),step,
              std::clamp(e.velocity/127.f,0.f,1.f),e.trackId,true,begin,end,0.};
        dst->reverse = reverse;
        dst->loop = !chop && sample.loop;
        dst->chop = chop;
        if (!chop && sample.modDepth > 0.f && sample.modFree) {
            const size_t bank = sample.sourcePattern >= 0 && sample.sourcePattern < int(sourceCount - 1)
                ? size_t(sample.sourcePattern) : sourceCount - 1 + size_t(e.trackId);
            const size_t pad = sample.sourcePad >= 0 && sample.sourcePad < int(padCount)
                ? size_t(sample.sourcePad) : size_t(std::clamp(e.pitch, 0, 127));
            auto& clock = padLfoClocks[bank][pad];
            clock.start(lfoFrame, lfoBeats);
            dst->lfoOrigin = clock;
        }
        dst->notePan = std::clamp(e.pan, -100, 100) * .01f;
        dst->articulation = chop ? 0 : sample.articulation;
        dst->legacyEq = sample.eqLow != 0.f || sample.eqMid != 0.f || sample.eqHigh != 0.f;
        if (dst->legacyEq)
            dst->eqGains = {std::pow(10.f, sample.eqLow / 20.f),
                            std::pow(10.f, sample.eqMid / 20.f),
                            std::pow(10.f, sample.eqHigh / 20.f)};
        if (sample.eq6) dst->eq6 = sample.eq6->filters(float(outputRate));
        if (dst->articulation) {
            dst->period = dst->nextHit = std::max(1, int(outputRate * 60. / std::max(1., bpm) /
                opensampl_sample_pad::repeatsPerBeat[size_t(sample.articulationRate)]));
            dst->remainingHits = dst->articulation == 3
                ? (sample.articulationHits - 1) * e.velocity / 127 : sample.articulationHits - 1;
        }
    }
    void nextBuses(const Arrangement& a,std::array<std::array<float,2>,64>& buses,const std::array<float,64>* gains=nullptr, double bpm=120.) {
        const double beatsPerFrame = bpm / (60. * outputRate);
        if (padBusProcessor || sourcePadBusProcessor) {
            // Clear only previously active slots; active tail slots persist.
            for (size_t i=0;i<activePadBusCount;++i)
                padBusSamples[activePadBusIndices[i]]={0.f,0.f};
        }
        for(auto& v:voices) {
            if(!v.active)continue;
            if (v.muteGroupFade == 0) { v.active = false; continue; }
            const float muteGroupGain = opensampl_mute_group::fadeGain(v.muteGroupFade);
            const auto& sample=*v.sample;
            if (v.remainingHits > 0 && v.age >= v.nextHit) {
                v.position = v.reverse ? double(v.end - 1) : double(v.begin);
                v.nextHit += v.period;
                --v.remainingHits;
            }
            if(v.position<double(v.begin) || v.position>=double(v.end)) {
                if (!v.loop) {
                    if (v.remainingHits == 0) v.active = false;
                    else v.age += 1.;
                    continue;
                }
                v.position=v.reverse?double(v.end-1):double(v.begin);
            }
            const size_t pos=size_t(v.position);
            const size_t next=std::min(pos+1,v.end-1);
            const float alpha=float(v.position-pos);
            const double seconds=v.age/double(outputRate);
            const float depth = v.chop ? 0.f : sample.modDepth;
            float modulation = 0.f;
            if (depth > 0.f) {
                const double cycles = opensampl_sample_lfo::cycles(sample.modRate, sample.modDivision,
                    sample.modFree ? double(lfoFrame - v.lfoOrigin.frame) / outputRate : seconds,
                    sample.modFree ? lfoBeats - v.lfoOrigin.beats : v.lfoBeats);
                modulation = depth * opensampl_sample_lfo::value(sample.modShape, cycles);
            }
            v.lfoBeats += beatsPerFrame;
            const float envelope = opensampl_sample_pad::envelopeLevel(
                seconds, sample.attack, sample.decay, sample.sustain);
            const double remaining=v.reverse?v.position-double(v.begin):double(v.end)-v.position;
            const float tail = opensampl_sample_pad::releaseTail(remaining, std::max(v.step, .0001),
                outputRate, sample.release, v.loop);
            const Track* t=a.track(v.track);
            if(t && t->id >= 0 && t->id < 64) {
                float fade = 1.f;
                if (sample.fadeIn > 0.f || sample.fadeOut > 0.f) {
                    const double elapsed = v.reverse ? double(v.end - 1) - v.position : v.position - double(v.begin);
                    fade = opensampl_sample_pad::fadeGain(elapsed, double(v.end - v.begin - 1), sample.fadeIn, sample.fadeOut);
                }
                if (v.articulation) {
                    const double since = v.age - (v.nextHit - v.period);
                    fade *= std::clamp(float(since / 24.), 0.f, 1.f);
                    if (v.remainingHits > 0)
                        fade *= std::clamp(float((v.nextHit - v.age) / 24.), 0.f, 1.f);
                    if (v.articulation == 2 && v.remainingHits > 0)
                        fade *= std::clamp(float((v.period * .5 - since) / 24.), 0.f, 1.f);
                }
                const float gain=v.velocity*envelope*tail*std::clamp(sample.gain,0.f,8.f)*fade*
                    opensampl_sample_lfo::levelGain(sample.modTarget, modulation, depth)*
                    std::clamp(t->gain*(gains ? (*gains)[size_t(t->id)] : 1.f),0.f,8.f);
                const float pan=std::clamp(t->pan + sample.pan + (sample.modTarget == opensampl_sample_lfo::Pan ? modulation / 12.f : 0.f), -1.f, 1.f);
                const auto& pcm=v.sample->stereo;
                float vl=((1-alpha)*pcm[2*pos]+alpha*pcm[2*next])*gain;
                float vr=((1-alpha)*pcm[2*pos+1]+alpha*pcm[2*next+1])*gain;
                if (sample.modTarget == opensampl_sample_lfo::Cutoff && depth > 0.f)
                    v.lfoFilter.process(vl, vr, modulation, depth, float(outputRate));
                if (v.legacyEq) {
                    const auto [gl, gm, gh] = v.eqGains;
                    v.eqLpL += eqLowCoeff * (vl - v.eqLpL);
                    v.eqLpR += eqLowCoeff * (vr - v.eqLpR);
                    v.eqHpL += eqHighCoeff * (vl - v.eqHpL);
                    v.eqHpR += eqHighCoeff * (vr - v.eqHpR);
                    vl = v.eqLpL * gl + (v.eqHpL - v.eqLpL) * gm + (vl - v.eqHpL) * gh;
                    vr = v.eqLpR * gl + (v.eqHpR - v.eqLpR) * gm + (vr - v.eqHpR) * gh;
                }
                if (sample.eq6) for (auto& band : v.eq6) band.process(vl, vr);
                if (t->id >= 0 && t->id < 64) {
                    const float balanced = std::clamp(pan + v.notePan, -1.f, 1.f);
                    vl*=muteGroupGain*std::sqrt((1-balanced)*.5f);
                    vr*=muteGroupGain*std::sqrt((1+balanced)*.5f);
                    if (padVoiceProcessor && sample.sourcePad>=0 && sample.sourcePad<128)
                        padVoiceProcessor(padVoiceContext,t->id,sample.sourcePad,vl,vr);
                    if ((padBusProcessor || sourcePadBusProcessor) && sample.sourcePad>=0 && sample.sourcePad<128) {
                        const size_t index=busIndex(std::clamp(sample.sourcePattern,-1,7),t->id,sample.sourcePad);
                        if (!padBusActive[index]) {
                            padBusActive[index]=true;
                            // A retired bus may still contain its last frame.
                            // Reset it before accumulating a new activation.
                            padBusSamples[index]={0.f,0.f};
                            padBusSilentFrames[index]=0;
                            if (activePadBusCount < activePadBusIndices.size())
                                activePadBusIndices[activePadBusCount++]=index;
                        }
                        padBusSamples[index][0]+=vl;
                        padBusSamples[index][1]+=vr;
                    } else {
                        buses[size_t(t->id)][0]+=vl;
                        buses[size_t(t->id)][1]+=vr;
                    }
                }
            }
            double step = v.step;
            if (sample.modTarget == opensampl_sample_lfo::Pitch && modulation != 0.f)
                step *= std::exp2(double(modulation) / 12.);
            v.position += v.reverse ? -step : step;
            v.age+=1.;
        }
        if (padBusProcessor || sourcePadBusProcessor) {
            size_t retained=0;
            for (size_t i=0;i<activePadBusCount;++i) {
                const size_t index=activePadBusIndices[i];
                float l=padBusSamples[index][0], r=padBusSamples[index][1];
                const int track=int((index/padCount)%trackCount);
                const int source=int(index/(padCount*trackCount))-1;
                const int pad=int(index%padCount);
                if (sourcePadBusProcessor) sourcePadBusProcessor(sourcePadBusContext,source,track,pad,l,r);
                else if (padBusProcessor) padBusProcessor(padBusContext,track,pad,l,r);
                buses[size_t(track)][0]+=l;
                buses[size_t(track)][1]+=r;
                // Retire only after a configurable run of silent input AND output.
                // Keep the default unlimited for delay processors with late echoes.
                const bool silent=std::abs(padBusSamples[index][0])<=silenceThreshold &&
                    std::abs(padBusSamples[index][1])<=silenceThreshold &&
                    std::abs(l)<=silenceThreshold && std::abs(r)<=silenceThreshold;
                if (silent) ++padBusSilentFrames[index];
                else padBusSilentFrames[index]=0;
                if (silenceRetirementFrames && padBusSilentFrames[index]>=silenceRetirementFrames) {
                    padBusActive[index]=false; padBusSilentFrames[index]=0;
                } else activePadBusIndices[retained++]=index;
            }
            activePadBusCount=retained;
        }
        ++lfoFrame;
        lfoBeats += beatsPerFrame;
    }
    void next(const Arrangement& a,float& l,float& r,const std::array<float,64>* gains=nullptr) {
        std::array<std::array<float,2>,64> buses{};
        nextBuses(a,buses,gains);
        for (const auto& bus:buses) { l+=bus[0]; r+=bus[1]; }
    }
private:
    struct Voice {
        std::shared_ptr<const DrumSample> sample;
        double position = 0., step = 1.;
        float velocity = 1.f;
        int track = 0;
        bool active = false;
        size_t begin = 0, end = 0;
        double age = 0.;
        int muteGroupFade = -1;
        int articulation = 0, period = 0, nextHit = 0, remainingHits = 0;
        float notePan = 0.f;
        bool reverse = false, loop = false, chop = false, legacyEq = false;
        std::array<float, 3> eqGains {};
        float eqLpL = 0.f, eqLpR = 0.f, eqHpL = 0.f, eqHpR = 0.f;
        std::array<opensampl_input_fx::Biquad, 6> eq6 {};
        double lfoBeats = 0.;
        opensampl_sample_lfo::LowPass lfoFilter {};
        opensampl_sample_lfo::PadClock lfoOrigin {};
    };
    std::array<std::array<opensampl_sample_lfo::PadClock, padCount>, trackCount + sourceCount - 1> padLfoClocks {};
    uint64_t lfoFrame=0;
    double lfoBeats=0.;
    int outputRate=48000;
    float eqLowCoeff = 1570.8f / float(outputRate);
    float eqHighCoeff = 21991.1f / float(outputRate);
    size_t nextSteal=0;
    std::array<Voice,maxVoices> voices{};
    std::map<std::pair<int,int>,std::shared_ptr<const DrumSample>> kits;
    std::shared_ptr<const std::map<std::pair<int,int>,std::shared_ptr<const DrumSample>>> publishedKits;
    std::shared_ptr<const SourceKitMap> publishedSourceKits;
};
}
