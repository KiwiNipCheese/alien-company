#include <windows.h>
DWORD BootstrapTestNow();
#define GetTickCount BootstrapTestNow
#include "../src/game/npc_replica_ai.cpp"
#undef GetTickCount
#include "game/npc_position_roster.h"
#include "game/npc_bootstrap_diagnostics.h"
#include "native_health_test_stubs.h"
#include <cassert>
#include <cstdio>
#include <algorithm>
#include <map>
namespace {
uint32_t testGeneration=7;unsigned originalCalls=0,notifications=0;bool originalResult=true,notifyFault=false;
DWORD bootstrapClock=100000;bool testWorldReady=true;unsigned worldReadyCalls=0;
bool gateSectionInitialized=false;
unsigned char bodies[9][0x5000],executors[9][128],profiles[9][64],wrappers[9][32],physical[9][512];
unsigned char world[32],manager[256],playerArray[16],sentinels[9][2][16],nodes[9][2][16],controls[9][96],debugNode[32],debugChild[32],debugChildren[16];
// Actual pointer graph for the production CaptureActor/Bind path. Bootstrap
// cases do not replace authored identity capture with an always-true double.
unsigned char bootstrapOwner[16],bootstrapContainer[16],bootstrapTable[8][8];
unsigned char bootstrapAllocations[8][16],bootstrapLeafAllocations[8][16];
unsigned char bootstrapNodes[8][6][64],bootstrapRefs[8][5][16];
unsigned char bootstrapChildren[8][16],bootstrapChildItems[8][8];
constexpr unsigned bootstrapBodies[]={0,1,2,4,5,6,7,8};
// The eight CHSV01 Joes as fixture data. Production holds every authored NPC of
// a generic kind; it has no roster any more (npc_kind.h, BindPair).
const aimp::npc_position_native::Authored bootstrapRoster[]={
    aimp::npc_position_native::Roster()[12],aimp::npc_position_native::Roster()[16],
    aimp::npc_position_native::Roster()[21],aimp::npc_position_native::Roster()[10],
    aimp::npc_position_native::Roster()[2],aimp::npc_position_native::Roster()[8],
    aimp::npc_position_native::Roster()[3],aimp::npc_position_native::Roster()[4]};
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
uintptr_t heldBody=0; // passive replica double (NpcOwnershipHeld)
void W(uintptr_t p,unsigned offset,uint32_t v){memcpy(reinterpret_cast<void*>(p+offset),&v,4);}
uint32_t R(uintptr_t p,unsigned offset){uint32_t v;memcpy(&v,reinterpret_cast<void*>(p+offset),4);return v;}
void __fastcall Notify(void* request,void*,uintptr_t owner,uint32_t old,uint32_t next){
    assert(owner==R(P(request),20)-0x2CD0&&old!=4&&next==4&&R(P(request),12)==4);++notifications;
    // Reentry proves the gate does not retain its mutex across native callbacks.
    // A passive replica has no attack gate any more (its BT never runs).
    assert(owner==heldBody||aimp::NpcReplicaGateAttackBlocked(owner));
    if(notifyFault)RaiseException(0xE1234567,0,0,nullptr);
}
bool __fastcall Submit(void* request,void*){++originalCalls;if(originalResult)W(P(request),12,1);return originalResult;}
uintptr_t Request(unsigned i,unsigned type=9){auto req=P(controls[i])+12;
    W(P(controls[i]),0,uint32_t(aimp::gateBase+0xEC23C0));W(P(controls[i]),4,2);W(req,0,uint32_t(aimp::gateBase+(type==4?0xEB19CC:type==5?0xEB198C:0xEB19AC)));
    W(req,12,0);W(req,16,type);W(req,20,uint32_t(P(bodies[i])+0x2CD0));return req;
}
aimp::NpcPositionActor Actor(unsigned i){aimp::NpcPositionActor a;a.body=P(bodies[i]);a.id=10+i;a.generation=testGeneration;a.kind=2;
    a.entry=aimp::gateBase+0x1307A48+(i?i+3:0)*0xB0;a.physical=P(physical[i]);a.health=6400;
    a.path.count=6;a.path.ids={0x4AF05BFE,0x7560F209,0x6B437243,0xCBB09D48+i,0x1571CE30,0xB360341C};return a;
}
void Queue(unsigned i,uintptr_t request){W(P(sentinels[i][0]),0,uint32_t(P(nodes[i][0])));W(P(nodes[i][0]),0,uint32_t(P(sentinels[i][0])));W(P(nodes[i][0]),8,uint32_t(request));W(P(bodies[i]),0x2CD8,1);}
void Unqueue(unsigned i){W(P(sentinels[i][0]),0,uint32_t(P(sentinels[i][0])));W(P(bodies[i]),0x2CD8,0);}
void Setup(){
    if(!aimp::gateBase)aimp::gateBase=P(VirtualAlloc(nullptr,0x1400000,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));assert(aimp::gateBase);
    if(gateSectionInitialized)DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::gateBase+0x134EF48));
    memset(reinterpret_cast<void*>(aimp::gateBase),0,0x1400000);memset(bodies,0,sizeof(bodies));memset(executors,0,sizeof(executors));memset(controls,0,sizeof(controls));
    InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(aimp::gateBase+0x134EF48));gateSectionInitialized=true;
    W(aimp::gateBase,0x134EF40,uint32_t(P(manager)));
    aimp::scriptInstalled=true;aimp::deferredScripts={};aimp::scriptPending=aimp::scriptVisits=aimp::scriptDeferred=aimp::scriptResumed=0;
    aimp::scriptDiscarded=aimp::scriptReleased=aimp::scriptRefused=0;aimp::scriptQuarantined=false;aimp::scriptActor={};
    aimp::gateRecords={};aimp::gatePermit={};aimp::bootstrap={};aimp::bootstrapFailure={};aimp::gateInstalled=aimp::gateDecisions=true;aimp::gateOriginal=reinterpret_cast<aimp::GateSubmit>(&Submit);
    bootstrapClock=100000;testWorldReady=true;worldReadyCalls=0;
    testGeneration=7;originalCalls=notifications=0;originalResult=true;notifyFault=false;
    W(aimp::gateBase,0x12F0C88,uint32_t(P(world)));W(P(world),8,uint32_t(P(manager)));W(P(manager),0x80,uint32_t(P(playerArray)));W(P(manager),0x84,1);W(P(playerArray),0,uint32_t(P(bodies[3])));
    W(aimp::gateBase+0xEB19AC,8,uint32_t(reinterpret_cast<uintptr_t>(&Notify)));
    W(aimp::gateBase+0xEB19CC,8,uint32_t(reinterpret_cast<uintptr_t>(&Notify)));
    W(aimp::gateBase+0xEB198C,8,uint32_t(reinterpret_cast<uintptr_t>(&Notify)));
    for(unsigned i=0;i<9;++i){const auto a=Actor(i);const auto body=a.body;
        W(a.entry,0,uint32_t(body));W(a.entry,12,uint32_t(P(wrappers[i])));W(P(wrappers[i]),16,uint32_t(P(physical[i])));W(P(physical[i]),0,uint32_t(aimp::gateBase+0x1013974));
        W(body,0,uint32_t(aimp::gateBase+0xEF5D80));W(body,0x50,a.id);W(body,0x54,100+i);W(body,0x58,200+i);W(body,0x7C8,300+i);
        W(body,0x64,uint32_t(P(profiles[i])));W(P(profiles[i]),4,2);W(body,0x33C,6400);W(body,0x2CD0,uint32_t(body));W(body,0x2CF0,1);
        W(body,0x42A8,1);W(body,0x42AC,1);W(body,0x34D8,uint32_t(P(executors[i])));W(P(executors[i]),0,uint32_t(aimp::gateBase+0xEEDF24));W(P(executors[i]),12,uint32_t(body));W(P(executors[i]),16,a.id);
        for(unsigned list=0;list<2;++list){W(body,0x2CD4+12*list,uint32_t(P(sentinels[i][list])));W(body,0x2CD8+12*list,0);W(P(sentinels[i][list]),0,uint32_t(P(sentinels[i][list])));}
    }
    W(P(debugNode),0,uint32_t(aimp::gateBase+0xEE4870));W(P(debugNode),16,2);W(P(debugNode),12,uint32_t(P(debugChildren)));
    W(P(debugChildren),4,uint32_t(P(debugChild)));W(P(debugChild),0,uint32_t(aimp::gateBase+0xEC2C10));
}
void Ownership(){Setup();const auto a=Actor(0),b=Actor(1),player=Actor(3);
    assert(!aimp::NpcReplicaGateAcquire(player));assert(aimp::NpcReplicaGateAcquire(a));assert(aimp::NpcReplicaGateAcquire(b));
    assert(aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));assert(!aimp::NpcReplicaGateOwned(a.body,b.id,a.generation));
    assert(aimp::NpcReplicaGateRead().actors==2&&aimp::NpcReplicaGateRead().owned);
    assert(aimp::NpcReplicaGateIdleOverride(P(debugNode),a.body));assert(!aimp::NpcReplicaGateIdleOverride(P(debugNode),player.body));
    W(P(debugChild),0,123);assert(!aimp::NpcReplicaGateIdleOverride(P(debugNode),a.body));
    assert(aimp::NpcReplicaGateAttackBlocked(a.body)&&!aimp::NpcReplicaGateAttackBlocked(player.body));
    aimp::NpcReplicaGateRemove(a.path);assert(!aimp::NpcReplicaGateOwned(a.body,a.id,a.generation)&&aimp::NpcReplicaGateOwned(b.body,b.id,b.generation));
    aimp::NpcReplicaGateReset();assert(!aimp::NpcReplicaGateRead().active);
    assert(originalCalls==0&&notifications==0);
}
void NativeSubmission(){Setup();const auto a=Actor(0),player=Actor(3);assert(aimp::NpcReplicaGateAcquire(a));auto request=Request(0);
    assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));assert(notifications==1&&originalCalls==0&&R(request,12)==4);
    assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));assert(notifications==1); // Already failed: native callback once.
    request=Request(0);{aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,request);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
    assert(originalCalls==1&&aimp::NpcReplicaGateRead(a.body).permitted==1);Queue(0,request);assert(aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));
    aimp::NpcReplicaGateForgetRequest(a.body,request);assert(!aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));Unqueue(0);
    auto playerRequest=Request(3);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(playerRequest),nullptr)&&originalCalls==2);
    request=Request(0);{aimp::NpcReplicaGatePermit wrong(a.body,a.id+1,a.generation,request);assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
    request=Request(0);{aimp::NpcReplicaGatePermit outer(a.body,a.id,a.generation,request);{
        aimp::NpcReplicaGatePermit inner(player.body,player.id,player.generation,playerRequest);assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
        request=Request(0);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
    request=Request(0);originalResult=false;{aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,request);assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
    assert(aimp::GateFind(a.body)->ownRequest==0);
    // Cleanup only relinquishes admission. It does not overwrite native request
    // state or call a destructor for a handle it never acquired.
    const auto before=R(request,12);aimp::NpcReplicaGateReset();assert(R(request,12)==before);
}
// Passive replica doubles: one body whose spec+1F the ownership module holds.
void PassiveReplica(){Setup();const auto a=Actor(0),b=Actor(1);assert(aimp::NpcReplicaGateAcquire(a)&&aimp::NpcReplicaGateAcquire(b));
    heldBody=a.body;
    // The behaviour-tree gates are retired for a held replica: never consulted, never counted...
    assert(!aimp::NpcReplicaGateIdleOverride(P(debugNode),a.body)&&aimp::NpcReplicaGateRead(a.body).idleHits==0);
    assert(!aimp::NpcReplicaGateAttackBlocked(a.body)&&aimp::NpcReplicaGateRead(a.body).attackDenied==0);
    // ...while a foreign (script) request is still declined: the script fence.
    auto request=Request(0);assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));
    assert(originalCalls==0&&notifications==1&&aimp::NpcReplicaGateRead(a.body).denied==1&&aimp::NpcReplicaGateRead(a.body).scriptFenced==1);
    // Its own permitted motion request passes as before.
    request=Request(0);{aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,request);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
    assert(originalCalls==1);aimp::NpcReplicaGateForgetRequest(a.body,request);
    // A body that is not held keeps every gate (host load lease, switch off).
    assert(aimp::NpcReplicaGateIdleOverride(P(debugNode),b.body)&&aimp::NpcReplicaGateAttackBlocked(b.body));
    request=Request(1);assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr)&&notifications==2);
    assert(aimp::NpcReplicaGateRead(b.body).scriptFenced==0&&aimp::NpcReplicaGateRead().scriptFenced==1);
    heldBody=0;aimp::NpcReplicaGateReset();
}
void Quiescing(){Setup();const auto a=Actor(0);auto request=Request(0);Queue(0,request);
    assert(!aimp::NpcReplicaGateAcquire(a));auto status=aimp::NpcReplicaGateRead(a.body);assert(status.active&&!status.owned&&status.quiescing==1);
    assert(aimp::NpcReplicaGateAttackBlocked(a.body));assert(aimp::NpcReplicaGateIdleOverride(P(debugNode),a.body));
    {aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,request);assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
    Unqueue(0);assert(aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));assert(aimp::NpcReplicaGateAcquire(a));
    W(a.body,0x294,0x01000000);assert(!aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));assert(aimp::NpcReplicaGateRead(a.body).active);
    W(a.body,0x294,0);W(a.body,0x2CF0,5);assert(!aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));
    W(a.body,0x2CF0,1);assert(aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));
    request=Request(0,3);Queue(0,request);assert(aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));
    W(request,16,10);assert(!aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));
    Unqueue(0);W(a.body,0x33C,0);assert(!aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));
}
void Replacements(){
    for(unsigned scenario=0;scenario<11;++scenario){Setup();const auto a=Actor(0);assert(aimp::NpcReplicaGateAcquire(a));
        switch(scenario){case 0:++testGeneration;break;case 1:W(a.body,0x50,a.id+50);break;case 2:W(a.body,0x54,999);break;
        case 3:W(a.body,0x7C8,999);break;case 4:W(a.entry,0,0);break;case 5:W(aimp::gateBase+0x1307A48,0xB0,uint32_t(a.body));break;
        case 6:W(P(playerArray),0,uint32_t(a.body));break;case 7:W(P(executors[0]),16,a.id+1);break;case 8:W(P(wrappers[0]),16,uint32_t(P(physical[1])));break;
        case 9:W(P(bodies[3]),0x50,999);break;case 10:W(P(profiles[0]),4,1);break;}
        assert(!aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));assert(!aimp::NpcReplicaGateAttackBlocked(a.body));assert(!aimp::NpcReplicaGateRead(a.body).active);
        assert(originalCalls==0&&notifications==0);
    }
    Setup();auto a=Actor(0);a.path.count=65;assert(!aimp::NpcReplicaGateAcquire(a));a=Actor(0);a.path.ids[0]=1;assert(!aimp::NpcReplicaGateAcquire(a));
    a=Actor(0);assert(aimp::NpcReplicaGateAcquire(a));aimp::NpcReplicaGateSetDecisionHooks(false);assert(!aimp::NpcReplicaGateAcquire(a));
    assert(!aimp::NpcReplicaGateRead(a.body).owned&&!aimp::NpcReplicaGateRead(a.body).available);
    Setup();a=Actor(0);aimp::scriptInstalled=false;assert(!aimp::NpcReplicaGateAcquire(a)&&!aimp::NpcReplicaGateRead().available);
    aimp::scriptInstalled=true;assert(aimp::NpcReplicaGateAcquire(a));aimp::scriptInstalled=false;
    assert(!aimp::NpcReplicaGateOwned(a.body,a.id,a.generation)&&!aimp::NpcReplicaGateRead(a.body).owned);
}
void NativeFault(){Setup();const auto a=Actor(0);assert(aimp::NpcReplicaGateAcquire(a));auto request=Request(0);notifyFault=true;
    assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));auto status=aimp::NpcReplicaGateRead(a.body);
    assert(status.active&&!status.owned&&status.conflicts==1&&!strcmp(status.state,"native_refusal_fault"));
}
void AlienIsolation(){Setup();const auto joe=Actor(0),alien=Actor(2);
    W(P(profiles[2]),4,1);assert(aimp::NpcReplicaGateAcquire(joe));
    assert(!aimp::NpcReplicaGateAcquire(alien));
    assert(!aimp::NpcReplicaGateIdleOverride(P(debugNode),alien.body));
    assert(!aimp::NpcReplicaGateAttackBlocked(alien.body));
    // This fixture proves only that the Android gate leaves Alien identity
    // unowned. The shared submit hook now delegates Alien requests to a
    // separate production owner, deliberately unavailable in this fixture.
    assert(!aimp::GateFind(alien.body)&&originalCalls==0&&notifications==0);
    assert(aimp::NpcReplicaGateOwned(joe.body,joe.id,joe.generation));
}
void HeadingPermits(){Setup();const auto a=Actor(0);assert(aimp::NpcReplicaGateAcquire(a));
    auto request=Request(0,4);
    // A genuine native turn is still autonomous without an exact permit.
    assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr)&&originalCalls==0&&notifications==1);
    request=Request(0,4);
    {aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,request);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
    Queue(0,request);assert(aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));
    auto second=Request(1);W(second,20,uint32_t(a.body+0x2CD0));
    {aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,second);assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(second),nullptr));}
    assert(aimp::GateFind(a.body)->ownRequest==request&&originalCalls==1);
    aimp::NpcReplicaGateForgetRequest(a.body,request);assert(!aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));Unqueue(0);
    // Switching request kinds must retire the previous owned request first.
    {aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,second);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(second),nullptr));}
    assert(originalCalls==2&&aimp::GateFind(a.body)->ownRequest==second);
    aimp::NpcReplicaGateForgetRequest(a.body,second);
    for(unsigned wrong=0;wrong<4;++wrong){request=Request(0,4);
        if(wrong==0)W(request,0,uint32_t(aimp::gateBase+0xEB19AC));
        if(wrong==1)W(request,16,9);
        if(wrong==2)W(request-12,0,123);
        if(wrong==3)W(request-12,4,0);
        {aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,request);assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
        assert(aimp::GateFind(a.body)->ownRequest==0&&originalCalls==2);
    }
    request=Request(0,4);W(request,20,uint32_t(Actor(1).body+0x2CD0));
    assert(!aimp::GateRequest(*aimp::GateFind(a.body),request));
}
// A host-authorized paired attack submits the attacker's type5 activity request
// (npc_paired_native.cpp ActivityAcquire). Only that exact permitted request
// passes; the replica's own native activities stay declined, and mode5 keeps
// decisions unowned until the request is stopped and forgotten.
void ActivityPermits(){Setup();const auto a=Actor(0);assert(aimp::NpcReplicaGateAcquire(a));
    auto request=Request(0,5);
    assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr)&&originalCalls==0&&notifications==1&&R(request,12)==4);
    request=Request(0,5);
    {aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,request);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
    assert(originalCalls==1&&aimp::GateFind(a.body)->ownRequest==request&&aimp::NpcReplicaGateRead(a.body).permitted==1);
    Queue(0,request);assert(aimp::NpcReplicaGateOwned(a.body,a.id,a.generation)); // queued, before the manager recomputes its mode
    W(a.body,0x2CF0,5);assert(!aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));
    assert(aimp::NpcReplicaGateIdleOverride(P(debugNode),a.body)&&aimp::NpcReplicaGateAttackBlocked(a.body)); // still no autonomous AI
    auto other=Request(1,9);W(other,20,uint32_t(a.body+0x2CD0));
    {aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,other);assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(other),nullptr));}
    assert(originalCalls==1);
    Unqueue(0);W(a.body,0x2CF0,1);aimp::NpcReplicaGateForgetRequest(a.body,request);
    assert(aimp::NpcReplicaGateOwned(a.body,a.id,a.generation)&&aimp::GateFind(a.body)->ownRequest==0);
    for(unsigned wrong=0;wrong<2;++wrong){request=Request(0,5);
        if(wrong==0)W(request,0,uint32_t(aimp::gateBase+0xEB19AC)); // type5 through another request class
        if(wrong==1)W(request,16,3);                                  // activity vtable, another type
        {aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,request);assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
        assert(aimp::GateFind(a.body)->ownRequest==0&&originalCalls==1);
    }
    request=Request(0,5);W(request,20,uint32_t(Actor(1).body+0x2CD0)); // another actor's manager
    assert(!aimp::GateRequest(*aimp::GateFind(a.body),request));
}
void EightIndependentRequests(){Setup();
    for(unsigned i=0;i<9;++i){if(i==3)continue;const auto a=Actor(i);assert(aimp::NpcReplicaGateAcquire(a));
        const auto request=Request(i,i%2?9:4);
        {aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,request);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
        Queue(i,request);
    }
    assert(aimp::NpcReplicaGateRead().actors==8&&aimp::NpcReplicaGateRead().owned&&originalCalls==8);
    aimp::NpcReplicaGateForgetRequest(Actor(0).body,P(controls[0])+12);
    assert(!aimp::NpcReplicaGateOwned(Actor(0).body,Actor(0).id,testGeneration));
    for(unsigned i=1;i<9;++i)if(i!=3){const auto a=Actor(i);assert(aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));}
    aimp::NpcReplicaGateReset();assert(!aimp::NpcReplicaGateRead().active);
}
aimp::NpcPositionActor BootstrapActor(unsigned i){
    auto actor=Actor(bootstrapBodies[i]);actor.path=bootstrapRoster[i].path;actor.leaf=bootstrapRoster[i].leaf;actor.parent=bootstrapRoster[i].parent;return actor;
}
void BootstrapSetup(){
    Setup();aimp::Config::Get().npcHostRuns=false;memset(physical,0,sizeof(physical));
    memset(bootstrapOwner,0,sizeof(bootstrapOwner));memset(bootstrapContainer,0,sizeof(bootstrapContainer));
    memset(bootstrapTable,0,sizeof(bootstrapTable));memset(bootstrapNodes,0,sizeof(bootstrapNodes));
    memset(bootstrapRefs,0,sizeof(bootstrapRefs));memset(bootstrapChildren,0,sizeof(bootstrapChildren));
    W(aimp::gateBase,0x1354678,uint32_t(P(bootstrapOwner)));W(P(bootstrapOwner),0,uint32_t(P(bootstrapContainer)));
    W(P(bootstrapContainer),8,8);W(P(bootstrapContainer),12,uint32_t(P(bootstrapTable)));
    W(aimp::gateBase+0xFE1D2C,12,uint32_t(aimp::gateBase+0x561EF0));
    unsigned sorted[8]={0,1,2,3,4,5,6,7};
    std::sort(std::begin(sorted),std::end(sorted),[](unsigned a,unsigned b){return bootstrapRoster[a].parent<bootstrapRoster[b].parent;});
    for(unsigned i=0;i<8;++i){const auto& authored=bootstrapRoster[i];const auto body=BootstrapActor(i).body;
        W(body,0x54,authored.leaf);W(body,0x58,authored.parent);
        W(P(physical[bootstrapBodies[i]]),0,uint32_t(aimp::gateBase+0x1013974));
        for(unsigned n=0;n<6;++n){const auto node=P(bootstrapNodes[i][n]);
            W(node,0,uint32_t(aimp::gateBase+(n?0xFE1D2C:0xDD08D8)));W(node,12,authored.path.ids[5-n]);
            if(n<5){W(node,8,uint32_t(P(bootstrapRefs[i][n])));W(P(bootstrapRefs[i][n]),12,uint32_t(P(bootstrapNodes[i][n+1])));}
        }
        W(P(bootstrapAllocations[i]),12,uint32_t(P(bootstrapNodes[i][1])));
        W(P(bootstrapLeafAllocations[i]),12,uint32_t(P(bootstrapNodes[i][0])));
        W(P(bootstrapNodes[i][1]),0x2C,uint32_t(P(bootstrapChildren[i])));
        W(P(bootstrapChildren[i]),8,1);W(P(bootstrapChildren[i]),12,uint32_t(P(bootstrapChildItems[i])));
        W(P(bootstrapChildItems[i]),0,uint32_t(P(bootstrapLeafAllocations[i])));
        const unsigned row=sorted[i];W(P(bootstrapTable[i]),0,uint32_t(P(bootstrapAllocations[row])));W(P(bootstrapTable[i]),4,bootstrapRoster[row].parent);
    }
    // Keep the unrelated local player physical object valid as in Setup.
    W(P(physical[3]),0,uint32_t(aimp::gateBase+0x1013974));
}
aimp::NpcReplicaBootstrapKey BootstrapKey(bool client){return {101,202,303,9,testGeneration+1,client};}
void BootstrapResolveAll(){for(unsigned i=0;i<8;++i)aimp::NpcReplicaBootstrapActorPhase(BootstrapActor(i).body);}
void BootstrapArmingAndQuiescence(){
    BootstrapSetup();auto key=BootstrapKey(true),wrong=key;wrong.generation+=1;
    assert(!aimp::NpcReplicaBootstrapBegin(wrong));assert(aimp::NpcReplicaBootstrapBegin(key));
    const auto serial=aimp::bootstrap.serial;
    aimp::NpcReplicaBootstrapActorPhase(BootstrapActor(0).body);
    assert(!aimp::NpcReplicaGateRead().active); // Priming does not fence the old generation.
    ++testGeneration;const auto actor=BootstrapActor(0);const auto request=Request(bootstrapBodies[0]);Queue(bootstrapBodies[0],request);
    aimp::NpcReplicaBootstrapActorPhase(actor.body);
    auto gate=aimp::NpcReplicaGateRead(actor.body);assert(gate.active&&!gate.owned&&gate.quiescing==1);
    assert(aimp::NpcReplicaGateAttackBlocked(actor.body)&&aimp::NpcReplicaGateIdleOverride(P(debugNode),actor.body));
    assert(R(request,12)==0&&originalCalls==0&&notifications==0); // Existing work is not cancelled through guessed handles.
    Unqueue(bootstrapBodies[0]);assert(aimp::NpcReplicaGateOwned(actor.body,actor.id,actor.generation));
    assert(!aimp::bootstrap.phaseStarted&&aimp::bootstrap.actorSeen); // First actor is not world completion.
    assert(aimp::NpcReplicaBootstrapWorldReady(key));
    const auto started=aimp::bootstrap.observedAt;assert(aimp::bootstrap.phaseStarted);
    assert(aimp::NpcReplicaBootstrapBegin(key)&&aimp::bootstrap.serial==serial&&aimp::bootstrap.observedAt==started);
    wrong=key;++wrong.hostNonce;assert(!aimp::NpcReplicaBootstrapBegin(wrong)&&aimp::bootstrap.serial==serial);
    assert(aimp::NpcReplicaBootstrapMatches(key)&&!aimp::NpcReplicaBootstrapMatches(wrong));
    assert(!aimp::NpcReplicaBootstrapCancel(wrong)&&aimp::bootstrap.serial==serial);
    // A real native-player body and an authored-pair mismatch remain outside this lease.
    assert(!aimp::NpcReplicaGateAttackBlocked(Actor(3).body));
    const auto foreign=BootstrapActor(1);const auto parent=R(foreign.body,0x58);W(foreign.body,0x58,123);
    aimp::NpcReplicaBootstrapActorPhase(foreign.body);assert(!aimp::NpcReplicaGateAttackBlocked(foreign.body));
    auto foreignRequest=Request(bootstrapBodies[1]);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(foreignRequest),nullptr));
    assert(originalCalls==1&&notifications==0);W(foreign.body,0x58,parent);
    aimp::NpcReplicaGateRemove(actor.path);assert(aimp::NpcReplicaGateOwned(actor.body,actor.id,actor.generation));
    aimp::NpcReplicaGateReset();assert(aimp::NpcReplicaGateOwned(actor.body,actor.id,actor.generation));
    assert(aimp::NpcReplicaBootstrapCancel(key));assert(!aimp::NpcReplicaGateRead().active&&!aimp::NpcReplicaBootstrapRead().active);
    // Reset without an active bootstrap must never release an ordinary owner.
    assert(aimp::NpcReplicaGateAcquire(actor));aimp::NpcReplicaBootstrapReset();assert(aimp::NpcReplicaGateOwned(actor.body,actor.id,actor.generation));
}
void BootstrapClientTransfer(){
    BootstrapSetup();const auto key=BootstrapKey(true);assert(aimp::NpcReplicaBootstrapBegin(key));++testGeneration;BootstrapResolveAll();
    auto status=aimp::NpcReplicaBootstrapRead();assert(status.active&&status.held==8&&!status.adopted&&!status.ready);
    const auto serial=aimp::bootstrap.serial;aimp::GateRecord* records[8]{};
    for(unsigned i=0;i<8;++i){const auto actor=BootstrapActor(i);records[i]=aimp::GateFind(actor.body);assert(records[i]);
        assert(aimp::NpcReplicaGateAcquire(actor)&&aimp::GateFind(actor.body)==records[i]&&records[i]->bootstrap==serial);
        // Handoff changes ownership bookkeeping without letting autonomous work through.
        assert(aimp::NpcReplicaGateAttackBlocked(actor.body));const auto request=Request(bootstrapBodies[i]);
        assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));
    }
    assert(originalCalls==0&&notifications==8&&!aimp::NpcReplicaBootstrapRead().ready);
    assert(!aimp::NpcReplicaBootstrapCommit(key)); // Actor adoption cannot fabricate WorldReady.
    assert(aimp::NpcReplicaBootstrapWorldReady(key)&&aimp::NpcReplicaBootstrapRead().ready);
    // A first-handshake/channel reset returns these very records to the load
    // lease. Normal replica admission can adopt them again without an AI gap.
    aimp::NpcReplicaGateReset();status=aimp::NpcReplicaBootstrapRead();assert(status.held==8&&!status.adopted&&!status.ready);
    for(unsigned i=0;i<8;++i){const auto actor=BootstrapActor(i);assert(aimp::NpcReplicaGateAttackBlocked(actor.body));
        assert(aimp::NpcReplicaGateAcquire(actor)&&aimp::GateFind(actor.body)==records[i]);}
    auto wrong=key;++wrong.sequence;assert(!aimp::NpcReplicaBootstrapCommit(wrong)&&aimp::NpcReplicaGateRead().actors==8);
    assert(aimp::NpcReplicaBootstrapCommit(key)&&aimp::NpcReplicaBootstrapCommit(key));
    assert(aimp::NpcReplicaBootstrapRead().committed&&aimp::NpcReplicaGateRead().actors==8);
    aimp::NpcReplicaBootstrapReset();assert(aimp::NpcReplicaGateRead().actors==8);
    for(unsigned i=0;i<8;++i){const auto actor=BootstrapActor(i);assert(aimp::GateFind(actor.body)==records[i]&&!records[i]->bootstrap);
        assert(aimp::NpcReplicaGateOwned(actor.body,actor.id,actor.generation));aimp::NpcReplicaGateRemove(actor.path);}
    assert(!aimp::NpcReplicaGateRead().active);
}
void BootstrapHostCommit(){
    BootstrapSetup();const auto key=BootstrapKey(false);assert(aimp::NpcReplicaBootstrapBegin(key));++testGeneration;BootstrapResolveAll();
    assert(aimp::NpcReplicaBootstrapWorldReady(key));
    const auto status=aimp::NpcReplicaBootstrapRead();assert(status.ready&&status.held==8&&!status.adopted);
    assert(!aimp::NpcReplicaGateAcquire(BootstrapActor(0))); // Host provisional hold cannot become a client replica.
    auto wrong=key;++wrong.clientNonce;assert(!aimp::NpcReplicaBootstrapCommit(wrong)&&aimp::NpcReplicaGateRead().actors==8);
    assert(aimp::NpcReplicaBootstrapCommit(key)&&!aimp::NpcReplicaGateRead().active);
    BootstrapResolveAll();assert(!aimp::NpcReplicaGateRead().active); // Committed host cannot silently rearm.
    assert(aimp::NpcReplicaBootstrapRead().committed&&!aimp::NpcReplicaBootstrapRead().held);
    const auto request=Request(bootstrapBodies[0]);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));
    assert(originalCalls==1&&!notifications);
}
void BootstrapFaultAndExactCleanup(){
    BootstrapSetup();const auto key=BootstrapKey(true);assert(aimp::NpcReplicaBootstrapBegin(key));++testGeneration;BootstrapResolveAll();
    const auto adopted=BootstrapActor(0);assert(aimp::NpcReplicaGateAcquire(adopted));
    assert(aimp::NpcReplicaBootstrapWorldReady(key));
    bootstrapClock+=aimp::BootstrapTimeoutMs+1;
    const auto expiredAt=aimp::bootstrap.observedAt;assert(aimp::NpcReplicaBootstrapBegin(key)&&aimp::bootstrap.observedAt==expiredAt);
    auto status=aimp::NpcReplicaBootstrapRead();assert(status.failed&&!status.ready&&!strcmp(status.state,"bootstrap_native_admission_timeout"));
    const auto failure=status.firstFailure;
    assert(failure.retained&&failure.worldReady&&failure.key==key&&failure.held==8&&failure.adopted==1&&failure.failedAt==bootstrapClock);
    assert(!aimp::NpcReplicaBootstrapBegin(key)&&!aimp::NpcReplicaBootstrapCommit(key));
    BootstrapResolveAll();assert(aimp::NpcReplicaGateRead().actors==1&&aimp::NpcReplicaGateOwned(adopted.body,adopted.id,adopted.generation));
    // Failure releases only provisional records; native replicas keep the
    // exact gate until their existing request cleanup retires it.
    aimp::NpcReplicaBootstrapReset();assert(aimp::NpcReplicaGateRead().actors==1);aimp::NpcReplicaGateRemove(adopted.path);assert(!aimp::NpcReplicaGateRead().active);
    status=aimp::NpcReplicaBootstrapRead();assert(!status.active&&!status.failed&&status.firstFailure.key==key&&status.firstFailure.failedAt==failure.failedAt);
    assert(aimp::NpcBootstrapDiagnostics(status).find("bootstrap_native_admission_timeout")!=std::string::npos);
    auto next=key;++next.sequence;assert(aimp::NpcReplicaBootstrapBegin(next));
    assert(!aimp::NpcReplicaBootstrapRead().firstFailure.retained);assert(aimp::NpcReplicaBootstrapCancel(next));
    BootstrapSetup();const auto replacementKey=BootstrapKey(false);assert(aimp::NpcReplicaBootstrapBegin(replacementKey));++testGeneration;
    const auto original=BootstrapActor(0);aimp::NpcReplicaBootstrapActorPhase(original.body);const auto oldLink=R(original.body,0x7C8);
    // One actor that is another one now is let go; it no longer ends the admission (joinable_policy.h).
    W(original.body,0x7C8,999);status=aimp::NpcReplicaBootstrapRead();assert(status.active&&!status.failed&&!status.held);
    assert(R(original.body,0x7C8)==999&&!originalCalls&&!notifications);W(original.body,0x7C8,oldLink);
    assert(aimp::NpcReplicaBootstrapBegin(replacementKey));
    // What the last session left: a latched script reference is forgotten once no admission is under way.
    aimp::NpcReplicaScriptsTwinQuarantine();aimp::NpcReplicaScriptsForget();assert(aimp::NpcReplicaScriptsQuarantined());
    aimp::NpcReplicaBootstrapReset();assert(!aimp::NpcReplicaBootstrapRead().active&&R(original.body,0x7C8)==oldLink);
    assert(!aimp::NpcReplicaBootstrapBegin(replacementKey));aimp::NpcReplicaScriptsForget();
    assert(!aimp::NpcReplicaScriptsQuarantined()&&aimp::NpcReplicaBootstrapScriptsIdle()&&aimp::NpcReplicaBootstrapBegin(replacementKey));aimp::NpcReplicaBootstrapReset();
}
void BootstrapWorldPhase(){
    BootstrapSetup();const auto key=BootstrapKey(false);assert(aimp::NpcReplicaBootstrapBegin(key));
    auto wrong=key;++wrong.sequence;
    assert(!aimp::NpcReplicaBootstrapWorldReady(key)&&!worldReadyCalls); // Old generation.
    ++testGeneration;BootstrapResolveAll();testWorldReady=false;
    bootstrapClock+=20000; // The real loader can outlive the admission window.
    assert(!aimp::NpcReplicaBootstrapRead().failed&&aimp::NpcReplicaGateRead().actors==8);
    assert(!aimp::NpcReplicaBootstrapWorldReady(wrong)&&!worldReadyCalls);
    assert(!aimp::NpcReplicaBootstrapWorldReady(key)&&worldReadyCalls==1);
    assert(!aimp::NpcReplicaBootstrapRead().ready&&!aimp::NpcReplicaBootstrapCommit(key));
    testWorldReady=true;assert(aimp::NpcReplicaBootstrapWorldReady(key));const auto readyAt=bootstrapClock;
    const auto calls=worldReadyCalls;bootstrapClock+=1000;testWorldReady=false;
    assert(aimp::NpcReplicaBootstrapWorldReady(key)&&aimp::NpcReplicaBootstrapRead().worldReadyAt==readyAt&&worldReadyCalls==calls);
    assert(aimp::NpcReplicaBootstrapCancel(key));
    // A missing WorldReady caller cannot hold actors or references forever,
    // including before the generation changes and across GetTickCount wrap.
    BootstrapSetup();bootstrapClock=0xfffffff0u;auto loading=BootstrapKey(false);
    assert(aimp::NpcReplicaBootstrapBegin(loading));bootstrapClock+=aimp::BootstrapLoadTimeoutMs+1;
    auto s=aimp::NpcReplicaBootstrapRead();assert(s.failed&&!strcmp(s.state,"bootstrap_world_ready_timeout"));
    assert(s.firstFailure.key==loading&&!s.firstFailure.worldReady&&!worldReadyCalls);
    assert(aimp::NpcReplicaBootstrapCancel(loading));assert(aimp::NpcReplicaBootstrapRead().firstFailure.retained);
    BootstrapSetup();const auto replaced=BootstrapKey(false);assert(aimp::NpcReplicaBootstrapBegin(replaced));++testGeneration;
    BootstrapResolveAll();assert(aimp::NpcReplicaBootstrapWorldReady(replaced));++testGeneration;
    assert(aimp::NpcReplicaBootstrapRead().failed&&!aimp::NpcReplicaBootstrapWorldReady(replaced));
    BootstrapSetup();const auto busy=BootstrapKey(false);assert(aimp::NpcReplicaBootstrapBegin(busy));++testGeneration;
    W(BootstrapActor(0).body,0x2CF0,5);BootstrapResolveAll();
    assert(aimp::NpcReplicaBootstrapWorldReady(busy));s=aimp::NpcReplicaBootstrapRead();
    // The host never waits for a record busy with authored work: a mission
    // spawn arrives with its script tasks queued and the host is the authority.
    assert(s.worldReady&&s.held==7&&s.expected==8&&s.ready&&aimp::NpcReplicaBootstrapCommit(busy));
    // A client waits until every record moved to the replica adapter.
    BootstrapSetup();const auto replica=BootstrapKey(true);assert(aimp::NpcReplicaBootstrapBegin(replica));++testGeneration;
    BootstrapResolveAll();for(unsigned i=1;i<8;++i)aimp::NpcReplicaGateAcquire(BootstrapActor(i));
    assert(aimp::NpcReplicaBootstrapWorldReady(replica));s=aimp::NpcReplicaBootstrapRead();
    assert(s.worldReady&&s.expected==8&&s.adopted==7&&!s.ready&&!aimp::NpcReplicaBootstrapCommit(replica));
    bootstrapClock+=aimp::BootstrapStragglerMs;assert(!aimp::NpcReplicaBootstrapRead().ready);
    bootstrapClock+=1;assert(aimp::NpcReplicaBootstrapRead().ready);   // the eighth is nobody's to wait for any longer
    bootstrapClock+=aimp::BootstrapTimeoutMs+1;s=aimp::NpcReplicaBootstrapRead();
    assert(s.failed&&s.firstFailure.adopted==7&&s.firstFailure.actor.id==BootstrapActor(0).id);
    assert(aimp::NpcReplicaBootstrapCancel(replica));
    assert(aimp::NpcReplicaBootstrapRead().firstFailure.failedAt==s.firstFailure.failedAt);
}
unsigned char scriptAllocation[16],scriptEntity[128],scriptTarget[16],scriptMessages[33][16];
uintptr_t scriptSelectedBody=0;unsigned scriptStarts=0,scriptResolves=0;bool scriptRetainFails=false;
std::map<uintptr_t,int> scriptReferences;
void* __fastcall AssignScript(void* to,void*,const void* from){
    auto& old=*reinterpret_cast<uintptr_t*>(to);const auto next=*reinterpret_cast<const uintptr_t*>(from);
    if(next&&scriptRetainFails)return to;
    if(next)++scriptReferences[next];if(old){assert(scriptReferences[old]>0);
        if(old!=P(scriptTarget))assert(!aimp::NpcReplicaBootstrapScriptsIdle());
        --scriptReferences[old];}old=next;return to;
}
uintptr_t* __fastcall ResolveScript(void*,void*,uintptr_t* out,void*,void*){
    ++scriptResolves;*out=P(scriptTarget);++scriptReferences[*out];return out;
}
uintptr_t __cdecl ScriptBody(void* ref){assert(*reinterpret_cast<uintptr_t*>(ref)==P(scriptTarget)&&scriptReferences[P(scriptTarget)]>0);return scriptSelectedBody;}
bool __fastcall StartScript(void* self,void*,void* handle,void* trigger){
    assert(P(self)==P(scriptEntity)+0x20&&R(P(handle),0)==P(scriptAllocation)&&R(P(trigger),0));
    assert(scriptReferences[P(scriptAllocation)]>0&&scriptReferences[R(P(trigger),0)]>0);
    assert(!aimp::NpcReplicaBootstrapScriptsIdle()); // Retained native call remains in flight after queue removal.
    assert(aimp::NpcReplicaBootstrapRead().committed); // Native reentry: gate lock is not held.
    ++scriptStarts;return true;
}
void ScriptSetup(bool client){
    BootstrapSetup();scriptStarts=scriptResolves=0;scriptRetainFails=false;scriptReferences.clear();
    memset(scriptAllocation,0,sizeof(scriptAllocation));memset(scriptEntity,0,sizeof(scriptEntity));
    W(P(scriptAllocation),12,uint32_t(P(scriptEntity)));W(P(scriptEntity),0x20,uint32_t(aimp::gateBase+0xE34960));
    aimp::scriptResolve=reinterpret_cast<aimp::ScriptResolve>(&ResolveScript);aimp::scriptBody=&ScriptBody;
    aimp::scriptEntityAssign=aimp::scriptTriggerAssign=reinterpret_cast<aimp::ScriptAssign>(&AssignScript);
    aimp::scriptOriginal=reinterpret_cast<aimp::NpcReplicaScriptStart>(&StartScript);
    const auto key=BootstrapKey(client);assert(aimp::NpcReplicaBootstrapBegin(key));++testGeneration;
    scriptSelectedBody=BootstrapActor(0).body;
}
bool ScriptCall(unsigned message=0){uintptr_t handle=P(scriptAllocation),trigger=P(scriptMessages[message]);bool result=false;
    // Trigger names the unrelated local player. The guard must use the native
    // explicit-target resolver, rather than infer this participant.
    W(trigger,8,uint32_t(Actor(3).body));
    const bool handled=aimp::NpcReplicaBootstrapScriptStart(scriptEntity+0x20,&handle,&trigger,result);
    assert(handle==P(scriptAllocation)&&trigger==P(scriptMessages[message]));return handled&&result;
}
void ScriptNoReferences(){for(const auto& entry:scriptReferences)assert(entry.second==0);}
// Any number of NPCs, any species: the client releases records the host's
// roster does not name; they never re-enter the lease, and admission counts
// only the rest. Zero NPCs is a valid admission.
void BootstrapVariableRoster(){
    BootstrapSetup();const auto key=BootstrapKey(true);assert(aimp::NpcReplicaBootstrapBegin(key));++testGeneration;
    BootstrapResolveAll();for(unsigned i=0;i<7;++i)assert(aimp::NpcReplicaGateAcquire(BootstrapActor(i)));
    assert(aimp::NpcReplicaBootstrapWorldReady(key)&&!aimp::NpcReplicaBootstrapRead().ready);
    const auto local=BootstrapActor(7);assert(aimp::NpcReplicaBootstrapRelease(local.path));
    auto s=aimp::NpcReplicaBootstrapRead();assert(s.expected==7&&s.adopted==7&&s.ready&&!aimp::GateFind(local.body));
    aimp::NpcReplicaBootstrapActorPhase(local.body);assert(!aimp::GateFind(local.body)&&aimp::NpcReplicaBootstrapRead().expected==7);
    assert(aimp::NpcReplicaBootstrapCommit(key)&&!aimp::NpcReplicaBootstrapRelease(BootstrapActor(0).path)); // only before commit
    aimp::NpcReplicaBootstrapReset();for(unsigned i=0;i<7;++i)aimp::NpcReplicaGateRemove(BootstrapActor(i).path);
    // A species the generic binder does not hold (a player-kind body) never
    // enters the lease; the Alien (kind 1, generic) does.
    BootstrapSetup();const auto hostKey=BootstrapKey(false);assert(aimp::NpcReplicaBootstrapBegin(hostKey));++testGeneration;
    W(P(profiles[bootstrapBodies[0]]),4,0);BootstrapResolveAll();
    s=aimp::NpcReplicaBootstrapRead();assert(s.expected==7&&!aimp::GateFind(BootstrapActor(0).body));
    BootstrapSetup();const auto alienKey=BootstrapKey(false);assert(aimp::NpcReplicaBootstrapBegin(alienKey));++testGeneration;
    W(P(profiles[bootstrapBodies[0]]),4,1);BootstrapResolveAll();
    s=aimp::NpcReplicaBootstrapRead();assert(s.expected==8&&aimp::GateFind(BootstrapActor(0).body));
    // Zero NPCs: world ready alone admits.
    BootstrapSetup();const auto empty=BootstrapKey(true);assert(aimp::NpcReplicaBootstrapBegin(empty));++testGeneration;
    assert(aimp::NpcReplicaBootstrapWorldReady(empty));s=aimp::NpcReplicaBootstrapRead();
    assert(s.expected==0&&s.ready&&aimp::NpcReplicaBootstrapCommit(empty));aimp::NpcReplicaBootstrapReset();
    // The client lease identifies a replica process only for its own loaded world.
    BootstrapSetup();const auto lease=BootstrapKey(true);assert(aimp::NpcReplicaBootstrapBegin(lease));
    assert(!aimp::NpcReplicaBootstrapClient());++testGeneration;assert(aimp::NpcReplicaBootstrapClient());
    assert(aimp::NpcReplicaBootstrapCancel(lease)&&!aimp::NpcReplicaBootstrapClient());
    const auto hostLease=BootstrapKey(false);assert(aimp::NpcReplicaBootstrapBegin(hostLease));++testGeneration;
    assert(!aimp::NpcReplicaBootstrapClient());assert(aimp::NpcReplicaBootstrapCancel(hostLease));
}
void ScriptedAdmission(){
    ScriptSetup(false);const auto key=aimp::bootstrap.key;
    assert(ScriptCall()&&scriptStarts==0&&aimp::scriptPending==1&&aimp::scriptDeferred==1);
    assert(ScriptCall()&&aimp::scriptPending==1&&aimp::scriptDeferred==1);
    assert(aimp::NpcReplicaBootstrapBegin(key));
    aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,manager,0);assert(!scriptStarts&&aimp::scriptPending==1);
    // A retained early native callback stays deferred for the load phase;
    // entering WorldReady does not itself run or complete authored work.
    bootstrapClock+=20000;aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,manager,0);
    assert(!scriptStarts&&aimp::scriptPending==1&&!aimp::NpcReplicaBootstrapRead().failed);
    BootstrapResolveAll();assert(aimp::NpcReplicaBootstrapWorldReady(key));assert(aimp::NpcReplicaBootstrapCommit(key));
    aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,manager,1);assert(!scriptStarts);
    aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,world,0);assert(!scriptStarts);
    aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,manager,0);
    assert(scriptStarts==1&&aimp::scriptResumed==1&&aimp::scriptReleased==1&&aimp::NpcReplicaBootstrapScriptsIdle());ScriptNoReferences();
    aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,manager,0);assert(scriptStarts==1);
    auto status=aimp::NpcReplicaBootstrapRead();assert(status.scriptActor.body==scriptSelectedBody&&status.scriptVisits==2);

    ScriptSetup(true);const auto client=aimp::bootstrap.key;
    W(P(manager),0x84,0); // Authored actor precedes the native local-player registry.
    assert(!ScriptCall()&&aimp::scriptDiscarded==1&&!aimp::scriptPending&&!scriptStarts);
    assert(!aimp::NpcReplicaGateRead().actors&&!aimp::NpcReplicaBootstrapRead().failed);
    W(P(manager),0x84,1);BootstrapResolveAll();
    for(unsigned i=0;i<8;++i)assert(aimp::NpcReplicaGateAcquire(BootstrapActor(i)));
    assert(aimp::NpcReplicaBootstrapWorldReady(client));assert(aimp::NpcReplicaBootstrapCommit(client));assert(!ScriptCall()&&aimp::scriptDiscarded==2);
    aimp::NpcReplicaBootstrapReset();assert(!ScriptCall()&&aimp::scriptDiscarded==3);
    aimp::NpcReplicaGateRemove(BootstrapActor(0).path);const auto visits=aimp::scriptVisits.load();
    assert(!ScriptCall()&&aimp::scriptVisits==visits); // Normal release restores authored admission.
    scriptSelectedBody=Actor(3).body;assert(!ScriptCall()&&aimp::scriptVisits==visits);
    scriptSelectedBody=BootstrapActor(1).body;W(P(scriptEntity),0x20,uint32_t(aimp::gateBase+0xE32EE8));
    assert(!ScriptCall()&&aimp::scriptVisits==visits); // CMD_Die is not PlayAnimation.
    assert(!scriptStarts);ScriptNoReferences();

    ScriptSetup(false);W(P(wrappers[bootstrapBodies[0]]),16,0);
    assert(!ScriptCall()&&aimp::scriptRefused==1&&aimp::NpcReplicaBootstrapRead().failed&&!scriptStarts&&!aimp::scriptPending);
    assert(!strcmp(aimp::NpcReplicaBootstrapRead().state,"bootstrap_script_target_not_initialized"));ScriptNoReferences();
}
// [net] npc_host_runs: the host's characters begin what their level tells them at once, and an admission that ends early takes nothing from them.
void HostRuns(){
    for(const bool on:{true,false}){
        ScriptSetup(false);aimp::NpcReplicaBootstrapReset();--testGeneration;aimp::Config::Get().npcHostRuns=on;
        const auto key=BootstrapKey(false);assert(aimp::NpcReplicaBootstrapBegin(key));++testGeneration;
        assert(ScriptCall()==!on&&aimp::scriptPending==(on?0u:1u)&&aimp::scriptVisits==(on?0u:1u));
        BootstrapResolveAll();assert(!!aimp::GateFind(BootstrapActor(0).body)==!on);
        if(on)assert(aimp::NpcReplicaBootstrapWorldReady(key)&&aimp::NpcReplicaBootstrapRead().ready&&aimp::NpcReplicaBootstrapCommit(key));
        aimp::NpcReplicaBootstrapReset();assert(aimp::NpcReplicaBootstrapScriptsIdle()&&aimp::scriptDiscarded==(on?0u:1u)&&!scriptStarts);ScriptNoReferences();
        // The friend's machine: its replicas wait for the host with either setting.
        ScriptSetup(true);aimp::Config::Get().npcHostRuns=on;assert(!ScriptCall()&&aimp::scriptDiscarded==1);aimp::NpcReplicaBootstrapReset();
    }
}
// A character made for a scene, without steering (HAB_AIRPORT crowbar_corpse): on the friend's machine its own script is not declined.
void CutsceneActor(){
    for(const bool on:{true,false}){
        ScriptSetup(true);aimp::Config::Get().npcCutsceneActors=on;const auto body=BootstrapActor(0).body;W(body,0x42A8,0);W(body,0x42AC,0);
        assert(!ScriptCall()&&aimp::scriptDiscarded==(on?0u:1u)&&!aimp::scriptPending);
        BootstrapResolveAll();for(unsigned i=on?1:0;i<8;++i)assert(aimp::NpcReplicaGateAcquire(BootstrapActor(i)));
        assert(aimp::NpcReplicaBootstrapWorldReady(aimp::bootstrap.key)&&aimp::NpcReplicaBootstrapCommit(aimp::bootstrap.key));   // and it is not waited for
        aimp::NpcReplicaBootstrapReset();
    }
    aimp::Config::Get().npcCutsceneActors=true;
    Setup();const auto a=Actor(0),b=Actor(1);assert(aimp::NpcReplicaGateAcquire(a)&&aimp::NpcReplicaGateAcquire(b));W(a.body,0x42A8,0);W(a.body,0x42AC,0);
    assert(aimp::GateSubmitHook(reinterpret_cast<void*>(Request(0)),nullptr)&&originalCalls==1);
    assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(Request(1)),nullptr)&&originalCalls==1);      // everyone else's stays the host's
    aimp::NpcReplicaGateReset();
}
// The engine's cancel of one request (283DB0 -> 2838D0): it leaves the list.
unsigned stops=0;uintptr_t stopped=0;
void __fastcall Stop(void* request,void*){++stops;stopped=P(request);assert(TryAcquireSRWLockExclusive(&aimp::gateMutex));ReleaseSRWLockExclusive(&aimp::gateMutex);
    for(unsigned i=0;i<9;++i)if(R(P(bodies[i]),0x2CD8)&&R(P(nodes[i][0]),8)==uint32_t(P(request)))Unqueue(i);}
