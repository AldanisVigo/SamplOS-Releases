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

}
