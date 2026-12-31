// Native private hiding graph construction and exact retirement receipts.
#include "game/private_hiding_graph.h"
#include "game/character_spawn.h"
#include "game/full_player_equipment.h"
#include "game/npc_position_native.h"
#include "game/full_player_retirement.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <array>
#include <atomic>

namespace aimp::private_hiding_graph { namespace {
// Receiver graph, hiding-kill graph and the copy's Character identity (full_player_identity.cpp).
constexpr unsigned MaxGraphs=6,MaxNodes=2048; // identity, hiding receiver, hiding kill, copy torch light, traversal
constexpr uint32_t RetireMs=5000;
// A dead copy owner keeps one strong reference to a command of its graph (its
// command request on a body whose request manager never runs again): twin
// alien_hide_kill, node 265/1093 the victim's kill
// command CFA0720C refs=2 until hiding_graph_native_retirement_timeout. Its own
// destroy releases it; the final releases then wait for that (Graph::ownerWait).
constexpr uint32_t DeadOwnerRetireMs=90000;
// After the dead owner's destroy, a child still referenced by another native
// holder (twin alien_hide_kill: the victim's kill
// command CFA0720C kept refs=2 after the copy was destroyed) is handed over: the
// node is already shut down and unregistered, so dropping our own pin is an
// ordinary reference release; its last holder frees it natively later.
constexpr uint32_t OwnerGoneGraceMs=3000;
uintptr_t image=0;bool installed=false,attempted=false;
using Assign=void*(__thiscall*)(void*,const void*);
using Release=void(__thiscall*)(void*,uintptr_t*);
using Remove=void(__thiscall*)(void*,unsigned);
using BoxRemove=bool(__thiscall*)(void*);
using Typed=bool(__thiscall*)(void*,uintptr_t*,uintptr_t*);
Release originalBaseRelease=nullptr;BoxRemove originalBoxRemove=nullptr;
// Exact native operation boundary, assigned once by Install. The offline
// fixture supplies doubles here; no transport or alternate cleanup path exists.
Assign nativeAssign=nullptr;Release nativeShutdown=nullptr;Remove nativeRemove=nullptr;Typed nativeDisable=nullptr;
bool Copy(uintptr_t p,void* out,size_t n){if(!p)return false;__try{std::memcpy(out,reinterpret_cast<void*>(p),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Get(uintptr_t p,uint32_t* out){return p&&p<=0xfffffffbULL&&Copy(p,out,4);}
uint32_t U(uintptr_t p){uint32_t v=0;Get(p,&v);return v;}
struct Execution {CRITICAL_SECTION* section=nullptr;Execution(){if(!image)return;const auto manager=U(image+0x134EF40);if(!manager)return;
    auto* c=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(c);
    if(U(image+0x134EF40)!=manager){LeaveCriticalSection(c);return;}section=c;}~Execution(){if(section)LeaveCriticalSection(section);}};
struct Owner {uintptr_t world=0,profile=0,link=0,localProfile=0,localLink=0;uint32_t leaf=0,parent=0,localLeaf=0,localParent=0;
    uintptr_t body=0,local=0;uint32_t id=0,localId=0;};
struct Node {
    uintptr_t allocation=0,entity=0,control=0,vtable=0,parent=0,strong=0;
    uint32_t id=0,baseReturns=0,allocatorReturns=0;
    bool baseInFlight=false,freeInFlight=false,freed=false,disableIssued=false,boxReturned=false,handedOver=false;
    uintptr_t volumeArray=0,volume=0;uint32_t volumeId=0,pair[2]{};
    unsigned boxSlot=0;
};
struct Graph {Lease* lease=nullptr;Owner owner;std::array<Node,MaxNodes> nodes;unsigned count=0;
    uint32_t began=0;bool closure=false,shutdownInFlight=false,shutdownReturned=false,managerRemoved=false,releasing=false;
    bool ownerWait=false,ownerGone=false; // final releases wait for a dead copy owner's destroy / it happened
    uint32_t ownerGoneAt=0,handedOver=0,removedAt=0;
};
std::array<Graph,MaxGraphs> graphs;
thread_local Node* freeing=nullptr;
thread_local Graph* shuttingDown=nullptr;
// A deferred collision command may run on a different native executor. Never
// acquire CATHODE from that callback, nor keep an adapter lock across its
// original. Publish immutable slot pins before shutdown and a release/acquire
// receipt afterwards. Entries are reused only after the previous graph's full
// retirement, with no original command in flight.
enum BoxState : unsigned { BoxEmpty,BoxPending,BoxInFlight,BoxReturned,BoxFailed };
struct BoxObservation { std::atomic<unsigned> state{BoxEmpty};
    uintptr_t manager=0,pool=0,array=0,volume=0;uint32_t generation=0,id=0,pair[2]{};
};
std::array<BoxObservation,MaxGraphs*MaxNodes> boxObservations;
SRWLOCK observationLock=SRWLOCK_INIT;
struct ObservationLock {bool exclusive;explicit ObservationLock(bool write):exclusive(write){
    if(exclusive)AcquireSRWLockExclusive(&observationLock);else AcquireSRWLockShared(&observationLock);}
    ~ObservationLock(){if(exclusive)ReleaseSRWLockExclusive(&observationLock);else ReleaseSRWLockShared(&observationLock);}};
bool ObserveBoxCurrent(const BoxObservation& b){return b.generation==CharacterSpawnGeneration()&&
    U(image+0x134EF40)==b.manager&&U(image+0x134EF3C)==b.pool&&U(image+0x1308838)==b.array&&
    b.volume==b.array+uintptr_t(b.id)*0x30&&U(b.volume+12)==b.pair[0]&&U(b.volume+16)==b.pair[1];}
void Fail(Graph& g,const char* why){g.lease->failed=true;g.lease->reason=why;}
Graph* Find(const Lease& s){for(auto& g:graphs)if(g.lease==&s)return &g;return nullptr;}
bool Globals(const Lease& s){return image&&s.generation==CharacterSpawnGeneration()&&s.manager&&s.pool&&
    U(image+0x134EF40)==s.manager&&U(image+0x134EF3C)==s.pool;}
bool OwnerCurrent(const Graph& g){const auto& s=*g.lease;const auto& p=g.owner;
    uint32_t leaf=0,parent=0,localLeaf=0,localParent=0;
    if(!Globals(s)||!s.ownerBody||!s.ownerLocal||s.ownerBody!=p.body||s.ownerId!=p.id||s.ownerLocal!=p.local||s.ownerLocalId!=p.localId||
       !p.world||!p.profile||!p.link||!p.localProfile||!p.localLink||U(image+0x12F0C88)!=p.world||
       npc_position_native::NativePlayer(image,Get)!=s.ownerLocal||U(s.ownerLocal)!=image+0xEF5D80||U(s.ownerLocal+0x50)!=s.ownerLocalId||
       U(s.ownerLocal+0x64)!=p.localProfile||U(s.ownerLocal+0x7C8)!=p.localLink||
       !Get(s.ownerLocal+0x54,&localLeaf)||!Get(s.ownerLocal+0x58,&localParent)||localLeaf!=p.localLeaf||localParent!=p.localParent||
       U(s.ownerBody)!=image+0xEF5D80||U(s.ownerBody+0x50)!=s.ownerId||U(s.ownerBody+0x64)!=p.profile||
       U(s.ownerBody+0x7C8)!=p.link||!Get(s.ownerBody+0x54,&leaf)||!Get(s.ownerBody+0x58,&parent)||leaf!=p.leaf||parent!=p.parent)return false;
    if(s.ownerBody==s.ownerLocal)return true;
    FullPlayerNativeContext c;return FullPlayerCopyContext(c,false)&&c.base==image&&c.body==s.ownerBody&&c.id==s.ownerId&&
        c.local==s.ownerLocal&&c.localId==s.ownerLocalId&&c.generation==s.generation;
}
// The owner is a dead remote copy (never the local player). Only while it exists.
bool OwnerDead(const Graph& g){const auto& s=*g.lease;return !g.ownerGone&&s.ownerBody&&s.ownerBody!=s.ownerLocal&&
    U(s.ownerBody)==image+0xEF5D80&&U(s.ownerBody+0x50)==s.ownerId&&!(U(s.ownerBody+0x33C)&0xFFFF);}
// The copy retirement's own receipt proves this owner's body destructor returned.
bool OwnerDestroyed(const Graph& g){const auto& s=*g.lease;const auto r=FullPlayerRetirementRead();
    return !r.failed&&r.receipt.owner.body==s.ownerBody&&r.receipt.owner.id==s.ownerId&&r.receipt.owner.generation==s.generation&&
        r.receipt.owner.local==s.ownerLocal&&r.receipt.bodyDestroyed&&r.receipt.executorDestroyed&&r.receipt.serviceDestroyed;}
// After the owner's own destroy only the world and the local player can be checked.
bool LocalCurrent(const Graph& g){const auto& s=*g.lease;const auto& p=g.owner;uint32_t localLeaf=0,localParent=0;
    return Globals(s)&&s.ownerLocal&&U(image+0x12F0C88)==p.world&&npc_position_native::NativePlayer(image,Get)==s.ownerLocal&&
        U(s.ownerLocal)==image+0xEF5D80&&U(s.ownerLocal+0x50)==s.ownerLocalId&&U(s.ownerLocal+0x64)==p.localProfile&&
        U(s.ownerLocal+0x7C8)==p.localLink&&Get(s.ownerLocal+0x54,&localLeaf)&&Get(s.ownerLocal+0x58,&localParent)&&
        localLeaf==p.localLeaf&&localParent==p.localParent;}
bool OwnerCurrent(const Graph& g);
bool OwnerOrDestroyed(Graph& g){if(!g.ownerGone&&g.ownerWait&&OwnerDestroyed(g)){g.ownerGone=true;g.ownerGoneAt=GetTickCount();}
    return g.ownerGone?LocalCurrent(g):OwnerCurrent(g);}
bool Storage(const Node& n,bool released){uint32_t id=0,refs=0,parent=0;
    if(n.freed||!n.strong||n.strong!=n.allocation||U(n.allocation)!=n.control||U(n.allocation+12)!=n.entity||
       U(n.entity)!=n.vtable||!Get(n.allocation+4,&refs)||!refs||!Get(n.entity+12,&id)||!Get(n.entity+8,&parent))return false;
    uint32_t invalid=0;if(!Get(image+0x134E250,&invalid))return false;
    return released?(n.baseReturns==1&&id==invalid&&!parent):(id==n.id&&id!=invalid&&parent==n.parent);
}
bool VolumeCurrent(const Node& n){return n.volume&&U(image+0x1308838)==n.volumeArray&&
    n.volume==n.volumeArray+uintptr_t(n.volumeId)*0x30&&U(n.volume+12)==n.pair[0]&&U(n.volume+16)==n.pair[1];}
bool ManagerIndex(const Graph& g,unsigned& result,bool absent=false){const auto& s=*g.lease;
    uint32_t array=0,count=0,data=0;
    if(!Get(s.manager+0x28,&array)||!array||!Get(array+8,&count)||!Get(array+12,&data)||count>65536||(count&&!data))return false;unsigned matches=0;
    for(unsigned i=0;i<count;++i){uint32_t value=0;if(!Get(data+uintptr_t(i)*4,&value))return false;
        if(value==s.temporary){result=i;++matches;}}
    return absent?matches==0:matches==1;
}
bool AddNode(Graph& g,uintptr_t allocation,uintptr_t expectedParent){
    if(!allocation||g.count==MaxNodes)return false;
    for(unsigned i=0;i<g.count;++i)if(g.nodes[i].allocation==allocation)return false; // Shared/cyclic child closure is not this contract.
    const auto entity=U(allocation+12),vt=U(entity),id=U(entity+12),parent=U(entity+8),control=U(allocation);
    uint32_t invalid=0;if(!entity||!vt||!id||!control||!U(allocation+4)||!Get(image+0x134E250,&invalid)||id==invalid||parent!=expectedParent)return false;
    auto& n=g.nodes[g.count++];n={};n.allocation=allocation;n.entity=entity;n.control=control;n.vtable=vt;n.parent=parent;n.id=id;
    nativeAssign(&n.strong,&allocation);
    if(!Storage(n,false))return false;
    if(vt==image+0xE39150){if(U(entity+0x18)!=image+0xE38D90)return false;
        n.volumeArray=U(image+0x1308838);n.volumeId=U(entity+0x28);
        if(!n.volumeArray||n.volumeId>65535)return false;n.volume=n.volumeArray+uintptr_t(n.volumeId)*0x30;
        n.pair[0]=U(n.volume+12);n.pair[1]=U(n.volume+16);
        if(!n.pair[0]||!n.pair[1]||(U(n.volume)&0x01000000u)||!VolumeCurrent(n))return false;
        n.boxSlot=unsigned(&g-graphs.data())*MaxNodes+g.count;
        ObservationLock lock(true);
        auto& observation=boxObservations[n.boxSlot-1];
        if(observation.state.load(std::memory_order_acquire)!=BoxEmpty)return false;
        observation.manager=g.lease->manager;observation.pool=g.lease->pool;observation.generation=g.lease->generation;
        observation.array=n.volumeArray;observation.volume=n.volume;observation.id=n.volumeId;
        observation.pair[0]=n.pair[0];observation.pair[1]=n.pair[1];
        observation.state.store(BoxPending,std::memory_order_release);
    }
    return true;
}
bool Closure(Graph& g){auto& s=*g.lease;
    if(!Current(s,image,s.generation,Get)||!AddNode(g,s.temporary,0)||!AddNode(g,s.composite,s.temporary))return false;
    // Breadth-first walk of the exact arrays traversed by native564FB0. Each
    // native entity gets an independent strong pin before any shutdown call.
    for(unsigned i=1;i<g.count;++i){const auto& n=g.nodes[i];if(n.vtable!=image+0xFE1D2C)continue;
        uint32_t container=0,count=0,data=0;if(!Get(n.entity+0x2C,&container))return false;if(!container)continue;
        if(!Get(container+8,&count)||!Get(container+12,&data)||count>MaxNodes||(count&&!data))return false;
        for(unsigned j=0;j<count;++j){uint32_t child=0;if(!Get(data+uintptr_t(j)*4,&child))return false;
            if(child&&!AddNode(g,child,n.allocation))return false;}
        uint32_t verifyContainer=0,verifyCount=0,verifyData=0;
        if(!Get(n.entity+0x2C,&verifyContainer)||!Get(container+8,&verifyCount)||!Get(container+12,&verifyData)||
           verifyContainer!=container||verifyCount!=count||verifyData!=data)return false;
    }
    for(unsigned i=0;i<g.count;++i)if(!Storage(g.nodes[i],false))return false;
    unsigned at=0;return OwnerCurrent(g)&&ManagerIndex(g,at);
}
void __fastcall BaseRelease(void* object,void*,uintptr_t* handle){Graph* graph=shuttingDown;Node* node=nullptr;
    const auto entity=reinterpret_cast<uintptr_t>(object);
    // All required recursive base returns occur inside the exact scoped
    //543600 call. An unrelated native release receives no added lock.
    if(graph)for(unsigned i=0;i<graph->count;++i){auto& n=graph->nodes[i];if(!n.freed&&n.entity==entity){node=&n;break;}}
    if(graph&&!node){auto parent=U(entity+8);for(unsigned depth=0;parent&&depth<entity_path::Path::Capacity;++depth){
        bool owned=false;for(unsigned i=0;i<graph->count;++i)if(graph->nodes[i].allocation==parent){owned=true;break;}
        if(owned){Fail(*graph,"hiding_unenumerated_child_release");break;}parent=U(U(parent+12)+8);}}
    bool exact=false;if(node){exact=graph->shutdownInFlight&&!graph->lease->failed&&OwnerCurrent(*graph)&&
        !node->baseInFlight&&!node->baseReturns&&handle&&U(reinterpret_cast<uintptr_t>(handle))==node->allocation&&Storage(*node,false);
        if(exact)node->baseInFlight=true;else Fail(*graph,"hiding_child_release_entry_changed");}
    originalBaseRelease(object,handle); // Native unregister/parent release exactly once.
    if(exact){node->baseInFlight=false;node->baseReturns=1;
        if(!OwnerCurrent(*graph)||!Storage(*node,true))Fail(*graph,"hiding_child_release_return_changed");}
}
bool __fastcall RemoveBox(void* object,void*){BoxObservation* observation=nullptr;
    const auto command=reinterpret_cast<uintptr_t>(object),volume=U(command+4);
    bool exact=false;{ObservationLock lock(false);for(auto& b:boxObservations){auto state=b.state.load(std::memory_order_acquire);
        if((state!=BoxPending&&state!=BoxInFlight)||b.volume!=volume)continue;
        observation=&b;unsigned pending=BoxPending;
        exact=b.state.compare_exchange_strong(pending,BoxInFlight,std::memory_order_acq_rel)&&
            U(command)==image+0xEF9018&&ObserveBoxCurrent(b);
        if(!exact)b.state.store(BoxFailed,std::memory_order_release);break;}}
    const bool result=originalBoxRemove(object); // Immediate and deferred native command share this method.
    if(exact){auto& b=*observation;uint32_t flags=0,collision=0,backend=0,first=0,second=0;
        const bool proof=result&&b.state.load(std::memory_order_acquire)==BoxInFlight&&
        b.generation==CharacterSpawnGeneration()&&U(image+0x134EF40)==b.manager&&U(image+0x134EF3C)==b.pool&&U(image+0x1308838)==b.array&&
        Get(volume,&flags)&&Get(volume+0x20,&collision)&&Get(volume+0x28,&backend)&&Get(volume+12,&first)&&Get(volume+16,&second)&&
        (flags&0x01000000u)&&!collision&&!backend&&!first&&!second;
        b.state.store(proof?BoxReturned:BoxFailed,std::memory_order_release);}
    return result;
}
}

bool Install(uintptr_t base){if(attempted)return installed&&base==image;attempted=true;if(!base)return false;image=base;
    const uint8_t release[]={0x55,0x8B,0xEC,0x56,0x57,0x8B,0x7D,0x08};
    const uint8_t box[]={0x51,0x53,0x56,0x57,0x8B,0xF9};uint8_t bytes[8]{};
    if(!Copy(image+0x4C2D90,bytes,sizeof(release))||memcmp(bytes,release,sizeof(release))||
       !Copy(image+0x3EEE00,bytes,sizeof(box))||memcmp(bytes,box,sizeof(box)))return false;
    nativeAssign=reinterpret_cast<Assign>(image+0x673C0);nativeShutdown=reinterpret_cast<Release>(image+0x543600);
    nativeRemove=reinterpret_cast<Remove>(image+0x524E00);nativeDisable=reinterpret_cast<Typed>(image+0x15FFB0);
    installed=HookFunction(reinterpret_cast<void*>(image+0x4C2D90),reinterpret_cast<void*>(&BaseRelease),reinterpret_cast<void**>(&originalBaseRelease))&&
        HookFunction(reinterpret_cast<void*>(image+0x3EEE00),reinterpret_cast<void*>(&RemoveBox),reinterpret_cast<void**>(&originalBoxRemove));
    return installed;
}
bool AdmitOwner(Lease& s){Execution execution;if(!execution.section||!installed||!Globals(s)||!s.ownerBody||!s.ownerId)return false;
    auto* found=Find(s);if(found)return !s.failed&&OwnerCurrent(*found);
    // A retired module still exposes its receipt until that same module rearms.
    // Another graph must not steal its slot or the deferred-volume journal.
    Graph* available=nullptr;for(auto& g:graphs)if(!g.lease){available=&g;break;}if(!available)return false;
    s.ownerLocal=npc_position_native::NativePlayer(image,Get);s.ownerLocalId=U(s.ownerLocal+0x50);
    uint32_t leaf=0,parent=0,localLeaf=0,localParent=0;
    if(!Get(s.ownerBody+0x54,&leaf)||!Get(s.ownerBody+0x58,&parent)||
       !Get(s.ownerLocal+0x54,&localLeaf)||!Get(s.ownerLocal+0x58,&localParent))return false;
    *available={};available->lease=&s;available->owner={U(image+0x12F0C88),U(s.ownerBody+0x64),U(s.ownerBody+0x7C8),
        U(s.ownerLocal+0x64),U(s.ownerLocal+0x7C8),leaf,parent,localLeaf,localParent,
        s.ownerBody,s.ownerLocal,s.ownerId,s.ownerLocalId};
    if(!OwnerCurrent(*available)){Fail(*available,"hiding_graph_participant_unproven");return false;}return true;
}
bool RearmIfRetired(Lease& s){Execution execution;auto* g=Find(s);
    // Same world: the receipt's native globals must still be the current ones. A lease that
    // completed its retirement in an earlier world (a carried level transition retires every
    // private graph before the switch) cannot be re-checked against globals that no longer
    // exist; its completed receipt (manager removal, every node freed once) is the proof.
    const bool earlierWorld=image&&s.generation&&s.generation!=CharacterSpawnGeneration();
    if(!execution.section||!s.retired||s.failed||!g||!g->managerRemoved||(!earlierWorld&&!Globals(s)))return false;
    for(unsigned i=0;i<g->count;++i)if(!g->nodes[i].handedOver&&(!g->nodes[i].freed||g->nodes[i].allocatorReturns!=1))return false;
    {ObservationLock lock(true);for(unsigned i=0;i<g->count;++i)if(g->nodes[i].boxSlot)
        boxObservations[g->nodes[i].boxSlot-1].state.store(BoxEmpty,std::memory_order_release);}
    // The caller supplies the new participant only after this exact completed
    // graph receipt. No native object/catalog state is reset here.
    *g={};s={};return true;
}
namespace {struct AbandonedRow {uintptr_t temporary=0;uint32_t generation=0;};std::array<AbandonedRow,64> abandoned{};unsigned abandonedNext=0;}
void NoteAbandoned(uintptr_t temporary){Execution execution;if(!execution.section||!temporary)return;
    abandoned[abandonedNext++%abandoned.size()]={temporary,CharacterSpawnGeneration()};}
unsigned AbandonedTemporaries(uint32_t* out,unsigned capacity){Execution execution;unsigned n=0;if(!execution.section)return 0;
    for(const auto& row:abandoned)if(row.temporary&&row.generation==CharacterSpawnGeneration()&&n<capacity)out[n++]=uint32_t(row.temporary);
    return n;}
bool Abandon(Lease& s,const char* owner){Execution execution;if(!execution.section||shuttingDown||freeing)return false;
    auto* g=Find(s);if(g&&(g->shutdownInFlight||g->releasing))return false;
    if(s.attempted&&!s.retired)AIMP_WARN("private graph of the %s is abandoned: %u nodes stay allocated (%s, generation %u)",owner,g?g->count:0,s.reason?s.reason:"",s.generation);
    if(g){   // a deferred Box removal of ours that still comes finds no observation and runs as the engine's own
        ObservationLock lock(true);for(unsigned i=0;i<g->count;++i)if(g->nodes[i].boxSlot)
            boxObservations[g->nodes[i].boxSlot-1].state.store(BoxEmpty,std::memory_order_release);
        *g={};}
    if(s.temporary&&s.generation==CharacterSpawnGeneration())NoteAbandoned(s.temporary);   // still in this world, and no friend's image may carry it
    s={};return true;
}
bool RetainedEntity(const Lease& s,uintptr_t entity){Execution execution;if(!execution.section||!entity)return false;const auto* g=Find(s);
    if(!g)return false;
    if(g->closure){for(unsigned i=0;i<g->count;++i){const auto& n=g->nodes[i];
        // Classification survives revoked world/player authority. Permission
        // is decided separately by the provider, which returns victim0 then.
        if(n.entity==entity&&!n.freed&&((n.freeInFlight||n.baseInFlight)?
            (U(n.allocation)==n.control&&U(n.allocation+12)==n.entity):Storage(n,n.baseReturns==1)))return true;}return false;}
    // Creation callbacks precede descendant enumeration. Native parent links
    // still exist here, and the original strong temporary is retained.
    const auto root=U(s.temporary+12);if(!root||U(root)!=image+0xFC8024||U(root+12)!=s.temporaryId)return false;
    for(unsigned depth=0;entity&&depth<entity_path::Path::Capacity;++depth){if(entity==root)return true;entity=U(U(entity+8)+12);}return false;
}
bool AnyRetained(uintptr_t entity){
    bool any=false;for(const auto& g:graphs)any=any||g.lease;if(!any||!entity)return false;     // every camera of a level load asks
    Execution execution;if(!execution.section)return false;
    for(const auto& g:graphs)if(g.lease&&RetainedEntity(*g.lease,entity))return true;
    return false;
}
bool PrepareRetirement(Lease& s,uintptr_t base,uint32_t generation){Execution execution;auto* g=Find(s);
    if(!s.attempted)return true;if(!execution.section||base!=image||generation!=s.generation||!g||s.failed||!OwnerCurrent(*g))return false;
    if(g->closure)return s.closing&&!s.retired;
    if(!s.spawned){Fail(*g,"hiding_unspawned_temporary_retirement_unproven");return false;}
    if(!Closure(*g)){Fail(*g,"hiding_complete_descendant_closure_unproven");return false;}
    g->closure=true;g->began=GetTickCount();s.closing=true;s.reason="hiding_native_graph_shutdown_pending";return true;
}
Retirement Retire(Lease& s,uintptr_t base,uint32_t generation){Execution execution;if(!s.attempted)return Retirement::Ready;
    auto* g=Find(s);if(!execution.section||base!=image||generation!=s.generation||!g)return Retirement::Refused;
    if(s.retired)return s.failed?Retirement::Refused:Retirement::Ready;
    if(s.failed)return Retirement::Refused;
    if(!g->closure||!s.closing||!OwnerOrDestroyed(*g)){Fail(*g,"hiding_graph_retirement_identity_changed");return Retirement::Refused;}
    if(g->shutdownInFlight||g->releasing)return Retirement::Pending;
    if(uint32_t(GetTickCount()-g->began)>(g->ownerWait?DeadOwnerRetireMs:RetireMs)){Fail(*g,"hiding_graph_native_retirement_timeout");return Retirement::Refused;}
    if(!g->shutdownReturned){
        bool disabled=true;for(unsigned i=0;i<g->count;++i){auto& n=g->nodes[i];if(!Storage(n,false)){Fail(*g,"hiding_child_changed_before_shutdown");return Retirement::Refused;}
            if(!n.volume)continue;if(!VolumeCurrent(n)){Fail(*g,"hiding_box_changed_before_shutdown");return Retirement::Refused;}
            if(!(U(n.volume)&0x10000000u)){if(!n.disableIssued){n.disableIssued=true;uintptr_t trigger=0;
                    nativeDisable(reinterpret_cast<void*>(n.entity+0x18),&n.strong,&trigger);
                    if(trigger){Fail(*g,"hiding_box_disable_retained_callback");return Retirement::Refused;}}
                disabled=bool(U(n.volume)&0x10000000u)&&disabled;}}
        if(!disabled)return Retirement::Pending;
        unsigned index=0;if(!ManagerIndex(*g,index)||U(g->nodes[0].vtable+0x28)!=image+0x543600){Fail(*g,"hiding_native_manager_entry_changed");return Retirement::Refused;}
        if(shuttingDown){Fail(*g,"hiding_graph_shutdown_reentered");return Retirement::Refused;}
        g->shutdownInFlight=true;shuttingDown=g;
        nativeShutdown(reinterpret_cast<void*>(g->nodes[0].entity),&g->nodes[0].strong);
        shuttingDown=nullptr;g->shutdownInFlight=false;
        if(s.failed||!OwnerCurrent(*g)){Fail(*g,"hiding_native_shutdown_failed");return Retirement::Refused;}
        for(unsigned i=0;i<g->count;++i)if(g->nodes[i].baseReturns!=1||!Storage(g->nodes[i],true)){
            Fail(*g,"hiding_descendant_shutdown_return_unproven");return Retirement::Refused;}
        uint32_t composite=0,otherArray=0;
        if(!Get(g->nodes[0].entity+0x24,&composite)||!Get(g->nodes[0].entity+0x28,&otherArray)||composite||otherArray){
            Fail(*g,"hiding_temporary_shutdown_storage_not_empty");return Retirement::Refused;}
        g->shutdownReturned=true;
        // Original callbacks may reorder the manager array. Resolve the same
        // retained allocation afresh, then use its native swap/pop consumer.
        if(!ManagerIndex(*g,index)){Fail(*g,"hiding_shutdown_manager_entry_changed");return Retirement::Refused;}
        nativeRemove(reinterpret_cast<void*>(s.manager+0x28),index);
        if(!ManagerIndex(*g,index,true)){Fail(*g,"hiding_manager_remove_readback_failed");return Retirement::Refused;}
        g->managerRemoved=true;g->removedAt=GetTickCount();uintptr_t zero=0;
        nativeAssign(&s.composite,&zero);nativeAssign(&s.temporary,&zero);
    }
    // Deferred collision commands must finish while every native Box remains
    // strongly pinned. Do not reread the volume after its original return;
    // the native volume pool may reuse that slot immediately afterwards.
    for(unsigned i=0;i<g->count;++i){auto& n=g->nodes[i];if(!n.volume||n.boxReturned)continue;
        const auto state=boxObservations[n.boxSlot-1].state.load(std::memory_order_acquire);
        if(state==BoxFailed||state==BoxEmpty){Fail(*g,"hiding_box_remove_original_return_unproven");return Retirement::Refused;}
        if(state!=BoxReturned)return Retirement::Pending;n.boxReturned=true;}
    for(unsigned i=g->count;i>0;--i){auto& n=g->nodes[i-1];if(n.freed||n.handedOver)continue;
        if(!Storage(n,true)){Fail(*g,"hiding_final_child_identity_changed");return Retirement::Refused;}
        // A lease whose actions end with living actors (Lease::handOverHeld, a Joe's pull-out: the Joe's and
        // the copy's command requests keep their finished command until their next one) hands such a
        // shut-down node over the same way once the grace after its removal passed.
        const bool held=g->ownerGone?uint32_t(GetTickCount()-g->ownerGoneAt)>=OwnerGoneGraceMs:
            s.handOverHeld&&g->managerRemoved&&uint32_t(GetTickCount()-g->removedAt)>=OwnerGoneGraceMs;
        if(U(n.allocation+4)!=1&&held){
            if(freeing){Fail(*g,"hiding_final_release_reentered");return Retirement::Refused;}
            const auto refs=U(n.allocation+4);
            g->releasing=n.freeInFlight=true;freeing=&n;uintptr_t zero=0;nativeAssign(&n.strong,&zero);
            freeing=nullptr;g->releasing=n.freeInFlight=false;
            if(n.strong){Fail(*g,"hiding_handover_release_failed");return Retirement::Refused;}
            if(!n.freed){n.handedOver=true;++g->handedOver;
                AIMP_INFO("private hiding graph: owner id=%u %s; node %u id=%08X vtRva=%08X (refs %u) handed over to its native holder",
                    s.ownerId,g->ownerGone?"destroyed":"lives (held command)",i-1,n.id,n.vtable-image,refs);}
            continue;}
        if(U(n.allocation+4)!=1){
            if(!g->ownerWait&&g->managerRemoved&&OwnerDead(*g)){g->ownerWait=true;
                AIMP_INFO("private hiding graph: owner id=%u is dead; its final releases wait for the copy's destroy",s.ownerId);}
            // Which retained child holds the graph (logged once per node, after 1 s).
            static uintptr_t loggedAllocation=0;
            if(loggedAllocation!=n.allocation&&uint32_t(GetTickCount()-g->began)>1000){loggedAllocation=n.allocation;
                AIMP_INFO("private hiding graph: node %u/%u id=%08X vtRva=%08X refs=%u parentNode=%08X still referenced; owner id=%u",
                    i-1,g->count,n.id,n.vtable-image,U(n.allocation+4),n.parent?U(U(n.parent+12)+12):0,s.ownerId);}
            return Retirement::Pending;}
        if(freeing){Fail(*g,"hiding_final_release_reentered");return Retirement::Refused;}
        g->releasing=n.freeInFlight=true;freeing=&n;uintptr_t zero=0;
        nativeAssign(&n.strong,&zero);
        freeing=nullptr;g->releasing=n.freeInFlight=false;
        // A zero handle is not a receipt. Never dereference storage after the
        // allocator original returned; the observer has already marked it.
        if(n.strong||!n.freed||n.allocatorReturns!=1||!OwnerOrDestroyed(*g)){Fail(*g,"hiding_child_allocator_return_unproven");return Retirement::Refused;}
    }
    s.closing=false;s.retired=true;s.reason="hiding_descendants_boxes_and_root_retired";return Retirement::Ready;
}
void AllocationReturned(uintptr_t allocation,uintptr_t caller){auto* n=freeing;
    if(n&&n->freeInFlight&&n->allocation==allocation&&caller==image+0x67404){++n->allocatorReturns;n->freed=true;}}
bool AwaitingOwnerRelease(const Lease& s){Execution execution;const auto* g=Find(s);
    return execution.section&&g&&s.closing&&!s.retired&&!s.failed&&g->managerRemoved&&g->ownerWait&&!g->shutdownInFlight&&!g->releasing;}
bool RetireReady(const Lease& s){Execution execution;if(!s.attempted)return true;
    const auto* g=Find(s);return execution.section&&g&&s.retired&&!s.failed&&!g->shutdownInFlight&&!g->releasing&&g->managerRemoved;}
Snapshot Read(const Lease& s){Execution execution;Snapshot out;out.created=s.attempted;out.closing=s.closing;out.retired=s.retired;out.failed=s.failed;
    out.generation=s.generation;out.ownerId=s.ownerId;out.reason=s.reason;const auto* g=Find(s);if(!execution.section||!g)return out;
    out.shutdownReturned=g->shutdownReturned;out.managerRemoved=g->managerRemoved;out.nodes=g->count;
    for(unsigned i=0;i<g->count;++i){const auto& n=g->nodes[i];out.baseReturns+=n.baseReturns;out.boxes+=n.volume!=0;
        out.boxReturns+=n.boxReturned;out.allocatorReturns+=n.allocatorReturns;}return out;}
}
