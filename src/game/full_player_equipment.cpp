#include "game/full_player_equipment.h"
#include "game/inventory_held.h"
#include "game/copy_hand.h"
#include "game/story_item.h"
#include "game/full_player_retirement.h"
#include "game/full_player_catalog_lifetime.h"
#include "game/full_player_copy.h"
#include "game/full_player_thrown.h"
#include "game/full_player_heal.h"
#include "game/copy_hands.h"
#include "core/config.h"
#include "game/player_hiding_native.h"
#include "game/private_hiding_graph.h"
#include "game/character_spawn.h"
#include "game/npc_position_native.h"
#include "game/inventory_material.h"
#include "game/trigger_phase.h"
#include "net/session_timeouts.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstring>
#include <cstdio>
#include <initializer_list>
#include <algorithm>

namespace aimp {namespace {
uintptr_t base=0;
using Graph=uintptr_t*(__thiscall*)(void*,uintptr_t*,const uint32_t*,const float*);
using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const uint32_t*);
using Assign=void(__thiscall*)(void*,const void*);
using GiveCallback=void(__stdcall*)(const void*);
using RestoreItem=bool(__thiscall*)(void*,uintptr_t,unsigned,unsigned,const uint32_t*);
using SelectItem=void(__thiscall*)(void*,unsigned,unsigned,unsigned);
using SetAmmo=void(__thiscall*)(void*,uint32_t);
using ReserveAmmo=uint32_t(__thiscall*)(void*,uint32_t,uint32_t,unsigned);
using TotalAmmo=uint32_t(__thiscall*)(void*);
using InventoryAmmo=uint32_t(__thiscall*)(void*,uintptr_t,uint32_t,uint32_t,unsigned);
using CatalogConstruct=void*(__thiscall*)(void*);
using CatalogLoad=void(__thiscall*)(void*);
using GrantAmmo=bool(__thiscall*)(void*,uintptr_t,uint32_t);
using ClearInventoryRow=void(__thiscall*)(void*,unsigned);
using SelectAmmoKind=bool(__thiscall*)(void*,uint32_t);
using DetachItem=void(__thiscall*)(void*,unsigned,unsigned);
using GiveItem=void(__thiscall*)(void*,void*,const uint32_t*,unsigned);
using RemoveInventory=uint32_t(__thiscall*)(void*,uintptr_t,unsigned);
using InventoryIndex=int(__thiscall*)(void*,uintptr_t);
using InventoryCount=uint32_t(__thiscall*)(void*,int);
using GatingLevel=uint32_t(__thiscall*)(void*,unsigned);
using GatingHas=bool(__thiscall*)(void*,unsigned);
using GatingGrant=void(__thiscall*)(void*,unsigned);
using GatingSetLevel=void(__thiscall*)(void*,unsigned,uint32_t);
Graph originalGraph=nullptr;GiveCallback originalGive=nullptr;
RemoveInventory originalRemoveInventory=nullptr;
using SlotSelection=uint32_t(__thiscall*)(void*);SlotSelection originalSlotSelection=nullptr;
SetAmmo nativeSetAmmo=nullptr;SelectItem nativeSelect=nullptr;DetachItem nativeDetach=nullptr;GiveItem nativeGive=nullptr;
RestoreItem nativeRestoreItem=nullptr;
ReserveAmmo originalReserveAmmo=nullptr;TotalAmmo originalTotalAmmo=nullptr;InventoryAmmo nativeInventoryAmmo=nullptr;
CatalogConstruct nativeCatalogConstruct=nullptr;CatalogLoad nativeCatalogLoad=nullptr;
GrantAmmo nativeGrantAmmo=nullptr;ClearInventoryRow nativeClearInventoryRow=nullptr;SelectAmmoKind nativeSelectAmmoKind=nullptr;
InventoryIndex nativeInventoryIndex=nullptr;InventoryCount nativeInventoryCount=nullptr;
uintptr_t originalMaterialBranch=0,skipMaterialTutorial=0;
GatingLevel nativeGatingLevel=nullptr;GatingHas nativeGatingHas=nullptr;
GatingGrant nativeGatingGrant=nullptr;GatingSetLevel nativeGatingSetLevel=nullptr;
thread_local bool privateMaterialGrant=false;
// The private catalog's header. It must lie in this module (the lifetime ledger proves its root by that). A copy that is abandoned
// leaves its catalog behind as it is, and the next one uses another header (FullPlayerEquipmentStartOver).
constexpr unsigned CatalogBytes=0xD0,CatalogStorages=32;
struct CatalogStorage {alignas(16) unsigned char bytes[CatalogBytes];uint32_t generation;bool used;};
CatalogStorage catalogStorages[CatalogStorages]{};
unsigned char* privateCatalog=catalogStorages[0].bytes;bool catalogsSpent=false;
struct AmmoItem {uintptr_t item=0,weapon=0;uint32_t key=0,weaponKey=0,kind=0;};
AmmoItem privateAmmo[FullPlayerEquipmentReserveKinds]{};unsigned privateAmmoCount=0;
struct MaterialItem {uintptr_t item=0;uint32_t key=0;unsigned definition=0;};
MaterialItem privateMaterials[FullPlayerEquipmentMaterialKinds]{};unsigned privateMaterialCount=0;
bool catalogAttempted=false,catalogReady=false,catalogRetired=false;
std::atomic<bool> reserveRetirement{false};
FullPlayerNativeContext catalogOwner{};
bool installed=false;
std::atomic<bool> requested{false};
std::atomic<uint32_t> requestGeneration{0};
std::atomic<DWORD> requestUntil{0};
thread_local int creatingSlot=-1;
// Keep exact strong roots through inventory release and callback retirement.
// Context reuse requires their observed native shutdown and final allocator
// returns; an incomplete receipt retains the roots and quarantines the context.
struct Lease {uintptr_t strong=0;full_player_equipment::Root root{};uint32_t generation=0,id=0;
    uintptr_t weapon=0,weaponEntity=0;uint32_t pair[2]{};bool remote=false,regrantQueued=false;};
Lease leases[7];
FullPlayerRetirementReceipt retirementReceipt{};
FullPlayerEquipmentRetirementSnapshot retirementState{};
full_player_equipment::Root retirementRoots[7]{};
bool retirementCompleted[7]{};
uintptr_t retirementPool=0,retirementSharedCatalog=0;
FullPlayerTakeover takeover;   // under the CATHODE section
const char* rebindRefusal="";std::atomic<bool> twinRefuseTakeover{false};
uintptr_t retirementSharedAmmo[FullPlayerEquipmentReserveKinds]{},retirementSharedMaterials[FullPlayerEquipmentMaterialKinds]{};
using AllocationFree=uintptr_t(__thiscall*)(void*);
AllocationFree originalAllocationFree=nullptr;
Assign finalGraphAssign=nullptr;
using TemporaryRelease=void(__thiscall*)(void*,const uintptr_t*);
TemporaryRelease originalTemporaryRelease=nullptr;
// Seven restore roots plus the held adapter's bounded graph incarnations.
// CATHODE serializes this registry, original shutdown and final release. No
// equipment/storage lock spans a native callback; the retired body is never read.
struct GraphLifetime {
    FullPlayerNativeContext owner{};full_player_equipment::Root root{};
    uintptr_t manager=0,pool=0,world=0;
    unsigned shutdownReturns=0,allocatorReturns=0;
    bool shuttingDown=false,failed=false,released=false;
};
GraphLifetime graphLifetimes[7+kHeldGraphs]{};
struct GraphFreeScope {uintptr_t allocation=0;unsigned returned=0;};
thread_local GraphFreeScope* graphFreeScope=nullptr;
uintptr_t ObserveAllocationFree(void* self,uintptr_t caller){
    auto* scope=graphFreeScope;
    const bool exact=scope&&reinterpret_cast<uintptr_t>(self)==scope->allocation&&
        caller==base+0x67404;
    const auto result=originalAllocationFree(self);
    private_hiding_graph::AllocationReturned(reinterpret_cast<uintptr_t>(self),caller);
    if(exact&&scope==graphFreeScope)++scope->returned;
    return result;
}
uintptr_t __fastcall AllocationFreeReturned(void* self,void*){
    return ObserveAllocationFree(self,reinterpret_cast<uintptr_t>(_ReturnAddress()));
}
std::atomic<unsigned> published{0};
unsigned attempted=0,giveCuts=0;
// Diagnostics: when each slot's private graph was created, in which trigger
// pass, and whether its missing initial GIVE was reported. The restore's
// GIVE_TO_PLAYER is a trigger in the current CATHODE queue; the engine
// dispatches it to 3D7DC0 ~75 ms later from the frame queue. A restore that ran
// inside an immediate trigger (530820) lost it with the temporary queue
// (trigger_phase.h and later).
DWORD attemptedAt[7]{};unsigned giveLateReported=0,unretainedGives=0;
unsigned storyMissing=0;   // of the attempted slots: a thing of the story that could not be built here (story_item.h); the copy's hands stay empty
struct PhaseInfo {unsigned mode=0;trigger_phase::Phase kind=trigger_phase::Phase::Frame;uint32_t saved=0;};
thread_local PhaseInfo currentPhase;
PhaseInfo attemptedPhase[7]{};
DWORD nextReport=0;
// Twin-only deterministic trigger ([twin] equipment_nested_trigger_probe): while
// a remote slot restore is due, fire the engine's own immediate trigger 530820
// with an unresolvable target. Natively a no-op (530640 resolves nothing and
// returns), but it runs a real process_triggers(4) on a temporary queue, i.e.
// exactly the nested pass in which a restore lost its GIVE.
using ImmediateTrigger=void(__thiscall*)(void*,const uint32_t*,const uint32_t*,uint32_t,uint32_t,uint32_t);
ImmediateTrigger nativeImmediateTrigger=nullptr;
std::atomic<bool> nestedTriggerProbe{false};
unsigned nestedTriggerProbes=0;
SRWLOCK stateLock=SRWLOCK_INIT;
FullPlayerEquipmentState sourceState{},desiredState{};
uint32_t lastLoggedSource=0; // diagnostics: last source revision logged
std::atomic<uint32_t> diagPhaseVisits{0},diagBaselineWaits{0},diagTransitionWaits{0},diagApplyVisits{0};
FullPlayerEquipmentSnapshot syncState{};
constexpr unsigned ReceiptItems=FullPlayerEquipmentReserveKinds+FullPlayerEquipmentMaterialKinds+FullPlayerHeldKinds;
struct AppliedItemReceipt {
    FullPlayerNativeContext owner;
    uint64_t peer=0,epoch=0;
    uintptr_t manager=0,world=0;
    uint32_t revision=0,count=0;
    FullPlayerHeldCount items[ReceiptItems]{};
};
AppliedItemReceipt appliedReceipts[FullPlayerEquipmentReceiptHistory]{};
unsigned receiptHead=0,receiptCount=0;uint32_t receiptEvicted=0;
uint32_t sourceGeneration=0,sourceId=0,sourceLink=0;
bool sourceFence=false;
uint32_t expectedSourceEpoch=1;
uintptr_t sourceBody=0;
std::atomic<uint32_t> sourceCaptured{0},sourceRejected{0};
std::atomic<int> sourceRejectedSlot{-1};
std::atomic<const char*> sourceReason{"source_not_captured"};
uint64_t syncSerial=0;
uint32_t syncDeadline=0;
uint32_t syncObservedAt=0;
std::atomic<bool> newerQueued{false};uint32_t lookRevision=0,lookSince=0;   // native phase only
bool syncPairedPause=false;
bool syncScriptedPause=false;
uint32_t syncPairedSince=0,syncPausedRemaining=0;
uintptr_t syncBody=0;uint32_t syncId=0;
std::atomic<bool> remoteAllowed{false};
std::atomic<uint32_t> ownerSlot{kOwnerSlotUnknown},slotRequestsDropped{0};
std::atomic<bool> handFollows{true};std::atomic<uint32_t> ownerSeen{copy_hand::kEmptySlot},ownerDrawnAt{0},jackClockHeld{0};
copy_hand::Trace handTrace;copy_hand::Apart handApart;uint32_t handId=0;   // native phase only
void OwnerLook(const FullPlayerEquipmentState& look){
    const auto seen=copy_hand::Seen(look.selected,look.enabled);
    if(ownerSeen.exchange(seen)!=seen)ownerDrawnAt=seen==copy_hand::kEmptySlot?0:(GetTickCount()|1);
    ownerSlot=look.selected;}
thread_local bool creatingRemote=false;
thread_local bool equipmentExecutionFence=false;
thread_local uintptr_t removingBody=0,removingWeapon=0;
thread_local bool removeFault=false;
bool Copy(uintptr_t at,void* out,size_t n){__try{std::memcpy(out,reinterpret_cast<void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t value=0;Read(at,&value);return value;}
bool SameReceiptOwner(const FullPlayerNativeContext& a,const FullPlayerNativeContext& b){
    return a.base==b.base&&a.body==b.body&&a.id==b.id&&a.local==b.local&&a.localId==b.localId&&
        a.inventory==b.inventory&&a.generation==b.generation;
}
void ClearAppliedReceipts(){for(auto& receipt:appliedReceipts)receipt={};receiptHead=receiptCount=receiptEvicted=0;}
// Caller has the existing CATHODE/equipment execution fence and has completed
// every native readback. Never called on enqueue, dependency wait or failure.
bool RememberAppliedItems(const FullPlayerNativeContext& c,const FullPlayerEquipmentState& state){
    AppliedItemReceipt row;row.owner=c;row.peer=syncState.peer;row.epoch=syncState.epoch;row.revision=state.revision;
    row.manager=Word(base+0x134EF40);row.world=Word(base+0x12F0C88);
    if(!remoteAllowed.load()||!row.peer||!row.epoch||!row.manager||!row.world||c.base!=base)return false;
    const auto add=[&](uint32_t key,uint32_t count){
        if(!key||row.count==ReceiptItems)return false;
        for(unsigned i=0;i<row.count;++i)if(row.items[i].key==key)return false;
        row.items[row.count++]={key,count};return true;
    };
    // These desired totals have just been compared to the actual independent
    // inventory, staged weapon rounds and retained held-item native readback.
    for(unsigned i=0;i<state.reserveCount;++i)if(!add(state.reserves[i].itemKey,state.reserves[i].count))return false;
    for(unsigned i=0;i<state.materialCount;++i)if(!add(state.materials[i].itemKey,state.materials[i].count))return false;
    for(unsigned i=0;i<state.held.count;++i)if(!add(state.held.items[i].key,state.held.items[i].count))return false;
    if(receiptCount==FullPlayerEquipmentReceiptHistory){
        // Finite historical proof. An evicted world dependency explicitly
        // refuses; later/current equipment never substitutes for that fact.
        receiptHead=(receiptHead+1)%FullPlayerEquipmentReceiptHistory;--receiptCount;++receiptEvicted;
    }
    appliedReceipts[(receiptHead+receiptCount)%FullPlayerEquipmentReceiptHistory]=row;++receiptCount;return true;
}
bool RuntimeType(unsigned slot,uintptr_t runtime){
    if(slot>=7||!runtime)return false;
    const auto expected=slot==2?0xE36E38u:(slot==6?0xE36DE4u:0xE36E0Cu);
    return Word(runtime)==base+expected&&Word(runtime+0x48)==slot;
}
bool LogicalType(unsigned slot,uintptr_t entity){
    if(slot>=7||!entity)return false;
    const auto primary=slot==2?0xE238F8u:(slot==6?0xE23410u:0xE23DD8u);
    const auto interfaceType=slot==2?0xE23558u:(slot==6?0xE23078u:0xE23A40u);
    return Word(entity)==base+primary&&Word(entity+0x14)==base+interfaceType;
}
bool RejectSource(const char* reason,int slot=-1){sourceReason=reason;sourceRejectedSlot=slot;++sourceRejected;return false;}
bool CaptureSlot(unsigned slot,uintptr_t runtime,uintptr_t body,uint32_t id,FullPlayerEquipmentState& state){
    if(!RuntimeType(slot,runtime)||Word(runtime+0x28)!=body||Word(runtime+0x2C)!=id)return false;
    uint32_t ammo=0,kind=0;
    if(FullPlayerEquipmentUsesAmmo(slot)&&(!Read(runtime+0xE0,&ammo)||!Read(runtime+0xD0,&kind)||ammo>100000||
       (kind>38&&kind!=UINT32_MAX)))return false;
    state.presentMask|=1u<<slot;state.ammo[slot]=ammo;state.ammoKind[slot]=kind;return true;
}
const uint32_t* RestoreAmmo(unsigned slot,const uint32_t* value){return FullPlayerEquipmentUsesAmmo(slot)?value:nullptr;}
bool Signature(uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t got[32]{};
    return n<=sizeof(got)&&Copy(base+rva,got,n)&&!std::memcmp(got,bytes,n);}
bool SameEquipment(const FullPlayerEquipmentState& a,const FullPlayerEquipmentState& b,bool sourceClock=false){
    const float expected=std::max(0.0f,b.held.remainingSeconds-float(uint32_t(a.capturedMs-b.capturedMs))*.001f);
    const bool timer=sourceClock?std::abs(a.held.remainingSeconds-expected)<=.25f:a.held.remainingSeconds==b.held.remainingSeconds;
    return a.presentMask==b.presentMask&&a.selected==b.selected&&a.enabled==b.enabled&&
        !std::memcmp(a.ammo,b.ammo,sizeof(a.ammo))&&!std::memcmp(a.ammoKind,b.ammoKind,sizeof(a.ammoKind))&&
        a.reserveCount==b.reserveCount&&!std::memcmp(a.reserves,b.reserves,sizeof(a.reserves))&&
        a.materialCount==b.materialCount&&!std::memcmp(a.materials,b.materials,sizeof(a.materials))&&
        a.gatingToolMask==b.gatingToolMask&&!std::memcmp(a.gatingToolLevel,b.gatingToolLevel,sizeof(a.gatingToolLevel))&&a.afterMedicalRevision==b.afterMedicalRevision&&
        a.held.count==b.held.count&&a.held.flags==b.held.flags&&a.held.itemKey==b.held.itemKey&&
        !std::memcmp(a.held.items,b.held.items,sizeof(a.held.items))&&timer;
}
bool CatalogMaterials(uintptr_t catalog,MaterialItem* out,unsigned& count){
    count=0;if(!catalog||Word(catalog)!=base+0xEF3EA4||!Word(catalog+0x48)||Word(catalog+0x48)>4096)return false;
    uintptr_t node=Word(catalog+4),prior=0;unsigned visited=0,mask=0;
    while(node){if(++visited>4096||Word(node+4)!=prior)return false;const auto item=Word(node);if(!item)return false;
        const int definition=inventory_material::Index(base,item,Copy);
        if(definition>=0){if(count==FullPlayerEquipmentMaterialKinds||(mask&(1u<<definition))||!Word(item+0x14))return false;
            mask|=1u<<definition;out[count++]={item,Word(item+0x14),unsigned(definition)};}
        prior=node;node=Word(node+8);
    }
    if(prior!=Word(catalog+8)||mask!=(1u<<inventory_material::Count)-1)return false;
    std::sort(out,out+count,[](const MaterialItem& a,const MaterialItem& b){return a.key<b.key;});
    for(unsigned i=1;i<count;++i)if(out[i].key==out[i-1].key)return false;return true;
}
bool MaterialAmount(uintptr_t inventory,const MaterialItem& item,uint32_t& amount){
    amount=0;const int index=nativeInventoryIndex(reinterpret_cast<void*>(inventory),item.item);
    if(index==-1)return inventory_held::RowFree(item.item,Word);
    if(index<0||index>=34||Word(inventory+0x68+20*index)!=item.item||Word(item.item+0x4C)!=inventory+0x68+20*index)return false;
    amount=nativeInventoryCount(reinterpret_cast<void*>(inventory),index);return amount<=inventory_material::Definitions[item.definition].limit;
}
bool __cdecl SkipPrivateMaterialTutorial(uintptr_t inventory,uintptr_t item){
    if(!privateMaterialGrant||!equipmentExecutionFence||inventory!=catalogOwner.inventory)return false;
    for(unsigned i=0;i<privateMaterialCount;++i)if(privateMaterials[i].item==item)return true;return false;
}
__declspec(naked) void MaterialTutorialBranch(){
    // The original six-byte CMP/JZ starts before either the singleton seen-bit
    // write or UI call. Only our exact private native grant skips that block.
    // Native allocation, count commit, capacity and item callbacks remain intact.
    __asm {
        pushfd
        pushad
        mov ebp,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        push ebx
        push edi
        call SkipPrivateMaterialTutorial
        add esp,8
        test al, al
        jz original_branch
        fxrstor [esp]
        mov esp,ebp
        popad
        popfd
        jmp dword ptr [skipMaterialTutorial]
    original_branch:
        fxrstor [esp]
        mov esp,ebp
        popad
        popfd
        jmp dword ptr [originalMaterialBranch]
    }
}
bool CatalogAmmo(uintptr_t catalog,AmmoItem* out,unsigned& count){
    count=0;if(!catalog||Word(catalog)!=base+0xEF3EA4||!Word(catalog+0x48)||Word(catalog+0x48)>4096)return false;
    uintptr_t prior=0,node=Word(catalog+4);unsigned visited=0;
    while(node){
        if(++visited>4096||Word(node+4)!=prior)return false;
        const auto item=Word(node);if(!item)return false;
        if(Word(item)==base+0xEF40B0){
            if(count==FullPlayerEquipmentReserveKinds)return false;
            const auto weapon=Word(item+0x50),kind=Word(item+0x54),key=Word(item+0x14),weaponKey=Word(weapon+0x14);
            // Only genuine Ammo items: no crafting tutorial, disappearing
            // pickups, or generic weapon-selection grant branches.
            unsigned char craft=0,vanish=0;
            if(!weapon||!key||!weaponKey||kind>38||!Copy(item+0x21,&craft,1)||craft||
               !Copy(item+0x39,&vanish,1)||vanish||!Word(item+0x1C)||Word(item+0x1C)>100000)return false;
            out[count++]={item,weapon,key,weaponKey,kind};
        }
        prior=node;node=Word(node+8);
    }
    if(!count||prior!=Word(catalog+8))return false;
    std::sort(out,out+count,[](const AmmoItem& a,const AmmoItem& b){return a.key<b.key;});
    for(unsigned i=0;i<count;++i){
        if(i&&out[i].key==out[i-1].key)return false;
        for(unsigned j=0;j<i;++j)if(out[i].weaponKey==out[j].weaponKey&&out[i].kind==out[j].kind)return false;
    }
    return true;
}
bool SameCatalogOwner(const FullPlayerNativeContext& c){return catalogOwner.generation==c.generation&&catalogOwner.body==c.body&&
    catalogOwner.id==c.id&&catalogOwner.inventory==c.inventory&&catalogOwner.local==c.local&&catalogOwner.localId==c.localId;}
bool RebindRetiredCatalog(const FullPlayerNativeContext& c);
void WithoutEquipmentPhase();
void TookOver(uint32_t now,uint32_t revision){
    if(takeover.without)AIMP_INFO("full-player equipment: the partner's equipment follows after %u ms (revision %u)",uint32_t(now-takeover.since),revision);
    takeover={};}
bool EnsurePrivateCatalog(const FullPlayerNativeContext& c){
    if(retirementState.ready){if(!RebindRetiredCatalog(c))return false;}
    else if(catalogRetired)return false;
    if(catalogReady)return SameCatalogOwner(c);
    if(catalogAttempted||catalogsSpent||!nativeCatalogConstruct||!nativeCatalogLoad)return false;
    catalogAttempted=true;catalogOwner=c;
    for(auto& storage:catalogStorages)if(storage.bytes==privateCatalog){storage.used=true;storage.generation=c.generation;}
    // Retail world startup constructs0xD0 bytes then loads DATA\\gbl_item.bml.
    // The loader natively allocates independent item objects/list nodes. Its
    // Ammo target references resolve immutable global weapon definitions.
    if(nativeCatalogConstruct(privateCatalog)!=privateCatalog)return false;
    nativeCatalogLoad(privateCatalog);
    if(!CatalogAmmo(reinterpret_cast<uintptr_t>(privateCatalog),privateAmmo,privateAmmoCount))return false;
    if(!CatalogMaterials(reinterpret_cast<uintptr_t>(privateCatalog),privateMaterials,privateMaterialCount))return false;
    AmmoItem shared[FullPlayerEquipmentReserveKinds]{};unsigned count=0;
    if(!CatalogAmmo(Word(Word(base+0x12F0C88)+0x40),shared,count)||count!=privateAmmoCount)return false;
    for(unsigned i=0;i<count;++i)if(shared[i].item==privateAmmo[i].item||shared[i].key!=privateAmmo[i].key||
        shared[i].weapon!=privateAmmo[i].weapon||shared[i].kind!=privateAmmo[i].kind||Word(privateAmmo[i].item+0x4C))return false;
    MaterialItem sharedMaterials[FullPlayerEquipmentMaterialKinds]{};unsigned materialCount=0;
    if(!CatalogMaterials(Word(Word(base+0x12F0C88)+0x40),sharedMaterials,materialCount)||materialCount!=privateMaterialCount)return false;
    for(unsigned i=0;i<materialCount;++i)if(sharedMaterials[i].item==privateMaterials[i].item||sharedMaterials[i].key!=privateMaterials[i].key||
        sharedMaterials[i].definition!=privateMaterials[i].definition||Word(privateMaterials[i].item+0x4C))return false;
    catalogReady=true;
    AIMP_INFO("full-player reserve: private catalog ready count=%u catalog=%08X inventory=%08X body=%08X id=%u generation=%u ctorRva=3B55F0 loadRva=3C4E50 phase=52CE20 thread=%lu",
        count,reinterpret_cast<uintptr_t>(privateCatalog),c.inventory,c.body,c.id,c.generation,GetCurrentThreadId());
    return true;
}
bool PrivateRows(const FullPlayerNativeContext& c){
    const auto shared=Word(Word(base+0x12F0C88)+0x44);
    if(!shared||shared==c.inventory||Word(c.inventory+0x3BC0)!=c.body||Word(shared+0x3BC0)!=c.local)return false;
    for(unsigned row=0;row<34;++row){const auto item=Word(c.inventory+0x68+20*row);if(!item)continue;
        if(Word(item)==base+0xEF40B0||inventory_material::Index(base,item,Copy)>=0){bool owned=false;
            for(unsigned other=0;other<34;++other)if(Word(shared+0x68+20*other)==item)return false;
            for(unsigned i=0;i<privateAmmoCount;++i)owned|=privateAmmo[i].item==item;
            for(unsigned i=0;i<privateMaterialCount;++i)owned|=privateMaterials[i].item==item;
            if(!owned||Word(item+0x4C)!=c.inventory+0x68+20*row)return false;
        }
    }
    return true;
}
bool StagedRounds(uintptr_t controller,const AmmoItem& item,uint32_t& count){
    count=0;
    for(unsigned slot=0;slot<7;++slot){if(!FullPlayerEquipmentUsesAmmo(slot))continue;
        const auto weapon=Word(controller+4*slot);if(!weapon)continue;if(!RuntimeType(slot,weapon))return false;
        if(Word(weapon+0x44)==item.weapon&&Word(weapon+0xD0)==item.kind){const auto staged=Word(weapon+0xDC);
            if(staged>100000||count>100000-staged)return false;count+=staged;}
    }
    return true;
}
bool PrivateAmmoRowsEmpty(){
    if(!catalogReady)return true;
    for(unsigned i=0;i<privateAmmoCount;++i){uint32_t value=0;
        if(!Read(privateAmmo[i].item+0x4C,&value)||value)return false;
        for(unsigned row=0;row<34;++row)if(!Read(catalogOwner.inventory+0x68+20*row,&value)||value==privateAmmo[i].item)return false;
    }
    for(unsigned i=0;i<privateMaterialCount;++i){uint32_t value=0;
        if(!Read(privateMaterials[i].item+0x4C,&value)||value)return false;
        for(unsigned row=0;row<34;++row)if(!Read(catalogOwner.inventory+0x68+20*row,&value)||value==privateMaterials[i].item)return false;
    }
    return true;
}
// heldProblem: the item in slot 9 could not be brought to its owner's while its owner has another slot out. The weapon goes on without it.
const char* ApplyReserves(const FullPlayerNativeContext& c,const FullPlayerEquipmentState& wanted,bool& waiting,const char*& heldProblem){
    const bool itemOut=wanted.selected==kHeldSlot;
    if(!EnsurePrivateCatalog(c))return "native_private_ammo_catalog_unavailable";
    if(const auto held=FullPlayerHeldCatalog(c,reinterpret_cast<uintptr_t>(privateCatalog))){if(itemOut)return held;heldProblem=held;}
    FullPlayerNativeContext fresh;const auto admitted=FullPlayerRemoteGetSnapshot();
    if(!FullPlayerCopyContext(fresh)||!SameCatalogOwner(fresh)||CharacterSpawnGeneration()!=c.generation||
       !remoteAllowed.load()||!admitted.active||!admitted.bound||!admitted.verified||!admitted.baseline||admitted.pairedHeld||
       admitted.restartRequired||admitted.peerId!=syncState.peer||admitted.epoch!=syncState.epoch||
       admitted.generation!=c.generation)return "native_ammo_authority_changed";
    if(static_cast<int32_t>(syncDeadline-GetTickCount())<=0)return "native_equipment_timeout";
    if(wanted.reserveCount!=privateAmmoCount||!PrivateRows(c))return "native_private_ammo_identity_mismatch";
    const auto controller=Word(c.body+0x1100),shared=Word(Word(base+0x12F0C88)+0x44);
    for(unsigned i=0;i<privateAmmoCount;++i){const auto& item=privateAmmo[i];const auto& desired=wanted.reserves[i];
        if(item.key!=desired.itemKey||item.weaponKey!=desired.weaponKey||item.kind!=desired.kind)return "native_ammo_catalog_mismatch";
        uint32_t staged=0;if(!StagedRounds(controller,item,staged))return "native_ammo_staged_count_invalid";
        // A pending native reload owns its staged rounds; never overwrite DC
        // or credit those rounds into inventory a second time.
        if(staged>desired.count){waiting=true;continue;}
        const auto target=desired.count-staged;
        if(target>Word(item.item+0x1C))return "native_ammo_capacity_exceeded";
        const auto before=nativeInventoryAmmo(reinterpret_cast<void*>(c.inventory),item.weapon,1000000,item.kind,0);
        const auto localBefore=nativeInventoryAmmo(reinterpret_cast<void*>(shared),item.weapon,1000000,item.kind,0);
        if(before>100000)return "native_ammo_count_invalid";
        if(before!=target){
            if(!remoteAllowed.load())return "equipment_authority_revoked_during_ammo";
            if(before<target){if(!nativeGrantAmmo(reinterpret_cast<void*>(c.inventory),item.item,target-before))return "native_ammo_grant_refused";}
            else if(nativeInventoryAmmo(reinterpret_cast<void*>(c.inventory),item.weapon,before-target,item.kind,1)!=before-target)
                return "native_ammo_debit_refused";
        }
        if(!PrivateRows(c)||nativeInventoryAmmo(reinterpret_cast<void*>(c.inventory),item.weapon,1000000,item.kind,0)!=target||
           nativeInventoryAmmo(reinterpret_cast<void*>(shared),item.weapon,1000000,item.kind,0)!=localBefore)return "native_ammo_reserve_readback_mismatch";
    }
    if(wanted.materialCount!=privateMaterialCount)return "native_material_catalog_count_mismatch";
    MaterialItem sharedMaterials[FullPlayerEquipmentMaterialKinds]{};unsigned sharedCount=0;
    if(!CatalogMaterials(Word(Word(base+0x12F0C88)+0x40),sharedMaterials,sharedCount)||sharedCount!=privateMaterialCount)return "native_material_source_catalog_changed";
    for(unsigned i=0;i<privateMaterialCount;++i){const auto& item=privateMaterials[i];const auto& desired=wanted.materials[i];
        uint32_t before=0,localBefore=0,after=0,localAfter=0;
        if(item.key!=desired.itemKey||sharedMaterials[i].key!=item.key||desired.count>inventory_material::Definitions[item.definition].limit||
            !MaterialAmount(c.inventory,item,before)||!MaterialAmount(shared,sharedMaterials[i],localBefore))return "native_material_identity_or_count_invalid";
        if(!remoteAllowed.load()||CharacterSpawnGeneration()!=c.generation)return "native_material_authority_revoked";
        if(before<desired.count){privateMaterialGrant=true;
            const bool granted=nativeGrantAmmo(reinterpret_cast<void*>(c.inventory),item.item,desired.count-before);privateMaterialGrant=false;
            if(!granted)return "native_material_grant_refused";
        }else for(uint32_t count=before;count>desired.count;--count){
            // Retail38DEA0 consumes exactly one item. Its return value means
            // the row emptied, not the quantity consumed.
            if(!remoteAllowed.load())return "native_material_authority_revoked";
            originalRemoveInventory(reinterpret_cast<void*>(c.inventory),item.item,1);
            if(!MaterialAmount(c.inventory,item,after)||after!=count-1)return "native_material_debit_readback_failed";
        }
        if(!PrivateRows(c)||!MaterialAmount(c.inventory,item,after)||after!=desired.count||
            !MaterialAmount(shared,sharedMaterials[i],localAfter)||localAfter!=localBefore)return "native_material_grant_readback_failed";
    }
    for(unsigned tool=0;tool<8;++tool){const bool owned=nativeGatingHas(reinterpret_cast<void*>(c.inventory),tool),wantedOwned=(wanted.gatingToolMask&(1u<<tool))!=0;
        const bool localOwned=nativeGatingHas(reinterpret_cast<void*>(shared),tool);const auto localLevel=nativeGatingLevel(reinterpret_cast<void*>(shared),tool);
        // Retail possession is a monotonic grant. No demonstrated per-tool
        // revoke consumer exists; never clear its backing byte by hand.
        if(owned&&!wantedOwned)return "native_gating_tool_removal_unsupported";
        if(!remoteAllowed.load()||CharacterSpawnGeneration()!=c.generation)return "native_gating_tool_authority_revoked";
        if(!owned&&wantedOwned)nativeGatingGrant(reinterpret_cast<void*>(c.inventory),tool);
        if(nativeGatingLevel(reinterpret_cast<void*>(c.inventory),tool)!=wanted.gatingToolLevel[tool])
            nativeGatingSetLevel(reinterpret_cast<void*>(c.inventory),tool,wanted.gatingToolLevel[tool]);
        if(nativeGatingHas(reinterpret_cast<void*>(c.inventory),tool)!=wantedOwned||
           nativeGatingLevel(reinterpret_cast<void*>(c.inventory),tool)!=wanted.gatingToolLevel[tool]||
           nativeGatingHas(reinterpret_cast<void*>(shared),tool)!=localOwned||nativeGatingLevel(reinterpret_cast<void*>(shared),tool)!=localLevel)
            return "native_gating_tool_readback_failed";
    }
    if(heldProblem)return nullptr;
    const auto held=FullPlayerHeldApply(c,wanted.held,waiting,float(uint32_t(GetTickCount()-syncObservedAt))*.001f,wanted.selected);
    if(held&&!itemOut){heldProblem=held;return nullptr;}
    return held;
}
void RetireReserves(const FullPlayerNativeContext& c){
    if(!reserveRetirement.load()||!catalogAttempted)return;
    // Native thrown graphs may still read their private held/catalog owner.
    // Cancel those exact pool entries before held despawn or inventory rows.
    // Do not hold stateLock across graph destructor callbacks.
    if(!FullPlayerThrownRetire(c))return;
    AcquireSRWLockExclusive(&stateLock);
    // A retained catalog belongs to one native-copy lifetime only. Cleanup is
    // through native row release, never a replacement actor or shared item.
    if(SameCatalogOwner(c)&&catalogReady&&PrivateRows(c)&&nativeClearInventoryRow){
        equipmentExecutionFence=true;
        const bool heldReady=FullPlayerHeldRetire(c);
        for(unsigned row=0;row<34;++row){const auto item=Word(c.inventory+0x68+20*row);
            bool owned=false;for(unsigned i=0;item&&i<privateAmmoCount;++i)owned|=item==privateAmmo[i].item;
            for(unsigned i=0;item&&i<privateMaterialCount;++i)owned|=item==privateMaterials[i].item;
            if(owned)nativeClearInventoryRow(reinterpret_cast<void*>(c.inventory),row);}
        equipmentExecutionFence=false;
        if(PrivateAmmoRowsEmpty()&&heldReady)reserveRetirement=false;
    }
    catalogRetired=true;
    ReleaseSRWLockExclusive(&stateLock);
}
bool RetainedWeapon(unsigned slot,uintptr_t weapon){
    const auto& lease=leases[slot];
    return (published.load()&(1u<<slot))&&lease.weapon==weapon&&weapon&&lease.weaponEntity&&
        full_player_equipment::Contains(lease.root,uint32_t(lease.weaponEntity),Read)&&
        LogicalType(slot,lease.weaponEntity)&&RuntimeType(slot,weapon)&&
        Word(lease.weaponEntity+0x20)==weapon&&Word(weapon+0x14)==lease.pair[0]&&Word(weapon+0x18)==lease.pair[1]&&
        lease.pair[0]&&lease.pair[1]&&Word(weapon+0x48)==slot;
}
bool WeaponLease(unsigned slot,uintptr_t weapon,const FullPlayerNativeContext& c){
    const auto& lease=leases[slot];
    return lease.remote&&lease.generation==c.generation&&lease.id==c.id&&RetainedWeapon(slot,weapon);
}
int RetainedWeaponSlot(uintptr_t weapon){
    for(unsigned slot=0;slot<7;++slot)if(RetainedWeapon(slot,weapon))return int(slot);
    return -1;
}
struct ReserveExecution {
    CRITICAL_SECTION* section=nullptr;bool ready=false;
    ReserveExecution(){
        const auto manager=Word(base+0x134EF40);if(!installed||!manager)return;
        section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
        ready=Word(base+0x134EF40)==manager;
    }
    ~ReserveExecution(){if(section)LeaveCriticalSection(section);}
};
bool GraphGlobals(const GraphLifetime& row){
    return row.owner.base==base&&row.owner.generation==CharacterSpawnGeneration()&&
        row.manager&&row.pool&&row.world&&Word(base+0x134EF40)==row.manager&&
        Word(base+0x134EF3C)==row.pool&&Word(base+0x12F0C88)==row.world;
}
GraphLifetime* GraphRow(const full_player_equipment::Root& root){
    for(auto& row:graphLifetimes)if(row.root.allocation==root.allocation&&row.root.entity==root.entity&&
        row.root.id==root.id&&!row.released)return &row;
    return nullptr;
}
bool GraphStorage(const GraphLifetime& row,uint32_t& id,uint32_t& refs){
    uint32_t entity=0,type=0;
    return Read(row.root.allocation+12,&entity)&&entity==row.root.entity&&
        Read(row.root.allocation+4,&refs)&&refs&&Read(entity,&type)&&type==base+0xFC8024&&
        Read(entity+12,&id);
}
bool ShutdownStorage(const GraphLifetime& row,uint32_t id){
    uint32_t invalid=0,parent=0,composite=0,array=0;
    return Read(base+0x134E250,&invalid)&&invalid!=row.root.id&&id==invalid&&
        Read(row.root.entity+8,&parent)&&!parent&&Read(row.root.entity+0x24,&composite)&&!composite&&
        Read(row.root.entity+0x28,&array)&&!array;
}
void __fastcall TemporaryReleaseReturned(void* self,void*,const uintptr_t* handle){
    ReserveExecution execution;GraphLifetime* observed=nullptr;
    if(execution.ready)for(auto& row:graphLifetimes)if(!row.released&&row.root.entity==reinterpret_cast<uintptr_t>(self)){
        uint32_t nativeHandle=0,id=0,refs=0;
        const bool exact=!row.failed&&!row.shuttingDown&&!row.shutdownReturns&&GraphGlobals(row)&&
            Read(reinterpret_cast<uintptr_t>(handle),&nativeHandle)&&nativeHandle==row.root.allocation&&
            GraphStorage(row,id,refs)&&id==row.root.id;
        if(exact){row.shuttingDown=true;observed=&row;}else row.failed=true;
        break;
    }
    originalTemporaryRelease(self,handle);
    if(observed){
        uint32_t id=0,refs=0;
        const bool returned=GraphGlobals(*observed)&&GraphStorage(*observed,id,refs)&&ShutdownStorage(*observed,id);
        observed->shuttingDown=false;
        if(returned&&!observed->failed)++observed->shutdownReturns;else observed->failed=true;
        AIMP_INFO("full-player graph shutdown: allocation=%08X entity=%08X originalId=%08X nativeId=%08X refs=%u returned=%u failed=%u generation=%u thread=%lu phase=543600",
            observed->root.allocation,observed->root.entity,observed->root.id,id,refs,observed->shutdownReturns,observed->failed,
            observed->owner.generation,GetCurrentThreadId());
    }
}
uint32_t PrivateReserveAmmo(unsigned slot,uintptr_t weapon,uint32_t kind,uint32_t count,unsigned consume,bool total){
    if(!FullPlayerEquipmentUsesAmmo(slot))return 0;
    ReserveExecution execution;if(!execution.ready||!nativeInventoryAmmo||consume>1||count>1000000)return 0;
    if(retirementState.prepared)return 0;
    FullPlayerNativeContext c;const auto remote=FullPlayerRemoteGetSnapshot();
    if(!FullPlayerCopyContext(c))return 0;
    const bool takeFence=!equipmentExecutionFence;if(takeFence)AcquireSRWLockExclusive(&stateLock);
    const auto& lease=leases[slot];const auto shared=Word(Word(base+0x12F0C88)+0x44);
    const auto asset=Word(weapon+0x44);
    bool valid=RetainedWeapon(slot,weapon)&&lease.generation==c.generation&&lease.id==c.id&&
        Word(weapon+0x28)==c.body&&Word(weapon+0x2C)==c.id&&
        Word(Word(c.body+0x1100)+slot*4)==weapon&&asset&&shared&&c.inventory&&c.inventory!=shared&&
        Word(c.inventory+0x3BC0)==c.body&&Word(shared+0x3BC0)==c.local;
    if(lease.remote)valid=valid&&remoteAllowed.load()&&remote.active&&remote.bound&&remote.verified&&
        !remote.restartRequired&&remote.peerId==syncState.peer&&remote.epoch==syncState.epoch&&
        remote.generation==syncState.generation&&c.body==syncBody&&c.id==syncId;
    // Native depletion clears the inventory item's own back-reference. Never
    // execute it against an item object also retained by the local inventory.
    for(unsigned i=0;valid&&i<34;++i){const auto item=Word(c.inventory+0x68+i*20);if(!item||Word(item)!=base+0xEF40B0)continue;
        for(unsigned j=0;j<34;++j)if(Word(shared+0x68+j*20)==item){valid=false;break;}}
    uint32_t result=0;
    if(valid){
        const bool priorFence=equipmentExecutionFence;equipmentExecutionFence=true;
        // Retail391EC0 and3A0690 use this identical native query/debit API,
        // but normally select world+44. Its consume0 path only queries rows.
        result=nativeInventoryAmmo(reinterpret_cast<void*>(c.inventory),asset,count,kind,consume);
        if(result>count)result=0;
        if(total){const auto clip=Word(weapon+0xE0),retained=Word(weapon+0xDC);
            result=clip<=100000&&retained<=100000?result+clip+retained:0;}
        equipmentExecutionFence=priorFence;
    }
    if(takeFence)ReleaseSRWLockExclusive(&stateLock);return result;
}
uint32_t __fastcall ReserveAmmoForWeapon(void* self,void*,uint32_t kind,uint32_t count,unsigned consume){
    const auto weapon=reinterpret_cast<uintptr_t>(self);const auto slot=RetainedWeaponSlot(weapon);
    if(slot<0)return originalReserveAmmo(self,kind,count,consume);
    return PrivateReserveAmmo(unsigned(slot),weapon,kind,count,consume,false);
}
uint32_t __fastcall TotalAmmoForWeapon(void* self,void*){
    const auto weapon=reinterpret_cast<uintptr_t>(self);const auto slot=RetainedWeaponSlot(weapon);
    if(slot<0)return originalTotalAmmo(self);
    if(!FullPlayerEquipmentUsesAmmo(unsigned(slot)))return 0;
    return PrivateReserveAmmo(unsigned(slot),weapon,Word(weapon+0xD0),1000000,0,true);
}
uint32_t __fastcall RemoveInventoryItem(void* self,void*,uintptr_t asset,unsigned count){
    if(!removingBody||reinterpret_cast<uintptr_t>(_ReturnAddress())!=base+0x3D276D)
        return originalRemoveInventory(self,asset,count);
    FullPlayerNativeContext c;const auto shared=Word(Word(base+0x12F0C88)+0x44);
    bool valid=FullPlayerCopyContext(c)&&c.body==removingBody&&removingWeapon&&
        reinterpret_cast<uintptr_t>(self)==shared&&c.inventory&&c.inventory!=shared&&
        Word(c.inventory+0x3BC0)==c.body&&asset&&count==1&&Word(removingWeapon+0x44)==asset&&Word(removingWeapon+0x28)==0;
    // Remove may clear InventoryItem+4C. A source/local item must never be
    // reclaimed through the proxy's private inventory, even with equal keys.
    bool privateOwns=false;
    for(unsigned i=0;valid&&i<34;++i)privateOwns|=Word(c.inventory+0x68+i*20)==asset;
    if(privateOwns)for(unsigned i=0;valid&&i<34;++i)
        if(Word(shared+0x68+i*20)==asset&&Word(shared+0x70+i*20))valid=false;
    if(!valid){removeFault=true;return 0;}
    return originalRemoveInventory(reinterpret_cast<void*>(c.inventory),asset,count);
}
bool Controller(const FullPlayerNativeContext& c,uintptr_t& local,uintptr_t& clone){
    local=Word(c.local+0x1100);clone=Word(c.body+0x1100);
    if(!local||!clone||local==clone||Word(local+0x1528)!=c.local||Word(clone+0x1528)!=c.body||
       Word(clone+0x1500)!=base+0xEF7228||!Word(clone+0x152C)||Word(clone+0x152C)==Word(local+0x152C))return false;
    // Native draw indexes the previous/current selection history as well.
    for(auto offset:{0x150Cu,0x1518u,0x151Cu,0x1520u,0x1524u})if(Word(clone+offset)>10)return false;
    return true;
}
// Only a copy that is gone, or no longer ours, ends here. Everything else is one look the copy does not get: it is passed over
// (acknowledged, or the owner's next changes and its input would wait behind it for good) and tried again a little later.
bool EquipmentFatal(const char* reason){
    for(const char* gone:{"equipment_lifetime_changed","equipment_authority_revoked","equipment_lifetime_changed_before_native",
        "equipment_authority_revoked_during_phase","native_equipment_identity_changed","native_equipment_controller_invalid"})   // not an expired scripted hold (a hide cut short): the copy is still there
        if(!std::strcmp(reason,gone))return true;
    return false;
}
constexpr uint32_t kEquipmentAgainMs=1500,kEquipmentLaterMs=10000;constexpr unsigned kEquipmentAgain=3;   // three times soon, then every 10 s until a newer look comes
uint32_t softAgainAt=0;unsigned softTries=0;std::atomic<bool> twinFail{false},twinMark{false},twinStuck{false};
uint32_t stuckRevision=0,stuckSince=0;   // RemotePhase only: since when this revision waits
void EquipmentSoft(uint32_t revision,const char* reason){      // stateLock held
    ++syncState.softFailures;syncState.pending=false;syncState.failed=false;syncState.appliedRevision=revision;ClearAppliedReceipts();
    softAgainAt=(GetTickCount()+(softTries<kEquipmentAgain?kEquipmentAgainMs:kEquipmentLaterMs))|1;++softTries;
    std::snprintf(syncState.reason,sizeof(syncState.reason),"%s",reason);
    if(softTries<=kEquipmentAgain+1||softTries%10==0)
        AIMP_WARN("full-player equipment: revision %u not applied to the copy (%s); passed over, tried again (%u times so far)",revision,reason,softTries);
}
FullPlayerLookWatch lookWatch;uint32_t lookCheckAt=0;   // RemotePhase only
uint32_t GunLayer(uintptr_t body){const auto act=Word(body+0x388);return act?Word(act+0x1C)>>16:0u;}
// Before the owner's look is applied: what the copy's own game did to its hand since the last time, and how long it has been wrong.
void HandBefore(const FullPlayerNativeContext& c){
    uintptr_t local=0,copy=0;if(!Controller(c,local,copy))return;
    if(handId!=c.id){handId=c.id;handTrace={};handApart={};}
    const auto now=GetTickCount();const auto slot=Word(copy+0x150C),drawn=Word(copy+0x1510)&255;
    if(handTrace.Changed(slot,drawn,now)){auto& own=handTrace.last;
        const auto act=Word(c.body+0x36C),selection=Word(c.body+0x3AD0)+copy_hand::kSelectionAt;const auto kind=act?Word(act):0u;
        own.act=kind>base?uint32_t(kind-base):0;own.layer=GunLayer(c.body);own.asked=Word(selection+4);
        float clock=0;if(Copy(selection+copy_hand::kClockAt,&clock,4)&&clock>=0&&clock<86400)own.clockMs=uint32_t(clock*1000);
        own.buttons=FullPlayerRemoteGetSnapshot().copyHeld;}
    AcquireSRWLockExclusive(&stateLock);
    const bool ours=syncState.revision&&syncBody==c.body&&syncId==c.id;
    syncState.handApartMs=handApart.Step(ours&&copy_hand::Seen(slot,drawn)!=copy_hand::Seen(desiredState.selected,desiredState.enabled),now);
    syncState.handApartLongestMs=handApart.longestMs;syncState.handApartTimes=handApart.times;
    syncState.handOwnChanges=handTrace.changes;syncState.handClockHeld=jackClockHeld.load();
    ReleaseSRWLockExclusive(&stateLock);
}
void HandAfter(const FullPlayerNativeContext& c){
    uintptr_t local=0,copy=0;if(handId==c.id&&Controller(c,local,copy))handTrace.Left(Word(copy+0x150C),Word(copy+0x1510)&255,GetTickCount());
}
// How long the copy may show something else than its owner's newest look before it is given it again; 0: it shows it.
uint32_t LookDiffers(const FullPlayerNativeContext& c,uintptr_t copy,const FullPlayerEquipmentState& wanted){
    if(Word(c.body+0x294)>>24)return 0;   // busy with an animation of its own
    const bool follows=handFollows.load();
    if(follows&&GunLayer(c.body)==copy_hand::kActSwing)return 0;   // its strike goes on with the jack; what is out afterwards counts
    if(Word(copy+0x150C)!=wanted.selected)return follows?copy_hand::kSlotMs:FullPlayerLookWatch::kFirstMs;
    if((Word(copy+0x1510)&255)!=wanted.enabled)return FullPlayerLookWatch::kDrawnMs;
    if(wanted.selected!=kHeldSlot)return 0;
    const char* held=FullPlayerHeldMismatch(c,wanted.held,float(uint32_t(GetTickCount()-syncObservedAt))*.001f,wanted.selected);
    return held&&(!std::strcmp(held,"item")||!std::strcmp(held,"flags"))?FullPlayerLookWatch::kFirstMs:0;
}
// The copy is in an animation of its own (a medkit, a terminal) and takes no look meanwhile. Its owner must not wait for that: the
// use that ends a medkit's animation is only sent behind this revision, and the two waited for each other. So it is acknowledged
// and kept, and applied as soon as the copy is free (asked again every kEquipmentAgainMs, however long that takes).
constexpr uint32_t kEquipmentHeldMs=3000;uint32_t heldLookSince=0,heldLookRevision=0;bool heldLook=false;
FullPlayerOwnAction ownAction;constexpr uint32_t kRoundsDifferMs=2000;uint32_t roundsDifferAt=0;   // RemotePhase only
bool EquipmentHeld(uint64_t serial,uint32_t revision,const FullPlayerRemoteSnapshot& remote,bool hands,uint32_t now){
    const bool animated=hands||(!remote.baseline&&!std::strcmp(remote.reason,"native_paired_or_death_holds_remote_input"));
    if(!animated){heldLook=false;return false;}
    if(!heldLook){heldLook=true;heldLookSince=now;}
    if(now-heldLookSince<=kEquipmentHeldMs)return false;
    AcquireSRWLockExclusive(&stateLock);
    if(syncSerial==serial&&syncState.revision==revision&&syncState.pending&&!syncState.failed){
        syncState.pending=false;syncState.appliedRevision=revision;softAgainAt=(now+kEquipmentAgainMs)|1;
        std::snprintf(syncState.reason,sizeof(syncState.reason),"kept_until_the_copy_is_free");
        if(heldLookRevision!=revision){heldLookRevision=revision;++syncState.heldLooks;
            AIMP_INFO("full-player equipment: revision %u kept until the copy's animation is over (%u ms)",revision,now-heldLookSince);}}
    ReleaseSRWLockExclusive(&stateLock);return true;
}
void EquipmentFinish(uint64_t serial,uint32_t revision,const char* reason,bool failed){
    AcquireSRWLockExclusive(&stateLock);
    if(syncSerial==serial&&syncState.revision==revision&&failed&&!EquipmentFatal(reason))EquipmentSoft(revision,reason);
    else if(syncSerial==serial&&syncState.revision==revision){
        syncState.pending=false;syncState.failed=failed;
        if(failed)ClearAppliedReceipts();
        if(!failed)syncState.appliedRevision=revision;
        std::snprintf(syncState.reason,sizeof(syncState.reason),"%s",reason);
    }
    ReleaseSRWLockExclusive(&stateLock);
}
void PutWord(uintptr_t at,uint32_t value){__try{*reinterpret_cast<volatile uint32_t*>(at)=value;}__except(EXCEPTION_EXECUTE_HANDLER){}}
bool Reloads(const FullPlayerNativeContext& c){return copy_hands::Running(uint32_t(base),uint32_t(c.body),Word)==copy_hands::Act::Reload;}
struct GivenClip {uintptr_t weapon=0;uint32_t copy=0,clip=0;} givenClips[7];   // RemotePhase only: its owner's clip as last given to the copy
// Before anything is compared: rounds a finished reload has left out go back (ApplyReserves counts them into the reserve again).
void SettleReload(const FullPlayerNativeContext& c,uintptr_t clone,const FullPlayerEquipmentState& wanted){   // stateLock held
    if(Reloads(c))return;
    for(unsigned slot=0;slot<7;++slot){if(!FullPlayerEquipmentUsesAmmo(slot))continue;
        const auto gun=Word(clone+slot*4),staged=gun?Word(gun+0xDC):0u;
        if(!staged||!WeaponLease(slot,gun,c)||Word(gun+0x28)!=c.body||Word(gun+0x2C)!=c.id)continue;
        const auto kind=Word(gun+0xD0),key=Word(Word(gun+0x44)+0x14);
        bool blocks=!(wanted.presentMask&(1u<<slot))||kind!=wanted.ammoKind[slot]||Word(gun+0xE0)!=wanted.ammo[slot];
        for(unsigned i=0;i<wanted.reserveCount&&i<FullPlayerEquipmentReserveKinds;++i){const auto& reserve=wanted.reserves[i];
            blocks|=reserve.weaponKey==key&&reserve.kind==kind&&staged>reserve.count;}
        if(!FullPlayerLeftoverRounds(staged,false,blocks))continue;
        PutWord(gun+0xDC,0);
        if(++syncState.roundsLeftOver<=20)AIMP_INFO("full-player equipment: a reload of the copy ended with %u rounds of slot %u left out (clip %u, chambers %u; its owner's clip %u, look %u); put back (%u so far)",
            staged,slot,Word(gun+0xE0),Word(gun+0xE4),wanted.ammo[slot],wanted.revision,syncState.roundsLeftOver);
    }
}
void SettleChambers(const FullPlayerNativeContext& c,unsigned slot,uintptr_t gun,uint32_t clip){
    if(Word(gun+0xDC)||Reloads(c))return;   // a reload counts its own chambers
    auto& given=givenClips[slot];const bool known=given.weapon==gun&&given.copy==c.id;
    const auto had=Word(gun+0xE4),chambers=FullPlayerChambers(had,clip,known,given.clip,(Word(gun+0x140)>>8&1)!=0);
    if(chambers!=had)PutWord(gun+0xE4,chambers);
    given={gun,c.id,clip};
}
// A thing of the story that cannot be built is not in the copy's hand, and nothing else is in its place.
void WithoutMissingStoryItems(FullPlayerEquipmentState& wanted){
    for(unsigned slot=0;slot<7;++slot)if((storyMissing&attempted&(1u<<slot))&&!leases[slot].weapon&&(wanted.presentMask&(1u<<slot))){
        wanted.presentMask&=uint8_t(~(1u<<slot));wanted.ammo[slot]=wanted.ammoKind[slot]=0;if(wanted.selected==slot)wanted.enabled=0;}
}
void RemotePhase(const FullPlayerNativeContext& c){
    FullPlayerEquipmentState wanted;FullPlayerEquipmentSnapshot status;
    uint64_t serial=0;uint32_t deadline=0;uintptr_t body=0;uint32_t id=0;
    if(twinMark.load()&&twinMark.exchange(false))FullPlayerHeldTwinMark(c);
    if(softAgainAt&&int32_t(GetTickCount()-softAgainAt)>=0){AcquireSRWLockExclusive(&stateLock);softAgainAt=0;
        if(!syncState.pending&&!syncState.failed&&syncState.revision&&remoteAllowed.load()){syncState.pending=true;syncDeadline=GetTickCount()+session_timeouts::kNativeApplicationMs;}
        ReleaseSRWLockExclusive(&stateLock);}
    AcquireSRWLockShared(&stateLock);wanted=desiredState;status=syncState;serial=syncSerial;
    deadline=syncDeadline;body=syncBody;id=syncId;ReleaseSRWLockShared(&stateLock);
    WithoutMissingStoryItems(wanted);
    if(!status.pending&&!status.failed&&status.revision&&remoteAllowed.load()&&c.body==body&&c.id==id&&c.generation==status.generation){
        // A shot of the copy's own after the rounds were set leaves it with others than its owner, and the owner's next revision
        // may be minutes away: a difference that lasts is put right by the same revision again.
        uintptr_t own=0,copy=0;bool differs=false;const bool reloads=Reloads(c);
        if(Controller(c,own,copy))for(unsigned slot=0;slot<7;++slot){const auto gun=FullPlayerEquipmentUsesAmmo(slot)&&(wanted.presentMask&(1u<<slot))?Word(copy+slot*4):0u;
            differs|=gun&&!(reloads&&Word(gun+0xDC))&&Word(gun+0xD0)==wanted.ammoKind[slot]&&Word(gun+0xE0)!=wanted.ammo[slot];}
        const auto at=GetTickCount();
        if(!differs)roundsDifferAt=0;else if(!roundsDifferAt)roundsDifferAt=at?at:1;
        else if(at-roundsDifferAt>=kRoundsDifferMs){roundsDifferAt=0;AcquireSRWLockExclusive(&stateLock);
            if(syncSerial==serial&&!syncState.pending&&!syncState.failed){syncState.pending=true;syncDeadline=at+session_timeouts::kNativeApplicationMs;++syncState.roundsRepaired;}
            ReleaseSRWLockExclusive(&stateLock);}
        // The same for the item it shows (FullPlayerLookWatch), while the copy is free to take one.
        if(copy&&int32_t(at-lookCheckAt)>=0){lookCheckAt=at+100;
            uint32_t first=LookDiffers(c,copy,wanted);
            if(first){const auto free=FullPlayerRemoteGetSnapshot();if(!free.active||!free.bound||!free.baseline||free.pairedHeld||free.scriptedHeld||free.restartRequired)first=0;}
            if(lookWatch.Due(first!=0,wanted.revision,at,first)){char items[320]{},why[96]{};FullPlayerHeldText(c,items,sizeof(items));
                const auto& own=handTrace.last;
                std::snprintf(why,sizeof(why),"%s",copy_hand::Why(own,Word(copy+0x150C)==wanted.selected));
                AIMP_INFO("full-player equipment: the copy shows slot %u/%u, its owner's look %u is %u/%u; given again (%u): %s | why: %s; its last own change %u/%u -> %u/%u %u ms ago, %u ms after a look; act %06X layer %02X jack clock %u ms asked %u buttons %llX",
                    Word(copy+0x150C),Word(copy+0x1510)&255,wanted.revision,wanted.selected,wanted.enabled,lookWatch.repairs,items,
                    why,own.fromSlot,own.fromDrawn,own.slot,own.drawn,own.at?at-own.at:0u,own.sinceLookMs,own.act,own.layer,own.clockMs,own.asked,static_cast<unsigned long long>(own.buttons));
                AcquireSRWLockExclusive(&stateLock);
                if(syncSerial==serial&&!syncState.pending&&!syncState.failed){syncState.pending=true;syncDeadline=at+session_timeouts::kNativeApplicationMs;
                    ++syncState.looksRepaired;lookRevision=wanted.revision;lookSince=at;
                    std::snprintf(syncState.handLastRepair,sizeof(syncState.handLastRepair),"%s",why);}
                ReleaseSRWLockExclusive(&stateLock);}
        }
        return;
    }
    if(!status.pending||status.failed)return;
    ++diagPhaseVisits;
    if(c.body!=body||c.id!=id||c.generation!=status.generation||!remoteAllowed.load()){
        EquipmentFinish(serial,wanted.revision,"equipment_lifetime_changed",true);return;}
    const auto remote=FullPlayerRemoteGetSnapshot();
    const bool admission=remote.verified!=0;
    if(!remote.active||!remote.bound||!admission||remote.restartRequired||remote.peerId!=status.peer||remote.epoch!=status.epoch||remote.generation!=status.generation){
        EquipmentFinish(serial,wanted.revision,"equipment_authority_revoked",true);return;}
    const auto now=GetTickCount();const char* timingFailure=nullptr;
    // Hiding has its own exact native command/continuation lease; a stale
    // scripted token cannot indefinitely extend equipment's apply deadline.
    const bool scriptedCurrent=remote.scriptedHeld&&PlayerHidingNativeCurrent(
        status.peer,status.epoch,status.generation,remote.scriptedHold);
    AcquireSRWLockExclusive(&stateLock);
    if(syncSerial!=serial||!syncState.pending||syncState.failed){ReleaseSRWLockExclusive(&stateLock);return;}
    if(remote.scriptedHeld&&!scriptedCurrent)timingFailure="native_equipment_scripted_hold_expired";
    if(remote.pairedHeld||remote.scriptedHeld){
        if(!syncPairedPause&&!syncScriptedPause){
            if(static_cast<int32_t>(syncDeadline-now)<=0)timingFailure="native_equipment_timeout";
            else syncPausedRemaining=syncDeadline-now;
        }
        if(remote.pairedHeld&&!syncPairedPause)syncPairedSince=now;
        // Same bound as the player channel's paired hold (previously 15 s,
        // which shadowed it for any revision pending across a long grab).
        if(syncPairedPause&&uint32_t(now-syncPairedSince)>session_timeouts::kPeerSilenceMs)timingFailure="native_equipment_paired_hold_timeout";
        syncPairedPause=remote.pairedHeld;syncScriptedPause=remote.scriptedHeld;
        if(!timingFailure)std::snprintf(syncState.reason,sizeof(syncState.reason),"%s",remote.pairedHeld?
            "waiting_for_native_paired_release":"waiting_for_native_scripted_release");
    }else if(syncPairedPause||syncScriptedPause){
        if(syncPairedPause&&uint32_t(now-syncPairedSince)>session_timeouts::kPeerSilenceMs)timingFailure="native_equipment_paired_hold_timeout";
        else syncDeadline=now+syncPausedRemaining;
        syncPairedPause=syncScriptedPause=false;syncPairedSince=syncPausedRemaining=0;
    }
    deadline=syncDeadline;ReleaseSRWLockExclusive(&stateLock);
    if(timingFailure){EquipmentFinish(serial,wanted.revision,timingFailure,true);return;}
    // A paired action owns its presentation/controllers until the native
    // release fence. Pause at most kPeerSilenceMs, then resume the remaining native lease.
    if(remote.pairedHeld||remote.scriptedHeld)return;
    if(static_cast<int32_t>(deadline-now)<=0){EquipmentFinish(serial,wanted.revision,"native_equipment_timeout",true);return;}
    // Its hands reload or use an item while it walks on (copy_hands.h): no weapon, round or item changes under them.
    const bool hands=Config::Get().copyFollowsBusy&&copy_hands::HandsOnly(uint32_t(base),uint32_t(c.body),Word);
    if(EquipmentHeld(serial,wanted.revision,remote,hands,now))return;
    if(!remote.baseline||hands){
        ++diagBaselineWaits;
        static uint32_t lastBaselineLog=0;
        if(now-lastBaselineLog>=1000){lastBaselineLog=now;
            AIMP_INFO("full-player equipment: revision %u waits for the copy's physical baseline: reason=%s fresh=%d pinned=%d neutralPending=%d verified=%u corrections=%u",
                wanted.revision,hands?"its_hands_are_busy":remote.reason,int(remote.phase.fresh),int(remote.phase.pinned),int(remote.phase.neutralPending),remote.verified,remote.corrections);}
        // A bounded correction closes movement publication, not this exact
        // lifetime's equipment admission. Native mutations wait for readback.
        AcquireSRWLockExclusive(&stateLock);
        if(syncSerial==serial&&syncState.pending&&!syncState.failed)
            std::snprintf(syncState.reason,sizeof(syncState.reason),"waiting_for_native_physical_baseline");
        ReleaseSRWLockExclusive(&stateLock);return;
    }
    const auto medical=FullPlayerHealRead();
    if(medical.failed){EquipmentFinish(serial,wanted.revision,"native_medical_application_failed",true);return;}
    if(wanted.afterMedicalRevision>medical.appliedRevision){
        AcquireSRWLockExclusive(&stateLock);
        if(syncSerial==serial&&syncState.pending&&!syncState.failed)
            std::snprintf(syncState.reason,sizeof(syncState.reason),"waiting_for_native_medical_debit");
        ReleaseSRWLockExclusive(&stateLock);return;
    }
    const auto consumed=static_cast<int32_t>(remote.transitionRetired-remote.transitionApplied)>0?
        remote.transitionRetired:remote.transitionApplied;
    if(wanted.afterTransitionRevision&&static_cast<int32_t>(consumed-wanted.afterTransitionRevision)<0){
        ++diagTransitionWaits;AcquireSRWLockExclusive(&stateLock);
        if(syncSerial==serial&&syncState.pending&&!syncState.failed)
            std::snprintf(syncState.reason,sizeof(syncState.reason),"waiting_for_transition_%u_consumed_%u",wanted.afterTransitionRevision,consumed);
        ReleaseSRWLockExclusive(&stateLock);return;
    }
    // Retired input is a completed dependency; it was never native-applied.
    uintptr_t local=0,clone=0;
    if(!Controller(c,local,clone)){EquipmentFinish(serial,wanted.revision,"native_equipment_controller_invalid",true);return;}
    {   // Its own shot or throw first (FullPlayerOwnAction).
        const auto slot=Word(clone+0x150C);const auto gun=FullPlayerEquipmentUsesAmmo(slot)&&(Word(clone+0x1510)&255)&&(wanted.presentMask&(1u<<slot))?Word(clone+slot*4):0u;
        const bool shot=gun&&!(Word(gun+0xDC)&&Reloads(c))&&Word(gun+0xD0)==wanted.ammoKind[slot]&&Word(gun+0xE0)>wanted.ammo[slot];
        const bool waits=ownAction.Waits(shot||FullPlayerHeldThrowDue(c,wanted.held),now);
        AcquireSRWLockExclusive(&stateLock);syncState.ownActionWaits=ownAction.waited;syncState.ownActionMissed=ownAction.gaveUp;syncState.slotRequestsDropped=slotRequestsDropped.load();
        if(waits&&syncSerial==serial&&syncState.pending&&!syncState.failed)std::snprintf(syncState.reason,sizeof(syncState.reason),"waiting_for_the_copys_own_action");
        ReleaseSRWLockExclusive(&stateLock);if(waits)return;
    }
    // Lock only our admission state across native calls. Clear serializes with
    // this execution; graph/GIVE callbacks use the atomic retirement flag and
    // exact retained lease rather than recursively acquiring this lock.
    AcquireSRWLockExclusive(&stateLock);
    if(syncSerial!=serial||!syncState.pending||syncState.failed||!remoteAllowed.load()){
        ReleaseSRWLockExclusive(&stateLock);return;}
    FullPlayerNativeContext executing;
    if(!FullPlayerCopyContext(executing)||executing.generation!=c.generation||executing.body!=c.body||
       executing.id!=c.id||executing.local!=c.local||executing.localId!=c.localId||executing.inventory!=c.inventory){
        ReleaseSRWLockExclusive(&stateLock);EquipmentFinish(serial,wanted.revision,"equipment_lifetime_changed_before_native",true);return;}
    const char* failure=nullptr;const char* heldProblem=nullptr;bool waiting=false;
    ++diagApplyVisits;
    equipmentExecutionFence=true;
    SettleReload(c,clone,wanted);
    failure=twinFail.exchange(false)?"twin_injected_failure":ApplyReserves(c,wanted,waiting,heldProblem);
    if(!failure&&twinStuck.load())waiting=true;
    for(unsigned slot=0;!failure&&slot<7;++slot){
        if(!remoteAllowed.load()){failure="equipment_authority_revoked_during_phase";break;}
        const auto weapon=Word(clone+slot*4);const bool desired=(wanted.presentMask&(1u<<slot))!=0;
        if(weapon){
            if(!WeaponLease(slot,weapon,c)||Word(weapon+0x28)!=c.body||Word(weapon+0x2C)!=c.id){failure="native_equipment_owner_mismatch";break;}
            if(!desired){
                // Native detach owns any staged reload rounds. Do not drop a
                // live reload reservation while reconciling absolute totals.
                if(FullPlayerEquipmentUsesAmmo(slot)&&Word(weapon+0xDC)){waiting=true;continue;}
                removingBody=c.body;removingWeapon=weapon;removeFault=false;
                // notify0 retains the independently held graph; native still
                // holsters, detaches, clears its owner/slot and publishes the
                // actor's equipment removal event. No graph is recreated.
                nativeDetach(reinterpret_cast<void*>(clone),slot,0);
                removingBody=removingWeapon=0;
                if(removeFault||Word(clone+slot*4)||Word(weapon+0x28)){failure="native_equipment_removal_readback_failed";break;}
                continue;
            }
            if(!FullPlayerEquipmentUsesAmmo(slot))continue;
            if(Word(weapon+0xD0)!=wanted.ammoKind[slot]){
                if(Word(weapon+0xDC)){waiting=true;continue;}
                // Native ammo-kind selection preserves the weapon's normal
                // clip/event/controller path, including its reload readiness.
                nativeSelectAmmoKind(reinterpret_cast<void*>(weapon),wanted.ammoKind[slot]);
                if(!WeaponLease(slot,weapon,c)||Word(weapon+0xD0)!=wanted.ammoKind[slot]){
                    failure="native_ammo_kind_readback_mismatch";break;}
            }
            // Retail392200 commits the clip and publishes0x10007C to the
            // weapon's own logical pair and registered native listeners.
            // Wait for the input that caused this count before correcting it.
            if(Word(weapon+0xE0)!=wanted.ammo[slot]){
                if(Word(weapon+0xDC)){waiting=true;continue;}
                if(Word(weapon+0xC)>64||(!Word(weapon+8)&&Word(weapon+0xC))||!Word(weapon+0x14)||!Word(weapon+0x18)){
                    failure="native_ammo_listener_identity_invalid";break;}
                nativeSetAmmo(reinterpret_cast<void*>(weapon),wanted.ammo[slot]);
                if(Word(clone+slot*4)!=weapon||Word(weapon+0x28)!=c.body||Word(weapon+0x2C)!=c.id||Word(weapon+0xE0)!=wanted.ammo[slot]){
                    failure="native_ammo_readback_mismatch";break;}
            }
            SettleChambers(c,slot,weapon,wanted.ammo[slot]);
            continue;
        }
        if(!desired)continue;waiting=true;
        if(attempted&(1u<<slot)){
            auto& lease=leases[slot];
            if(!lease.weapon){ // Initial asynchronous GIVE pending.
                if(!(giveLateReported&(1u<<slot))&&attemptedAt[slot]&&GetTickCount()-attemptedAt[slot]>3000){giveLateReported|=1u<<slot;
                    syncState.reason[0]=0;std::snprintf(syncState.reason,sizeof(syncState.reason),"waiting_native_give_slot_%u",slot);
                    AIMP_WARN("full-player equipment: no native GIVE for slot %u %lu ms after its private graph (root %08X, published %02X, unretained gives %u, restored in %s pass mode=%u savedQueues=%u)",
                        slot,GetTickCount()-attemptedAt[slot],lease.root.entity,published.load(),unretainedGives,
                        trigger_phase::Name(attemptedPhase[slot].kind),attemptedPhase[slot].mode,attemptedPhase[slot].saved);
                    if(StoryItem(slot))storyMissing|=1u<<slot;}
                continue;
            }
            if(lease.regrantQueued)continue;
            if(!WeaponLease(slot,lease.weapon,c)||Word(lease.weapon+0x28)){
                failure="native_equipment_regrant_identity_invalid";break;}
            const auto equipmentManager=Word(base+0x12F0DE8);
            if(!equipmentManager||Word(equipmentManager+0x20)!=base+0xEF4E9C||Word(equipmentManager+0x24)!=base+0xEF4E94){
                failure="native_equipment_manager_invalid";break;}
            lease.regrantQueued=true;
            nativeGive(reinterpret_cast<void*>(equipmentManager),reinterpret_cast<void*>(c.body),lease.pair,1);
            continue;
        }
        attempted|=1u<<slot;storyMissing&=~(1u<<slot);attemptedAt[slot]=GetTickCount();attemptedPhase[slot]=currentPhase;creatingSlot=int(slot);creatingRemote=true;
        AIMP_INFO("full-player equipment: restore slot=%u in %s trigger pass mode=%u savedQueues=%u; its GIVE_TO_PLAYER is queued there",
            slot,trigger_phase::Name(currentPhase.kind),currentPhase.mode,currentPhase.saved);
        const bool restored=nativeRestoreItem(reinterpret_cast<void*>(c.inventory),c.body,slot,1,RestoreAmmo(slot,wanted.ammo+slot));
        creatingSlot=-1;creatingRemote=false;
        if(!restored){failure="native_restore_item_refused";break;}
    }
    if(!failure&&!waiting){
        // Kind/clip callbacks may enter the weapon's native reload chain.
        // Reconcile before selection, then read everything again after it.
        heldProblem=nullptr;failure=ApplyReserves(c,wanted,waiting,heldProblem);
    }
    if(!failure&&waiting&&wanted.selected<7&&(Word(clone+0x150C)!=wanted.selected||(Word(clone+0x1510)&255)!=wanted.enabled)){
        // The weapon its owner has out never waits for the rest of the look (a count, an item, another weapon's GIVE): its owner is already
        // firing it. The revision itself stays open until everything is as it should be.
        const auto weapon=Word(clone+wanted.selected*4);
        if(weapon&&WeaponLease(wanted.selected,weapon,c)&&Word(weapon+0x28)==c.body&&Word(weapon+0x2C)==c.id&&!(Word(c.body+0x294)>>24)){
            nativeSelect(reinterpret_cast<void*>(clone),wanted.selected,wanted.enabled,0);++syncState.selectedEarly;}
    }
    if(!failure&&!waiting){
        // Native Select performs the normal old-weapon holster transition; a
        // held fire byte cannot gate the release/switch input behind its ack.
        const bool busy=(Word(c.body+0x294)>>24)!=0;
        const auto selected=Word(clone+0x150C),enabled=Word(clone+0x1510)&255;
        if(selected!=wanted.selected||enabled!=wanted.enabled){
            if(busy)waiting=true;
            else nativeSelect(reinterpret_cast<void*>(clone),wanted.selected,wanted.enabled,0);
        }
        if(!waiting){
            FullPlayerNativeContext after;
            if(!FullPlayerCopyContext(after)||!SameReceiptOwner(after,c)||after.body!=body||after.id!=id||
               Word(c.body+0x1100)!=clone||Word(c.local+0x1100)!=local)failure="native_equipment_identity_changed";
            else if(Word(clone+0x150C)!=wanted.selected||(Word(clone+0x1510)&255)!=wanted.enabled)waiting=true;
            if(!failure&&!waiting){
                for(unsigned slot=0;slot<7;++slot){const auto weapon=Word(clone+4*slot);const bool present=(wanted.presentMask&(1u<<slot))!=0;
                    if(bool(weapon)!=present||(weapon&&(!WeaponLease(slot,weapon,c)||Word(weapon+0x28)!=c.body||Word(weapon+0x2C)!=c.id||
                       (FullPlayerEquipmentUsesAmmo(slot)&&(Word(weapon+0xE0)!=wanted.ammo[slot]||Word(weapon+0xD0)!=wanted.ammoKind[slot])))))waiting=true;}
                for(unsigned i=0;!waiting&&i<privateAmmoCount;++i){uint32_t staged=0;const auto& item=privateAmmo[i];
                    if(!StagedRounds(clone,item,staged)||nativeInventoryAmmo(reinterpret_cast<void*>(c.inventory),item.weapon,1000000,item.kind,0)+staged!=wanted.reserves[i].count)waiting=true;}
                for(unsigned i=0;!waiting&&i<privateMaterialCount;++i){uint32_t count=0;
                    if(!MaterialAmount(c.inventory,privateMaterials[i],count)||count!=wanted.materials[i].count)waiting=true;}
                for(unsigned tool=0;!waiting&&tool<8;++tool)if(nativeGatingHas(reinterpret_cast<void*>(c.inventory),tool)!=bool(wanted.gatingToolMask&(1u<<tool))||
                    nativeGatingLevel(reinterpret_cast<void*>(c.inventory),tool)!=wanted.gatingToolLevel[tool])waiting=true;
                if(!waiting&&!heldProblem&&!FullPlayerHeldReadback(c,wanted.held,float(uint32_t(GetTickCount()-syncObservedAt))*.001f,wanted.selected))waiting=true;
            }
        }
    }
    if(!failure&&waiting){
        // What never comes (a weapon's GIVE, a count that never fits) was waited for until the 60 s of the native lease were over,
        // longer than an admission lasts: acknowledged after kEquipmentStuckMs, and tried again a little later.
        const auto at=GetTickCount();if(stuckRevision!=wanted.revision){stuckRevision=wanted.revision;stuckSince=at;}
        if(syncState.appliedRevision!=wanted.revision&&at-stuckSince>=kEquipmentStuckMs){
            char why[96];std::snprintf(why,sizeof(why),"%s",syncState.reason);EquipmentSoft(wanted.revision,why);
            equipmentExecutionFence=false;ReleaseSRWLockExclusive(&stateLock);return;}
    }
    if(!failure&&waiting&&std::strncmp(syncState.reason,"waiting_native_give_slot",24)){
        // Diagnostics only (status equipment.reason): which readback this revision still waits for.
        const char* held=FullPlayerHeldMismatch(c,wanted.held,float(uint32_t(GetTickCount()-syncObservedAt))*.001f,wanted.selected);
        if(Word(clone+0x150C)!=wanted.selected||(Word(clone+0x1510)&255)!=wanted.enabled)
            std::snprintf(syncState.reason,sizeof(syncState.reason),"waiting_native_selection");
        else if(held)std::snprintf(syncState.reason,sizeof(syncState.reason),"waiting_held_readback_%s",held);
        else std::snprintf(syncState.reason,sizeof(syncState.reason),"waiting_native_slot_or_reserve_readback");
        const bool look=!std::strcmp(syncState.reason,"waiting_native_selection")||
            (held&&(!std::strcmp(held,"flags")||!std::strcmp(held,"remaining_time")||!std::strcmp(held,"selection_queued")||!std::strcmp(held,"item")));
        const auto at=GetTickCount();if(lookRevision!=wanted.revision||!look){lookRevision=wanted.revision;lookSince=at;}
        if(FullPlayerEquipmentPass(look,newerQueued.load(),at-lookSince,held&&!wanted.held.flags&&!std::strcmp(held,"flags"))){
            char items[320]{};FullPlayerHeldText(c,items,sizeof(items));
            AIMP_INFO("full-player equipment: revision %u passed over after %u ms (%s, %s, newer queued=%d): selected copy %u owner %u, drawn copy %u owner %u; %s",wanted.revision,
                unsigned(at-lookSince),syncState.reason,held?held:"item as its owner's",int(newerQueued.load()),Word(clone+0x150C),wanted.selected,Word(clone+0x1510)&255,wanted.enabled,items);
            syncState.pending=false;syncState.appliedRevision=wanted.revision;++syncState.passedOver;
            std::snprintf(syncState.reason,sizeof(syncState.reason),"native_equipment_passed_over");
            equipmentExecutionFence=false;ReleaseSRWLockExclusive(&stateLock);return;
        }
    }
    if(failure||!waiting){
        if(!failure&&heldProblem)failure=heldProblem;   // the weapon is out; the item's counts are not proved, and it is tried again
        if(!failure&&!RememberAppliedItems(c,wanted))failure="native_equipment_receipt_identity_invalid";
        if(failure&&!EquipmentFatal(failure))EquipmentSoft(wanted.revision,failure);
        else{
        syncState.pending=false;syncState.failed=failure!=nullptr;
        if(failure)ClearAppliedReceipts();
        if(!failure){syncState.appliedRevision=wanted.revision;softTries=0;}
        std::snprintf(syncState.reason,sizeof(syncState.reason),"%s",failure?failure:"native_equipment_readback_applied");
        }
        AIMP_INFO("full-player equipment sync: generation=%u revision=%u applied=%u mask=%02X selected=%u enabled=%u reason=%s thread=%lu phase=52CE20",
            c.generation,wanted.revision,syncState.appliedRevision,wanted.presentMask,wanted.selected,wanted.enabled,syncState.reason,GetCurrentThreadId());
    }
    equipmentExecutionFence=false;ReleaseSRWLockExclusive(&stateLock);
}
// The weapon selection of one character (27EDE0; self = input service+3EC: +0 the service, +4 the slot asked for).
uint32_t __fastcall SelectSlot(void* self,void*){
    const auto selection=reinterpret_cast<uintptr_t>(self);const auto owner=ownerSlot.load();
    if(owner==copy_hand::kJackSlot&&handFollows.load()&&remoteAllowed.load()){   // the jack's own clock (copy_hand.h)
        const auto body=Word(Word(selection)+0x24),weapons=body?Word(body+0x1100):0u;
        if(weapons&&copy_hand::HoldsClock(true,owner,Word(weapons+0x150C))&&FullPlayerCopyOwnsBody(body)){
            __try{*reinterpret_cast<volatile uint32_t*>(selection+copy_hand::kClockAt)=0;}__except(EXCEPTION_EXECUTE_HANDLER){}   // 0.0f
            ++jackClockHeld;}
    }
    if(owner==kHeldSlot&&remoteAllowed.load()){
        const auto body=Word(Word(selection)+0x24),weapons=body?Word(body+0x1100):0u,asked=Word(selection+4);
        const auto kept=weapons?SlotRequest(asked,Word(weapons+0x150C),owner):asked;
        if(kept!=asked&&FullPlayerCopyOwnsBody(body)){
            __try{*reinterpret_cast<volatile uint32_t*>(selection+4)=kept;}__except(EXCEPTION_EXECUTE_HANDLER){}
            if(slotRequestsDropped.fetch_add(1)<40)AIMP_INFO("full-player equipment: the copy asked for slot %u by itself while its owner holds an item; dropped",asked);
        }
    }
    return originalSlotSelection(self);
}
uintptr_t* __fastcall CreateGraph(void* manager,void*,uintptr_t* out,const uint32_t* key,const float* matrix){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    uint32_t story=0;
    if(creatingSlot>=0&&creatingRemote&&caller==base+0x39C396&&key)if(const auto* item=StoryItem(unsigned(creatingSlot))){
        story=story_item::Composite(item,Word(reinterpret_cast<uintptr_t>(key)));
        AIMP_INFO("full-player equipment: slot %d is the %s here (composite %08X in place of %08X)",creatingSlot,item->name,story,Word(reinterpret_cast<uintptr_t>(key)));
        key=&story;}
    const auto result=originalGraph(manager,out,key,matrix);
    if(story&&!(out&&*out)){storyMissing|=1u<<creatingSlot;AIMP_WARN("full-player equipment: composite %08X is not in this level; the copy's hands stay empty",story);}
    FullPlayerHeldGraphCreated(caller,out);
    FullPlayerThrownGraphCreated(caller,out);
    if(creatingSlot>=0&&creatingSlot<7&&caller==base+0x39C396&&out&&*out){
        auto& lease=leases[creatingSlot];FullPlayerNativeContext c;
        if(!lease.strong&&FullPlayerCopyContext(c)&&Word(*out+4)&&Word(*out+12)){
            reinterpret_cast<Assign>(base+0x673C0)(&lease.strong,out);
            lease.root={static_cast<uint32_t>(lease.strong),Word(lease.strong+12),0};
            lease.root.id=Word(lease.root.entity+12);lease.generation=c.generation;lease.id=c.id;lease.remote=creatingRemote;
            if(!full_player_equipment::RegisterGraphLifetime(c,lease.root))
                AIMP_WARN("full-player equipment: graph shutdown identity registration refused slot=%d allocation=%08X",creatingSlot,lease.root.allocation);
            published.fetch_or(1u<<creatingSlot);
            AIMP_INFO("full-player equipment: retained graph slot=%d template=%08X root=%08X allocation=%08X id=%08X generation=%u BEFORE native activation/give",
                creatingSlot,Word(reinterpret_cast<uintptr_t>(key)),lease.root.entity,lease.root.allocation,lease.root.id,c.generation);
        }
    }
    return result;
}
void __stdcall Give(const void* message){
    if(FullPlayerHeldGive(message,originalGive))return;
    if(!published.load()){originalGive(message);return;}
    // Same native lookup/strong-handle contract the original callback uses.
    uint32_t words[4]{};uintptr_t handle=0,zero=0;
    if(!Copy(reinterpret_cast<uintptr_t>(message),words,sizeof(words))){originalGive(message);return;}
    reinterpret_cast<Resolve>(base+0x5236A0)(reinterpret_cast<void*>(Word(base+0x134EF40)),&handle,words);
    const auto entity=Word(handle+12);int owned=-1;
    for(unsigned i=0;i<7;++i)if((published.load()&(1u<<i))&&full_player_equipment::Contains(leases[i].root,entity,Read)){owned=int(i);break;}
    if(owned<0){
        if(++unretainedGives<=8)AIMP_INFO("full-player equipment: GIVE for entity %08X outside the private graphs (published %02X) passed to the original",
            static_cast<unsigned>(entity),published.load());
        reinterpret_cast<Assign>(base+0x673C0)(&handle,&zero);originalGive(message);return;}
    FullPlayerNativeContext c;const auto& lease=leases[owned];
    const bool takeFence=lease.remote&&!equipmentExecutionFence;
    if(takeFence){AcquireSRWLockExclusive(&stateLock);equipmentExecutionFence=true;}
    leases[owned].regrantQueued=false;
    const auto native=Word(entity+0x20);
    const bool valid=!retirementState.prepared&&FullPlayerCopyContext(c)&&c.generation==lease.generation&&c.id==lease.id&&
        (!lease.remote||remoteAllowed.load())&&
        LogicalType(unsigned(owned),entity)&&RuntimeType(unsigned(owned),native)&&
        Word(native+0x28)==0&&Word(native+0x48)==unsigned(owned)&&
        Word(Word(c.body+0x1100)+owned*4)==0;
    if(valid){
        auto& retained=leases[owned];
        retained.weapon=native;retained.weaponEntity=entity;
        retained.pair[0]=Word(native+0x14);retained.pair[1]=Word(native+0x18);
        words[2]=c.id;words[3]=1; // Native body-ID resolution; always initially holstered.
        ++giveCuts;originalGive(words);
        AIMP_INFO("full-player equipment: native GIVE slot=%d target=%u native=%08X owner=%08X ownerId=%u slotReadback=%08X cuts=%u localInventoryOwner=%08X weaponType=%d",
            owned,c.id,native,Word(native+0x28),Word(native+0x2C),Word(Word(c.body+0x1100)+owned*4),giveCuts,
            Word(Word(Word(base+0x12F0C88)+0x44)+0x3BC0),FullPlayerEquipmentUsesAmmo(unsigned(owned))?int(Word(native+0xD4)):-1);   // 0: its press is no shot (3C92E0 sends no bullet)
    }else AIMP_WARN("full-player equipment: refused owned-graph give slot=%d entity=%08X native=%08X; never falls back to local player",owned,entity,native);
    if(takeFence){equipmentExecutionFence=false;ReleaseSRWLockExclusive(&stateLock);}
    reinterpret_cast<Assign>(base+0x673C0)(&handle,&zero);
}
// Caller holds the CATHODE section and not stateLock: the nested pass reenters
// this phase. Bounded; each call is natively empty (nothing resolves).
thread_local bool probing=false;
void NestedTriggerProbe(void* manager){
    // Never from inside its own nested pass (that pass may run this phase).
    if(probing||!nestedTriggerProbe.load()||!nativeImmediateTrigger||nestedTriggerProbes>=600)return;
    AcquireSRWLockShared(&stateLock);
    const bool due=remoteAllowed.load()&&syncState.pending&&!syncState.failed&&(desiredState.presentMask&0x7F&~attempted);
    ReleaseSRWLockShared(&stateLock);
    if(!due)return;
    static const uint32_t unresolvable[2]{};
    if(++nestedTriggerProbes==1)AIMP_WARN("twin: equipment nested-trigger probe: firing native immediate trigger 530820 (unresolvable target) ahead of each due restore");
    probing=true;nativeImmediateTrigger(manager,unresolvable,unresolvable,0,0,0);probing=false;
}
}
void FullPlayerEquipmentSetNestedTriggerProbe(bool enabled){nestedTriggerProbe=enabled;}
void FullPlayerEquipmentSetHand(bool follows){handFollows=follows;full_player_held::selectMs=follows?full_player_held::kSelectMs:full_player_held::kFollowMs;}
uint32_t FullPlayerEquipmentOwnerDrawnAt(){return remoteAllowed.load()?ownerDrawnAt.load():0;}
bool FullPlayerEquipmentInstall(uintptr_t module){
    if(installed)return base==module;
    // The observer validates these original catalog entries before detouring
    // them. Do not compare their patched prologues again below.
    if(!FullPlayerCatalogLifetimeInstall(module))return false;base=module;
    uint8_t graph[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68,0,0,0,0};
    uint32_t seh=uint32_t(base+0xD37768);std::memcpy(graph+6,&seh,4);
    const uint8_t give[]={0x64,0xA1,0,0,0,0,0x6A,0xFF};
    const uint8_t restore[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x64,0xA1,0,0,0,0};
    const uint8_t select[]={0x53,0x8A,0x5C,0x24,0x10,0x56,0x57};
    const uint8_t ammo[]={0x55,0x8B,0xEC,0x83,0xE4,0xC0,0x0F,0x57,0xC0};
    const uint8_t reserve[]={0x8B,0x41,0x28,0x8B,0x40,0x64,0x80,0x78,0x1C,0};
    const uint8_t total[]={0x56,0x8B,0xF1,0x8B,0x46,0x28,0x8B,0x40,0x64};
    const uint8_t inventoryAmmo[]={0x51,0x53,0x8B,0xD9,0x8B,0x4C,0x24,0x0C,0x85,0xC9};
    const uint8_t grantAmmo[]={0x8B,0x44,0x24,0x04,0x85,0xC0,0x75,0x05,0x32,0xC0,0xC2,0x08};
    const uint8_t clearRow[]={0x8B,0x44,0x24,0x04,0x8D,0x04,0x80,0x8D,0x44,0x81,0x68};
    const uint8_t selectAmmoKind[]={0x83,0xEC,0x08,0x56,0x8B,0xF1,0x8B,0x46,0x28,0x85,0xC0};
    const uint8_t remove[]={0x53,0x56,0x8B,0xF1,0x57,0x8B,0x7C,0x24,0x10};
    const uint8_t detach[]={0x64,0xA1,0,0,0,0,0x6A,0xFF};
    const uint8_t giveItem[]={0x83,0xEC,0x10,0x8B,0x44,0x24,0x18,0x8B,0x10,0x8B,0x40,0x04};
    const uint8_t index[]={0x8B,0x54,0x24,0x04,0x33,0xC0,0x83,0xC1,0x68};
    const uint8_t count[]={0x8B,0x44,0x24,0x04,0x8D,0x04,0x80,0x8B,0x44,0x81,0x70,0xC2,0x04,0x00};
    const uint8_t tutorial[]={0x80,0x7B,0x21,0,0x74,0x3C};
    const uint8_t gatingGrant[]={0x8B,0x44,0x24,0x04,0xC6,0x84,0xC1,0x78,0x03,0,0,0x01};
    const uint8_t gatingSet[]={0x8B,0x44,0x24,0x08,0x8B,0x54,0x24,0x04,0x89,0x84,0xD1,0x74,0x03,0,0};
    const uint8_t gatingLevel[]={0x8B,0x44,0x24,0x04,0x8B,0x84,0xC1,0x74,0x03,0,0,0xC2,0x04,0};
    const uint8_t gatingHas[]={0x8B,0x44,0x24,0x04,0x8A,0x84,0xC1,0x78,0x03,0,0,0xC2,0x04,0};
    const uint8_t freeAllocation[]={0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x50,0x04,0xFF,0xD2};
    uint8_t releaseTemporary[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68,0,0,0,0};
    const auto releaseSeh=uint32_t(base+0xD388C8);std::memcpy(releaseTemporary+6,&releaseSeh,4);
    if(!Signature(0x530950,graph,sizeof(graph))||!Signature(0x3D7DC0,give,sizeof(give))||!Signature(0x39C150,restore,sizeof(restore))||
       !Signature(0x3D7860,select,sizeof(select))||!Signature(0x392200,ammo,sizeof(ammo))||
       !Signature(0x391EC0,reserve,sizeof(reserve))||!Signature(0x3A0690,total,sizeof(total))||
       !Signature(0x38E580,inventoryAmmo,sizeof(inventoryAmmo))||
       !Signature(0x3AA4E0,grantAmmo,sizeof(grantAmmo))||!Signature(0x38DDF0,clearRow,sizeof(clearRow))||
       !Signature(0x3AD7E0,selectAmmoKind,sizeof(selectAmmoKind))||!Signature(0x37F330,index,sizeof(index))||
       !Signature(0x37F3E0,count,sizeof(count))||!Signature(0x39BB78,tutorial,sizeof(tutorial))||
       !Signature(0x37FF10,gatingGrant,sizeof(gatingGrant))||!Signature(0x37FF30,gatingSet,sizeof(gatingSet))||
       !Signature(0x37FF50,gatingLevel,sizeof(gatingLevel))||!Signature(0x37FF60,gatingHas,sizeof(gatingHas))||
       !Signature(0x38DEA0,remove,sizeof(remove))||!Signature(0x3D26D0,detach,sizeof(detach))||!Signature(0x3A3040,giveItem,sizeof(giveItem))||
       !Signature(0x4BAA10,freeAllocation,sizeof(freeAllocation))||!Signature(0x543600,releaseTemporary,sizeof(releaseTemporary)))return false;
    nativeSetAmmo=reinterpret_cast<SetAmmo>(base+0x392200);nativeSelect=reinterpret_cast<SelectItem>(base+0x3D7860);
    finalGraphAssign=reinterpret_cast<Assign>(base+0x673C0);
    nativeRestoreItem=reinterpret_cast<RestoreItem>(base+0x39C150);
    nativeInventoryAmmo=reinterpret_cast<InventoryAmmo>(base+0x38E580);
    nativeInventoryIndex=reinterpret_cast<InventoryIndex>(base+0x37F330);nativeInventoryCount=reinterpret_cast<InventoryCount>(base+0x37F3E0);
    nativeGatingGrant=reinterpret_cast<GatingGrant>(base+0x37FF10);nativeGatingSetLevel=reinterpret_cast<GatingSetLevel>(base+0x37FF30);
    nativeGatingLevel=reinterpret_cast<GatingLevel>(base+0x37FF50);nativeGatingHas=reinterpret_cast<GatingHas>(base+0x37FF60);
    nativeCatalogConstruct=reinterpret_cast<CatalogConstruct>(base+0x3B55F0);nativeCatalogLoad=reinterpret_cast<CatalogLoad>(base+0x3C4E50);
    nativeGrantAmmo=reinterpret_cast<GrantAmmo>(base+0x3AA4E0);nativeClearInventoryRow=reinterpret_cast<ClearInventoryRow>(base+0x38DDF0);
    nativeSelectAmmoKind=reinterpret_cast<SelectAmmoKind>(base+0x3AD7E0);
    nativeDetach=reinterpret_cast<DetachItem>(base+0x3D26D0);nativeGive=reinterpret_cast<GiveItem>(base+0x3A3040);
    skipMaterialTutorial=base+0x39BBBA;
    // Twin probe only (FullPlayerEquipmentSetNestedTriggerProbe); never required.
    uint8_t immediate[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68,0,0,0,0};
    const auto immediateSeh=uint32_t(base+0xD37740);std::memcpy(immediate+6,&immediateSeh,4);
    nativeImmediateTrigger=Signature(0x530820,immediate,sizeof(immediate))?reinterpret_cast<ImmediateTrigger>(base+0x530820):nullptr;
    installed=HookFunction(reinterpret_cast<void*>(base+0x530950),reinterpret_cast<void*>(&CreateGraph),reinterpret_cast<void**>(&originalGraph))&&
        HookFunction(reinterpret_cast<void*>(base+0x3D7DC0),reinterpret_cast<void*>(&Give),reinterpret_cast<void**>(&originalGive))&&
        HookFunction(reinterpret_cast<void*>(base+0x38DEA0),reinterpret_cast<void*>(&RemoveInventoryItem),reinterpret_cast<void**>(&originalRemoveInventory))&&
        HookFunction(reinterpret_cast<void*>(base+0x391EC0),reinterpret_cast<void*>(&ReserveAmmoForWeapon),reinterpret_cast<void**>(&originalReserveAmmo))&&
        HookFunction(reinterpret_cast<void*>(base+0x3A0690),reinterpret_cast<void*>(&TotalAmmoForWeapon),reinterpret_cast<void**>(&originalTotalAmmo))&&
        HookFunction(reinterpret_cast<void*>(base+0x39BB78),reinterpret_cast<void*>(&MaterialTutorialBranch),reinterpret_cast<void**>(&originalMaterialBranch))&&
        HookFunction(reinterpret_cast<void*>(base+0x4BAA10),reinterpret_cast<void*>(&AllocationFreeReturned),reinterpret_cast<void**>(&originalAllocationFree))&&
        HookFunction(reinterpret_cast<void*>(base+0x543600),reinterpret_cast<void*>(&TemporaryReleaseReturned),reinterpret_cast<void**>(&originalTemporaryRelease))&&
        FullPlayerHeldInstall(module)&&FullPlayerHealInstall(module);
    const uint8_t selection[]={0x83,0xEC,0x18,0x56,0x8B,0xF1,0x8B,0x06,0x8B,0x40,0x24,0x85,0xC0};   // not needed for the rest
    if(installed&&!(Signature(0x27EDE0,selection,sizeof(selection))&&
        HookFunction(reinterpret_cast<void*>(base+0x27EDE0),reinterpret_cast<void*>(&SelectSlot),reinterpret_cast<void**>(&originalSlotSelection))))
        AIMP_WARN("full-player equipment: weapon selection 27EDE0 not hooked; the copy keeps its own slot requests");
    return installed;
}
const char* FullPlayerEquipmentRequest(){
    FullPlayerNativeContext c;if(!installed||!FullPlayerCopyContext(c))return "no_verified_full_player_copy";
    if(remoteAllowed.load())return "remote_equipment_authority_active";
    if(requested.load())return "equipment_already_queued";
    FullPlayerCopyLoopback(false);requestGeneration=c.generation;requestUntil=GetTickCount()+5000;requested=true;return "queued";
}
void FullPlayerEquipmentPhase(uintptr_t module,void* manager,unsigned mode){
    FullPlayerCatalogLifetimePhase(module,manager,mode);
    FullPlayerRetirementPhase(module,manager,mode);
    if(!installed||module!=base||mode==1||mode==2)return;
    // The core may have completed body destruction in the call above. While
    // retirement is pinned, no ordinary path may reacquire the freed copy.
    if(FullPlayerEquipmentRetirementRead().prepared){WithoutEquipmentPhase();return;}
    const bool run=requested.exchange(false);
    const bool thrownPending=!FullPlayerThrownRetireReady();
    if(!run&&!published.load()&&!remoteAllowed.load()&&!reserveRetirement.load()&&!thrownPending)return;
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
    EnterCriticalSection(critical);
    FullPlayerNativeContext c;
    const bool valid=FullPlayerCopyContext(c)&&Word(base+0x134EF40)==reinterpret_cast<uintptr_t>(manager);
    if(!remoteAllowed.load()&&thrownPending){FullPlayerNativeContext retiring;
        if(Word(base+0x134EF40)==reinterpret_cast<uintptr_t>(manager)&&FullPlayerCopyContext(retiring,false))FullPlayerThrownRetire(retiring);}
    if(reserveRetirement.load()){FullPlayerNativeContext retiring;
        if(Word(base+0x134EF40)==reinterpret_cast<uintptr_t>(manager)&&FullPlayerCopyContext(retiring,false))RetireReserves(retiring);}
    if(valid&&remoteAllowed.load()){
        if(nestedTriggerProbe.load())NestedTriggerProbe(manager);
        // Recorded for the restore diagnostics; the shared 52CE20 hook already
        // keeps immediate-trigger passes away from this phase (trigger_phase.h).
        const auto queues=trigger_phase::ReadQueues(reinterpret_cast<uintptr_t>(manager),Read);
        const auto previous=currentPhase;currentPhase={mode,trigger_phase::Classify(mode,queues),queues.saved};
        FullPlayerHealPhase(c);HandBefore(c);RemotePhase(c);HandAfter(c);
        currentPhase=previous;
    }
    if(run&&valid&&c.generation==requestGeneration&&static_cast<int32_t>(requestUntil.load()-GetTickCount())>0){
        const auto localController=Word(c.local+0x1100),cloneController=Word(c.body+0x1100);
        if(localController&&cloneController&&localController!=cloneController&&Word(localController+0x1528)==c.local&&Word(cloneController+0x1528)==c.body){
            for(unsigned slot=0;slot<7;++slot){
                if(attempted&(1u<<slot))continue;
                const auto weapon=Word(localController+slot*4);
                if(!RuntimeType(slot,weapon)||Word(weapon+0x28)!=c.local||Word(weapon+0x2C)!=c.localId||Word(cloneController+slot*4))continue;
                const uint32_t ammo=FullPlayerEquipmentUsesAmmo(slot)?Word(weapon+0xE0):0;if(ammo>100000)continue;
                attempted|=1u<<slot;creatingSlot=int(slot);
                AIMP_INFO("full-player equipment: restore BEGIN slot=%u ammo=%u body=%08X privateInventory=%08X phase=52CE20 restoreRva=39C150 live=%08X thread=%lu",
                    slot,ammo,c.body,c.inventory,base+0x39C150,GetCurrentThreadId());
                const auto result=nativeRestoreItem(reinterpret_cast<void*>(c.inventory),c.body,slot,1,RestoreAmmo(slot,&ammo));
                creatingSlot=-1;
                AIMP_INFO("full-player equipment: restore RETURN slot=%u result=%d graph=%08X localWeapon=%08X localOwner=%08X localAmmo=%u; async GIVE pending",
                    slot,result,leases[slot].root.entity,Word(localController+slot*4),Word(weapon+0x28),FullPlayerEquipmentUsesAmmo(slot)?Word(weapon+0xE0):0);
            }
        }
    }
    const auto now=GetTickCount();
    // Logged inside the engine's CATHODE section: keep it rare in a player build.
    if(valid&&now-nextReport>=DiagnosticPeriodMs(1000)){nextReport=now;
        for(unsigned slot=0;slot<7;++slot)if(attempted&(1u<<slot)){
            const auto weapon=Word(Word(c.body+0x1100)+slot*4);
            AIMP_INFO("full-player equipment: READBACK slot=%u native=%08X owner=%08X ownerId=%u ammo=%u selected=%u enabled=%u privateGraph=%08X",
                slot,weapon,Word(weapon+0x28),Word(weapon+0x2C),FullPlayerEquipmentUsesAmmo(slot)?Word(weapon+0xE0):0,Word(Word(c.body+0x1100)+0x150C),Word(Word(c.body+0x1100)+0x1510)&0xFF,leases[slot].root.entity);
        }
    }
    LeaveCriticalSection(critical);
}
bool FullPlayerEquipmentCaptureAtInput(FullPlayerEquipmentState& out,uint32_t now,uint32_t completedTransitionRevision,uint32_t sourceEpoch){
    out={};const auto module=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto generation=CharacterSpawnGeneration();if(!module||!generation)return RejectSource("source_module_or_generation_missing");
    ReserveExecution execution;if(!execution.ready||module!=base||!nativeInventoryAmmo||!nativeInventoryIndex||!nativeInventoryCount||!nativeGatingLevel||!nativeGatingHas)return RejectSource("source_native_consumers_unavailable");
    AcquireSRWLockExclusive(&stateLock);
    if(!sourceEpoch||sourceEpoch!=expectedSourceEpoch){ReleaseSRWLockExclusive(&stateLock);return RejectSource("source_journal_epoch_changed");}
    const auto body=npc_position_native::NativePlayer(module,Read),id=Word(body+0x50),link=Word(body+0x7C8);
    const auto controller=Word(body+0x1100);
    const char* rejected=nullptr;int rejectedSlot=-1;
    const auto check=[&](bool okay,const char* reason){if(!okay&&!rejected)rejected=reason;return okay;};
    bool valid=check(body&&id&&link&&Word(body)==module+0xEF5D80&&controller&&Word(controller+0x1528)==body,"source_player_identity_invalid");
    FullPlayerEquipmentState captured;
    captured.afterMedicalRevision=FullPlayerHealSourceCompletedRevision(generation);
    const auto inventory=Word(Word(module+0x12F0C88)+0x44);
    AmmoItem ammoItems[FullPlayerEquipmentReserveKinds]{};unsigned ammoCount=0;
    valid=check(valid&&inventory&&Word(inventory+0x3BC0)==body&&CatalogAmmo(Word(Word(module+0x12F0C88)+0x40),ammoItems,ammoCount),"source_ammo_catalog_invalid");
    if(valid){captured.reserveCount=uint8_t(ammoCount);
        for(unsigned i=0;valid&&i<ammoCount;++i){const auto& item=ammoItems[i];uint32_t staged=0;
            const auto count=nativeInventoryAmmo(reinterpret_cast<void*>(inventory),item.weapon,1000000,item.kind,0);
            valid=check(count<=100000&&StagedRounds(controller,item,staged)&&staged<=100000-count,"source_reserve_or_staged_ammo_invalid");
            captured.reserves[i]={item.key,item.weaponKey,item.kind,count+staged};
        }
    }
    MaterialItem materialItems[FullPlayerEquipmentMaterialKinds]{};unsigned materialCount=0;
    valid=check(valid&&CatalogMaterials(Word(Word(module+0x12F0C88)+0x40),materialItems,materialCount),"source_material_catalog_invalid");
    if(valid){captured.materialCount=uint8_t(materialCount);
        for(unsigned i=0;valid&&i<materialCount;++i){uint32_t count=0;valid=check(MaterialAmount(inventory,materialItems[i],count),"source_material_count_invalid");
            captured.materials[i]={materialItems[i].key,count};}}
    for(unsigned tool=0;valid&&tool<8;++tool){captured.gatingToolLevel[tool]=nativeGatingLevel(reinterpret_cast<void*>(inventory),tool);
        valid=check(captured.gatingToolLevel[tool]<=3,"source_gating_level_invalid");if(nativeGatingHas(reinterpret_cast<void*>(inventory),tool))captured.gatingToolMask|=1u<<tool;}
    const auto selected=Word(controller+0x150C),enabled=Word(controller+0x1510)&255;
    valid=check(valid&&(selected<7||selected==9||selected==10)&&enabled<=1,"source_selection_invalid");
    valid=check(valid&&FullPlayerHeldCapture(inventory,body,captured.held),"source_held_catalog_or_state_invalid");
    captured.selected=uint8_t(selected);captured.enabled=uint8_t(enabled);captured.capturedMs=now;
    for(unsigned slot=0;valid&&slot<7;++slot){
        const auto weapon=Word(controller+slot*4);if(!weapon)continue;
        valid=check(CaptureSlot(slot,weapon,body,id,captured),"source_slot_type_owner_or_ammo_invalid");if(!valid)rejectedSlot=int(slot);
    }
    valid=check(valid&&generation==CharacterSpawnGeneration()&&npc_position_native::NativePlayer(module,Read)==body&&
        Word(body+0x50)==id&&Word(body+0x7C8)==link&&Word(body+0x1100)==controller,"source_lifetime_changed_during_capture");
    if(valid){
        if(sourceGeneration!=generation||sourceBody!=body||sourceId!=id||sourceLink!=link){
            sourceState={};sourceFence=false;
            sourceGeneration=generation;sourceBody=body;sourceId=id;sourceLink=link;
        }
        captured.revision=sourceState.revision;
        captured.afterTransitionRevision=sourceState.afterTransitionRevision;
        if(!sourceState.revision||sourceFence||!SameEquipment(captured,sourceState,true)){
            if(captured.revision==UINT32_MAX)valid=false;else ++captured.revision;
            captured.afterTransitionRevision=completedTransitionRevision;
        }
        valid=check(valid&&FullPlayerEquipmentValid(captured),"source_state_validation_failed");
        if(valid){sourceState=captured;out=captured;sourceFence=false;}
    }
    const bool changed=valid&&captured.capturedMs==sourceState.capturedMs&&captured.revision!=lastLoggedSource;
    if(changed)lastLoggedSource=captured.revision;
    ReleaseSRWLockExclusive(&stateLock);
    if(!valid)return RejectSource(rejected?rejected:"source_capture_rejected",rejectedSlot);
    // One line per new source revision (rare): what each revision carries for the peer's copy.
    if(changed)AIMP_INFO("full-player equipment: source revision=%u afterTransition=%u afterMedical=%u selected=%u enabled=%u mask=%02X "
        "held=%08X flags=%u count=%u",captured.revision,captured.afterTransitionRevision,captured.afterMedicalRevision,captured.selected,
        captured.enabled,captured.presentMask,captured.held.itemKey,captured.held.flags,captured.held.count);
    sourceReason="source_native_equipment_captured";sourceRejectedSlot=-1;++sourceCaptured;return true;
}
bool FullPlayerEquipmentCapture(FullPlayerEquipmentState& out,uint32_t now,uint32_t maxAgeMs){
    out={};AcquireSRWLockShared(&stateLock);
    const bool valid=!sourceFence&&sourceGeneration==CharacterSpawnGeneration()&&sourceState.revision&&
        uint32_t(now-sourceState.capturedMs)<=maxAgeMs&&Word(sourceBody+0x50)==sourceId&&Word(sourceBody+0x7C8)==sourceLink;
    if(valid)out=sourceState;ReleaseSRWLockShared(&stateLock);return valid;
}
bool FullPlayerEquipmentLastSource(FullPlayerEquipmentState& out){
    out={};AcquireSRWLockShared(&stateLock);
    const bool valid=!sourceFence&&sourceGeneration==CharacterSpawnGeneration()&&sourceState.revision&&Word(sourceBody+0x50)==sourceId;
    if(valid)out=sourceState;ReleaseSRWLockShared(&stateLock);return valid;
}
void FullPlayerEquipmentSourceFence(uint32_t sourceEpoch){AcquireSRWLockExclusive(&stateLock);sourceFence=true;expectedSourceEpoch=sourceEpoch;ReleaseSRWLockExclusive(&stateLock);}
bool FullPlayerEquipmentSubmit(uint64_t peer,uint64_t epoch,uint32_t generation,const FullPlayerEquipmentState& state,uint32_t admittedAgeMs){
    if(!installed||!peer||!epoch||admittedAgeMs>session_timeouts::kOrderedEventMaxAgeMs||generation!=CharacterSpawnGeneration()||!FullPlayerEquipmentValid(state))return false;
    ReserveExecution execution;if(!execution.ready)return false;
    const auto remote=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext c;
    const bool admission=remote.verified!=0;
    if(!remote.active||!remote.bound||!admission||remote.restartRequired||remote.peerId!=peer||remote.epoch!=epoch||remote.generation!=generation||
       !FullPlayerCopyContext(c)||c.generation!=generation)return false;
    bool without=false;
    if(retirementState.prepared){const auto now=GetTickCount();takeover.Copy(c.id,now);
        if(takeover.Ask(now)&&RebindRetiredCatalog(c))TookOver(now,state.revision);
        else if(!takeover.Without(now))return false;
        else without=true;}
    AcquireSRWLockExclusive(&stateLock);
    if(syncState.peer&&(syncState.peer!=peer||syncState.epoch!=epoch||syncState.generation!=generation||syncBody!=c.body||syncId!=c.id)){
        ReleaseSRWLockExclusive(&stateLock);return false;}
    if(syncState.revision){
        if(state.revision==syncState.revision){const bool equal=SameEquipment(state,desiredState)&&state.afterTransitionRevision==desiredState.afterTransitionRevision&&!syncState.failed;ReleaseSRWLockExclusive(&stateLock);return equal;}
        if(static_cast<int32_t>(state.revision-syncState.revision)<=0||syncState.failed){ReleaseSRWLockExclusive(&stateLock);return false;}
    }
    ++syncSerial;desiredState=state;syncBody=c.body;syncId=c.id;softAgainAt=0;softTries=0;
    // Latest-wins absolute state: a late native apply is still correct, so the
    // lease covers a local stall of our own native phases (session_timeouts.h).
    const auto received=GetTickCount();syncDeadline=received+session_timeouts::kNativeApplicationMs;syncObservedAt=received-admittedAgeMs;
    if(syncPairedPause||syncScriptedPause)syncPausedRemaining=session_timeouts::kNativeApplicationMs;
    syncState.peer=peer;syncState.epoch=epoch;syncState.generation=generation;syncState.revision=state.revision;
    syncState.pending=true;syncState.failed=false;std::snprintf(syncState.reason,sizeof(syncState.reason),"queued_native_equipment");
    if(without)std::snprintf(syncState.reason,sizeof(syncState.reason),"copy_without_equipment");   // WithoutEquipmentPhase
    else{OwnerLook(state);remoteAllowed=true;}
    ReleaseSRWLockExclusive(&stateLock);return true;
}
namespace {
// The take-over is refused and the partner is in without its equipment: its revisions are acknowledged in their order, nothing of them
// is applied, and the take-over is asked again. When it works, the newest revision is applied like any other.
void WithoutEquipmentPhase(){
    ReserveExecution execution;FullPlayerNativeContext c;
    if(!execution.ready||!takeover.without||!retirementState.ready||!FullPlayerCopyContext(c)||c.id!=takeover.id)return;
    const auto remote=FullPlayerRemoteGetSnapshot();const auto now=GetTickCount();
    AcquireSRWLockShared(&stateLock);const auto status=syncState;const auto after=desiredState.afterTransitionRevision;
    const bool ours=status.peer&&status.revision&&syncBody==c.body&&syncId==c.id&&status.generation==c.generation;ReleaseSRWLockShared(&stateLock);
    if(!ours||!remote.active||!remote.bound||remote.restartRequired||remote.peerId!=status.peer||remote.epoch!=status.epoch)return;
    if(takeover.Ask(now)&&RebindRetiredCatalog(c)){
        AcquireSRWLockExclusive(&stateLock);
        const bool still=syncState.peer==status.peer&&syncState.epoch==status.epoch&&syncId==c.id;
        if(still){
            ++syncSerial;syncState.pending=true;syncState.failed=false;std::snprintf(syncState.reason,sizeof(syncState.reason),"queued_native_equipment");
            softAgainAt=0;softTries=0;syncDeadline=now+session_timeouts::kNativeApplicationMs;OwnerLook(desiredState);remoteAllowed=true;}
        ReleaseSRWLockExclusive(&stateLock);
        TookOver(now,status.revision);if(!still)FullPlayerEquipmentClear();   // the partner left meanwhile: retired like any other
        return;
    }
    FullPlayerHealPhase(c);   // a medkit it uses meanwhile heals it; its item is passed over, or every later input would wait behind it
    const auto consumed=static_cast<int32_t>(remote.transitionRetired-remote.transitionApplied)>0?remote.transitionRetired:remote.transitionApplied;
    if(!status.pending||(after&&static_cast<int32_t>(consumed-after)<0))return;
    AcquireSRWLockExclusive(&stateLock);
    if(syncState.pending&&syncState.revision==status.revision&&syncState.peer==status.peer&&!remoteAllowed.load()){
        syncState.pending=false;syncState.appliedRevision=status.revision;ClearAppliedReceipts();++syncState.softFailures;
        std::snprintf(syncState.reason,sizeof(syncState.reason),"copy_without_equipment:%s",rebindRefusal);}
    ReleaseSRWLockExclusive(&stateLock);
    static uint32_t told=0;
    if(told!=c.id){told=c.id;AIMP_WARN("full-player equipment: the partner's copy (id %u) has no equipment yet (%s); it plays without, asked again every %u ms",
        c.id,rebindRefusal,FullPlayerTakeover::LateAgainMs);}
}
}
void FullPlayerEquipmentTwinRefuseTakeover(bool refuse){twinRefuseTakeover=refuse;}
void FullPlayerEquipmentNewerQueued(bool queued){newerQueued.store(queued);}
bool FullPlayerEquipmentOwnerPutAway(){
    const auto applied=FullPlayerHealRead().appliedRevision;      // a medkit its owner has used up: the copy is only late with the same one
    AcquireSRWLockShared(&stateLock);const bool put=syncState.revision&&desiredState.selected!=kHeldSlot&&static_cast<int32_t>(desiredState.afterMedicalRevision-applied)<=0;
    ReleaseSRWLockShared(&stateLock);return put;}
void FullPlayerEquipmentTwinFail(){twinFail=true;}
void FullPlayerEquipmentTwinStuck(bool stuck){twinStuck=stuck;}
void FullPlayerEquipmentTwinMark(){twinMark=true;}
FullPlayerEquipmentSnapshot FullPlayerEquipmentRead(){AcquireSRWLockShared(&stateLock);auto out=syncState;
    // A look that was acknowledged and is given again (softly failed, passed over, put back) is nothing anyone waits for: the owner's
    // next look goes in at once, and the session does not lose its "equipment ready" over it.
    out.pending=syncState.pending&&syncState.appliedRevision!=syncState.revision;
    out.receiptCount=receiptCount;out.receiptEvicted=receiptEvicted;
    out.wantedAfterTransition=desiredState.afterTransitionRevision;out.wantedAfterMedical=desiredState.afterMedicalRevision;
    out.phaseVisits=diagPhaseVisits.load();out.baselineWaits=diagBaselineWaits.load();
    out.transitionWaits=diagTransitionWaits.load();out.applyVisits=diagApplyVisits.load();
    out.sourceRevision=sourceState.revision;out.sourceAfterTransition=sourceState.afterTransitionRevision;out.sourceAfterMedical=sourceState.afterMedicalRevision;
    if(receiptCount){out.oldestReceiptRevision=appliedReceipts[receiptHead].revision;
        out.latestReceiptRevision=appliedReceipts[(receiptHead+receiptCount-1)%FullPlayerEquipmentReceiptHistory].revision;}
    ReleaseSRWLockShared(&stateLock);
    out.sourceCaptured=sourceCaptured.load();out.sourceRejected=sourceRejected.load();out.sourceRejectedSlot=sourceRejectedSlot.load();
    std::snprintf(out.sourceReason,sizeof(out.sourceReason),"%s",sourceReason.load());return out;}
bool FullPlayerEquipmentAppliedItem(uint64_t peer,uint64_t epoch,uint32_t generation,uint32_t revision,uint32_t itemKey,uint32_t count){
    if(!peer||!epoch||!generation||!revision||!itemKey||!remoteAllowed.load())return false;
    ReserveExecution execution;if(!execution.ready||generation!=CharacterSpawnGeneration())return false;
    const auto remote=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext current;
    if(!remote.active||!remote.bound||remote.restartRequired||remote.peerId!=peer||remote.epoch!=epoch||remote.generation!=generation||
       !FullPlayerCopyContext(current,false)||current.generation!=generation)return false;
    AcquireSRWLockShared(&stateLock);bool found=false;
    if(remoteAllowed.load()&&!syncState.failed&&syncState.peer==peer&&syncState.epoch==epoch&&syncState.generation==generation&&
       syncBody==current.body&&syncId==current.id){
        for(unsigned i=0;i<receiptCount;++i){const auto& row=appliedReceipts[(receiptHead+i)%FullPlayerEquipmentReceiptHistory];
            if(row.revision!=revision)continue;
            if(row.peer==peer&&row.epoch==epoch&&SameReceiptOwner(row.owner,current)&&
               row.manager==Word(base+0x134EF40)&&row.world==Word(base+0x12F0C88)){
                for(unsigned j=0;j<row.count;++j)if(row.items[j].key==itemKey){found=row.items[j].count==count;break;}}
            break;
        }
    }
    found=found&&remoteAllowed.load();ReleaseSRWLockShared(&stateLock);return found;
}
bool FullPlayerEquipmentRetireReady(){
    if(!FullPlayerHealRetireReady())return false;
    if(!reserveRetirement.load())return FullPlayerHeldRetireReady();
    ReserveExecution execution;if(!execution.ready)return false;
    AcquireSRWLockExclusive(&stateLock);
    if(PrivateAmmoRowsEmpty()&&FullPlayerHeldRetireReady())reserveRetirement=false;
    ReleaseSRWLockExclusive(&stateLock);
    if(!reserveRetirement.load())return true;
    FullPlayerNativeContext c;if(!FullPlayerCopyContext(c,false))return false;
    RetireReserves(c);return !reserveRetirement.load();
}
namespace {
bool RetirementGlobals(){return retirementState.prepared&&retirementReceipt.owner.base==base&&
    retirementReceipt.owner.generation==CharacterSpawnGeneration()&&
    Word(base+0x134EF40)==retirementReceipt.manager&&Word(base+0x134EF3C)==retirementPool&&
    Word(base+0x12F0C88)==retirementReceipt.world;}
bool InventoryResetReadback(uintptr_t inventory){
    uint32_t value=0;
    for(const auto offset:{0x3BC0u,0x3BC8u,0x3BCCu,0x3BECu,0x3BF0u})if(!Read(inventory+offset,&value)||value)return false;
    uint8_t pending=0;if(!Copy(inventory+0x3BF4,&pending,1)||pending)return false;
    for(unsigned i=0;i<8;++i)if(!Read(inventory+0xB9C+4*i,&value)||value)return false;
    for(unsigned i=0;i<34;++i)if(!Read(inventory+0x68+20*i,&value)||value)return false;
    return true;
}
bool RetirementCatalogExact(){
    if(!catalogAttempted)return !catalogReady;
    if(!catalogReady||!PrivateAmmoRowsEmpty()||Word(retirementReceipt.world+0x40)!=retirementSharedCatalog)return false;
    AmmoItem actual[FullPlayerEquipmentReserveKinds]{},shared[FullPlayerEquipmentReserveKinds]{};unsigned count=0,sharedCount=0;
    if(!CatalogAmmo(reinterpret_cast<uintptr_t>(privateCatalog),actual,count)||count!=privateAmmoCount||
       !CatalogAmmo(retirementSharedCatalog,shared,sharedCount)||sharedCount!=count)return false;
    for(unsigned i=0;i<count;++i)if(actual[i].item!=privateAmmo[i].item||actual[i].key!=privateAmmo[i].key||
        actual[i].weapon!=privateAmmo[i].weapon||actual[i].weaponKey!=privateAmmo[i].weaponKey||actual[i].kind!=privateAmmo[i].kind||
        shared[i].item!=retirementSharedAmmo[i]||shared[i].item==actual[i].item||shared[i].key!=actual[i].key||
        shared[i].weapon!=actual[i].weapon||shared[i].weaponKey!=actual[i].weaponKey||shared[i].kind!=actual[i].kind)return false;
    MaterialItem materials[FullPlayerEquipmentMaterialKinds]{},sharedMaterials[FullPlayerEquipmentMaterialKinds]{};
    if(!CatalogMaterials(reinterpret_cast<uintptr_t>(privateCatalog),materials,count)||count!=privateMaterialCount||
       !CatalogMaterials(retirementSharedCatalog,sharedMaterials,sharedCount)||sharedCount!=count)return false;
    for(unsigned i=0;i<count;++i)if(materials[i].item!=privateMaterials[i].item||materials[i].key!=privateMaterials[i].key||
        materials[i].definition!=privateMaterials[i].definition||sharedMaterials[i].item!=retirementSharedMaterials[i]||
        sharedMaterials[i].item==materials[i].item||sharedMaterials[i].key!=materials[i].key||
        sharedMaterials[i].definition!=materials[i].definition)return false;
    return true;
}
bool RebindRefuse(const char* why){rebindRefusal=why;return false;}
// What the retired copy's own bookkeeping still says against a clean end ("" for nothing). As for the held items (HeldLeftover): it
// speaks of the world the load replaced, nothing of that is read, released or kept, and it never decides about the next copy.
const char* EquipmentLeftover(){
    if(!retirementState.ready||retirementState.failed)return "equipment_retirement_not_completed";
    if(catalogAttempted!=catalogReady)return "equipment_catalog_never_completed";
    if(!catalogAttempted&&(privateAmmoCount||privateMaterialCount||retirementState.released||retirementState.remaining))return "equipment_unused_catalog_not_empty";
    for(unsigned i=0;i<7;++i)if(leases[i].strong||!retirementCompleted[i])return "equipment_graph_left";
    return "";
}
bool RebindCrossLoadBookkeeping(uint64_t serial,uintptr_t catalog,const FullPlayerNativeContext& c) noexcept {
    // Called only while the catalog adapter pins the complete new allocation
    // closure. No native operations or reads through old item pointers here.
    if(!FullPlayerCatalogLifetimeRebindScope(serial,catalog,c)||catalog!=reinterpret_cast<uintptr_t>(privateCatalog))
        return RebindRefuse("equipment_outside_the_catalog_transaction");
    if(!retirementState.prepared||retirementState.serial!=serial||FullPlayerRetirementRead().consumedSerial!=serial)
        return RebindRefuse("equipment_retirement_of_another_copy");
    if(c.base!=base||c.inventory!=retirementReceipt.owner.inventory)return RebindRefuse("equipment_private_inventory_changed");
    if(c.generation!=CharacterSpawnGeneration()||c.generation==retirementReceipt.owner.generation)return RebindRefuse("equipment_generation_changed");
    if(retirementState.releasing||creatingSlot!=-1||equipmentExecutionFence)return RebindRefuse("equipment_native_callback_running");
    const bool cleanup=FullPlayerCatalogLifetimeRetirementScope(serial,catalog,c);
    const auto admitted=FullPlayerRemoteGetSnapshot();
    if(!cleanup&&(!admitted.active||!admitted.bound||!admitted.verified||admitted.restartRequired||
       admitted.actorId!=c.id||admitted.generation!=c.generation||!admitted.peerId||!admitted.epoch))return RebindRefuse("equipment_copy_not_admitted");
    if(!cleanup&&!admitted.baseline)return RebindRefuse(kRebindWaitsForBaseline);
    if(cleanup&&(remoteAllowed.load()||requested.load()||reserveRetirement.load()))return RebindRefuse("equipment_still_borrowed");
    // The new level's catalogs by themselves: both complete, two sets of items of the same definitions, the private one untouched.
    AmmoItem ownAmmo[FullPlayerEquipmentReserveKinds]{},sharedAmmo[FullPlayerEquipmentReserveKinds]{};
    MaterialItem ownMaterials[FullPlayerEquipmentMaterialKinds]{},sharedMaterials[FullPlayerEquipmentMaterialKinds]{};
    unsigned ammoCount=0,sharedAmmoCount=0,materialCount=0,sharedMaterialCount=0;
    const auto shared=Word(Word(base+0x12F0C88)+0x40);
    if(!CatalogAmmo(catalog,ownAmmo,ammoCount)||!CatalogMaterials(catalog,ownMaterials,materialCount))return RebindRefuse("equipment_new_private_catalog_incomplete");
    if(!CatalogAmmo(shared,sharedAmmo,sharedAmmoCount)||sharedAmmoCount!=ammoCount||
       !CatalogMaterials(shared,sharedMaterials,sharedMaterialCount)||sharedMaterialCount!=materialCount)return RebindRefuse("equipment_new_shared_catalog_incomplete");
    const char* left=EquipmentLeftover();const bool compare=catalogReady&&!retirementState.absent;
    bool same=ammoCount==privateAmmoCount&&materialCount==privateMaterialCount;
    for(unsigned i=0;i<ammoCount;++i){const auto& a=ownAmmo[i];const auto& s=sharedAmmo[i];const auto& old=privateAmmo[i];
        if(a.item==s.item||a.key!=s.key||a.weapon!=s.weapon||a.weaponKey!=s.weaponKey||a.kind!=s.kind)return RebindRefuse("equipment_new_ammo_differs");
        if(Word(a.item+0x4C))return RebindRefuse("equipment_new_ammo_not_neutral");
        same=same&&a.key==old.key&&a.weaponKey==old.weaponKey&&a.kind==old.kind;}
    for(unsigned i=0;i<materialCount;++i){const auto& a=ownMaterials[i];const auto& s=sharedMaterials[i];const auto& old=privateMaterials[i];
        if(a.item==s.item||a.key!=s.key||a.definition!=s.definition)return RebindRefuse("equipment_new_material_differs");
        if(Word(a.item+0x4C))return RebindRefuse("equipment_new_material_not_neutral");
        same=same&&a.key==old.key&&a.definition==old.definition;}
    if(compare&&!same&&!*left)left="equipment_definitions_differ_from_the_last_level";
    // Every refusal above precedes the held commit. The remaining operations
    // are infallible adapter bookkeeping; no native callback can split it.
    if(!FullPlayerHeldRebindCrossLoad(c,catalog,serial))return RebindRefuse(FullPlayerHeldRebindRefusal());
    if(*left)AIMP_WARN("full-player equipment: the last level's copy did not end cleanly (%s); dropped, nothing of it is touched",left);
    std::copy(ownAmmo,ownAmmo+ammoCount,privateAmmo);std::copy(ownMaterials,ownMaterials+materialCount,privateMaterials);
    privateAmmoCount=ammoCount;privateMaterialCount=materialCount;catalogAttempted=catalogReady=true;
    for(auto& storage:catalogStorages)if(storage.bytes==privateCatalog){storage.used=true;storage.generation=c.generation;}
    // Graphs of another world never shut down or free here any more; a row left behind would refuse a new graph at the same address.
    for(auto& row:graphLifetimes)if(row.root.allocation&&!row.released&&!row.shuttingDown&&row.owner.generation!=c.generation)row={};
    for(auto& lease:leases)lease={};published=0;attempted=0;for(auto& at:attemptedAt)at=0;giveLateReported=0;
    catalogOwner=c;catalogRetired=cleanup;retirementState={};retirementReceipt={};retirementPool=retirementSharedCatalog=0;
    return true;
}
bool RebindRetiredCatalogChecked(const FullPlayerNativeContext& c,bool cleanup){
    if(twinRefuseTakeover.load())return RebindRefuse("twin_injected_refusal");
    if(retirementState.prepared&&c.generation!=retirementReceipt.owner.generation){
        const auto serial=retirementState.serial;
        const bool taken=cleanup?FullPlayerCatalogLifetimeAdoptRetirement(serial,c,&RebindCrossLoadBookkeeping):
            FullPlayerCatalogLifetimeRebind(serial,c,&RebindCrossLoadBookkeeping);
        if(!taken&&*FullPlayerCatalogLifetimeRebindRefusal())rebindRefusal=FullPlayerCatalogLifetimeRebindRefusal();
        return taken;}
    // The legacy same-generation path retains its original exact-pointer
    // proof. The cross-generation path above requires allocation closure.
    if(!retirementState.ready||retirementState.failed||retirementState.releasing||
       FullPlayerRetirementRead().consumedSerial!=retirementState.serial)return RebindRefuse("equipment_retirement_not_completed");
    if(retirementState.absent)return RebindRefuse("equipment_catalog_left_behind");   // until the next level
    if(!RetirementGlobals()||c.generation!=retirementReceipt.owner.generation||c.base!=base)return RebindRefuse("equipment_world_changed");
    if(c.inventory!=retirementReceipt.owner.inventory||c.local!=retirementReceipt.owner.local||c.localId!=retirementReceipt.owner.localId)
        return RebindRefuse("equipment_own_player_or_inventory_changed");
    if(!RetirementCatalogExact())return RebindRefuse("equipment_catalog_not_exact");
    FullPlayerNativeContext fresh;if(!FullPlayerCopyContext(fresh,!cleanup)||!SameReceiptOwner(fresh,c))return RebindRefuse("equipment_copy_context_changed");
    if(cleanup&&(remoteAllowed.load()||requested.load()||reserveRetirement.load()))return RebindRefuse("equipment_still_borrowed");
    for(const auto& lease:leases)if(lease.strong)return RebindRefuse("equipment_graph_not_released");
    if(cleanup?!FullPlayerHeldAdoptRetiredForCleanup(c,reinterpret_cast<uintptr_t>(privateCatalog),retirementState.serial):
       !FullPlayerHeldRebindRetired(c,reinterpret_cast<uintptr_t>(privateCatalog),retirementState.serial))return RebindRefuse(FullPlayerHeldRebindRefusal());
    // Only adapter bookkeeping resets; native catalog/items retain the exact
    // construction and native empty-row proof. No backing object is copied.
    for(auto& lease:leases)lease={};published=0;attempted=0;for(auto& at:attemptedAt)at=0;giveLateReported=0;
    catalogOwner=catalogAttempted?c:FullPlayerNativeContext{};catalogRetired=cleanup;retirementState={};retirementReceipt={};retirementPool=retirementSharedCatalog=0;
    return true;
}
bool RebindRetiredCatalogFor(const FullPlayerNativeContext& c,bool cleanup){
    const auto serial=retirementState.serial;const auto from=retirementReceipt.owner.generation;
    if(RebindRetiredCatalogChecked(c,cleanup))return true;
    // Each condition once for each copy: for a while nothing said which one it was.
    static uint32_t toldId=0;static bool toldCleanup=false;static unsigned told=0;static const char* names[8]{};
    if(toldId!=c.id||toldCleanup!=cleanup){toldId=c.id;toldCleanup=cleanup;told=0;}
    for(unsigned i=0;i<told;++i)if(!std::strcmp(names[i],rebindRefusal))return false;
    if(told==8)return false;names[told++]=rebindRefusal;
    if(!std::strcmp(rebindRefusal,kRebindWaitsForBaseline))AIMP_INFO("full-player equipment: copy id %u waits with its catalog: %s",c.id,rebindRefusal);
    else AIMP_WARN("full-player equipment: the catalog of retired copy %llu (generation %u) is not taken over %s copy id %u (generation %u): %s",
        static_cast<unsigned long long>(serial),from,cleanup?"to remove":"by",c.id,c.generation,rebindRefusal);
    return false;
}
bool RebindRetiredCatalog(const FullPlayerNativeContext& c){return RebindRetiredCatalogFor(c,false);}
}
namespace full_player_equipment {
bool RegisterGraphLifetime(const FullPlayerNativeContext& owner,const Root& root){
    ReserveExecution execution;
    if(!execution.ready||owner.base!=base||owner.generation!=CharacterSpawnGeneration()||!owner.body||!owner.id||
       !owner.inventory||!root.allocation||!root.entity||!root.id)return false;
    GraphLifetime expected;expected.owner=owner;expected.root=root;
    expected.manager=Word(base+0x134EF40);expected.pool=Word(base+0x134EF3C);expected.world=Word(base+0x12F0C88);
    uint32_t id=0,refs=0,invalid=0;
    if(!GraphGlobals(expected)||!GraphStorage(expected,id,refs)||id!=root.id||
       !Read(base+0x134E250,&invalid)||id==invalid)return false;
    GraphLifetime* available=nullptr;
    for(auto& row:graphLifetimes){
        if(!row.root.allocation||row.released){if(!available)available=&row;continue;}
        if(row.root.allocation!=root.allocation&&row.root.entity!=root.entity)continue;
        return !row.failed&&!row.shuttingDown&&!row.shutdownReturns&&
            row.root.allocation==root.allocation&&row.root.entity==root.entity&&row.root.id==root.id&&
            SameReceiptOwner(row.owner,owner)&&GraphGlobals(row);
    }
    if(!available)return false;*available=expected;return true;
}
ReleaseCheck GraphReference(const FullPlayerNativeContext& owner,const Root& root,uintptr_t strong){
    ReserveExecution execution;if(!execution.ready)return ReleaseCheck::Invalid;
    auto* row=GraphRow(root);uint32_t id=0,refs=0;
    if(!row||row->failed||!strong||strong!=root.allocation||
       !SameReceiptOwner(row->owner,owner)||!GraphGlobals(*row)||!GraphStorage(*row,id,refs))return ReleaseCheck::Invalid;
    if(row->shuttingDown)return ReleaseCheck::Busy;
    if(row->shutdownReturns){if(row->shutdownReturns!=1||!ShutdownStorage(*row,id))return ReleaseCheck::Invalid;}
    else if(id!=root.id)return ReleaseCheck::Invalid;
    return refs==1?ReleaseCheck::Ready:ReleaseCheck::Busy;
}
FullPlayerRetirementResult ReleaseFinalGraph(const FullPlayerRetirementReceipt& proof,const Root& root,uintptr_t& strong,
    FullPlayerEquipmentRetirementSnapshot* diagnostics){
    using Result=FullPlayerRetirementResult;ReserveExecution execution;
    FullPlayerEquipmentRetirementSnapshot ignored;auto& state=diagnostics?*diagnostics:ignored;
    state.graphAllocation=root.allocation;state.graphEntity=root.entity;state.graphOriginalId=root.id;
    state.graphNativeId=state.graphRefs=state.graphShutdownReturns=state.graphAllocatorReturns=0;
    const auto refuse=[&](const char* reason){state.graphReason=reason;return Result::Refused;};
    if(!execution.ready||!originalAllocationFree||!finalGraphAssign||graphFreeScope||!FullPlayerRetirementProofCurrent(proof)||
       proof.owner.base!=base||proof.owner.generation!=CharacterSpawnGeneration()||
       Word(base+0x134EF40)!=proof.manager||Word(base+0x134EF3C)!=proof.pool||Word(base+0x12F0C88)!=proof.world)
        return refuse("graph_final_native_lifetime_unproven");
    auto* row=GraphRow(root);
    if(row){state.graphShutdownReturns=row->shutdownReturns;state.graphAllocatorReturns=row->allocatorReturns;
        if(!row->failed&&strong==root.allocation)GraphStorage(*row,state.graphNativeId,state.graphRefs);}
    const auto check=GraphReference(proof.owner,root,strong);
    if(check==ReleaseCheck::Invalid)return refuse("graph_final_identity_or_shutdown_unproven");
    if(check==ReleaseCheck::Busy){state.graphReason=row&&row->shuttingDown?"graph_shutdown_inflight":"graph_external_references";return Result::Pending;}
    if(!row||row->shutdownReturns!=1){state.graphReason="graph_native_shutdown_pending";return Result::Pending;}
    GraphFreeScope scope{strong,0};graphFreeScope=&scope;uintptr_t zero=0;
    state.graphReason="graph_final_release_inflight";
    finalGraphAssign(&strong,&zero);graphFreeScope=nullptr;
    // Never read the allocation after the actual allocator returned. The
    // original-release branch might have acquired another holder in a callback;
    // a cleared handle alone would falsely authorize reuse in that case.
    // Mark the registry before any later reader: the allocation may be gone.
    row->allocatorReturns+=scope.returned;state.graphAllocatorReturns=row->allocatorReturns;
    if(strong||scope.returned!=1){row->failed=true;return refuse("graph_final_allocator_return_unproven");}
    row->released=true;
    if(!FullPlayerRetirementProofCurrent(proof)||!GraphGlobals(*row))return refuse("graph_final_proof_revoked");
    state.graphReason="graph_shutdown_and_allocator_returned";
    AIMP_INFO("full-player graph final release: serial=%llu allocation=%08X entity=%08X originalId=%08X shutdownReturns=%u allocatorReturns=%u generation=%u thread=%lu phase=673C0/4BAA10",
        static_cast<unsigned long long>(proof.serial),root.allocation,root.entity,root.id,row->shutdownReturns,
        row->allocatorReturns,proof.owner.generation,GetCurrentThreadId());
    return Result::Ready;
}
}
namespace {
// This body never got a catalog: it was only ever built, no graph, row or runtime of this module belongs to it. It goes as a body
// alone, whatever refuses the take-over; the core still proves its native destruction and resets its inventory.
bool PrepareWithoutEquipment(const FullPlayerRetirementReceipt& proof){
    if(published.load())return RebindRefuse("equipment_graph_not_released");
    for(const auto& lease:leases)if(lease.strong)return RebindRefuse("equipment_graph_not_released");
    for(const auto& graph:graphLifetimes)if(graph.root.allocation&&!graph.released&&SameReceiptOwner(graph.owner,proof.owner))
        return RebindRefuse("equipment_graph_not_released");
    const auto serial=retirementState.serial;const char* why=rebindRefusal;
    if(!FullPlayerHeldPrepareWithoutCatalog(proof))return RebindRefuse(FullPlayerHeldRebindRefusal());
    FullPlayerCatalogLifetimeLeave(serial,proof.owner.generation);
    for(auto& lease:leases)lease={};for(auto& root:retirementRoots)root={};for(auto& done:retirementCompleted)done=true;
    retirementReceipt=proof;retirementPool=proof.pool;retirementSharedCatalog=Word(proof.world+0x40);
    retirementState={};retirementState.prepared=retirementState.absent=true;retirementState.serial=proof.serial;
    retirementState.reason="copy_without_equipment_waits_for_its_body";
    AIMP_WARN("full-player equipment: copy id %u never had equipment (%s); it is removed without. A partner can join again; copies are without equipment until the next level is loaded",
        proof.owner.id,why);
    return true;
}
}
bool FullPlayerEquipmentPrepareRetirementReceipt(const FullPlayerRetirementReceipt& proof,bool withoutEquipment){
    ReserveExecution execution;
    const auto deny=[](const char* why){retirementState.reason=why;return false;};
    if(retirementState.prepared&&retirementState.serial==proof.serial)return execution.ready&&
        SameReceiptOwner(retirementReceipt.owner,proof.owner)&&RetirementGlobals()&&!retirementState.failed;
    FullPlayerNativeContext current;
    if(!execution.ready||!proof.serial||proof.owner.base!=base||proof.owner.generation!=CharacterSpawnGeneration()||
       proof.manager!=Word(base+0x134EF40)||proof.pool!=Word(base+0x134EF3C)||!proof.pool||proof.world!=Word(base+0x12F0C88)||
       !FullPlayerCopyContext(current,false)||!SameReceiptOwner(current,proof.owner))return deny("equipment_retirement_owner_unproven");
    if(remoteAllowed.load()||requested.load()||
       reserveRetirement.load()||creatingSlot!=-1||equipmentExecutionFence||
       !FullPlayerHealRetireReady()||!FullPlayerThrownRetireReady()||!FullPlayerHeldRetireReady())return deny("equipment_native_borrowers_pending");
    if(retirementState.prepared){
        // The core has pinned the constructed new body's immutable identity,
        // before dispatching any destructor. A failed physical baseline must
        // still retire this body's own serial. This is dormant bookkeeping;
        // ingress remains revoked and no baseline/application is manufactured.
        const auto old=FullPlayerRetirementRead();
        if(!retirementState.ready||old.active||old.failed||old.consumedSerial!=retirementState.serial||
           proof.bodyDestroyed||proof.serviceDestroyed||proof.executorDestroyed||proof.inputDestroyed||proof.inventoryReset||
           proof.serial<=retirementState.serial||SameReceiptOwner(retirementReceipt.owner,proof.owner))return deny("equipment_retirement_before_it_not_completed");
        if(!RebindRetiredCatalogFor(proof.owner,true)){
            if(withoutEquipment&&PrepareWithoutEquipment(proof))return true;
            return deny(rebindRefusal);}
    }
    if(catalogAttempted&&(!catalogReady||!SameCatalogOwner(proof.owner)||!PrivateAmmoRowsEmpty()))return deny("equipment_catalog_construction_or_row_retirement_unproven");
    for(unsigned slot=0;slot<7;++slot){const auto& lease=leases[slot];if(!lease.strong)continue;
        if(lease.generation!=proof.owner.generation||lease.id!=proof.owner.id||
           full_player_equipment::GraphReference(proof.owner,lease.root,lease.strong)==full_player_equipment::ReleaseCheck::Invalid)
            return deny("equipment_root_retirement_identity_unproven");}
    AmmoItem shared[FullPlayerEquipmentReserveKinds]{};MaterialItem materials[FullPlayerEquipmentMaterialKinds]{};unsigned count=0;
    const auto sharedCatalog=Word(proof.world+0x40);
    if(catalogReady){if(!CatalogAmmo(sharedCatalog,shared,count)||count!=privateAmmoCount)return deny("equipment_shared_ammo_catalog_changed");
        if(!CatalogMaterials(sharedCatalog,materials,count)||count!=privateMaterialCount)return deny("equipment_shared_material_catalog_changed");}
    if(!FullPlayerHeldPrepareRetirementReceipt(proof))return deny(FullPlayerHeldRetirementRead().reason);
    retirementReceipt=proof;retirementPool=proof.pool;retirementSharedCatalog=sharedCatalog;
    retirementState={};retirementState.prepared=true;retirementState.serial=proof.serial;
    retirementState.reason="waiting_native_body_and_inventory_retirement";
    for(unsigned i=0;i<privateAmmoCount;++i)retirementSharedAmmo[i]=shared[i].item;
    for(unsigned i=0;i<privateMaterialCount;++i)retirementSharedMaterials[i]=materials[i].item;
    for(unsigned i=0;i<7;++i){retirementRoots[i]=leases[i].root;retirementCompleted[i]=!leases[i].strong;
        if(leases[i].strong)++retirementState.remaining;}
    return true;
}
FullPlayerRetirementResult FullPlayerEquipmentFinalizeRetirement(const FullPlayerRetirementReceipt& proof){
    using Result=FullPlayerRetirementResult;ReserveExecution execution;
    const auto refuse=[](const char* why){retirementState.failed=true;retirementState.reason=why;return Result::Refused;};
    if(retirementState.failed)return Result::Refused;
    if(!execution.ready||!retirementState.prepared||retirementState.serial!=proof.serial||
       !SameReceiptOwner(retirementReceipt.owner,proof.owner)||!RetirementGlobals())return refuse("equipment_retirement_lifetime_changed");
    if(retirementState.releasing)return Result::Pending;
    if(!proof.bodyDestroyed||!proof.executorDestroyed||!proof.serviceDestroyed||!proof.inventoryReset||!proof.inputDestroyed||
       !FullPlayerRetirementProofCurrent(proof))return refuse("equipment_native_retirement_receipt_unproven");
    if(retirementState.ready)return Result::Ready;
    if(!InventoryResetReadback(proof.owner.inventory)||(!retirementState.absent&&!RetirementCatalogExact()))return refuse("equipment_inventory_reset_or_catalog_unproven");
    const auto held=FullPlayerHeldFinalizeRetirement(proof);
    if(held!=Result::Ready){if(held==Result::Refused)return refuse(FullPlayerHeldRetirementRead().reason);
        retirementState.reason="waiting_held_graph_references";return Result::Pending;}
    for(unsigned slot=0;slot<7;++slot){auto& lease=leases[slot];if(retirementCompleted[slot])continue;
        if(std::memcmp(&lease.root,&retirementRoots[slot],sizeof(lease.root)))return refuse("equipment_root_identity_changed");
        // 543600 has released the composite and may already have destroyed the
        // logical weapon child/runtime. Only the independently retained root is
        // readable here; its observed native shutdown precedes final release.
        retirementState.releasing=true;const auto result=full_player_equipment::ReleaseFinalGraph(proof,retirementRoots[slot],lease.strong,&retirementState);
        retirementState.releasing=false;
        if(result==Result::Pending){retirementState.reason=retirementState.graphReason;return result;}
        if(result!=Result::Ready)return refuse(retirementState.graphReason);
        retirementCompleted[slot]=true;++retirementState.released;--retirementState.remaining;
        published.fetch_and(~(1u<<slot));lease={};
        if(!RetirementGlobals()||!FullPlayerRetirementProofCurrent(proof))return refuse("equipment_release_lifetime_changed");
    }
    if(!InventoryResetReadback(proof.owner.inventory)||(!retirementState.absent&&!RetirementCatalogExact()))return refuse("equipment_post_release_readback_changed");
    retirementState.ready=true;retirementState.reason="native_graphs_released_catalog_retained_neutral";return Result::Ready;
}
FullPlayerEquipmentRetirementSnapshot FullPlayerEquipmentRetirementRead(){
    ReserveExecution execution;auto out=retirementState;if(!execution.ready)out.ready=false;return out;
}
bool FullPlayerEquipmentAdoptPlayer(uint64_t serial,uintptr_t local,uint32_t localId){ReserveExecution execution;
    if(!execution.ready||!retirementState.ready||retirementState.failed||retirementState.releasing||retirementState.serial!=serial||
       !RetirementGlobals()||!FullPlayerHeldAdoptPlayer(serial,local,localId))return false;
    retirementReceipt.owner.local=local;retirementReceipt.owner.localId=localId;return true;
}
bool FullPlayerEquipmentReuseReady(){ReserveExecution execution;
    return execution.ready&&retirementState.ready&&!retirementState.failed&&!retirementState.releasing&&
        RetirementGlobals()&&InventoryResetReadback(retirementReceipt.owner.inventory)&&(retirementState.absent||RetirementCatalogExact())&&
        FullPlayerHeldRetirementRead().ready;
}
bool FullPlayerEquipmentRetiredCatalog(uint64_t serial,uintptr_t& own,uintptr_t& shared){
    own=shared=0;ReserveExecution execution;
    if(!execution.ready||retirementState.serial!=serial||
       FullPlayerRetirementRead().consumedSerial!=serial||!FullPlayerEquipmentReuseReady())return false;
    if(!(catalogReady&&catalogAttempted)&&!retirementState.absent&&!FullPlayerEquipmentRetiredCatalogEmpty(serial,
            reinterpret_cast<uintptr_t>(privateCatalog),retirementSharedCatalog))return false;
    own=reinterpret_cast<uintptr_t>(privateCatalog);shared=retirementSharedCatalog;return shared!=0;
}
bool FullPlayerEquipmentRetiredCatalogEmpty(uint64_t serial,uintptr_t own,uintptr_t shared){
    ReserveExecution execution;
    if(!execution.ready||!serial||retirementState.serial!=serial||!retirementState.prepared||
       catalogAttempted||catalogReady||privateAmmoCount||privateMaterialCount||catalogOwner.body||
       own!=reinterpret_cast<uintptr_t>(privateCatalog)||!shared||shared!=retirementSharedCatalog||
       retirementState.released||retirementState.remaining||remoteAllowed.load()||requested.load()||
       reserveRetirement.load()||attempted||published.load()||creatingSlot!=-1||equipmentExecutionFence||
       FullPlayerRetirementRead().consumedSerial!=serial||!FullPlayerEquipmentReuseReady())return false;
    for(unsigned i=0;i<7;++i)if(leases[i].strong||retirementRoots[i].allocation||retirementRoots[i].entity||
        retirementRoots[i].id||!retirementCompleted[i])return false;
    for(const auto& graph:graphLifetimes)if(graph.root.allocation&&!graph.released&&
        SameReceiptOwner(graph.owner,retirementReceipt.owner))return false;
    for(unsigned i=0;i<CatalogBytes;++i)if(privateCatalog[i])return false;
    return true;
}
void FullPlayerEquipmentClear(){
    remoteAllowed=false;ownerSlot=kOwnerSlotUnknown;ownerSeen=copy_hand::kEmptySlot;ownerDrawnAt=0;requested=false;FullPlayerHealClear();FullPlayerHeldClear();
    AcquireSRWLockExclusive(&stateLock);if(catalogAttempted&&!catalogRetired){reserveRetirement=catalogReady;catalogRetired=true;}
    ++syncSerial;syncState={};desiredState={};syncBody=0;syncId=0;syncDeadline=0;
    ClearAppliedReceipts();
    syncPairedPause=syncScriptedPause=false;syncPairedSince=syncPausedRemaining=0;
    sourceState={};sourceGeneration=0;sourceBody=0;sourceId=sourceLink=0;sourceFence=false;
    ReleaseSRWLockExclusive(&stateLock);
    // Clear itself retains exact roots. Only the separate native destructor /
    // inventory-reset transaction may later release them and authorize reuse.
}
bool FullPlayerEquipmentStartOver(){
    ReserveExecution execution;
    if(!execution.ready||creatingSlot!=-1||equipmentExecutionFence||graphFreeScope||retirementState.releasing)return false;
    if(!FullPlayerHeldStartOver())return false;
    unsigned strong=0;for(const auto& lease:leases)if(lease.strong){++strong;private_hiding_graph::NoteAbandoned(lease.strong);}
    if(strong)AIMP_WARN("full-player equipment: %u graphs of the abandoned copy (generation %u) keep their reference; nothing of them is touched",strong,catalogOwner.generation);
    AcquireSRWLockExclusive(&stateLock);
    remoteAllowed=false;requested=false;reserveRetirement=false;ownerSlot=kOwnerSlotUnknown;ownerSeen=copy_hand::kEmptySlot;ownerDrawnAt=0;
    ++syncSerial;syncState={};desiredState={};syncBody=0;syncId=0;syncDeadline=0;syncPairedPause=syncScriptedPause=false;syncPairedSince=syncPausedRemaining=0;
    softAgainAt=0;softTries=0;stuckRevision=0;ClearAppliedReceipts();
    published=0;attempted=0;giveLateReported=0;for(auto& at:attemptedAt)at=0;for(auto& lease:leases)lease={};
    // The rows of graphs that still live in this world stay (their addresses cannot come again, their shutdown is still observed). A
    // row of another world names nothing any more.
    for(auto& row:graphLifetimes)if(row.root.allocation&&!row.released&&!row.shuttingDown&&row.owner.generation!=CharacterSpawnGeneration())row={};
    for(auto& root:retirementRoots)root={};for(auto& done:retirementCompleted)done=false;
    for(auto& item:retirementSharedAmmo)item=0;for(auto& item:retirementSharedMaterials)item=0;
    retirementReceipt={};retirementState={};retirementPool=retirementSharedCatalog=0;takeover={};rebindRefusal="";
    const bool constructed=catalogAttempted;
    for(auto& item:privateAmmo)item={};privateAmmoCount=0;for(auto& item:privateMaterials)item={};privateMaterialCount=0;
    catalogAttempted=catalogReady=catalogRetired=false;catalogOwner={};
    if(constructed||catalogsSpent){   // another header: a free one, or the oldest of a world long gone
        CatalogStorage* next=nullptr;const auto now=CharacterSpawnGeneration();
        for(auto& storage:catalogStorages)if(storage.bytes!=privateCatalog&&!storage.used){next=&storage;break;}
        if(!next)for(auto& storage:catalogStorages)if(storage.bytes!=privateCatalog&&storage.generation!=now&&(!next||int32_t(storage.generation-next->generation)<0))next=&storage;
        catalogsSpent=!next;
        if(next){std::memset(next->bytes,0,CatalogBytes);next->used=false;privateCatalog=next->bytes;}
        else AIMP_WARN("full-player equipment: all %u catalogs of this world are abandoned; copies are without equipment until the next level",CatalogStorages);
    }
    ReleaseSRWLockExclusive(&stateLock);return true;
}
unsigned FullPlayerEquipmentGraphs(uint32_t* roots,unsigned max){
    unsigned n=0;const auto mask=published.load();
    for(unsigned i=0;i<7&&n<max;++i)if((mask&(1u<<i))&&full_player_equipment::Contains(leases[i].root,leases[i].root.entity,Read))roots[n++]=leases[i].root.entity;
    return n;
}
bool FullPlayerEquipmentOwnsEntity(uintptr_t entity){
    const auto mask=published.load();
    if(!mask||!entity)return false;
    for(unsigned i=0;i<7;++i)
        if((mask&(1u<<i))&&full_player_equipment::Contains(leases[i].root,uint32_t(entity),Read))return true;
    return false;
}
}
