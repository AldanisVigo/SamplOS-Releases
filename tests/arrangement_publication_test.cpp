#include "opensampl/arrangement_publication.h"
#include <cassert>
int main(){
 using namespace opensampl_arrangement;
 ArrangementCallbackBridge bridge(44100);
 opensampl_playlist::Playlist playlist;
 std::array<int,32> types{};
 opensampl_playlist::Clip clip;
 clip.source="pattern-1";
 assert(playlist.add(clip));
 std::vector<midi_grid::Note> notes;
 auto good=publishLegacySong(bridge,playlist,types,notes);
 assert(good.ok);
 assert(bridge.snapshots.revision()>=0);
 const int before=bridge.snapshots.revision();
 types[0]=2;
 auto bad=publishLegacySong(bridge,playlist,types,notes);
 assert(!bad.ok);
 assert(bridge.snapshots.revision()==before);
 // Real Song editor clips use numeric IDs. Publication must accept them,
 // without changing the original playlist, so typed playback resolves
 // the correct sequence-specific drum kit rather than retaining stale data.
 opensampl_playlist::Playlist numeric;
 opensampl_playlist::Clip drums;
 drums.source="1";
 assert(numeric.add(drums));
 opensampl_playlist::Clip chops;
 chops.source="3";
 chops.position=4096;
 assert(numeric.add(chops));
 types[0]=0;
 auto converted=publishLegacySong(bridge,numeric,types,notes);
 assert(converted.ok);
 assert(numeric.clips()[0].source=="1");
 assert(numeric.clips()[1].source=="3");
 assert(bridge.snapshots.revision()>before);
 // Unsupported identifiers must fail rather than silently alias another kit.
 opensampl_playlist::Playlist invalid;
 opensampl_playlist::Clip badClip;
 badClip.source="9";
 assert(invalid.add(badClip));
 assert(!publishLegacySong(bridge,invalid,types,notes).ok);
}