// A movement request reached the body before its record existed; the replica was refused 2393 times.
void ForeignRequests(){
    Setup();stops=0;aimp::gateStop=reinterpret_cast<aimp::GateStop>(&Stop);const auto a=Actor(0),b=Actor(1);
    const uint32_t pairs[][2]={{100,200}};   // Setup: body i has the pair 100+i, 200+i
    heldBody=a.body;                         // passive from its first AI phase (npc_ownership.cpp), with or without a record here
    // Nobody expected (the host, a client-only NPC): as before.
    assert(aimp::GateSubmitHook(reinterpret_cast<void*>(Request(0)),nullptr)&&originalCalls==1);
    aimp::NpcReplicaGateExpect(pairs,1);auto request=Request(0);const auto early=aimp::NpcReplicaGateRead().early;
    assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr)&&originalCalls==1&&R(request,12)==4);
    assert(aimp::GateSubmitHook(reinterpret_cast<void*>(Request(1)),nullptr)&&originalCalls==2);              // not of the host's roster
    assert(aimp::GateSubmitHook(reinterpret_cast<void*>(Request(0,3)),nullptr)&&aimp::GateSubmitHook(reinterpret_cast<void*>(Request(0,10)),nullptr)&&originalCalls==4);
    assert(aimp::NpcReplicaGateRead().early==early+1);
    // A record of the character that had this address before does not let it through either.
    assert(aimp::NpcReplicaGateAcquire(a));W(a.body,0x50,99);W(P(executors[0]),16,99);
    assert(!aimp::GateSubmitHook(reinterpret_cast<void*>(Request(0)),nullptr)&&originalCalls==4&&!aimp::GateFind(a.body));
    W(a.body,0x42A8,0);W(a.body,0x42AC,0);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(Request(0)),nullptr)&&originalCalls==5);   // made for a scene: its script's
    ++testGeneration;W(a.body,0x42A8,1);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(Request(0)),nullptr)&&originalCalls==6);     // another world's roster
    // It was there first: it may end by itself for ForeignMs, then it is ended in the body's own phase, and the replica begins.
    for(unsigned type:{9u,1u,6u}){Setup();stops=0;request=Request(0);W(request,16,type);Queue(0,request);
        aimp::NpcReplicaBootstrapActorPhase(a.body);assert(!stops);                                           // nobody has asked for the body yet
        assert(!aimp::NpcReplicaGateAcquire(a));bootstrapClock+=aimp::ForeignMs-1;aimp::NpcReplicaBootstrapActorPhase(a.body);assert(!stops&&!aimp::NpcReplicaGateAcquire(a));
        bootstrapClock+=1;aimp::NpcReplicaBootstrapActorPhase(b.body);assert(!stops);aimp::NpcReplicaBootstrapActorPhase(a.body);
        assert(stops==1&&stopped==request&&aimp::NpcReplicaGateAcquire(a)&&aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));
        bootstrapClock+=5000;aimp::NpcReplicaBootstrapActorPhase(a.body);assert(stops==1);}
    // The replica's own request is no foreign one.
    Setup();stops=0;assert(aimp::NpcReplicaGateAcquire(a));request=Request(0);
    {aimp::NpcReplicaGatePermit permit(a.body,a.id,a.generation,request);assert(aimp::GateSubmitHook(reinterpret_cast<void*>(request),nullptr));}
    Queue(0,request);aimp::NpcReplicaGateTakeOver(a,true);bootstrapClock+=1000;aimp::NpcReplicaBootstrapActorPhase(a.body);assert(!stops&&aimp::NpcReplicaGateOwned(a.body,a.id,a.generation));
    // An authored activity is left alone until the takeover says that it is not the host's scene.
    Setup();stops=0;request=Request(0,5);Queue(0,request);W(a.body,0x2CF0,5);assert(!aimp::NpcReplicaGateAcquire(a));bootstrapClock+=5000;
    aimp::NpcReplicaBootstrapActorPhase(a.body);assert(!stops);aimp::NpcReplicaGateTakeOver(a,false);aimp::NpcReplicaBootstrapActorPhase(a.body);assert(!stops);
    char text[96];assert(aimp::NpcReplicaGateDescribe(a.body,text,sizeof(text))&&!strcmp(text,"mode 5 requests 5/0|"));
    aimp::NpcReplicaGateTakeOver(a,true);aimp::NpcReplicaBootstrapActorPhase(a.body);assert(stops==1);
    W(a.body,0x2CF0,1);assert(aimp::NpcReplicaGateAcquire(a)&&!aimp::NpcReplicaGateDescribe(a.body,text,sizeof(text))&&!strcmp(text,"mode 1 requests |"));
    // Taking over drops the records of other lives of the pair and of the address, and one of a lease that is over.
    Setup();assert(aimp::NpcReplicaGateAcquire(a)&&aimp::NpcReplicaGateAcquire(b));auto other=b;other.path=a.path;aimp::NpcReplicaGateTakeOver(other,false);
    assert(!aimp::GateFind(a.body)&&!aimp::GateFind(b.body)&&aimp::NpcReplicaGateAcquire(b));
    aimp::GateFind(b.body)->bootstrap=77;assert(!aimp::NpcReplicaGateAcquire(b));aimp::NpcReplicaGateTakeOver(b,false);assert(aimp::NpcReplicaGateAcquire(b));
    aimp::NpcReplicaGateExpect(nullptr,0);aimp::NpcReplicaGateReset();aimp::gateStop=nullptr;heldBody=0;
}
void ScriptedRetirement(){
    ScriptSetup(false);const auto key=aimp::bootstrap.key;assert(ScriptCall());
    auto foreign=key;++foreign.hostNonce;assert(!aimp::NpcReplicaBootstrapCancel(foreign)&&aimp::scriptPending==1);
    assert(aimp::NpcReplicaBootstrapCancel(key)&&!aimp::scriptPending&&!scriptStarts);ScriptNoReferences();

    ScriptSetup(false);assert(ScriptCall());BootstrapResolveAll();assert(aimp::NpcReplicaBootstrapWorldReady(aimp::bootstrap.key));assert(aimp::NpcReplicaBootstrapCommit(aimp::bootstrap.key));
    scriptSelectedBody=BootstrapActor(1).body;aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,manager,0);
    assert(!scriptStarts&&!aimp::scriptPending&&aimp::NpcReplicaBootstrapRead().failed);ScriptNoReferences();

    ScriptSetup(false);assert(ScriptCall());assert(aimp::NpcReplicaBootstrapWorldReady(aimp::bootstrap.key));bootstrapClock+=aimp::BootstrapTimeoutMs+1;
    aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,manager,0);
    assert(!scriptStarts&&!aimp::scriptPending&&aimp::NpcReplicaBootstrapRead().failed);ScriptNoReferences();

    ScriptSetup(false);assert(ScriptCall());bootstrapClock+=aimp::BootstrapLoadTimeoutMs+1;
    aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,manager,0);
    assert(!scriptStarts&&!aimp::scriptPending&&aimp::NpcReplicaBootstrapRead().firstFailure.retained);
    assert(!strcmp(aimp::NpcReplicaBootstrapRead().state,"bootstrap_world_ready_timeout"));ScriptNoReferences();

    ScriptSetup(false);for(unsigned i=0;i<32;++i)assert(ScriptCall(i));
    assert(!ScriptCall(32)&&aimp::scriptPending==32&&aimp::scriptRefused==1);
    aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,manager,0);
    assert(!scriptStarts&&!aimp::scriptPending&&aimp::scriptReleased==32);ScriptNoReferences();

    ScriptSetup(false);assert(ScriptCall());++testGeneration;
    aimp::NpcReplicaBootstrapScriptPhase(aimp::gateBase,manager,0);
    assert(!scriptStarts&&aimp::scriptPending==1&&aimp::scriptQuarantined&&!aimp::NpcReplicaBootstrapScriptsIdle());
    assert(scriptReferences[P(scriptAllocation)]==1&&scriptReferences[P(scriptMessages[0])]==1);
    aimp::NpcReplicaBootstrapReset();assert(aimp::scriptPending==1&&aimp::scriptQuarantined); // No old-world destructor.
    ScriptSetup(false);scriptRetainFails=true;assert(!ScriptCall()&&aimp::scriptRefused==1&&aimp::scriptQuarantined&&!scriptStarts);
}
}
DWORD BootstrapTestNow(){return bootstrapClock;}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return testGeneration;}
bool CheckpointWorldReady(uint32_t generation){
    const auto section=reinterpret_cast<CRITICAL_SECTION*>(gateBase+0x134EF48);
    assert(section->OwningThread==reinterpret_cast<HANDLE>(uintptr_t(GetCurrentThreadId())));
    assert(TryAcquireSRWLockExclusive(&gateMutex));ReleaseSRWLockExclusive(&gateMutex);
    ++worldReadyCalls;return generation==testGeneration&&testWorldReady;
}
void LogWrite(const char*,const char*,...){}
Config& Config::Get(){static Config config;return config;}
bool HookFunction(void*,void*,void**){return false;}
bool NpcOwnershipHeld(uintptr_t body){return body&&body==heldBody;}
// No replicated hiding kill in this fixture: its action-18 control is never admitted.
bool PlayerHidingKillNativeControlAllowed(uintptr_t){return false;}
void AlienReplicaOwnerSetRequestHook(bool installed){assert(!installed);}
void AlienReplicaOwnerRequestRefusalFailed(uintptr_t){assert(false&&"Alien native owner is unavailable in the Android fixture");}
bool AlienReplicaOwnerRequestAllowed(uintptr_t request){
    const auto nativeManager=R(request,20),body=R(nativeManager,0);
    bool known=false;for(auto& candidate:bodies)known=known||body==P(candidate);
    assert(known&&nativeManager==body+0x2CD0);
    if(!known||nativeManager!=body+0x2CD0)return false;
    const bool nonAlien=R(R(body,0x64),4)!=1;
    assert(nonAlien&&"Alien request application must use its own native-owner fixture");
    return nonAlien;
}
}
int main(){Ownership();NativeSubmission();PassiveReplica();ForeignRequests();HostRuns();CutsceneActor();Quiescing();Replacements();NativeFault();AlienIsolation();HeadingPermits();ActivityPermits();EightIndependentRequests();BootstrapArmingAndQuiescence();BootstrapClientTransfer();BootstrapHostCommit();BootstrapFaultAndExactCleanup();BootstrapWorldPhase();BootstrapVariableRoster();ScriptedAdmission();ScriptedRetirement();std::puts("npc_replica_ai: exact gates, WorldReady admission, retained failures, scripted start and reference retirement PASS (native readiness/references/start doubled)");}
