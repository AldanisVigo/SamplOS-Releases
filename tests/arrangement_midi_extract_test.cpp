#include "opensampl/arrangement_midi_extract.h"
#include "opensampl/arrangement_playlist_sync.h"
#include <cassert>
using namespace opensampl_arrangement;
int main() {
    opensampl_playlist::Playlist playlist;
    opensampl_playlist::Clip clip;
    clip.track=0;clip.source="pattern-1";
    assert(playlist.add(clip));
    std::array<int,32> types{};
    midi_grid::Note note;
    note.pattern=0;note.start=12;note.fine=3;note.length=4;note.durationMicro=51;note.pitch=48;note.velocity=92;
    auto extracted=extractLegacyMidiPatterns(playlist,types,{note});
    assert(extracted.ok && extracted.patterns.size()==1);
    assert(extracted.patterns[0].notes.size()==1);
    assert(extracted.patterns[0].notes[0].start==195);
    assert(extracted.patterns[0].notes[0].duration==51);
    assert(syncLegacyPlaylist(playlist,types,extracted.patterns).ok);
    note.start=255;note.fine=15;note.durationMicro=100;
    assert(!extractLegacyMidiPatterns(playlist,types,{note}).ok);
    clip.source="unknown";
    opensampl_playlist::Playlist invalid;
    assert(invalid.add(clip));
    assert(!extractLegacyMidiPatterns(invalid,types,{}).ok);
    clip.source="pattern-1";
    opensampl_playlist::Playlist shared;
    assert(shared.add(clip));
    clip.track=1;
    assert(shared.add(clip));
    types[1]=1;
    assert(!extractLegacyMidiPatterns(shared,types,{}).ok);
}
