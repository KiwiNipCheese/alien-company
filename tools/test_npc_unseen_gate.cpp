#include "game/npc_unseen_gate.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace aimp::npc_unseen_gate;
int main(){
    // Nothing is refused until both writers have spoken.
    assert(!Refuses(0x10,0x20));friendBody=0x20;assert(!Refuses(0x10,0x20));watching=true;assert(Refuses(0x10,0x20)&&!Refuses(0x10,0x30));
    seen[3]=0x10;assert(!Refuses(0x10,0x20)&&Refuses(0x11,0x20)&&!Refuses(0,0x20)&&!Refuses(0x20,0x20)&&!Refuses(0x11,0));
    Stop();assert(!Refuses(0x11,0x20)&&!Seen(0x10));
    // Shown after ConfirmMs near by, lost after LostMs without; a gap in between starts the time again.
    for(uint32_t start:{1u,0u,0xFFFFFF00u}){Sight s;uint32_t t=start;
        assert(!s.Step(7,true,t)&&!s.shown);t+=ConfirmMs-1;assert(!s.Step(7,true,t));t+=2;assert(s.Step(7,true,t)&&s.shown);
        t+=10;assert(!s.Step(7,false,t));t+=LostMs-10;assert(!s.Step(7,false,t));assert(!s.Step(7,true,t+1));t+=20;assert(!s.Step(7,false,t));
        t+=LostMs-1;assert(!s.Step(7,false,t)&&s.shown);t+=2;assert(s.Step(7,false,t)&&!s.shown);
        assert(!s.Step(7,true,t+1));t+=ConfirmMs+2;assert(s.Step(7,true,t)&&s.shown);
        // Another actor in the slot has been shown by nobody.
        assert(!s.Step(8,true,t+1)&&!s.shown);}
    // A grab or drag-out it has begun ends properly although nothing of it is seen; the time without a sight starts after it.
    Sight s;uint32_t t=5000;assert(!s.Step(7,false,t));t+=LostMs*2;s.Busy(7);assert(s.shown);assert(!s.Step(7,false,t)&&s.shown);
    t+=LostMs;assert(s.Step(7,false,t)&&!s.shown);s.Busy(9);assert(s.shown&&s.id==9);
    // Let go of the friend: that one leaves the friend alone for RestMs, nobody else does and nobody else is left alone.
    for(uint32_t now:{1000u,0xFFFFF000u}){
        friendBody=0x20;Rest(0x10,now);assert(Resting(0x10,0x20,now+1)&&Resting(0x10,0x20,now+RestMs-1)&&!Resting(0x10,0x20,now+RestMs));
        assert(!Resting(0x10,0x30,now+1)&&!Resting(0x11,0x20,now+1)&&!Resting(0,0x20,now+1));
        Rest(0x10,now+2000);assert(Resting(0x10,0x20,now+RestMs+1000));                                    // again: from then on
        for(uintptr_t i=0;i<Bodies;++i)Rest(0x100+i,now+3000);
        for(uintptr_t i=0;i<Bodies;++i)assert(Resting(0x100+i,0x20,now+3001));}
    std::puts("npc_unseen_gate: list, writers, confirm/lost times and clock wrap PASS");
}
