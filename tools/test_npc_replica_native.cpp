// Production receiver with explicit native-call doubles. These tests establish
// per-actor ownership/phase/cleanup behavior, not game physics or NPC convergence.
#include "game/npc_replica_native.cpp"
#include "alien_motion_test_stubs.h"
#include "native_health_test_stubs.h"
#include "npc_paired_test_stubs.h"
#include "native_action_test_stubs.h"
#include <cassert>
#include <cstdio>
#include <limits>
namespace aimp {
bool HookFunction(void*,void*,void**){return false;} // No native code patching in the fixture.
void LogWrite(const char*,const char*,...){}
uint32_t fakeReplicaGeneration=2;bool gates[8]{},gateAllowed=true;uint32_t permits=0,forgets=0;
uint32_t CharacterSpawnGeneration(){return fakeReplicaGeneration;}
bool NpcReplicaGateAcquire(const NpcPositionActor& a){if(!gateAllowed)return false;gates[a.id-12]=true;return true;}
void NpcReplicaBootstrapActorPhase(uintptr_t){} // Startup gate has its separate fixture boundary.
bool NpcReplicaGateOwned(uintptr_t,uint32_t id,uint32_t generation){return generation==fakeReplicaGeneration&&id>=12&&id<=19&&gates[id-12];}
void NpcReplicaGateRemove(const entity_path::Path& p){gates[p.ids[1]-100]=false;}
NpcReplicaGateSnapshot NpcReplicaGateRead(uintptr_t){NpcReplicaGateSnapshot s;s.available=true;return s;}
void NpcReplicaGateForgetRequest(uintptr_t,uintptr_t){++forgets;}
NpcReplicaGatePermit::NpcReplicaGatePermit(uintptr_t,uint32_t,uint32_t,uintptr_t){++permits;}
NpcReplicaGatePermit::~NpcReplicaGatePermit(){}
}
namespace {
constexpr unsigned Actors=8;
alignas(16) unsigned char image[0x1360000],bodies[Actors][0x4400],player[0x4400],steering[Actors][0x200],playerSteering[0x200];
alignas(16) unsigned char wrappers[Actors][0x30],physical[Actors][0x250],aux[Actors][0x250],executor[Actors][0x100],profiles[Actors][0x20],allocations[Actors][0x50];
alignas(16) unsigned char world[0x10],manager[0x90],playerArray[4],shapeVtable[0x50];
alignas(16) unsigned char diagnosticAction[0x80];
alignas(16) unsigned char yawActions[Actors][0x80];
uint32_t now=10000;unsigned creates[Actors]{},headingCreates[Actors]{},submits[Actors]{},stops[Actors]{},releases[Actors]{},resets[Actors]{};bool nativeAccept=true;
unsigned yawCommitCalls=0;uintptr_t yawCommitRoot=0;float yawCommitValue=0;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(void* p,size_t off,uint32_t value){memcpy(static_cast<unsigned char*>(p)+off,&value,4);}
void F(void* p,size_t off,float value){memcpy(static_cast<unsigned char*>(p)+off,&value,4);}
void MotionClock(double engine,float dt=.016f){memcpy(image+0x12410C0,&engine,sizeof(engine));F(image,0x1308850,1.f/dt);}
unsigned Index(uintptr_t body){for(unsigned i=0;i<Actors;++i)if(body==P(bodies[i]))return i;assert(false);return 0;}
unsigned RequestIndex(uintptr_t request){for(unsigned i=0;i<Actors;++i)if(request==P(allocations[i])+12)return i;assert(false);return 0;}
unsigned Sum(const unsigned (&values)[Actors]){unsigned sum=0;for(auto n:values)sum+=n;return sum;}
uint32_t Clock(){return now;}
// Keep the large diagnostic roster return in a separate stack frame. MSVC /Od
// reserves one hidden return temporary per call in the long main test body.
const aimp::NpcReplicaNativeSnapshot& ReadReplica(){
    static aimp::NpcReplicaNativeSnapshot snapshot;
    snapshot=aimp::NpcReplicaNativeRead();return snapshot;
}
aimp::ReplicaHandle* __fastcall Create(void* owner,void*,aimp::ReplicaHandle* out){
    const auto i=Index(P(owner)-0x2CD0);++creates[i];memset(allocations[i],0,sizeof(allocations[i]));
    W(allocations[i],0,aimp::replicaBase+0xEC23C0);W(allocations[i],4,1);
    W(allocations[i],12,aimp::replicaBase+0xEB19AC);W(allocations[i],12+0x10,9);W(allocations[i],12+0x14,P(owner));
    *out={uint32_t(P(allocations[i])+12),uint32_t(P(allocations[i]))};return out;
}
aimp::ReplicaHandle* __fastcall CreateHeading(void* owner,void*,aimp::ReplicaHandle* out){
    const auto i=Index(P(owner)-0x2CD0);++headingCreates[i];Create(owner,nullptr,out);--creates[i];
    W(allocations[i],12,aimp::replicaBase+0xEB19CC);W(allocations[i],12+0x10,4);
    F(allocations[i],12+0x2C,.62831855f);W(allocations[i],12+0x30,1);return out;
}
bool __fastcall Submit(void* request,void*){const auto i=RequestIndex(P(request));++submits[i];
    assert(aimp::permits>=Sum(submits));assert(allocations[i][12+0x18]==0);
    const auto type=aimp::ReplicaWord(P(request)+0x10);
    if(type==9)assert(allocations[i][12+0x34]==1);
    else {assert(type==4&&aimp::ReplicaWord(P(request)+0x30)==1);float threshold=0;memcpy(&threshold,allocations[i]+12+0x2C,4);assert(threshold==.05f);}
    W(allocations[i],12+12,nativeAccept?2:4);W(bodies[i],0x2CF0,nativeAccept?2:1);return nativeAccept;}
void __fastcall Stop(void* request,void*){const auto i=RequestIndex(P(request));++stops[i];W(allocations[i],24,4);W(bodies[i],0x2CF0,1);}
void __fastcall Release(aimp::ReplicaHandle* h,void*){const auto i=RequestIndex(h->request);++releases[i];assert(aimp::forgets>=Sum(releases));W(allocations[i],4,0);*h={};}
void __fastcall Reset(void* entry,void*,const float* point){const auto i=Index(aimp::ReplicaWord(P(entry)));++resets[i];
    memcpy(bodies[i]+0x70,point,12);memcpy(physical[i]+0x120,point,12);}
void __fastcall YawCommit(void* root,void*,float yaw){++yawCommitCalls;yawCommitRoot=P(root);yawCommitValue=yaw;}
unsigned visibilityCalls[Actors]{},leaveCalls[Actors]{},idleCalls[Actors]{};
void __fastcall SetHidden(void* body,void*,bool hidden){const auto i=Index(P(body));++visibilityCalls[i];bodies[i][0x2D9]=bodies[i][0x2DA]=hidden;}
void __fastcall LeaveHidden(void* body,void*){++leaveCalls[Index(P(body))];}
void __fastcall NoTransition(void*,void*){}
void __fastcall IdleTransition(void* action,void*){for(unsigned i=0;i<Actors;++i)if(P(yawActions[i])==P(action)){++idleCalls[i];yawActions[i][0x1A]=1;W(yawActions[i],0,aimp::replicaBase+0xEAD858);}}
aimp::NpcPositionActor Actor(unsigned i){aimp::NpcPositionActor a;a.path.count=2;a.path.ids={0x4AF05BFE,100+i};a.id=12+i;a.generation=2;a.health=6400;a.kind=2;
    a.body=P(bodies[i]);a.entry=aimp::replicaBase+0x1307A48+i*0xB0;a.physical=P(physical[i]);memcpy(a.root,bodies[i]+0x70,12);memcpy(a.physics,physical[i]+0x120,12);return a;}
aimp::npc_position::State State(unsigned i,float x,uint32_t seq=1){aimp::npc_position::State s;s.epoch={1,2,2,2};s.sequence=seq;s.incarnation=50+i;s.path=Actor(i).path;s.root[0]=s.physics[0]=x;s.health=6400;return s;}
void Setup(){
    aimp::npcPairedOwnedTest=nullptr;
    aimp::replicaYawScope=nullptr;aimp::replicaYawInstalled=false;
    aimp::replicaYawCommit=reinterpret_cast<aimp::ReplicaYawCommit>(&YawCommit);yawCommitCalls=0;yawCommitRoot=0;yawCommitValue=0;
    using namespace aimp;memset(image,0,sizeof(image));memset(bodies,0,sizeof(bodies));memset(player,0,sizeof(player));memset(steering,0,sizeof(steering));
    memset(playerSteering,0,sizeof(playerSteering));memset(wrappers,0,sizeof(wrappers));memset(physical,0,sizeof(physical));memset(aux,0,sizeof(aux));
    memset(executor,0,sizeof(executor));memset(profiles,0,sizeof(profiles));memset(allocations,0,sizeof(allocations));
    memset(yawActions,0,sizeof(yawActions));
    for(auto& s:replicaSlots)s={};replicaSerial=0;replicaBase=P(image);replicaInstalled=replicaVelocityInstalled=true;totalSubmitted=totalCorrected=totalVerified=totalErrors=0;
    MotionClock(.016);
    replicaNow=Clock;now=10000;replicaTimelineClock={};replicaPlaybackDelayMs=0; // Retain direct-adapter v134 regression cases below.
    fakeReplicaGeneration=2;gateAllowed=nativeAccept=true;for(auto& gate:gates)gate=false;permits=forgets=0;
    for(unsigned i=0;i<Actors;++i)creates[i]=headingCreates[i]=submits[i]=stops[i]=releases[i]=resets[i]=0;
    replicaCreate=reinterpret_cast<ReplicaCreate>(&Create);replicaSubmit=reinterpret_cast<ReplicaSubmit>(&Submit);replicaStop=reinterpret_cast<ReplicaStop>(&Stop);
    replicaCreateHeading=reinterpret_cast<ReplicaCreate>(&CreateHeading);
    replicaRelease=reinterpret_cast<ReplicaRelease>(&Release);replicaReset=reinterpret_cast<ReplicaReset>(&Reset);
    replicaHiddenSet=reinterpret_cast<ReplicaHiddenSet>(&SetHidden);replicaLeaveHidden=reinterpret_cast<ReplicaTransition>(&LeaveHidden);
    replicaIdleTransition=reinterpret_cast<ReplicaTransition>(&IdleTransition);for(unsigned i=0;i<Actors;++i)visibilityCalls[i]=leaveCalls[i]=idleCalls[i]=0;
    W(image,0x12F0C88,P(world));W(world,8,P(manager));W(manager,0x80,P(playerArray));W(manager,0x84,1);W(playerArray,0,P(player));
    W(player,0,replicaBase+0xEF5D80);W(player,0x50,10);W(player,0x7C8,999);W(player,0x42A8,P(playerSteering));
    W(image,0x1307A48+17*0xB0,P(player));W(shapeVtable,0x30,1234);W(shapeVtable,0x40,5678);
    for(unsigned i=0;i<Actors;++i){W(image,0x1307A48+i*0xB0,P(bodies[i]));W(image,0x1307A48+i*0xB0+12,P(wrappers[i]));W(image,0x1307A48+i*0xB0+0x44,P(aux[i]));image[0x1307A48+i*0xB0+0xA8]=1;
        W(bodies[i],0,replicaBase+0xEF5D80);W(bodies[i],0x50,12+i);W(bodies[i],0x54,100+i);W(bodies[i],0x58,300+i);W(bodies[i],0x7C8,500+i);
        W(bodies[i],0x64,P(profiles[i]));W(profiles[i],4,2);W(bodies[i],0x34D8,P(executor[i]));W(executor[i],0,replicaBase+0xEEDF24);W(executor[i],12,P(bodies[i]));W(executor[i],16,12+i);
        W(bodies[i],0x2CD0,P(bodies[i]));W(bodies[i],0x2CF0,1);W(bodies[i],0x33C,6400);W(bodies[i],0x42A8,P(steering[i]));W(bodies[i],0x42AC,600+i);W(steering[i],0x194,2);
        W(wrappers[i],16,P(physical[i]));W(physical[i],0,replicaBase+0x1013974);W(physical[i],8,1);W(physical[i],0xE0,P(shapeVtable));W(aux[i],8,1);W(aux[i],0xE0,P(shapeVtable));
        F(bodies[i],0x70,float(i)*3);F(physical[i],0x120,float(i)*3);bodies[i][0x263]=1;   // a live Character falls (gravity on)
    }
}
void Baseline(unsigned i,float x){using namespace aimp;assert(NpcReplicaNativeSubmit(Actor(i),State(i,x),now));NpcReplicaNativeSchedulerTick(P(bodies[i]));assert(!resets[i]);NpcReplicaNativePhysicsTick();assert(resets[i]==1);
    now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();assert(replicaSlots[i].runtime.baseline);}
void Moving(unsigned i,uint32_t seq=2){using namespace aimp;float x=0;memcpy(&x,bodies[i]+0x70,4);assert(NpcReplicaNativeSubmit(Actor(i),State(i,x+.5f,seq),now));NpcReplicaNativeSchedulerTick(P(bodies[i]));assert(submits[i]==1);}
aimp::npc_position::State Heading(unsigned i,float yaw,uint32_t seq=2){float x=0;memcpy(&x,bodies[i]+0x70,4);auto s=State(i,x,seq);s.yaw=yaw;s.yawValid=true;return s;}
void Turn(unsigned i,float yaw=1.2f,uint32_t seq=2){using namespace aimp;assert(NpcReplicaNativeSubmit(Actor(i),Heading(i,yaw,seq),now));NpcReplicaNativeSchedulerTick(P(bodies[i]));}
// The Alien's drive envelope (npc_kind::Drive): a sprint is velocity, and a
// vent/backstage relocation becomes a controller reset instead of the walkers'
// permanent baseline_outside_correction_envelope hold.
void AlienEnvelope(){
    using namespace aimp;
    ReplicaIntent old,next;old.desired=State(0,0);old.desired.sampleTimeMs=100;
    next.desired=State(0,1.f,2);next.desired.sampleTimeMs=200;   // 10 m/s
    ReplicaDeriveVelocity(next,old,npc_kind::Android);assert(!next.velocityValid);
    ReplicaDeriveVelocity(next,old,npc_kind::Alien);assert(next.velocityValid&&std::fabs(next.velocity[0]-10)<.001f);
    next.desired.root[0]=next.desired.physics[0]=1.5f;              // 15 m/s: a jump even for the Alien
    ReplicaDeriveVelocity(next,old,npc_kind::Alien);assert(!next.velocityValid);
    ReplicaRuntime r;ReplicaIntent in;r.row.target[0]=20;float x=0,z=0;
    r.owner.actor.kind=npc_kind::Alien;ReplicaDesiredHorizontal(r,in,x,z);assert(std::fabs(x-12)<.0001f&&z==0);
    r.owner.actor.kind=npc_kind::Android;ReplicaDesiredHorizontal(r,in,x,z);assert(x==3&&z==0);
    // A walk request asks for more than this Alien's own steering needs to come to rest (the live table), a Joe's stays; both as before with the option at 0.
    Setup();{const float table[4]={.75f,1.25f,1.25f,2.f};memcpy(steering[0]+0x6C,table,sizeof(table));r.owner.steering=P(steering[0]);}
    r.owner.actor.kind=npc_kind::Alien;assert(ReplicaWalkAhead(r)==3.f);r.owner.actor.kind=npc_kind::Android;assert(ReplicaWalkAhead(r)==.8f);
    npc_walk_ahead::walkOn=false;r.owner.actor.kind=npc_kind::Alien;assert(ReplicaWalkAhead(r)==.8f);npc_walk_ahead::walkOn=true;
    // A Joe whose host sample lands 25 m away and 3 m lower holds (no reset).
    Setup();Baseline(0,1);now+=1100;auto away=State(0,26.f,2);away.root[1]=away.physics[1]=-3.f;
    assert(NpcReplicaNativeSubmit(Actor(0),away,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();
    assert(!strcmp(ReadReplica().rows[0].state,"baseline_outside_correction_envelope")&&resets[0]==1);
    // ... for OutsideRebaselineMs: a replica that far behind is then placed anew, as at first.
    for(uint32_t seq=3;seq<=8&&resets[0]==1;++seq){now+=700;auto still=away;still.sequence=seq;
        assert(NpcReplicaNativeSubmit(Actor(0),still,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();}
    assert(resets[0]==2&&ReadReplica().rows[0].rebaselines==1&&!replicaSlots[0].runtime.fault);
    // The first placement goes wherever the host's actor stands (a friend joining a running world: 24 m off, 1 m up).
    Setup();{auto wandered=State(0,24.f,1);wandered.root[1]=wandered.physics[1]=1.f;
        assert(NpcReplicaNativeSubmit(Actor(0),wandered,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();assert(resets[0]==1);
        now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();
        assert(replicaSlots[0].runtime.baseline&&!strcmp(ReadReplica().rows[0].state,"native_baseline_verified"));}
    // The Alien follows it there: one controller reset, then a verified baseline.
    Setup();W(profiles[0],4,npc_kind::Alien);
    auto alien=Actor(0);alien.kind=npc_kind::Alien;
    assert(NpcReplicaNativeSubmit(alien,State(0,1),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();assert(resets[0]==1);
    now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();assert(replicaSlots[0].runtime.baseline);
    now+=600;assert(NpcReplicaNativeSubmit(alien,away,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(strcmp(ReadReplica().rows[0].state,"baseline_outside_correction_envelope"));
    NpcReplicaNativePhysicsTick();assert(resets[0]==2&&!replicaSlots[0].runtime.fault);
    now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();
    assert(replicaSlots[0].runtime.baseline&&!replicaSlots[0].runtime.fault&&!strcmp(ReadReplica().rows[0].state,"native_baseline_verified"));
    float root[3]{};memcpy(root,bodies[0]+0x70,12);assert(root[0]==26.f&&root[1]==-3.f);
    // Host-driven show/hide. The Alien replica spawns backstage in the hidden-idle
    // action 77 (+2D9/+2DA set); a visible host leaves it through the native
    // sequence 38B140(false), 3C0220(body), 25BDD0(action), once.
    W(bodies[0],0x36C,P(yawActions[0]));W(yawActions[0],4,P(bodies[0]));W(yawActions[0],0,replicaBase+0xDBB1B8);yawActions[0][0x1A]=77;
    bodies[0][0x2D9]=bodies[0][0x2DA]=1;
    now+=50;auto shown=State(0,26.f,3);shown.root[1]=shown.physics[1]=-3.f;
    assert(NpcReplicaNativeSubmit(alien,shown,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(visibilityCalls[0]==1&&leaveCalls[0]==1&&idleCalls[0]==1&&!bodies[0][0x2D9]&&!bodies[0][0x2DA]&&yawActions[0][0x1A]==1);
    assert(ReadReplica().rows[0].hiddenExits==1&&!ReadReplica().rows[0].hidden&&!replicaSlots[0].runtime.fault);
    // Host hides (vent travel): only the body is hidden, through the same setter, once.
    now+=50;auto hidden=shown;hidden.sequence=4;hidden.hidden=true;
    assert(NpcReplicaNativeSubmit(alien,hidden,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(visibilityCalls[0]==2&&bodies[0][0x2D9]==1&&bodies[0][0x2DA]==1&&ReadReplica().rows[0].hidden&&leaveCalls[0]==1);
    assert(!strcmp(ReadReplica().rows[0].state,"following_hidden_by_reset"));
    // Hidden travel follows by resets alone: no ground steering into the hidden action.
    const auto submittedBefore=submits[0];
    now+=50;hidden.sequence=5;hidden.root[0]=hidden.physics[0]=26.5f;assert(NpcReplicaNativeSubmit(alien,hidden,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(visibilityCalls[0]==2&&submits[0]==submittedBefore&&!strcmp(ReadReplica().rows[0].state,"following_hidden_by_reset"));
    hidden.root[0]=hidden.physics[0]=26.f;
    // Visible again from an ordinary action: flags only, no idle transition.
    now+=500;shown.sequence=6;assert(NpcReplicaNativeSubmit(alien,shown,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(visibilityCalls[0]==3&&!bodies[0][0x2D9]&&leaveCalls[0]==1&&idleCalls[0]==1&&ReadReplica().rows[0].visibilityApplied==3);
    // The engine re-hides a replica that is still inside its vent: no exit until the
    // drive placed it at the host's position, and at most one per correction cooldown.
    const auto rehide=[&](){W(yawActions[0],0,replicaBase+0xDBB1B8);yawActions[0][0x1A]=77;bodies[0][0x2D9]=bodies[0][0x2DA]=1;};
    rehide();now+=100;shown.sequence=8;assert(NpcReplicaNativeSubmit(alien,shown,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(visibilityCalls[0]==3&&ReadReplica().rows[0].nativeHides==2&&ReadReplica().rows[0].hidden);   // the spawn's 77 was the first
    now+=500;shown.sequence=9;assert(NpcReplicaNativeSubmit(alien,shown,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(visibilityCalls[0]==4&&idleCalls[0]==2&&ReadReplica().rows[0].hiddenExits==3);
    rehide();now+=600;auto ahead=shown;ahead.sequence=10;ahead.root[0]=ahead.physics[0]=31.f;   // host 5 m on, replica still at its vent point
    assert(NpcReplicaNativeSubmit(alien,ahead,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(visibilityCalls[0]==4&&replicaSlots[0].runtime.correctionPending);
    NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();   // reset to the host point, verified
    ahead.sequence=11;assert(NpcReplicaNativeSubmit(alien,ahead,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(visibilityCalls[0]==5&&ReadReplica().rows[0].hiddenExits==4&&!bodies[0][0x2D9]);
    shown=ahead;
    // A failed exit readback (the action stays 77) retires the drive explicitly.
    W(yawActions[0],0,replicaBase+0xDBB1B8);yawActions[0][0x1A]=77;bodies[0][0x2D9]=bodies[0][0x2DA]=1;replicaIdleTransition=reinterpret_cast<ReplicaTransition>(&NoTransition);
    now+=600;shown.sequence=12;assert(NpcReplicaNativeSubmit(alien,shown,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(replicaSlots[0].runtime.fault&&!strcmp(ReadReplica().rows[0].state,"native_hidden_exit_readback_failed"));
    // A Joe never touches its hidden state.
    Setup();Baseline(0,1);now+=50;auto joe=State(0,1.f,2);joe.hidden=true;
    assert(NpcReplicaNativeSubmit(Actor(0),joe,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(!visibilityCalls[0]&&!bodies[0][0x2D9]);
    // Landing: the Alien accepts a reset that physics landed off target (vent exit);
    // a Joe's identical readback (no floor there yet) is tried again after the cooldown.
    for(const bool isAlien:{true,false}){
        Setup();if(isAlien)W(profiles[0],4,npc_kind::Alien);auto actor=Actor(0);if(isAlien)actor.kind=npc_kind::Alien;
        assert(NpcReplicaNativeSubmit(actor,State(0,1),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();assert(resets[0]==1);
        F(bodies[0],0x74,-1.1f);F(physical[0],0x124,-1.1f);   // physics dropped it 1.1 m below the animated target
        now+=50;NpcReplicaNativePhysicsTick();
        assert(isAlien?(!replicaSlots[0].runtime.fault&&replicaSlots[0].runtime.baseline&&ReadReplica().rows[0].landedOffTarget==1&&
                        !strcmp(ReadReplica().rows[0].state,"native_baseline_landed_off_target")):
                       (!replicaSlots[0].runtime.fault&&!replicaSlots[0].runtime.baseline&&ReadReplica().rows[0].landingRetries==1&&
                        !strcmp(ReadReplica().rows[0].state,"native_baseline_landing_retry")));
        if(!isAlien){now+=1100;assert(NpcReplicaNativeSubmit(actor,State(0,1,2),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
            NpcReplicaNativePhysicsTick();assert(resets[0]==2);}
    }
    // A Joe pushed aside by furniture or another body (0.58 m on the level) is placed all the same; 2.5 m off is tried again.
    for(const float aside:{.58f,2.5f}){
        Setup();assert(NpcReplicaNativeSubmit(Actor(0),State(0,1),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();assert(resets[0]==1);
        float z=0,pz=0;memcpy(&z,bodies[0]+0x78,4);memcpy(&pz,physical[0]+0x128,4);F(bodies[0],0x78,z+aside);F(physical[0],0x128,pz+aside);
        now+=50;NpcReplicaNativePhysicsTick();
        assert(aside<1.f?(!replicaSlots[0].runtime.fault&&replicaSlots[0].runtime.baseline&&ReadReplica().rows[0].landedOffTarget==1):
                         (!replicaSlots[0].runtime.fault&&!replicaSlots[0].runtime.baseline&&ReadReplica().rows[0].landingRetries==1));
    }
}
// Vent travel: the hidden replica enters the Character's own hidden state as the
// host's backstage actions do (38B140(true), then 3C0070: gravity +263 and the
// root-motion addend +262 off, +266 set), so it stays at the vent height between
// resets, and follows by close resets with no cooldown. A native exit that
// restores gravity while hidden is answered again; the host's exit leaves it
// through 3C0220 (gravity back on).
unsigned enterCalls[Actors]{},nativeLeaveCalls[Actors]{};
void __fastcall EnterHiddenNative(void* body,void*){const auto i=Index(P(body));++enterCalls[i];
    bodies[i][0x2D9]=1;bodies[i][0x266]=1;bodies[i][0x262]=bodies[i][0x263]=0;}
void __fastcall LeaveHiddenNative(void* body,void*){const auto i=Index(P(body));++nativeLeaveCalls[i];
    bodies[i][0x266]=0;bodies[i][0x263]=1;bodies[i][0x260]=1;}
// 25BDD0 on an action 18: the body has another current action afterwards.
void __fastcall IdleFrom18(void* self,void*){const auto body=aimp::ReplicaWord(P(self)+4);W(yawActions[1],4,body);W(reinterpret_cast<uint8_t*>(body),0x36C,P(yawActions[1]));}
void AlienHiddenGravity(){
    using namespace aimp;
    Setup();for(unsigned i=0;i<Actors;++i)enterCalls[i]=nativeLeaveCalls[i]=0;
    replicaEnterHidden=reinterpret_cast<ReplicaTransition>(&EnterHiddenNative);replicaLeaveHidden=reinterpret_cast<ReplicaTransition>(&LeaveHiddenNative);
    W(profiles[0],4,npc_kind::Alien);auto alien=Actor(0);alien.kind=npc_kind::Alien;
    W(bodies[0],0x36C,P(yawActions[0]));W(yawActions[0],4,P(bodies[0]));W(yawActions[0],0,replicaBase+0xEAD858);yawActions[0][0x1A]=1;
    assert(NpcReplicaNativeSubmit(alien,State(0,1),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();
    now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();assert(replicaSlots[0].runtime.baseline&&resets[0]==1);
    assert(!ReadReplica().rows[0].gravityOff);
    // The host's Alien enters its vent (hidden, 2 m up).
    now+=50;auto vent=State(0,1.f,2);vent.root[1]=vent.physics[1]=2.f;vent.hidden=true;
    assert(NpcReplicaNativeSubmit(alien,vent,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(visibilityCalls[0]==1&&enterCalls[0]==1&&bodies[0][0x2D9]&&bodies[0][0x266]&&!bodies[0][0x263]);
    assert(ReadReplica().rows[0].characterHides==1&&ReadReplica().rows[0].gravityOff&&replicaSlots[0].runtime.correctionPending);
    NpcReplicaNativePhysicsTick();assert(resets[0]==2);now+=50;NpcReplicaNativePhysicsTick();   // one readback after 50 ms
    assert(!replicaSlots[0].runtime.verifying&&ReadReplica().rows[0].hiddenFollowResets==1&&!strcmp(ReadReplica().rows[0].state,"following_hidden_by_reset"));
    float root[3]{};memcpy(root,bodies[0]+0x70,12);assert(root[0]==1.f&&root[1]==2.f);
    // Still hidden: no second enter. Travel 0.4 m within the 500 ms cooldown: reset at once.
    now+=50;vent.sequence=3;vent.root[0]=vent.physics[0]=1.4f;assert(NpcReplicaNativeSubmit(alien,vent,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(enterCalls[0]==1&&visibilityCalls[0]==1&&replicaSlots[0].runtime.correctionPending&&!submits[0]);
    NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();assert(resets[0]==3&&ReadReplica().rows[0].hiddenFollowResets==2);
    memcpy(root,bodies[0]+0x70,12);assert(root[0]==1.4f&&root[1]==2.f);
    // Within 0.15 m: no reset.
    now+=50;vent.sequence=4;vent.root[0]=vent.physics[0]=1.5f;assert(NpcReplicaNativeSubmit(alien,vent,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(!replicaSlots[0].runtime.correctionPending);NpcReplicaNativePhysicsTick();assert(resets[0]==3);
    // A native action exit restored gravity while the host is still hidden: entered again.
    bodies[0][0x263]=1;now+=50;vent.sequence=5;assert(NpcReplicaNativeSubmit(alien,vent,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(enterCalls[0]==2&&!bodies[0][0x263]&&ReadReplica().rows[0].characterHides==2);
    // A host vent exit 18 is due from 1.5 m on: the hidden replica is reset onto its begin root
    // first (once), and the replay starts from there.
    nativeActionTestPhase=NpcNativeActionPhase::Start;nativeActionTestRootValid=true;nativeActionTestStarts=0;
    nativeActionTestRoot[0]=3.f;nativeActionTestRoot[1]=2.f;nativeActionTestRoot[2]=0.f;
    now+=50;vent.sequence=55;assert(NpcReplicaNativeSubmit(alien,vent,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(!nativeActionTestStarts&&!strcmp(ReadReplica().rows[0].state,"aligning_native_action18")&&ReadReplica().rows[0].action18Aligns==1);
    NpcReplicaNativePhysicsTick();assert(resets[0]==4);memcpy(root,bodies[0]+0x70,12);assert(root[0]==3.f&&root[1]==2.f);
    now+=50;NpcReplicaNativePhysicsTick();assert(!replicaSlots[0].runtime.verifying);
    vent.sequence=56;assert(NpcReplicaNativeSubmit(alien,vent,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(nativeActionTestStarts==1&&ReadReplica().rows[0].action18Aligns==1&&!strcmp(ReadReplica().rows[0].state,"native_action18_owns_motion"));
    nativeActionTestRootValid=false;
    // The host drops out of the vent onto the floor: reset there (still hidden, no
    // cooldown), then the exit 38B140(false) + 3C0220 from the ordinary action restores gravity.
    now+=50;auto out=State(0,2.5f,57);assert(NpcReplicaNativeSubmit(alien,out,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(bodies[0][0x2D9]&&replicaSlots[0].runtime.correctionPending&&!strcmp(ReadReplica().rows[0].state,"following_hidden_by_reset"));
    NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();assert(resets[0]==5);
    now+=50;out.sequence=58;assert(NpcReplicaNativeSubmit(alien,out,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(!bodies[0][0x2D9]&&nativeLeaveCalls[0]==1&&bodies[0][0x263]&&!bodies[0][0x266]&&!idleCalls[0]);
    assert(ReadReplica().rows[0].characterShows==1&&ReadReplica().rows[0].hiddenExits==1&&!ReadReplica().rows[0].gravityOff&&!replicaSlots[0].runtime.fault);
    memcpy(root,bodies[0]+0x70,12);assert(root[0]==2.5f&&root[1]==0.f);
    replicaEnterHidden=nullptr;
}
// The relay is off (a level change) while the replica plays the host's 18: the closing replica cancels it, refusals are bounded, and the
// physics phase does not release the slot before that.
void AlienClosesInAction18(){
    using namespace aimp;
    for(const unsigned refusals:{0u,3u,100u})for(const bool dead:{false,true}){
        Setup();replicaIdleTransition=reinterpret_cast<ReplicaTransition>(&IdleFrom18);
        W(profiles[0],4,npc_kind::Alien);auto alien=Actor(0);alien.kind=npc_kind::Alien;
        W(bodies[0],0x36C,P(yawActions[0]));W(yawActions[0],4,P(bodies[0]));W(yawActions[0],0,replicaBase+0xEAD858);yawActions[0][0x1A]=1;
        assert(NpcReplicaNativeSubmit(alien,State(0,1),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();
        nativeActionTestPlays=nativeActionTestOff=true;nativeActionTestRefusals=refusals;nativeActionTestRetires=0;
        if(dead)W(bodies[0],0x33C,0);
        NpcReplicaNativeReset();unsigned ticks=0;
        for(;replicaSlots[0].allocated&&ticks<40;++ticks){
            if(!dead){NpcReplicaNativePhysicsTick();assert(replicaSlots[0].allocated);}
            NpcReplicaNativeSchedulerTick(P(bodies[0]));}
        assert(!replicaSlots[0].allocated&&(dead?!nativeActionTestRetires:nativeActionTestRetires==(refusals>30?30:refusals+1)));
        nativeActionTestPlays=nativeActionTestOff=false;nativeActionTestRefusals=0;
    }
}
// A paired host sample (the Alien's grab) aligns the lagging replica onto the
// host's latest point once, outside the correction cooldown, shows it if it is
// still hidden, and only then admits the replicated begin. A Joe that stands
// near its host's place keeps the plain hold and is ready at once.
void AlienPairedAlignment(){
    using namespace aimp;
    for(const bool isAlien:{true,false}){
        Setup();if(isAlien)W(profiles[0],4,npc_kind::Alien);auto actor=Actor(0);if(isAlien)actor.kind=npc_kind::Alien;
        assert(NpcReplicaNativeSubmit(actor,State(0,1),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();
        now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();assert(replicaSlots[0].runtime.baseline&&resets[0]==1);
        // Visible ordinary action; the engine hid the body by its flags only (no 77).
        W(bodies[0],0x36C,P(yawActions[0]));W(yawActions[0],4,P(bodies[0]));W(yawActions[0],0,replicaBase+0xEAD858);yawActions[0][0x1A]=1;
        if(isAlien)bodies[0][0x2D9]=bodies[0][0x2DA]=1;
        // The host's Alien began its grab 2.5 m ahead, 100 ms after the last reset (cooldown 500).
        now+=100;auto grab=State(0,isAlien?3.5f:1.7f,2);grab.paired=true;
        assert(NpcReplicaNativeSubmit(actor,grab,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
        if(!isAlien){
            assert(!strcmp(ReadReplica().rows[0].state,"paired_action_owns_motion")&&NpcReplicaNativeBeginPairedReady(actor));
            NpcReplicaNativePhysicsTick();assert(resets[0]==1&&!ReadReplica().rows[0].pairedAligns);continue;
        }
        assert(!strcmp(ReadReplica().rows[0].state,"aligning_paired_begin")&&replicaSlots[0].runtime.correctionPending);
        assert(!NpcReplicaNativeBeginPairedReady(actor)&&!strcmp(NpcReplicaNativeBeginPairedRefusal(),"replica_correction_pending"));
        NpcReplicaNativePhysicsTick();assert(resets[0]==2&&replicaSlots[0].runtime.verifying);   // the paired sample admits this one reset
        assert(!NpcReplicaNativeBeginPairedReady(actor)&&!strcmp(NpcReplicaNativeBeginPairedRefusal(),"replica_verifying"));
        now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();
        assert(!replicaSlots[0].runtime.verifying&&replicaSlots[0].runtime.pairedAligned&&ReadReplica().rows[0].pairedAligns==1);
        float root[3]{};memcpy(root,bodies[0]+0x70,12);assert(root[0]==3.5f);
        // Hidden by flags: shown at the host's point in the next phase, then ready.
        assert(!NpcReplicaNativeBeginPairedReady(actor)&&!strcmp(NpcReplicaNativeBeginPairedRefusal(),"replica_hidden"));
        grab.sequence=3;assert(NpcReplicaNativeSubmit(actor,grab,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
        assert(!bodies[0][0x2D9]&&ReadReplica().rows[0].hiddenExits==1&&!strcmp(ReadReplica().rows[0].state,"paired_action_owns_motion"));
        assert(NpcReplicaNativeBeginPairedReady(actor));
        NpcReplicaNativePhysicsTick();assert(resets[0]==2);                                        // no further correction while paired
        // The host's grab ended: the next grab aligns afresh; one already in place needs no reset.
        now+=10;grab.sequence=4;grab.paired=false;assert(NpcReplicaNativeSubmit(actor,grab,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
        assert(!replicaSlots[0].runtime.pairedAligned);
        now+=700;grab.sequence=5;grab.paired=true;grab.root[0]=grab.physics[0]=3.8f;
        assert(NpcReplicaNativeSubmit(actor,grab,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
        assert(replicaSlots[0].runtime.pairedAligned&&ReadReplica().rows[0].pairedInPlace==1&&NpcReplicaNativeBeginPairedReady(actor));
    }
}
// Every living actor is brought to the host's place, however far its level set it down, and no drive stays stopped.
void DriveGoesOn(){
    using namespace aimp;
    // The host's place jumps 58 m between the scheduler's request (3 m off) and the physics phase. A fault for good until 0.10.15.
    Setup();Baseline(0,1);now+=1100;assert(NpcReplicaNativeSubmit(Actor(0),State(0,4,2),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(replicaSlots[0].runtime.correctionPending&&NpcReplicaNativeSubmit(Actor(0),State(0,60,3),now));NpcReplicaNativePhysicsTick();
    assert(resets[0]==1&&!replicaSlots[0].runtime.fault&&!replicaSlots[0].runtime.correctionPending&&!strcmp(ReadReplica().rows[0].state,"correction_target_moved"));
    const auto began=now;for(uint32_t seq=4;seq<40&&resets[0]==1;++seq){now+=16;assert(NpcReplicaNativeSubmit(Actor(0),State(0,60,seq),now));
        NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();}
    float x=0;memcpy(&x,bodies[0]+0x70,4);assert(resets[0]==2&&x==60&&now-began<=OutsideRebaselineMs+64);
    // A body that is busy for a moment waits; it is no fault either.
    Setup();Baseline(0,1);now+=1100;assert(NpcReplicaNativeSubmit(Actor(0),State(0,4,2),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    W(bodies[0],0x2CF0,5);NpcReplicaNativePhysicsTick();assert(resets[0]==1&&!replicaSlots[0].runtime.fault);W(bodies[0],0x2CF0,1);
    // A fault ends after 1 s with a placement, the next one after 2 s; one from an exception inside the engine stays.
    Setup();Baseline(0,1);auto& r=replicaSlots[0].runtime;uint32_t seq=2;
    const auto step=[&](uint32_t ms){now+=ms;assert(NpcReplicaNativeSubmit(Actor(0),State(0,20,seq++),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();};
    ReplicaFault(r,"steering_ownership_changed");step(FaultPauseMs-1);assert(r.fault&&resets[0]==1);step(1);assert(!r.fault&&resets[0]==2);
    ReplicaFault(r,"steering_ownership_changed");step(2*FaultPauseMs-1);assert(r.fault);step(1);assert(!r.fault&&resets[0]==3&&r.row.errors==2);
    ReplicaFault(r,"native_reset_exception_no_retry");step(4*FaultPauseMaxMs);assert(r.fault&&resets[0]==3);
    // A Joe whose replica is not there at all, or 1.9 m off (its last break took it elsewhere), is placed before its grab begins.
    for(const float at:{40.f,2.9f}){
        Setup();Baseline(0,1);now+=100;auto grab=State(0,at,2);grab.paired=true;assert(NpcReplicaNativeSubmit(Actor(0),grab,now));
        assert(!NpcReplicaNativeBeginPairedReady(Actor(0))&&!strcmp(NpcReplicaNativeBeginPairedRefusal(),"replica_far_from_paired_begin")&&(at<4||!NpcReplicaNativeBeginHidingKillReady(Actor(0))));
        NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();assert(resets[0]==2);
        now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();assert(NpcReplicaNativeBeginPairedReady(Actor(0)));
        float root[3]{};memcpy(root,bodies[0]+0x70,12);assert(root[0]==at);
    }
}
// A replicated hiding kill (player_hiding_kill_native.cpp) owns the replica:
// the drive releases its steering request and holds; physics never corrects.
void HidingKillOwnsReplica(){
    using namespace aimp;
    Setup();Baseline(0,1);
    assert(NpcReplicaNativeBeginHidingKillReady(Actor(0))&&!NpcReplicaNativeOwnsRequest(Actor(0)));
    Moving(0);assert(NpcReplicaNativeOwnsRequest(Actor(0))&&!stops[0]);
    hiding_kill_test::owns=[](const NpcPositionActor& a){return a.body==P(bodies[0]);};
    assert(!NpcReplicaNativeBeginHidingKillReady(Actor(0)));                 // already owned
    float x=0;memcpy(&x,bodies[0]+0x70,4);now+=50;assert(NpcReplicaNativeSubmit(Actor(0),State(0,x+1.5f,3),now));
    NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(stops[0]==1&&!NpcReplicaNativeOwnsRequest(Actor(0))&&!strcmp(ReadReplica().rows[0].state,"hiding_kill_owns_motion"));
    NpcReplicaNativePhysicsTick();assert(resets[0]==1);                       // no correction while the kill owns it
    hiding_kill_test::owns=nullptr;
    assert(NpcReplicaNativeBeginHidingKillReady(Actor(0)));
    bodies[0][0x2D9]=1;assert(!NpcReplicaNativeBeginHidingKillReady(Actor(0)));bodies[0][0x2D9]=0;   // never on a hidden body
}
void VelocityReceipts(){
    using namespace aimp;
    Setup();Baseline(0,1);Moving(0);
    float input[4]={.25f,-2.f,.75f,7.f},output[4]{};NpcReplicaVelocityToken first,second;
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,input,.016f,output,&first));
    assert(first.serial&&first.body==P(bodies[0])&&first.id==12&&first.generation==2);
    auto before=ReadReplica().rows[0].velocityProbe;
    assert(before.calls==1&&!before.returned&&!before.deltaValid&&!before.continuous&&before.nativeDt==.016f);
    assert(before.requested[0]==output[0]&&before.input[0]==.25f&&before.requested[1]==-2.f&&before.requested[3]==7.f);
    // The fixture supplies observed native return memory explicitly; it does
    // not simulate physics or claim commanded velocity was natively accepted.
    memcpy(physical[0]+0x1B0,output,sizeof(output));NpcReplicaNativeVelocityReturned(first);
    auto returned=ReadReplica().rows[0].velocityProbe;
    assert(returned.returned&&returned.returnedValid&&returned.returns==1&&returned.returnedVelocity[0]==output[0]);
    now+=60;F(bodies[0],0x70,1.05f);F(physical[0],0x120,1.05f);MotionClock(.02,.02f);
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,input,.02f,output,&second));
    auto observed=ReadReplica().rows[0].velocityProbe;
    assert(observed.deltaValid&&std::fabs(observed.physicalDelta[0]-.05f)<.0001f);
    assert(observed.wallIntervalMs==60&&observed.nativeDt==.02f&&observed.previousNativeDt==.016f);
    assert(observed.intervalRequested[0]==returned.requested[0]&&observed.intervalReturnedVelocity[0]==returned.returnedVelocity[0]);
    NpcReplicaNativeVelocityReturned(first);assert(!ReadReplica().rows[0].velocityProbe.returned&&ReadReplica().rows[0].velocityProbe.rejectedReturns==1);
    memcpy(physical[0]+0x1B0,output,sizeof(output));NpcReplicaNativeVelocityReturned(second);
    assert(ReadReplica().rows[0].velocityProbe.returns==2);
    // Expired input still follows the existing neutral policy, and gaps never
    // become elapsed simulation intervals or modify a source capture clock.
    now+=251;NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,input,.02f,output,&second));
    assert(output[0]==0&&output[2]==0&&!ReadReplica().rows[0].velocityProbe.continuous);
    assert(ReadReplica().rows[0].velocityProbe.wallIntervalMs==251);
    const auto returns=ReadReplica().rows[0].velocityProbe.returns;
    W(bodies[0],0x50,99);NpcReplicaNativeVelocityReturned(second);
    assert(ReadReplica().rows[0].velocityProbe.returns==returns&&!ReadReplica().rows[0].velocityProbe.returned);
    // Wrong phase / invalid timestep produces no token or receipt.
    second=first;assert(!NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3ECD09,input,.02f,output,&second)&&!second.serial);
}
void VelocityClockConversion(){
    using namespace aimp;
    // The real source timeline supplies the elapsed interval, not a guessed
    // frame rate or the unrelated late engine delta. No physics is simulated.
    Setup();Baseline(0,1);Moving(0);
    float input[4]={.25f,-2.f,.75f,7.f},output[4]{};NpcReplicaVelocityToken token;
    auto invoke=[&](float dt=.016f){
        assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,input,dt,output,&token));
        assert(output[1]==input[1]&&output[3]==input[3]);
        return ReadReplica().rows[0].velocityProbe;
    };
    auto p=invoke();
    assert(p.clockNeeded&&!p.clockValid&&p.clockHold&&!p.eligible&&output[0]==0&&output[2]==0);
    assert(replicaSlots[0].runtime.velocityClock.primed&&p.presentationClockMs==now);
    now+=16;p=invoke();
    assert(p.clockValid&&!p.clockHold&&!p.nativeLimited&&std::fabs(p.clockRatio-1)<.000001f);
    assert(p.presentationElapsedMs==16&&std::fabs(output[0]-p.sourceRequested[0])<.000001f);
    const auto sourceTime=replicaSlots[0].input.desired.sampleTimeMs;
    // Retained v164 failure: engine delta1/360 at callbacks43ms apart.
    // The v165 input advances43ms of source-second velocity, regardless of it.
    MotionClock(1.0/360,.00343154348f);now+=43;p=invoke(.00343154348f);
    assert(p.clockValid&&p.presentationElapsedMs==43&&std::fabs(p.engineDelta-1.f/360)<.0000001f);
    assert(std::fabs(output[0]*p.nativeDt-p.sourceRequested[0]*.043f)<.000001f);
    assert(std::fabs(p.clockRatio-.043f/.00343154348f)<.00001f);
    assert(replicaSlots[0].input.desired.sampleTimeMs==sourceTime&&Actor(0).root[0]==1&&Actor(0).physics[0]==1);
    MotionClock(.096);now+=96;p=invoke();
    assert(p.clockValid&&p.presentationElapsedMs==96&&std::fabs(p.clockRatio-6)<.00001f);
    // The same authority clock tick cannot pay for a second native step.
    const auto priorHolds=p.clockHolds;p=invoke();
    assert(p.clockHold&&!p.clockValid&&!p.eligible&&p.clockHolds==priorHolds+1&&output[0]==0&&output[2]==0);

    NativeMotionClockCursor cursor;NativeMotionClock clock;const npc_position::Epoch epoch{1,2,2,2};
    assert(!cursor.Step(epoch,50,2,1000,clock));
    assert(cursor.Step(epoch,50,2,1250,clock)&&clock.presentationElapsedMs==250);
    ReplicaRuntime r;ReplicaIntent in;r.row.target[0]=10;float x=0,z=0;
    ReplicaDesiredHorizontal(r,in,x,z);assert(x==3&&z==0);
    MotionClock(.001,.0011f);
    assert(NativeMotionClockVelocity(replicaBase,ReplicaCopy,.0011f,60.f,x,z,clock));
    assert(clock.valid&&clock.limited&&std::fabs(x-80)<.00001f&&z==0&&std::hypot(x,60.f)<=100.00001f);
    assert(!cursor.Step(epoch,50,2,1250,clock)); // Duplicate.
    assert(!cursor.Step(epoch,50,2,1249,clock)&&cursor.previousMs==1250); // Backwards cannot spend an old interval again.
    assert(!cursor.Step(epoch,50,2,1250,clock)&&cursor.previousMs==1250); // Catching up is still a duplicate.
    assert(cursor.Step(epoch,50,2,1265,clock)&&clock.presentationElapsedMs==15);
    assert(!cursor.Step(epoch,50,2,1516,clock)); // Long frame is not catch-up.
    assert(cursor.Step(epoch,50,2,1532,clock));
    auto otherEpoch=epoch;++otherEpoch.hostNonce;
    assert(!cursor.Step(otherEpoch,50,2,1548,clock));
    assert(!cursor.Step(otherEpoch,51,2,1564,clock));
    assert(!cursor.Step(otherEpoch,51,3,1580,clock));
    cursor.Reset();assert(!cursor.primed);
    assert(!cursor.Step(epoch,50,2,0xfffffff0u,clock));
    assert(cursor.Step(epoch,50,2,0x10,clock)&&clock.presentationElapsedMs==32);
    assert(!cursor.Step({},50,2,0x20,clock)&&!cursor.primed);

    Setup();Baseline(0,1);Moving(0);invoke();
    uint32_t sequence=2;
    auto advance=[&](uint32_t elapsed){now+=elapsed;auto s=State(0,1.5f,++sequence);s.sampleTimeMs=now;
        assert(NpcReplicaNativeSubmit(Actor(0),s,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));};
    // Preserve native Y's100m/native-second envelope after source conversion.
    advance(250);MotionClock(.0027777778,.0011f);input[1]=60.f;p=invoke(.0011f);
    assert(p.nativeLimited&&p.nativeLimitCalls==1&&std::hypot(output[0],output[1])<=100.00001f);
    input[1]=-2.f;
    // Invalid/paused native phases hold without borrowing their elapsed time.
    for(double delta:{0.,-.01,.250001,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()}){
        advance(16);MotionClock(delta);p=invoke();
        assert(p.clockNeeded&&!p.clockValid&&p.clockHold&&!p.eligible&&output[0]==0&&output[2]==0);
        assert(std::isfinite(p.engineDelta)&&std::isfinite(p.clockRatio));
    }
    advance(16);MotionClock(.016,.0005f);p=invoke(.005f);
    assert(p.clockHold&&output[0]==0&&output[2]==0); // Unsupported native fallback.
    const auto held=p.clockHolds;
    advance(5);MotionClock(.005,.005f);p=invoke(.005f);
    assert(p.clockValid&&!p.clockHold&&p.clockHolds==held&&output[0]>0); // Real200Hz remains valid.
    advance(16);MotionClock(.096);F(image,0x1308850,62.6f);p=invoke();
    assert(p.clockValid&&p.readNativeDt!=.016f&&std::fabs(p.clockRatio-1)<.000001f);
    advance(16);F(image,0x1308850,0);assert(invoke().clockHold);
    // A fresh packet after a long callback gap must not turn251ms into motion.
    advance(251);MotionClock(.016);p=invoke();
    assert(p.clockHold&&p.presentationElapsedMs==0&&output[0]==0&&output[2]==0);
    advance(16);assert(invoke().clockValid);
    now+=251;NpcReplicaNativeSchedulerTick(P(bodies[0]));p=invoke();
    assert(output[0]==0&&output[2]==0&&!p.clockNeeded&&!replicaSlots[0].runtime.velocityClock.primed);
    // Actual paired ownership, not only its input flag, discards the interval.
    advance(1);p=invoke();assert(p.clockHold);
    npcPairedOwnedTest=[](const NpcPositionActor&,uint64_t){return true;};now+=16;
    assert(!NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,input,.016f,output,&token));
    assert(!replicaSlots[0].runtime.velocityClock.primed);
    npcPairedOwnedTest=nullptr;advance(16);assert(invoke().clockHold);
    advance(16);assert(invoke().clockValid);
    // Genuine idle advances the cursor but needs neither conversion nor a
    // spurious clock fault, even while the native clock is paused.
    Setup();Baseline(0,1);MotionClock(0);p=invoke();
    assert(output[0]==0&&output[2]==0&&!p.clockNeeded&&!p.clockHold);
    fakeReplicaGeneration=3;
    assert(!NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,input,.016f,output,&token)&&!token.serial);
    assert(!replicaSlots[0].runtime.velocityClock.primed);
    Setup();Baseline(0,1);Moving(0);
    assert(!replicaSlots[0].runtime.velocityClock.primed&&ReadReplica().rows[0].velocityProbe.clockHolds==0);
}
}
void ConcurrentFixedBaselineNeutrality(){
    using namespace aimp;Setup();
    for(unsigned i=0;i<Actors;++i){assert(NpcReplicaNativeSubmit(Actor(i),State(i,float(i+1)),now));
        NpcReplicaNativeSchedulerTick(P(bodies[i]));assert(replicaSlots[i].runtime.correctionPending);}
    const float native[4]={17.f,-2.f,-91.4844666f,7.f};float selected[4]{};
    const auto hold=[&](unsigned i){NpcReplicaVelocityToken token;
        assert(NpcReplicaNativePrepareVelocity(P(wrappers[i]),replicaBase+0x3FFB7C,native,.00438612467f,selected,&token));
        assert(selected[0]==0&&selected[2]==0&&selected[1]==native[1]&&selected[3]==native[3]);
        assert(!replicaSlots[i].runtime.row.velocityProbe.eligible); // No following-convergence credit.
        float x=0,z=0;memcpy(&x,bodies[i]+0x70,4);memcpy(&z,bodies[i]+0x78,4);
        x+=selected[0]*.00438612467f;z+=selected[2]*.00438612467f;
        F(bodies[i],0x70,x);F(physical[i],0x120,x);F(bodies[i],0x78,z);F(physical[i],0x128,z);
    };
    for(unsigned i=0;i<Actors;++i)hold(i);
    NpcReplicaNativePhysicsTick();for(unsigned i=0;i<Actors;++i)assert(resets[i]==1&&replicaSlots[i].runtime.verifying);
    // Losing one actor's authority cannot neutralize its native command or
    // weaken the other seven independently owned baseline proofs.
    gates[3]=false;assert(!NpcReplicaNativePrepareVelocity(P(wrappers[3]),replicaBase+0x3FFB7C,native,.01f,selected));
    for(unsigned i=0;i<Actors;++i)if(i!=3)hold(i);gates[3]=true;
    npcPairedOwnedTest=[](const NpcPositionActor& a,uint64_t){return a.id==15;};
    assert(!NpcReplicaNativePrepareVelocity(P(wrappers[3]),replicaBase+0x3FFB7C,native,.01f,selected));npcPairedOwnedTest=nullptr;
    for(unsigned phase=0;phase<2;++phase){now+=50;for(unsigned i=0;i<Actors;++i)hold(i);NpcReplicaNativePhysicsTick();}
    for(unsigned i=0;i<Actors;++i){const auto& r=replicaSlots[i].runtime;
        assert(r.baseline&&!r.verifying&&!r.fault&&r.correctionAt==10000&&r.row.correctionVerified==1&&resets[i]==1);}
}
int main(){using namespace aimp;static_assert(sizeof(uintptr_t)==4);unsigned cases=0;
    ConcurrentFixedBaselineNeutrality();++cases;
    VelocityReceipts();++cases;
    VelocityClockConversion();++cases;
    Setup();assert(NpcReplicaNativeSubmit(Actor(0),State(0,1),now));assert(!creates[0]&&!resets[0]);NpcReplicaNativeSchedulerTick(P(player));assert(!creates[0]&&!resets[0]);++cases;
    Setup();Baseline(0,1);assert(ReadReplica().correctionVerified==1);Moving(0);assert(replicaSlots[0].runtime.handle.control&&ReplicaWord(P(steering[0])+0x194)==1);++cases;
    Setup();Baseline(0,1);Baseline(1,4);Moving(0);Moving(1);assert(ReadReplica().ownedRequests==2&&ReadReplica().activeOwners==2);++cases;
    now+=251;NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativeSchedulerTick(P(bodies[1]));assert(stops[0]==1&&stops[1]==1&&releases[0]==1&&releases[1]==1&&gates[0]&&gates[1]);assert(ReadReplica().held==2);++cases;
    assert(NpcReplicaNativeSubmit(Actor(0),State(0,1.5f,3),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(submits[0]==2&&submits[1]==1);++cases;
    NpcReplicaNativeRemove(Actor(0).path);assert(releases[0]==1);NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(releases[0]==2&&!gates[0]&&gates[1]);++cases;
    assert(NpcReplicaNativeSubmit(Actor(0),State(0,1,4),now));++cases;
    Setup();Baseline(0,1);Moving(0);W(steering[0],0x194,3);NpcReplicaNativeReset();NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(ReplicaWord(P(steering[0])+0x194)==3&&releases[0]==1&&ReadReplica().bound==0);++cases;
    Setup();Baseline(0,1);Moving(0);fakeReplicaGeneration=3;NpcReplicaNativePhysicsTick();assert(!stops[0]&&!releases[0]&&ReadReplica().bound==0);++cases;
    Setup();Baseline(0,1);Moving(0);W(bodies[0],0x50,99);NpcReplicaNativeSchedulerTick(P(player));assert(!stops[0]&&!releases[0]&&ReadReplica().bound==0);++cases;
    Setup();gateAllowed=false;assert(NpcReplicaNativeSubmit(Actor(0),State(0,1),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();assert(!creates[0]&&!resets[0]);++cases;
    Setup();assert(NpcReplicaNativeSubmit(Actor(0),State(0,1),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));W(aux[0],0xE0,333);NpcReplicaNativePhysicsTick();assert(!resets[0]&&!ReadReplica().errors&&!strcmp(ReadReplica().rows[0].state,"controller_reset_waits"));++cases;
    Setup();Baseline(0,1);nativeAccept=false;assert(NpcReplicaNativeSubmit(Actor(0),State(0,1.5f,2),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(submits[0]==1&&releases[0]==1&&ReadReplica().errors==1);++cases;
    Setup();Baseline(0,1);assert(!NpcReplicaNativeSubmit(Actor(0),State(0,2,1),now));auto wrong=State(0,2,2);wrong.epoch.hostNonce=99;assert(!NpcReplicaNativeSubmit(Actor(0),wrong,now));++cases;
    Setup();Baseline(0,1);Moving(0);bodies[0][0x297]=1;NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(releases[0]==1&&gates[0]&&ReadReplica().held==1);++cases;
    Setup();assert(NpcReplicaNativeSubmit(Actor(0),State(0,20),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();assert(resets[0]==1&&!creates[0]);++cases; // a first placement goes anywhere
    Setup();Baseline(0,10.5f);assert(resets[0]==1&&ReadReplica().rows[0].root[0]==10.5f);
    assert(NpcReplicaNativeSubmit(Actor(0),State(0,0,2),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();
    assert(resets[0]==1&&ReadReplica().held==1);++cases; // Following still uses 8m, not the initial envelope.
    Setup();Baseline(0,1);W(bodies[0],0x2CF0,2);Moving(0);assert(submits[0]==1&&permits==1);
    NpcReplicaNativeReset();NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(releases[0]==1&&!gates[0]);++cases;
    // Closing movement ownership cannot reopen autonomous AI while native
    // pair cleanup still owns the actor. HP0 does not short-circuit that fence.
    Setup();Baseline(0,1);Moving(0);
    npcPairedOwnedTest=[](const NpcPositionActor& actor,uint64_t){return actor.id==12;};
    NpcReplicaNativeReset();NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();
    assert(releases[0]==1&&gates[0]&&ReadReplica().bound==1);
    assert(!strcmp(ReadReplica().rows[0].state,"closing_native_pair_cleanup"));
    W(bodies[0],0x33C,0);NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();
    assert(gates[0]&&ReadReplica().bound==1&&releases[0]==1);
    npcPairedOwnedTest=nullptr;NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(!gates[0]&&ReadReplica().bound==0);++cases;
    // The physics-only release opportunity follows the same pair fence.
    Setup();Baseline(0,1);
    npcPairedOwnedTest=[](const NpcPositionActor& actor,uint64_t){return actor.id==12;};
    NpcReplicaNativeReset();NpcReplicaNativePhysicsTick();assert(gates[0]&&ReadReplica().bound==1);
    npcPairedOwnedTest=nullptr;NpcReplicaNativePhysicsTick();assert(!gates[0]&&ReadReplica().bound==0);++cases;
    Setup();assert(NpcReplicaNativeSubmit(Actor(0),State(0,1),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();F(physical[0],0x120,5);now+=100;NpcReplicaNativePhysicsTick();assert(ReadReplica().errors==1&&resets[0]==1);NpcReplicaNativePhysicsTick();assert(resets[0]==1);++cases;
    Setup();Baseline(0,1);Moving(0);for(unsigned i=0;i<700;++i){now+=100;assert(NpcReplicaNativeSubmit(Actor(0),State(0,1.5f,i+3),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));}assert(submits[0]==1&&!releases[0]);++cases;
    const auto json=NpcReplicaNativeJson();assert(json.find("\"ownedRequests\":1")!=std::string::npos&&json.find("\"targetRoot\":[")!=std::string::npos&&json.find("\"gate\":{")!=std::string::npos);++cases;
    Setup();W(bodies[0],0x2CF0,5);bodies[0][0x297]=1;auto pairedActor=Actor(0);pairedActor.paired=true;
    assert(NpcReplicaNativeSubmit(pairedActor,State(0,1),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();assert(gates[0]&&!resets[0]&&ReadReplica().held==1);
    W(bodies[0],0x2CF0,1);bodies[0][0x297]=0;NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();assert(resets[0]==1);++cases;
    Setup();Baseline(0,1);Moving(0);gates[0]=false;NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(releases[0]==1&&ReadReplica().errors==0&&ReadReplica().activeOwners==0);
    gates[0]=true;NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(submits[0]==2&&ReadReplica().activeOwners==1);++cases;
    Setup();Baseline(0,1);Moving(0);now+=251;NpcReplicaNativeSchedulerTick(P(bodies[0]));F(bodies[0],0x70,1.2f);F(physical[0],0x120,1.2f);NpcReplicaNativePhysicsTick();
    assert(ReadReplica().rows[0].root[0]==1.2f&&ReadReplica().rows[0].held&&!ReadReplica().rows[0].converged&&resets[0]==1&&releases[0]==1);++cases;
    Setup();assert(NpcReplicaNativeSubmit(Actor(0),State(0,1),now));NpcReplicaNativeReset();NpcReplicaNativePhysicsTick();assert(ReadReplica().bound==0&&!creates[0]&&!resets[0]);
    assert(NpcReplicaNativeSubmit(Actor(0),State(0,1,2),now));++cases;
    // Source-timed velocity ignores irregular packet receipt spacing.
    Setup();Baseline(0,1);auto timed=State(0,1.15f,2);timed.sampleTimeMs=1000;assert(NpcReplicaNativeSubmit(Actor(0),timed,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    now+=180;timed=State(0,1.25f,3);timed.sampleTimeMs=1100;assert(NpcReplicaNativeSubmit(Actor(0),timed,now));
    F(bodies[0],0x70,1.25f);F(physical[0],0x120,1.25f);NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(submits[0]==1&&!stops[0]&&replicaSlots[0].input.velocityValid&&std::fabs(replicaSlots[0].input.velocity[0]-1.0f)<.001f);++cases;
    float incoming[4]={.4f,-2.5f,.3f,7.0f},replacement[4]{};
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    assert(replacement[0]==0&&replacement[2]==0&&ReadReplica().rows[0].velocityProbe.clockHold);
    now+=16;NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    // Feed-forward1m/source-second plus3/s feedback for16ms extrapolation.
    assert(std::fabs(replacement[0]-1.048f)<.001f&&replacement[1]==incoming[1]&&replacement[2]==0&&replacement[3]==incoming[3]);++cases;
    const auto velocityCalls=ReadReplica().rows[0].velocityCalls;
    assert(!NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3ECD09,incoming,.016f,replacement));
    assert(!NpcReplicaNativePrepareVelocity(P(wrappers[1]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    assert(!NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.2f,replacement));
    assert(!NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,0,replacement));
    assert(ReadReplica().rows[0].velocityCalls==velocityCalls);++cases;
    // A moving path retains one request at an exact sample; true idle cancels.
    now+=100;timed=State(0,1.25f,4);timed.sampleTimeMs=1200;assert(NpcReplicaNativeSubmit(Actor(0),timed,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(stops[0]==1&&releases[0]==1);assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    assert(replacement[0]==0&&replacement[2]==0&&replacement[1]==-2.5f&&gates[0]);++cases;
    now+=251;NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));assert(replacement[0]==0&&replacement[2]==0&&replacement[1]==-2.5f);++cases;
    Setup();Baseline(0,1);timed=State(0,1.1f,2);timed.sampleTimeMs=1000;assert(NpcReplicaNativeSubmit(Actor(0),timed,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    now+=100;timed=State(0,1.4f,3);timed.sampleTimeMs=1100;assert(NpcReplicaNativeSubmit(Actor(0),timed,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement)&&replacement[0]==0);
    now+=16;NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));assert(std::hypot(replacement[0],replacement[2])<=3.001f&&replacement[0]>0);++cases;
    now+=34;NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(ReadReplica().rows[0].predictionMs==50&&ReadReplica().rows[0].target[0]>1.54f);++cases;
    // Equal ticks with changed coordinates, gaps and impossible jumps are not velocities.
    ReplicaIntent old,next;old.desired=State(0,0);old.desired.sampleTimeMs=100;old.velocityValid=true;old.velocity[0]=1;
    next.desired=State(0,.1f,2);next.desired.sampleTimeMs=100;ReplicaDeriveVelocity(next,old,npc_kind::Android);assert(!next.velocityValid);
    next.desired.sampleTimeMs=400;ReplicaDeriveVelocity(next,old,npc_kind::Android);assert(!next.velocityValid);
    next.desired.sampleTimeMs=200;next.desired.root[0]=10;ReplicaDeriveVelocity(next,old,npc_kind::Android);assert(!next.velocityValid);++cases;
    // UInt32 source clock wrap is valid; native actor IDs still stay local.
    old.desired.sampleTimeMs=0xfffffff0;next.desired.sampleTimeMs=84;next.desired.root[0]=.1f;ReplicaDeriveVelocity(next,old,npc_kind::Android);assert(next.velocityValid&&std::fabs(next.velocity[0]-1)<.001f);
    next.desired.incarnation++;ReplicaDeriveVelocity(next,old,npc_kind::Android);assert(!next.velocityValid);++cases;
    AlienEnvelope();cases+=4;
    AlienHiddenGravity();cases+=1;
    AlienPairedAlignment();DriveGoesOn();cases+=2;
    HidingKillOwnsReplica();++cases;
    Setup();Baseline(0,1);Baseline(1,4);Moving(0);Moving(1);
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[1]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    assert(ReadReplica().rows[0].velocityCalls==1&&ReadReplica().rows[1].velocityCalls==1);++cases;
    // Disabled controllers and non-Android replacement profiles never receive
    // even a zero-velocity override. Preserve native Y/W and the original call.
    image[0x1307A48+0xA8]=0;
    assert(!NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    image[0x1307A48+0xA8]=1;W(physical[0],8,0);
    assert(!NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    W(physical[0],8,1);W(profiles[0],4,1);
    assert(!NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));++cases;
    // Production buffered path: the selected source sample (not latest packet)
    // reaches both the owned steering request and actual velocity consumer.
    Setup();replicaPlaybackDelayMs=100;
    timed=State(0,1,1);timed.sampleTimeMs=1000;
    assert(NpcReplicaNativeSubmit(Actor(0),timed,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();
    now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();assert(replicaSlots[0].runtime.baseline);
    // A native idle invocation establishes this actor's authority clock before
    // movement. Packet sample time and local callback time stay different.
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    assert(replacement[0]==0&&replicaSlots[0].runtime.velocityClock.previousMs==1000);
    timed=State(0,1.2f,2);timed.sampleTimeMs=1100;assert(NpcReplicaNativeSubmit(Actor(0),timed,now));
    now+=50;NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(submits[0]==1);
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    auto sampled=ReadReplica().rows[0];
    assert(sampled.interpolated&&sampled.presentationTimeMs==1050&&std::fabs(sampled.target[0]-1.1f)<.001f);
    assert(std::fabs(sampled.velocityProbe.sourceRequested[0]-2.3f)<.001f&&sampled.velocityProbe.presentationElapsedMs==50);
    assert(std::fabs(replacement[0]*.016f-2.3f*.050f)<.0001f&&replacement[1]==incoming[1]&&replacement[3]==incoming[3]);
    now+=100;F(bodies[0],0x70,1.2f);F(physical[0],0x120,1.2f);
    NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(submits[0]==1&&stops[0]==0); // One missing frame must not retire motion.
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    sampled=ReadReplica().rows[0];assert(sampled.extrapolationMs==50&&std::fabs(sampled.target[0]-1.3f)<.001f);
    auto oldTime=timed;oldTime.sequence=3;oldTime.sampleTimeMs=1090;assert(!NpcReplicaNativeSubmit(Actor(0),oldTime,now));
    now+=251;NpcReplicaNativeSchedulerTick(P(bodies[0]));assert(stops[0]==1&&gates[0]);
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement)&&replacement[0]==0);
    NpcReplicaNativeReset();NpcReplicaNativePhysicsTick();assert(ReadReplica().bound==0);++cases;
    // Dedicated native type4 heading requests: these calls are doubles. Body
    // yaw changes below are explicit observed-state fixtures, NOT a turn model.
    Setup();Baseline(0,1);Turn(0);auto heading=ReadReplica().rows[0];
    assert(heading.headingRequested&&heading.headingSubmitted==1&&!heading.headingConverged&&heading.converged);
    assert(heading.bodyYaw==0&&std::fabs(heading.headingError-1.2f)<.0001f&&headingCreates[0]==1&&!creates[0]);
    assert(ReplicaWord(P(bodies[0])+0x174)==0&&ReplicaWord(P(steering[0])+0x194)==2); // No body yaw/speed writes.
    assert(NpcReplicaNativePrepareVelocity(P(wrappers[0]),replicaBase+0x3FFB7C,incoming,.016f,replacement));
    assert(replacement[0]==0&&replacement[2]==0&&replacement[1]==incoming[1]&&replacement[3]==incoming[3]);++cases;
    Turn(0,-1.3f,3);float requested=0;memcpy(&requested,allocations[0]+12+0x28,4);
    assert(std::fabs(requested+1.3f)<.0001f&&headingCreates[0]==1&&submits[0]==1&&!releases[0]);++cases;
    NpcReplicaNativeRemove(Actor(0).path);NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(stops[0]==1&&releases[0]==1&&!gates[0]&&ReadReplica().bound==0);++cases;
    // Movement and heading share one exact request lease, with teardown before
    // either direction of the switch. Position arrival alone is not yaw success.
    Setup();Baseline(0,1);Moving(0);Turn(0,1.2f,3);
    assert(stops[0]==1&&releases[0]==1&&headingCreates[0]==1&&creates[0]==1&&replicaSlots[0].runtime.requestType==4);
    assert(NpcReplicaNativeSubmit(Actor(0),State(0,1.5f,4),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(stops[0]==2&&releases[0]==2&&creates[0]==2&&replicaSlots[0].runtime.requestType==9&&!ReadReplica().rows[0].headingRequested);++cases;
    // Native completion retires the handle. Independent finite yaw readback
    // and shortest-angle error decide heading convergence, not submit success.
    Setup();Baseline(0,1);Turn(0);F(bodies[0],0x174,1.2f);W(allocations[0],12+12,3);
    NpcReplicaNativeSchedulerTick(P(bodies[0]));heading=ReadReplica().rows[0];
    assert(heading.headingConverged&&!heading.headingRequested&&heading.yawReadbackValid&&stops[0]==1&&releases[0]==1&&headingCreates[0]==1);++cases;
    Setup();Baseline(0,1);F(bodies[0],0x174,3.13f);Turn(0,-3.13f);
    assert(!headingCreates[0]&&ReadReplica().rows[0].headingConverged);++cases;
    Setup();Baseline(0,1);F(bodies[0],0x174,std::numeric_limits<float>::quiet_NaN());Turn(0);
    assert(!headingCreates[0]&&!ReadReplica().rows[0].yawReadbackValid&&!ReadReplica().rows[0].headingConverged);++cases;
    // Invalid/no-longer-authored heading is not continued from an old packet.
    Setup();Baseline(0,1);Turn(0);assert(NpcReplicaNativeSubmit(Actor(0),State(0,1,3),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(releases[0]==1&&!ReadReplica().rows[0].headingRequested);++cases;
    for(unsigned reason=0;reason<5;++reason){
        Setup();Baseline(0,1);Turn(0);
        if(reason==0)now+=251;
        else if(reason==1)bodies[0][0x297]=1;
        else if(reason==2)W(bodies[0],0x33C,0);
        else if(reason==3){auto dead=Heading(0,1.2f,3);dead.health=0;assert(NpcReplicaNativeSubmit(Actor(0),dead,now));}
        else gates[0]=false;
        NpcReplicaNativeSchedulerTick(P(bodies[0]));
        assert(stops[0]==1&&releases[0]==1&&!ReadReplica().rows[0].headingRequested&&!ReadReplica().rows[0].headingConverged);++cases;
    }
    Setup();Baseline(0,1);Turn(0);fakeReplicaGeneration=3;NpcReplicaNativePhysicsTick();
    assert(!stops[0]&&!releases[0]&&ReadReplica().bound==0);++cases;
    Setup();Baseline(0,1);Turn(0);W(bodies[0],0x50,99);NpcReplicaNativeSchedulerTick(P(player));
    assert(!stops[0]&&!releases[0]&&ReadReplica().bound==0);++cases;
    Setup();Baseline(0,1);nativeAccept=false;Turn(0);
    assert(headingCreates[0]==1&&stops[0]==1&&releases[0]==1&&ReadReplica().errors==1&&!ReadReplica().rows[0].headingRequested);++cases;
    Setup();Baseline(0,1);Turn(0);W(allocations[0],12+0x10,9);NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(!stops[0]&&!releases[0]&&ReadReplica().errors==1&&ReadReplica().rows[0].abandoned==1);++cases;
    // All eight authored-actor slots use independent requests and readback;
    // the unrelated local player remains untouched. Production has18 slots.
    Setup();for(unsigned i=0;i<Actors;++i)Baseline(i,3.f*i+1.f);
    for(unsigned i=0;i<Actors;++i)Turn(i,i%2?-.9f:.9f);
    assert(ReadReplica().ownedRequests==Actors&&ReadReplica().activeOwners==Actors);
    for(unsigned i=0;i<Actors;++i)assert(headingCreates[i]==1&&submits[i]==1&&ReplicaWord(P(bodies[i])+0x174)==0);
    assert(ReplicaWord(P(player)+0x174)==0);NpcReplicaNativeReset();
    for(unsigned i=0;i<Actors;++i)NpcReplicaNativeSchedulerTick(P(bodies[i]));
    assert(ReadReplica().bound==0&&Sum(stops)==Actors&&Sum(releases)==Actors);++cases;
    const auto headingJson=NpcReplicaNativeJson();assert(headingJson.find("\"headingAvailable\":true")!=std::string::npos);++cases;
    Setup();replicaCreateHeading=nullptr;Baseline(0,1);Turn(0);
    assert(!headingCreates[0]&&ReadReplica().errors==0&&!ReadReplica().headingAvailable);
    assert(std::string(ReadReplica().rows[0].state)=="heading_unavailable"&&ReadReplica().movementAvailable);
    assert(NpcReplicaNativeSubmit(Actor(0),State(0,1.5f,3),now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
    assert(creates[0]==1&&submits[0]==1);++cases;
    // Death halts queued placement and verification immediately. A pending
    // paired Begin still needs its initial native baseline; only then can the
    // paired consumer take ownership and freeze ordinary movement.
    for(bool paired:{false,true})for(bool verifying:{false,true}){
        Setup();auto s=State(0,1);s.yawValid=true;s.yaw=0;
        assert(NpcReplicaNativeSubmit(Actor(0),s,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
        if(verifying){NpcReplicaNativePhysicsTick();assert(resets[0]==1&&replicaSlots[0].runtime.verifying);now+=100;}
        else assert(replicaSlots[0].runtime.correctionPending);
        s.sequence=2;s.paired=paired;s.health=paired?6400:0;
        assert(NpcReplicaNativeSubmit(Actor(0),s,now));const auto ticks=replicaSlots[0].runtime.verificationTicks;
        NpcReplicaNativePhysicsTick();heading=ReadReplica().rows[0];
        if(!paired){
            assert(resets[0]==unsigned(verifying)&&replicaSlots[0].runtime.verificationTicks==ticks&&!heading.correctionVerified);
            assert(heading.held&&!heading.converged&&!heading.headingConverged&&!heading.headingRequested);
        }else{
            assert(resets[0]==1&&replicaSlots[0].runtime.verifying&&!heading.correctionVerified);
            assert(replicaSlots[0].runtime.verificationTicks==(verifying?ticks+1:0));
            now+=50;NpcReplicaNativePhysicsTick();
            if(!verifying){now+=50;NpcReplicaNativePhysicsTick();}
            assert(replicaSlots[0].runtime.baseline&&ReadReplica().rows[0].correctionVerified==1);
            NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();heading=ReadReplica().rows[0];
            assert(resets[0]==1&&!heading.headingRequested&&heading.held&&!creates[0]&&!headingCreates[0]);
        }
        ++cases;
    }
    Setup();Baseline(0,1);Turn(0,0);assert(ReadReplica().rows[0].headingConverged);
    now+=251;NpcReplicaNativeSchedulerTick(P(bodies[0]));heading=ReadReplica().rows[0];
    assert(heading.held&&!heading.converged&&!heading.headingConverged);++cases;
    Setup();Baseline(0,1);Turn(0,0);auto& runtime=replicaSlots[0].runtime;
    assert(runtime.row.headingConverged);ReplicaFault(runtime,"test_fault");ReplicaMeasure(runtime);
    assert(!runtime.row.converged&&!runtime.row.headingConverged&&!runtime.row.headingRequested);++cases;
    for(bool paired:{false,true}){
        Setup();replicaPlaybackDelayMs=100;auto s=State(0,1);s.sampleTimeMs=1000;s.yawValid=true;s.yaw=0;
        assert(NpcReplicaNativeSubmit(Actor(0),s,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));NpcReplicaNativePhysicsTick();
        now+=50;NpcReplicaNativePhysicsTick();now+=50;NpcReplicaNativePhysicsTick();assert(replicaSlots[0].runtime.baseline);
        s.sequence=2;s.sampleTimeMs=1100;s.yaw=1;
        assert(NpcReplicaNativeSubmit(Actor(0),s,now));now+=50;NpcReplicaNativeSchedulerTick(P(bodies[0]));
        memcpy(&requested,allocations[0]+12+0x28,4);heading=ReadReplica().rows[0];
        assert(heading.interpolated&&heading.presentationTimeMs==1050&&std::fabs(requested-.5f)<.0001f&&heading.headingRequested);
        s.sequence=3;s.sampleTimeMs=1150;s.yaw=1.5f;s.paired=paired;s.health=paired?6400:0;
        assert(NpcReplicaNativeSubmit(Actor(0),s,now));NpcReplicaNativeSchedulerTick(P(bodies[0]));
        assert(stops[0]==1&&releases[0]==1&&!ReadReplica().rows[0].headingRequested&&ReadReplica().rows[0].held);++cases;
    }
    // Moving-facing diagnostics observe the last native pass BEFORE refreshing
    // type9, so refresh0 and the previous yaw cannot be disguised by our writes.
    Setup();Baseline(0,1);Moving(0);
    F(allocations[0],12+0x1C,.4f);allocations[0][12+0x34]=0;allocations[0][12+0x35]=0xAB;
    F(steering[0],0,.4f);F(steering[0],4,.7f);W(steering[0],8,1);F(steering[0],0x1C,-1.2f);
    memset(diagnosticAction,0,sizeof(diagnosticAction));W(diagnosticAction,0,replicaBase+0xEAC040);diagnosticAction[0x1A]=0x39;
    W(bodies[0],0x36C,P(diagnosticAction));
    unsigned char bodyBefore[sizeof(bodies[0])],steeringBefore[sizeof(steering[0])],requestBefore[sizeof(allocations[0])],actionBefore[sizeof(diagnosticAction)];
    memcpy(bodyBefore,bodies[0],sizeof(bodyBefore));memcpy(steeringBefore,steering[0],sizeof(steeringBefore));
    memcpy(requestBefore,allocations[0],sizeof(requestBefore));memcpy(actionBefore,diagnosticAction,sizeof(actionBefore));
    ReplicaReadHeadingProbe(replicaSlots[0].runtime);
    assert(!memcmp(bodyBefore,bodies[0],sizeof(bodyBefore))&&!memcmp(steeringBefore,steering[0],sizeof(steeringBefore))&&
           !memcmp(requestBefore,allocations[0],sizeof(requestBefore))&&!memcmp(actionBefore,diagnosticAction,sizeof(actionBefore)));++cases;
    now+=1;NpcReplicaNativeSchedulerTick(P(bodies[0]));auto probe=ReadReplica().rows[0].headingProbe;
    assert(probe.bindingValid&&probe.owned&&probe.requestValid&&probe.steeringValid&&probe.actionValid&&probe.thread&&probe.sampledMs==now);
    assert(probe.requestType==9&&probe.requestState==2&&probe.requestYaw==.4f&&probe.request34==0&&allocations[0][12+0x34]==1);
    assert(probe.steeringYaw==.4f&&probe.steeringRemaining==.7f&&probe.steering8==1&&probe.steeringFacing==-1.2f&&probe.actionType==0x39);
    NpcReplicaNativePhysicsTick();NpcReplicaNativeSchedulerTick(P(player));
    assert(ReadReplica().rows[0].headingProbe.visits==probe.visits);
    assert(NpcReplicaNativeJson().find("\"phase\":\"before_replica_schedule\"")!=std::string::npos);++cases;
    // Unknown/invalid observations are explicit and never serialized as NaN.
    F(steering[0],0,std::numeric_limits<float>::quiet_NaN());ReplicaReadHeadingProbe(replicaSlots[0].runtime);
    probe=ReadReplica().rows[0].headingProbe;assert(!probe.steeringValid&&probe.steeringYaw==0&&probe.steeringFacing==0&&probe.requestValid);
    W(allocations[0],12,0);ReplicaReadHeadingProbe(replicaSlots[0].runtime);
    probe=ReadReplica().rows[0].headingProbe;assert(!probe.requestValid&&probe.requestType==0&&probe.requestYaw==0);++cases;
    Setup();Baseline(0,1);Turn(0,1.2f);W(allocations[0],12+0x34,1);F(allocations[0],12+0x1C,-2.7f);
    ReplicaReadHeadingProbe(replicaSlots[0].runtime);probe=ReadReplica().rows[0].headingProbe;
    assert(probe.requestValid&&probe.requestType==4&&probe.requestYaw==1.2f&&probe.request34==1&&!probe.actionValid);
    gates[0]=false;ReplicaReadHeadingProbe(replicaSlots[0].runtime);probe=ReadReplica().rows[0].headingProbe;
    assert(probe.bindingValid&&!probe.owned&&!probe.requestValid&&probe.steeringValid);++cases;
    W(bodies[0],0x50,99);ReplicaReadHeadingProbe(replicaSlots[0].runtime);probe=replicaSlots[0].runtime.row.headingProbe;
    assert(!probe.bindingValid&&!probe.owned&&!probe.requestValid&&!probe.steeringValid&&!probe.actionValid);++cases;
    // Prepared source-boundary fixtures only: invoke the production operand
    // helper, never a machine-code hook. Native normalization/transform and
    // convergence require later native acceptance and are not simulated here.
    Setup();for(unsigned i=0;i<Actors;++i)Baseline(i,3.f*i+1.f);
    for(unsigned i=0;i<Actors;++i){
        Moving(i);auto state=State(i,3.f*i+1.5f,3);state.yawValid=true;state.yaw=i%2?-1.2f:1.2f;
        assert(NpcReplicaNativeSubmit(Actor(i),state,now));
        W(yawActions[i],0,replicaBase+(i%2?0xEABF80:0xEABE00));W(yawActions[i],4,P(bodies[i]));
        yawActions[i][0x19]=23;yawActions[i][0x1A]=i%2?56:55;
        W(bodies[i],0x36C,P(yawActions[i]));W(steering[i],8,i%2?7:8);
        ReplicaYawScope scope;assert(ReplicaYawStart(i,scope));replicaYawScope=&scope;
        float operand=.75f;ReplicaYawOperand(P(bodies[i]),&operand);
        assert(scope.replaced&&scope.selected&&std::fabs(operand-state.yaw)<.0001f);
        // Receipt/operand substitution cannot claim a native store/readback.
        assert(ReplicaWord(P(bodies[i])+0x174)==0);ReplicaYawReadback(scope);
        const auto& evidence=replicaSlots[i].movingHeading;
        assert(evidence.applied==1&&evidence.operandVisits==1&&evidence.verified==0&&!evidence.converged);
        assert(evidence.actionType==unsigned(i%2?56:55));replicaYawScope=nullptr;
    }assert(ReplicaWord(P(player)+0x174)==0);++cases;
    // v163's concrete missed consumers: an accepted type9 can remain in
    // native idle1, turn57 or stop59. Type4 can overlap the same transitions.
    // The exact action VT/serial plus owned request are authority; steering's
    // temporary mode is diagnostic, never a substitute actor identity.
    const unsigned yawTypes[]={1,55,56,57,59};
    const uintptr_t yawTables[]={0xDBB428,0xEABE00,0xEABF80,0xEAC040,0xEABEC0};
    for(unsigned requestType:{4u,9u})for(unsigned actionIndex=0;actionIndex<5;++actionIndex){
        Setup();Baseline(0,1);
        if(requestType==4)Turn(0);else {Moving(0);auto state=State(0,1.5f,3);state.yaw=1.2f;state.yawValid=true;assert(NpcReplicaNativeSubmit(Actor(0),state,now));}
        W(yawActions[0],0,replicaBase+yawTables[actionIndex]);W(yawActions[0],4,P(bodies[0]));
        yawActions[0][0x19]=23;yawActions[0][0x1A]=static_cast<unsigned char>(yawTypes[actionIndex]);
        W(bodies[0],0x36C,P(yawActions[0]));W(steering[0],8,0);bodies[0][0x261]=1;
        ReplicaYawScope s;assert(ReplicaYawStart(0,s)&&s.requestType==requestType&&s.rotationEnabled);replicaYawScope=&s;
        float finalYaw=-2.f;
        // Native261 decline/early return cannot gain rotation through14C0.
        assert(!ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+0x3C6E49,finalYaw)&&finalYaw==-2.f);
        float operand=0;ReplicaYawOperand(P(bodies[0]),&operand);assert(s.replaced&&s.selected&&std::fabs(operand-1.2f)<.0001f);
        for(auto caller:{uintptr_t(0x3C6E49),uintptr_t(0x3C6FFC)}){
            finalYaw=-2.f;assert(ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+caller,finalYaw)&&std::fabs(finalYaw-1.2f)<.0001f);
        }
        finalYaw=-2.f;
        assert(!ReplicaYawCommitArgument(P(player)+0x70,replicaBase+0x3C6E49,finalYaw)&&finalYaw==-2.f);
        assert(!ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+0x3C6E4A,finalYaw)&&finalYaw==-2.f);
        ++yawActions[0][0x19];assert(!ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+0x3C6E49,finalYaw)&&finalYaw==-2.f);--yawActions[0][0x19];
        W(yawActions[0],0,replicaBase+0xEAB450);assert(!ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+0x3C6E49,finalYaw));W(yawActions[0],0,replicaBase+yawTables[actionIndex]);
        replicaSlots[0].input.close=true;assert(!ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+0x3C6E49,finalYaw));replicaSlots[0].input.close=false;
        replicaSlots[0].input.desired.paired=true;assert(!ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+0x3C6E49,finalYaw));replicaSlots[0].input.desired.paired=false;
        W(bodies[0],0x33C,0);assert(!ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+0x3C6E49,finalYaw));W(bodies[0],0x33C,6400);
        W(allocations[0],12+12,4);assert(!ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+0x3C6E49,finalYaw));W(allocations[0],12+12,2);
        ++fakeReplicaGeneration;assert(!ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+0x3C6E49,finalYaw));--fakeReplicaGeneration;
        assert(finalYaw==-2.f);
        // No native store is simulated: post-call convergence remains false.
        ReplicaYawReadback(s);assert(!replicaSlots[0].movingHeading.converged&&replicaSlots[0].movingHeading.committed==2);
        assert(ReplicaWord(P(bodies[0])+0x174)==0);
        // Expiry between operand and final commit holds the CURRENT native
        // yaw; it cannot repeat the now-expired target or refresh source time.
        const auto receipt=replicaSlots[0].input.receivedAt;now+=251;F(bodies[0],0x174,.3f);finalYaw=-2.f;
        assert(ReplicaYawCommitArgument(P(bodies[0])+0x70,replicaBase+0x3C6E49,finalYaw)&&finalYaw==.3f&&!s.selected&&s.commitHolds==1);
        assert(replicaSlots[0].input.receivedAt==receipt);
        replicaYawScope=nullptr;ReplicaYawCommitHook(bodies[0]+0x70,nullptr,-.7f);
        float unchanged=0;memcpy(&unchanged,bodies[0]+0x174,4);
        assert(yawCommitCalls==1&&yawCommitRoot==P(bodies[0])+0x70&&yawCommitValue==-.7f&&unchanged==.3f);
        // An unrelated native14C0 call is forwarded exactly once and receives
        // no fabricated native write/readback from the fixture boundary.
        ++cases;
    }
    for(auto unsupported:{2u,3u,18u,58u,78u,79u})assert(!NpcReplicaOrdinaryYawAction(replicaBase,unsupported,replicaBase+0xDBB428));++cases;
    // Restore the live test scope used by the original revocation regressions.
    Setup();for(unsigned i=0;i<Actors;++i)Baseline(i,3.f*i+1.f);
    for(unsigned i=0;i<Actors;++i){Moving(i);auto state=State(i,3.f*i+1.5f,3);state.yaw=1.2f;state.yawValid=true;assert(NpcReplicaNativeSubmit(Actor(i),state,now));
        W(yawActions[i],0,replicaBase+0xEABE00);W(yawActions[i],4,P(bodies[i]));yawActions[i][0x19]=23;yawActions[i][0x1A]=55;
        W(bodies[i],0x36C,P(yawActions[i]));W(steering[i],8,8);}
    ReplicaYawScope yawScope;assert(ReplicaYawStart(0,yawScope));replicaYawScope=&yawScope;
    float yawOperand=.75f;ReplicaYawOperand(P(player),&yawOperand);assert(yawOperand==.75f&&!yawScope.visited);
    // Serial is native-local identity; a recycled action may not inherit yaw.
    ++yawActions[0][0x19];ReplicaYawOperand(P(bodies[0]),&yawOperand);assert(yawOperand==.75f&&!yawScope.replaced);
    --yawActions[0][0x19];replicaYawScope=nullptr;++cases;
    // Duplicate receipt must not extend the original250ms lease. A stale
    // exact ordinary request holds only its local angular operand at zero.
    const auto oldReceipt=replicaSlots[0].input.receivedAt;auto repeated=replicaSlots[0].input.desired;
    now+=251;assert(!NpcReplicaNativeSubmit(Actor(0),repeated,now));assert(replicaSlots[0].input.receivedAt==oldReceipt);
    yawScope={};assert(ReplicaYawStart(0,yawScope));replicaYawScope=&yawScope;yawOperand=.75f;
    ReplicaYawOperand(P(bodies[0]),&yawOperand);assert(yawOperand==0&&yawScope.replaced&&!yawScope.selected);
    ReplicaYawReadback(yawScope);assert(replicaSlots[0].movingHeading.holds==1);replicaYawScope=nullptr;++cases;
    // Revocation and outcomes invalidate a captured scope without an operand
    // write; neither a replacement body nor a paired action receives it.
    for(unsigned reason=0;reason<4;++reason){
        if(reason){replicaSlots[0].input.close=false;W(bodies[0],0x33C,6400);replicaSlots[0].input.desired.paired=false;}
        yawScope={};assert(ReplicaYawStart(0,yawScope));replicaYawScope=&yawScope;yawOperand=.75f;
        if(reason==0)NpcReplicaNativeRemove(Actor(0).path);
        else if(reason==1)W(bodies[0],0x33C,0);
        else if(reason==2)replicaSlots[0].input.desired.paired=true;
        else W(bodies[0],0x50,99);
        ReplicaYawOperand(P(bodies[0]),&yawOperand);assert(yawOperand==.75f&&!yawScope.replaced);replicaYawScope=nullptr;++cases;
    }
    // Authoritative despawn retires the exact request first and leaves the
    // decision gate owned until the lifecycle adapter's absence receipt.
    Setup();for(unsigned i=0;i<Actors;++i){Baseline(i,3.f*i+1.f);Moving(i);}
    const auto retiring=Actor(0);NpcReplicaNativeRemoveForLifecycle(retiring.path);
    replicaSlots[0].busy=true;assert(!NpcReplicaNativeLifecycleQuiescent(retiring));replicaSlots[0].busy=false;
    assert(!NpcReplicaNativeLifecycleQuiescent(retiring)&&gates[0]);NpcReplicaNativeSchedulerTick(retiring.body);
    assert(NpcReplicaNativeLifecycleQuiescent(retiring)&&gates[0]&&stops[0]==1&&releases[0]==1);
    for(unsigned i=1;i<Actors;++i)assert(gates[i]&&!stops[i]&&!releases[i]);++cases;
    // Admission regression: the first state per
    // actor rides the reliable lane and can trail the unreliable stream by >1 s.
    // Anchored on it, the shared timeline clock refused every later sample and
    // all replicas sat in stale_input_hold. The same later offset now re-anchors
    // it (3 arrivals across 100 ms), and a refused first sample allocates no slot.
    Setup();replicaPlaybackDelayMs=100;replicaRefusals={};
    {
        auto stale=State(0,1,1);stale.sampleTimeMs=now-1500;assert(NpcReplicaNativeSubmit(Actor(0),stale,now));
        auto fresh=State(0,1.1f,2);fresh.sampleTimeMs=now;assert(!NpcReplicaNativeSubmit(Actor(0),fresh,now));
        now+=10;auto other=State(1,4,1);other.sampleTimeMs=now;assert(!NpcReplicaNativeSubmit(Actor(1),other,now));
        assert(!replicaSlots[1].allocated);
        now+=40;fresh=State(0,1.2f,3);fresh.sampleTimeMs=now;assert(!NpcReplicaNativeSubmit(Actor(0),fresh,now));
        now+=60;fresh=State(0,1.3f,4);fresh.sampleTimeMs=now;assert(NpcReplicaNativeSubmit(Actor(0),fresh,now));
        assert(replicaTimelineClock.jumps==1&&replicaTimelineClock.At(now,0)==now);
        other=State(1,4.1f,2);other.sampleTimeMs=now;assert(NpcReplicaNativeSubmit(Actor(1),other,now)&&replicaSlots[1].allocated);
        assert(replicaRefusals.counts[RefuseClockDiscontinuity]==3&&replicaRefusals.last==RefuseClockDiscontinuity);
        const auto json=ReplicaRefusalJson();
        assert(json.find("\"clock_discontinuity\":3")!=std::string::npos&&json.find("\"jumps\":1")!=std::string::npos);
        // Ordinary reasons are named too.
        auto again=State(0,1.4f,4);again.sampleTimeMs=now+1;assert(!NpcReplicaNativeSubmit(Actor(0),again,now));
        assert(replicaRefusals.last==RefuseSequenceNotNewer);
        ++cases;
    }
    std::printf("Native NPC replica: %u production adapter checks passed; native calls are doubles.\n",cases);return 0;
}
