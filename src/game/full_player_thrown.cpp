#include "game/scene_relay.h"
#include "game/full_player_thrown.h"
#include "game/full_player_held.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/player_hiding_native.h"
#include "game/character_spawn.h"
#include "game/alien_perception.h"
#include "game/story_gates.h"
#include "game/lift_rides.h"
#include "game/full_player_traversal.h"
#include "game/own_acts.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstring>
#include <cmath>

namespace aimp { namespace {
// Retail SHA256 dde66521798aae8c39ed4e7a3400f561fcecfff83619d1426b9e0cedf5819a90.
// RVAs, preferred base00400000.
uintptr_t base=0;bool installed=false,attempted=false;
std::atomic<bool> failed{false};
FullPlayerThrownSnapshot stats{};
using Inventory=void(__thiscall*)(void*);
using Drop=void(__thiscall*)(void*,uintptr_t);
using EmitThrow=void(__thiscall*)(void*,const void*,const void*,uint32_t,uint32_t,uint32_t);
using EmitPlace=void(__thiscall*)(void*,const void*,uint32_t,uint32_t);
using Remove=void(__thiscall*)(void*,uint32_t,uint32_t);
using Assign=void(__thiscall*)(void*,const void*);
using Player=uintptr_t(__thiscall*)(void*);
using Provider=uintptr_t(__thiscall*)(void*,uintptr_t);
using Transform=uintptr_t(__thiscall*)(void*,uintptr_t,uintptr_t);
using SetTransform=bool(__thiscall*)(void*,uintptr_t,uintptr_t);
Inventory originalThrow=nullptr,originalPlace=nullptr;Drop originalDrop=nullptr;
EmitThrow originalEmitThrow=nullptr;EmitPlace originalEmitPlace=nullptr;Remove originalRemove=nullptr;Player originalPlayer=nullptr;
Provider originalCharacter=nullptr,originalExecutor=nullptr;
Transform originalTransform=nullptr;SetTransform originalSetTransform=nullptr;
void* operands[7]{};
uintptr_t throwResume=0,throwFail=0,placeResume=0,placeFail=0,positionResume=0,positionFail=0;
uintptr_t throwTailResume=0,throwTailFail=0,placeTailResume=0,placeTailFail=0,dropTailResume=0,dropTailFail=0;
uintptr_t cameraResume=0,cameraOriginal=0;
bool Copy(uintptr_t at,void* out,size_t size){__try{std::memcpy(out,reinterpret_cast<void*>(at),size);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return at&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t value=0;Read(at,&value);return value;}
bool Same(const FullPlayerNativeContext& a,const FullPlayerNativeContext& b){return a.base==b.base&&a.body==b.body&&a.id==b.id&&
    a.local==b.local&&a.localId==b.localId&&a.inventory==b.inventory&&a.generation==b.generation;}
struct Execution {
    CRITICAL_SECTION* lock=nullptr;uintptr_t manager=0;bool valid=false;
    Execution(){if(!base||!(manager=Word(base+0x134EF40)))return;
        lock=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(lock);
        valid=Word(base+0x134EF40)==manager;}
    ~Execution(){if(lock)LeaveCriticalSection(lock);}
};
void Fault(const char* reason){if(!failed.exchange(true)){stats.reason=reason;AIMP_WARN("full-player thrown: %s",reason);}}
struct Lease {
    bool active=false,attaching=false,retiring=false,remote=false,revoked=false;
    uintptr_t strong=0,slot=0,manager=0,pool=0,world=0;
    FullPlayerNativeContext owner{};
    full_player_equipment::Root root{};
    uint32_t pair[2]{};
    uint32_t serial=0;                 // own_acts.h: which throw of its owner this is
};
Lease leases[128]{};
FullPlayerNativeContext retainedInventory{};
struct Scope {
    bool remote=false,tracked=false,nativeDrop=false;
    FullPlayerNativeContext owner{};uintptr_t inventory=0;
    full_player_input::Frame input{};unsigned visited=0;
    Lease* creating=nullptr;
    uint32_t item=0;                   // the key of what leaves the hand (definition +14)
    own_acts_wire::Way way=own_acts_wire::Way::Throw;
    bool made=false;                   // from its owner's word, not from the copy's hand (FullPlayerThrownMake)
};
thread_local Scope* scope=nullptr;
struct ProviderScope {bool matched=false,remote=false,hiding=false,cone=false;uintptr_t victim=0;FullPlayerNativeContext owner{};Lease* lease=nullptr;};
thread_local ProviderScope* provider=nullptr;
bool Exact(const FullPlayerNativeContext& owner){FullPlayerNativeContext current;
    return owner.base==base&&owner.generation==CharacterSpawnGeneration()&&
        FullPlayerCopyContext(current,false)&&Same(owner,current)&&Word(owner.body+0x50)==owner.id&&Word(owner.local+0x50)==owner.localId;
}
bool Active(const Scope& s){FullPlayerNativeContext current;full_player_input::Frame input;
    if(s.made)return s.remote&&!failed.load()&&Exact(s.owner);
    return s.remote&&!failed.load()&&Exact(s.owner)&&FullPlayerHeldOwnedInventory(s.inventory,current,true)&&Same(s.owner,current)&&
        // The throw's press was admitted when the copy consumed it; the native throw follows up to a second later, when
        // the next edges can be waiting for their equipment revision and the presented input is neutral or old.
        (s.nativeDrop||(FullPlayerCopyConsumedInput(s.owner.body,input)&&input.lease==s.input.lease&&s.input.aim.valid));
}
Lease* Find(uintptr_t entity){
    for(auto& l:leases)if(l.strong&&full_player_equipment::Contains(l.root,uint32_t(entity),Read))return &l;
    return nullptr;
}
bool LeaseExact(const Lease& l){return l.strong&&Exact(l.owner)&&l.manager==Word(base+0x134EF40)&&
    l.pool==Word(base+0x12F0DE4)&&l.world==Word(base+0x12F0C88)&&
    full_player_equipment::Contains(l.root,l.root.entity,Read);}
void Sweep(){
    for(auto& l:leases){
        if(!l.active||l.attaching||l.retiring||!l.strong)continue;
        // A replacement world never receives a release through its manager.
        if(l.manager!=Word(base+0x134EF40)||l.world!=Word(base+0x12F0C88)||l.pool!=Word(base+0x12F0DE4))continue;
        if(l.owner.generation!=CharacterSpawnGeneration()||!full_player_equipment::Contains(l.root,l.root.entity,Read))continue;
        if((Word(l.slot)&0xFF)&&Word(l.slot+4)==l.strong)continue;
        // Native3A10F0/3A11B0 has retired this exact pool slot. Keep attribution
        // during the final native strong release; no graph/body is manually freed.
        l.active=false;l.retiring=true;uintptr_t empty=0;
        reinterpret_cast<Assign>(base+0x673C0)(&l.strong,&empty);
        l={};++stats.retired;
    }
}
bool DropPosition(const Scope& s){
    const auto controller=Word(s.owner.body+0x1100);float root[3]{},aim[3]{};
    if(!controller||Word(controller+0x1528)!=s.owner.body||!Copy(s.owner.body+0x70,root,12)||!Copy(controller+0x90,aim,12))return false;
    for(unsigned i=0;i<3;++i)if(!std::isfinite(root[i])||!std::isfinite(aim[i]))return false;
    const float x=aim[0]-root[0],z=aim[2]-root[2];return std::isfinite(x*x+z*z)&&x*x+z*z>0.000001f;
}
Scope BeginInventory(uintptr_t inventory,bool& allowed,bool nativeDrop=false){
    Scope s;s.inventory=inventory;s.nativeDrop=nativeDrop;allowed=true;
    if(FullPlayerHeldRetainedInventory(inventory,s.owner)){
        retainedInventory=s.owner;
        s.tracked=s.remote=true;
        FullPlayerNativeContext active;
        const bool admitted=FullPlayerHeldOwnedInventory(inventory,active,true)&&Same(active,s.owner);
        uint32_t age=0;allowed=admitted&&(nativeDrop?DropPosition(s):FullPlayerCopyConsumedInput(s.owner.body,s.input,&age))&&Active(s);
        if(!nativeDrop){full_player_input::Frame presented;
            AIMP_INFO("full-player thrown: the copy's throw %s: input consumed %u ms ago, %s now, aim=%u held=%08X equipment=%u",
                allowed?"accepted":"refused",age,FullPlayerCopyPresentedInput(s.owner.body,presented)?"presented":"neutral or stale",
                unsigned(s.input.aim.valid),Word(inventory+0x3BC8),FullPlayerEquipmentRead().appliedRevision);}
        // No consumed frame of this lease within the ordered window refuses this one native
        // operation; Throw/Place/Drop already return early on !allowed.
        if(admitted&&!allowed)++stats.refused;
    }else if(retainedInventory.inventory&&inventory==retainedInventory.inventory){
        s.owner=retainedInventory;s.tracked=s.remote=true;allowed=false;
    }else if(FullPlayerCopyContext(s.owner,false)&&Exact(s.owner)&&Word(inventory+0x3BC0)==s.owner.local){
        s.tracked=true; // Preserve native local behavior, retain source attribution.
    }
    return s;
}
void __fastcall Throw(void* self,void*){
    Execution execution;bool allowed=true;auto current=BeginInventory(reinterpret_cast<uintptr_t>(self),allowed);
    if(current.remote&&(!execution.valid||!allowed||OwnActsTwinNoHand()))return;
    current.item=Word(Word(current.inventory+0x3BC8)+0x14);
    auto* saved=scope;scope=execution.valid?&current:nullptr;originalThrow(self);scope=saved;
}
void __fastcall Place(void* self,void*){
    Execution execution;bool allowed=true;auto current=BeginInventory(reinterpret_cast<uintptr_t>(self),allowed);
    if(current.remote&&(!execution.valid||!allowed||OwnActsTwinNoHand()))return;
    current.item=Word(Word(current.inventory+0x3BC8)+0x14);current.way=own_acts_wire::Way::Place;
    auto* saved=scope;scope=execution.valid?&current:nullptr;originalPlace(self);scope=saved;
}
void __fastcall DropItem(void* self,void*,uintptr_t item){
    Execution execution;bool allowed=true;auto current=BeginInventory(reinterpret_cast<uintptr_t>(self),allowed,true);
    if(current.remote&&(!execution.valid||!allowed))return;
    current.item=Word(item+0x14);current.way=own_acts_wire::Way::Drop;
    auto* saved=scope;scope=execution.valid?&current:nullptr;originalDrop(self,item);scope=saved;
}
uintptr_t __stdcall Actor(uintptr_t original,unsigned visit){
    if(!scope||!scope->remote)return original;
    // Once an original inventory operation has begun it can clear its held row.
    // The body pin/lease, not that mutable row, protects the native tail stores.
    full_player_input::Frame current;
    if(!Exact(scope->owner)){Fault("throw_place_actor_operand_revoked");return 0;}
    if(scope->nativeDrop?!Active(*scope):(!FullPlayerCopyConsumedInput(scope->owner.body,current)||current.lease!=scope->input.lease)){
        ++stats.refused;return 0;} // Same 0 operand as before (native fail path); no session fault.
    scope->visited|=visit;++stats.operandVisits;return scope->owner.body;
}
uintptr_t __stdcall CameraOffset(uintptr_t nativeStack,uintptr_t camera){
    if(!scope||!scope->remote)return camera?cameraOriginal:cameraResume;
    if(!Actor(scope->owner.body,8))return throwFail;
    const unsigned point[]={0x14,0x18,0x1C},matrix[]={0x3C,0x4C,0x5C};
    for(unsigned i=0;i<3;++i){float p=0,m=0;
        if(!Copy(nativeStack+point[i],&p,4)||!Copy(nativeStack+matrix[i],&m,4)||!std::isfinite(p)||!std::isfinite(m)){
            Fault("native_throw_matrix_invalid");return throwFail;}
        p+=scope->input.aim.throwOffset[i];m+=scope->input.aim.throwOffset[i];
        std::memcpy(reinterpret_cast<void*>(nativeStack+point[i]),&p,4);
        std::memcpy(reinterpret_cast<void*>(nativeStack+matrix[i]),&m,4);
    }
    return cameraResume; // Original native speed, aim subtraction and normalization.
}

// A scratch return target is below the original ESP. All original flags,
// integer registers and x87/SSE state survive helper calls.
#define SAVE_GATE __asm lea esp,[esp-4] __asm pushfd __asm pushad __asm mov ebx,esp __asm sub esp,528 __asm and esp,0FFFFFFF0h __asm fxsave [esp]
#define RETURN_GATE __asm mov [ebx+36],eax __asm fxrstor [esp] __asm mov esp,ebx __asm popad __asm popfd __asm ret
#define RESTORE_GATE __asm fxrstor [esp] __asm mov esp,ebx __asm popad __asm popfd __asm lea esp,[esp+4]
__declspec(naked) void ThrowActorGate(){__asm mov edi,[edx] SAVE_GATE
    __asm push 1 __asm push edi __asm call Actor __asm mov [ebx],eax RESTORE_GATE
    __asm test edi,edi __asm jz failedBody __asm jmp dword ptr [throwResume]
    failedBody: __asm xor eax,eax __asm jmp dword ptr [throwFail]
}
__declspec(naked) void PlaceActorGate(){__asm mov esi,[edx] SAVE_GATE
    __asm push 2 __asm push esi __asm call Actor __asm mov [ebx+4],eax RESTORE_GATE
    __asm test esi,esi __asm jz failedBody __asm jmp dword ptr [placeResume]
    failedBody: __asm xor eax,eax __asm jmp dword ptr [placeFail]
}
__declspec(naked) void PositionActorGate(){__asm mov eax,[ecx] SAVE_GATE
    __asm push 4 __asm push eax __asm call Actor __asm mov [ebx+28],eax RESTORE_GATE
    __asm test eax,eax __asm jz failedBody __asm jmp dword ptr [positionResume]
    failedBody: __asm xor eax,eax __asm jmp dword ptr [positionFail]
}
__declspec(naked) void ThrowTailGate(){__asm mov eax,[edx] SAVE_GATE
    __asm push 16 __asm push eax __asm call Actor __asm mov [ebx+28],eax RESTORE_GATE
    __asm cmp eax,ebx __asm je failedBody __asm jmp dword ptr [throwTailResume]
    failedBody: __asm jmp dword ptr [throwTailFail]
}
__declspec(naked) void PlaceTailGate(){__asm mov eax,[edx] SAVE_GATE
    __asm push 32 __asm push eax __asm call Actor __asm mov [ebx+28],eax RESTORE_GATE
    __asm cmp eax,ebx __asm je failedBody __asm jmp dword ptr [placeTailResume]
    failedBody: __asm jmp dword ptr [placeTailFail]
}
__declspec(naked) void DropTailGate(){SAVE_GATE
    __asm push 64 __asm push esi __asm call Actor __asm mov [ebx+4],eax RESTORE_GATE
    __asm test esi,esi __asm jz failedBody __asm mov eax,[esi+1100h] __asm jmp dword ptr [dropTailResume]
    failedBody: __asm jmp dword ptr [dropTailFail]
}
__declspec(naked) void ThrowCameraGate(){SAVE_GATE
    __asm lea eax,[ebx+40] __asm push esi __asm push eax __asm call CameraOffset
    // Native failure path expects AL=0. Preserve EAX for ordinary/success paths.
    __asm cmp eax,throwFail __asm jne selected __asm mov dword ptr [ebx+28],0
    selected: RETURN_GATE
}
#undef SAVE_GATE
#undef RETURN_GATE
#undef RESTORE_GATE

Lease* Reserve(uintptr_t nativePool){
    if(!scope||!scope->tracked)return nullptr;
    if(!nativePool||nativePool!=Word(base+0x12F0DE4)||(scope->remote&&!Active(*scope))){Fault("throw_native_pool_or_authority_changed");return nullptr;}
    uintptr_t slot=0;for(unsigned i=0;i<128;++i){const auto candidate=nativePool+4+12*i;if(!(Word(candidate)&0xFF)){slot=candidate;break;}}
    if(!slot){Fault("native_throw_pool_full");return nullptr;}
    Sweep();Lease* lease=nullptr;for(auto& candidate:leases)if(!candidate.strong&&!candidate.active){lease=&candidate;break;}
    if(!lease){Fault("throw_graph_ownership_capacity");return nullptr;}
    lease->active=lease->attaching=true;lease->remote=scope->remote;lease->owner=scope->owner;lease->slot=slot;
    lease->manager=Word(base+0x134EF40);lease->world=Word(base+0x12F0C88);lease->pool=nativePool;
    return lease;
}
void Created(Lease* lease){
    lease->attaching=false;
    if(!lease->strong||!LeaseExact(*lease)){
        Fault("throw_graph_native_attachment_failed");return;}
    if(Word(lease->slot+4)!=lease->strong||!(Word(lease->slot)&0xFF)){
        // spawn_explosive/place_item can synchronously reach native cleanup.
        if(!(Word(lease->root.entity+0x2D)&1)){Fault("throw_graph_native_slot_changed");return;}
    }
    ++stats.created;
    Sweep();
}
// Census only: which player's tracked creation this was, and the emitter's own
// start_position (3ADE20 copies matrix words 3/7/11) and velocity operands.
void Census(bool remote,bool placed,uint32_t before,const void* matrix,const void* velocity,uint32_t key){
    if(stats.created==before)return;
    if(placed){++(remote?stats.placedRemote:stats.placedLocal);}else ++(remote?stats.createdRemote:stats.createdLocal);
    auto& r=remote?stats.lastRemote:stats.lastLocal;float m[12]{},v[3]{};
    const bool haveMatrix=matrix&&Copy(reinterpret_cast<uintptr_t>(matrix),m,sizeof(m));
    const bool haveVelocity=velocity&&Copy(reinterpret_cast<uintptr_t>(velocity),v,sizeof(v));
    r.serial=stats.created;r.tick=GetTickCount();r.key=key;
    for(unsigned i=0;i<3;++i){r.origin[i]=haveMatrix?m[3+4*i]:0.f;r.velocity[i]=haveVelocity?v[i]:0.f;}
}
// One item leaves a hand here, with exactly these operands; velocity null: it is laid down (3B5190), not thrown (3B5050).
// serial: which throw of the partner this is; the own player's gets its number here and is told to the partner (own_acts.h).
bool Emit(void* self,const void* matrix,const void* velocity,uint32_t nativeParameter,uint32_t key,uint32_t remaining,uint32_t serial){
    auto* lease=Reserve(reinterpret_cast<uintptr_t>(self));if(!lease)return false;
    const bool remote=scope->remote,placed=!velocity;lease->serial=remote?serial:OwnActsSerial();const auto number=lease->serial;
    auto* previous=scope->creating;scope->creating=lease;const auto before=stats.created;
    if(placed)originalEmitPlace(self,matrix,key,remaining);else originalEmitThrow(self,matrix,velocity,nativeParameter,key,remaining);
    scope->creating=previous;Created(lease);
    Census(remote,placed,before,matrix,velocity,key);
    if(stats.created==before)return false;
    if(!remote&&scope->item){float m[12]{},v[3]{},left=0;std::memcpy(&left,&remaining,4);
        if(Copy(reinterpret_cast<uintptr_t>(matrix),m,sizeof(m))&&(placed||Copy(reinterpret_cast<uintptr_t>(velocity),v,sizeof(v))))
            OwnActsThrew(number,scope->item,placed&&scope->way==own_acts_wire::Way::Throw?own_acts_wire::Way::Place:scope->way,m,v,left);}
    return true;
}
// The partner's throw as its owner's game told it: its start, its speed, its burn time.
bool EmitTold(void* self,const own_acts_wire::Act& act,uint32_t key){
    const float remaining=act.amount;uint32_t left=0;std::memcpy(&left,&remaining,4);
    return Emit(self,act.place,act.way==uint8_t(own_acts_wire::Way::Throw)?act.velocity:nullptr,Word(base+0xEF3048),key,left,act.serial);
}
// The copy's own hand has thrown, laid down or lost it. True: that is done with; what leaves it, if anything, is what its owner told.
bool HandDone(void* self,uint32_t key){
    if(!scope->remote||scope->made||!scope->item||!OwnActsFollows())return false;
    own_acts_wire::Act act;
    if(OwnActsHand(scope->item,act)==own_acts::Throws::Hand::Make&&!EmitTold(self,act,key))OwnActsHandFailed(act.serial);
    return true;
}
// Twin only: the copy's own throw starts beside where it should, as if it stood there.
const void* Shifted(const void* matrix,float (&moved)[12]){
    const float by=scope->remote?OwnActsTwinShift():0.f;if(!by||!Copy(reinterpret_cast<uintptr_t>(matrix),moved,sizeof(moved)))return matrix;
    moved[3]+=by;return moved;
}
void __fastcall CreateThrow(void* self,void*,const void* matrix,const void* velocity,uint32_t nativeParameter,uint32_t key,uint32_t remaining){
    if(!scope||!scope->tracked){originalEmitThrow(self,matrix,velocity,nativeParameter,key,remaining);return;}
    if(HandDone(self,key))return;
    float moved[12]{};Emit(self,Shifted(matrix,moved),velocity,nativeParameter,key,remaining,0);
}
void __fastcall CreatePlace(void* self,void*,const void* matrix,uint32_t key,uint32_t remaining){
    if(!scope||!scope->tracked){originalEmitPlace(self,matrix,key,remaining);return;}
    if(HandDone(self,key))return;
    float moved[12]{};Emit(self,Shifted(matrix,moved),nullptr,0,key,remaining,0);
}
void __fastcall RemoveThrown(void* self,void*,uint32_t first,uint32_t second){
    Execution execution;originalRemove(self,first,second);if(execution.valid)Sweep();
}
ProviderScope BeginProvider(uintptr_t interface){
    ProviderScope p;if(Word(interface)!=base+0xDD1028||Word(interface-0x14)!=base+0xDD13C8)return p;
    if(SceneRelayStarting())SceneRelayNotePlayerRead(0,interface-0x14);
    SceneRelayPlayerRead(interface-0x14);
    if(auto* l=Find(interface-0x14)){p.matched=l->remote;p.remote=l->remote;p.owner=l->owner;p.lease=l;}
    else if(FullPlayerHeldRetainedGraph(interface-0x14,p.owner)){p.matched=p.remote=true;}
    else if(FullPlayerHidingOwnedVariable(interface-0x14,p.owner,p.victim)){p.matched=p.remote=p.hiding=true;}
    // A view cone watching "the player" tests the copy this cycle (alien_perception.cpp "View cones").
    else if(AlienPerceptionConePlayer(interface-0x14,p.victim)){p.matched=p.remote=p.cone=true;}
    // An M07 story gate reads the player nearer to its NPC (story_gates.h); same exact-body answer as a cone.
    else if(StoryGatePlayer(interface-0x14,p.victim)){p.matched=p.remote=p.cone=true;}
    // A host lift's panel/call VariableThePlayer while the copy presses or rides it (lift_rides.h).
    else if(LiftRidesPlayer(interface-0x14,p.victim)){p.matched=p.remote=p.cone=true;}
    // A device's tool going into or out of the copy's hand (full_player_traversal.h, world_animation.h PropDevice).
    else if(FullPlayerTraversalPropPlayer(interface-0x14,p.victim)){p.matched=p.remote=p.cone=true;}
    // A host scene that is not this machine's player's animates the leader's copy (scene_relay.h).
    else if(SceneRelayPlayer(interface-0x14,p.victim)){p.matched=p.remote=p.cone=true;}
    return p;
}
uintptr_t ProviderActor(){
    if(!provider||!provider->matched)return 0;
    if(provider->cone)return provider->victim;
    // Hiding owns an independent private graph and hold. Its exact resolver
    // already selected (or revoked) this victim; held-inventory admission does
    // not apply to that authored animation graph.
    if(provider->hiding){if(provider->victim)++stats.providerVisits;return provider->victim;}
    if(!provider->remote)return Exact(provider->owner)?provider->owner.local:0;
    if(!Exact(provider->owner))return 0;
    const auto admitted=FullPlayerRemoteGetSnapshot();
    if(!admitted.active||!admitted.bound||admitted.restartRequired||admitted.actorId!=provider->owner.id||
       admitted.generation!=provider->owner.generation)return 0;
    if(provider->lease&&(!LeaseExact(*provider->lease)||provider->lease->revoked))return 0;
    if(!provider->lease){FullPlayerNativeContext c;if(!FullPlayerHeldOwnedInventory(provider->owner.inventory,c,true)||!Same(c,provider->owner))return 0;}
    ++stats.providerVisits;return provider->owner.body;
}
uintptr_t __fastcall SelectedPlayer(void* self,void*){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    if(SceneRelayStarting())SceneRelayNotePlayerRead(uint32_t(caller-base),0);
    if(provider&&provider->matched&&(caller==base+0x931AD||caller==base+0x9322D||caller==base+0x93253||caller==base+0x93476))return ProviderActor();
    return originalPlayer(self);
}
uintptr_t __fastcall CharacterProvider(void* self,void*,uintptr_t context){
    Execution execution;auto current=execution.valid?BeginProvider(reinterpret_cast<uintptr_t>(self)):ProviderScope{};
    auto* saved=provider;provider=&current;const auto out=originalCharacter(self,context);provider=saved;return out;
}
uintptr_t __fastcall ExecutorProvider(void* self,void*,uintptr_t context){
    Execution execution;auto current=execution.valid?BeginProvider(reinterpret_cast<uintptr_t>(self)):ProviderScope{};
    auto* saved=provider;provider=&current;const auto out=originalExecutor(self,context);provider=saved;return out;
}
uintptr_t __fastcall TransformProvider(void* self,void*,uintptr_t out,uintptr_t context){
    Execution execution;auto current=execution.valid?BeginProvider(reinterpret_cast<uintptr_t>(self)):ProviderScope{};
    auto* saved=provider;provider=&current;const auto result=originalTransform(self,out,context);provider=saved;return result;
}
bool __fastcall SetTransformProvider(void* self,void*,uintptr_t context,uintptr_t matrix){
    Execution execution;auto current=execution.valid?BeginProvider(reinterpret_cast<uintptr_t>(self)):ProviderScope{};
    auto* saved=provider;provider=&current;const bool result=originalSetTransform(self,context,matrix);provider=saved;return result;
}
// The pair retail's 3A10F0 matches a pool slot by: 4C3360 on the slot handle's
// entity, read live (the parent half can change after creation).
bool LivePair(uintptr_t entity,uint32_t* pair){
    pair[0]=pair[1]=0;if(!entity)return false;
    using Pair=uint32_t*(__thiscall*)(void*,uint32_t*);
    reinterpret_cast<Pair>(base+0x4C3360)(reinterpret_cast<void*>(entity),pair);
    return pair[0]!=0;
}
bool Signature(uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t value[16]{};return n<=sizeof(value)&&Copy(base+rva,value,n)&&!std::memcmp(value,bytes,n);}
bool Add(uintptr_t rva,void* replacement,void** original){return HookFunction(reinterpret_cast<void*>(base+rva),replacement,original);}
} // namespace

bool FullPlayerThrownInstall(uintptr_t image){
    if(installed)return base==image;if(attempted||!image)return false;base=image;
    const uint8_t a[]={0x83,0xEC,0x74,0x53,0x56},b[]={0x83,0xEC,0x34,0x53,0x56},c[]={0x83,0xEC,0x3C,0x53,0x8B,0x5C,0x24,0x44};
    const uint8_t create[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68},remove[]={0x64,0xA1,0,0,0,0};
    const uint8_t actor[]={0x8B,0x3A,0x85,0xFF,0x0F,0x84},place[]={0x8B,0x32,0x85,0xF6,0x74,0x71};
    const uint8_t position[]={0x8B,0x01,0x85,0xC0,0x0F,0x84},tail[]={0x8B,0x02,0x3B,0xC3,0x74,0x2E};
    const uint8_t dropTail[]={0x8B,0x86,0,0x11,0,0},camera[]={0x85,0xF6,0x0F,0x84,0x9A,0,0,0};
    const uint8_t player[]={0x0F,0xB6,0x41,0x04,0x8B,0x09};
    if(!Signature(0x3D4830,a,sizeof(a))||!Signature(0x3D4A00,b,sizeof(b))||!Signature(0x3C7EF0,c,sizeof(c))||
       !Signature(0x3B5050,create,sizeof(create))||Word(base+0x3B5059)!=base+0xD2ECA8||
       !Signature(0x3B5190,create,sizeof(create))||Word(base+0x3B5199)!=base+0xD2ECC8||!Signature(0x3A10F0,remove,sizeof(remove))||
       !Signature(0x39C942,actor,sizeof(actor))||!Signature(0x39CCE4,place,sizeof(place))||!Signature(0x38E734,position,sizeof(position))||
       !Signature(0x3D499B,tail,sizeof(tail))||!Signature(0x3D4AD8,tail,sizeof(tail))||!Signature(0x3C8021,dropTail,sizeof(dropTail))||
       !Signature(0x39C9C0,camera,sizeof(camera))||!Signature(0x3866E0,player,sizeof(player))||
       Word(base+0xDD1028+0xB0)!=base+0x931A0||Word(base+0xDD1028+0xC0)!=base+0x93220||
       Word(base+0xDD1028+0x20)!=base+0x93240||Word(base+0xDD1028+0x60)!=base+0x93450)return false;
    attempted=true;throwResume=base+0x39C94C;throwFail=base+0x39CB19;placeResume=base+0x39CCEA;placeFail=base+0x39CD5B;
    positionResume=base+0x38E73E;positionFail=base+0x38E83A;throwTailResume=base+0x3D49A1;throwTailFail=base+0x3D49CF;
    placeTailResume=base+0x3D4ADE;placeTailFail=base+0x3D4B0C;dropTailResume=base+0x3C8027;dropTailFail=base+0x3C809C;
    cameraResume=base+0x39CA62;cameraOriginal=base+0x39C9C8;
    installed=Add(0x3D4830,reinterpret_cast<void*>(&Throw),reinterpret_cast<void**>(&originalThrow))&&
        Add(0x3D4A00,reinterpret_cast<void*>(&Place),reinterpret_cast<void**>(&originalPlace))&&
        Add(0x3C7EF0,reinterpret_cast<void*>(&DropItem),reinterpret_cast<void**>(&originalDrop))&&
        Add(0x39C942,reinterpret_cast<void*>(&ThrowActorGate),&operands[0])&&
        Add(0x39CCE4,reinterpret_cast<void*>(&PlaceActorGate),&operands[1])&&
        Add(0x38E734,reinterpret_cast<void*>(&PositionActorGate),&operands[2])&&
        Add(0x3D499B,reinterpret_cast<void*>(&ThrowTailGate),&operands[3])&&
        Add(0x3D4AD8,reinterpret_cast<void*>(&PlaceTailGate),&operands[4])&&
        Add(0x3C8021,reinterpret_cast<void*>(&DropTailGate),&operands[5])&&
        Add(0x39C9C0,reinterpret_cast<void*>(&ThrowCameraGate),&operands[6])&&
        Add(0x3B5050,reinterpret_cast<void*>(&CreateThrow),reinterpret_cast<void**>(&originalEmitThrow))&&
        Add(0x3B5190,reinterpret_cast<void*>(&CreatePlace),reinterpret_cast<void**>(&originalEmitPlace))&&
        Add(0x3A10F0,reinterpret_cast<void*>(&RemoveThrown),reinterpret_cast<void**>(&originalRemove))&&
        Add(0x931A0,reinterpret_cast<void*>(&CharacterProvider),reinterpret_cast<void**>(&originalCharacter))&&
        Add(0x93220,reinterpret_cast<void*>(&ExecutorProvider),reinterpret_cast<void**>(&originalExecutor))&&
        Add(0x93240,reinterpret_cast<void*>(&TransformProvider),reinterpret_cast<void**>(&originalTransform))&&
        Add(0x93450,reinterpret_cast<void*>(&SetTransformProvider),reinterpret_cast<void**>(&originalSetTransform))&&
        Add(0x3866E0,reinterpret_cast<void*>(&SelectedPlayer),reinterpret_cast<void**>(&originalPlayer));
    stats.available=installed;stats.reason=installed?"ready":"hook_install_failed";
    AIMP_INFO("full-player thrown: installed=%d; inventory3D4830/3D4A00/3C7EF0, native graph3ADE20, exact VariableThePlayer providers",installed);
    return installed;
}
bool FullPlayerThrownAvailable(){return installed&&!failed.load();}
void FullPlayerThrownGraphCreated(uintptr_t caller,uintptr_t* root){
    if(caller!=base+0x3ADF32||!scope||!scope->creating)return;
    auto& lease=*scope->creating;
    if(!root||!*root||lease.strong||!Exact(lease.owner)){Fault("throw_graph_creation_lifetime_changed");return;}
    reinterpret_cast<Assign>(base+0x673C0)(&lease.strong,root);
    lease.root={uint32_t(lease.strong),Word(lease.strong+12),0};lease.root.id=Word(lease.root.entity+12);
    if(!full_player_equipment::Contains(lease.root,lease.root.entity,Read)){Fault("throw_graph_root_invalid");return;}
    // 4C3360 = (leaf id, folded parent instance hash). A freshly created
    // thrown graph has no parent yet (entity+8 == 0), so the native pair is
    // (id, 0): retail's own 3A10F0 compares exactly that. Only the leaf id is
    // required here; retirement re-reads the live pair (LivePair).
    if(!LivePair(lease.root.entity,lease.pair))Fault("throw_graph_source_pair_invalid");
}
bool FullPlayerThrownOwnedGraph(uintptr_t entity,FullPlayerNativeContext& out){
    out={};Execution execution;if(!execution.valid)return false;
    if(auto* l=Find(entity)){if(!l->remote||!LeaseExact(*l))return false;out=l->owner;return true;}return false;
}
uintptr_t FullPlayerThrownDamageSource(uintptr_t cause){
    Execution execution;if(!execution.valid)return 0;
    if(auto* l=Find(cause))if(LeaseExact(*l))return l->remote?l->owner.body:l->owner.local;return 0;
}
bool FullPlayerThrownSourcePair(uint32_t first,uint32_t second,FullPlayerNativeContext& out,uintptr_t& source){
    // second is the parent hash half of 4C3360: 0 for a parentless thrown graph.
    out={};source=0;Execution execution;if(!execution.valid||!first)return false;
    using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const uint32_t*);
    const uint32_t pair[]={first,second};uintptr_t handle=0,empty=0;
    reinterpret_cast<Resolve>(base+0x5236A0)(reinterpret_cast<void*>(execution.manager),&handle,pair);
    auto* lease=Find(Word(handle+12));const bool matched=lease!=nullptr;
    if(lease){out=lease->owner;if(LeaseExact(*lease)&&(!lease->remote||!lease->revoked))source=lease->remote?out.body:out.local;}
    reinterpret_cast<Assign>(base+0x673C0)(&handle,&empty);return matched;
}
bool FullPlayerThrownMake(const own_acts_wire::Act& act,const char*& why){
    Execution execution;if(!execution.valid||!installed){why="no_script_section";return false;}
    if(failed.load()){why="thrown_items_down";return false;}
    if(scope){why="another_throw_runs";return false;}
    Scope s;if(!FullPlayerCopyContext(s.owner,false)||!Exact(s.owner)){why="no_copy";return false;}
    const auto pool=Word(base+0x12F0DE4);const auto key=FullPlayerHeldEmitterKey(act.item);
    if(!pool){why="no_pool";return false;}if(!key){why="item_not_in_the_catalog";return false;}
    s.inventory=s.owner.inventory;s.item=act.item;s.way=own_acts_wire::Way(act.way);s.tracked=s.remote=s.made=true;
    scope=&s;const bool done=EmitTold(reinterpret_cast<void*>(uintptr_t(pool)),act,key);scope=nullptr;
    if(!done)why=stats.reason;return done;
}
uint32_t FullPlayerThrownSerial(uint32_t first,uint32_t second,bool& remote){
    remote=false;Execution execution;if(!execution.valid||!first)return 0;
    using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const uint32_t*);
    const uint32_t pair[]={first,second};uintptr_t handle=0,empty=0;
    reinterpret_cast<Resolve>(base+0x5236A0)(reinterpret_cast<void*>(execution.manager),&handle,pair);
    const auto* lease=Find(Word(handle+12));const uint32_t serial=lease&&LeaseExact(*lease)?lease->serial:0;if(serial)remote=lease->remote;
    reinterpret_cast<Assign>(base+0x673C0)(&handle,&empty);return serial;
}
void FullPlayerThrownClear(){Execution execution;if(!execution.valid)return;for(auto& l:leases)if(l.remote)l.revoked=true;Sweep();}
bool FullPlayerThrownRetire(const FullPlayerNativeContext& context){
    Execution execution;if(!execution.valid)return FullPlayerThrownRetireReady();
    for(auto& l:leases){if(!l.remote||!l.active)continue;l.revoked=true;
        if(l.attaching||l.retiring||!Same(l.owner,context)||!LeaseExact(l))return false;
        if((Word(l.slot)&0xFF)&&Word(l.slot+4)==l.strong){
            if(!LivePair(Word(l.strong+12),l.pair))return false;
            originalRemove(reinterpret_cast<void*>(l.pool),l.pair[0],l.pair[1]);
            if((Word(l.slot)&0xFF)&&Word(l.slot+4)==l.strong){Fault("native_thrown_retirement_readback_failed");return false;}
        }
    }
    Sweep();return FullPlayerThrownRetireReady();
}
bool FullPlayerThrownRetireReady(){Execution execution;if(!execution.valid){for(const auto& l:leases)if(l.remote&&(l.active||l.retiring))return false;return true;}Sweep();
    for(const auto& l:leases)if(l.remote&&(l.active||l.retiring))return false;return true;}
void FullPlayerThrownForget(){Execution execution;if(!execution.valid||scope)return;unsigned held=0;
    // Sweep never touches an item of another world, so its row used to stay for good: a flare that lay there when the level changed kept
    // every later friend out. The engine's item, where it still exists, goes its own way without a name.
    for(auto& l:leases)if(l.active||l.retiring||l.strong)if(l.remote||l.owner.generation!=CharacterSpawnGeneration()){++held;l={};}
    if(failed.exchange(false))stats.reason=installed?"ready":"hook_install_failed";
    if(held)AIMP_WARN("full-player thrown: %u thrown items of the last session are forgotten",held);}
bool FullPlayerThrownRecover(){if(!FullPlayerThrownRetireReady())return false;if(failed.exchange(false))stats.reason=installed?"ready":"hook_install_failed";return true;}
FullPlayerThrownSnapshot FullPlayerThrownRead(){Execution execution;auto out=stats;out.available=installed;out.failed=failed.load();out.active=0;
    if(execution.valid)for(const auto& l:leases)if(l.active||l.retiring)++out.active;return out;}
} // namespace aimp
