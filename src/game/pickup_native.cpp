#include "game/pickup_native.h"
#include "game/pickup_catalog.h"
#include "game/npc_position_native.h"
#include "game/full_player_equipment.h"
#include "game/inventory_material.h"
#include "game/inventory_held.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "net/frame_window.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <sstream>
#include <iomanip>

namespace aimp {namespace {
uintptr_t base=0;bool installed=false;
SRWLOCK lock=SRWLOCK_INIT;
using Add=bool(__thiscall*)(void*,void*,void*);
using Assign=void*(__thiscall*)(void*,const void*);
using Matrix=void*(__thiscall*)(void*,float*);
using Index=int(__thiscall*)(void*,uintptr_t);
using Count=uint32_t(__thiscall*)(void*,int);
using Space=bool(__thiscall*)(void*,uintptr_t,uint32_t);
using Callback=void*(__thiscall*)(void*,unsigned*,const unsigned*,unsigned,unsigned,const void*);
Add originalAdd=nullptr;Assign assignHandle=nullptr,assignTrigger=nullptr;
Callback makeCallback=nullptr;
Matrix worldMatrix=nullptr;Index inventoryIndex=nullptr;Count inventoryCount=nullptr;Space inventorySpace=nullptr;
thread_local bool dispatching=false;
thread_local uintptr_t dispatchedEntity=0;
struct Execution {CRITICAL_SECTION* section=nullptr;
    Execution(){if(base&&*reinterpret_cast<uintptr_t*>(base+0x134EF40)){
        section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
        if(!*reinterpret_cast<uintptr_t*>(base+0x134EF40)){LeaveCriticalSection(section);section=nullptr;}}}
    ~Execution(){if(section)LeaveCriticalSection(section);}};
bool Copy(uintptr_t at,void* out,size_t n){__try{std::memcpy(out,reinterpret_cast<void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t v=0;Read(at,&v);return v;}
struct Player {uintptr_t body=0,inventory=0,world=0,manager=0,triggerPool=0;uint32_t id=0,link=0,leaf=0,parent=0;};
struct Observation {
    bool known=false;uint32_t initial=0,key=0;
    uint32_t rootId=0,compositeId=0;
    uintptr_t ownerAllocation=0,owner=0,compositeAllocation=0,composite=0;
    uintptr_t rootAllocation=0,root=0,addAllocation=0,add=0,itemEntity=0,payload=0,item=0;
    float position[3]{};
};
struct Pending {uintptr_t handle=0,trigger=0;Observation observed;bool authorized=false,denied=false,executing=false,releasing=false;
    bool expired=false; // no host answer by the deadline: a retryable zero outcome, never a fault
    uint32_t deadline=0;};
PickupNativeSnapshot state;pickup_wire::LoadKey load;pickup_wire::Epoch localEpoch,peerEpoch;
uint64_t peerId=0,nextTransaction=0;Player player;Pending pending;Observation observations[pickup_catalog::Capacity]{};
unsigned observeCursor=0,sweeps=0;
struct Candidate {bool valid=false,reachable=false,space=false;uint32_t at=0,count=0,capacity=0,quantity=0;float distance=-1;};
Candidate candidates[pickup_catalog::Capacity]{};
struct SourceCommand {
    bool enabled=false,attempted=false,queued=false,dispatching=false,releasing=false,dispatched=false,executed=false,acknowledged=false,failed=false;
    uint32_t generation=0,start=0,requestedAt=0,dispatchedAt=0,completedAt=0,before=0,after=0,granted=0;
    uint64_t transaction=0;unsigned index=0;uintptr_t handle=0,message=0,body=0,inventory=0;uint32_t actorId=0;Observation observed;float distance=-1;
    const char* reason="idle";
};
SourceCommand sourceCommand;
bool SourceReferences(){return sourceCommand.dispatching||sourceCommand.releasing||sourceCommand.handle||sourceCommand.message;}
bool References(){return pending.releasing||pending.handle||pending.trigger||SourceReferences();}
// A normal pending request intentionally retains its context while awaiting
// the host permit. It is not a destructor/dispatch in flight.
bool RetiringReferences(){return SourceReferences()||pending.releasing||
    ((!state.armed||state.failed)&&(pending.handle||pending.trigger));}
void Fail(const char* why){state.failed=true;state.open=false;state.reason=why;state.retiring=References();
    if(sourceCommand.attempted&&!sourceCommand.acknowledged){sourceCommand.queued=false;sourceCommand.failed=true;sourceCommand.reason=why;}}
bool Signature(uintptr_t rva,const uint8_t* bytes,size_t n){uint8_t b[24]{};return n<=sizeof(b)&&Copy(base+rva,b,n)&&!memcmp(b,bytes,n);}
uint32_t Combine(uint32_t a,uint32_t b){if(!b)return a;if(!a)return b;uint64_t v=uint64_t(a)|(uint64_t(b)<<32);v=~v+v*262144;v=(v^(v>>31))*21;v=(v^(v>>11))*65;return uint32_t((v>>22)^v);}
uint32_t ParentHash(const entity_path::Path& p){uint32_t h=p.ids[p.count-2];for(unsigned i=p.count-2;i>0;--i)h=Combine(p.ids[i-1],h);return h;}
// Spawned sources. A catalog spawner path ends in
// the authored GCIP_WorldPickup composite's PickupSpawner_GCIP, but the engine instantiates
// GCIP_WorldPickup natively (vtable E78A08, type 758A8A77, interface E78648 at +14) and never
// constructs that child. The native entity at the path's parent retains the strong handle of
// its spawned TemporaryEntity at +2C (CHSV01 host dump: all 20 spawned sources).
constexpr uint32_t GcipVtable=0xE78A08,GcipInterface=0xE78648,GcipType=0x758A8A77,GcipSpawned=0x2C;
constexpr uint32_t SectionChildrenMax=8192; // CHSV01: the four sections hold 971..1896 children
entity_path::Path NativePath(const pickup_catalog::Entry& e){auto p=e.path;if(e.spawner)p.ids[--p.count]=0;return p;}
// Collection management. Spawned sources are observed (loot census) but
// their collection stays retail until a connected collect scenario accepts the managed path
// for them; their binding never matched the runtime entity before, so this is unchanged
// behaviour. The offline adapter test enables it to exercise that path.
bool manageSpawned=false;
bool Managed(unsigned index){return index<pickup_catalog::Count()&&(!pickup_catalog::Entries()[index].spawner||manageSpawned);}
// The composite of an instance (parent) hash: the parent-map lookup of npc_position_native::Bind.
uintptr_t Composite(uint32_t parent){
    const auto owner=Word(base+0x1354678),container=Word(owner),count=Word(container+8),array=Word(container+12);
    if(!owner||!container||!count||count>500000||!array)return 0;
    uint32_t lo=0,hi=count;while(lo<hi){const auto mid=(lo+hi)/2;if(Word(array+mid*8+4)<parent)lo=mid+1;else hi=mid;}
    if(lo==count||Word(array+lo*8+4)!=parent||(lo&&Word(array+(lo-1)*8+4)>=parent)||
       (lo+1<count&&Word(array+(lo+1)*8+4)<=parent))return 0;
    const auto composite=Word(Word(array+lo*8)+12),vt=Word(composite);
    return composite&&vt==base+0xFE1D2C&&Word(vt+12)==base+0x561EF0?composite:0;
}
// A GCIP_WorldPickup's section has too many children for npc_position_native::Bind (512, and
// its 2048-word journal): find the unique existing child with the leaf ID here instead. Every
// caller holds the CATHODE execution section. The owner found is kept per catalog index and
// re-verified at each use (allocation, vtable, ID, parent, full path), so an observation sweep
// does not rescan a thousand children per source.
npc_position_native::LogicalBinding owners[pickup_catalog::Capacity]{};
bool OwnerCurrent(const npc_position_native::LogicalBinding& o,uintptr_t composite,const entity_path::Path& path){
    entity_path::Path actual;
    return o.entity&&o.allocation&&Word(o.allocation+4)&&Word(o.allocation+12)==o.entity&&Word(o.entity)==base+GcipVtable&&
        Word(o.entity+12)==path.ids[path.count-1]&&Word(Word(o.entity+8)+12)==composite&&
        entity_path::Capture(o.entity,Read,actual)&&npc_position_native::SamePath(actual,path);
}
bool ResolveSpawned(unsigned index,npc_position_native::LogicalBinding& binding){
    const auto path=NativePath(pickup_catalog::Entries()[index]);const auto composite=Composite(ParentHash(path));
    auto& owner=owners[index];if(!composite)return false;
    if(!OwnerCurrent(owner,composite,path)){owner={};
        const auto children=Word(composite+0x2C),n=Word(children+8),items=Word(children+12);
        if(!children||!n||n>SectionChildrenMax||!items)return false;
        npc_position_native::LogicalBinding found;
        for(uint32_t i=0;i<n;++i){const auto ref=Word(items+4*i),entity=ref?Word(ref+12):0;
            if(!entity||Word(entity+12)!=path.ids[path.count-1])continue;
            if(found.entity)return false;found={entity,ref};}
        if(!OwnerCurrent(found,composite,path))return false;
        owner=found;
    }
    binding=owner;return true;
}
bool Resolve(unsigned index,npc_position_native::LogicalBinding& binding){
    const auto& e=pickup_catalog::Entries()[index];if(e.spawner)return ResolveSpawned(index,binding);
    npc_position_native::Authored a{e.path.ids[e.path.count-1],ParentHash(e.path),e.path};entity_path::Path actual;
    return npc_position_native::Bind(base,a.leaf,a.parent,&a,1,Read,actual,&binding,0xE2C278);
}
bool Contains(const Observation& o,uintptr_t entity){return full_player_equipment::Contains(
    {uint32_t(o.rootAllocation),uint32_t(o.root),o.rootId},uint32_t(entity),Read);}
bool Node(uintptr_t allocation,uintptr_t expectedType,uintptr_t& entity,uint32_t& id){
    entity=0;id=0;uint32_t value=0,refs=0,vt=0,invalid=0;
    if(!allocation||!Read(allocation+4,&refs)||!refs||!Read(allocation+12,&value)||!value||
       !Read(value,&vt)||vt!=base+expectedType||!Read(value+12,&id)||!id||
       !Read(base+0x134E250,&invalid)||id==invalid)return false;
    entity=value;return true;
}
bool Children(uintptr_t parent,uint32_t& array,uint32_t& count){
    const auto children=Word(parent+0x2C);if(Word(parent)!=base+0xFE1D2C||!children)return false;
    count=Word(children+8);array=Word(children+12);return count&&count<=512&&array;
}
bool SiblingItem(uintptr_t add,uintptr_t& item){
    item=0;const auto parent=Word(Word(add+8)+12);uint32_t array=0,count=0;if(!Children(parent,array,count))return false;
    for(unsigned i=0;i<count;++i){const auto entity=Word(Word(array+4*i)+12);if(!entity||Word(entity+12)!=0xF7A88FF5)continue;
        if(item||Word(entity)!=base+0xE2E978||Word(entity+0x14)!=base+0xE2E5E0||Word(Word(entity+8)+12)!=parent)return false;item=entity;}
    return item!=0;
}
// Traverse only already constructed native composite children. No lazy graph
// creation and no guess based on a repeated leaf ID or a pickup manager slot.
bool FindAdd(uintptr_t rootAllocation,uintptr_t root,uintptr_t& add,uintptr_t& allocation){
    struct Parent {uintptr_t allocation,entity;};Parent queue[512]{{rootAllocation,root}};unsigned head=0,tail=1;add=allocation=0;
    while(head<tail){const auto parent=queue[head++];uint32_t array=0,count=0;if(!Children(parent.entity,array,count))continue;
        for(unsigned i=0;i<count;++i){const auto ref=Word(array+4*i),entity=Word(ref+12);if(!entity)continue;
            if(!Word(ref+4)||Word(entity+8)!=parent.allocation)return false;
            if(Word(entity+12)==0xE2835CFB&&Word(entity)==base+0xE2C278){if(add)return false;add=entity;allocation=ref;}
            if(Word(entity)==base+0xFE1D2C){if(tail==512)return false;
                for(unsigned j=0;j<tail;++j)if(queue[j].entity==entity)return false;queue[tail++]={ref,entity};}}
    }
    return add&&allocation;
}
bool Identity(unsigned index,Observation& o){
    o={};npc_position_native::LogicalBinding bound;if(!Resolve(index,bound))return false;
    o.ownerAllocation=bound.allocation;o.owner=bound.entity;
    if(pickup_catalog::Entries()[index].spawner){
        if(Word(bound.entity+0x10)!=GcipType||Word(bound.entity+0x14)!=base+GcipInterface)return false;
        // The native GCIP_WorldPickup retains its spawned TemporaryEntity
        // here (zero while nothing is spawned). 524B60 publishes its separate
        // Composite at +24; only that already-spawned child owns the native
        // child array. Keep the Temporary as the lifetime/ancestry root.
        o.rootAllocation=Word(bound.entity+GcipSpawned);
        if(!Node(o.rootAllocation,0xFC8024,o.root,o.rootId))return false;
        o.compositeAllocation=Word(o.root+0x24);
        if(!Node(o.compositeAllocation,0xFE1D2C,o.composite,o.compositeId)||
           Word(o.composite+8)!=o.rootAllocation||
           !FindAdd(o.compositeAllocation,o.composite,o.add,o.addAllocation))return false;
    }else {o.add=bound.entity;o.addAllocation=bound.allocation;o.rootAllocation=Word(o.add+8);
        if(!Node(o.rootAllocation,0xFE1D2C,o.root,o.rootId))return false;
        o.compositeAllocation=o.rootAllocation;o.composite=o.root;o.compositeId=o.rootId;}
    return Word(o.add)==base+0xE2C278&&Word(o.add+0x14)==base+0xE2BEE0&&Word(o.add+12)==0xE2835CFB&&
        Word(o.addAllocation+4)&&Word(o.addAllocation+12)==o.add&&Contains(o,o.add)&&SiblingItem(o.add,o.itemEntity);
}
bool Supply(Observation& o){
    o.payload=Word(o.itemEntity+0x20);o.item=Word(o.payload);int16_t quantity=0;
    const bool material=inventory_material::Index(base,o.item,Copy)>=0,held=inventory_held::Index(base,o.item,Copy)>=0;
    const bool ammo=!material&&!held;
    if(!o.payload||!o.item||(ammo&&Word(o.item)!=base+0xEF40B0)||!Copy(o.payload+4,&quantity,2)||quantity<=0)return false;
    unsigned char craft=0,vanish=0;
    if(!Copy(o.item+0x21,&craft,1)||(!material&&craft)||!Copy(o.item+0x39,&vanish,1)||vanish||
       !Word(o.item+0x1C)||Word(o.item+0x1C)>100000||(ammo&&Word(o.item+0x54)>38))return false;
    o.key=Word(o.item+0x14);o.initial=uint32_t(quantity);if(!o.key||(ammo&&!Word(o.item+0x50)))return false;
    // Shared local catalog membership is required. A private proxy Ammo object
    // may have identical keys, but must never be handed to local AddToInventory.
    const auto catalog=Word(Word(base+0x12F0C88)+0x40);uintptr_t node=Word(catalog+4),prior=0;bool found=false;
    if(!catalog||Word(catalog)!=base+0xEF3EA4||!Word(catalog+0x48)||Word(catalog+0x48)>4096)return false;
    for(unsigned n=0;node&&n<4096;++n){if(Word(node+4)!=prior)return false;found|=Word(node)==o.item;prior=node;node=Word(node+8);}
    return !node&&found&&prior==Word(catalog+8);
}
bool Position(Observation& o){float matrix[12]{};worldMatrix(reinterpret_cast<void*>(o.add),matrix);
    for(unsigned i=0;i<3;++i){o.position[i]=matrix[3+4*i];if(!std::isfinite(o.position[i])||std::fabs(o.position[i])>100000)return false;}return true;}
bool Observe(unsigned index,Observation* current=nullptr){Observation o;if(!Identity(index,o)||!Supply(o)||!Position(o))return false;
    auto& saved=observations[index];if(saved.known){
        // A replacement spawn never inherits the prior collection entitlement.
        if(saved.ownerAllocation!=o.ownerAllocation||saved.owner!=o.owner||saved.rootAllocation!=o.rootAllocation||
           saved.root!=o.root||saved.rootId!=o.rootId||saved.compositeAllocation!=o.compositeAllocation||
           saved.composite!=o.composite||saved.compositeId!=o.compositeId||saved.addAllocation!=o.addAllocation||
           saved.add!=o.add||saved.itemEntity!=o.itemEntity||saved.item!=o.item||saved.key!=o.key)return false;
    }else {saved=o;saved.known=true;++state.observed;}
    if(current)*current=o;return true;
}
bool PlayerCurrent(bool interaction=false,bool requireAlive=true){return state.generation&&state.generation==CharacterSpawnGeneration()&&player.body&&
    player.manager&&player.triggerPool&&Word(base+0x134EF40)==player.manager&&Word(base+0x134EF3C)==player.triggerPool&&
    npc_position_native::NativePlayer(base,Read)==player.body&&Word(base+0x12F0C88)==player.world&&Word(player.world+0x44)==player.inventory&&
    Word(player.inventory+0x3BC0)==player.body&&Word(player.body)==base+0xEF5D80&&Word(player.body+0x50)==player.id&&
    Word(player.body+0x54)==player.leaf&&Word(player.body+0x58)==player.parent&&Word(player.body+0x7C8)==player.link&&
    (!requireAlive||(Word(player.body+0x33C)&0xffff))&&(!interaction||!(Word(player.body+0x294)>>24));}
bool Reach(uintptr_t body,const Observation& o){float position[3]{};if(!Copy(body+0x70,position,sizeof(position)))return false;
    float squared=0;for(unsigned i=0;i<3;++i){if(!std::isfinite(position[i]))return false;const float d=position[i]-o.position[i];squared+=d*d;}
    return std::isfinite(squared)&&squared<=9.0f;}
bool Amount(uintptr_t inventory,uintptr_t item,uint32_t& amount){
    const int index=inventoryIndex(reinterpret_cast<void*>(inventory),item);if(index<0){if(index!=-1)return false;amount=0;return true;}
    if(index>=34||Word(inventory+0x68+20*index)!=item)return false;amount=inventoryCount(reinterpret_cast<void*>(inventory),index);
    return amount<=Word(item+0x1C)&&amount<=100000;
}
bool SameObservation(const Observation& a,const Observation& b){
    return a.rootId==b.rootId&&a.compositeId==b.compositeId&&a.ownerAllocation==b.ownerAllocation&&a.owner==b.owner&&
        a.rootAllocation==b.rootAllocation&&a.root==b.root&&a.compositeAllocation==b.compositeAllocation&&a.composite==b.composite&&
        a.addAllocation==b.addAllocation&&a.add==b.add&&a.itemEntity==b.itemEntity&&a.payload==b.payload&&a.item==b.item&&
        a.key==b.key&&a.initial==b.initial;
}
bool SourceCandidate(unsigned index,Observation& o){
    auto& c=candidates[index];c={};c.at=GetTickCount();
    if(!Managed(index)||!PlayerCurrent(true)||!Observe(index,&o))return false;
    float p[3]{};if(!Copy(player.body+0x70,p,sizeof(p)))return false;float squared=0;
    for(unsigned i=0;i<3;++i){if(!std::isfinite(p[i]))return false;const float d=p[i]-o.position[i];squared+=d*d;}
    if(!std::isfinite(squared)||!Amount(player.inventory,o.item,c.count))return false;
    c.capacity=Word(o.item+0x1C);c.quantity=o.initial;c.distance=std::sqrt(squared);c.reachable=squared<=9;
    c.space=c.count<c.capacity&&inventorySpace(reinterpret_cast<void*>(player.inventory),o.item,1);
    c.valid=true;return true;
}
void ReleaseSourceReferences(){
    if(sourceCommand.dispatching||sourceCommand.releasing)return;
    if(!sourceCommand.handle&&!sourceCommand.message){state.retiring=RetiringReferences();return;}
    if(CharacterSpawnGeneration()!=state.generation||Word(base+0x134EF40)!=player.manager||
       Word(base+0x134EF3C)!=player.triggerPool){sourceCommand.failed=true;sourceCommand.reason="source_callback_pool_changed";
        Fail("pickup_old_generation_reference_quarantined");return;}
    sourceCommand.releasing=true;state.retiring=true;ReleaseSRWLockExclusive(&lock);
    const bool savedDispatching=dispatching;const auto savedEntity=dispatchedEntity;
    dispatching=true;dispatchedEntity=sourceCommand.observed.add;uintptr_t empty=0;
    assignTrigger(&sourceCommand.message,&empty);assignHandle(&sourceCommand.handle,&empty);
    dispatching=savedDispatching;dispatchedEntity=savedEntity;AcquireSRWLockExclusive(&lock);
    sourceCommand.releasing=false;state.retiring=RetiringReferences();
    if(sourceCommand.handle||sourceCommand.message){sourceCommand.failed=true;sourceCommand.reason="source_callback_release_failed";
        Fail("pickup_source_callback_release_failed");}
}
void Release(){
    if(pending.releasing)return;
    if(!pending.handle&&!pending.trigger){state.retiring=RetiringReferences();return;}
    // Native references are released only in their original world generation.
    // A missed preload cleanup is quarantined; never run an old callback's
    // destructor against a replacement world or claim cleanup succeeded.
    if(state.generation!=CharacterSpawnGeneration()||!player.manager||!player.triggerPool||
       Word(base+0x134EF40)!=player.manager||Word(base+0x134EF3C)!=player.triggerPool){Fail("pickup_reference_generation_or_pool_changed");return;}
    uintptr_t empty=0;dispatching=true;dispatchedEntity=pending.observed.add;pending.releasing=true;state.retiring=true;
    ReleaseSRWLockExclusive(&lock);
    assignTrigger(&pending.trigger,&empty);assignHandle(&pending.handle,&empty);
    AcquireSRWLockExclusive(&lock);dispatching=false;dispatchedEntity=0;pending.releasing=false;
    state.retiring=RetiringReferences();if(pending.handle||pending.trigger)Fail("pickup_context_release_failed");
}
bool __fastcall HookAdd(void* self,void*,void* handle,void* trigger){
    const uintptr_t allocation=Word(reinterpret_cast<uintptr_t>(handle)),entity=Word(allocation+12);
    if(!entity||Word(entity+12)!=0xE2835CFB||Word(entity)!=base+0xE2C278||reinterpret_cast<uintptr_t>(self)!=entity+0x14)
        return originalAdd(self,handle,trigger);
    if(dispatching&&entity==dispatchedEntity)return true;
    Execution execution;if(!execution.section){AcquireSRWLockShared(&lock);const bool managed=state.armed;ReleaseSRWLockShared(&lock);
        return managed?true:originalAdd(self,handle,trigger);}
    AcquireSRWLockExclusive(&lock);
    if(!state.armed){ReleaseSRWLockExclusive(&lock);return originalAdd(self,handle,trigger);}
    int index=-1;Observation o;
    for(unsigned i=0;i<pickup_catalog::Count();++i){Observation candidate;
        if(Managed(i)&&Identity(i,candidate)&&candidate.add==entity&&candidate.addAllocation==allocation){index=int(i);o=candidate;break;}}
    if(index<0){ReleaseSRWLockExclusive(&lock);return originalAdd(self,handle,trigger);}
    const auto payload=Word(o.itemEntity+0x20),item=Word(payload);
    if(item&&Word(item)!=base+0xEF40B0&&inventory_material::Index(base,item,Copy)<0&&inventory_held::Index(base,item,Copy)<0){ReleaseSRWLockExclusive(&lock);return originalAdd(self,handle,trigger);}
    // Managed supplies remain uncollected until gameplay authority is opened.
    if(!state.open||state.failed||state.pending||state.result||!PlayerCurrent(true)||
       !Observe(unsigned(index),&o)||!Reach(player.body,o)){ReleaseSRWLockExclusive(&lock);return true;}
    if(nextTransaction==UINT64_MAX){Fail("pickup_transaction_exhausted");ReleaseSRWLockExclusive(&lock);return true;}
    const auto now=GetTickCount();state.request={};state.request.load=load;state.request.source=localEpoch;state.request.target=peerEpoch;
    state.request.transaction=++nextTransaction;state.request.sourceMs=now;state.request.itemKey=o.key;
    state.request.requested=o.initial;state.request.path=pickup_catalog::Entries()[index].path;
    pending={};pending.observed=o;pending.deadline=now+5000;
    assignHandle(&pending.handle,handle);assignTrigger(&pending.trigger,trigger);
    if(pending.handle!=allocation||!pending.trigger){Fail("pickup_context_retain_failed");ReleaseSRWLockExclusive(&lock);return true;}
    state.pending=true;state.reason="awaiting_host_permit";
    ReleaseSRWLockExclusive(&lock);return true;
}
void SourcePhase(void* manager){
    if(!sourceCommand.queued)return;
    auto refuse=[](const char* why){sourceCommand.queued=false;sourceCommand.failed=true;sourceCommand.reason=why;};
    // Dispatched by the next native phase: up to a frame (250 ms floor, net/frame_window.h).
    if(!sourceCommand.enabled||sourceCommand.generation!=state.generation||
       GetTickCount()-sourceCommand.requestedAt>frame_window::SourceAge(250,frame_window::LocalFrameMs())){
        refuse("source_dispatch_expired");return;}
    if(state.pending||state.result||References()){refuse("source_native_transaction_busy");return;}
    Observation current;
    if(!SourceCandidate(sourceCommand.index,current)||!SameObservation(current,sourceCommand.observed)){
        refuse("source_native_identity_changed");return;}
    const auto& c=candidates[sourceCommand.index];sourceCommand.distance=c.distance;
    if(!c.reachable){refuse("source_out_of_reach");return;}
    if(!c.space){refuse("source_inventory_full");return;}
    if(!makeCallback||!player.triggerPool||!Word(player.triggerPool+4)){refuse("source_callback_pool_unavailable");return;}
    // Native callback owns the target handle and manager time. No adapter SRW
    // spans construction, the production HookAdd, or reference destructors.
    sourceCommand.queued=false;sourceCommand.dispatching=true;sourceCommand.dispatched=true;
    sourceCommand.dispatchedAt=GetTickCount();sourceCommand.reason="dispatching_native_callback";state.retiring=true;
    ReleaseSRWLockExclusive(&lock);
    assignHandle(&sourceCommand.handle,&current.addAllocation);
    if(sourceCommand.handle==current.addAllocation)
        makeCallback(manager,reinterpret_cast<unsigned*>(&sourceCommand.message),reinterpret_cast<const unsigned*>(&sourceCommand.handle),0x4000000,0,nullptr);
    AcquireSRWLockShared(&lock);
    const bool dispatchAllowed=state.armed&&state.open&&!state.failed&&sourceCommand.enabled&&PlayerCurrent(true)&&
        sourceCommand.message&&sourceCommand.handle==current.addAllocation;
    ReleaseSRWLockShared(&lock);
    if(dispatchAllowed)
        HookAdd(reinterpret_cast<void*>(current.add+0x14),nullptr,&sourceCommand.handle,&sourceCommand.message);
    AcquireSRWLockExclusive(&lock);sourceCommand.dispatching=false;
    if(state.armed&&!state.failed&&state.pending&&pending.handle==current.addAllocation&&
       pending.trigger==sourceCommand.message&&npc_position_native::SamePath(state.request.path,pickup_catalog::Entries()[sourceCommand.index].path)){
        sourceCommand.transaction=state.request.transaction;sourceCommand.reason="awaiting_host_permit";
    }else{sourceCommand.failed=true;sourceCommand.reason="source_callback_not_captured";Fail("pickup_source_callback_not_captured");}
    ReleaseSourceReferences();
}
}}

namespace aimp {
bool PickupNativeInstall(uintptr_t image){
    if(installed)return base==image;if(!image)return false;base=image;
    const uint8_t add[]={0x55,0x8B,0xEC,0x83,0xE4,0xC0,0x6A,0xFF};
    const uint8_t handle[]={0x55,0x8B,0x6C,0x24,0x08,0x56,0x8B,0xF1,0x3B,0xEE};
    const uint8_t trigger[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x8B,0xF1,0x3B,0xFE};
    const uint8_t matrix[]={0x55,0x8B,0xEC,0x8B,0x41,0x08,0x56,0x8D,0x71,0x08};
    const uint8_t index[]={0x8B,0x54,0x24,0x04,0x33,0xC0,0x83,0xC1,0x68};
    const uint8_t count[]={0x8B,0x44,0x24,0x04,0x8D,0x04,0x80,0x8B,0x44,0x81,0x70,0xC2,0x04,0x00};
    const uint8_t space[]={0x8B,0x44,0x24,0x04,0x85,0xC0,0x75,0x05,0x32,0xC0,0xC2,0x08,0x00};
    const uint8_t callback[]={0x55,0x8B,0xEC,0x6A,0xFF,0x68};
    if(!Signature(0x174EF0,add,sizeof(add))||!Signature(0x673C0,handle,sizeof(handle))||
       !Signature(0xAA130,trigger,sizeof(trigger))||!Signature(0x4C2900,matrix,sizeof(matrix))||
       !Signature(0x37F330,index,sizeof(index))||!Signature(0x37F3E0,count,sizeof(count))||!Signature(0x38E6B0,space,sizeof(space))||
       !Signature(0x526FF0,callback,sizeof(callback))||Word(base+0xE2BEE0+0x284)!=base+0x174EF0)return false;
    assignHandle=reinterpret_cast<Assign>(base+0x673C0);assignTrigger=reinterpret_cast<Assign>(base+0xAA130);
    worldMatrix=reinterpret_cast<Matrix>(base+0x4C2900);inventoryIndex=reinterpret_cast<Index>(base+0x37F330);inventoryCount=reinterpret_cast<Count>(base+0x37F3E0);
    inventorySpace=reinterpret_cast<Space>(base+0x38E6B0);
    makeCallback=reinterpret_cast<Callback>(base+0x526FF0);
    installed=HookFunction(reinterpret_cast<void*>(base+0x174EF0),reinterpret_cast<void*>(&HookAdd),reinterpret_cast<void**>(&originalAdd));
    state.installed=installed;return installed;
}
bool PickupNativeAvailable(){return installed;}
bool PickupNativeArm(const pickup_wire::LoadKey& key,const pickup_wire::Epoch& local,const pickup_wire::Epoch& peer,uint64_t id){
    if(!installed||!key.Valid()||!local.Valid()||!peer.Valid()||!id||local.generation!=CharacterSpawnGeneration()||!NpcPositionScopeMatches())return false;
    Execution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&lock);
    if(state.armed){const bool same=!state.failed&&load==key&&localEpoch==local&&peerEpoch==peer&&peerId==id&&PlayerCurrent();ReleaseSRWLockExclusive(&lock);return same;}
    if(References()||sourceCommand.queued||state.failed){ReleaseSRWLockExclusive(&lock);return false;}
    player={};player.world=Word(base+0x12F0C88);player.body=npc_position_native::NativePlayer(base,Read);player.inventory=Word(player.world+0x44);
    player.manager=Word(base+0x134EF40);player.triggerPool=Word(base+0x134EF3C);
    player.id=Word(player.body+0x50);player.link=Word(player.body+0x7C8);player.leaf=Word(player.body+0x54);player.parent=Word(player.body+0x58);
    state={};state.installed=true;state.generation=local.generation;
    if(!player.id||!player.link||!PlayerCurrent()){ReleaseSRWLockExclusive(&lock);return false;}
    load=key;localEpoch=local;peerEpoch=peer;peerId=id;state.armed=true;state.reason="prepared_input_closed";
    std::memset(observations,0,sizeof(observations));for(auto& c:candidates)c={};for(auto& o:owners)o={};sourceCommand={};observeCursor=sweeps=0;
    ReleaseSRWLockExclusive(&lock);return true;
}
bool PickupNativeArmSource(const pickup_wire::LoadKey& key,const pickup_wire::Epoch& local,const pickup_wire::Epoch& peer,uint64_t id,uint32_t start){
    Execution execution;if(!execution.section||!PickupNativeArm(key,local,peer,id))return false;
    AcquireSRWLockExclusive(&lock);const bool okay=!state.pending&&!state.result&&
        (!sourceCommand.enabled||sourceCommand.start==start);
    if(okay){sourceCommand.enabled=true;sourceCommand.start=start;sourceCommand.generation=local.generation;
        if(!sourceCommand.attempted)sourceCommand.reason="source_ready";}
    ReleaseSRWLockExclusive(&lock);return okay;
}
const char* PickupNativeQueueSource(const entity_path::Path& path,uint32_t generation,uint32_t start){
    const auto index=pickup_catalog::Index(path);if(index<0)return "pickup_path_not_in_catalog";
    if(!Managed(unsigned(index)))return "pickup_source_not_managed";
    Execution execution;if(!execution.section)return "pickup_native_unavailable";
    AcquireSRWLockExclusive(&lock);const char* reason=nullptr;Observation observed;
    if(!sourceCommand.enabled||sourceCommand.start!=start||generation!=state.generation||sourceCommand.generation!=generation||
       !state.armed||!state.open||state.failed||!PlayerCurrent(true))reason="pickup_requires_current_source_recording";
    else if(sourceCommand.attempted)reason="pickup_source_already_submitted_no_retry";
    else if(state.pending||state.result||References())reason="pickup_native_transaction_busy";
    else if(!SourceCandidate(unsigned(index),observed))reason="pickup_native_identity_unavailable";
    else if(!candidates[index].reachable)reason="pickup_out_of_reach";
    else if(!candidates[index].space)reason="pickup_inventory_full";
    else{sourceCommand.attempted=sourceCommand.queued=true;sourceCommand.index=unsigned(index);sourceCommand.observed=observed;
        sourceCommand.body=player.body;sourceCommand.actorId=player.id;sourceCommand.inventory=player.inventory;
        sourceCommand.requestedAt=GetTickCount();sourceCommand.distance=candidates[index].distance;sourceCommand.reason="queued_native_callback";
        reason="queued_native_callback";}
    ReleaseSRWLockExclusive(&lock);return reason;
}
const char* PickupNativeTwin(const char* argument){
    static char where[80];const bool ask=!std::strncmp(argument,"at:",3);const int index=atoi(argument+(ask?3:0));
    if(index<0||unsigned(index)>=pickup_catalog::Count())return "pickup_index_out_of_range";
    if(!Managed(unsigned(index)))return "pickup_source_not_managed";
    Execution execution;if(!execution.section)return "pickup_native_unavailable";
    AcquireSRWLockExclusive(&lock);const char* reason="queued_native_callback";Observation observed;
    if(!state.armed||!state.open||state.failed||!PlayerCurrent(true))reason="pickup_channel_not_open";
    else if(ask){if(!Observe(unsigned(index),&observed))reason="pickup_native_identity_unavailable";
        else{_snprintf_s(where,sizeof where,_TRUNCATE,"%.3f,%.3f,%.3f",observed.position[0],observed.position[1],observed.position[2]);reason=where;}}
    else if(state.pending||state.result||References()||sourceCommand.queued)reason="pickup_native_transaction_busy";
    else if(!SourceCandidate(unsigned(index),observed))reason="pickup_native_identity_unavailable";
    else if(!candidates[index].reachable)reason="pickup_out_of_reach";
    else if(!candidates[index].space)reason="pickup_inventory_full";
    else{sourceCommand={};sourceCommand.enabled=sourceCommand.attempted=sourceCommand.queued=true;sourceCommand.generation=state.generation;
        sourceCommand.index=unsigned(index);sourceCommand.observed=observed;sourceCommand.body=player.body;sourceCommand.actorId=player.id;
        sourceCommand.inventory=player.inventory;sourceCommand.requestedAt=GetTickCount();sourceCommand.distance=candidates[index].distance;sourceCommand.reason=reason;}
    ReleaseSRWLockExclusive(&lock);return reason;
}
bool PickupNativeOpen(){Execution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&lock);
    const bool okay=state.armed&&!state.failed&&PlayerCurrent();if(okay){state.open=true;state.reason="ready";}ReleaseSRWLockExclusive(&lock);return okay;}
PickupNativeSnapshot PickupNativeRead(){AcquireSRWLockShared(&lock);auto copy=state;ReleaseSRWLockShared(&lock);return copy;}
bool PickupNativeObserve(const entity_path::Path& path,uint32_t key,uint32_t& initial){
    initial=0;Execution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&lock);
    const auto index=pickup_catalog::Index(path);Observation o;const bool okay=state.armed&&!state.failed&&PlayerCurrent()&&
        index>=0&&Managed(unsigned(index))&&Observe(unsigned(index),&o)&&o.key==key;
    if(okay)initial=observations[index].initial;ReleaseSRWLockExclusive(&lock);return okay;
}
bool PickupNativeCheck(const pickup_wire::Packet& p,bool remote,uint64_t id,uint32_t& initial){
    initial=0;Execution execution;if(!execution.section)return false;AcquireSRWLockShared(&lock);
    const int index=pickup_catalog::Index(p.path);bool okay=state.armed&&state.open&&!state.failed&&PlayerCurrent()&&index>=0&&
        Managed(unsigned(index))&&p.load==load;
    uintptr_t body=player.body;
    if(okay&&remote){const auto admitted=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext context;full_player_input::Frame presented;
        okay=id==peerId&&p.source==peerEpoch&&p.target==localEpoch&&admitted.active&&admitted.bound&&admitted.baseline&&
            admitted.verified&&!admitted.inputRevoked&&!admitted.restartRequired&&!admitted.pairedHeld&&admitted.peerId==id&&admitted.epoch==peerEpoch.session&&
            admitted.generation==localEpoch.generation&&FullPlayerCopyContext(context)&&context.generation==localEpoch.generation&&
            context.local==player.body&&FullPlayerCopyPresentedInput(context.body,presented);body=context.body;
    }else if(okay)okay=p.source==localEpoch&&p.target==peerEpoch;
    if(okay){const auto& o=observations[index];okay=o.known&&o.key==p.itemKey&&Reach(body,o);if(okay)initial=o.initial;}
    ReleaseSRWLockShared(&lock);return okay;
}
bool PickupNativeAuthorize(uint64_t transaction,bool allowed){AcquireSRWLockExclusive(&lock);
    const bool matching=state.armed&&!state.failed&&state.request.transaction==transaction;
    const bool decided=pending.authorized||pending.denied;
    // An answer to a request that already expired (no answer by its deadline)
    // is late, not contradictory: its zero result stands, no grant ran, and
    // that result releases the host's reservation.
    const bool late=matching&&pending.expired&&state.result&&!state.nativeExecuted;
    const bool okay=late||(matching&&((decided&&pending.authorized==allowed)||
        (!decided&&state.pending&&!pending.executing)));
    if(okay&&!late&&!decided){pending.authorized=allowed;pending.denied=!allowed;}ReleaseSRWLockExclusive(&lock);return okay;}
