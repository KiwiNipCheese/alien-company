// Exercises production queue/ownership/cleanup logic against owned fake memory.
// No game process or native engine implementation is invoked.
#include "game/clone_walk.cpp"
#include <cassert>
#include <cstdio>
namespace aimp {void LogWrite(const char*,const char*,...) {} bool HookFunction(void*,void*,void**){return false;}}
namespace aimp {void GamepadDemoInstall(){} void GamepadDemoTick(uintptr_t){} void CloneStanceInstall(uintptr_t){} void CloneStanceTick(uintptr_t){} void CloneStancePoll(){}}
namespace aimp {
NpcIdleSnapshot fakeIdle;NpcLiveSnapshot fakeObserver;uint32_t fakeGeneration=1;
NpcIdleSnapshot NpcIdleRead(){return fakeIdle;}
NpcLiveSnapshot NpcLiveRead(){return fakeObserver;}
uint32_t CharacterSpawnGeneration(){return fakeGeneration;}
}
namespace {
alignas(16) unsigned char table[18*0xB0],player[0x4300],body[0x4300],steering[0x200],playerSteering[0x200],allocation[0x48];
int creates=0,submits=0,stops=0,releases=0,forwards=0;
bool focus=true,acceptSubmission=true;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(void* p,size_t off,uint32_t value){memcpy(static_cast<unsigned char*>(p)+off,&value,4);}
bool Focus(){return focus;}
void __fastcall OriginalScheduler(void* component,void*){assert(component==body+0x2CD0);++forwards;}
aimp::Handle* __fastcall Create(void* owner,void*,aimp::Handle* out){
    assert(owner==body+0x2CD0);++creates;
    memset(allocation,0,sizeof(allocation));
    W(allocation,0,aimp::base+0xEC23C0);W(allocation,4,1);
    W(allocation,0xC,aimp::base+0xEB19AC);W(allocation,0xC+0x10,9);W(allocation,0xC+0x14,P(owner));
    *out={static_cast<uint32_t>(P(allocation+0xC)),static_cast<uint32_t>(P(allocation))};return out;
}
bool __fastcall Submit(void* request,void*){
    assert(request==allocation+0xC);++submits;
    assert(*reinterpret_cast<float*>(allocation+0xC+0x24)==(aimp::walk.nativeNpc?aimp::walk.stepDistance:0.8f));
    assert(*reinterpret_cast<float*>(allocation+0xC+0x20)==1.0f);
    assert(allocation[0xC+0x34]==1 && allocation[0xC+0x18]==0);
    W(allocation,0xC+0xC,acceptSubmission?2:4);return acceptSubmission;
}
void __fastcall Stop(void* request,void*){assert(request==allocation+0xC);++stops;}
void __fastcall Release(aimp::Handle* h,void*){assert(h->control==P(allocation));++releases;W(allocation,4,0);}
void Setup(){
    aimp::base=P(table)-0x1307A48;aimp::installed=true;aimp::walk={};
    aimp::npcStep={};aimp::fakeIdle={};aimp::fakeObserver={};aimp::fakeGeneration=1;
    memset(table,0,sizeof(table));memset(player,0,sizeof(player));memset(body,0,sizeof(body));
    memset(steering,0,sizeof(steering));memset(playerSteering,0,sizeof(playerSteering));
    W(table,0,P(player));W(table,0xB0,P(body));
    W(player,0,aimp::base+0xEF5D80);W(player,0x50,1);W(player,0x7C8,111);W(player,0x42A8,P(playerSteering));
    W(body,0,aimp::base+0xEF5D80);W(body,0x50,22);W(body,0x54,123);W(body,0x58,456);
    W(body,0x7C8,222);W(body,0x33C,1000);W(body,0x2CD0,P(body));W(body,0x2CF0,1);
    W(body,0x42A8,P(steering));W(body,0x42AC,333);W(steering,0x194,2);
    aimp::create=reinterpret_cast<aimp::CreateFn>(&Create);
    aimp::submit=reinterpret_cast<aimp::SubmitFn>(&Submit);
    aimp::stop=reinterpret_cast<aimp::StopFn>(&Stop);
    aimp::release=reinterpret_cast<aimp::ReleaseFn>(&Release);
    aimp::originalScheduler=reinterpret_cast<aimp::SchedulerFn>(&OriginalScheduler);
    aimp::focused=&Focus;focus=acceptSubmission=true;creates=submits=stops=releases=0;
}
void Begin(){assert(aimp::CloneWalkQueue(22,P(body)));aimp::SchedulerVisit(P(body+0x2CD0),aimp::base+0x288756);assert(submits==1 && aimp::CloneWalkBusy());}
void NpcLeases(){
    aimp::fakeIdle.active=aimp::fakeObserver.active=true;
    aimp::fakeIdle.id=aimp::fakeObserver.id=22;
    aimp::fakeIdle.body=aimp::fakeObserver.body=P(body);
    aimp::fakeIdle.generation=aimp::fakeObserver.generation=1;
}
}
int main(){
    static_assert(sizeof(uintptr_t)==4);
    Setup();assert(!aimp::CloneWalkQueue(1,P(player)));
    W(body,0x33C,0);assert(!aimp::CloneWalkQueue(22,P(body)));W(body,0x33C,1000);
    W(body,0x2CF0,2);assert(!aimp::CloneWalkQueue(22,P(body)));W(body,0x2CF0,1);
    W(body,0x42A8,P(playerSteering));assert(!aimp::CloneWalkQueue(22,P(body)));W(body,0x42A8,P(steering));
    unsigned char originalPlayer[sizeof(player)],originalSteering[sizeof(steering)];
    memcpy(originalPlayer,player,sizeof(player));memcpy(originalSteering,steering,sizeof(steering));
    assert(aimp::CloneWalkQueue(22,P(body)));assert(!aimp::CloneWalkQueue(22,P(body)));
    aimp::SchedulerVisit(P(body+0x2CD0),aimp::base+0x322111);assert(!creates); // Old grapple-only phase is rejected.
    aimp::SchedulerVisit(P(body),aimp::base+0x288756);assert(!creates); // Wrong component cannot identify an actor.
    aimp::Scheduler(body+0x2CD0,nullptr);assert(forwards==1 && !creates); // Foreign caller passes through once.
    aimp::CloneWalkTick(P(player));assert(!creates);
    aimp::SchedulerVisit(P(body+0x2CD0),aimp::base+0x288756);assert(creates==1 && submits==1 && !releases);
    // Movement itself can change mode; no raw roots/steering/player writes.
    W(body,0x2CF0,2);aimp::CloneWalkTick(P(body));assert(aimp::CloneWalkBusy());
    assert(!memcmp(player,originalPlayer,sizeof(player)) && !memcmp(steering,originalSteering,sizeof(steering)));
    aimp::CloneWalkCancel();assert(!stops && !releases);
    aimp::CloneWalkTick(P(body));assert(stops==1 && releases==1 && !aimp::CloneWalkBusy());
    aimp::CloneWalkTick(P(body));assert(releases==1);
    Setup();assert(aimp::CloneWalkQueue(22,P(body)));aimp::walk.queuedAt=GetTickCount()-251;
    aimp::CloneWalkTick(P(body));assert(!creates && !releases && !aimp::CloneWalkBusy());
    Setup();Begin();aimp::walk.started=GetTickCount()-3001;aimp::CloneWalkTick(P(body));assert(stops==1 && releases==1);
    Setup();Begin();body[0x297]=1;aimp::CloneWalkTick(P(body));assert(stops==1 && releases==1);
    Setup();Begin();W(body,0x33C,0);aimp::CloneWalkTick(P(body));assert(stops==1 && releases==1);
    Setup();Begin();focus=false;aimp::CloneWalkTick(P(body));assert(stops==1 && releases==1);
    Setup();Begin();W(allocation,0xC+0xC,5);aimp::CloneWalkTick(P(body));assert(stops==1 && releases==1);
    Setup();Begin();W(body,0x50,23);aimp::CloneWalkTick(P(player));assert(!stops && releases==1); // No stale owner call.
    Setup();Begin();W(table,0xB0,0);aimp::CloneWalkTick(P(player));assert(!stops && releases==1); // Removed from live ownership table.
    Setup();Begin();W(player,0x7C8,444);aimp::CloneWalkTick(P(player));assert(!stops && releases==1);
    Setup();acceptSubmission=false;assert(aimp::CloneWalkQueue(22,P(body)));aimp::CloneWalkTick(P(body));assert(submits==1 && releases==1 && !aimp::CloneWalkBusy());
    Setup();Begin();*reinterpret_cast<float*>(body+0x70)=50;aimp::CloneWalkTick(P(body));assert(stops==1 && releases==1);
    Setup();assert(aimp::CloneWalkQueue(22,P(body)));aimp::CloneWalkCancel();aimp::CloneWalkTick(P(body));assert(!creates && !submits && !releases);
    Setup();assert(aimp::CloneDriveArm(22,P(body)));assert(aimp::CloneWalkBusy());
    assert(!aimp::CloneDriveArm(22,P(body)) && !aimp::CloneWalkQueue(22,P(body)));
    aimp::CloneWalkTick(P(body));assert(!creates); // Armed but no input: no request.
    memcpy(originalPlayer,player,sizeof(player));memcpy(originalSteering,steering,sizeof(steering));
    aimp::CloneDriveInput(1,0,true);aimp::CloneWalkTick(P(body));assert(creates==1 && submits==1);
    W(body,0x2CF0,2);aimp::walk.started=GetTickCount()-4000;
    for(int step=1;step<=20;++step){
        *reinterpret_cast<float*>(body+0x70)=step*0.25f;
        aimp::CloneDriveInput(1,1,true);aimp::CloneWalkTick(P(body));
        assert(creates==1 && !releases); // One owned request, continuous movement beyond old test cap.
        assert(std::fabs(*reinterpret_cast<float*>(allocation+0xC+0x1C)-0.785398f)<0.001f);
        assert(allocation[0xC+0x34]==1);
    }
    aimp::CloneDriveInput(0,-1,true);aimp::CloneWalkTick(P(body));
    assert(std::fabs(*reinterpret_cast<float*>(allocation+0xC+0x1C)+1.570796f)<0.001f);
    aimp::CloneDriveInput(-1,0,true);aimp::CloneWalkTick(P(body));
    assert(std::fabs(std::fabs(*reinterpret_cast<float*>(allocation+0xC+0x1C))-3.141593f)<0.001f);
    assert(!memcmp(player,originalPlayer,sizeof(player)));
    assert(aimp::Word(P(steering)+0x194)==1);
    W(originalSteering,0x194,1);assert(!memcmp(steering,originalSteering,sizeof(steering)));
    aimp::CloneDriveInput(0,0,true);aimp::CloneWalkTick(P(body));assert(releases==1 && stops==1 && aimp::CloneWalkBusy());
    assert(aimp::Word(P(steering)+0x194)==2); // Exact original speed restored on release.
    aimp::CloneDriveInput(1,0,true);aimp::CloneWalkTick(P(body));assert(creates==1); // Wait for idle after stop.
    W(body,0x2CF0,1);aimp::CloneWalkTick(P(body));assert(creates==2);
    aimp::CloneWalkCancel();aimp::CloneWalkTick(P(body));assert(releases==2 && !aimp::CloneWalkBusy());
    Setup();assert(aimp::CloneDriveArm(22,P(body)));aimp::CloneDriveInput(1,0,true);aimp::CloneWalkTick(P(body));
    aimp::walk.inputAt=GetTickCount()-251;aimp::CloneWalkTick(P(body));assert(releases==1 && !aimp::CloneWalkBusy());
    Setup();assert(aimp::CloneDriveArm(22,P(body)));aimp::CloneDriveInput(1,0,true);aimp::CloneWalkTick(P(body));
    body[0x297]=1;aimp::CloneWalkTick(P(body));assert(releases==1 && !aimp::CloneWalkBusy());
    Setup();assert(aimp::CloneDriveArm(22,P(body)));aimp::CloneDriveInput(1,0,true);aimp::CloneWalkTick(P(body));
    W(body,0x50,23);aimp::CloneWalkTick(P(player));assert(releases==1 && !stops && !aimp::CloneWalkBusy());
    Setup();assert(aimp::CloneDriveArm(22,P(body)));aimp::CloneDriveInput(1,0,false);aimp::CloneWalkTick(P(body));assert(!creates && !aimp::CloneWalkBusy());
    Setup();assert(aimp::CloneDriveArm(22,P(body)));aimp::walk.armedAt=GetTickCount()-120001;
    aimp::CloneWalkTick(P(body));assert(!creates && !aimp::CloneWalkBusy());
    Setup();assert(aimp::CloneDriveArm(22,P(body)));aimp::CloneDriveInput(1,0,true);aimp::CloneWalkTick(P(body));
    *reinterpret_cast<float*>(body+0x70)=50;aimp::CloneWalkTick(P(body));assert(releases==1 && !aimp::CloneWalkBusy());
    assert(aimp::Word(P(steering)+0x194)==2); // Jump cancellation restores our scalar.
    Setup();assert(aimp::CloneDriveArm(22,P(body)));aimp::CloneDriveInput(1,0,true);aimp::CloneWalkTick(P(body));
    W(steering,0x194,3);aimp::CloneWalkTick(P(body));assert(releases==1 && !aimp::CloneWalkBusy());
    assert(aimp::Word(P(steering)+0x194)==3); // Native replacement wins; no restore overwrite.
    Setup();assert(aimp::CloneDriveArm(22,P(body)));aimp::CloneDriveInput(1,0,true);aimp::CloneWalkTick(P(body));
    W(body,0x42AC,444);aimp::CloneWalkTick(P(body));assert(releases==1 && !aimp::CloneWalkBusy());
    assert(aimp::Word(P(steering)+0x194)==1); // Replaced steering control: no stale scalar write.
    Setup();acceptSubmission=false;assert(aimp::CloneDriveArm(22,P(body)));aimp::CloneDriveInput(1,0,true);aimp::CloneWalkTick(P(body));
    assert(releases==1 && aimp::Word(P(steering)+0x194)==2 && !aimp::CloneWalkBusy());
    Setup();assert(!strcmp(aimp::NpcStepQueue(22,P(body),1),"requires_matching_observer_and_idle"));assert(!creates);
    NpcLeases();aimp::fakeObserver.id=23;assert(!strcmp(aimp::NpcStepQueue(22,P(body),1),"requires_matching_observer_and_idle"));
    NpcLeases();focus=false;assert(!strcmp(aimp::NpcStepQueue(22,P(body),1),"queued"));
    assert(!strcmp(aimp::NpcStepQueue(22,P(body),1),"movement_already_active"));
    aimp::SchedulerVisit(P(body+0x2CD0),aimp::base+0x322111);assert(!creates);
    aimp::SchedulerVisit(P(body+0x2CD0),aimp::base+0x288756);assert(creates==1 && submits==1);
    assert(aimp::NpcStepRead().active && aimp::NpcStepRead().submits==1); // No player focus/input needed.
    W(body,0x2CF0,2);*reinterpret_cast<float*>(body+0x70)=0.4f;aimp::CloneWalkTick(P(body));
    assert(std::fabs(aimp::NpcStepRead().horizontal-.4f)<.001f);
    aimp::NpcStepCancel();assert(!releases);aimp::CloneWalkTick(P(body));
    assert(!aimp::NpcStepRead().active && aimp::NpcStepRead().stops==1 && aimp::NpcStepRead().releases==1);
    Setup();NpcLeases();assert(!strcmp(aimp::NpcStepQueue(22,P(body),1),"queued"));
    aimp::fakeGeneration=2;aimp::CloneWalkTick(P(body));assert(!creates && !aimp::NpcStepRead().active);
    Setup();NpcLeases();aimp::NpcStepQueue(22,P(body),1);aimp::CloneWalkTick(P(body));
    aimp::fakeIdle.active=false;aimp::CloneWalkTick(P(body));assert(releases==1 && stops==1 && !aimp::NpcStepRead().active);
    Setup();NpcLeases();aimp::NpcStepQueue(22,P(body),1);aimp::walk.queuedAt=GetTickCount()-251;aimp::CloneWalkPoll();
    assert(!creates && !aimp::NpcStepRead().active && !strcmp(aimp::NpcStepRead().state,"queue_expired"));
    Setup();NpcLeases();aimp::NpcStepQueue(22,P(body),1);aimp::CloneWalkTick(P(body));
    aimp::walk.started=GetTickCount()-3001;aimp::CloneWalkTick(P(body));assert(releases==1 && !aimp::NpcStepRead().active);
    Setup();Begin();aimp::NpcStepCancel();aimp::CloneWalkTick(P(body));assert(!releases); // Does not cancel a clone lease.
    Setup();NpcLeases();assert(!strcmp(aimp::NpcStepQueue(22,P(body),1,true,-.418f,.4f),"queued"));
    aimp::CloneWalkTick(P(body));assert(submits==1);
    assert(std::fabs(*reinterpret_cast<float*>(allocation+0xC+0x1C)+.418f)<.0001f);
    assert(aimp::NpcStepRead().distance==.4f && aimp::NpcStepRead().yaw==-.418f);
    Setup();NpcLeases();assert(!strcmp(aimp::NpcStepQueue(22,P(body),1,true,4,.4f),"invalid_step_arguments"));
    assert(!strcmp(aimp::NpcStepQueue(22,P(body),1,true,0,1.6f),"invalid_step_arguments"));assert(!creates);
    Setup();NpcLeases();focus=false;assert(!strcmp(aimp::NpcDriveBegin(22,P(body),1),"armed"));
    aimp::CloneWalkTick(P(body));assert(!creates);
    assert(aimp::NpcDriveUpdate(22,P(body),1,-.418f));aimp::CloneWalkTick(P(body));
    assert(creates==1 && submits==1 && aimp::Word(P(steering)+0x194)==1);
    assert(aimp::NpcDriveUpdate(22,P(body),1,1.153f));aimp::CloneWalkTick(P(body));
    assert(creates==1 && std::fabs(*reinterpret_cast<float*>(allocation+0xC+0x1C)-1.153f)<.0001f);
    aimp::CloneDriveInput(0,0,false);aimp::CloneWalkPoll();aimp::CloneWalkTick(P(body));assert(!releases); // Keyboard/focus cannot own NPC input.
    assert(!aimp::NpcDriveUpdate(23,P(body),1,0));
    aimp::walk.inputAt=GetTickCount()-251;assert(!aimp::NpcDriveUpdate(22,P(body),1,0));
    aimp::CloneWalkTick(P(body));assert(releases==1 && !aimp::NpcStepRead().active && aimp::Word(P(steering)+0x194)==2);
    assert(!aimp::NpcDriveUpdate(22,P(body),1,0)); // Expiry cannot silently rearm.
    Setup();NpcLeases();aimp::NpcDriveBegin(22,P(body),1);aimp::NpcDriveUpdate(22,P(body),1,0);aimp::CloneWalkTick(P(body));
    aimp::walk.armedAt=GetTickCount()-6001;aimp::CloneWalkTick(P(body));assert(releases==1);
    Setup();NpcLeases();aimp::NpcDriveBegin(22,P(body),1);aimp::NpcDriveUpdate(22,P(body),1,0);aimp::CloneWalkTick(P(body));
    *reinterpret_cast<float*>(body+0x70)=1.6f;aimp::CloneWalkTick(P(body));assert(releases==1 && !aimp::NpcStepRead().active);
    puts("native NPC step PASS: exact observer/idle leases, no focus dependency, native phase, movement measurement, cancel/deadline/generation/lease cleanup (mock engine only)");
    puts("clone drive PASS: continuous owned request, headings, scoped Slow speed/conditional restore, key release/restart, deadman/lease/combat/lifetime/jump guards (mock engine only)");
    puts("clone walk PASS: native-phase dispatch, exact ownership, deadlines, cancel/combat/death/replacement, balanced handles, no player/steering writes (mock engine only)");
}

#include "npc_replica_test_stubs.h"
