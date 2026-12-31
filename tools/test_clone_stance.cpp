// Production stance admission/dispatch with fake memory/native methods only.
#include "game/clone_stance.cpp"
#include <cassert>
#include <cstdio>
namespace aimp {void LogWrite(const char*,const char*,...) {}}
namespace {
uintptr_t memory=0,player=0,body=0;int crouches=0,stands=0;bool focus=true;
void W(uintptr_t at,uint32_t value){memcpy(reinterpret_cast<void*>(at),&value,4);}
void B(uintptr_t at,uint8_t value){*reinterpret_cast<uint8_t*>(at)=value;}
bool Focus(){return focus;}
void __fastcall Crouch(void* actor,void*){assert(reinterpret_cast<uintptr_t>(actor)==body);++crouches;B(body+0x2AF,1);}
void __fastcall Stand(void* actor,void*){assert(reinterpret_cast<uintptr_t>(actor)==body);++stands;B(body+0x2AF,0);}
void Setup(){
    memset(reinterpret_cast<void*>(memory),0,0x1400000);
    aimp::stanceBase=memory;aimp::stanceInstalled=true;aimp::stancePending={};
    aimp::stanceFocused=&Focus;aimp::crouchFn=reinterpret_cast<aimp::StanceFn>(&Crouch);aimp::standFn=reinterpret_cast<aimp::StanceFn>(&Stand);
    focus=true;crouches=stands=0;player=memory+0x2000;body=memory+0x8000;
    W(memory+0x1307A48,player);W(memory+0x1307A48+0xB0,body);
    W(player,memory+0xEF5D80);W(player+0x50,1);W(player+0x7C8,111);
    W(player+0x728,memory+0x12000);W(player+0x1160,memory+0x12100);
    W(body,memory+0xEF5D80);W(body+0x50,10);W(body+0x7C8,222);
    W(body+0x54,123);W(body+0x58,456);W(body+0x33C,1000);W(body+0x2CF0,1);
    W(body+0x728,memory+0x13000);W(body+0x1160,memory+0x13100);W(body+0x1164,1);
    W(memory+0x13100,memory+0x13200);W(memory+0x13200,memory+0xE01000);W(memory+0xE0103C,memory+0x20000);
}
}
int main(){
    static_assert(sizeof(uintptr_t)==4);
    memory=reinterpret_cast<uintptr_t>(VirtualAlloc(nullptr,0x1400000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(memory);
    Setup();assert(!aimp::CloneStanceQueue(1,player));
    assert(aimp::CloneStanceQueue(10,body));assert(!aimp::CloneStanceQueue(10,body));
    assert(!crouches);aimp::CloneStanceTick(player);assert(!crouches);
    aimp::CloneStanceTick(body);assert(crouches==1 && !stands && aimp::StanceWord(player+0x2AC)==0);
    aimp::CloneStanceTick(body);assert(crouches==1);
    assert(aimp::CloneStanceQueue(10,body));aimp::CloneStanceTick(body);assert(stands==1);
    Setup();W(body+0x2CF0,2);assert(aimp::CloneStanceQueue(10,body));aimp::CloneStanceTick(body);assert(crouches==1);
    Setup();B(body+0x2AF,1);B(body+0x2B4,1);assert(!aimp::CloneStanceQueue(10,body));
    Setup();W(body+0x1164,0);assert(!aimp::CloneStanceQueue(10,body));
    Setup();W(body+0x728,memory+0x12000);assert(!aimp::CloneStanceQueue(10,body));
    Setup();W(body+0x1160,memory+0x12100);assert(!aimp::CloneStanceQueue(10,body));
    Setup();W(body+0x31C,memory+0x14000);B(memory+0x14048,1);assert(!aimp::CloneStanceQueue(10,body));
    Setup();assert(aimp::CloneStanceQueue(10,body));B(body+0x297,1);aimp::CloneStanceTick(body);assert(!crouches);
    Setup();assert(aimp::CloneStanceQueue(10,body));W(body+0x33C,0);aimp::CloneStanceTick(body);assert(!crouches);
    Setup();assert(aimp::CloneStanceQueue(10,body));W(body+0x50,11);aimp::CloneStanceTick(body);assert(!crouches);
    Setup();assert(aimp::CloneStanceQueue(10,body));W(body+0x1164,2);aimp::CloneStanceTick(body);assert(!crouches);
    Setup();assert(aimp::CloneStanceQueue(10,body));B(body+0x2AF,1);aimp::CloneStanceTick(body);assert(!crouches && !stands);
    Setup();assert(aimp::CloneStanceQueue(10,body));aimp::stancePending.at=GetTickCount()-251;aimp::CloneStanceTick(body);assert(!crouches);
    Setup();assert(aimp::CloneStanceQueue(10,body));focus=false;aimp::CloneStancePoll();aimp::CloneStanceTick(body);assert(!crouches);
    Setup();assert(aimp::CloneStanceQueue(10,body));aimp::CloneStanceClear();aimp::CloneStanceTick(body);assert(!crouches);
    VirtualFree(reinterpret_cast<void*>(memory),0,MEM_RELEASE);
    puts("clone stance PASS: phase-only dispatch, clone/player isolation, stance toggle, forced-low/first-person/stack/identity/combat/deadline guards (mock native methods only)");
}