bool PickupNativeAcknowledge(uint64_t transaction){AcquireSRWLockExclusive(&lock);
    const bool okay=state.result&&state.request.transaction==transaction&&!References();
    if(okay){if(sourceCommand.transaction==transaction){sourceCommand.acknowledged=true;sourceCommand.reason="native_result_recorded";}
        state.result=state.nativeExecuted=false;state.request={};state.completedMs=state.inventoryBefore=state.inventoryAfter=0;pending={};state.reason="ready";}ReleaseSRWLockExclusive(&lock);return okay;}
void PickupNativeClear(){Execution execution;AcquireSRWLockExclusive(&lock);state.open=false;state.armed=false;
    sourceCommand.enabled=false;if(sourceCommand.queued){sourceCommand.queued=false;sourceCommand.reason="source_cancelled_before_dispatch";}
    state.retiring=References();state.reason=state.retiring?"retiring_native_context":"idle";
    if(!state.retiring){const bool wasInstalled=state.installed;state={};state.installed=wasInstalled;pending={};player={};load={};localEpoch={};peerEpoch={};peerId=0;}
    ReleaseSRWLockExclusive(&lock);}
void PickupNativeForget(){Execution execution;if(!execution.section||dispatching)return;AcquireSRWLockExclusive(&lock);
    if(!state.armed){   // a reference taken in another world, or refused back in this one, stays with the engine
        const bool wasInstalled=state.installed;state={};state.installed=wasInstalled;pending={};player={};load={};localEpoch={};peerEpoch={};peerId=0;sourceCommand={};}
    ReleaseSRWLockExclusive(&lock);}
