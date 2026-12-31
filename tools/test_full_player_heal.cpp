// game/full_player_heal.cpp: what happens to a partner's medkit use the copy cannot repeat. The native use itself only runs in the game.
#include <windows.h>
#include "../src/game/full_player_heal.h"
#include "../src/game/full_player_equipment.h"
#include "../src/game/full_player_held.h"
#include "../src/game/full_player_copy.h"
#include "../src/game/native_health_sync.h"
#include "../src/game/character_spawn.h"
#include "../src/net/session_timeouts.h"
#include "../src/core/hooks.h"
#include "../src/core/log.h"
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
DWORD TestHealTick();
#define GetTickCount TestHealTick
#include "../src/game/full_player_heal.cpp"
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <vector>
namespace fixture {
std::vector<uint8_t> image(0x1360000);alignas(16) uint8_t body[0x4000]{},local[0x100]{},inventory[0x4000]{};
aimp::FullPlayerNativeContext context;bool haveContext=true;aimp::FullPlayerRemoteSnapshot remote;aimp::FullPlayerEquipmentSnapshot equipment;
uint32_t now=1000,given=0,givenMaximum=0;unsigned gives=0;
template<class T> uintptr_t P(T* p){return reinterpret_cast<uintptr_t>(p);}
void W(uintptr_t at,uint32_t v){std::memcpy(reinterpret_cast<void*>(at),&v,4);}
void Setup(){
    aimp::base=P(image.data());aimp::installed=true;W(aimp::base+0x134EF40,uint32_t(aimp::base));
    static bool once=false;if(!once){once=true;InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::base+0x134EF48));}
    context={};context.base=aimp::base;context.body=P(body);context.id=5;context.local=P(local);context.localId=1;context.inventory=P(inventory);context.generation=3;haveContext=true;
    remote={};remote.active=remote.bound=remote.verified=remote.baseline=true;remote.peerId=77;remote.epoch=88;remote.generation=3;remote.actorId=5;
    equipment={};equipment.appliedRevision=4;W(P(body)+0x33C,1000u<<16|300);gives=0;now=1000;aimp::FullPlayerHealClear();}
aimp::FullPlayerHealEvent Dose(uint32_t revision){aimp::FullPlayerHealEvent e;e.revision=revision;e.sourceMs=900;e.itemKey=700;e.beforeCount=2;e.equipmentRevision=4;e.recipeLevel=1;return e;}
void Phase(){aimp::FullPlayerHealPhase(context);}
void Passed(uint32_t revision,unsigned soft){const auto s=aimp::FullPlayerHealRead();assert(!s.failed&&!s.pending&&s.appliedRevision==revision&&s.softFailures==soft);}
}
DWORD TestHealTick(){return fixture::now;}
namespace aimp {
void LogWrite(const char*,const char*,...){}
bool HookFunction(void*,void*,void**){return false;}
uint32_t CharacterSpawnGeneration(){return 3;}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool){out=fixture::context;return fixture::haveContext;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){return fixture::remote;}
bool FullPlayerCaptureLocalState(FullPlayerRemoteState&,uint32_t,uint32_t){return false;}
FullPlayerEquipmentSnapshot FullPlayerEquipmentRead(){return fixture::equipment;}
bool FullPlayerEquipmentCapture(FullPlayerEquipmentState&,uint32_t,uint32_t){return false;}
bool FullPlayerHeldRetainedInventory(uintptr_t,FullPlayerNativeContext&){return false;}
bool FullPlayerHeldOwnedRuntime(uintptr_t,FullPlayerNativeContext&,bool){return false;}
NativePlayerHealthSnapshot NativePlayerHealthRead(bool){return {};}
bool NativeHealthSyncSuppress(uintptr_t){return true;}
const char* NativePlayerHealthSeedCopy(uint32_t health,uint32_t maximum){++fixture::gives;fixture::given=health;fixture::givenMaximum=maximum;return "queued";}
}
int main(){using namespace aimp;using namespace fixture;
    // Its item is not in the copy's hand: passed over, nothing is written, the host still gives the health (50 %, 75 % with the recipe).
    Setup();assert(FullPlayerHealSubmit(77,88,3,Dose(1),true,0)&&FullPlayerHealRead().pending);Phase();Passed(1,1);assert(gives==1&&given==800&&givenMaximum==1000);
    auto better=Dose(2);better.recipeLevel=2;assert(FullPlayerHealSubmit(77,88,3,better,true,0));Phase();Passed(2,2);assert(gives==2&&given==1000);   // never above the maximum
    assert(FullPlayerHealSubmit(77,88,3,better,true,0)&&!FullPlayerHealRead().pending);Phase();assert(gives==2);                                   // a repeated one is only acknowledged
    assert(FullPlayerHealSubmit(77,88,3,Dose(5),true,9000));Phase();Passed(5,3);                                                                   // late, and after one its owner gave up
    // Without authority (the client's copy of the host) no health is touched; a dead copy gets none.
    Setup();assert(FullPlayerHealSubmit(77,88,3,Dose(1),false,0));Phase();Passed(1,1);assert(!gives);
    Setup();W(P(body)+0x33C,1000u<<16);assert(FullPlayerHealSubmit(77,88,3,Dose(1),true,0));Phase();Passed(1,1);assert(!gives);
    // Grabbed or hidden right after the use: it waits, and its time starts when the copy is free again.
    Setup();assert(FullPlayerHealSubmit(77,88,3,Dose(1),true,0));remote.pairedHeld=true;
    for(int i=0;i<30;++i){now+=1000;Phase();assert(FullPlayerHealRead().pending);}
    remote.pairedHeld=false;equipment.appliedRevision=3;now+=1000;Phase();assert(FullPlayerHealRead().pending);now+=kUseMs;Phase();Passed(1,1);assert(gives==1);
    // ... but not for ever.
    Setup();assert(FullPlayerHealSubmit(77,88,3,Dose(1),true,0));remote.pairedHeld=true;now+=session_timeouts::kNativeApplicationMs+1;Phase();Passed(1,1);
    // The use's own animation already plays on the copy (no baseline): admitted all the same.
    Setup();remote.baseline=false;assert(FullPlayerHealSubmit(77,88,3,Dose(1),true,0)&&FullPlayerHealRead().pending);
    // The copy went: no pointer of it is used, no health given, and nothing is failed.
    Setup();assert(FullPlayerHealSubmit(77,88,3,Dose(1),true,0));haveContext=false;Phase();Passed(1,1);assert(!gives);
    // One the copy never admitted (a hold that does not end): passed over from outside, once.
    Setup();remote.scriptedHeld=true;assert(!FullPlayerHealSubmit(77,88,3,Dose(1),true,0));FullPlayerHealPassOver(77,88,3,Dose(1),true,"medical_use_not_admitted");
    Passed(1,1);assert(gives==1);FullPlayerHealPassOver(77,88,3,Dose(1),true,"again");Passed(1,1);assert(gives==1);
    remote.scriptedHeld=false;assert(FullPlayerHealSubmit(77,88,3,Dose(2),true,0));FullPlayerHealTwinFail();Phase();Passed(2,2);
    std::puts("medkits: a use the copy cannot repeat is passed over, heals all the same, and ends nothing PASS");return 0;
}
