#include "game/full_player_held.h"
#include "game/full_player_equipment.h"
#include "game/full_player_retirement.h"
#include "game/full_player_catalog_lifetime.h"
#include "game/full_player_copy.h"
#include "game/full_player_heal.h"
#include "game/full_player_ownership.h"
#include "game/character_spawn.h"
#include "game/device_screens.h"
#include "game/inventory_held.h"
#include "core/hooks.h"
#include "core/log.h"
#include "game/private_hiding_graph.h"
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <cstdio>

namespace aimp { namespace {
uintptr_t base=0,catalog=0,manager=0,pool=0,world=0;
bool installed=false,ready=false,retired=false;
std::atomic<bool> revoked{true};
FullPlayerNativeContext owner{};
uint64_t ownerPeer=0,ownerEpoch=0;
// The first native inconsistency of this copy's held items; every new one says its name in the log once. It ends this copy's held
// items (Current(true)) and never outlives it: the next copy starts without it (HeldLeftover).
struct Fault {
    const char* why=nullptr;
    void operator=(const char* next){if(next&&next!=why)AIMP_WARN("full-player held: fault %s (generation %u, copy id %u)",next,owner.generation,owner.id);why=next;}
    operator const char*()const{return why;}
} fault;
const char* rebindRefusal="";   // why the last take-over of a retired copy's held catalog was refused
struct Item {uintptr_t item=0;uint32_t key=0;unsigned definition=0;};
Item items[FullPlayerHeldKinds]{};unsigned itemCount=0;
// Strong logical roots are deliberately retained in the one-shot private copy
// lifetime. They classify late queued GIVE/despawn without pointer reuse.
struct Lease {uintptr_t strong=0,entity=0,runtime=0;full_player_equipment::Root root{};uint32_t pair[2]{};
    bool timerPending=false,timerStarted=false;float timerSeconds=0;uint32_t timerQueuedAt=0;
    bool given=false;}; // Its GIVE_TO_PLAYER reached the copy: this graph does not give itself again.
Lease leases[kHeldGraphs]{};unsigned leaseCount=0;
FullPlayerRetirementReceipt retirementReceipt{};
FullPlayerEquipmentRetirementSnapshot retirementState{};
// Saved independently of the leases: release callbacks may reenter classifiers
// while 673C0 is still using the exact original root.
full_player_equipment::Root retirementRoots[kHeldGraphs]{};
bool retirementCompleted[kHeldGraphs]{};
uintptr_t retirementPool=0;
uintptr_t retirementSharedCatalog=0,retirementSharedItems[FullPlayerHeldKinds]{};
struct RetiredDefinition {uint32_t key=0,type=0,kind=0;unsigned definition=0;};
RetiredDefinition retirementDefinitions[FullPlayerHeldKinds]{};
unsigned retirementDefinitionCount=0;
thread_local bool creating=false,retiring=false;
thread_local Lease* spawning=nullptr;
thread_local Lease* despawning=nullptr;
thread_local Lease* monitoring=nullptr;
thread_local uintptr_t monitoringInput=0;
thread_local bool activating=false;
thread_local bool copyUpdate=false;
std::atomic<bool> ownerHolds{false};   // its owner has the item out (the last look applied): only then do its buttons reach the item's script
alignas(16) uint8_t neutralMonitorRoot[0xC20]{};
uintptr_t monitorRootContinuation=0,originalMonitorRoot=0;
using Build=bool(__thiscall*)(void*,uintptr_t);
using Spawn=bool(__thiscall*)(void*,uintptr_t*,const void*);
using Lookup=uintptr_t(__thiscall*)(void*,const char*,unsigned);
using PairIndex=int(__thiscall*)(void*,const uint32_t*);
using DropRow=void(__thiscall*)(void*,int);
using Assign=void(__thiscall*)(void*,const void*);
using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const uint32_t*);
using Index=int(__thiscall*)(void*,uintptr_t);
using Count=uint32_t(__thiscall*)(void*,int);
using Grant=bool(__thiscall*)(void*,uintptr_t,uint32_t);
using Debit=uint32_t(__thiscall*)(void*,uintptr_t,unsigned);
using ClearRow=void(__thiscall*)(void*,unsigned);
using Queue=void(__thiscall*)(void*,uintptr_t,unsigned,unsigned);
using CommitQueue=void(__thiscall*)(void*);
using Detach=void(__thiscall*)(void*,unsigned,unsigned);
using Device=uintptr_t(__thiscall*)(void*);
using Activate=void(__thiscall*)(void*);
using Seconds=float(__thiscall*)(void*,const void*);
using Ui=uintptr_t(__thiscall*)(void*,const char*);
using UiBusy=bool(__thiscall*)(void*);
using TakeItem=bool(__thiscall*)(void*,uintptr_t);
Activate originalActivate=nullptr;Seconds originalSeconds=nullptr;Ui originalUi=nullptr;UiBusy originalUiBusy=nullptr;
Spawn originalMonitor=nullptr;Device originalDevice=nullptr;
Spawn originalNotifyRemaining=nullptr,originalNotifyExpired=nullptr;
Build originalBuild=nullptr;Spawn originalSpawn=nullptr,originalDespawn=nullptr;
Lookup originalLookup=nullptr;PairIndex originalPairIndex=nullptr;DropRow originalDrop=nullptr;
Index nativeIndex=nullptr;Count nativeCount=nullptr;Grant nativeGrant=nullptr;Debit nativeDebit=nullptr;
ClearRow nativeClear=nullptr;Queue nativeQueue=nullptr;CommitQueue nativeCommit=nullptr,nativeRedraw=nullptr;Detach nativeDetach=nullptr;TakeItem nativeTake=nullptr;
bool Copy(uintptr_t at,void* out,size_t size){__try{std::memcpy(out,reinterpret_cast<void*>(at),size);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return at&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t out=0;Read(at,&out);return out;}
bool Byte(uintptr_t at,uint8_t& out){return at&&Copy(at,&out,1);}
struct Execution {CRITICAL_SECTION* lock=nullptr;bool valid=false;
    Execution(){if(!installed)return;const auto before=Word(base+0x134EF40);if(!before)return;
        lock=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(lock);
        valid=Word(base+0x134EF40)==before;}
    ~Execution(){if(lock)LeaveCriticalSection(lock);}};
bool Same(const FullPlayerNativeContext& a,const FullPlayerNativeContext& b){return a.base==b.base&&a.body==b.body&&a.id==b.id&&
    a.inventory==b.inventory&&a.local==b.local&&a.localId==b.localId&&a.generation==b.generation;}
bool Enumerate(uintptr_t source,Item* out,unsigned& count);
bool Flags(uintptr_t item,uint8_t& flags);
bool RetirementGlobals(){
    return retirementState.prepared&&base==retirementReceipt.owner.base&&
        CharacterSpawnGeneration()==retirementReceipt.owner.generation&&
        Word(base+0x134EF40)==retirementReceipt.manager&&
        Word(base+0x134EF3C)==retirementPool&&Word(base+0x12F0C88)==retirementReceipt.world;
}
bool RetirementCatalogNeutral(){
    if(!ready)return !leaseCount;
    Item actual[FullPlayerHeldKinds]{};unsigned count=0;
    if(!Enumerate(catalog,actual,count)||count!=itemCount)return false;
    for(unsigned i=0;i<count;++i){uint32_t backlink=0;uint8_t flags=0;
        if(actual[i].item!=items[i].item||actual[i].key!=items[i].key||actual[i].definition!=items[i].definition||
           !Read(actual[i].item+0x4C,&backlink)||backlink||!Flags(actual[i].item,flags)||flags)return false;}
    return true;
}
bool Current(bool active){
    FullPlayerNativeContext c;
    if(retirementState.prepared)return false; // Old body can already be freed.
    if(!ready||!FullPlayerCopyContext(c,false)||!Same(c,owner)||CharacterSpawnGeneration()!=owner.generation||
       Word(base+0x134EF40)!=manager||Word(base+0x134EF3C)!=pool||Word(base+0x12F0C88)!=world||
       Word(owner.inventory+0x3BC0)!=owner.body||Word(owner.body+0x50)!=owner.id||Word(owner.local+0x50)!=owner.localId)return false;
    if(!active)return true;
    const auto admitted=FullPlayerRemoteGetSnapshot();
    return !revoked.load()&&!fault&&admitted.active&&admitted.bound&&admitted.verified&&!admitted.restartRequired&&
        admitted.generation==owner.generation&&admitted.actorId==owner.id&&admitted.peerId==ownerPeer&&admitted.epoch==ownerEpoch;
}
bool Enumerate(uintptr_t source,Item* out,unsigned& count){
    count=0;if(!source||Word(source)!=base+0xEF3EA4||!Word(source+0x48)||Word(source+0x48)>4096)return false;
    uintptr_t node=Word(source+4),prior=0;unsigned visited=0,mask=0;
    while(node){if(++visited>4096||Word(node+4)!=prior)return false;const auto item=Word(node);if(!item)return false;
        const auto definition=inventory_held::Index(base,item,Copy);
        if(definition>=0){if(count==FullPlayerHeldKinds||(mask&(1u<<definition))||!Word(item+0x14))return false;
            mask|=1u<<definition;out[count++]={item,Word(item+0x14),unsigned(definition)};}
        prior=node;node=Word(node+8);
    }
    if(prior!=Word(source+8)||mask!=(1u<<inventory_held::Count)-1)return false;
    std::sort(out,out+count,[](const Item& a,const Item& b){return a.key<b.key;});
    for(unsigned i=1;i<count;++i)if(out[i].key==out[i-1].key)return false;return true;
}
int PrivateItem(uintptr_t item){for(unsigned i=0;i<itemCount;++i)if(items[i].item==item)return int(i);return -1;}
bool Amount(uintptr_t inventory,const Item& item,uint32_t& count){
    count=0;const auto index=nativeIndex(reinterpret_cast<void*>(inventory),item.item);
    if(index==-1)return inventory_held::RowFree(item.item,Word);
    if(index<0||index>=34||Word(inventory+0x68+20*index)!=item.item||Word(item.item+0x4C)!=inventory+0x68+20*index)return false;
    count=nativeCount(reinterpret_cast<void*>(inventory),index);
    return count<=inventory_held::Definitions[item.definition].limit;
}
Lease* Graph(uintptr_t entity){
    if(!leaseCount)return nullptr;
    // Its ancestry once, then every graph against it (up to kHeldGraphs of them).
    uintptr_t cursor=entity;uint32_t seen[64]{};unsigned count=0;
    while(cursor&&count<64){bool repeat=false;
        for(unsigned n=0;n<count;++n)repeat|=seen[n]==cursor;if(repeat)break;seen[count++]=uint32_t(cursor);
        const auto parent=Word(cursor+8);if(!parent||!Word(parent+4))break;cursor=Word(parent+12);}
    for(unsigned i=0;i<leaseCount;++i){const auto& root=leases[i].root;if(!root.allocation||!root.entity)continue;
        bool within=false;for(unsigned n=0;n<count&&!within;++n)within=seen[n]==root.entity;
        // Classification also retains a graph whose native id was invalid at
        // construction: it must be refused, never fall through to local GIVE.
        if(within&&Word(root.allocation+12)==root.entity&&Word(root.allocation+4)&&Word(root.entity+12)==root.id)return leases+i;
    }
    return nullptr;
}
bool Runtime(const Lease& lease,uintptr_t runtime){return runtime&&lease.runtime==runtime&&lease.entity&&
    full_player_equipment::Contains(lease.root,uint32_t(lease.entity),Read)&&Word(lease.entity)==base+0xE23410&&
    Word(lease.entity+0x14)==base+0xE23078&&Word(lease.entity+0x20)==runtime&&Word(runtime+0x48)==9&&
    Word(runtime+0x14)==lease.pair[0]&&Word(runtime+0x18)==lease.pair[1]&&lease.pair[0]&&lease.pair[1]&&PrivateItem(Word(runtime+0x44))>=0;}
bool Flags(uintptr_t item,uint8_t& flags){uint8_t activated=0,expired=0;
    if(!Byte(item+0x6C,activated)||!Byte(item+0x74,expired)||activated>1||expired>1)return false;
    flags=activated|(expired<<1);return true;}
bool Capture(uintptr_t inventory,uintptr_t body,const Item* catalogItems,unsigned count,FullPlayerHeldState& out){
    out={};if(!inventory||!body||Word(inventory+0x3BC0)!=body)return false;out.count=uint8_t(count);
    for(unsigned i=0;i<count;++i){uint32_t amount=0;if(!Amount(inventory,catalogItems[i],amount))return false;out.items[i]={catalogItems[i].key,amount};}
    const auto controller=Word(body+0x1100),runtime=Word(controller+9*4);
    if(!controller||Word(controller+0x1528)!=body)return false;
    if(runtime){const auto asset=Word(runtime+0x44);bool found=false;
        for(unsigned i=0;i<count;++i)if(catalogItems[i].item==asset){out.itemKey=catalogItems[i].key;found=true;break;}
        if(!found||Word(runtime+0x28)!=body||Word(runtime+0x2C)!=Word(body+0x50)||Word(runtime+0x48)!=9||!Flags(asset,out.flags))return false;
        if((out.flags&3)==1&&(!Copy(asset+0x70,&out.remainingSeconds,4)||
           (inventory_held::Index(base,asset,Copy)==0&&out.remainingSeconds<=0)))return false;}
    return FullPlayerHeldValid(out);
}
bool __fastcall BuildHeld(void* self,void*,uintptr_t item){
    Execution execution;const auto inventory=reinterpret_cast<uintptr_t>(self);
    if(!ready||inventory!=owner.inventory)return originalBuild(self,item);
    if(!execution.valid||!Current(true)||PrivateItem(item)<0||leaseCount==kHeldGraphs){fault="held_graph_creation_authority_or_capacity";return false;}
    const bool previous=creating;creating=true;const bool result=originalBuild(self,item);creating=previous;
    if(!result)fault="native_held_graph_creation_refused";return result;
}
bool __fastcall Monitor(void* self,void*,uintptr_t* handle,const void* trigger){
    Execution execution;auto* lease=Graph(reinterpret_cast<uintptr_t>(self)-0x14);
    if(!lease)return originalMonitor(self,handle,trigger);
    if(!execution.valid||!Current(false)||Word(reinterpret_cast<uintptr_t>(self))!=base+0xE58FF8)return true;
    auto* prior=monitoring;const auto priorInput=monitoringInput;monitoring=lease;
    // Flare_Held and small_medikit_held listen for the reload button. With the revolver out that is a reload, not a lit flare or an injection.
    monitoringInput=Current(true)&&ownerHolds.load()?FullPlayerCopyPrivateInput(owner.body):0;
    const auto result=originalMonitor(self,handle,trigger);monitoring=prior;monitoringInput=priorInput;return result;
}
// HeldItem_AINotifier (Flare_Held DC5F1E9E): 126E50 stores the authored timer's time_left in the held item (+70),
// 126F50 its expiry (+74). Both act only for an owner with spec+1C and spec+1F. The copy's +1F is 0 outside its own
// simulation windows, and graph triggers run outside them: its lit flare never had a remaining time, so equipment
// waited for that readback forever, with every later transition (the throw) behind it. Open the copy's window here.
bool HeldNotifier(Spawn original,void* self,uintptr_t* handle,const void* trigger){
    Execution execution;const auto* lease=Graph(reinterpret_cast<uintptr_t>(self)-0x14);
    if(!lease)return original(self,handle,trigger);
    const bool window=execution.valid&&Current(true)&&FullPlayerOwnershipEnterHeld(owner.body);
    const bool result=original(self,handle,trigger);
    if(window)FullPlayerOwnershipLeaveHeld();
    return result;
}
bool __fastcall NotifyRemaining(void* self,void*,uintptr_t* handle,const void* trigger){return HeldNotifier(originalNotifyRemaining,self,handle,trigger);}
bool __fastcall NotifyExpired(void* self,void*,uintptr_t* handle,const void* trigger){return HeldNotifier(originalNotifyExpired,self,handle,trigger);}
uintptr_t __fastcall MonitorDevice(void* self,void*){
    // An exact private authored monitor has no local OS/device participant.
    if(monitoring&&reinterpret_cast<uintptr_t>(_ReturnAddress())==base+0x1A87A9)return 0;
    return originalDevice(self);
}
uintptr_t __fastcall PrivateUi(void* self,void*,const char* name){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    if(FullPlayerHealSuppressUi(caller))return 0;
    if((activating&&caller==base+0x39CB82)||(monitoring&&caller==base+0x1A8C4C))return 0;
    // 2807D0 lets the aim (the motion tracker held up, a weapon aimed) go while the terminal movie runs. It runs for the partner's terminal too
    // (device_screens.h), and this machine's own terminal is not the copy's.
    if(caller==base+0x28083E&&(copyUpdate||DeviceScreensPartnersTerminal()))return 0;
    // "pickupOverlay" is this machine's own player's as well: the copy's aim, use of an item and melee swing.
    if(copyUpdate&&(caller==base+0x280819||caller==base+0x278219||caller==base+0x27B7DA))return 0;
    return originalUi(self,name);
}
bool __fastcall PrivateUiBusy(void* self,void*){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    if(monitoring&&(caller==base+0x1A8AAC||caller==base+0x1A8CB5))return false;
    // The copy's own update: slot selection (27EDE0), taking a queued item (before 27C5A0), the start of a melee swing (27B720) and the aim
    // (2807D0) all stand still while a UI is open. That UI is this machine's own player's.
    if(copyUpdate&&(caller==base+0x27EE5C||caller==base+0x280766||caller==base+0x27B819||caller==base+0x2807F7))return false;
    return originalUiBusy(self);
}
void __fastcall ActivateHeld(void* self,void*){
    Execution execution;
    if(!ready||reinterpret_cast<uintptr_t>(self)!=owner.inventory){originalActivate(self);return;}
    if(retirementState.prepared)return;
    const auto selectedItem=Word(owner.inventory+0x3BC8);
    if(inventory_held::Index(base,selectedItem,Copy)==12&&!FullPlayerHealActivationAllowed(owner.inventory,selectedItem))return;
    const auto runtime=Word(Word(owner.body+0x1100)+9*4);FullPlayerNativeContext actual;
    if(!execution.valid||!Current(true)||!FullPlayerHeldOwnedRuntime(runtime,actual)||
       Word(owner.inventory+0x3BC8)!=Word(runtime+0x44)){fault="held_activation_owner_changed";return;}
    const bool prior=activating;activating=true;originalActivate(self);activating=prior;
}
float DelaySeconds(void* self,const void* handle,uintptr_t caller){
    if(caller!=base+0x163014)return originalSeconds(self,handle);
    Execution execution;const auto entity=reinterpret_cast<uintptr_t>(self)-0x14;auto* lease=Graph(entity);
    if(!lease||!lease->timerPending||Word(entity+12)!=0x34BE25B6||Word(entity+0x14)!=base+0xE3A908)
        return originalSeconds(self,handle);
    if(!execution.valid||!Current(true)||!Runtime(*lease,lease->runtime)||
       inventory_held::Index(base,Word(lease->runtime+0x44),Copy)!=0){fault="held_timer_owner_changed";return 0;}
    // Native TriggerDelay still constructs its timer, emits time_left and owns
    // expiration. Only this exact Flare_Held Sec operand is receiver-supplied.
    const float seconds=std::max(0.0f,lease->timerSeconds-float(uint32_t(GetTickCount()-lease->timerQueuedAt))*.001f);
    lease->timerPending=false;lease->timerStarted=true;return seconds;
}
float __fastcall HeldDelaySeconds(void* self,void*,const void* handle){
    return DelaySeconds(self,handle,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
uintptr_t __cdecl MonitorInputRoot(){
    if(!monitoring)return Word(base+0x1359B44);
    // Original operands range from root+284..C18; private native logical
    // input begins at root+48. No object header or singleton is replaced.
    return monitoringInput?monitoringInput-0x48:reinterpret_cast<uintptr_t>(neutralMonitorRoot);
}
__declspec(naked) void MonitorRootOperand(){
    __asm {
        pushfd
        pushad
        mov ebp,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        call MonitorInputRoot
        mov [ebp+16],eax
        fxrstor [esp]
        mov esp,ebp
        popad
        popfd
        jmp dword ptr [monitorRootContinuation]
    }
}
bool __fastcall SpawnHeld(void* self,void*,uintptr_t* handle,const void* trigger){
    Execution execution;auto* lease=Graph(reinterpret_cast<uintptr_t>(self)-0x14);
    if(!lease)return originalSpawn(self,handle,trigger);
    if(!execution.valid||!Current(true)||Word(reinterpret_cast<uintptr_t>(self))!=base+0xE23078){fault="held_spawn_authority_changed";return false;}
    auto* previous=spawning;spawning=lease;const bool result=originalSpawn(self,handle,trigger);spawning=previous;
    const auto entity=reinterpret_cast<uintptr_t>(self)-0x14,runtime=Word(entity+0x20);
    if(result&&runtime){lease->entity=entity;lease->runtime=runtime;lease->pair[0]=Word(runtime+0x14);lease->pair[1]=Word(runtime+0x18);}
    if(!result||!Runtime(*lease,runtime)){fault="native_held_spawn_readback_failed";return false;}return true;
}
uintptr_t __fastcall LookupItem(void* self,void*,const char* name,unsigned flags){
    if(!spawning||reinterpret_cast<uintptr_t>(_ReturnAddress())!=base+0x148E44)return originalLookup(self,name,flags);
    if(!Current(true))return 0;const auto item=originalLookup(reinterpret_cast<void*>(catalog),name,flags);
    return PrivateItem(item)>=0?item:0;
}
bool __fastcall DespawnHeld(void* self,void*,uintptr_t* handle,const void* trigger){
    Execution execution;auto* lease=Graph(reinterpret_cast<uintptr_t>(self)-0x14);
    if(!lease)return originalDespawn(self,handle,trigger);
    // The item in the hand when its copy is retired: FullPlayerHeldRetire has despawned it, but its graph lives until the body goes,
    // and the graph's own shutdown (543600 -> 53A9D0 "on_revert" -> 53A410 clears the spawned bit -> 537670 "on_despawn") comes here
    // once more, after the retirement was prepared. Nothing is left to despawn (and the original looks in the own player's
    // inventory). It was a fault for a while, and the next level's copy was refused for it.
    if(execution.valid&&retirementState.prepared&&!lease->runtime&&!Word(reinterpret_cast<uintptr_t>(self)+0xC)&&
       Word(reinterpret_cast<uintptr_t>(self))==base+0xE23078){
        AIMP_INFO("full-player held: the shutdown of graph %08X asks for a despawn that is already done (retirement %llu)",
            unsigned(lease->root.allocation),static_cast<unsigned long long>(retirementState.serial));return true;}
    if(!execution.valid||!Current(false)||Word(reinterpret_cast<uintptr_t>(self))!=base+0xE23078){fault="held_despawn_lifetime_changed";return false;}
    const auto runtime=Word(reinterpret_cast<uintptr_t>(self)+0xC);
    if(runtime&&!Runtime(*lease,runtime)){fault="held_despawn_runtime_changed";return false;}
    auto* previous=despawning;despawning=lease;const auto result=originalDespawn(self,handle,trigger);despawning=previous;
    if(Word(reinterpret_cast<uintptr_t>(self)+0xC)){fault="held_despawn_readback_failed";return false;}
    lease->runtime=0;return result;
}
int __fastcall HeldPairIndex(void* self,void*,const uint32_t* pair){
    if(!despawning||reinterpret_cast<uintptr_t>(_ReturnAddress())!=base+0x123F84)return originalPairIndex(self,pair);
    if(!Current(false))return -1;
    return originalPairIndex(reinterpret_cast<void*>(owner.inventory),pair);
}
void __fastcall HeldDrop(void* self,void*,int index){
    if(!despawning||reinterpret_cast<uintptr_t>(_ReturnAddress())!=base+0x123F90){originalDrop(self,index);return;}
    if(!Current(false)||index<0||index>=34)return;
    const auto row=owner.inventory+0x68+20*index;
    if(PrivateItem(Word(row))<0||Word(row+4)!=despawning->runtime){fault="held_despawn_row_mismatch";return;}
    if(retiring)nativeClear(reinterpret_cast<void*>(owner.inventory),unsigned(index));
    else originalDrop(reinterpret_cast<void*>(owner.inventory),index);
}
// The copy's current graph (inventory+3BCC) still has its GIVE queued: 27C5A0 commits the selection and builds the
// graph (39BCB0) one or more trigger passes before the runtime reaches slot 9.
bool GivePending(uintptr_t inventory){const auto graph=Word(inventory+0x3BCC);
    if(graph)for(unsigned i=0;i<leaseCount;++i)if(leases[i].root.allocation==graph)return !leases[i].given;
    return false;}
bool Signature(uintptr_t rva,const uint8_t* bytes,unsigned count){uint8_t actual[20]{};return count<=sizeof(actual)&&Copy(base+rva,actual,count)&&!std::memcmp(actual,bytes,count);}
}
bool FullPlayerHeldInstall(uintptr_t module){
    if(installed)return base==module;base=module;
    uint8_t spawn[]={0x6A,0xFF,0x68,0,0,0,0,0x64,0xA1,0,0,0,0};uint32_t seh=uint32_t(base+0xD22F10);std::memcpy(spawn+3,&seh,4);
    uint8_t despawn[]={0xA1,0,0,0,0,0x83,0xEC,8,0x56};uint32_t singleton=uint32_t(base+0x12F0C88);std::memcpy(despawn+1,&singleton,4);
    const uint8_t build[]={0x6A,0xFF,0x64,0xA1,0,0,0,0};
    const uint8_t lookup[]={0x53,0x56,0x8B,0x71,4,0x57,0x85,0xF6};
    const uint8_t pair[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x33,0xC0};
    const uint8_t drop[]={0x8B,0x44,0x24,4,0x55,0x8B,0xE9};
    const uint8_t queue[]={0x8B,0x44,0x24,4,0x39,0x81,0xEC,0x3B,0,0};
    const uint8_t commit[]={0x8B,0x91,0xF0,0x3B,0,0,0x33,0xC0};
    const uint8_t monitor[]={0x55,0x8B,0xEC,0x83,0xE4,0xC0,0x83,0xEC,0x34};
    const uint8_t device[]={0x8B,0x81,0x70,0x4A,0,0,0xC3};
    const uint8_t activate[]={0x64,0xA1,0,0,0,0,0x6A,0xFF};
    const uint8_t seconds[]={0x55,0x8B,0xEC,0x51,0x8B,0x55,8,0xD9,0xE8};
    const uint8_t ui[]={0x83,0xEC,8,0x53,0x55,0x56,0x8B,0xF1};
    const uint8_t uiBusy[]={0x33,0xC0,0x39,0x81,0x84,0x70,2,0,0x0F,0x95,0xC0,0xC3};
    const uint8_t redraw[]={0x8A,0x81,0xF4,0x3B,0,0,0x84,0xC0};
    uint8_t remaining[]={0x6A,0xFF,0x68,0,0,0,0,0x64,0xA1,0,0,0,0};uint32_t notifySeh=uint32_t(base+0xD21468);std::memcpy(remaining+3,&notifySeh,4);
    const uint8_t expired[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68};
    uint8_t monitorRoot[]={0x8B,0x1D,0,0,0,0};uint32_t inputRoot=uint32_t(base+0x1359B44);std::memcpy(monitorRoot+2,&inputRoot,4);
    if(!Signature(0x148CA0,spawn,sizeof(spawn))||!Signature(0x123F60,despawn,sizeof(despawn))||!Signature(0x39BCB0,build,sizeof(build))||
       !Signature(0x3A19C0,lookup,sizeof(lookup))||!Signature(0x37F5F0,pair,sizeof(pair))||!Signature(0x3B36D0,drop,sizeof(drop))||
       !Signature(0x373AC0,queue,sizeof(queue))||!Signature(0x373BD0,commit,sizeof(commit))||
       !Signature(0x1A8790,monitor,sizeof(monitor))||!Signature(0x576CD0,device,sizeof(device))||!Signature(0x1A8852,monitorRoot,sizeof(monitorRoot))||
       !Signature(0x39CB30,activate,sizeof(activate))||!Signature(0x4EB8C0,seconds,sizeof(seconds))||
       !Signature(0x373A90,redraw,sizeof(redraw))||!Signature(0x126E50,remaining,sizeof(remaining))||!Signature(0x126F50,expired,sizeof(expired))||
       Word(base+0xE27CE4)!=base+0x126E50||Word(base+0xE27DF8)!=base+0x126F50||
       !Signature(0x410420,ui,sizeof(ui))||!Signature(0x376530,uiBusy,sizeof(uiBusy)))return false;
    // Shared inventory operation signatures were checked by the equipment
    // installer before it calls this adapter's install routine.
    nativeIndex=reinterpret_cast<Index>(base+0x37F330);nativeCount=reinterpret_cast<Count>(base+0x37F3E0);
    nativeGrant=reinterpret_cast<Grant>(base+0x3AA4E0);nativeDebit=reinterpret_cast<Debit>(base+0x38DEA0);
    nativeClear=reinterpret_cast<ClearRow>(base+0x38DDF0);nativeQueue=reinterpret_cast<Queue>(base+0x373AC0);
    nativeCommit=reinterpret_cast<CommitQueue>(base+0x373BD0);nativeRedraw=reinterpret_cast<CommitQueue>(base+0x373A90);nativeDetach=reinterpret_cast<Detach>(base+0x3D26D0);
    const uint8_t take[]={0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x48,0x24};   // 278370, the end of 27C5A0; not needed for the rest
    nativeTake=Signature(0x278370,take,sizeof(take))?reinterpret_cast<TakeItem>(base+0x278370):nullptr;
    monitorRootContinuation=base+0x1A8858;
    installed=HookFunction(reinterpret_cast<void*>(base+0x39BCB0),reinterpret_cast<void*>(&BuildHeld),reinterpret_cast<void**>(&originalBuild))&&
        HookFunction(reinterpret_cast<void*>(base+0x148CA0),reinterpret_cast<void*>(&SpawnHeld),reinterpret_cast<void**>(&originalSpawn))&&
        HookFunction(reinterpret_cast<void*>(base+0x123F60),reinterpret_cast<void*>(&DespawnHeld),reinterpret_cast<void**>(&originalDespawn))&&
        HookFunction(reinterpret_cast<void*>(base+0x3A19C0),reinterpret_cast<void*>(&LookupItem),reinterpret_cast<void**>(&originalLookup))&&
        HookFunction(reinterpret_cast<void*>(base+0x37F5F0),reinterpret_cast<void*>(&HeldPairIndex),reinterpret_cast<void**>(&originalPairIndex))&&
        HookFunction(reinterpret_cast<void*>(base+0x3B36D0),reinterpret_cast<void*>(&HeldDrop),reinterpret_cast<void**>(&originalDrop))&&
        HookFunction(reinterpret_cast<void*>(base+0x1A8790),reinterpret_cast<void*>(&Monitor),reinterpret_cast<void**>(&originalMonitor))&&
        HookFunction(reinterpret_cast<void*>(base+0x39CB30),reinterpret_cast<void*>(&ActivateHeld),reinterpret_cast<void**>(&originalActivate))&&
        HookFunction(reinterpret_cast<void*>(base+0x4EB8C0),reinterpret_cast<void*>(&HeldDelaySeconds),reinterpret_cast<void**>(&originalSeconds))&&
        HookFunction(reinterpret_cast<void*>(base+0x410420),reinterpret_cast<void*>(&PrivateUi),reinterpret_cast<void**>(&originalUi))&&
        HookFunction(reinterpret_cast<void*>(base+0x376530),reinterpret_cast<void*>(&PrivateUiBusy),reinterpret_cast<void**>(&originalUiBusy))&&
        HookFunction(reinterpret_cast<void*>(base+0x126E50),reinterpret_cast<void*>(&NotifyRemaining),reinterpret_cast<void**>(&originalNotifyRemaining))&&
        HookFunction(reinterpret_cast<void*>(base+0x126F50),reinterpret_cast<void*>(&NotifyExpired),reinterpret_cast<void**>(&originalNotifyExpired))&&
        HookFunction(reinterpret_cast<void*>(base+0x576CD0),reinterpret_cast<void*>(&MonitorDevice),reinterpret_cast<void**>(&originalDevice))&&
        HookFunction(reinterpret_cast<void*>(base+0x1A8852),reinterpret_cast<void*>(&MonitorRootOperand),reinterpret_cast<void**>(&originalMonitorRoot));
    return installed;
}
const char* FullPlayerHeldCatalog(const FullPlayerNativeContext& c,uintptr_t privateCatalog){
    Execution execution;if(!execution.valid)return "held_native_phase_unavailable";
    if(ready)return Current(false)&&Same(owner,c)&&catalog==privateCatalog&&!retired?nullptr:"held_catalog_lifetime_changed";
    Item source[FullPlayerHeldKinds]{};unsigned count=0;const auto currentWorld=Word(base+0x12F0C88);
    if(!Enumerate(privateCatalog,items,itemCount)||!Enumerate(Word(currentWorld+0x40),source,count)||count!=itemCount)return "held_catalog_incomplete";
    for(unsigned i=0;i<count;++i)if(items[i].key!=source[i].key||items[i].definition!=source[i].definition||items[i].item==source[i].item||Word(items[i].item+0x4C))return "held_catalog_not_independent";
    catalog=privateCatalog;owner=c;world=currentWorld;manager=Word(base+0x134EF40);pool=Word(base+0x134EF3C);
    const auto admitted=FullPlayerRemoteGetSnapshot();ownerPeer=admitted.peerId;ownerEpoch=admitted.epoch;
    if(!manager||!pool||!ownerPeer||!ownerEpoch||!admitted.active||!admitted.bound||!admitted.verified||admitted.restartRequired||
       admitted.generation!=c.generation||admitted.actorId!=c.id)return "held_catalog_manager_or_authority_unavailable";
    ready=true;revoked=false;return nullptr;
}
bool FullPlayerHeldCapture(uintptr_t inventory,uintptr_t body,FullPlayerHeldState& out){
    Execution execution;if(!execution.valid)return false;Item source[FullPlayerHeldKinds]{};unsigned count=0;
    return Enumerate(Word(Word(base+0x12F0C88)+0x40),source,count)&&Capture(inventory,body,source,count,out);
}
namespace {
full_player_held::Lag selectionLag,queuedLag,takeLag,giveLag,staleLag;bool ownerLit=false;unsigned selectionRepairs=0;   // the copy's apply: one thread
void Put(uintptr_t at,uintptr_t value){__try{*reinterpret_cast<volatile uint32_t*>(at)=uint32_t(value);}__except(EXCEPTION_EXECUTE_HANDLER){}}
void PutByte(uintptr_t at,uint8_t value){__try{*reinterpret_cast<volatile uint8_t*>(at)=value;}__except(EXCEPTION_EXECUTE_HANDLER){}}
void SetSelection(uintptr_t inventory,uintptr_t item){Put(inventory+0x3BC8,item);}
// +3BE0 with +3BE8: a burning flare put away for the motion tracker, taken out again as it is. 39BCB0 builds no new graph for it.
void ForgetKept(uintptr_t inventory){Put(inventory+0x3BE0,0);PutByte(inventory+0x3BE8,0);}
// Its owner has a weapon (or nothing) out. The copy's own selection (27EDE0) goes back to the current item (+3BEC) after every melee
// swing (373A90 at 27F308) and whenever +3BE9 asks for slot 9; its owner's +3BEC is the weapon by then (3D4C70). With none
// current, queued or asked for, the copy keeps the slot it was given. The next item its owner takes out is queued as a new one.
void StopOwnDraw(uintptr_t inventory,bool keepsLit){
    Put(inventory+0x3BEC,0);Put(inventory+0x3BF0,0);PutByte(inventory+0x3BF4,0);PutByte(inventory+0x3BE9,0);if(!keepsLit)ForgetKept(inventory);
}
// What 27C5A0 does once the hand is empty, for a queued item the copy's action service has left alone for kTakeMs.
bool TakeQueued(const FullPlayerNativeContext& c,uintptr_t controller,uintptr_t runtime,uintptr_t item){
    const auto service=Word(c.body+0x3AD0),selection=service+0x3EC;
    if(!nativeTake||!service||Word(service)!=base+0xEB19F0||Word(service+0x24)!=c.body||Word(selection)!=service||(Word(c.body+0x294)>>24))return false;
    if(runtime){nativeDetach(reinterpret_cast<void*>(controller),9,0);if(Word(controller+9*4))return false;}
    if(Word(c.inventory+0x3BE0)==item)ForgetKept(c.inventory);
    nativeCommit(reinterpret_cast<void*>(c.inventory));nativeTake(reinterpret_cast<void*>(selection),item);return true;
}
}
void FullPlayerHeldCopyUpdate(bool running){copyUpdate=running;}
void FullPlayerHeldTwinMark(const FullPlayerNativeContext& c){
    Execution execution;if(!execution.valid||!Current(true)||!Same(owner,c))return;
    const auto controller=Word(c.body+0x1100),runtime=controller?Word(controller+9*4):0u;const auto asset=runtime?Word(runtime+0x44):0u;
    if(!asset||PrivateItem(asset)<0)return;
    PutByte(asset+0x6C,1);Put(asset+0x70,0x42700000);   // 60 s left
    AIMP_WARN("twin: the copy's item %08X marked lit; its owner's is not",Word(asset+0x14));
}
void FullPlayerHeldText(const FullPlayerNativeContext& c,char* out,unsigned size){
    const auto key=[](uintptr_t item){return item?Word(item+0x14):0u;};
    const auto controller=Word(c.body+0x1100),runtime=controller?Word(controller+9*4):0u;const auto asset=runtime?Word(runtime+0x44):0u;uint8_t flags=0;if(asset)Flags(asset,flags);
    _snprintf_s(out,size,_TRUNCATE,"item in slot 9 %08X flags %u, picked %08X, current %08X, queued %08X/%u, asked %u, kept %08X/%u, busy %u",key(asset),flags,
        key(Word(c.inventory+0x3BC8)),key(Word(c.inventory+0x3BEC)),key(Word(c.inventory+0x3BF0)),Word(c.inventory+0x3BF4)&255,Word(c.inventory+0x3BE9)&255,
        key(Word(c.inventory+0x3BE0)),Word(c.inventory+0x3BE8)&255,Word(c.body+0x294)>>24);
}
bool FullPlayerHeldThrowDue(const FullPlayerNativeContext& c,const FullPlayerHeldState& wanted){
    Execution execution;if(!execution.valid||!Current(true)||!Same(owner,c)||wanted.count!=itemCount)return false;
    const auto controller=Word(c.body+0x1100),runtime=controller&&Word(controller+0x150C)==9?Word(controller+9*4):0u;
    const int held=runtime?PrivateItem(Word(runtime+0x44)):-1;uint32_t count=0;
    if(held<0||!inventory_held::Throwable(items[held].definition)||wanted.items[held].key!=items[held].key||!Amount(c.inventory,items[held],count))return false;
    uint8_t flags=0;
    // A flare only the copy has lit was not thrown by its owner: nothing to wait for (ownerLit).
    return full_player_held::ThrowDue(count,wanted.items[held].count,ownerLit&&items[held].definition==0&&Flags(items[held].item,flags)&&flags==1,
        wanted.itemKey==items[held].key&&(wanted.flags&1));
}
const char* FullPlayerHeldApply(const FullPlayerNativeContext& c,const FullPlayerHeldState& wanted,bool& waiting,float elapsedSeconds,unsigned ownerSlot){
    const bool inHand=ownerSlot==full_player_held::kItemSlot;
    Execution execution;if(!execution.valid||!Current(true)||!Same(owner,c))return fault?fault:"held_authority_unavailable";
    if(!FullPlayerHeldValid(wanted)||wanted.count!=itemCount)return "held_catalog_state_invalid";
    const auto controller=Word(c.body+0x1100),runtime=Word(controller+9*4);uintptr_t selectedItem=0;
    if(!controller||Word(controller+0x1528)!=c.body)return "held_controller_changed";
    if(runtime){FullPlayerNativeContext runtimeOwner;if(!FullPlayerHeldOwnedRuntime(runtime,runtimeOwner))return "held_runtime_unowned";}
    for(unsigned i=0;i<itemCount;++i)if(wanted.items[i].key!=items[i].key||wanted.items[i].count>inventory_held::Definitions[items[i].definition].limit)return "held_catalog_identity_changed";
        else if(items[i].key==wanted.itemKey)selectedItem=items[i].item;
    const int selectedDefinition=selectedItem?inventory_held::Index(base,selectedItem,Copy):-1;
    // Catalog possession is broader than this scene's loaded authored graphs.
    ownerHolds=inHand&&selectedItem;
    {uint8_t mark=0;if(wanted.flags&1)ownerLit=true;else if(!runtime||!Flags(Word(runtime+0x44),mark)||!mark)ownerLit=false;}   // FullPlayerHeldThrowDue
    if(inHand&&(selectedDefinition==1||selectedDefinition==8||selectedDefinition==11))return "held_graph_not_in_tech_comms";
    if(inHand&&wanted.flags&&((selectedDefinition!=0&&selectedDefinition!=12)||!(wanted.flags&1)))return "held_activation_contract_unavailable";
    // The original actor action service owns a queued switch/consume. Never
    // replenish its just-debited item until that native selection completes.
    // A queued switch to the item that is already current and selected is a redraw the copy's game made itself and does not take:
    // committed as the game commits one (373BD0), bounded.
    if(!inHand)StopOwnDraw(c.inventory,(wanted.flags&1)!=0);
    const auto now=GetTickCount();const auto queuedItem=Word(c.inventory+0x3BF0);const bool inPlace=runtime&&selectedItem&&Word(runtime+0x44)==selectedItem;
    if(queuedLag.Due(inPlace&&queuedItem==selectedItem&&Word(c.inventory+0x3BEC)==selectedItem&&Word(c.inventory+0x3BC8)==selectedItem,now)){
        nativeCommit(reinterpret_cast<void*>(c.inventory));queuedLag={};++selectionRepairs;
        AIMP_INFO("full-player held: a queued redraw of the copy's current item was not taken; committed (%u so far)",selectionRepairs);}
    {   // Not taken at all: another item than its owner's is dropped from the queue, its owner's is taken here.
        const auto queued=Word(c.inventory+0x3BF0);const bool own=queued==selectedItem;
        if(takeLag.Due(queued&&selectedItem,now,own?full_player_held::kTakeMs:full_player_held::kFollowMs)){
            const bool done=own?TakeQueued(c,controller,runtime,selectedItem):(Put(c.inventory+0x3BF0,0),PutByte(c.inventory+0x3BF4,0),true);
            takeLag={};if(done){++selectionRepairs;AIMP_INFO("full-player held: %s (%u so far)",own?"the copy did not take its queued item; taken for it":"the copy had queued another item than its owner's; dropped",selectionRepairs);}
            if(fault)return fault;waiting=true;return nullptr;}
    }
    if(Word(c.inventory+0x3BF0)||(Word(c.inventory+0x3BF4)&255)){waiting=true;return nullptr;}
    Item source[FullPlayerHeldKinds]{};unsigned count=0;const auto shared=Word(world+0x44);
    if(!Enumerate(Word(world+0x40),source,count)||count!=itemCount)return "held_source_catalog_changed";
    for(unsigned i=0;i<itemCount;++i){uint32_t before=0,localBefore=0,after=0,localAfter=0;const auto& item=items[i];
        if(source[i].key!=item.key||!Amount(c.inventory,item,before)||!Amount(shared,source[i],localBefore))return "held_native_count_invalid";
        const auto desired=wanted.items[i].count;
        // A source may be holding its last consumed-on-draw item. Seed one
        // native reservation, then require the original draw/debit to consume
        // it before readback can acknowledge the source's zero reserve.
        const auto target=(inHand&&item.item==selectedItem&&!inPlace&&desired==0)?1u:desired;
        if(before<target){if(!Current(true)||!nativeGrant(reinterpret_cast<void*>(c.inventory),item.item,target-before))return "held_native_grant_refused";}
        else for(auto n=before;n>target;--n){if(!Current(true))return "held_authority_revoked";
            nativeDebit(reinterpret_cast<void*>(c.inventory),item.item,1);
            if(!Amount(c.inventory,item,after)||after!=n-1)return "held_native_debit_failed";}
        if(!Amount(c.inventory,item,after)||after!=target||!Amount(shared,source[i],localAfter)||localAfter!=localBefore)return "held_native_inventory_readback_failed";
    }
    if(!inHand){giveLag={};staleLag={};
        // Out of sight. It goes when its owner has none there, or when it is lit or used and its owner's is not: the item is built
        // anew (39BCB0 clears +6C/+70/+74) when its owner takes one out.
        uint8_t mark=0;const bool stale=runtime&&!(wanted.flags&1)&&Flags(Word(runtime+0x44),mark)&&mark;
        if(runtime&&(!selectedItem||stale)){nativeDetach(reinterpret_cast<void*>(controller),9,0);
            if(Word(controller+9*4)||Word(runtime+0x28))return "held_native_detach_failed";}
        if(!FullPlayerHeldReadback(c,wanted,elapsedSeconds,ownerSlot))waiting=true;
        return nullptr;
    }
    if(selectedItem&&!inPlace){
        if(!Current(true))return "held_authority_revoked";
        // 373AC0 ignores the item that is already current (+3BEC), and it stays current when its runtime leaves slot 9
        // for a weapon (the source puts the medkit away and takes it out again). Queue the redraw of the current item
        // (373A90) as the retail selection 27EDE0 does after a weapon, unless its GIVE is still on the way.
        if(Word(c.inventory+0x3BEC)!=selectedItem)nativeQueue(reinterpret_cast<void*>(c.inventory),selectedItem,0,0);
        // A GIVE that never came leaves the slot empty for good: asked for again.
        else if(const bool onItsWay=GivePending(c.inventory);!onItsWay||giveLag.Due(true,now,full_player_held::kGiveMs)){giveLag={};nativeRedraw(reinterpret_cast<void*>(c.inventory));}
        waiting=true;return nullptr;
    }
    giveLag={};
    if(inPlace&&Word(c.inventory+0x3BEC)!=selectedItem)Put(c.inventory+0x3BEC,selectedItem);   // as it is for its owner (StopOwnDraw had cleared it)
    {   // Lit or used on the copy, fresh for its owner: the owner's game has built the item anew (a medkit after its use), or only the
        // copy lit its flare. The copy's own redraw gets kFollowMs, then the marked one goes and the next look draws a new one.
        uint8_t mark=0;const bool stale=inPlace&&!wanted.flags&&Flags(selectedItem,mark)&&mark;
        if(staleLag.Due(stale,now)){staleLag={};++selectionRepairs;
            nativeDetach(reinterpret_cast<void*>(controller),9,0);if(Word(controller+9*4)||Word(runtime+0x28))return "held_native_detach_failed";
            if(Word(c.inventory+0x3BE0)==selectedItem)ForgetKept(c.inventory);ownerLit=false;
            AIMP_INFO("full-player held: the copy's item %08X is lit or used (%u), its owner's is not; drawn anew (%u so far)",wanted.itemKey,mark,selectionRepairs);
            waiting=true;return nullptr;}
    }
    if(!selectedItem&&runtime){
        nativeDetach(reinterpret_cast<void*>(controller),9,0);
        if(Word(controller+9*4)||Word(runtime+0x28))return "held_native_detach_failed";
    }
    if(selectedItem&&runtime&&selectedDefinition==0){uint8_t actualFlags=0;
        if(!Flags(selectedItem,actualFlags))return "held_activation_readback_invalid";
        if((wanted.flags&1)&&!(actualFlags&1)){
            Lease* lease=nullptr;for(unsigned i=0;i<leaseCount;++i)if(Runtime(leases[i],runtime))lease=leases+i;
            if(!lease)return "held_activation_graph_unowned";
            if(Word(c.inventory+0x3BC8)!=selectedItem||Word(c.inventory+0x3BCC)!=lease->root.allocation){waiting=true;return nullptr;}
            if(lease->timerPending||lease->timerStarted)return "held_activation_did_not_commit";
            // OnActivate consumes one private reserve through the same native
            // inventory. A late join holding its last flare needs that reserve
            // before the native callback; absolute count reconciliation follows.
            uint32_t amount=0;const auto item=items[PrivateItem(selectedItem)];
            if(!Amount(c.inventory,item,amount))return "held_activation_reserve_invalid";
            if(!amount&&!nativeGrant(reinterpret_cast<void*>(c.inventory),selectedItem,1))return "held_activation_reserve_refused";
            lease->timerSeconds=(wanted.flags&2)?0:std::max(0.0f,wanted.remainingSeconds-elapsedSeconds);
            lease->timerQueuedAt=GetTickCount();lease->timerPending=true;
            ActivateHeld(reinterpret_cast<void*>(c.inventory),nullptr);
            if(fault)return fault;
            if(!Flags(selectedItem,actualFlags)||!(actualFlags&1))return "held_native_activation_refused";
            waiting=true;return nullptr;
        }
        // The owner's one is out, the copy's still burns: a moment's difference, over after kFollowMs (above). The
        // revision waits or is passed over (FullPlayerEquipmentPass, "flags"). It ended a session.
        if(!(wanted.flags&1)&&(actualFlags&1)){waiting=true;return nullptr;}
    }
    {   // In the hand, not yet selected (what a throw takes): its draw is given kFollowMs, then the selection is set as it would.
        const bool behind=selectedItem&&runtime&&Word(runtime+0x44)==selectedItem&&Word(c.inventory+0x3BC8)!=selectedItem&&!(Word(c.inventory+0x3BE8)&255);
        if(selectionLag.Due(behind,now,full_player_held::selectMs.load())){
            SetSelection(c.inventory,selectedItem);selectionLag={};++selectionRepairs;
            AIMP_INFO("full-player held: the copy's selection did not follow the item in its hand; set (%u so far)",selectionRepairs);}
    }
    if(!FullPlayerHeldReadback(c,wanted,elapsedSeconds))waiting=true;return nullptr;
}
bool FullPlayerHeldReadback(const FullPlayerNativeContext& c,const FullPlayerHeldState& wanted,float elapsedSeconds,unsigned ownerSlot){
    return !FullPlayerHeldMismatch(c,wanted,elapsedSeconds,ownerSlot);
}
const char* FullPlayerHeldMismatch(const FullPlayerNativeContext& c,const FullPlayerHeldState& wanted,float elapsedSeconds,unsigned ownerSlot){
    Execution execution;if(!execution.valid||!Current(true)||!Same(c,owner))return "authority";FullPlayerHeldState actual;
    if(ownerSlot!=full_player_held::kItemSlot){   // out of sight: the counts alone
        if(wanted.count!=itemCount)return "capture";
        for(unsigned i=0;i<itemCount;++i){uint32_t count=0;if(!Amount(c.inventory,items[i],count))return "capture";
            if(items[i].key!=wanted.items[i].key||count!=wanted.items[i].count)return "count";}
        return nullptr;
    }
    bool flare=false;for(unsigned i=0;i<itemCount;++i)if(items[i].key==wanted.itemKey)flare=items[i].definition==0;
    const float remaining=flare?std::max(0.0f,wanted.remainingSeconds-elapsedSeconds):wanted.remainingSeconds;
    const unsigned flags=flare&&(wanted.flags&1)&&remaining==0?unsigned(wanted.flags|2):wanted.flags;
    if(!Capture(c.inventory,c.body,items,itemCount,actual)||actual.count!=wanted.count)return "capture";
    if(actual.itemKey!=wanted.itemKey)return "item";
    if(actual.flags!=flags)return "flags";
    if(std::abs(actual.remainingSeconds-remaining)>full_player_held::kBurnApartS)return "remaining_time";
    for(unsigned i=0;i<itemCount;++i)if(actual.items[i].key!=wanted.items[i].key||actual.items[i].count!=wanted.items[i].count)return "count";
    if((Word(c.inventory+0x3BF4)&255)||Word(c.inventory+0x3BF0))return "selection_queued";
    // The item in the hand (runtime+44) is there before the inventory's selection (+3BC8) follows: a switch inside the throwables
    // slot puts the old one away and draws the new one first (3C80xx -> 3CCA21). A throw takes the selection, so until it has
    // followed the copy's look is not applied, and its owner's throw waits for it (twin items_sequence_client: the noisemaker
    // after a flare flew from the owner only).
    uint32_t selectedKey=0;const auto selected=Word(c.inventory+0x3BC8);
    for(unsigned i=0;i<itemCount;++i)if(items[i].item==selected)selectedKey=items[i].key;
    return full_player_held::SelectionBehind(wanted.itemKey,actual.itemKey,selectedKey,Word(c.inventory+0x3BE8)&255)?"selection_drawing":nullptr;
}
void FullPlayerHeldGraphCreated(uintptr_t caller,uintptr_t* root){
    if(caller!=base+0x39BD90||!creating)return;
    if(!Current(true)||!root||!*root||leaseCount==kHeldGraphs){fault="held_graph_root_unavailable";return;}
    auto& lease=leases[leaseCount++];reinterpret_cast<Assign>(base+0x673C0)(&lease.strong,root);
    lease.root={uint32_t(lease.strong),Word(lease.strong+12),0};lease.root.id=Word(lease.root.entity+12);
    if(!full_player_equipment::Contains(lease.root,lease.root.entity,Read)||
       !full_player_equipment::RegisterGraphLifetime(owner,lease.root))fault="held_graph_root_unproven";
}
bool FullPlayerHeldGive(const void* message,void(__stdcall* original)(const void*)){
    if(!leaseCount)return false;Execution execution;if(!execution.valid)return false;
    uint32_t words[4]{};uintptr_t handle=0,zero=0;
    if(!Copy(reinterpret_cast<uintptr_t>(message),words,sizeof(words)))return false;
    reinterpret_cast<Resolve>(base+0x5236A0)(reinterpret_cast<void*>(Word(base+0x134EF40)),&handle,words);
    const auto entity=Word(handle+12);auto* lease=Graph(entity);
    if(lease){const auto runtime=Word(entity+0x20);
        if(Current(true)&&Runtime(*lease,runtime)&&Word(runtime+0x28)==0){words[2]=owner.id;words[3]=1;original(words);
            if(Word(runtime+0x28)!=owner.body||Word(runtime+0x2C)!=owner.id||Word(Word(owner.body+0x1100)+9*4)!=runtime)fault="held_native_give_readback_failed";
            else lease->given=true;}
        else if(!revoked.load())fault="held_native_give_authority_changed";
    }
    reinterpret_cast<Assign>(base+0x673C0)(&handle,&zero);return lease!=nullptr;
}
void FullPlayerHeldClear(){revoked=true;ownerHolds=false;}
namespace {
// A flare that was lit marks its catalog item (+6C lit, +70 time left, +74 burnt out), and nothing native unmarks it: the next
// flare is the same item. In the copy's own catalog, with no row, no runtime and no graph using it any more, it is put back to
// unlit; for a while the mark refused the copy's retirement for good.
void UnlightPrivateItems(){
    for(unsigned i=0;i<itemCount;++i){uint32_t backlink=1;uint8_t flags=0;const auto item=items[i].item;
        if(!Read(item+0x4C,&backlink)||backlink||!Flags(item,flags)||!flags)continue;
        __try{*reinterpret_cast<volatile uint8_t*>(item+0x6C)=0;*reinterpret_cast<volatile uint8_t*>(item+0x74)=0;*reinterpret_cast<volatile float*>(item+0x70)=0;}
        __except(EXCEPTION_EXECUTE_HANDLER){}}
}
}
bool FullPlayerHeldRetire(const FullPlayerNativeContext& c){
    revoked=true;Execution execution;if(!ready)return true;if(retired)return true;
    if(!execution.valid||!Current(false)||!Same(owner,c))return false;retiring=true;
    // Native queue commit owns those exact fields. Commit/cancel a pending
    // selection without executing the actor's graph-create action on retirement.
    if(Word(c.inventory+0x3BF0))nativeCommit(reinterpret_cast<void*>(c.inventory));
    nativeQueue(reinterpret_cast<void*>(c.inventory),0,0,0);
    nativeCommit(reinterpret_cast<void*>(c.inventory));
    for(unsigned row=0;row<34;++row)if(PrivateItem(Word(c.inventory+0x68+20*row))>=0)
        nativeClear(reinterpret_cast<void*>(c.inventory),row);
    const auto controller=Word(c.body+0x1100),runtime=Word(controller+9*4);
    if(runtime){bool owned=false;for(unsigned i=0;i<leaseCount;++i)owned|=Runtime(leases[i],runtime);
        if(!owned){retiring=false;return false;}nativeDetach(reinterpret_cast<void*>(controller),9,0);}
    for(unsigned i=0;i<leaseCount;++i){auto& lease=leases[i];if(!lease.entity||!lease.runtime)continue;
        if(!Runtime(lease,lease.runtime)){retiring=false;return false;}
        if(!DespawnHeld(reinterpret_cast<void*>(lease.entity+0x14),nullptr,nullptr,nullptr)){retiring=false;return false;}}
    bool empty=!Word(controller+9*4);
    for(unsigned i=0;i<itemCount;++i){uint32_t count=0;empty=empty&&Amount(c.inventory,items[i],count)&&count==0;}
    if(empty)UnlightPrivateItems();
    retiring=false;retired=empty;return retired;
}
bool FullPlayerHeldRetireReady(){Execution execution;return !ready||(execution.valid&&retired);}
bool FullPlayerHeldPrepareRetirementReceipt(const FullPlayerRetirementReceipt& proof){
    Execution execution;
    const auto deny=[](const char* why){retirementState.reason=why;return false;};
    if(retirementState.prepared)return retirementState.serial==proof.serial&&Same(retirementReceipt.owner,proof.owner)&&
        RetirementGlobals()&&!retirementState.failed;
    if(!execution.valid||!proof.serial||proof.owner.base!=base||proof.owner.generation!=CharacterSpawnGeneration()||
       proof.manager!=Word(base+0x134EF40)||proof.world!=Word(base+0x12F0C88)||proof.pool!=Word(base+0x134EF3C)||!proof.pool||
       (ready&&(!retired||!revoked.load()||!Same(owner,proof.owner)||!Current(false)))||
       creating||spawning||despawning||monitoring||activating||retiring)return deny("held_retirement_owner_or_native_drain_unproven");
    for(unsigned i=0;i<leaseCount;++i){const auto& lease=leases[i];
        // A flare's timer (timerStarted) belongs to its native graph and ends with it: the graph's own shutdown, which the final
        // release waits for, is the proof. It was refused here, and nothing ever cleared it: a copy that had lit one flare could
        // never be retired.
        if(lease.runtime)return deny("held_runtime_retirement_unproven");
        if(!lease.strong||full_player_equipment::GraphReference(proof.owner,lease.root,lease.strong)==full_player_equipment::ReleaseCheck::Invalid)
            return deny("held_root_retirement_identity_unproven");}
    Item shared[FullPlayerHeldKinds]{};unsigned count=0;
    const auto sharedCatalog=Word(proof.world+0x40);
    if(ready&&(!Enumerate(sharedCatalog,shared,count)||count!=itemCount))return deny("held_shared_catalog_changed");
    if(!RetirementCatalogNeutral())return deny("held_catalog_activation_or_backlink_not_neutral");
    RetiredDefinition definitions[FullPlayerHeldKinds]{};
    if(ready)for(unsigned i=0;i<itemCount;++i){uint32_t type=0,kind=0;
        if(!Read(items[i].item,&type)||!Read(items[i].item+0xC,&kind)||
           (items[i].definition==12?(type!=base+0xEF4050||kind!=7):
            (type!=base+0xEF3980||(kind!=3&&kind!=8))))return deny("held_retired_definition_type_unproved");
        definitions[i]={items[i].key,uint32_t(type-base),kind,items[i].definition};}
    retirementReceipt=proof;retirementPool=proof.pool;retirementSharedCatalog=sharedCatalog;
    std::memcpy(retirementDefinitions,definitions,sizeof(definitions));retirementDefinitionCount=ready?itemCount:0;
    for(unsigned i=0;i<count;++i)retirementSharedItems[i]=shared[i].item;
    retirementState={};retirementState.prepared=true;retirementState.serial=proof.serial;
    retirementState.remaining=leaseCount;retirementState.reason="waiting_native_body_and_inventory_retirement";
    for(unsigned i=0;i<leaseCount;++i){retirementRoots[i]=leases[i].root;retirementCompleted[i]=false;}
    return true;
}
// A copy whose equipment never came up (no catalog was taken over for it, so nothing of this module ever reached it) goes without
// one: there is no graph, no runtime and no row to prove, only that nothing is held. The catalog stays as it is until the next level.
bool FullPlayerHeldPrepareWithoutCatalog(const FullPlayerRetirementReceipt& proof){
    Execution execution;const auto deny=[](const char* why){rebindRefusal=why;return false;};
    if(!execution.valid||!proof.serial||proof.owner.base!=base||proof.owner.generation!=CharacterSpawnGeneration()||
       proof.manager!=Word(base+0x134EF40)||proof.world!=Word(base+0x12F0C88)||proof.pool!=Word(base+0x134EF3C)||!proof.pool)
        return deny("held_retirement_owner_or_native_drain_unproven");
    if(!retirementState.prepared||retirementState.releasing||retirementState.serial>=proof.serial||!revoked.load()||
       creating||spawning||despawning||monitoring||activating||retiring)return deny("held_retirement_of_another_copy");
    for(unsigned i=0;i<leaseCount;++i)if(leases[i].strong||leases[i].runtime)return deny("held_graph_not_released");
    for(auto& lease:leases)lease={};leaseCount=0;
    for(auto& root:retirementRoots)root={};for(auto& done:retirementCompleted)done=false;
    retirementReceipt=proof;retirementPool=proof.pool;retirementSharedCatalog=Word(proof.world+0x40);
    retirementState={};retirementState.prepared=retirementState.absent=true;retirementState.serial=proof.serial;
    retirementState.reason="copy_without_held_items_waits_for_its_body";return true;
}
FullPlayerRetirementResult FullPlayerHeldFinalizeRetirement(const FullPlayerRetirementReceipt& proof){
    using Result=FullPlayerRetirementResult;Execution execution;
    const auto refuse=[](const char* why){retirementState.failed=true;retirementState.reason=why;return Result::Refused;};
    if(retirementState.failed)return Result::Refused;
    if(!execution.valid||!retirementState.prepared||retirementState.serial!=proof.serial||
       !Same(retirementReceipt.owner,proof.owner)||!RetirementGlobals())return refuse("held_retirement_lifetime_changed");
    if(retirementState.releasing)return Result::Pending;
    if(!proof.bodyDestroyed||!proof.executorDestroyed||!proof.serviceDestroyed||!proof.inventoryReset||!proof.inputDestroyed||
       !FullPlayerRetirementProofCurrent(proof))return refuse("held_native_retirement_receipt_unproven");
    if(retirementState.ready)return Result::Ready;
    if(retirementState.absent){if(leaseCount)return refuse("held_graph_or_timer_changed");
        retirementState.ready=true;retirementState.reason="copy_never_held_anything";return Result::Ready;}
    if(ready&&!retired)return refuse("held_native_despawn_unproven");
    if(!RetirementCatalogNeutral())return refuse("held_catalog_activation_or_backlink_not_neutral");
    for(unsigned i=0;i<leaseCount;++i){auto& lease=leases[i];if(retirementCompleted[i])continue;
        if(lease.runtime||
           std::memcmp(&lease.root,&retirementRoots[i],sizeof(lease.root)))return refuse("held_graph_or_timer_changed");
        const auto check=full_player_equipment::GraphReference(proof.owner,retirementRoots[i],lease.strong);
        if(check==full_player_equipment::ReleaseCheck::Invalid)return refuse("held_graph_release_identity_changed");
        if(check==full_player_equipment::ReleaseCheck::Busy){retirementState.reason="held_graph_external_references";return Result::Pending;}
        if(!RetirementGlobals()||!FullPlayerRetirementProofCurrent(proof))return refuse("held_graph_release_proof_revoked");
        retirementState.releasing=true;
        // No module SRW lock spans native final-release callbacks. Keep the
        // lease/root classification until native 673C0 has actually returned.
        const auto released=full_player_equipment::ReleaseFinalGraph(proof,retirementRoots[i],lease.strong,&retirementState);
        retirementState.releasing=false;
        if(released==Result::Pending){retirementState.reason=retirementState.graphReason;return released;}
        if(released!=Result::Ready)return refuse(retirementState.graphReason);
        retirementCompleted[i]=true;++retirementState.released;--retirementState.remaining;
        // The root allocation may now be freed. Never inspect it afterward.
        lease.root={};lease.entity=0;lease.timerPending=lease.timerStarted=false;
        if(!RetirementGlobals()||!FullPlayerRetirementProofCurrent(proof))return refuse("held_graph_release_lifetime_changed");
    }
    if(!RetirementCatalogNeutral())return refuse("held_catalog_changed_during_graph_release");
    retirementState.ready=true;retirementState.reason="retained_catalog_neutral_graphs_released";return Result::Ready;
}
bool FullPlayerHeldAdoptPlayer(uint64_t serial,uintptr_t local,uint32_t localId){
    Execution execution;if(!execution.valid||!retirementState.ready||retirementState.failed||retirementState.releasing||retirementState.serial!=serial||!RetirementGlobals())return false;
    retirementReceipt.owner.local=local;retirementReceipt.owner.localId=localId;return true;
}
FullPlayerEquipmentRetirementSnapshot FullPlayerHeldRetirementRead(){
    Execution execution;auto out=retirementState;if(!execution.valid)out.ready=false;return out;
}
namespace {
bool RebindRefuse(const char* why){rebindRefusal=why;return false;}
bool RebindHeldRetired(const FullPlayerNativeContext& c,uintptr_t privateCatalog,uint64_t serial,bool cleanup){
    Execution execution;
    if(!execution.valid)return RebindRefuse("held_native_phase_unavailable");
    if(!retirementState.ready||retirementState.failed||retirementState.releasing||retirementState.serial!=serial||
       FullPlayerRetirementRead().consumedSerial!=serial)return RebindRefuse("held_retirement_not_completed");
    if(retirementState.absent)return RebindRefuse("held_catalog_left_behind");
    if(c.base!=base||c.inventory!=retirementReceipt.owner.inventory||c.local!=retirementReceipt.owner.local||
       c.localId!=retirementReceipt.owner.localId)return RebindRefuse("held_own_player_or_inventory_changed");
    if(Word(base+0x134EF40)!=retirementReceipt.manager||Word(base+0x134EF3C)!=retirementPool||Word(base+0x12F0C88)!=retirementReceipt.world||
       c.generation!=CharacterSpawnGeneration()||c.generation!=retirementReceipt.owner.generation)return RebindRefuse("held_world_changed");
    if(!RetirementCatalogNeutral())return RebindRefuse("held_catalog_not_neutral");
    if(ready&&catalog!=privateCatalog)return RebindRefuse("held_catalog_replaced");
    FullPlayerNativeContext fresh;if(!FullPlayerCopyContext(fresh,!cleanup)||!Same(fresh,c))return RebindRefuse("held_copy_context_changed");
    const auto admitted=FullPlayerRemoteGetSnapshot();
    if(!cleanup&&(!admitted.active||!admitted.bound||!admitted.verified||admitted.restartRequired||
       admitted.generation!=c.generation||admitted.actorId!=c.id||!admitted.peerId||!admitted.epoch))return RebindRefuse("held_copy_not_admitted");
    for(unsigned i=0;i<leaseCount;++i)if(leases[i].strong||!retirementCompleted[i])return RebindRefuse("held_graph_not_released");
    if(ready){Item shared[FullPlayerHeldKinds]{};unsigned count=0;
        if(Word(retirementReceipt.world+0x40)!=retirementSharedCatalog||!Enumerate(retirementSharedCatalog,shared,count)||count!=itemCount)
            return RebindRefuse("held_shared_catalog_changed");
        for(unsigned i=0;i<count;++i)if(shared[i].item!=retirementSharedItems[i]||shared[i].item==items[i].item||
           shared[i].key!=items[i].key||shared[i].definition!=items[i].definition)return RebindRefuse("held_shared_item_changed");}
    for(auto& lease:leases)lease={};leaseCount=0;
    retirementState={};retirementReceipt={};retirementPool=0;
    if(ready){owner=c;ownerPeer=cleanup?0:admitted.peerId;ownerEpoch=cleanup?0:admitted.epoch;retired=cleanup;revoked=cleanup;fault=nullptr;}
    return true;
}
}
bool FullPlayerHeldRebindRetired(const FullPlayerNativeContext& c,uintptr_t catalog,uint64_t serial){
    return RebindHeldRetired(c,catalog,serial,false);
}
bool FullPlayerHeldAdoptRetiredForCleanup(const FullPlayerNativeContext& c,uintptr_t catalog,uint64_t serial){
    return RebindHeldRetired(c,catalog,serial,true);
}
const char* FullPlayerHeldRebindRefusal(){return rebindRefusal;}
namespace {
// What the retired copy's own bookkeeping still says against a clean end, "" for nothing. All of it speaks of a world that the
// load has replaced: the graphs, the runtimes and the catalog it names are gone with that world, and none of them is read, released
// or kept. It never decides about the next level's copy (it did for a while, see DespawnHeld): it is said once and dropped.
const char* HeldLeftover(){
    if(!retirementState.ready||retirementState.failed)return "held_retirement_not_completed";
    if(retirementState.remaining||retirementState.released!=leaseCount)return "held_graph_count_differs";
    if(ready&&!retired)return "held_despawn_unproven";
    if(!revoked.load())return "held_authority_not_revoked";
    for(unsigned i=0;i<leaseCount;++i){const auto& lease=leases[i];
        if(lease.strong||lease.entity||lease.runtime||lease.root.allocation||lease.root.entity||
           lease.timerPending||lease.timerStarted||!retirementCompleted[i])return "held_graph_left";}
    if(!ready&&(leaseCount||itemCount||retirementDefinitionCount))return "held_unused_module_not_empty";
    return fault.why?fault.why:"";
}
}
bool FullPlayerHeldRebindCrossLoad(const FullPlayerNativeContext& c,uintptr_t privateCatalog,uint64_t serial) noexcept {
    // This pure TLS predicate is deliberately first. The enclosing callback
    // holds CATHODE and the catalog allocation/closure proof fence throughout
    // validation and the following infallible bookkeeping commit.
    if(!FullPlayerCatalogLifetimeRebindScope(serial,privateCatalog,c))return RebindRefuse("held_outside_the_catalog_transaction");
    const bool cleanup=FullPlayerCatalogLifetimeRetirementScope(serial,privateCatalog,c);
    Execution execution;
    if(!execution.valid)return RebindRefuse("held_native_phase_unavailable");
    if(!serial||!retirementState.prepared||retirementState.serial!=serial||retirementReceipt.serial!=serial||
       FullPlayerRetirementRead().consumedSerial!=serial)return RebindRefuse("held_retirement_of_another_copy");
    if(c.base!=base||c.generation!=CharacterSpawnGeneration()||c.generation==retirementReceipt.owner.generation)return RebindRefuse("held_generation_changed");
    if(retirementState.releasing||creating||spawning||despawning||monitoring||monitoringInput||activating||retiring)
        return RebindRefuse("held_native_callback_running");
    FullPlayerNativeContext fresh;
    if(!FullPlayerCopyContext(fresh,!cleanup)||!Same(fresh,c))return RebindRefuse("held_copy_context_changed");
    const auto admitted=FullPlayerRemoteGetSnapshot();
    if(!cleanup&&(!admitted.active||!admitted.bound||!admitted.verified||admitted.restartRequired||
       admitted.generation!=c.generation||admitted.actorId!=c.id||!admitted.peerId||!admitted.epoch))return RebindRefuse("held_copy_not_admitted");
    if(!cleanup&&!admitted.baseline)return RebindRefuse(kRebindWaitsForBaseline);
    uint32_t nextWorld=0,nextManager=0,nextPool=0,sharedCatalog=0,inventoryOwner=0,bodyId=0,localId=0;
    if(!Read(base+0x12F0C88,&nextWorld)||!nextWorld||!Read(base+0x134EF40,&nextManager)||!nextManager||
       !Read(base+0x134EF3C,&nextPool)||!nextPool||!Read(nextWorld+0x40,&sharedCatalog)||!sharedCatalog)return RebindRefuse("held_new_world_unavailable");
    if(!Read(c.inventory+0x3BC0,&inventoryOwner)||inventoryOwner!=c.body||
       !Read(c.body+0x50,&bodyId)||bodyId!=c.id||!Read(c.local+0x50,&localId)||localId!=c.localId)return RebindRefuse("held_new_copy_identity_changed");
    const char* left=HeldLeftover();
    Item next[FullPlayerHeldKinds]{},shared[FullPlayerHeldKinds]{};unsigned nextCount=0,sharedCount=0;
    if(ready){
        // The new level's catalogs by themselves: complete, two sets of items of the same definitions, the private one untouched.
        if(!Enumerate(privateCatalog,next,nextCount))return RebindRefuse("held_new_private_catalog_incomplete");
        if(!Enumerate(sharedCatalog,shared,sharedCount)||sharedCount!=nextCount)return RebindRefuse("held_new_shared_catalog_incomplete");
        bool same=nextCount==itemCount&&nextCount==retirementDefinitionCount;
        for(unsigned i=0;i<nextCount;++i){
            uint32_t privateType=0,sharedType=0,privateKind=0,sharedKind=0,backlink=0;uint8_t flags=0;
            if(next[i].item==shared[i].item||next[i].key!=shared[i].key||next[i].definition!=shared[i].definition)return RebindRefuse("held_new_catalogs_differ");
            if(!Read(next[i].item,&privateType)||!Read(shared[i].item,&sharedType)||sharedType!=privateType||
               !Read(next[i].item+0xC,&privateKind)||!Read(shared[i].item+0xC,&sharedKind)||sharedKind!=privateKind||
               (next[i].definition==12?(privateType!=base+0xEF4050||privateKind!=7):
                (privateType!=base+0xEF3980||(privateKind!=3&&privateKind!=8))))return RebindRefuse("held_new_item_type_unproved");
            if(!Read(next[i].item+0x4C,&backlink)||backlink||!Flags(next[i].item,flags)||flags)return RebindRefuse("held_new_item_not_neutral");
            const auto& old=retirementDefinitions[i];
            same=same&&next[i].key==old.key&&next[i].definition==old.definition&&privateType==base+old.type&&privateKind==old.kind;
        }
        if(!same&&!*left&&!retirementState.absent)left="held_definitions_differ_from_the_last_level";
    }
    if(*left)AIMP_WARN("full-player held: the last level's copy did not end cleanly (%s, %u of %u graphs released); dropped, nothing of it is touched",
        left,retirementState.released,leaseCount);
    // No native calls or fallible work after this point. An unused held module
    // remains uninitialized; normal HeldCatalog performs first initialization.
    const bool wasReady=ready;
    for(auto& lease:leases)lease={};leaseCount=0;
    for(auto& root:retirementRoots)root={};for(auto& done:retirementCompleted)done=false;
    for(auto& definition:retirementDefinitions)definition={};retirementDefinitionCount=0;
    for(auto& item:retirementSharedItems)item=0;
    retirementState={};retirementReceipt={};retirementPool=0;retirementSharedCatalog=0;
    if(wasReady){std::memcpy(items,next,sizeof(items));itemCount=nextCount;catalog=privateCatalog;
        owner=c;ownerPeer=cleanup?0:admitted.peerId;ownerEpoch=cleanup?0:admitted.epoch;world=nextWorld;manager=nextManager;pool=nextPool;
        retired=cleanup;revoked=cleanup;fault=nullptr;
    }else{for(auto& item:items)item={};itemCount=0;catalog=0;owner={};ownerPeer=ownerEpoch=0;
        world=manager=pool=0;retired=false;revoked=true;fault=nullptr;}
    return true;
}
bool FullPlayerHeldStartOver(){
    Execution execution;if(!execution.valid||creating||retiring||spawning||despawning||monitoring||activating||copyUpdate)return false;
    unsigned strong=0;for(unsigned i=0;i<leaseCount;++i)if(leases[i].strong){++strong;private_hiding_graph::NoteAbandoned(leases[i].strong);}
    if(strong)AIMP_WARN("full-player held: %u graphs of the abandoned copy (generation %u) keep their reference; nothing of them is touched",strong,owner.generation);
    for(auto& lease:leases)lease={};leaseCount=0;for(auto& item:items)item={};itemCount=0;
    for(auto& root:retirementRoots)root={};for(auto& done:retirementCompleted)done=false;
    for(auto& item:retirementSharedItems)item=0;for(auto& definition:retirementDefinitions)definition={};retirementDefinitionCount=0;
    retirementReceipt={};retirementState={};retirementPool=retirementSharedCatalog=0;
    ready=retired=false;revoked=true;ownerHolds=false;fault=nullptr;owner={};ownerPeer=ownerEpoch=0;catalog=0;world=manager=pool=0;
    rebindRefusal="";return true;
}
unsigned FullPlayerHeldGraphs(uint32_t* roots,unsigned max){
    unsigned n=0;for(unsigned i=leaseCount;i&&n<max;--i){const auto& lease=leases[i-1];
        if(lease.strong&&full_player_equipment::Contains(lease.root,lease.root.entity,Read))roots[n++]=lease.root.entity;}
    return n;
}
bool FullPlayerHeldOwnedGraph(uintptr_t entity,FullPlayerNativeContext& out){Execution execution;
    if(!execution.valid||!Current(false)||!Graph(entity))return false;out=owner;return true;}
bool FullPlayerHeldRetainedGraph(uintptr_t entity,FullPlayerNativeContext& out){Execution execution;
    if(!execution.valid||!Graph(entity))return false;out=owner;return true;}
bool FullPlayerHeldRetainedInventory(uintptr_t inventory,FullPlayerNativeContext& out){Execution execution;
    // The full-copy inventory backing is one-shot retained, including after
    // release. Classification never grants permission to use its old contents.
    if(!execution.valid||!ready||inventory!=owner.inventory)return false;out=owner;return true;}
uint32_t FullPlayerHeldEmitterKey(uint32_t itemKey){
    Execution execution;if(!execution.valid||!itemKey)return 0;
    if(ready&&!retired)for(unsigned i=0;i<itemCount;++i)if(items[i].key==itemKey)return Word(items[i].item+0x58);
    Item source[FullPlayerHeldKinds]{};unsigned count=0;const auto level=Word(base+0x12F0C88);
    if(level&&Enumerate(Word(level+0x40),source,count))for(unsigned i=0;i<count;++i)if(source[i].key==itemKey)return Word(source[i].item+0x58);
    return 0;
}
bool FullPlayerHeldOwnedInventory(uintptr_t inventory,FullPlayerNativeContext& out,bool active){Execution execution;
    if(!execution.valid||inventory!=owner.inventory||!Current(active))return false;out=owner;return true;}
bool FullPlayerHeldOwnedRuntime(uintptr_t runtime,FullPlayerNativeContext& out,bool active){Execution execution;
    if(!execution.valid||!Current(active))return false;
    for(unsigned i=0;i<leaseCount;++i)if(Runtime(leases[i],runtime)&&(!active||(Word(runtime+0x28)==owner.body&&Word(runtime+0x2C)==owner.id))){out=owner;return true;}return false;}
uintptr_t FullPlayerHeldMonitorPlayer(uintptr_t caller,uintptr_t nativeResult){
    // caller is an RVA here (alien_perception's 38BAF0 detour), not an absolute return address.
    if(!monitoring||caller!=0x1A8923)return nativeResult;
    return Current(true)&&monitoringInput?owner.body:0;
}
}