bool PickupNativeRetireReady(){AcquireSRWLockShared(&lock);const bool ready=!sourceCommand.queued&&!References();ReleaseSRWLockShared(&lock);return ready;}
unsigned PickupNativeCensus(PickupNativeCensusEntry* out,unsigned capacity,unsigned* complete){
    if(!out)return 0;unsigned n=0;AcquireSRWLockShared(&lock);
    for(;n<pickup_catalog::Count()&&n<capacity;++n){const auto& o=observations[n];out[n]={o.key,o.initial,o.known};}
    if(complete)*complete=sweeps;ReleaseSRWLockShared(&lock);return n;}
bool PickupNativeCloseIdleSource(bool terminalDeath){Execution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&lock);
    uint16_t hp=1;const bool dead=terminalDeath&&Copy(player.body+0x33C,&hp,2)&&!hp;
    const bool okay=!state.pending&&!state.result&&!pending.executing&&!sourceCommand.queued&&!References()&&
        PlayerCurrent(false,!terminalDeath)&&(!terminalDeath||dead)&&
        (!state.failed||(dead&&!std::strcmp(state.reason,"pickup_collector_lifetime_changed")));
    if(okay){sourceCommand.enabled=false;state.open=state.armed=false;state.reason="source_closed";}
    ReleaseSRWLockExclusive(&lock);return okay;}
