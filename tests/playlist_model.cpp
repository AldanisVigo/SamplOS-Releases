#include "../src/opensampl/playlist.h"
#include <cassert>
#include <sstream>
using namespace opensampl_playlist;
int main(){
 for (int index = 0; index < 128; ++index) {
     const auto number = std::to_string(index + 1);
     assert(sequenceIndex(number) == index);
     assert(sequenceIndex("pattern-" + number) == index);
 }
 for (const auto* invalid : {"", "pattern-", "0", "129", "12bad", "999999999999999"})
     assert(sequenceIndex(invalid) == -1);
 std::vector<Clip> overlapping;
 for (int i = 0; i < 31; ++i) {
     Clip clip;
     clip.id = uint64_t(100 - i);
     clip.position = (i * 19) % 31;
     clip.length = 2 + i % 9;
     clip.source = i % 7 == 0 ? "invalid" : "pattern-" + std::to_string(i + 1);
     clip.kind = i % 5 == 0 ? Kind::Audio : Kind::Pattern;
     overlapping.push_back(clip);
 }
 const PlaybackIndex emptyIndex;
 emptyIndex.visitPatterns(0, [](const Clip&, int) { assert(false); });
 assert(!emptyIndex.find(100));
 const PlaybackIndex index(overlapping);
 for (const auto& clip : overlapping)
     assert(index.find(clip.id) && index.find(clip.id)->position == clip.position);
 assert(!index.find(101));
 for (int64_t tick = -1; tick <= 41; ++tick) {
     std::vector<uint64_t> expected, actual;
     for (const auto& clip : overlapping)
         if (clip.kind == Kind::Pattern && sequenceIndex(clip.source) >= 0 &&
             tick >= clip.position && tick < clip.position + clip.length)
             expected.push_back(clip.id);
     index.visitPatterns(tick, [&](const Clip& clip, int sequence) {
         assert(sequence == sequenceIndex(clip.source));
         actual.push_back(clip.id);
     });
     assert(actual == expected);
 }
 Playlist p; Clip c; c.source="audio/test sample.wav"; c.sourceLength=16384; c.length=4096;
 auto id=p.add(c); assert(id); assert(p.move(id,2048,3));
 assert(p.trimLeft(id,1024)); assert(p.find(id)->position==3072); assert(p.find(id)->sourceOffset==1024);
 assert(p.resizeRight(id,6000)); assert(p.find(id)->length==6000);
 assert(p.split(id,5000)); assert(p.clips().size()==2);
 assert(p.duplicate(id,20000)); assert(p.clips().size()==3);
 Clip f=*p.find(id); f.fadeIn=100; f.fadeOut=200; f.fadeInCurve=FadeCurve::EqualPower;
 assert(p.update(id,f)); assert(envelope(*p.find(id),0)==0);
 std::stringstream s; assert(p.save(s)); Playlist restored; assert(restored.load(s));
 assert(restored.clips().size()==3 && restored.find(id)->fadeIn==100 && !restored.find(id)->muted);
 Clip l; l.source="loop"; l.length=8192; l.sourceLength=4096; l.loopLength=4096; l.loop=true;
 auto loopId=restored.add(l); assert(loopId); assert(sourceTick(*restored.find(loopId),4096)==0);
 assert(!restored.resizeRight(id,1000000));
 std::stringstream bad("OPENSAMPL_PLAYLIST 1 2 1\n1 0 0 \"x\" 0 -2 0 100 0 100 0 0 0 0 1\n");
 assert(!restored.load(bad)); assert(restored.clips().size()==4);

 Playlist splice;
 Clip old;
 old.source = "1";
 old.length = 12000;
 old.sourceLength = 4096;
 old.loopLength = 3072;
 old.sourceOffset = 512;
 old.loop = true;
 const auto oldId = splice.add(old);
 Clip incoming;
 incoming.source = "2";
 incoming.position = 4500;
 incoming.length = 1800;
 auto untouched = old;
 untouched.track = 1;
 const auto untouchedId = splice.add(untouched);
 assert(oldId && untouchedId);
 assert(splice.replaceRegion(incoming));
 assert(splice.clips().size() == 4);
 assert(splice.find(oldId)->length == 4500);
 assert(splice.find(untouchedId)->length == old.length);
 const auto& tail = splice.clips().back();
 assert(tail.position == 6300 && tail.length == 5700);
 for (int64_t i = 0; i < tail.length; ++i)
     assert(sourceTick(tail, i) == sourceTick(old, i + 6300));
 incoming.source.clear();
 assert(!splice.replaceRegion(incoming) && splice.clips().size() == 4);

 Playlist audio;
 Clip recorded;
 recorded.kind = Kind::Audio;
 recorded.source = "take.wav";
 recorded.position = 2048;
 recorded.sourceOffset = 128;
 recorded.sourceLength = 4096;
 recorded.length = 1024;
 assert(stretchAudioClip(recorded, 2048, false));
 assert(recorded.playbackRate == .5 && audioSourceTick(recorded, 400.5) == 328.25);
 assert(stretchAudioClip(recorded, 512, true));
 assert(recorded.playbackRate == 2.0 && recorded.position == 3584);
 assert(stretchAudioClip(recorded, 2048, true));
 const auto audioId = audio.add(recorded);
 assert(audioId && audio.split(audioId, 2049));
 const auto& half = audio.clips().back();
 assert(half.sourceOffset == 128 && half.sourceFraction == .5);
 assert(audioSourceTick(half, 12.5) == audioSourceTick(recorded, 13.5));
 std::stringstream audioFile;
 assert(audio.save(audioFile));
 Playlist reopened;
 assert(reopened.load(audioFile));
 assert(audioSourceTick(reopened.clips().back(), 12.5) == audioSourceTick(half, 12.5));
 const auto halfId = half.id;
 auto muted = half;
 muted.muted = true;
 muted.gain = .75f;
 assert(audio.update(halfId, muted));
 std::stringstream muteFile;
 assert(audio.save(muteFile) && muteFile.str().find("OPENSAMPL_PLAYLIST 4 ") == 0);
 assert(reopened.load(muteFile));
 const auto& loaded = *reopened.find(halfId);
 assert(loaded.muted && loaded.gain == .75f && loaded.playbackRate == .5 && loaded.sourceFraction == .5);
 assert(envelope(loaded, 5) == 0. && !reopened.find(audioId)->muted);
 assert(audioSourceTick(loaded, 12.5) == audioSourceTick(muted, 12.5));

}
