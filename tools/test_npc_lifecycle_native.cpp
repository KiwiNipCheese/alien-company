// Actual lifecycle adapter. Native original calls below are explicit boundary
// doubles; no game destruction, hook installation or synchronization is proved.
#include "game/npc_position_roster.h"
#include <windows.h>
DWORD LifecycleTestClock();
#define GetTickCount LifecycleTestClock
#include "game/npc_lifecycle_native.cpp"
#undef GetTickCount
#include <cassert>
#include <cstdio>
#include <algorithm>
#include <iterator>

namespace fixture {
constexpr unsigned Count=8;
unsigned char* module=nullptr;
unsigned char* bodies[Count]{};
unsigned char entities[Count][6][0x110]{},allocations[Count][6][0x20]{},children[Count][0x20]{},items[Count][4]{};
unsigned char profiles[Count][0x20]{},wrappers[Count][0x20]{},physical[Count][0x140]{},executors[Count][0x20]{};
unsigned char world[0x80]{},manager[0x120]{},pool[0x40]{},lookup[0x20]{},container[0x20]{},map[Count*8]{};
unsigned pathIndex[Count]{12,16,21,10,2,8,3,4};
uint32_t generation=7,now=1000;
bool gate[Count]{},moving[Count]{},paired[Count]{},nativeResult=true,changeIdentity=false;
bool callbackFails=false,releaseFails=false,callbackChangesWorld=false,pairRowGoes=false;
unsigned handleAcquires=0,handleReleases=0,messageReleases=0;
unsigned originals=0,queues=0,poseCloses=0,healthCloses=0,pairCloses=0,gateForgets=0;
uintptr_t P(const void* p){return reinterpret_cast<uintptr_t>(p);}
void W(void* p,unsigned at,uint32_t value){std::memcpy(static_cast<unsigned char*>(p)+at,&value,4);}
unsigned Index(uintptr_t body){for(unsigned i=0;i<Count;++i)if(P(bodies[i])==body)return i;assert(false);return 0;}
unsigned PathIndex(const aimp::entity_path::Path& path){for(unsigned i=0;i<Count;++i)
    if(aimp::npc_position_native::SamePath(path,aimp::npc_position_native::Roster()[pathIndex[i]].path))return i;assert(false);return 0;}
aimp::NpcPositionActor Actor(unsigned i){aimp::NpcPositionActor a;a.body=P(bodies[i]);a.id=20+i;a.generation=generation;
    a.entry=P(module)+0x1307A48+i*0xB0;a.physical=P(physical[i]);a.path=aimp::npc_position_native::Roster()[pathIndex[i]].path;
    a.health=a.maxHealth=6400;return a;}
aimp::npc_position::Epoch Epoch(){return {101,202,4,generation};}
bool __stdcall Despawn(void* handle,void*){
    ++originals;unsigned index=Count;
    for(unsigned i=0;i<Count;++i)if(handle&&aimp::Word(P(handle))==P(allocations[i][5]))index=i;
    if(index==Count)return nativeResult; // Foreign native call is preserved.
    assert(aimp::NpcLifecycleNativeAllowFlags(P(entities[index][5])+4,P(handle),0,2,0));
    if(changeIdentity)W(entities[index][5],12,0x1234);
    if(nativeResult){W(entities[index][5],4,0);W(entities[index][5],0xF0,5);}
    return nativeResult;
}
unsigned pinOriginals=0;
bool __fastcall DespawnPin(void*,void*,void* handle,void* trigger){
    ++pinOriginals;return aimp::ObserveDespawn(handle,trigger);
}
void* __fastcall EntityAssign(void* out,void*,const void* value){
    auto& target=*static_cast<uint32_t*>(out);const auto incoming=*static_cast<const uint32_t*>(value);
    if(incoming){assert(!target);++handleAcquires;}else if(target){++handleReleases;if(releaseFails)return out;}
    target=incoming;return out;
}
void* __fastcall TriggerAssign(void* out,void*,const void* value){
    auto& target=*static_cast<uint32_t*>(out);assert(target==0x123400&&!*static_cast<const uint32_t*>(value));
    ++messageReleases;if(!releaseFails)target=0;return out;
}
void* __fastcall Callback(void* mgr,void*,unsigned* out,const unsigned* handle,unsigned flags,unsigned bytes,const void* data){
    ++queues;assert(P(mgr)==P(manager)&&flags==0x4000000&&!bytes&&!data&&*handle&&!*out);
    if(!callbackFails)*out=0x123400;if(callbackChangesWorld)++generation;return out;
}
void Setup(){
    if(module){DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(module+0x134EF48));VirtualFree(module,0,MEM_RELEASE);}
    module=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x1400000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(module);
    for(auto& body:bodies){if(body)VirtualFree(body,0,MEM_RELEASE);body=static_cast<unsigned char*>(VirtualAlloc(nullptr,0x5000,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));assert(body);}
    std::memset(entities,0,sizeof(entities));std::memset(allocations,0,sizeof(allocations));
    generation=7;now=1000;pinOriginals=originals=queues=poseCloses=healthCloses=pairCloses=gateForgets=0;
    nativeResult=true;changeIdentity=callbackFails=releaseFails=callbackChangesWorld=false;handleAcquires=handleReleases=messageReleases=0;
    using namespace aimp;image=P(module);installed=eventHook=flagsHook=true;sourceEnabled=false;nextSerial=nextRevision=0;
    for(auto& r:sources)r={};for(auto& r:replicas)r={};for(auto& l:leftovers)l={};for(auto& s:spawns)s={};liveReplicaRows=0;pinPermit=despawnScope=0;referencesQuarantined=false;referenceScopes=0;
    originalDespawn=reinterpret_cast<aimp::Despawn>(&fixture::Despawn);
    originalPin=reinterpret_cast<aimp::DespawnPin>(&fixture::DespawnPin);
    InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(module+0x134EF48));
    W(module,0x134EF40,P(manager));W(module,0x134EF3C,P(pool));W(module,0x12F0C88,P(world));
    W(module,0x1354678,P(lookup));W(lookup,0,P(container));W(container,8,Count);W(container,12,P(map));
    W(module,0xFE1D2C+12,image+0x561EF0);
    unsigned order[Count]{};for(unsigned i=0;i<Count;++i)order[i]=i;
    std::sort(std::begin(order),std::end(order),[](unsigned a,unsigned b){return npc_position_native::Roster()[pathIndex[a]].parent<npc_position_native::Roster()[pathIndex[b]].parent;});
    for(unsigned at=0;at<Count;++at){const auto i=order[at];W(map,at*8,P(allocations[i][4]));W(map,at*8+4,npc_position_native::Roster()[pathIndex[i]].parent);}
    for(unsigned i=0;i<Count;++i){gate[i]=moving[i]=paired[i]=false;
        const auto& authored=npc_position_native::Roster()[pathIndex[i]];
        for(unsigned n=0;n<6;++n){W(entities[i][n],0,image+(n==5?0xDD08D8:0xFE1D2C));
            W(entities[i][n],8,n?P(allocations[i][n-1]):0);W(entities[i][n],12,authored.path.ids[n]);
            W(allocations[i][n],12,P(entities[i][n]));}
        W(entities[i][5],0x14,image+0xDD0540);W(entities[i][5],4,2);W(entities[i][5],0xD4,20+i);W(entities[i][5],0xF0,2);
        W(entities[i][4],0x2C,P(children[i]));W(children[i],8,1);W(children[i],12,P(items[i]));W(items[i],0,P(allocations[i][5]));
        W(module,0x1307A48+i*0xB0,P(bodies[i]));W(module,0x1307A48+i*0xB0+12,P(wrappers[i]));
        W(bodies[i],0,image+0xEF5D80);W(bodies[i],0x50,20+i);W(bodies[i],0x54,authored.leaf);W(bodies[i],0x58,authored.parent);
        W(bodies[i],0x64,P(profiles[i]));W(profiles[i],4,2);W(bodies[i],0x7C8,0x1000+i);
        W(bodies[i],0x34D8,P(executors[i]));W(executors[i],0,image+0xEEDF24);W(executors[i],12,P(bodies[i]));W(executors[i],16,20+i);
        W(wrappers[i],16,P(physical[i]));W(physical[i],0,image+0x1013974);W(bodies[i],0x33C,6400|(6400u<<16));
    }
}
void ObserveAll(){aimp::NpcPositionActor actors[Count];for(unsigned i=0;i<Count;++i)actors[i]=Actor(i);aimp::NpcLifecycleNativeObserveRoster(actors,Count,true);}
void StartSource(unsigned i){uint32_t handle=uint32_t(P(allocations[i][5]));assert(aimp::ObserveDespawn(&handle,nullptr));}
void Complete(unsigned i,bool poison=false){using namespace aimp;
    const auto release=NpcLifecycleNativeBodyBegin(P(bodies[i]),false,0x1234);assert(release);
    W(bodies[i],0x50,0);NpcLifecycleNativeBodyReturned(release,false);
    const auto destroy=NpcLifecycleNativeBodyBegin(P(bodies[i]),true,image+0x3D2F98);assert(destroy==release);
    if(poison){DWORD old=0;assert(VirtualProtect(bodies[i],0x5000,PAGE_NOACCESS,&old));}
    NpcLifecycleNativeBodyReturned(destroy,true); // Cannot read destroyed body.
    W(module,0x1307A48+i*0xB0,0);W(entities[i][5],0xD4,0);
}
// The level makes a character again from the same script pair: another numeric id, the same CATHODE entity.
aimp::NpcPositionActor Respawn(unsigned i,uint32_t id){
    W(entities[i][5],4,2);W(entities[i][5],0xD4,id);W(entities[i][5],0xF0,2);W(module,0x1307A48+i*0xB0,P(bodies[i]));
    W(bodies[i],0x50,id);W(executors[i],16,id);W(bodies[i],0x33C,6400|(6400u<<16));auto a=Actor(i);a.id=id;return a;
}
void Phase(unsigned mode=0){aimp::NpcLifecycleNativePhase(P(module),manager,mode,
    reinterpret_cast<aimp::NpcLifecycleAssign>(&EntityAssign),reinterpret_cast<aimp::NpcLifecycleAssign>(&TriggerAssign),
    reinterpret_cast<aimp::NpcLifecycleCallback>(&Callback));}
}
DWORD LifecycleTestClock(){return fixture::now;}
namespace aimp {
void LogWrite(const char*,const char*,...){}
bool HookFunction(void*,void*,void**){return false;}
bool FullPlayerRetirementInstall(uintptr_t){return false;}
uint32_t CharacterSpawnGeneration(){return fixture::generation;}
void SecondAlienSpawned(uint32_t,uint32_t){}
bool NpcPositionScopeMatches(){return true;}
bool NpcReplicaGateAcquire(const NpcPositionActor& a){fixture::gate[fixture::Index(a.body)]=true;return true;}
bool NpcReplicaGateOwned(uintptr_t body,uint32_t id,uint32_t gen){return id==Word(body+0x50)&&gen==fixture::generation&&fixture::gate[fixture::Index(body)];}
void NpcReplicaGateForgetRetired(const NpcPositionActor& a){fixture::gate[fixture::Index(a.body)]=false;++fixture::gateForgets;}
void NpcReplicaNativeRemoveForLifecycle(const entity_path::Path&){/* Existing scheduler completes this later. */}
bool NpcReplicaNativeLifecycleQuiescent(const NpcPositionActor& a){return !fixture::moving[fixture::Index(a.body)];}
NpcReplicaNativeSnapshot NpcReplicaNativeRead(){NpcReplicaNativeSnapshot s;for(unsigned i=0;i<fixture::Count;++i){auto a=fixture::Actor(i);
    s.rows[i].path=a.path;s.rows[i].id=a.id;s.rows[i].generation=a.generation;s.rows[i].active=fixture::moving[i];s.rows[i].ownedRequests=fixture::moving[i];}return s;}
void NpcPoseRemove(const entity_path::Path&){++fixture::poseCloses;}
void NativeHealthSyncRemove(const entity_path::Path&){++fixture::healthCloses;}
void NpcPairedNativeRemove(const entity_path::Path& path,uint64_t){++fixture::pairCloses;if(fixture::pairRowGoes)fixture::paired[fixture::PathIndex(path)]=false;}
bool NpcPairedNativeOwned(const NpcPositionActor& a,uint64_t){return fixture::paired[fixture::Index(a.body)];}
bool NpcPairedNativeRetireReady(const NpcPositionActor& a){return !sourceEnabled&&!fixture::paired[fixture::Index(a.body)];}
bool NpcPairedNativeSourceQuiet(const NpcPositionActor& a){return !fixture::paired[fixture::Index(a.body)];}
}
int main(){using namespace aimp;using namespace fixture;unsigned cases=0;
    Setup();ObserveAll();const auto exerciseActor=Actor(0);
    assert(!NpcPairedNativeRetireReady(exerciseActor)&&NpcPairedNativeSourceQuiet(exerciseActor));
    assert(NpcLifecycleNativeExerciseSource(exerciseActor.path));assert(!queues&&!originals);
    assert(!NpcLifecycleNativeExerciseSource(exerciseActor.path));
    Phase(1);assert(!queues);Phase();assert(queues==1&&originals==1&&pinOriginals==1);
    NpcLifecycleSourceReceipt exercise;assert(NpcLifecycleNativeSourceRead(exerciseActor,exercise)&&exercise.exerciseQueued&&exercise.pending&&!exercise.completed);
    Phase();assert(queues==1);Complete(0,true);Phase();
    assert(NpcLifecycleNativeSourceRead(exerciseActor,exercise)&&exercise.completed&&exercise.exerciseQueued&&!exercise.failed);
    assert(exercise.pinCalled&&exercise.pinReturned&&exercise.referencesReleased&&handleAcquires==1&&handleReleases==1&&messageReleases==1);++cases;
    Setup();ObserveAll();callbackFails=true;assert(NpcLifecycleNativeExerciseSource(Actor(0).path));Phase();
    assert(NpcLifecycleNativeSourceRead(Actor(0),exercise)&&exercise.failed&&!exercise.pinCalled&&exercise.referencesReleased);
    assert(!pinOriginals&&!originals&&handleReleases==1&&!messageReleases&&NpcLifecycleNativeQuiescent());++cases;
    Setup();ObserveAll();releaseFails=true;assert(NpcLifecycleNativeExerciseSource(Actor(0).path));Phase();
    assert(NpcLifecycleNativeSourceRead(Actor(0),exercise)&&exercise.failed&&exercise.pinReturned&&!exercise.referencesReleased);
    assert(!NpcLifecycleNativeQuiescent()&&!NpcLifecycleNativeAvailable());Phase();assert(pinOriginals==1&&messageReleases==1&&!handleReleases);++cases;
    Setup();ObserveAll();callbackChangesWorld=true;assert(NpcLifecycleNativeExerciseSource(Actor(0).path));Phase();
    assert(!pinOriginals&&!originals&&!messageReleases&&!handleReleases&&!NpcLifecycleNativeQuiescent());++cases;
    Setup();ObserveAll();assert(NpcLifecycleNativeExerciseSource(Actor(0).path));now+=5001;Phase();
    assert(!queues&&NpcLifecycleNativeSourceRead(Actor(0),exercise)&&exercise.failed&&!exercise.observed);++cases;
    Setup();ObserveAll();const auto replaced=Actor(0);assert(NpcLifecycleNativeExerciseSource(replaced.path));++generation;Phase();
    assert(!queues&&NpcLifecycleNativeSourceRead(replaced,exercise)&&exercise.failed);++cases;
    Setup();ObserveAll();assert(NpcLifecycleNativeExerciseSource(Actor(0).path));NpcLifecycleNativeObserveRoster(nullptr,0,false);Phase();assert(!queues);++cases;
    Setup();ObserveAll();paired[0]=true;assert(!NpcLifecycleNativeExerciseSource(Actor(0).path));paired[0]=false;
    assert(NpcLifecycleNativeEnroll(1,2,Epoch(),Actor(1),1));assert(!NpcLifecycleNativeExerciseSource(Actor(0).path));++cases;
    Setup();ObserveAll();for(unsigned i=0;i<Count;++i){NpcLifecycleSourceReceipt r;assert(NpcLifecycleNativeSourceRead(Actor(i),r)&&!r.observed&&!r.completed);}
    // Omission alone is not an authored receipt.
    auto absent=Actor(0);W(module,0x1307A48,0);NpcLifecycleNativeObserveRoster(nullptr,0,true);
    NpcLifecycleSourceReceipt source;assert(NpcLifecycleNativeSourceRead(absent,source)&&!source.completed&&!source.observed);++cases;
    Setup();ObserveAll();auto saved=Actor(6);StartSource(6);assert(originals==1);
    assert(NpcLifecycleNativeSourceRead(saved,source)&&source.pending&&source.despawnReturned&&!source.completed);
    Complete(6,true);now=1111;assert(NpcLifecycleNativeSourceRead(saved,source)&&source.completed&&source.revision==1&&source.sourceMs==1111);
    // Capture can precede retirement while ObserveRoster follows it. The saved
    // exact snapshot must preserve the completed receipt without body reads.
    NpcLifecycleNativeObserveRoster(&saved,1,true);now=1112;
    assert(NpcLifecycleNativeSourceRead(saved,source)&&source.completed&&!source.failed&&source.revision==1&&source.sourceMs==1111);
    NpcLifecycleNativeObserveRoster(nullptr,0,true);NpcLifecycleNativeResetReplica();now=1200;
    assert(NpcLifecycleNativeSourceRead(saved,source)&&source.completed&&source.sourceMs==1111);++cases;
    W(module,0x1307A48+6*0xB0,uint32_t(saved.body));
    NpcLifecycleNativeObserveRoster(&saved,1,true);
    // What the script pair does after its proven end says nothing about it: no failure, and a second scripted despawn of the same
    // character changes nothing (M04's two-man switch ended the session here).
    assert(NpcLifecycleNativeSourceRead(saved,source)&&source.completed&&!source.failed&&source.sourceMs==1111);++cases;
    Setup();ObserveAll();saved=Actor(3);StartSource(3);Complete(3);now=1111;assert(NpcLifecycleNativeSourceRead(saved,source)&&source.completed);
    StartSource(3);assert(originals==2&&NpcLifecycleNativeSourceRead(saved,source)&&source.completed&&!source.failed&&source.revision==1);++cases;
    // Settling: an actor still in the registry is only watched anew; one that is gone gets a completed receipt.
    Setup();ObserveAll();saved=Actor(0);assert(!NpcLifecycleNativeBodyBegin(saved.body,false,0));assert(NpcLifecycleNativeSourceRead(saved,source)&&source.failed);
    assert(!NpcLifecycleNativeSettleSource(saved));ObserveAll();assert(NpcLifecycleNativeSourceRead(saved,source)&&!source.failed&&!source.completed);
    W(module,0x1307A48,0);assert(NpcLifecycleNativeSettleSource(saved)&&NpcLifecycleNativeSourceRead(saved,source)&&source.completed&&!source.failed&&source.revision);
    const auto settled=source.revision;assert(NpcLifecycleNativeSettleSource(saved)&&NpcLifecycleNativeSourceRead(saved,source)&&source.revision==settled);++cases;
    Setup();saved=Actor(0);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1));W(bodies[0],0x50,99);
    assert(NpcLifecycleNativeForgetReplica(saved.path)&&NpcLifecycleNativeQuiescent()&&!gate[0]&&!originals&&!queues);++cases;
    // Missing original destructor, replacement logical allocation or registry
    // recycling cannot become a tombstone.
    Setup();ObserveAll();saved=Actor(0);StartSource(0);W(module,0x1307A48,0);W(entities[0][5],0xD4,0);
    assert(NpcLifecycleNativeSourceRead(saved,source)&&!source.completed);++cases;
    Setup();ObserveAll();saved=Actor(0);StartSource(0);Complete(0);W(allocations[0][5],12,P(entities[1][5]));
    assert(NpcLifecycleNativeSourceRead(saved,source)&&source.failed&&!source.completed);++cases;
    Setup();ObserveAll();saved=Actor(0);StartSource(0);Complete(0);W(bodies[1],0x50,saved.id);
    assert(NpcLifecycleNativeSourceRead(saved,source)&&source.failed&&!source.completed);++cases;
    Setup();ObserveAll();saved=Actor(0);nativeResult=false;uint32_t handle=uint32_t(P(allocations[0][5]));
    assert(!ObserveDespawn(&handle,nullptr));assert(NpcLifecycleNativeSourceRead(saved,source)&&source.failed);++cases;
    Setup();ObserveAll();saved=Actor(0);assert(!NpcLifecycleNativeBodyBegin(saved.body,false,0));
    assert(NpcLifecycleNativeSourceRead(saved,source)&&source.failed&&!source.completed);++cases;
    // Every path independently retains suppression through asynchronous drain.
    Setup();for(unsigned i=0;i<Count;++i){assert(NpcLifecycleNativeEnroll(1,2,Epoch(),Actor(i),100+i));moving[i]=paired[i]=true;}
    const auto exact=Actor(2);const auto epoch=Epoch();
    assert(!NpcLifecycleNativeSubmit(3,epoch,exact.path,102,9,900));assert(!NpcLifecycleNativeSubmit(1,epoch,exact.path,103,9,900));
    assert(NpcLifecycleNativeSubmit(1,epoch,exact.path,102,9,900));Phase();assert(!queues&&gate[2]);
    moving[2]=false;Phase();assert(!queues&&gate[2]);paired[2]=false;
    uint32_t pair[]{npc_position_native::Roster()[pathIndex[2]].leaf,npc_position_native::Roster()[pathIndex[2]].parent};
    assert(!NpcLifecycleNativeAllowEvent(P(manager),pair,pair,0x100061));
    handle=uint32_t(P(allocations[2][5]));assert(!ObserveDespawn(&handle,nullptr));
    assert(!GuardDespawnPin(entities[2][5]+0x14,nullptr,&handle,nullptr)&&!pinOriginals);
    assert(!NpcLifecycleNativeAllowFlags(P(entities[2][5])+4,P(&handle),0,2,0));assert(!originals);Phase();
    NpcLifecycleNativeSnapshot receiver;assert(NpcLifecycleNativeRead(exact.path,receiver)&&receiver.nativeQueued&&receiver.despawnReturned&&receiver.queueCalls==1);
    assert(gate[2]&&!receiver.absent&&!receiver.appliedRevision);Phase();assert(queues==1&&originals==1);
    Complete(2,true);now=1300;assert(NpcLifecycleNativeRead(exact.path,receiver)&&receiver.absent&&receiver.appliedRevision==9&&!gate[2]);
    assert(NpcLifecycleNativeSubmit(1,epoch,exact.path,102,9,900));assert(!NpcLifecycleNativeSubmit(1,epoch,exact.path,102,10,900));
    assert(!NpcLifecycleNativeSubmit(1,epoch,exact.path,102,9,901));
    for(unsigned i=0;i<Count;++i)if(i!=2){moving[i]=paired[i]=false;assert(gate[i]);}
    NpcLifecycleNativeResetReplica();Phase();assert(NpcLifecycleNativeQuiescent());
    assert(NpcLifecycleNativeRead(exact.path,receiver)&&receiver.absent&&!receiver.enrolled&&receiver.appliedRevision==9&&receiver.bodyReturned);
    NpcLifecycleNativeResetReplica();Phase();assert(NpcLifecycleNativeRead(exact.path,receiver)&&receiver.appliedRevision==9);++cases;
    // Wrong native destructor caller cannot complete, and reloading closes
    // software authority without invoking a replacement native actor.
    Setup();assert(NpcLifecycleNativeEnroll(1,2,Epoch(),Actor(0),1));assert(NpcLifecycleNativeSubmit(1,Epoch(),Actor(0).path,1,1,999));Phase();
    auto token=NpcLifecycleNativeBodyBegin(P(bodies[0]),false,0);assert(token);W(bodies[0],0x50,0);NpcLifecycleNativeBodyReturned(token,false);
    assert(!NpcLifecycleNativeBodyBegin(P(bodies[0]),true,image+0x3D2F99));assert(NpcLifecycleNativeRead(Actor(0).path,receiver)&&receiver.failed);
    ++generation;Phase();assert(NpcLifecycleNativeQuiescent()&&originals==1);++cases;
    // Global source revisions remain per-path evidence even when destruction
    // returns in the reverse order. All eight are independent native bodies.
    Setup();ObserveAll();NpcPositionActor savedActors[Count];
    for(unsigned i=0;i<Count;++i){savedActors[i]=Actor(i);StartSource(i);}
    for(unsigned i=Count;i--;)Complete(i,true);
    for(unsigned i=0;i<Count;++i){assert(NpcLifecycleNativeSourceRead(savedActors[i],source)&&source.completed&&source.revision==i+1);}
    assert(originals==Count);++cases;
    // Native despawn gets kNativeApplicationMs (60 s), not 5 s.
    Setup();ObserveAll();saved=Actor(0);StartSource(0);now=1000+aimp::session_timeouts::kNativeApplicationMs;
    assert(NpcLifecycleNativeSourceRead(saved,source)&&!source.failed);now=1000+aimp::session_timeouts::kNativeApplicationMs+1;
    assert(NpcLifecycleNativeSourceRead(saved,source)&&source.failed&&source.pending);
    Complete(0,true);assert(NpcLifecycleNativeSourceRead(saved,source)&&source.failed&&!source.completed&&source.bodyReturned);++cases;
    Setup();saved=Actor(0);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1));
    assert(NpcLifecycleNativeSubmit(1,Epoch(),saved.path,1,7,800));Phase();now=1000+aimp::session_timeouts::kNativeApplicationMs-1;
    assert(NpcLifecycleNativeSubmit(1,Epoch(),saved.path,1,7,800));now=1000+aimp::session_timeouts::kNativeApplicationMs+1;
    assert(NpcLifecycleNativeRead(saved.path,receiver)&&receiver.failed&&receiver.startedAt==1000);
    Complete(0,true);assert(NpcLifecycleNativeRead(saved.path,receiver)&&receiver.failed&&receiver.absent&&!receiver.appliedRevision&&receiver.bodyReturned);
    NpcLifecycleNativeResetReplica();Phase();assert(NpcLifecycleNativeQuiescent());
    assert(NpcLifecycleNativeRead(saved.path,receiver)&&receiver.failed&&receiver.absent&&!receiver.enrolled);++cases;
    Setup();saved=Actor(0);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1));moving[0]=true;
    assert(NpcLifecycleNativeSubmit(1,Epoch(),saved.path,1,7,800));now=1000+aimp::session_timeouts::kNativeApplicationMs+1;Phase();
    assert(!queues&&gate[0]&&NpcLifecycleNativeRead(saved.path,receiver)&&receiver.failed);
    NpcLifecycleNativeResetReplica();Phase();assert(!NpcLifecycleNativeQuiescent());moving[0]=false;Phase();
    assert(NpcLifecycleNativeQuiescent()&&!gate[0]&&!originals);++cases;
    // A replica that was killed is a corpse, and "owned" is said of the living only: the host's removal goes through all the same. Until
    // 0.10.15 it failed with native_despawn_owner_changed.
    Setup();saved=Actor(0);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1));gate[0]=false;W(bodies[0],0x33C,6400u<<16);
    assert(NpcLifecycleNativeSubmit(1,Epoch(),saved.path,1,7,800)&&NpcLifecycleNativeHolds(saved.path,1));Phase();
    assert(queues==1&&originals==1&&NpcLifecycleNativeRead(saved.path,receiver)&&!receiver.failed&&receiver.nativeQueued&&receiver.despawnReturned);
    Complete(0);assert(NpcLifecycleNativeRead(saved.path,receiver)&&receiver.absent&&receiver.appliedRevision==7&&receiver.enrolled);
    assert(!NpcLifecycleNativeHolds(saved.path,1));
    // The pair lives again: nothing of the old row refuses its spawn flag, its events or its enrolment; its own end works like the first.
    handle=uint32_t(P(allocations[0][5]));uint32_t first[]{npc_position_native::Roster()[pathIndex[0]].leaf,npc_position_native::Roster()[pathIndex[0]].parent};
    assert(NpcLifecycleNativeAllowFlags(P(entities[0][5])+4,P(&handle),0,2,2)&&NpcLifecycleNativeAllowEvent(P(manager),first,first,0x100061));
    const auto again=Respawn(0,40);assert(!NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1)&&NpcLifecycleNativeEnroll(1,2,Epoch(),again,9)&&gate[0]);
    assert(NpcLifecycleNativeRead(again.path,receiver)&&receiver.incarnation==9&&!receiver.requestedRevision&&NpcLifecycleNativeHolds(again.path,9));
    assert(!NpcLifecycleNativeAllowEvent(P(manager),first,first,0x100061)&&!ObserveDespawn(&handle,nullptr));   // its own script does not end it
    assert(NpcLifecycleNativeSubmit(1,Epoch(),again.path,9,8,900));Phase();Complete(0);
    assert(NpcLifecycleNativeRead(again.path,receiver)&&receiver.absent&&receiver.appliedRevision==8&&originals==2);
    NpcLifecycleNativeResetReplica();Phase();assert(NpcLifecycleNativeQuiescent());++cases;
    // A living one that is busy with something of its own gets a moment, then the host's word counts.
    Setup();saved=Actor(0);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1));gate[0]=false;
    assert(NpcLifecycleNativeSubmit(1,Epoch(),saved.path,1,7,800));Phase();now+=kOwnerWaitMs-1;Phase();assert(!queues);
    now+=1;Phase();assert(queues==1&&NpcLifecycleNativeRead(saved.path,receiver)&&!receiver.failed);++cases;
    // Given up is the body, not the pair: what is left of it is removed without a row, and then nothing more is done.
    Setup();saved=Actor(0);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1)&&!NpcLifecycleNativeRemoveLeftover(saved));
    assert(!NpcLifecycleNativeEnroll(1,2,Epoch(),saved,2)&&NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1));   // its life has not ended
    assert(NpcLifecycleNativeSubmit(1,Epoch(),saved.path,1,7,800));callbackFails=true;Phase();callbackFails=false;
    assert(!originals&&NpcLifecycleNativeRead(saved.path,receiver)&&receiver.failed);
    assert(NpcLifecycleNativeForgetReplica(saved.path)&&!NpcLifecycleNativeHolds(saved.path,1)&&NpcLifecycleNativeRemoveLeftover(saved));
    Phase();assert(!originals);now+=kLeftoverWaitMs;Phase();assert(originals==1);
    W(module,0x1307A48,0);now+=kLeftoverRetryMs;Phase();now+=kLeftoverRetryMs;Phase();assert(originals==1);
    const auto third=Respawn(0,41);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),third,12));++cases;
    // The engine gives a dead replica's memory to another character before anybody saw its end: the old row is of
    // another script pair and names the same address. It neither keeps the new one out, nor its removal, nor takes its end for its own.
    for(const bool drop:{false,true}){
        Setup();saved=Actor(0);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1));
        for(auto& r:replicas)if(r.serial){r.pin.actor.path={3,{0x4AF05BFE,1,2}};r.pin.entity=r.pin.allocation=0;}   // another pair's, of an entity of its own
        const auto reused=Respawn(0,42);
        if(drop){assert(NpcLifecycleNativeDropStale(reused));unsigned open=0;for(const auto& r:replicas)open+=Open(r);assert(!open);}
        assert(NpcLifecycleNativeRemoveLeftover(reused));now+=kLeftoverWaitMs;Phase();assert(originals==1);
        const auto life=Respawn(0,43);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),life,2)&&!std::strcmp(NpcLifecycleNativeEnrollRefusal(),"none"));
        assert(NpcLifecycleNativeSubmit(1,Epoch(),life.path,2,7,800));Phase();assert(originals==2);
        const auto token=NpcLifecycleNativeBodyBegin(P(bodies[0]),false,0x1234);assert(token);W(bodies[0],0x50,0);NpcLifecycleNativeBodyReturned(token,false);
        assert(NpcLifecycleNativeBodyBegin(P(bodies[0]),true,image+0x3D2F98)==token);NpcLifecycleNativeBodyReturned(token,true);
        W(module,0x1307A48,0);W(entities[0][5],0xD4,0);
        assert(NpcLifecycleNativeRead(life.path,receiver)&&receiver.absent&&!receiver.failed);++cases;}
    // A proven removal gives its row back when a level needs it: the 19th character is taken over like the first.
    Setup();for(unsigned i=0;i<18;++i){replicas[i].serial=i+1;replicas[i].pin.actor.path={1,{i+1}};}nextSerial=18;liveReplicaRows=18;
    assert(!NpcLifecycleNativeEnroll(1,2,Epoch(),Actor(0),1)&&!std::strcmp(NpcLifecycleNativeEnrollRefusal(),"no free row"));
    replicas[4].retired=replicas[9].retired=true;assert(NpcLifecycleNativeEnroll(1,2,Epoch(),Actor(0),1)&&replicas[4].serial==19&&replicas[9].serial==10&&liveReplicaRows==18);++cases;
    // A living body has a grab row of the channel's own, made anew all the time: it is closed when the body goes. One that is in use keeps the body.
    Setup();saved=Actor(0);paired[0]=true;assert(NpcLifecycleNativeRemoveLeftover(saved));now+=kLeftoverWaitMs;Phase();assert(!originals);
    pairRowGoes=true;moving[0]=true;Phase();assert(!originals);moving[0]=false;paired[0]=true;Phase();assert(originals==1);pairRowGoes=false;++cases;
    // A replica given up while the host's actor lives on keeps its body.
    Setup();saved=Actor(0);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1)&&NpcLifecycleNativeForgetReplica(saved.path));
    now+=kLeftoverWaitMs;Phase();assert(!originals&&NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1));++cases;
    // Capacity refusal precedes decision acquisition; no leaked gate. A closed
    // slot can hold a newly captured different path without old native calls.
    Setup();for(unsigned i=0;i<18;++i){replicas[i].serial=i+1;replicas[i].pin.actor.path={1,{i+1}};}nextSerial=18;
    assert(!NpcLifecycleNativeEnroll(1,2,Epoch(),Actor(0),1)&&!gate[0]);replicas[17].closed=true;
    assert(NpcLifecycleNativeEnroll(1,2,Epoch(),Actor(0),1)&&gate[0]);++cases;
    Setup();image=0;assert(NpcLifecycleNativeQuiescent());image=P(module);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),Actor(0),1));
    W(module,0x134EF40,0);assert(!NpcLifecycleNativeQuiescent());++cases;
    Setup();saved=Actor(0);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1));W(bodies[0],0x50,99);
    NpcLifecycleNativeResetReplica();Phase();
    assert(!poseCloses&&!healthCloses&&!pairCloses&&!queues&&!originals&&!NpcLifecycleNativeQuiescent());
    assert(NpcLifecycleNativeRead(saved.path,receiver)&&receiver.failed&&receiver.enrolled);
    ++generation;Phase();assert(NpcLifecycleNativeQuiescent()&&!poseCloses&&!healthCloses&&!pairCloses);++cases;
    Setup();saved=Actor(0);assert(NpcLifecycleNativeEnroll(1,2,Epoch(),saved,1));W(bodies[0],0x50,99);NpcLifecycleNativeResetReplica();Phase();
    now+=9000;Phase();assert(!NpcLifecycleNativeQuiescent());now+=2000;Phase();assert(NpcLifecycleNativeQuiescent()&&!queues&&!originals);++cases;
    // Generic graph and Character override converge on one shared operation;
    // the override cannot double-allocate the same source revision.
    Setup();ObserveAll();saved=Actor(0);handle=uint32_t(P(allocations[0][5]));
    assert(GuardDespawnPin(entities[0][5]+0x14,nullptr,&handle,nullptr));
    assert(pinOriginals==1&&originals==1&&NpcLifecycleNativeSourceRead(saved,source)&&source.revision==1&&source.despawnReturned);
    Complete(0,true);assert(NpcLifecycleNativeSourceRead(saved,source)&&source.completed);++cases;
    Setup();assert(ObserveDespawn(nullptr,nullptr));assert(originals==1);++cases;
    std::printf("NPC lifecycle: %u production adapter cases, native boundaries doubled.\n",cases);return 0;
}