void PickupNativePhase(uintptr_t image,void* manager,unsigned mode){
    if(!installed||image!=base||mode==1||mode==2||reinterpret_cast<uintptr_t>(manager)!=Word(base+0x134EF40))return;
    Execution execution;if(!execution.section)return;AcquireSRWLockExclusive(&lock);
    if(!state.armed||state.failed){ReleaseSourceReferences();Release();if(!state.armed&&!state.retiring){const bool wasInstalled=installed;state={};state.installed=wasInstalled;pending={};player={};load={};localEpoch={};peerEpoch={};peerId=0;}ReleaseSRWLockExclusive(&lock);return;}
    if(!PlayerCurrent()){Fail("pickup_collector_lifetime_changed");ReleaseSourceReferences();Release();ReleaseSRWLockExclusive(&lock);return;}
    // A level without pickups (generated manifest) observes nothing.
    for(unsigned i=0;i<4&&pickup_catalog::Count();++i){if(sourceCommand.enabled&&Managed(observeCursor)){Observation o;SourceCandidate(observeCursor,o);}else Observe(observeCursor);
        observeCursor=(observeCursor+1)%pickup_catalog::Count();if(!observeCursor)++sweeps;}
    SourcePhase(manager);if(state.failed){Release();ReleaseSRWLockExclusive(&lock);return;}
    if(!state.pending){ReleaseSRWLockExclusive(&lock);return;}
    const bool decided=pending.authorized||pending.denied;
    const bool expired=static_cast<int32_t>(GetTickCount()-pending.deadline)>=0;
    if(!decided&&!expired){ReleaseSRWLockExclusive(&lock);return;}
    // Click -> host permit -> this phase is a round trip: 250 ms at 20+ fps on
    // both ends, two of our frames and one of the host's below, plus the
    // measured link with one retransmission (net/frame_window.h RoundTrip).
    if(!decided||pending.denied||GetTickCount()-state.request.sourceMs>
           frame_window::RoundTrip(250,frame_window::LocalFrameMs(),frame_window::PeerFrameMs(),frame_window::NetRttMs())||
       !PlayerCurrent(true)||!Reach(player.body,pending.observed)){
        // No native grant was dispatched. An old permit, changed reach, or no
        // answer at all by the deadline (the host stalled or the link is down:
        // lateness alone never ends the session, the click can be retried) is
        // a zero outcome, so the host releases the reservation for a fresh click.
        const char* why=decided?"native_request_refused_retryable":"native_permit_timeout_retryable";
        pending.expired=!decided;
        state.request.kind=pickup_wire::Kind::Result;state.request.granted=0;state.request.remaining=state.request.requested;
        state.nativeExecuted=false;state.completedMs=GetTickCount();state.inventoryBefore=state.inventoryAfter=0;
        if(sourceCommand.transaction==state.request.transaction){sourceCommand.completedAt=state.completedMs;sourceCommand.reason=why;}
        state.pending=false;state.result=true;state.reason=why;Release();ReleaseSRWLockExclusive(&lock);return;
    }
    const int index=pickup_catalog::Index(state.request.path);Observation now;
    if(index<0||!PlayerCurrent(true)||!Observe(unsigned(index),&now)||now.add!=pending.observed.add||now.addAllocation!=pending.handle||
       now.item!=pending.observed.item||now.payload!=pending.observed.payload||now.initial!=state.request.requested||
       !Reach(player.body,now)){Fail("pickup_native_context_changed");Release();ReleaseSRWLockExclusive(&lock);return;}
    uint32_t before=0,after=0;const auto item=now.item;const auto requested=state.request.requested;
    if(!Amount(player.inventory,item,before)){Fail("pickup_inventory_unreadable");Release();ReleaseSRWLockExclusive(&lock);return;}
    const uint32_t expected=inventorySpace(reinterpret_cast<void*>(player.inventory),item,1)?
        (std::min)(requested,Word(item+0x1C)-before):0;
    pending.executing=true;const bool denied=pending.denied;
    const auto add=now.add;ReleaseSRWLockExclusive(&lock);
    // Reset/clear are fenced by the same CATHODE section. Never hold our SRW
    // lock across arbitrary authored callbacks or native inventory listeners.
    if(!denied){dispatching=true;dispatchedEntity=add;originalAdd(reinterpret_cast<void*>(add+0x14),&pending.handle,&pending.trigger);dispatching=false;dispatchedEntity=0;}
    const bool readback=Amount(player.inventory,item,after)&&PlayerCurrent();
    int16_t nativeRemaining=0;const bool partialReadback=expected==requested||
        (Copy(now.payload+4,&nativeRemaining,2)&&nativeRemaining>=0&&uint32_t(nativeRemaining)==requested-expected&&Word(now.payload)==item);
    AcquireSRWLockExclusive(&lock);pending.executing=false;
    if(!readback||!partialReadback||after<before||after-before!=expected){Fail("pickup_native_grant_readback_mismatch");Release();ReleaseSRWLockExclusive(&lock);return;}
    state.request.kind=pickup_wire::Kind::Result;state.request.granted=after-before;state.request.remaining=requested-state.request.granted;
    state.nativeExecuted=true;state.completedMs=GetTickCount();state.inventoryBefore=before;state.inventoryAfter=after;
    if(sourceCommand.transaction==state.request.transaction){sourceCommand.executed=true;sourceCommand.completedAt=state.completedMs;
        sourceCommand.before=before;sourceCommand.after=after;sourceCommand.granted=after-before;sourceCommand.reason="awaiting_recorded_equipment_receipt";}
    state.granted+=state.request.granted;state.pending=false;state.result=true;state.reason=state.request.granted?"native_grant_readback":"native_zero_grant_retryable";
    AIMP_INFO("pickup native result: transaction=%llu item=%08X requested=%u granted=%u remaining=%u generation=%u body=%08X id=%u add=%08X inventory=%08X phase=52CE20 thread=%lu",
        state.request.transaction,state.request.itemKey,requested,state.request.granted,state.request.remaining,state.generation,player.body,player.id,add,player.inventory,GetCurrentThreadId());
    Release();ReleaseSRWLockExclusive(&lock);
}
std::string PickupNativeSourceJson(){
    AcquireSRWLockShared(&lock);const auto now=GetTickCount();const auto& s=sourceCommand;
    auto path=[](std::ostringstream& out,const entity_path::Path& value){out<<'"'<<std::hex<<std::uppercase<<std::setfill('0');
        for(unsigned i=0;i<value.count;++i){if(i)out<<'/';out<<std::setw(8)<<value.ids[i];}out<<std::dec<<'"';};
    std::ostringstream out;out<<std::boolalpha<<"{\"enabled\":"<<s.enabled<<",\"generation\":"<<s.generation<<",\"sourceStartMs\":"<<s.start
        <<",\"attempted\":"<<s.attempted<<",\"queued\":"<<s.queued<<",\"dispatched\":"<<s.dispatched<<",\"nativeExecuted\":"<<s.executed
        <<",\"acknowledged\":"<<s.acknowledged<<",\"failed\":"<<s.failed<<",\"referencesIdle\":"<<(!References()&&!s.queued)
        <<",\"reason\":\""<<s.reason<<"\",\"requestMs\":"<<s.requestedAt<<",\"dispatchMs\":"<<s.dispatchedAt<<",\"completedMs\":"<<s.completedAt
        <<",\"transaction\":"<<s.transaction<<",\"path\":";path(out,s.attempted?pickup_catalog::Entries()[s.index].path:entity_path::Path{});
    out<<",\"itemKey\":"<<s.observed.key<<",\"requested\":"<<s.observed.initial<<",\"granted\":"<<s.granted
        <<",\"before\":"<<s.before<<",\"after\":"<<s.after<<",\"distance\":"<<s.distance<<",\"body\":"<<s.body
        <<",\"actorId\":"<<s.actorId<<",\"inventory\":"<<s.inventory<<",\"addAllocation\":"<<s.observed.addAllocation
        <<",\"addEntity\":"<<s.observed.add<<",\"candidates\":[";
    bool first=true;for(unsigned i=0;i<pickup_catalog::Count();++i){const auto& c=candidates[i];if(!c.valid)continue;
        if(!first)out<<',';first=false;const auto& o=observations[i];const bool fresh=s.enabled&&state.armed&&!state.failed&&now-c.at<=250;
        out<<"{\"index\":"<<i<<",\"path\":";path(out,pickup_catalog::Entries()[i].path);
        out<<",\"observedMs\":"<<c.at<<",\"fresh\":"<<fresh<<",\"bindingValid\":"<<fresh<<",\"reachable\":"<<c.reachable
           <<",\"capacityAvailable\":"<<c.space<<",\"inventoryCount\":"<<c.count<<",\"capacity\":"<<c.capacity
           <<",\"itemKey\":"<<o.key<<",\"quantity\":"<<c.quantity<<",\"distance\":"<<c.distance<<'}';}
    out<<"]}";ReleaseSRWLockShared(&lock);return out.str();
}
}
