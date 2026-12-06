#include "opensampl/midi_grid.h"
#include <cassert>
int main(){
 using namespace midi_grid;
 Editor e; e.quantizeTicks=Editor::grid(64); assert(e.snap(6)==8);
 int a=e.add(0,60,0,64,100), b=e.add(0,64,0,64,100), c=e.add(0,67,0,64,100);
 e.selectOne(a);e.selectOne(b,true);e.selectOne(c,true);
 e.strum(4);assert(e.notes[0].start==0&&e.notes[1].start==4&&e.notes[2].start==8);
 e.copy();e.paste(128);assert(e.notes.size()==6 && e.notes[3].start==128);
 e.flip(Flip::X);assert(e.notes[3].start==136 && e.notes[5].start==128);
 e.chop(64);assert(e.notes.size()>6);
 assert(e.undo());assert(e.undo(true));
 e.scale=Scale::Major;e.key=0;e.randomize(123,5,10,4);
 for(auto& n:e.notes) if(n.selected) assert(e.inScale(n.pitch));
 e.selectRegion(0,256,0,127);e.nudge(4);e.resize(-4);e.setVelocity(90);
 for(auto& n:e.notes) assert(n.start>=0 && n.length>=1);
 e.add(0,60,0,16,100,127);
 assert(e.notes.back().pattern==127);
 Note first{1,2,60,32,10,100,4};
 Note harmony{2,2,64,32,10,100,4};
 assert(!humanizeNote(first,4096,{},123));
 const HumanizeAmount amount{24,9,25};
 const auto before = first;
 assert(humanizeNote(first,4096,amount,123));
 humanizeNote(harmony,4096,amount,123);
 assert(first.start == harmony.start && first.fine == harmony.fine);
 assert(first.pitch == before.pitch && first.lane == before.lane && first.pattern == before.pattern);
 assert(std::abs(first.start*16+first.fine-before.start*16)<=24);
 assert(std::abs(first.velocity-before.velocity)<=9);
 Note edge{3,0,60,255,1,127,4};
 edge.fine=15;
 humanizeNote(edge,4096,amount,123);
 const int onset=edge.start*16+edge.fine;
 assert(onset>=0 && onset<4096 && edge.velocity<=127);
 assert(onset+(edge.durationMicro>0 ? edge.durationMicro : edge.length*16)<=4096);

 Editor moved;
 moved.notes = {
     {1, 0, 60, 8, 4, 100, 3, 5, 0, true},
     {2, 0, 64, 16, 16, 100, 3, 11, 33, true},
     {3, 0, 67, 8, 16, 100, 4, 0, 0, true}
 };
 constexpr int sequenceEnd = 32 * microticks_per_bar;
 assert(moved.moveSelected(sequenceEnd, 3, sequenceEnd) == sequenceEnd - 167);
 assert(moved.notes[1].start * 16 + moved.notes[1].fine == sequenceEnd - 33);
 assert(moved.moveSelected(16, 3, sequenceEnd) == -1);
 assert(moved.notes[2].start == 8 && moved.notes[2].fine == 0);
 assert(moved.moveSelected(-sequenceEnd, 3, sequenceEnd) == 0);
 assert(moved.notes[1].start == 8 && moved.notes[1].fine == 6);
 assert(moved.undo());
 assert(moved.notes[1].start * 16 + moved.notes[1].fine == sequenceEnd - 33);

 for (const int division : {8, 16, 32, 64, 12, 24, 48, 96, 128}) {
     for (const int swing : {50, 67, 75}) {
         int count = 0;
         for (int tick = 0; tick < 2 * microticks_per_bar; ++tick) {
             const auto hit = repeatHitAt(tick, division, swing);
             if (hit.tick < 0) continue;
             assert(hit.tick == (count * microticks_per_bar + division / 2) / division);
             assert(hit.duration > 0);
             ++count;
         }
         assert(count == 2 * division);
     }
 }
 // A doubled triplet Ratchet shares the slower roll's anchors even with swing.
 for (int tick = 0; tick < microticks_per_bar; ++tick) {
     const auto base = repeatHitAt(tick, 24, 67, 2);
     if (base.tick < 0) continue;
     const auto overlay = repeatHitAt(tick, 48, 67, 2);
     assert(overlay.tick == base.tick && overlay.duration < base.duration);
 }
 assert(repeatHitAt(256, 16, 50).tick == 256);
 assert(repeatHitAt(256, 16, 67).tick < 0);
 assert(repeatHitAt(swing_phase(256, 67), 16, 67).tick == 256);
 moved.notes[0].pan = -80;
 moved.notes[1].pan = 50;
 assert(moved.panSelected(3, -30, true));
 assert(moved.notes[0].pan == -100 && moved.notes[1].pan == 20 && moved.notes[2].pan == 0);
 assert(moved.panSelected(3, 45));
 assert(moved.notes[0].pan == 45 && moved.notes[1].pan == 45);
 assert(!moved.panSelected(3, 45));

 Editor snapped;
 snapped.notes = {{1, 0, 60, 8, 4, 100, 3, 5, 0, true},
                  {2, 0, 64, 16, 4, 100, 3, 11, 0, true}};
 assert(snapped.moveSelected(256, 3, 1024, 256) == 256);
 assert(snapped.notes[1].start * 16 + snapped.notes[1].fine == 390);
 assert(snapped.moveSelected(1, 3, 1024) == 257);
 assert(snapped.moveSelected(-256, 3, 1024, 256) == 256);
 assert(snapped.moveSelected(1024, 3, 1024, 256) == 768);
 assert(snapped.moveSelected(1, 3, 1024) == 769);
 assert(snapped.moveSelected(256, 3, 1024, 256) == -1);
 assert(snapped.notes[1].start * 16 + snapped.notes[1].fine == 903);

}
