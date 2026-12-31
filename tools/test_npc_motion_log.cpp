#include "net/npc_motion_log.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace aimp::npc_motion;
int main(){
    for(uint32_t start:{1000u,0xFFFFFF00u}){
        Speed s;for(unsigned i=0;i<40;++i)s.Put(start+i*50,float(i)*.25f,0);      // 5 m/s, 20 a second
        assert(std::fabs(s.now-5.f)<.05f&&std::fabs(s.recent-5.f)<.05f);
        const auto stop=start+40*50;for(unsigned i=0;i<12;++i)s.Put(stop+i*50,39*.25f,0);
        assert(s.now<.01f&&s.recent>4.9f);                                          // it ran within the last second
        for(unsigned i=12;i<30;++i)s.Put(stop+i*50,39*.25f,0);assert(s.recent<.01f);
        s.Put(stop+30*50,60,0);assert(s.now==0&&s.count==1);                        // set down somewhere else: no speed
        s.Put(stop+30*50,61,0);assert(s.count==1);                                  // the same moment twice
    }
    Follow f;assert(!f.Step(7,1,0,true,0,1000).is);
    for(unsigned i=0;i<10;++i)assert(!f.Step(7,1,.1f,true,5,1010+i*10).is);
    assert(f.runTicks==10&&!f.runFar&&f.fastest==5);
    for(unsigned i=0;i<50;++i)f.Step(7,1,1.f+float(i)*.05f,true,5,1110+i*10);
    const auto j=f.Step(7,2,.02f,true,5,1610);assert(j.is&&j.metres>3.4f&&j.stoodMs==500&&f.jumps==1&&f.runFar==50);
    assert(!f.Step(7,2,.02f,true,1,1620).is&&f.walkTicks==1&&!f.walkFar);
    assert(!f.Step(8,5,9,true,1,1630).is&&f.id==8&&!f.jumps);                       // another life of the pair
    Follow g;g.Step(9,0,0,false,0,1);assert(!g.Step(9,1,30,false,0,2).is&&!g.jumps); // the first placement of all is no jump
    std::puts("npc_motion_log: speed, jumps and shares ok");return 0;
}
