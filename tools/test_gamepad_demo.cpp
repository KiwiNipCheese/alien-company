#include "game/gamepad_demo.cpp"
#include <cassert>
#include <cstdio>
#include <unordered_map>
namespace aimp {
void LogWrite(const char*,const char*,...){}
bool HookFunction(void*,void*,void**){return false;}
uint32_t CharacterSpawnGeneration(){return 7;}
void AlienReplicaOwnerInstall(){}
void AlienPerceptionInstall(){assert(false);}
bool AlienPairedNativeInstall(uintptr_t){return false;}
void AlienReplicaOwnerSetIdleHook(bool){}
bool AlienReplicaOwnerIdleOverride(uintptr_t,uintptr_t){return false;}
unsigned predicateCalls=0;
uint32_t __fastcall TestPredicate(void*,void*,uintptr_t,uintptr_t){++predicateCalls;return 7;}
}
int main(){
    using namespace aimp;
    std::unordered_map<uintptr_t,uint32_t> words{{0x100,0xEE4870},{0x110,2},{0x10C,0x200},{0x204,0x300},{0x300,0xEDFF28}};
    auto read=[&](uintptr_t at,uint32_t* out){auto it=words.find(at);if(it==words.end())return false;*out=it->second;return true;};
    assert(IsGamepadDebugBranch(0,0x100,42,42,true,read));
    assert(!IsGamepadDebugBranch(0,0x100,41,42,true,read));
    assert(!IsGamepadDebugBranch(0,0x100,42,42,false,read));
    words[0x300]=0xDEAD;assert(!IsGamepadDebugBranch(0,0x100,42,42,true,read));
    words[0x300]=0xEDFF28;words[0x110]=3;assert(!IsGamepadDebugBranch(0,0x100,42,42,true,read));
    words[0x110]=2;words.erase(0x204);assert(!IsGamepadDebugBranch(0,0x100,42,42,true,read));
    base=reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr,0x1400000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(base);
    const auto player=base+0x1000,body=base+0x9000,world=base+0x20000,manager=base+0x21000,camera=base+0x22000;
    Put<uint32_t>(base+0x1307A48,player);Put<uint32_t>(base+0x1307A48+0xB0,body);
    for(auto actor:{player,body}){Put<uint32_t>(actor,base+0xEF5D80);Put<uint32_t>(actor+0x50,actor==player?1:10);Put<uint32_t>(actor+0x7C8,actor+0x5000);}
    Put<uint32_t>(body+0x54,123);Put<uint32_t>(body+0x58,456);Put<uint32_t>(body+0x33C,1000);Put<uint32_t>(body+0x2CF0,1);
    Put<uint32_t>(body+0x64,base+0x18000);Put<uint32_t>(base+0x18004,2);
    Put<uint32_t>(base+0x12F0C88,world);Put<uint32_t>(world+0x58,manager);Put<uint32_t>(manager+0x1F0,camera);Put<uint32_t>(camera,base+0xDC6914);
    CharacterSpawnSnapshot spawn{};spawn.body=body;spawn.requestedId=10;spawn.generation=7;spawn.verified=true;
    installed=true;
    assert(!strcmp(GamepadDemoStart(spawn),"queued"));
    GamepadDemoTick(player);assert(!GamepadDemoRead().active);
    GamepadDemoTick(body);assert(GamepadDemoRead().active);assert(Byte(manager+0x221)==1 && Word(camera+0x20C)==body);
    GamepadDemoStop();assert(!GamepadDemoBusy());assert(!Byte(manager+0x221) && !Word(camera+0x20C) && !Byte(camera+0x14D));
    assert(!strcmp(GamepadDemoStart(spawn),"queued"));Put<uint32_t>(camera+0x20C,123);GamepadDemoTick(body);
    assert(!GamepadDemoBusy() && Word(camera+0x20C)==123);Put<uint32_t>(camera+0x20C,0);
    assert(!strcmp(GamepadDemoStart(spawn),"queued"));GamepadDemoTick(body);
    Put<uint32_t>(base+0x12F0C88,0);GamepadDemoStop();assert(Word(camera+0x20C)==body); // replaced world must not be touched
    const auto executor=base+0x24000,node=base+0x25000,children=base+0x26000,child=base+0x27000;
    Put<uint32_t>(body+0x34D8,executor);Put<uint32_t>(executor,base+0xEEDF24);
    Put<uint32_t>(executor+0xC,body);Put<uint32_t>(executor+0x10,10);
    Put<uint32_t>(base+0xEC2C10+0x34,base+0x2DC600);
    Put<uint32_t>(node,base+0xEE4870);Put<uint32_t>(node+0x10,2);
    Put<uint32_t>(node+0xC,children);Put<uint32_t>(children+4,child);Put<uint32_t>(child,base+0xEC2C10);
    originalPredicate=reinterpret_cast<Predicate>(&TestPredicate);
    assert(!strcmp(NpcIdleBegin(body,10,7),"armed"));
    assert(!strcmp(NpcIdleBegin(body,10,7),"npc_idle_already_active"));
    assert(!strcmp(GamepadDemoStart(spawn),"release_npc_idle_first"));
    assert(Debug(reinterpret_cast<void*>(node),nullptr,player,0)==7 && predicateCalls==1);
    assert(Debug(reinterpret_cast<void*>(node),nullptr,body,0)==1 && predicateCalls==1);
    assert(NpcIdleRead().branchHits==1);
    Put<uint32_t>(child,base+0xEDFF28); // gamepad branch must retain its native result
    assert(Debug(reinterpret_cast<void*>(node),nullptr,body,0)==7 && predicateCalls==2);
    Put<uint32_t>(child,base+0xEC2C10);
    NpcIdleStop();assert(!NpcIdleRead().active);
    assert(Debug(reinterpret_cast<void*>(node),nullptr,body,0)==7 && predicateCalls==3);
    assert(!strcmp(NpcIdleBegin(body,10,7),"armed"));
    idle.deadline=0;GamepadDemoPoll();assert(!NpcIdleRead().active);
    assert(!strcmp(NpcIdleBegin(body,10,7),"armed"));
    Put<uint32_t>(executor+0x10,11);
    assert(Debug(reinterpret_cast<void*>(node),nullptr,body,0)==7 && !NpcIdleRead().active);
    Put<uint32_t>(executor+0x10,10);
    assert(strcmp(NpcIdleBegin(body,10,8),"armed"));
    Put<uint32_t>(body+0x2CF0,5);assert(strcmp(NpcIdleBegin(body,10,7),"armed"));
    Put<uint32_t>(body+0x2CF0,1);Put<uint32_t>(body+0x294,0x01000000);
    assert(strcmp(NpcIdleBegin(body,10,7),"armed"));Put<uint32_t>(body+0x294,0);
    Put<uint32_t>(base+0x1307A48+2*0xB0,body);assert(strcmp(NpcIdleBegin(body,10,7),"armed"));
    Put<uint32_t>(base+0x1307A48+2*0xB0,0);
    assert(!strcmp(NpcIdleBegin(body,10,7),"armed"));
    Put<uint32_t>(body+0x54,999);GamepadDemoPoll();assert(!NpcIdleRead().active);
    VirtualFree(reinterpret_cast<void*>(base),0,MEM_RELEASE);
    puts("gamepad demo: branch isolation, phase admission, activation, release, foreign ownership and world replacement passed");
}

#include "npc_replica_test_stubs.h"
