// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
// Immutable drum-kit publication. Construct on control thread, consume on audio thread.
// A pitch-to-pad mapping must be supplied explicitly: legacy MIDI note pitch is
// not necessarily the sample pad lane, so guessing it would change playback.
#include "opensampl/arrangement_drum_renderer.h"
#include <array>
#include <memory>
#include <map>
#include <utility>
namespace opensampl_arrangement {
using DrumKitMap = std::map<std::pair<int,int>,std::shared_ptr<const DrumSample>>;
struct PadSampleView {
    int sampleRate=48000;
    const std::vector<float>* stereo=nullptr;
    float start=0.f,end=1.f,gain=1.f,pan=0.f,semitones=0.f,speed=1.f;
    float attack=.005f,decay=.12f,sustain=.8f,release=.12f;
    float eqLow=0.f,eqMid=0.f,eqHigh=0.f;
    float modRate=2.f, modDepth=0.f;
    int modShape=0, modTarget=0, modDivision=0;
    bool modFree=false;
    bool reverse=false,loop=false,mono=false;
    int muteGroup=0;
    float fadeIn=0.f, fadeOut=0.f;
    std::array<uint64_t, 2> muteTargets {};
    int articulation=0, articulationRate=3, articulationHits=3;
    std::shared_ptr<const opensampl_input_fx::PadEq6> eq6;
};
inline std::shared_ptr<const DrumKitMap> buildPadKit(
    const std::array<PadSampleView,128>& pads,
    const std::vector<std::pair<int,int>>& trackPitchToPad,
    const std::vector<int>& padIndices) {
    if(trackPitchToPad.size()!=padIndices.size())return {};
    auto result=std::make_shared<DrumKitMap>();
    std::map<int,std::shared_ptr<const DrumSample>> converted;
    for(size_t i=0;i<padIndices.size();++i) {
        const auto [track,pitch]=trackPitchToPad[i];
        const int pad=padIndices[i];
        if(track<0||track>=64||pitch<0||pitch>=128||pad<0||pad>=128)return {};
        const auto& src=pads[size_t(pad)];
        if(!src.stereo || src.stereo->empty())continue;
        if(src.sampleRate<8000||src.sampleRate>192000||src.stereo->size()%2)return {};
        auto it=converted.find(pad);
        if(it==converted.end()) {
            auto sample=std::make_shared<DrumSample>();
            sample->sourcePad=pad;
            sample->sampleRate=src.sampleRate;
            sample->stereo=*src.stereo; // copy happens only on control thread
            sample->start=src.start;sample->end=src.end;
            sample->gain=src.gain;sample->pan=src.pan;
            sample->semitones=src.semitones;sample->speed=src.speed;
            sample->attack=src.attack;sample->decay=src.decay;
            sample->sustain=src.sustain;sample->release=src.release;
            sample->eqLow=src.eqLow;sample->eqMid=src.eqMid;sample->eqHigh=src.eqHigh;
            sample->muteGroup=src.muteGroup;
            sample->mono=src.mono;
            sample->eq6=src.eq6;
            sample->fadeIn=src.fadeIn; sample->fadeOut=src.fadeOut; sample->muteTargets=src.muteTargets;
            sample->articulation=src.articulation; sample->articulationRate=src.articulationRate;
            sample->articulationHits=src.articulationHits;
            sample->modRate=src.modRate; sample->modDepth=src.modDepth;
            sample->modShape=src.modShape; sample->modTarget=src.modTarget;
            sample->modDivision=src.modDivision; sample->modFree=src.modFree;
            sample->reverse=src.reverse;sample->loop=src.loop;
            it=converted.emplace(pad,std::move(sample)).first;
        }
        (*result)[{track,pitch}]=it->second;
    }
    return result;
}
}
