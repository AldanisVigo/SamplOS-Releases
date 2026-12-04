#include "opensampl/arrangement_editor.h"
#include <cassert>
#include <sstream>
using namespace opensampl_arrangement;
int main(){
 Arrangement a;ArrangementEditor e(a);
 assert(e.addTrack(TrackType::Drums,"Drums"));
 assert(e.addTrack(TrackType::Instrument,"Triad"));
 assert(e.addTrack(TrackType::Audio,"Vocals"));
 assert(e.addTrack(TrackType::Automation,"Automation"));
 Pattern drums;drums.id="beat";drums.type=TrackType::Drums;drums.length=4096;
 Pattern synth; synth.id="bass";synth.type=TrackType::Instrument;synth.length=4096;
 assert(a.addPattern(drums));assert(a.addPattern(synth));
 assert(e.addPatternClip(0,"beat",0,8192));
 assert(e.addPatternClip(1,"bass",0,4096));
 assert(!e.addPatternClip(2,"beat",0,4096));
 assert(e.addAudioClip(2,"vocal.wav",4096,8192));
 assert(!e.addAudioClip(0,"vocal.wav",0,4096));
 // Audio edits preserve source alignment and reject edits outside the file.
 const auto audioId=a.clips.clips().back().id;
 assert(e.setAudioClipSourceLength(audioId,16384));
 assert(e.trimAudioClipLeft(audioId,1024));
 assert(a.clips.find(audioId)->position==5120 && a.clips.find(audioId)->sourceOffset==1024);
 assert(e.resizeAudioClipRight(audioId,6144));
 assert(e.slipAudioClip(audioId,2048));
 assert(!e.slipAudioClip(audioId,15000));
 assert(e.setAudioClipFades(audioId,512,512));
 assert(!e.setAudioClipFades(audioId,6144,1));
 assert(e.splitAudioClip(audioId,8192));
 assert(a.clips.clips().size()==4);
 assert(a.clips.find(audioId)->length==3072);
 assert(!e.trimAudioClipLeft(1,128)); // pattern editing is separate

 auto id=a.clips.clips().front().id;
 assert(!e.moveClip(id,0,2));assert(!e.moveClip(id,0,1));
 assert(e.moveClip(id,4096,0));
 assert(e.addAutomationPoint(1,"volume",4096,.6f));
 assert(e.addAutomationPoint(1,"volume",0,.2f));
 assert(e.addAutomationPoint(1,"volume",4096,.8f));
 assert(a.automation.size()==1 && a.automation[0].points.size()==2);
 assert(a.automation[0].points[0].tick==0);
 assert(e.setTrackMute(0,true));
 assert(e.setTrackSolo(0,true));
 assert(e.setTrackMix(0,0.75f,-0.25f));
 assert(!e.setTrackMix(0,-1.f,0.f));
 assert(!e.setTrackType(0,TrackType::Audio)); // existing pattern clip
 assert(e.setTrackType(3,TrackType::Instrument));
 assert(e.setTrackType(3,TrackType::Automation));
 assert(e.removeAutomationPoint(1,"volume",4096));
 assert(!e.removeAutomationPoint(1,"volume",4096));
 assert(e.addAutomationPoint(1,"volume",4096,.8f));
 std::stringstream ss;assert(a.saveProject(ss));Arrangement restored;assert(restored.loadProject(ss));
 assert(restored.tracks.size()==4 && restored.clips.clips().size()==4);
 assert(restored.automation[0].points[1].value==.8f);
 assert(e.renameTrack(2,"Lead Vocal"));
 assert(!e.renameTrack(2,""));
 assert(!e.removePattern("beat")); // still referenced
 assert(e.removeTrack(0)); // removes its clip, not shared pattern library
 assert(!e.removeTrack(0));
 assert(a.clips.clips().size()==3 && a.pattern("beat")!=nullptr);
 assert(e.removePattern("beat"));
 assert(e.removeTrack(1)); // deletes associated automation and clip
 assert(a.automation.empty() && a.clips.clips().size()==2);
 std::stringstream after;assert(a.saveProject(after));
 Arrangement loaded;assert(loaded.loadProject(after));
 assert(loaded.tracks.size()==2 && loaded.clips.clips().size()==2);
 assert(loaded.track(2) && loaded.track(2)->name=="Lead Vocal");
}
