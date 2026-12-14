#include "../src/opensampl/arrangement_audio_mixer.h"
#include <cassert>
#include <cmath>
#include <vector>
using namespace opensampl_arrangement;
int main(){
 Arrangement a;
 Track t; t.id=0;t.type=TrackType::Instrument;t.name="Synth";assert(a.addTrack(t));
 Pattern p;p.id="melody";p.type=TrackType::Instrument;p.length=4096;p.notes.push_back({0,1024,60,110,0});assert(a.addPattern(p));
 opensampl_playlist::Clip c;c.track=0;c.source="melody";c.length=4096;c.sourceLength=4096;assert(a.addClip(c));
 Track audio;audio.id=1;audio.type=TrackType::Audio;audio.name="Audio";assert(a.addTrack(audio));
 opensampl_playlist::Clip ac;ac.track=1;ac.kind=opensampl_playlist::Kind::Audio;ac.source="test.wav";ac.length=4096;ac.sourceLength=4096;assert(a.addClip(ac));
 AudioMixer mixer;mixer.setSampleRate(48000);
 struct Probe { int calls[64]{}; float peaks[64]{}; } probe;
 mixer.setTrackProcessorWhileStopped([](void* ctx,int id,float& l,float& r) {
     auto& p=*static_cast<Probe*>(ctx);
     ++p.calls[id];p.peaks[id]=std::max(p.peaks[id],std::max(std::abs(l),std::abs(r)));
 },&probe);AudioAsset asset;asset.interleavedStereo.resize(96000,.2f);mixer.setAudioAsset("test.wav",std::move(asset));
 std::vector<float> out(48000*2);mixer.render(a,0,48000,120,out.data());
 float peak=0;for(float s:out){assert(std::isfinite(s));peak=std::max(peak,std::abs(s));}assert(peak>.05f);assert(probe.calls[0]==48000 && probe.calls[1]==48000);
 a.tracks[0].mute=true;a.tracks[1].mute=true;mixer.reset();probe.peaks[0]=probe.peaks[1]=0.f;mixer.render(a,0,48000,120,out.data());for(float s:out)assert(std::abs(s)<1e-6f);assert(probe.peaks[1]>.05f);

 // A same-rate audio clip must advance every frame, even when several
 // consecutive frames share the same musical tick.
 a.tracks[1].mute = false;
 a.tracks[1].pan = -1.f;
 AudioAsset ramp;
 for (int frame = 0; frame < 128; ++frame) {
     ramp.interleavedStereo.push_back(float(frame) / 128.f);
     ramp.interleavedStereo.push_back(0.f);
 }
 mixer.setAudioAsset("test.wav", std::move(ramp));
 mixer.reset();
 mixer.render(a, 0, 64, 120, out.data());
 mixer.render(a, 64, 64, 120, out.data() + 128);
 for (int frame = 0; frame < 128; ++frame)
     assert(std::abs(out[2 * frame] - float(frame) / 128.f) < 1.e-6f);

 const auto id = a.clips.clips().back().id;
 auto changed = *a.clips.find(id);
 assert(opensampl_playlist::stretchAudioClip(changed, 2048, false));
 assert(a.clips.update(id, changed));
 mixer.reset();
 mixer.render(a, 0, 64, 120, out.data());
 for (int frame = 0; frame < 64; ++frame)
     assert(std::abs(out[2 * frame] - float(2 * frame) / 128.f) < 1.e-6f);

 // Pattern and audio clip names can coincide on a Mixed track.
 Arrangement mixed;
 Track mixedTrack;
 mixedTrack.type = TrackType::Mixed;
 assert(mixed.addTrack(mixedTrack));
 Pattern silentPattern;
 silentPattern.id = "shared";
 assert(mixed.addPattern(silentPattern));
 opensampl_playlist::Clip sharedName;
 sharedName.source = "shared";
 sharedName.length = sharedName.sourceLength = 1024;
 assert(mixed.addClip(sharedName));
 sharedName.kind = opensampl_playlist::Kind::Audio;
 sharedName.position = 1024;
 assert(mixed.addClip(sharedName));
 AudioAsset sharedAsset;
 sharedAsset.interleavedStereo.resize(96000, .25f);
 mixer.setAudioAsset("shared", std::move(sharedAsset));
 mixer.reset();
 const int framesPerBeat = 48000 / 2;
 const int audioStart = (1024 * framesPerBeat + ticksPerBeat - 1) / ticksPerBeat;
 mixer.render(mixed, 0, audioStart + 1, 120, out.data());
 for (int i = 0; i < audioStart * 2; ++i) assert(out[i] == 0.f);
 assert(out[audioStart * 2] > .1f);
}
