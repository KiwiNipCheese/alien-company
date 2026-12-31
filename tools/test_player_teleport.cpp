#include <windows.h>
#include <cstdint>
namespace clockFixture {uint64_t now=100000,resetCost=0;uint64_t Read(){return now;}}
#define GetTickCount64 clockFixture::Read
#include "game/player_teleport.cpp"
#undef GetTickCount64
#include <cassert>
#include <cstdio>
namespace aimp { void LogWrite(const char*,const char*,...){} bool HookFunction(void*,void*,void**){return false;} uint32_t generation=1;uint32_t CharacterSpawnGeneration(){return generation;} }
namespace aimp { void FullPlayerRemotePhysicsTick(){} }
namespace {
unsigned char image[0x1400000],player[0x4000],joe[0x4000],profile[16],world[32],manager[0x100],registry[4],wrapper[32],physics[0x300],aux[0x300],vtable[0x80];
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(void* p,size_t offset,uintptr_t v){memcpy(static_cast<unsigned char*>(p)+offset,&v,4);}
void V(void* p,size_t offset,float x,float y,float z){float v[]={x,y,z};memcpy(static_cast<unsigned char*>(p)+offset,v,12);}
int calls=0;
void __fastcall Reset(void* e,void*,const float* v){assert(e==image+0x1307A48);++calls;clockFixture::now+=clockFixture::resetCost;memcpy(player+0x70,v,12);memcpy(physics+0x120,v,12);V(physics,0x1B0,0,0,0);}
void Setup(){
    clockFixture::now=100000;clockFixture::resetCost=0;
    memset(image,0,sizeof(image));memset(player,0,sizeof(player));memset(joe,0,sizeof(joe));memset(physics,0,sizeof(physics));
    aimp::base=P(image);aimp::installed=true;aimp::generation=1;aimp::state={};calls=0;aimp::resetFn=reinterpret_cast<aimp::ResetFn>(&Reset);
    W(image,0x12F0C88,P(world));W(world,8,P(manager));W(manager,0x84,1);W(manager,0x80,P(registry));W(registry,0,P(player));
    W(image,0x1307A48,P(player));W(image,0x1307A48+0xB0,P(joe));
    for(int i=0;i<2;++i){auto b=i?joe:player;W(b,0,aimp::base+0xEF5D80);W(b,0x50,i?3:1);W(b,0x54,10+i);W(b,0x58,20+i);W(b,0x7C8,30+i);W(b,0x33C,1000);}
    W(joe,0x64,P(profile));W(profile,4,2);
    W(image,0x1307A48+0xC,P(wrapper));W(wrapper,0x10,P(physics));W(image,0x1307A48+0x44,P(aux));image[0x1307A48+0xA8]=1;
    W(physics,0,aimp::base+0x1013974);W(physics,8,1);W(aux,8,1);W(physics,0xE0,P(vtable));W(aux,0xE0,P(vtable));W(vtable,0x30,1);W(vtable,0x40,1);
    V(player,0x70,10,7,10);V(physics,0x120,10,7,10);V(joe,0x70,20,7,20);
}
void Queue(bool self){assert(aimp::PlayerTeleportQueue(P(player),1,P(joe),3,1,self));}
void Sample(){clockFixture::now+=101;aimp::AtPhaseEnd();}
}
int main(){
    static_assert(sizeof(uintptr_t)==4);
    Setup();Queue(true);aimp::AtPhaseEnd();assert(calls==1);for(int i=0;i<100;++i)aimp::AtPhaseEnd();assert(aimp::state.verificationTicks==0);
    Sample();assert(aimp::state.state==aimp::PlayerTeleportState::Verifying);for(unsigned n=1;n<100;++n)Sample();assert(aimp::state.state==aimp::PlayerTeleportState::Verified);
    Setup();Queue(false);aimp::AtPhaseEnd();assert(!calls);V(joe,0x70,22,7,20);clockFixture::now+=501;aimp::AtPhaseEnd();assert(calls==1&&aimp::state.target[0]==20&&aimp::state.target[1]==7.25f);
    V(player,0x70,20,5,20);V(physics,0x120,20,5,20);Sample();assert(calls==2&&aimp::state.recoveryCalls==1);assert(aimp::state.state==aimp::PlayerTeleportState::Failed);aimp::AtPhaseEnd();assert(calls==2);
    Setup();Queue(true);aimp::generation=2;aimp::AtPhaseEnd();assert(!calls);
    Setup();Queue(true);aimp::PlayerTeleportCancel();aimp::AtPhaseEnd();assert(!calls);
    Setup();Queue(false);aimp::AtPhaseEnd();V(joe,0x70,22,8,20);clockFixture::now+=501;aimp::AtPhaseEnd();assert(!calls);
    Setup();Queue(true);aimp::AtPhaseEnd();aimp::generation=2;V(player,0x70,10,0,10);Sample();assert(calls==1); // No recovery against a replaced level.
    Setup();Queue(false);aimp::AtPhaseEnd();clockFixture::now+=23200;V(joe,0x70,22,7,20);aimp::AtPhaseEnd();
    assert(!calls&&!aimp::state.resetReturned&&!aimp::state.calledAtMs&&aimp::state.state==aimp::PlayerTeleportState::Failed);
    assert(!strcmp(aimp::state.reason,"proof_budget_exhausted_before_dispatch"));aimp::AtPhaseEnd();assert(!calls);
    Setup();Queue(true);clockFixture::now+=20001;aimp::PlayerTeleportPoll();aimp::AtPhaseEnd();assert(!calls);
    Setup();Queue(true);clockFixture::now+=19900;clockFixture::resetCost=50;aimp::AtPhaseEnd();
    assert(calls==1&&aimp::state.resetReturned&&aimp::state.calledAtMs==119900&&aimp::state.returnedAtMs==119950);
    for(unsigned n=0;n<100;++n){clockFixture::now+=100;aimp::AtPhaseEnd();}
    assert(aimp::state.state==aimp::PlayerTeleportState::Verified&&aimp::state.elapsedMs==10000&&aimp::state.verificationTicks==100);
    Setup();Queue(true);clockFixture::now+=19900;clockFixture::resetCost=101;aimp::AtPhaseEnd();
    assert(calls==1&&aimp::state.resetReturned&&aimp::state.state==aimp::PlayerTeleportState::Failed&&
        !strcmp(aimp::state.reason,"native_reset_returned_without_proof_budget"));
    Setup();Queue(true);aimp::AtPhaseEnd();for(unsigned n=0;n<62;++n)Sample();clockFixture::now=130001;aimp::AtPhaseEnd();
    assert(aimp::state.state==aimp::PlayerTeleportState::Failed&&aimp::state.verificationTicks==62&&
        !strcmp(aimp::state.reason,"phase_timeout_no_retry")&&calls==1);
    puts("teleport timing, trail selection, single recovery and lifecycle guards passed");
    { // Fixed-point arrival: no Joe anchor, dispatched on the first phase, same proof and guards.
        const float floor[3]={-13.5f,7.25f,-66.6f};
        Setup();assert(aimp::PlayerTeleportQueuePoint(P(player),1,floor,1));aimp::AtPhaseEnd();
        assert(calls==1&&aimp::state.target[0]==-13.5f&&aimp::state.target[1]==7.5f&&aimp::state.target[2]==-66.6f);
        for(unsigned n=0;n<100;++n)Sample();assert(aimp::state.state==aimp::PlayerTeleportState::Verified&&calls==1);
        Setup();assert(aimp::PlayerTeleportQueuePoint(P(player),1,floor,1));aimp::AtPhaseEnd();
        V(player,0x70,-13.5f,5.0f,-66.6f);V(physics,0x120,-13.5f,5.0f,-66.6f);Sample(); // fell: one recovery, no replay
        assert(calls==2&&aimp::state.recoveryCalls==1&&aimp::state.state==aimp::PlayerTeleportState::Failed);aimp::AtPhaseEnd();assert(calls==2);
        Setup();assert(aimp::PlayerTeleportQueuePoint(P(player),1,floor,1));aimp::generation=2;aimp::AtPhaseEnd();assert(!calls);
        Setup();W(player,0x33C,0);assert(!aimp::PlayerTeleportQueuePoint(P(player),1,floor,1)); // dead player refused
        Setup();const float bad[3]={0.f,NAN,0.f};assert(!aimp::PlayerTeleportQueuePoint(P(player),1,bad,1));
        Setup();assert(!aimp::PlayerTeleportQueuePoint(P(player),1,floor,0)&&!aimp::PlayerTeleportQueuePoint(0,1,floor,1));
        Setup();assert(aimp::PlayerTeleportQueuePoint(P(player),1,floor,1));assert(!aimp::PlayerTeleportQueuePoint(P(player),1,floor,1)); // one at a time
        puts("teleport fixed-point arrival mode passed");
    }
    { // A short proof (join arrival beside the host, game/join_arrival.h): 2 s and 16 samples, same fall recovery.
        const float floor[3]={4.5f,13.8f,-21.f};
        Setup();assert(aimp::PlayerTeleportQueuePoint(P(player),1,floor,1,2000));aimp::AtPhaseEnd();assert(calls==1);
        for(unsigned n=0;n<15;++n)Sample();assert(aimp::state.state==aimp::PlayerTeleportState::Verifying);
        for(unsigned n=0;n<4;++n)Sample();assert(aimp::state.state==aimp::PlayerTeleportState::Verifying); // 1.9 s
        for(unsigned n=0;n<2;++n)Sample();
        assert(aimp::state.state==aimp::PlayerTeleportState::Verified&&!strcmp(aimp::state.reason,"position_persisted_short_proof")&&calls==1);
        Setup();assert(aimp::PlayerTeleportQueuePoint(P(player),1,floor,1,2000));aimp::AtPhaseEnd();
        V(player,0x70,4.5f,11.0f,-21.f);V(physics,0x120,4.5f,11.0f,-21.f);Sample();
        assert(calls==2&&aimp::state.recoveryCalls==1&&aimp::state.state==aimp::PlayerTeleportState::Failed);
        // Never below 250 ms (beside a player that stands: a change of clothes); the default (and anything >= 10 s) keeps the full proof.
        Setup();assert(aimp::PlayerTeleportQueuePoint(P(player),1,floor,1,100));aimp::AtPhaseEnd();
        for(unsigned n=0;n<2;++n)Sample();assert(aimp::state.state==aimp::PlayerTeleportState::Verifying);
        for(unsigned n=0;n<2;++n)Sample();assert(aimp::state.state==aimp::PlayerTeleportState::Verified);
        Setup();assert(aimp::PlayerTeleportQueuePoint(P(player),1,floor,1,20000));aimp::AtPhaseEnd();
        for(unsigned n=0;n<40;++n)Sample();assert(aimp::state.state==aimp::PlayerTeleportState::Verifying);
        puts("teleport short-proof fixed point passed");
    }
}

#include "npc_replica_test_stubs.h"
