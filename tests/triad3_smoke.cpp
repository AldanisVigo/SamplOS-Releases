#include "../src/opensampl/triad3_engine.h"
#include <cassert>
#include <cmath>
#include <iostream>
int main(){
 triad3::Engine e; e.noteOn(60,1);
 float energy=0;
 for(int i=0;i<48000;++i){float x=e.next();assert(std::isfinite(x));energy+=x*x;}
 assert(energy>0.01f && e.activeVoices()==1);
 e.noteOff(60);
 for(int i=0;i<48000;++i) assert(std::isfinite(e.next()));
 assert(e.activeVoices()==0);
 for(int n=0;n<16;++n)e.noteOn(48+n,1);
 assert(e.activeVoices()==8);
 e.allNotesOff();assert(e.activeVoices()==0);
 std::cout<<"Triad-3 native engine smoke tests passed\n";
}
