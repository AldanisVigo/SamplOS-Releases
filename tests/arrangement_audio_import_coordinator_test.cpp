#include "opensampl/arrangement_audio_import.h"
#include <cassert>
using namespace opensampl_arrangement;
int main(){
 Arrangement a; ArrangementTransport t;
 Track audio; audio.id=2; audio.type=TrackType::Audio;
 assert(a.addTrack(audio));
 AudioImportRequest r; r.trackId=2; r.assetId="a"; r.wavPath="/nonexistent.wav"; r.duration=ticksPerBeat;
 assert(!importAudioClipWhileStopped(a,t,r));
 assert(a.clips.clips().empty());
 r.trackId=3; assert(!importAudioClipWhileStopped(a,t,r));
 r.trackId=2; r.duration=0; assert(!importAudioClipWhileStopped(a,t,r));
}
