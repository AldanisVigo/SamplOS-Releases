#include "opensampl/arrangement_playlist_sync.h"
#include <cassert>
#include <array>
using namespace opensampl_arrangement;
int main() {
    std::array<int,32> types{};
    types[1]=2;
    opensampl_playlist::Playlist playlist;
    opensampl_playlist::Clip audio;
    audio.track=1; audio.kind=opensampl_playlist::Kind::Audio;
    audio.source="/audio/kick.wav";
    assert(playlist.add(audio));
    auto result=syncLegacyPlaylist(playlist,types,{});
    assert(result.ok && result.arrangement.tracks.size()==32);
    assert(result.arrangement.clips.clips().size()==1);
    opensampl_playlist::Clip midi;
    midi.track=0; midi.source="pattern-1";
    assert(playlist.add(midi));
    result=syncLegacyPlaylist(playlist,types,{});
    assert(!result.ok); // Never silently invent missing MIDI note content.
    Pattern pattern; pattern.id="pattern-1";
    result=syncLegacyPlaylist(playlist,types,{pattern});
    assert(result.ok && result.arrangement.clips.clips().size()==2);
    types[0]=3;
    assert(!syncLegacyPlaylist(playlist,types,{pattern}).ok);
}
