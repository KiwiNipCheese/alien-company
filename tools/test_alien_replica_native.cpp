// Production Alien scheduler/controller consumer with explicit native-call
// doubles. Integration of returned velocity below is a deterministic test
// model, never a claim about Havok collision, grounding or native convergence.
#include "game/alien_replica_native.cpp"
#include "npc_paired_test_stubs.h"
#include "hiding_kill_native_test_stubs.h"
#include <cassert>
#include <crtdbg.h>
#include <cstdio>
#include <limits>

namespace {
alignas(16) unsigned char image[0x1360000],body[0x4400],player[0x4400],steering[0x200],playerSteering[0x200];
alignas(16) unsigned char wrapper[0x30],physical[0x250],aux[0x250],executor[0x100],profile[0x20],allocation[0xE0];
alignas(16) unsigned char world[0x10],manager[0xC0],playerArray[4],shapeVtable[0x50],action[0x200],requestSentinel[8],requestNode[16];
alignas(16) unsigned char physicsWorld[0x60],simulation[0x90],jobQueue[16];
uint32_t now=10000,generation=2;unsigned creates=0,submits=0,stops=0,releases=0,resets=0,permits=0,forgets=0;
bool sectionInitialized=false,ownerValid=true,resetWorks=true,resetRevokes=false;
bool deferRequestMode=false,completeRetiredMovement=false;unsigned requestUpdates=0;
unsigned activityCancels=0;bool cancelChangesFlags=true;
unsigned yawSets=0,driveOriginals=0;bool yawWorks=true,nestExcluded=false;float nestedY=0;
unsigned hiddenEnters=0,hiddenExits=0,visibleRestores=0,idleTransitions=0,targetTransitions=0,sweepTransitions=0;
uint32_t nativeActionRevision=1,sourceRevision=0,animationRevision=0;bool animationRetiring=false,animationFailAfterConstruction=false;aimp::alien_activity::Sample sourceActivity;bool activityWorks=true,revokeOnUnhide=false;
float driveLocal=4.f,driveGravityAddition=3.f,driveStep=.02f;
aimp::AlienReplicaOwnerBinding binding;
aimp::AlienReplicaBirth deferredBirth;
bool birthControllerCandidate=false;unsigned birthControllerCalls=0;
uintptr_t P(void* p){return reinterpret_cast<uintptr_t>(p);}
void W(void* p,size_t at,uintptr_t value){const auto word=uint32_t(value);memcpy(static_cast<unsigned char*>(p)+at,&word,4);}
void F(void* p,size_t at,float value){memcpy(static_cast<unsigned char*>(p)+at,&value,4);}
float X(){float out=0;memcpy(&out,body+0x70,4);return out;}
void SetX(float value){F(body,0x70,value);F(physical,0x120,value);}
void SetY(float value){F(body,0x74,value);F(physical,0x124,value);}
uint32_t Clock(){return now;}
aimp::MotionHandle* __fastcall Create(void* owner,void*,aimp::MotionHandle* out){
    using namespace aimp;assert(P(owner)==P(body)+0x2CD0);++creates;memset(allocation,0,sizeof(allocation));
    W(allocation,0,motionBase+0xEC23C0);W(allocation,4,1);W(allocation,12,motionBase+0xEB19AC);
    W(allocation,12+0x10,9);W(allocation,12+0x14,P(owner));*out={uint32_t(P(allocation)+12),uint32_t(P(allocation))};return out;
}
aimp::MotionHandle* __fastcall CreatePath(void* owner,void*,aimp::MotionHandle* out){
    Create(owner,nullptr,out);W(allocation,12,aimp::motionBase+0xEB1A70);W(allocation,12+0x10,1);return out;
}
aimp::MotionHandle* __fastcall CreateActivity(void* owner,void*,aimp::MotionHandle* out){
    Create(owner,nullptr,out);W(allocation,12,aimp::motionBase+0xEB198C);W(allocation,12+0x10,5);return out;
}
void __fastcall PathTarget(void* request,void*,const float* point){assert(P(request)==P(allocation)+12);memcpy(allocation+12+0x50,point,12);}
bool __fastcall Submit(void* request,void*){
    using namespace aimp;assert(P(request)==P(allocation)+12&&permits>submits);++submits;
    const auto type=MotionWord(P(request)+0x10);
    if(type==9){assert(allocation[12+0x18]==0&&allocation[12+0x34]==1);
        W(action,0,motionBase+0xEABE00);action[0x1A]=55;}
    else if(type==5){assert(allocation[12+0x18]==1);W(body,0x2CD4,P(requestSentinel));W(body,0x2CD8,1);
        W(requestSentinel,0,P(requestNode));W(requestNode,8,P(request));W(requestNode,12,P(allocation));}
    else {assert(type==1&&allocation[12+0x18]==1);W(allocation,12+0x68,1);}
    W(allocation,24,2);W(body,0x2CF0,type==5?5:2);return true;
}
void __fastcall Stop(void* request,void*){assert(P(request)==P(allocation)+12);++stops;W(allocation,24,5);
    if(!deferRequestMode)W(body,0x2CF0,1);W(body,0x2CD8,0);W(requestSentinel,0,P(requestSentinel));}
void __fastcall RequestUpdate(void* component,void*){
    assert(P(component)==P(body)+0x2CD0);++requestUpdates;
    // Original288510 ->286F20/6AA50, explicitly after our pre282900 visit.
    if(!aimp::MotionWord(P(body)+0x2CD8)&&(action[8]&6))W(body,0x2CF0,1); //287AF0 vetoes unfinished action
    // Model a manager completion touching the prior request allocation after
    // its pre-list scheduler. The replacement must not exist until return.
    if(completeRetiredMovement)W(allocation,24,3);
}
void __fastcall CancelActivity(void* current,void*){assert(P(current)==P(action));++activityCancels;
    if(cancelChangesFlags){if(!(action[8]&6))action[8]|=0x10;action[8]|=0x26;}}
void __fastcall Release(aimp::MotionHandle* out,void*){assert(out->request==P(allocation)+12&&forgets>releases);++releases;W(allocation,4,0);*out={};}
void __fastcall Reset(void* entry,void*,const float* point){assert(P(entry)==binding.actor.entry);++resets;
    if(resetWorks){memcpy(body+0x70,point,12);memcpy(physical+0x120,point,12);}
    if(resetRevokes)ownerValid=false;}
void __fastcall YawSet(void* root,void*,float yaw){assert(P(root)==P(body)+0x70);++yawSets;if(yawWorks)F(body,0x174,std::remainder(yaw,6.28318530718f));}
void __fastcall EnterHidden(void* current,void*){assert(P(current)==P(action));++hiddenEnters;if(!activityWorks)return;
    ++nativeActionRevision;++action[0x19];W(action,0,aimp::motionBase+0xDBB1B8);action[0x1A]=77;body[0x2D9]=body[0x2DA]=1;body[0x263]=0;}
void __fastcall SetHidden(void* current,void*,bool hidden){assert(P(current)==P(body)&&!hidden);++hiddenExits;
    if(activityWorks)body[0x2D9]=body[0x2DA]=0;if(revokeOnUnhide)aimp::AlienReplicaNativeReset();}
void __fastcall LeaveHidden(void* current,void*){assert(P(current)==P(body));++visibleRestores;if(activityWorks)body[0x263]=1;}
void __fastcall IdleTransition(void* current,void*){assert(P(current)==P(action));++idleTransitions;
    assert(!body[0x2D9]&&!body[0x2DA]&&body[0x263]);if(activityWorks){++nativeActionRevision;++action[0x19];W(action,0,aimp::motionBase+0xEAD858);action[0x1A]=1;}}
void __fastcall TargetTransition(void* current,void*,const float* target){assert(P(current)==P(action));++targetTransitions;
    if(!activityWorks)return;++nativeActionRevision;++action[0x19];W(action,0,aimp::motionBase+0xDBB2A0);action[0x1A]=75;
    action[8]&=0xF9; // original1FC6 initializer, after the constructor
    memcpy(action+0x44,target,12);body[0x2D9]=body[0x2DA]=1;body[0x262]=body[0x263]=0;}
void __fastcall SweepTransition(void* current,void*,const float* target,uint32_t speed){assert(P(current)==P(action)&&speed<=2);++sweepTransitions;
    if(!activityWorks)return;++nativeActionRevision;++action[0x19];W(action,0,aimp::motionBase+0xDBB360);action[0x1A]=76;
    action[8]&=0xF9; // original2006 initializer, after the constructor
    memcpy(action+0x44,target,12);W(action,0x50,speed);body[0x2D9]=body[0x2DA]=1;body[0x262]=body[0x263]=0;}
void __fastcall DriveOriginal(void* entry,void*,void* packet){
    using namespace aimp;++driveOriginals;assert(P(entry)==binding.actor.entry);
    if(nestExcluded){nestExcluded=false;alignas(16) unsigned char nested[0xC0]{};
        DriveRun(entry,nested,motionBase+0x3F6D43);memcpy(&nestedY,nested+0xA4,4);}
    // Native timestep deliberately differs from the globals' reconstructed
    // reciprocal. Both original operand helpers use this actual packet value.
    // Actual3F6890 AA/globalmode2 bypasses both gates with a zero local vector.
    if(image[0x1307A48+0xAA]||MotionWord(P(manager)+0xB8)==2){image[0x1307A48+0xAA]=0;F(packet,0x88,driveStep);memset(static_cast<unsigned char*>(packet)+0xA0,0,16);return;}
    F(packet,0x88,driveStep);float local=driveLocal;
    const auto branch=DriveGravityBranch(body[0x263]!=0,&local);
    float xyz[3]={37.f,local+(branch==driveGravityOn?driveGravityAddition:0.f),-43.f};
    DriveYOperand(xyz+1);memcpy(static_cast<unsigned char*>(packet)+0xA0,xyz,12);
}
void Setup(){
    using namespace aimp;
    if(sectionInitialized)DeleteCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48));
    memset(image,0,sizeof(image));memset(body,0,sizeof(body));memset(player,0,sizeof(player));
    memset(steering,0,sizeof(steering));memset(playerSteering,0,sizeof(playerSteering));
    memset(wrapper,0,sizeof(wrapper));memset(physical,0,sizeof(physical));memset(aux,0,sizeof(aux));
    memset(executor,0,sizeof(executor));memset(profile,0,sizeof(profile));memset(allocation,0,sizeof(allocation));
    memset(manager,0,sizeof(manager));memset(action,0,sizeof(action));memset(physicsWorld,0,sizeof(physicsWorld));memset(simulation,0,sizeof(simulation));
    InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48));sectionInitialized=true;
    W(image,0x134EF40,P(manager));W(image,0x12F0C88,P(world));W(world,8,P(manager));
    W(manager,0x80,P(playerArray));W(manager,0x84,1);W(playerArray,0,P(player));
    motionBase=P(image);motionInstalled=motionVelocityInstalled=motionYawInstalled=motionDriveInstalled=true;
    W(image,0x130791C,P(physicsWorld));W(image,0x1307918,P(jobQueue));W(physicsWorld,8,P(simulation));W(simulation,0,motionBase+0x1019364);
    F(simulation,0x18,1.f);simulation[0x69]=0xA5; // unrelated adjacent byte must not affect native68 predicate
    motionSlots[0]={};motionSerial=motionDriveReceiptSerial=0;motionTimelineClock={};motionPlaybackDelayMs=0;motionNow=&Clock;
    deferredBirth={};birthControllerCandidate=false;birthControllerCalls=0;
    now=10000;generation=2;ownerValid=true;resetWorks=true;resetRevokes=false;creates=submits=stops=releases=resets=permits=forgets=0;
    deferRequestMode=completeRetiredMovement=false;requestUpdates=0;originalRequestUpdate=reinterpret_cast<MotionRequestUpdate>(&RequestUpdate);
    activityCancels=0;cancelChangesFlags=true;motionCancelActivity=reinterpret_cast<MotionActionTransition>(&CancelActivity);
    W(image,0xDBB2A0+0x34,motionBase+0x16E0);W(image,0xDBB360+0x34,motionBase+0x16E0);
    W(image,0xEADB58+0x34,motionBase+0x16E0);
    motionCreate=reinterpret_cast<MotionCreate>(&Create);motionCreateHeading=nullptr;
    motionCreateActivity=reinterpret_cast<MotionCreate>(&CreateActivity);
    motionTargetHidden=reinterpret_cast<MotionTargetTransition>(&TargetTransition);motionSweepHidden=reinterpret_cast<MotionSweepTransition>(&SweepTransition);
    motionCreatePath=reinterpret_cast<MotionCreate>(&CreatePath);motionPathTarget=reinterpret_cast<MotionPathTarget>(&PathTarget);
    motionSubmit=reinterpret_cast<MotionSubmit>(&Submit);motionStop=reinterpret_cast<MotionStop>(&Stop);
    motionRelease=reinterpret_cast<MotionRelease>(&Release);motionReset=reinterpret_cast<MotionReset>(&Reset);
    motionYawSet=reinterpret_cast<MotionYawSet>(&YawSet);yawSets=driveOriginals=0;yawWorks=true;nestExcluded=false;nestedY=0;
    motionEnterHidden=reinterpret_cast<MotionActionTransition>(&EnterHidden);motionLeaveHidden=reinterpret_cast<MotionActionTransition>(&LeaveHidden);
    motionIdleTransition=reinterpret_cast<MotionActionTransition>(&IdleTransition);motionHiddenSet=reinterpret_cast<MotionHiddenSet>(&SetHidden);
    hiddenEnters=hiddenExits=visibleRestores=idleTransitions=targetTransitions=sweepTransitions=0;nativeActionRevision=1;sourceRevision=animationRevision=0;animationRetiring=animationFailAfterConstruction=false;sourceActivity={};activityWorks=true;revokeOnUnhide=false;
    originalDriveInput=reinterpret_cast<DriveInputFn>(&DriveOriginal);driveDepth=0;driveSource={};driveSourceLease=0;
    driveTicket={};driveTicketSerial=0;driveWorld={};driveWorldSerial=0;driveLocal=4.f;driveGravityAddition=3.f;driveStep=.02f;
    for(auto& frame:driveFrames)frame={};driveGravityOn=1;driveGravityOff=2;
    npcPairedOwnedTest=nullptr;hiding_kill_test::owns=nullptr;
    const double engine=.0027777778;memcpy(image+0x12410C0,&engine,sizeof(engine));F(image,0x1308850,60.f);
    W(player,0,motionBase+0xEF5D80);W(player,0x50,1);W(player,0x7C8,999);W(player,0x42A8,P(playerSteering));
    W(image,0x1307A48+17*0xB0,P(player));W(shapeVtable,0x30,1);W(shapeVtable,0x40,2);
    W(image,0x1307A48,P(body));W(image,0x1307A48+12,P(wrapper));W(image,0x1307A48+0x44,P(aux));image[0x1307A48+0xA8]=1;
    W(body,0,motionBase+0xEF5D80);W(body,0x50,21);W(body,0x54,0xB360341C);W(body,0x58,0x183B2F86);W(body,0x7C8,500);
    W(body,0x64,P(profile));W(profile,4,1);W(body,0x34D8,P(executor));W(executor,0,motionBase+0xEEDF24);
    W(body,0x2CE0,P(requestSentinel)+4);W(requestSentinel,4,P(requestSentinel)+4);
    W(executor,12,P(body));W(executor,16,21);W(body,0x2CD0,P(body));W(body,0x2CF0,1);W(body,0x33C,16000);
    W(body,0x42A8,P(steering));W(body,0x42AC,600);W(steering,0x194,2);
    // Profilekind1 native25BDD0->256430 idle differs from generic1/DBB428.
    W(body,0x36C,P(action));W(action,0,motionBase+0xEAD858);W(action,4,P(body));action[0x1A]=1;
    body[0x263]=1;
    W(wrapper,16,P(physical));W(physical,0,motionBase+0x1013974);W(physical,8,1);W(physical,0xE0,P(shapeVtable));
    W(aux,8,1);W(aux,0xE0,P(shapeVtable));
    binding={};binding.authority=11;binding.self=22;binding.epoch={33,44,1,2};binding.incarnation=1;
    auto& a=binding.actor;a.id=21;a.generation=2;a.body=P(body);a.entry=motionBase+0x1307A48;a.physical=P(physical);a.health=16000;
    a.path.count=6;a.path.ids={0x4AF05BFE,0x7560F209,0x6B437243,0x0E1D6202,0xDD350CAA,0xB360341C};
}
aimp::npc_position::State Source(uint32_t sequence,uint32_t at,float x){
    aimp::npc_position::State s;s.epoch=binding.epoch;s.incarnation=binding.incarnation;s.path=binding.actor.path;
    s.sequence=sequence;s.sampleTimeMs=at;s.health=16000;s.root[0]=s.physics[0]=x;return s;
}
bool SendState(const aimp::npc_position::State& state,uint32_t mode=2,const aimp::alien_activity::Sample* activity=nullptr,uint32_t driveSequence=0,uint32_t driveSegment=0){
    aimp::alien_activity::Sample observed{state.sampleTimeMs,1,false,false,false};if(activity)observed=*activity;
    if(!observed.actionRevision){observed.actionRevision=sourceRevision?sourceRevision:1;
        if(sourceRevision&&!aimp::alien_activity::SameAction(observed,sourceActivity))++observed.actionRevision;}
    sourceRevision=observed.actionRevision;sourceActivity=observed;
    return aimp::AlienReplicaNativeSubmitActivity(binding,observed,now)&&aimp::AlienReplicaNativeSubmit(binding,state,now,mode,driveSequence,driveSegment);
}
void Send(uint32_t sequence,float x){assert(SendState(Source(sequence,now,x)));}
// Explicit solver/setter double for ordinary fixture calls. Production still
// executes its original collision solver and785160 exactly once; this models
// only the norm-limited command/readback, not physical world travel.
void RunReplicaDrive(void* entry,unsigned char* packet,uintptr_t caller,float acceptedLimit=100.f,float* result=nullptr,int supportY=0){
    using namespace aimp;DriveRun(entry,packet,caller);
    auto& receipt=motionSlots[0].runtime.driveReceipt;
    if(!receipt.pending||receipt.inflight||caller!=motionBase+0x3FF97B)return;
    auto* velocity=reinterpret_cast<float*>(packet-0x280);memcpy(velocity,packet+0xA0,12);
    if(supportY==1)velocity[1]=0;else if(supportY==-1)velocity[1]=-velocity[1]; // explicit contact/state-solver double
    else if(supportY==2&&velocity[1]>.001f)velocity[1]=0; // original3F4250 flat-support positive-up projection
    assert(acceptedLimit>=0&&acceptedLimit<=100.f);
    const double norm=std::sqrt(double(velocity[0])*velocity[0]+double(velocity[1])*velocity[1]+double(velocity[2])*velocity[2]);
    if(norm>acceptedLimit){const auto scale=float(acceptedLimit/norm);for(unsigned i=0;i<3;++i)velocity[i]*=scale;}velocity[3]=9;
    alignas(16) float replacement[4]{};
    const bool replace=AlienReplicaNativePrepareVelocity(P(wrapper),motionBase+0x3FFB7C,velocity,driveStep,replacement);
    const float* sent=replace?replacement:velocity;
    const auto token=AlienReplicaNativeVelocityBegin(P(wrapper),motionBase+0x3FFB7C,velocity,sent,driveStep);assert(token);
    memcpy(physical+0x1B0,sent,12);if(result)memcpy(result,sent,16);AlienReplicaNativeVelocityReturned(token);
}
void FollowingVelocity(float dt,float result[4]){
    alignas(16) unsigned char stack[0x340]{};driveStep=dt;
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),stack+0x280,aimp::motionBase+0x3FF97B,100.f,result);
}
uint64_t SourceWorldStartDouble(int result=0){
    using namespace aimp;const auto token=DriveWorldStart(P(physicsWorld),P(jobQueue),.02f,motionBase+0x3F757A);assert(token);
    assert(TryAcquireSRWLockExclusive(&driveSourceLock));ReleaseSRWLockExclusive(&driveSourceLock);
    if(result==0){F(simulation,0x1C,.02f);simulation[0x68]=1;}
    DriveWorldStarted(token,result);return token;
}
void SourceWorldJoinDouble(int result=0){
    using namespace aimp;const auto token=DriveWorldJoinBegin(P(physicsWorld),P(jobQueue),0,motionBase+0x3F75D2);assert(token);
    assert(TryAcquireSRWLockExclusive(&driveSourceLock));ReleaseSRWLockExclusive(&driveSourceLock);
    float before=0,dt=0;memcpy(&before,simulation+0x18,4);memcpy(&dt,simulation+0x1C,4);
    if(result==0)F(simulation,0x18,before+dt);simulation[0x68]=0;
    DriveWorldJoined(token,result);
}
void SourceWorldCheckpointDouble(){SourceWorldStartDouble();SourceWorldJoinDouble();aimp::AlienReplicaNativePhysicsTick();}
void Baseline(){
    using namespace aimp;Send(1,0);AlienReplicaNativeSchedulerTick(P(body));assert(!resets);
    AlienReplicaNativePhysicsTick();assert(resets==1&&!motionSlots[0].runtime.baseline);
    // Real source movement continues during the unchanged two-read/100ms proof.
    now=10050;Send(2,.315f);AlienReplicaNativePhysicsTick();assert(!motionSlots[0].runtime.baseline);
    now=10100;Send(3,.630f);AlienReplicaNativePhysicsTick();
    assert(motionSlots[0].runtime.baseline&&motionSlots[0].runtime.row.correctionVerified==1&&X()==0);
    assert(!creates&&motionSlots[0].runtime.handoff.verified);
}
void MeasuredMovingHandoff(){
    using namespace aimp;Setup();Baseline();
    // v165 measured failure: 6.3m/s, 100ms fixed reset verification, then75ms
    // until the scheduler reaches this actor. Ordinary .75m is exceeded.
    now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));
    auto row=AlienReplicaNativeRead();assert(creates==1&&submits==1&&resets==1&&row.handoff.active);
    assert(row.row.error>.75f&&!row.row.converged&&row.row.ownedRequests==1&&row.handoff.nativeRequests==1);
    assert(!strcmp(row.state,"following_native_baseline_handoff"));
    float input[4]={0,-2.f,0,7.f},output[4]{};constexpr float dt=1.f/60.f;
    FollowingVelocity(dt,output);
    assert(output[0]==0&&output[3]==9.f); // First source-clock interval only primes.
    for(unsigned i=1;i<=5;++i){now=10175+i*43;Send(4+i,6.3f*((now-10000)*.001f));AlienReplicaNativeSchedulerTick(P(body));
        FollowingVelocity(dt,output);assert(output[3]==9.f);
        SetX(X()+output[0]*dt); // Explicit integration double, no native grounding claim.
        AlienReplicaNativePhysicsTick();
    }
    row=AlienReplicaNativeRead();assert(!row.failed&&!row.handoff.active&&row.handoff.completed==1);
    assert(row.handoff.velocitySelections>0&&row.row.error<=.75f&&resets==1&&creates==1&&submits==1);
    assert(!strcmp(row.state,"following_native_movement"));
    // The one-use transition does not alter the ordinary correction trigger.
    now=11100;Send(10,X()+1.1f);AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();
    assert(resets==2&&!motionSlots[0].runtime.handoff.verified);
    AlienReplicaNativeReset();AlienReplicaNativeSchedulerTick(P(body));assert(!AlienReplicaNativeBusy());
    assert(stops==releases&&stops==1);
}
void BlockedNativeBodyExpires(){
    using namespace aimp;Setup();Baseline();now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));
    float input[4]={1,-25.f,2,9},out[4]{};FollowingVelocity(.02f,out);
    for(unsigned i=1;i<=4;++i){now=10175+43*i;Send(4+i,6.3f*((now-10000)*.001f));AlienReplicaNativeSchedulerTick(P(body));
        FollowingVelocity(.02f,out);assert(out[3]==9);}
    // Collision/obstruction double leaves the body stationary. A fresh packet
    // cannot extend the native250ms deadline or earn a new reset attempt.
    now=10351;Send(9,2.2113f);AlienReplicaNativeSchedulerTick(P(body));auto row=AlienReplicaNativeRead();
    assert(row.failed&&!strcmp(row.state,"baseline_follow_handoff_expired")&&row.handoff.expired==1);
    assert(resets==1&&creates==1&&stops==1&&releases==1&&!row.row.converged);
    AlienReplicaNativeReset();AlienReplicaNativeSchedulerTick(P(body));assert(!AlienReplicaNativeBusy());
}
void OrdinaryCorrectionIntervalKeepsNativeNeutralReceipt(){
    using namespace aimp;Setup();Baseline();W(body,0x2CD4,P(requestSentinel));W(requestSentinel,0,P(requestSentinel));
    now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));float out[4]{};
    FollowingVelocity(.02f,out);
    for(unsigned i=1;i<=5;++i){now=10175+i*43;Send(4+i,6.3f*((now-10000)*.001f));AlienReplicaNativeSchedulerTick(P(body));
        FollowingVelocity(.02f,out);SetX(X()+out[0]*.02f);AlienReplicaNativePhysicsTick();}
    auto& r=motionSlots[0].runtime;assert(!r.fault&&r.handoff.completed==1);
    // A fresh source resumes after the previous returned physical proof has
    // expired. The existing .75m correction rule and1000ms interval still apply.
    now+=251;Send(10,X()+.8f);AlienReplicaNativeSchedulerTick(P(body));
    assert(!r.fault&&!r.requestType&&!r.correctionPending&&r.row.held&&resets==1);
    assert(!strcmp(r.row.state,"awaiting_native_correction_interval"));
    const auto corrected=r.lastCorrection,received=motionSlots[0].input.receivedAt;
    FollowingVelocity(.02f,out);assert(!r.fault&&out[0]==0&&out[2]==0&&out[1]==3);
    assert(AlienReplicaNativeRead().drivePhase.neutral&&r.lastCorrection==corrected&&motionSlots[0].input.receivedAt==received);
    now=corrected+1000;Send(11,X()+.8f);AlienReplicaNativeSchedulerTick(P(body));
    assert(!r.fault&&r.correctionPending&&!r.verifying&&resets==1);
    FollowingVelocity(.02f,out);assert(!r.fault&&out[0]==0&&out[2]==0);
    AlienReplicaNativePhysicsTick();assert(!r.fault&&r.verifying&&resets==2);
}
void ExactEvidenceAndExpiry(){
    using namespace aimp;Setup();const auto origin=Source(1,10000,0);auto moving=Source(2,10175,1.1025f);
    float root[3]{},velocity[3]={6.3f,0,0};AlienMotionHandoff h;
    auto prime=[&](){h={};h.Pin(origin,2,10000);h.Verified(10100);};
    prime();assert(h.Select(moving,2,10175,10175,false,velocity,root,0)==AlienMotionHandoff::Decision::Wait);
    assert(h.Select(moving,2,10351,10351,true,velocity,root,0)==AlienMotionHandoff::Decision::Expired&&h.expired==1);
    assert(h.Select(moving,2,10352,10352,true,velocity,root,0)==AlienMotionHandoff::Decision::Expired&&h.expired==1);
    prime();assert(h.Select(moving,2,10175,9924,true,velocity,root,0)==AlienMotionHandoff::Decision::Wait);
    prime();auto wrong=moving;++wrong.epoch.hostNonce;assert(h.Select(wrong,2,10175,10175,true,velocity,root,0)==AlienMotionHandoff::Decision::Wait&&!h.pinned);
    prime();assert(h.Select(moving,3,10175,10175,true,velocity,root,0)==AlienMotionHandoff::Decision::Wait&&!h.pinned);
    prime();auto discontinuity=moving;discontinuity.root[0]=3;assert(h.Select(discontinuity,2,10175,10175,true,velocity,root,0)==AlienMotionHandoff::Decision::Wait);
    prime();assert(h.Select(moving,2,10175,10175,true,velocity,root,.11f)==AlienMotionHandoff::Decision::Wait);
    prime();auto vertical=moving;vertical.root[1]=.751f;assert(h.Select(vertical,2,10175,10175,true,velocity,root,0)==AlienMotionHandoff::Decision::Wait);
    prime();velocity[1]=3.01f;assert(h.Select(moving,2,10175,10175,true,velocity,root,0)==AlienMotionHandoff::Decision::Wait);velocity[1]=0;
    prime();assert(h.Select(moving,2,10175,10175,true,velocity,root,0)==AlienMotionHandoff::Decision::Following);
    root[0]=.7f;assert(h.Select(moving,2,10200,10175,true,velocity,root,0)==AlienMotionHandoff::Decision::Ordinary&&h.completed==1);
    root[0]=0;assert(h.Select(moving,2,10201,10175,true,velocity,root,0)==AlienMotionHandoff::Decision::Ordinary&&!h.active);
    // uint32 clock wrap retains one source/physical interval and one deadline.
    auto wrappedOrigin=origin;wrappedOrigin.sampleTimeMs=UINT32_MAX-49;moving.sampleTimeMs=125;
    h={};h.Pin(wrappedOrigin,2,UINT32_MAX-49);h.Verified(50);
    assert(h.Select(moving,2,125,125,true,velocity,root,0)==AlienMotionHandoff::Decision::Following);
    assert(h.Select(moving,2,301,301,true,velocity,root,0)==AlienMotionHandoff::Decision::Expired);
}
void TraversalSpendsHandoff(){
    using namespace aimp;Setup();Baseline();assert(motionSlots[0].runtime.handoff.pinned);
    alien_traversal::Event event;event.revision=1;event.sequence=1;event.sourceMs=event.beganMs=now;event.goal[0]=2;
    assert(AlienReplicaNativeSubmitTraversal(binding,event,now));AlienReplicaNativeSchedulerTick(P(body));
    auto row=AlienReplicaNativeRead();assert(!row.failed&&row.traversalOwned&&row.traversalApplied.revision==1);
    assert(!row.handoff.pinned&&!row.handoff.active&&!row.handoff.failed);
    // Native path remains active beyond the former handoff deadline; genuine
    // same-action heartbeats keep only its own existing source lease alive.
    for(unsigned i=1;i<=4;++i){now+=100;Send(3+i,.63f);event.sequence=1+i;event.sourceMs=now;
        assert(AlienReplicaNativeSubmitTraversalHeartbeat(binding,event,now));AlienReplicaNativeSchedulerTick(P(body));}
    assert(!AlienReplicaNativeRead().failed);
    event.sequence++;event.sourceMs=now;event.phase=alien_traversal::Phase::Ended;event.end=alien_traversal::End::Completed;
    W(allocation,24,3);assert(AlienReplicaNativeSubmitTraversal(binding,event,now));AlienReplicaNativeSchedulerTick(P(body));
    AlienReplicaNativeSchedulerTick(P(body));assert(!AlienReplicaNativeRead().failed&&!AlienReplicaNativeRead().traversalOwned);
    AlienReplicaNativeReset();AlienReplicaNativeSchedulerTick(P(body));assert(!AlienReplicaNativeBusy());
}
void NativeDriveOperandAndLease(){
    using namespace aimp;Setup();Baseline();now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));
    alien_drive::Sample sample{1,1,now,true,true,10.,1.};
    assert(AlienReplicaNativeSubmitDrive(binding,sample,now));alignas(16) unsigned char replicaStack[0x340]{};auto* packet=replicaStack+0x280;
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    auto value=[&](){float y=0;memcpy(&y,packet+0xA4,4);return y;};
    assert(driveOriginals==1&&!AlienReplicaNativeRead().failed&&std::fabs(value())<.0001f);
    now+=50;Send(5,1.4175f);++sample.sequence;sample.sourceMs=now;sample.displacement+=.325;sample.simulationSeconds+=.05;
    assert(AlienReplicaNativeSubmitDrive(binding,sample,now));nestExcluded=true;
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    assert(driveOriginals==3&&std::fabs(nestedY-7.f)<.0001f&&std::fabs(value()-16.25f)<.0002f);
    assert(std::fabs(AlienReplicaNativeRead().driveNativeDt-.02f)<.00001f);
    // A duplicate native service call spends no source displacement twice.
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);assert(std::fabs(value())<.0001f);
    // Same depth, excluded reset caller AFTER an eligible frame: stale TLS
    // must not select the old authority or zero the native local contribution.
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3F6D43);assert(std::fabs(value()-7.f)<.0001f);
    ownerValid=false;RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);assert(std::fabs(value()-7.f)<.0001f);
}
void CommandLedgerPreservesLimitedIntervals(){
    using namespace aimp;AlienDriveLedger ledger;
    alien_drive::Selected selected{{1,1,1000,true,false,0,.01},1000,true,false};double metres=0;
    assert(!ledger.Offer(selected,1000,metres)&&ledger.primed);
    selected.sample={2,1,1094,true,false,.556535031,.0155656091};selected.time=1094;
    assert(ledger.Offer(selected,1094,metres)&&std::fabs(metres-.556535031)<1e-9);
    assert(!ledger.pending[0].attempted);
    assert(ledger.Accept(metres,.4,1094)&&ledger.count==1&&std::fabs(ledger.Debt()-.156535031)<1e-9);
    assert(ledger.pending[0].attempted&&ledger.pending[0].firstAttemptedAt==1094&&ledger.pending[0].queuedAt==1094);
    // Same selected endpoint offers only unaccepted debt, never a new interval.
    assert(ledger.Offer(selected,1100,metres)&&ledger.count==1);
    assert(ledger.Accept(metres,metres,1100)&&!ledger.count);
    assert(!ledger.Offer(selected,1101,metres)&&metres==0);
    auto sameMillisecond=selected;sameMillisecond.sample.sequence++;sameMillisecond.sample.displacement+=.01;
    sameMillisecond.sample.simulationSeconds+=.002;
    assert(ledger.Offer(sameMillisecond,1102,metres)&&std::fabs(metres-.01)<1e-9);
    assert(ledger.Accept(metres,metres,1102)&&!ledger.Offer(sameMillisecond,1103,metres));
    selected=sameMillisecond;
    selected.sample={4,1,1190,true,false,.856535031,.019};selected.time=1190;
    assert(ledger.Offer(selected,1190,metres)&&ledger.Accept(metres,0,1190));
    const auto deadline=ledger.pending[0].queuedAt;
    selected.sample={5,1,1284,true,false,.956535031,.021};selected.time=1284;
    assert(ledger.Offer(selected,1284,metres)&&ledger.pending[0].queuedAt==deadline);
    assert(!ledger.Check(deadline+251)&&ledger.failed); // retries cannot renew old debt
    ledger.Reset();selected={{1,1,2000,true,true,0,.01},2000,true,false};assert(!ledger.Offer(selected,2000,metres));
    selected.sample={2,1,2050,true,true,.2,.02};selected.time=2050;assert(ledger.Offer(selected,2050,metres));
    selected.sample={3,1,2100,true,false,0,.03};selected.time=2100;assert(ledger.Offer(selected,2100,metres)&&std::fabs(metres-.2)<1e-9);
    assert(ledger.count==2&&ledger.Accept(metres,.2,2100)); // reversal is retained behind the positive interval
    assert(ledger.Offer(selected,2101,metres)&&std::fabs(metres+.2)<1e-9);
    assert(ledger.Accept(metres,.1,2101)&&ledger.count==1); // opposing support creates no credit
    assert(ledger.Accept(metres,-.2,2101)&&!ledger.count);
    MotionRuntime held;held.baseline=true;held.driveCursor=ledger;held.driveCursor.Offer(selected,2101,metres);
    selected.sample={4,1,2150,true,false,.3,.04};selected.time=2150;assert(held.driveCursor.Offer(selected,2150,metres));
    const auto heldDebt=held.driveCursor.Debt();const auto heldClock=held.driveCursor.time;
    MotionHold(held,"awaiting_same_lifetime_activity");assert(held.driveCursor.Debt()==heldDebt&&held.driveCursor.time==heldClock);
    assert(MotionStopOwned(held)&&held.driveCursor.Debt()==heldDebt&&held.driveCursor.time==heldClock);
    DriveScope heldScope;heldScope.runtime=held;assert(DriveKeepCommandCursor(heldScope));
    assert(!held.driveCursor.Check(2401)); // native holds cannot renew the original2150 deadline
    ledger.Reset();selected={{1,1,3000,true,false,0,.01},3000,true,false};ledger.Offer(selected,3000,metres);
    selected.sample={2,1,3050,true,false,.2,.02};selected.time=3050;assert(ledger.Offer(selected,3050,metres));
    selected.sample={3,2,3100,true,false,.1,.01};selected.time=3100;
    assert(!ledger.Offer(selected,3100,metres)&&ledger.failed); // real reset/segment cannot silently erase debt
    Setup();auto origin=Source(1,now,0);AlienMotionHandoff handoff;handoff.Pin(origin,generation,now);handoff.Verified(now+100);
    auto moving=Source(2,now+175,0);moving.root[1]=moving.physics[1]=1.1f;float velocity[3]={0,6.3f,0},root[3]{};
    assert(handoff.Select(moving,generation,now+175,now+175,true,velocity,root,0)==AlienMotionHandoff::Decision::Wait);
    assert(handoff.Select(moving,generation,now+175,now+175,true,velocity,root,0,true,.5)==AlienMotionHandoff::Decision::Wait);
    assert(handoff.Select(moving,generation,now+175,now+175,true,velocity,root,0,true,1.1)==AlienMotionHandoff::Decision::Following);
    assert(handoff.DeadlineExpired(now+351)); // exact command evidence cannot renew the physical convergence deadline
}
void DeferredBirthControllerBoundary(){
    using namespace aimp;Setup();SetY(2.f);
    deferredBirth.source=Source(5,now-50,0);deferredBirth.source.yawValid=true;
    deferredBirth.source.root[1]=deferredBirth.source.physics[1]=2.f;
    deferredBirth.activity={now-50,77,true,true,true};deferredBirth.activity.actionRevision=3;
    deferredBirth.drive={8,1,now-50,true,false,2.,.02};deferredBirth.sourceMode=2;
    deferredBirth.receivedAt=now-50;deferredBirth.factoryAt=now;
    deferredBirth.factoryBody=P(body);deferredBirth.factoryId=binding.actor.id;deferredBirth.factoryGeneration=generation;
    memcpy(deferredBirth.factoryRoot,deferredBirth.source.root,12);memcpy(deferredBirth.factoryPhysics,deferredBirth.source.physics,12);
    birthControllerCandidate=true;
    alignas(16) unsigned char stack[0x340]{};auto* packet=stack+0x280;
    DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3F6D43);
    assert(!birthControllerCalls&&!motionSlots[0].allocated); // excluded caller cannot create a slot
    image[0x1307A48+0xAA]=1;
    DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    assert(!birthControllerCalls&&!motionSlots[0].allocated&&!image[0x1307A48+0xAA]);
    // Native initialization is allowed to replace the pre-controller idle.
    // Submission happens only after this transition, before the same original.
    EnterHidden(action,nullptr);const auto finalRevision=nativeActionRevision;
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    auto& r=motionSlots[0].runtime;
    assert(birthControllerCalls==1&&r.birthPending&&r.birthActionRevision==finalRevision);
    assert(r.driveNeutral==1&&r.birthControllerReturned&&!r.birthVerified&&!r.baseline&&!r.fault);
    assert(r.velocityClock.primed&&r.velocityClock.previousMs==MotionSelected(motionSlots[0],now).presentationClock);
    assert(r.birth.receivedAt==now-50&&r.birth.factoryAt==now&&!resets);
    AlienReplicaNativePhysicsTick();assert(r.birthVerified&&r.baseline&&!r.birthPending);
    assert(driveOriginals==3&&!birthControllerCandidate);
    AlienReplicaNativeSchedulerTick(P(body));
    assert(r.handoff.birth&&r.handoff.pinned&&r.handoff.verified&&!r.handoff.used&&!r.handoff.active);
    assert(r.handoff.correctedAt==deferredBirth.factoryAt&&!resets&&!r.row.correctionVerified);
    now+=100;auto newer=deferredBirth.source;newer.sequence++;newer.sampleTimeMs=now;
    newer.root[1]=newer.physics[1]=3.6f;auto activity=deferredBirth.activity;activity.sourceMs=now;
    auto drive=deferredBirth.drive;drive.sequence++;drive.sourceMs=now;drive.displacement=3.6;drive.simulationSeconds=.036;
    assert(SendState(newer,2,&activity)&&AlienReplicaNativeSubmitDrive(binding,drive,now));
    AlienReplicaNativeSchedulerTick(P(body));assert(r.handoff.active&&!r.row.held&&!r.fault);
    driveStep=.004f;
    for(unsigned step=0;step<4;++step){
        RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
        // Explicit fixture physics integrates only returned accepted credit.
        SetY(2.f+float(r.driveCursor.credited));AlienReplicaNativePhysicsTick();AlienReplicaNativeSchedulerTick(P(body));
    }
    assert(!r.fault&&r.handoff.begun==1&&r.handoff.completed==1&&!r.handoff.pinned&&!resets);
    assert(r.driveCursor.Debt()<.00001&&std::fabs(r.row.root[1]-3.6f)<.00001);
    // The boundary cannot repin a genuinely replaced token after submission.
    const auto originalBirth=deferredBirth;
    Setup();EnterHidden(action,nullptr);SetY(2.f);
    assert(AlienReplicaNativeSubmitBirth(binding,originalBirth));
    const auto pinnedRevision=motionSlots[0].runtime.birthActionRevision;
    EnterHidden(action,nullptr);AlienReplicaNativePhysicsTick();
    const auto& refused=motionSlots[0].runtime;
    assert(refused.fault&&!refused.birthVerified&&refused.birthActionRevision==pinnedRevision&&!resets);
}
void AdjustedFactoryBirthRequiresNativeAlignment(){
    using namespace aimp;
    auto prepare=[](){
        Setup();EnterHidden(action,nullptr);SetY(13.1875f);
        AlienReplicaBirth birth;birth.source=Source(8,now-203,0);birth.source.yawValid=true;
        birth.source.root[1]=birth.source.physics[1]=12.7204189f;
        birth.activity={birth.source.sampleTimeMs,76,true,true,false};birth.activity.actionRevision=2;birth.activity.speedIndex=2;
        birth.activity.target[0]=-27.9922085f;birth.activity.target[1]=12.1972046f;birth.activity.target[2]=-54.1120987f;
        birth.drive={10,1,birth.source.sampleTimeMs,true,false,12.7204,.127204};birth.sourceMode=5;
        birth.receivedAt=now-219;birth.factoryAt=now-125;birth.factoryBody=P(body);birth.factoryId=binding.actor.id;birth.factoryGeneration=generation;
        memcpy(birth.factoryRoot,birth.source.root,12);memcpy(birth.factoryPhysics,birth.source.physics,12);
        birth.factoryRoot[1]=birth.factoryPhysics[1]=13.1875f;return birth;
    };
    alignas(16) unsigned char stack[0x340]{};auto* packet=stack+0x280;
    auto run=[&](){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);};
    auto birth=prepare();assert(AlienReplicaNativeSubmitBirth(binding,birth));auto& r=motionSlots[0].runtime;
    assert(r.birthAlignmentRequired&&!r.baseline&&!resets);
    run();assert(r.birthControllerReturned);AlienReplicaNativePhysicsTick();
    assert(resets==1&&r.birthAlignmentIssued&&r.birthAlignmentReturned&&!r.birthControllerReturned&&!r.birthVerified);
    assert(!memcmp(r.birth.factoryRoot,birth.factoryRoot,12)&&r.birth.factoryAt==birth.factoryAt);
    image[0x1307A48+0xAA]=1; // native3ECCA0 marks the next controller input for bypass
    run();assert(!r.birthControllerReturned&&!image[0x1307A48+0xAA]);
    AlienReplicaNativePhysicsTick();assert(!r.birthVerified&&resets==1); // no post-reset controller return
    auto source=birth.source;auto activity=birth.activity;
    auto heartbeat=[&](unsigned elapsed){now+=elapsed;++source.sequence;source.sampleTimeMs=now;activity.sourceMs=now;
        assert(SendState(source,5,&activity));};
    heartbeat(50);run();AlienReplicaNativePhysicsTick();
    assert(!r.birthVerified&&r.birthAlignmentTicks==1&&resets==1);
    heartbeat(50);run();AlienReplicaNativePhysicsTick();
    assert(r.birthVerified&&r.baseline&&r.birthAlignmentVerified&&r.row.correctionVerified==1&&resets==1);
    assert(r.handoff.correctedAt==birth.factoryAt&&r.driveCursor.credited==0&&!r.fault);
    assert(AlienReplicaNativeJson().find("\"alignmentVerified\":true")!=std::string::npos);
    AlienReplicaNativeReset();AlienReplicaNativeSchedulerTick(P(body));assert(!AlienReplicaNativeBusy());
    // Native return without movement cannot establish physical convergence.
    birth=prepare();resetWorks=false;assert(AlienReplicaNativeSubmitBirth(binding,birth));run();AlienReplicaNativePhysicsTick();
    now+=10;run();AlienReplicaNativePhysicsTick();assert(motionSlots[0].runtime.fault&&!motionSlots[0].runtime.baseline&&resets==1);
    birth=prepare();resetRevokes=true;assert(AlienReplicaNativeSubmitBirth(binding,birth));run();AlienReplicaNativePhysicsTick();
    assert(motionSlots[0].runtime.fault&&!motionSlots[0].runtime.birthVerified&&resets==1);
    birth=prepare();assert(AlienReplicaNativeSubmitBirth(binding,birth));run();AlienReplicaNativePhysicsTick();
    now=birth.factoryAt+251;AlienReplicaNativePhysicsTick();assert(motionSlots[0].runtime.fault&&!motionSlots[0].runtime.birthVerified&&resets==1);
    // Changed physical shapes and offsets outside the existing reset envelope
    // are refused. This path is not permission to accept a displaced baseline.
    birth=prepare();assert(AlienReplicaNativeSubmitBirth(binding,birth));run();W(aux,8,0);AlienReplicaNativePhysicsTick();
    assert(motionSlots[0].runtime.fault&&!resets);
    birth=prepare();birth.factoryRoot[1]=birth.factoryPhysics[1]=birth.source.root[1]+.751f;
    assert(!AlienReplicaNativeSubmitBirth(binding,birth)&&!motionSlots[0].allocated&&!resets);
    birth=prepare();birth.factoryRoot[0]=birth.factoryPhysics[0]=.101f;
    assert(!AlienReplicaNativeSubmitBirth(binding,birth)&&!motionSlots[0].allocated&&!resets);
}
void FactoryBirthAndAcceptedDebt(){
    using namespace aimp;Setup();EnterHidden(action,nullptr);hiddenEnters=0;SetY(2.22654915f);
    AlienReplicaBirth birth;birth.source=Source(5,now-50,0);birth.source.yawValid=true;birth.source.root[1]=birth.source.physics[1]=2.22654915f;
    birth.activity={birth.source.sampleTimeMs,76,true,true,false};birth.activity.actionRevision=2;birth.activity.speedIndex=2;
    birth.activity.target[0]=-27.9922085f;birth.activity.target[1]=12.1972046f;birth.activity.target[2]=-54.1120987f;
    birth.drive={8,1,birth.source.sampleTimeMs,true,false,2.22677452,.0222686422};birth.sourceMode=5;
    birth.receivedAt=now-50;birth.factoryAt=now;birth.factoryBody=P(body);birth.factoryId=binding.actor.id;birth.factoryGeneration=generation;
    memcpy(birth.factoryRoot,birth.source.root,12);memcpy(birth.factoryPhysics,birth.source.physics,12);
    assert(AlienReplicaNativeSubmitBirth(binding,birth));auto& r=motionSlots[0].runtime;
    assert(AlienReplicaNativeSubmitBirth(binding,birth));auto changed=birth;changed.factoryAt++;
    assert(!AlienReplicaNativeSubmitBirth(binding,changed)&&r.birth.factoryAt==birth.factoryAt);
    AlienReplicaNativeSchedulerTick(P(body));assert(r.birthPending&&!r.baseline&&!creates&&!resets);
    alignas(16) unsigned char nativeStack[0x340]{};auto* packet=nativeStack+0x280;
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    assert(r.birthControllerReturned&&!r.birthVerified&&!r.baseline);
    assert(r.velocityClock.primed&&r.velocityClock.previousMs==MotionSelected(motionSlots[0],now).presentationClock);
    AlienReplicaNativePhysicsTick();assert(r.birthVerified&&r.baseline&&!r.birthPending&&!resets&&!r.row.correctionVerified);
    AlienReplicaNativeSchedulerTick(P(body));assert(sweepTransitions==1&&r.requestType==5&&MotionHiddenOwner(r));
    // Measured source is near100Y. Smaller receiver dt must retain the part
    // clipped by the native100 norm cap, without rewriting postsolver Y.
    now+=50;driveStep=.004f;auto source=birth.source;source.sequence++;source.sampleTimeMs=now;
    source.root[1]=source.physics[1]=2.78422856f;auto activity=birth.activity;activity.sourceMs=now;
    assert(SendState(source,5,&activity));auto drive=birth.drive;drive.sequence++;drive.sourceMs=now;
    drive.displacement=2.78423686;drive.simulationSeconds=.0278435603;
    assert(AlienReplicaNativeSubmitDrive(binding,drive,now));AlienReplicaNativeSchedulerTick(P(body));
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    assert(!r.fault&&r.driveCursor.count==1&&r.driveCursor.limited==1&&std::fabs(r.driveCursor.credited-.4)<.000001);
    const auto remaining=r.driveCursor.Debt();assert(remaining>.157&&remaining<.158);
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    assert(!r.fault&&!r.driveCursor.count&&std::fabs(r.driveCursor.credited-.55746234)<.000001);
    const auto credited=r.driveCursor.credited;RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    assert(r.driveCursor.credited==credited&&!r.row.converged&&!resets); // returned command is not physical convergence
    // Original failed placement holds its required5, rather than creating a
    // fictitious constructor-loss fault by cancelling our own request.
    SetY(0);AlienReplicaNativeSchedulerTick(P(body));assert(!r.fault&&r.requestType==5&&MotionOwnedRequest(r)&&!stops);
    AlienReplicaNativeSchedulerTick(P(body));assert(!r.fault&&!stops);
    AlienReplicaNativeReset();AlienReplicaNativeSchedulerTick(P(body));assert(!AlienReplicaNativeBusy());
    Setup();EnterHidden(action,nullptr);SetY(birth.source.root[1]);
    assert(AlienReplicaNativeSubmitBirth(binding,birth));AlienReplicaNativeSchedulerTick(P(body));
    DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    assert(motionSlots[0].runtime.driveReceipt.pending);
    auto* finalVelocity=reinterpret_cast<float*>(nativeStack);finalVelocity[0]=finalVelocity[1]=finalVelocity[2]=0;
    const auto token=AlienReplicaNativeVelocityBegin(P(wrapper),motionBase+0x3FFB7C,finalVelocity,finalVelocity,.02f);assert(token);
    AlienReplicaNativeReset();memcpy(physical+0x1B0,finalVelocity,12);AlienReplicaNativeVelocityReturned(token);
    assert(!motionSlots[0].runtime.birthControllerReturned&&!motionSlots[0].runtime.birthVerified); // revoke before native return earns no receipt
    AlienReplicaNativeSchedulerTick(P(body));assert(!AlienReplicaNativeBusy());
    Setup();EnterHidden(action,nullptr);SetY(birth.source.root[1]);assert(AlienReplicaNativeSubmitBirth(binding,birth));
    now+=251;auto latest=birth.source;latest.sequence++;latest.sampleTimeMs=now;auto fresh=birth.activity;fresh.sourceMs=now;
    assert(SendState(latest,5,&fresh));assert(AlienReplicaNativeSubmitBirth(binding,birth)); // idempotent, never renews
    AlienReplicaNativeSchedulerTick(P(body));assert(AlienReplicaNativeRead().failed&&!resets&&!motionSlots[0].runtime.birthVerified);
}
// v177's measured failure, reduced to one exact native75 incarnation. Birth,
// baseline, source intervals and accepted credit all use production consumers;
// only native operations and subsequent world travel are explicit doubles.
struct FollowingCommandFixture {
    static constexpr float OriginY=2.2273035f,ObservedY=3.76522994f,TargetY=5.01825714f;
    static constexpr double OriginD=2.22738593,PriorD=3.901172794,TargetD=5.01847641;
    alignas(16) unsigned char stack[0x340]{};
    aimp::AlienReplicaBirth birth;
    aimp::npc_position::State source;
    aimp::alien_activity::Sample activity;
    aimp::alien_drive::Sample drive;
    unsigned char* Packet(){return stack+0x280;}
    aimp::MotionRuntime& Runtime(){return aimp::motionSlots[0].runtime;}
    aimp::MotionIntent Selected(){return aimp::MotionSelected(aimp::motionSlots[0],now);}
    void Run(float limit=100.f){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),Packet(),aimp::motionBase+0x3FF97B,limit);}
    void Publish(float y,double displacement,uint32_t elapsed){
        using namespace aimp;now+=elapsed;++source.sequence;source.sampleTimeMs=now;source.root[1]=source.physics[1]=y;
        activity.sourceMs=now;++drive.sequence;drive.sourceMs=now;
        drive.simulationSeconds+=std::fabs(displacement-drive.displacement)/alien_drive::NativeNormCap+.000001;
        drive.displacement=displacement;
        assert(SendState(source,2,&activity,drive.sequence,drive.segment));
        assert(AlienReplicaNativeSubmitDrive(binding,drive,now));
    }
    FollowingCommandFixture(){
        using namespace aimp;Setup();EnterHidden(action,nullptr);SetY(OriginY);
        birth.source=Source(5,now-50,0);birth.source.root[1]=birth.source.physics[1]=OriginY;
        birth.activity={birth.source.sampleTimeMs,75,true,true,false};birth.activity.actionRevision=4;
        birth.activity.target[0]=-27.9922085f;birth.activity.target[1]=18;birth.activity.target[2]=-54.1120987f;
        birth.drive={8,1,birth.source.sampleTimeMs,true,false,OriginD,OriginD/100.};birth.sourceMode=2;
        birth.receivedAt=now-50;birth.factoryAt=now;birth.factoryBody=P(body);birth.factoryId=binding.actor.id;birth.factoryGeneration=generation;
        memcpy(birth.factoryRoot,birth.source.root,12);memcpy(birth.factoryPhysics,birth.source.physics,12);
        assert(AlienReplicaNativeSubmitBirth(binding,birth));Run();AlienReplicaNativePhysicsTick();
        auto& r=Runtime();assert(r.birthVerified&&r.baseline&&r.commandAnchorValid&&!resets);
        assert(r.commandAnchorSource.sampleTimeMs==birth.source.sampleTimeMs&&r.commandAnchorDrive.sample.displacement==OriginD);
        AlienReplicaNativeSchedulerTick(P(body));assert(targetTransitions==1&&MotionHiddenOwner(r));
        source=birth.source;activity=birth.activity;drive=birth.drive;
        Publish(3.90139374f,PriorD,50);AlienReplicaNativeSchedulerTick(P(body));assert(r.handoff.active&&!r.row.held);
        // Three100Y native-limited returns plus the shorter fourth step give
        // the actual1.53788384 credit. No ledger fields are seeded by the test.
        driveStep=.00423f;for(unsigned i=0;i<3;++i)Run();
        driveStep=.0026888384f;Run();driveStep=.00423f;
        assert(std::fabs(r.driveCursor.credited-1.53788384)<.000001&&std::fabs(r.driveCursor.Debt()-.135903024)<.000001);
        SetY(ObservedY); // observed world-position double, separate from command credit
        AlienReplicaNativePhysicsTick();AlienReplicaNativeSchedulerTick(P(body));
        assert(!r.fault&&!r.handoff.pinned&&r.handoff.completed==1&&r.commandAnchorValid);
    }
    void QueueMeasuredGap(){
        using namespace aimp;Publish(TargetY,TargetD,125);AlienReplicaNativeSchedulerTick(P(body));auto& r=Runtime();
        assert(!r.fault&&!r.row.held&&!r.correctionPending&&!resets&&r.driveCursor.count==2);
        assert(!strcmp(r.row.state,"following_native_hidden_movement")&&MotionHiddenOwner(r));
        assert(r.row.error>1.253f&&r.row.error<1.254f&&!r.row.converged);
        assert(std::fabs(r.driveCursor.Debt()-1.25320664)<.000001&&MotionCommandAdmission(r,Selected()));
    }
};
void FollowingCommandAdmissionAndNativeReceipt(){
    using namespace aimp;FollowingCommandFixture f;f.QueueMeasuredGap();auto& r=f.Runtime();
    const auto anchor=r.commandAnchorSource;const auto anchorDrive=r.commandAnchorDrive;
    const auto oldest=r.driveCursor.pending[0].queuedAt;const auto count=r.driveCursor.count;const auto debt=r.driveCursor.Debt();
    // Duplicate scheduler selection must neither append
    // the same interval nor renew its original deadline or claim convergence.
    AlienReplicaNativeSchedulerTick(P(body));
    assert(r.driveCursor.count==count&&r.driveCursor.Debt()==debt&&r.driveCursor.pending[0].queuedAt==oldest&&!r.row.converged);
    const auto returned=r.driveCursor.returned,applied=r.driveApplied;
    for(unsigned i=0;i<3;++i){
        const auto credited=r.driveCursor.credited;const auto y=r.row.root[1];f.Run();
        assert(!r.fault&&r.driveNativeDt==driveStep&&r.driveCursor.credited>credited);
        assert(r.driveCursor.credited-credited<=100.*double(driveStep)+.000001);
        // A returned command is not a position receipt. Only this explicit
        // world-step double advances the physical/root pair.
        if(!i)assert(r.row.error>1.253f&&!r.row.converged);
        SetY(y+float(r.driveCursor.credited-credited));AlienReplicaNativePhysicsTick();AlienReplicaNativeSchedulerTick(P(body));
    }
    assert(!r.fault&&!r.driveCursor.count&&r.driveCursor.returned==returned+3&&r.driveApplied==applied+3);
    assert(r.row.error<.001f&&r.row.converged&&!resets&&!r.handoff.pinned);
    assert(r.commandAnchorSource.sampleTimeMs==anchor.sampleTimeMs&&r.commandAnchorDrive.sample.displacement==anchorDrive.sample.displacement);
    const auto credit=r.driveCursor.credited;f.Run();assert(r.driveCursor.credited==credit&&!r.driveCursor.count);
}
void FollowingCommandAdmissionRefusals(){
    using namespace aimp;FollowingCommandFixture f;f.QueueMeasuredGap();auto& r=f.Runtime();const auto good=f.Selected();
    auto bad=good;bad.desired.root[1]+=.351f;bad.desired.physics[1]+=.351f;assert(!MotionCommandAdmission(r,bad));
    bad=good;bad.drive.time=bad.desired.sampleTimeMs+1;assert(!MotionCommandAdmission(r,bad));
    bad=good;bad.drive.sample.segment++;assert(!MotionCommandAdmission(r,bad));
    bad=good;bad.desired.epoch.hostNonce++;assert(!MotionCommandAdmission(r,bad));
    bad=good;bad.desired.incarnation++;assert(!MotionCommandAdmission(r,bad));
    bad=good;bad.desired.path.ids[5]++;assert(!MotionCommandAdmission(r,bad));
    bad=good;bad.desired.health=0;assert(!MotionCommandAdmission(r,bad));
    bad=good;bad.desired.paired=true;assert(!MotionCommandAdmission(r,bad));
    bad=good;bad.activity.actionRevision++;assert(!MotionCommandAdmission(r,bad));
    bad=good;bad.extrapolationMs=1;assert(!MotionCommandAdmission(r,bad));
    auto observed=r;observed.row.rootPhysicsError=.10001f;assert(!MotionCommandAdmission(observed,good));
    observed=r;observed.row.root[0]-=.751f;assert(!MotionCommandAdmission(observed,good));
    observed=r;observed.row.error=8.001f;assert(!MotionCommandAdmission(observed,good));
    const auto count=r.driveCursor.count,at=r.driveCursor.pending[0].queuedAt;const auto debt=r.driveCursor.Debt();
    npcPairedOwnedTest=[](const NpcPositionActor&,uint64_t){return true;};assert(!MotionCommandAdmission(r,good));
    MotionQueueCommand(r,good);npcPairedOwnedTest=nullptr;
    hiding_kill_test::owns=[](const NpcPositionActor&){return true;};assert(!MotionCommandAdmission(r,good));
    MotionQueueCommand(r,good);hiding_kill_test::owns=nullptr;
    ownerValid=false;assert(!MotionCommandAdmission(r,good));MotionQueueCommand(r,good);ownerValid=true;
    W(body,0x33C,0);assert(!MotionCommandAdmission(r,good));MotionQueueCommand(r,good);W(body,0x33C,16000);
    W(body,0x50,22);assert(!MotionCommandAdmission(r,good));MotionQueueCommand(r,good);W(body,0x50,binding.actor.id);
    assert(r.driveCursor.count==count&&r.driveCursor.Debt()==debt&&r.driveCursor.pending[0].queuedAt==at);
    // Recycled native action storage cannot borrow the accepted source owner.
    ++nativeActionRevision;assert(!MotionCommandAdmission(r,good));
}
void FollowingCommandCreditIsNotWorldTravel(){
    using namespace aimp;FollowingCommandFixture f;f.QueueMeasuredGap();auto& r=f.Runtime();const auto y=r.row.root[1];
    f.Run();f.Run(); // original setter receipts, deliberately no world movement
    assert(r.driveCursor.Debt()>.407f&&r.driveCursor.Debt()<.408f);
    AlienReplicaNativeSchedulerTick(P(body));
    assert(r.row.root[1]==y&&r.row.error>1.253f&&!r.row.converged&&!MotionCommandAdmission(r,f.Selected()));
    assert(r.row.held&&!r.fault&&!resets); // paid-but-blocked .846m exceeds the unchanged .75m residual bound
    const auto credited=r.driveCursor.credited;const auto returned=r.driveCursor.returned;f.Run();
    assert(r.driveCursor.credited==credited&&r.driveCursor.returned==returned); // hold cannot invent more acceptance
}
void FollowingCommandCollisionDeadlineAndReversal(){
    using namespace aimp;
    {
        FollowingCommandFixture f;f.QueueMeasuredGap();auto& r=f.Runtime();const auto at=r.driveCursor.pending[0].queuedAt;
        const auto credited=r.driveCursor.credited,debt=r.driveCursor.Debt();
        for(unsigned i=0;i<3;++i){now+=20;AlienReplicaNativeSchedulerTick(P(body));f.Run(0);
            assert(!r.fault&&r.driveCursor.credited==credited&&r.driveCursor.Debt()==debt&&r.driveCursor.pending[0].queuedAt==at);
            assert(!r.row.converged&&!resets);}
        now=at+250;AlienReplicaNativeSchedulerTick(P(body));f.Run(0);assert(!r.fault&&r.driveCursor.pending[0].queuedAt==at);
        now=at+251;AlienReplicaNativeSchedulerTick(P(body));
        assert(r.fault&&!strcmp(r.row.state,"native_drive_debt_expired")&&!r.commandAnchorValid&&!r.row.converged&&!resets);
    }
    {
        FollowingCommandFixture f;f.QueueMeasuredGap();auto& r=f.Runtime();const auto at=r.driveCursor.pending[0].queuedAt;
        f.Publish(FollowingCommandFixture::TargetY-1.6f,FollowingCommandFixture::TargetD-1.6,25);
        AlienReplicaNativeSchedulerTick(P(body));assert(!r.fault&&r.driveCursor.count==3&&r.driveCursor.Debt()<0);
        assert(MotionCommandAdmission(r,f.Selected())&&r.driveCursor.pending[0].queuedAt==at);
        const auto before=r.driveCursor.credited;f.Run();
        // A negative net debt cannot cancel the still-unaccepted positive
        // head. Native receipt credits that head first, preserving the turn.
        assert(r.driveCursor.credited>before&&r.driveCursor.pending[0].remaining>0&&r.driveCursor.count==2);
        assert(r.driveCursor.pending[1].remaining<0&&!r.fault);
    }
    {
        FollowingCommandFixture f;f.QueueMeasuredGap();auto& r=f.Runtime();
        const auto representedD=FollowingCommandFixture::OriginD+r.driveCursor.credited;
        f.Publish(FollowingCommandFixture::OriginY+float(r.driveCursor.credited),representedD,25);
        AlienReplicaNativeSchedulerTick(P(body));
        assert(!r.fault&&r.driveCursor.count==3&&std::fabs(r.driveCursor.Debt())<AlienDriveLedger::CommandEpsilon);
        assert(!MotionCommandAdmission(r,f.Selected())); // a net-zero reversal grants no positional exception
        const auto credited=r.driveCursor.credited;f.Run();assert(r.driveCursor.credited>credited&&r.driveCursor.count==2);
    }
    {
        FollowingCommandFixture f;f.QueueMeasuredGap();auto& r=f.Runtime();
        for(unsigned i=0;i<3;++i){const auto before=r.driveCursor.credited;const auto y=r.row.root[1];f.Run();
            SetY(y+float(r.driveCursor.credited-before));AlienReplicaNativePhysicsTick();AlienReplicaNativeSchedulerTick(P(body));}
        assert(!r.driveCursor.count&&!r.fault);
        f.Publish(FollowingCommandFixture::TargetY-1.2f,FollowingCommandFixture::TargetD-1.2,50);
        AlienReplicaNativeSchedulerTick(P(body));assert(!r.fault&&!r.row.held&&MotionCommandAdmission(r,f.Selected()));
        assert(r.driveCursor.Debt()< -1.199&&r.row.error>1.199f&&!r.row.converged);
        const auto credited=r.driveCursor.credited;f.Run();assert(r.driveCursor.credited<credited&&r.driveMetres<0);
    }
}
void FollowingCommandUsesHeldSourcePoint(){
    using namespace aimp;FollowingCommandFixture f;f.QueueMeasuredGap();auto& r=f.Runtime();
    const auto at=r.driveCursor.pending[0].queuedAt,count=r.driveCursor.count;const auto debt=r.driveCursor.Debt();
    now+=25;auto later=f.drive;++later.sequence;later.sourceMs=now;later.displacement+=.5;later.simulationSeconds+=.006;
    assert(AlienReplicaNativeSubmitDrive(binding,later,now));
    const auto selected=f.Selected();assert(selected.desired.sampleTimeMs==f.source.sampleTimeMs);
    assert(selected.drive.time==f.drive.sourceMs&&selected.drive.sample.sequence==f.drive.sequence&&selected.drive.sample.displacement==f.drive.displacement);
    AlienReplicaNativeSchedulerTick(P(body));
    assert(!r.fault&&r.driveCursor.count==count&&r.driveCursor.Debt()==debt&&r.driveCursor.pending[0].queuedAt==at);
    assert(r.driveCursor.time!=later.sourceMs); // no command from beyond the selected physical source point
}
void FollowingCommandHorizontalAdmission(){
    using namespace aimp;FollowingCommandFixture f;f.QueueMeasuredGap();auto& r=f.Runtime();
    const auto at=r.driveCursor.pending[0].queuedAt;const auto debt=r.driveCursor.Debt();
    f.source.root[0]=f.source.physics[0]=.2f;f.Publish(FollowingCommandFixture::TargetY,FollowingCommandFixture::TargetD,50);
    AlienReplicaNativeSchedulerTick(P(body));assert(!r.row.held&&r.row.error>.75f&&MotionCommandAdmission(r,f.Selected()));
    f.Run(0);float input[3]{};memcpy(input,f.Packet()+0xA0,12);
    assert(input[0]>0&&input[1]>100&&input[2]==0); // rawY must not pre-reserve away X/Z
    f.source.root[0]=f.source.physics[0]=.28f;f.Publish(FollowingCommandFixture::TargetY,FollowingCommandFixture::TargetD,20);
    AlienReplicaNativeSchedulerTick(P(body));
    f.Run(0);memcpy(input,f.Packet()+0xA0,12);assert(input[0]>0&&input[1]>100&&input[2]==0);
    assert(!r.fault&&!r.row.held&&r.row.error>.75f&&!r.row.converged&&r.driveCursor.Debt()==debt&&r.driveCursor.pending[0].queuedAt==at);
    assert(!r.driveReservation.selected); // oversized Y keeps the native joint-vector policy
}
struct ReturnedTailFixture : FollowingCommandFixture {
    static constexpr double Tail=.00239686342;
    static constexpr float NativeDt=.00408675848f;
    double baseD=0;float baseY=0;
    ReturnedTailFixture(){
        using namespace aimp;auto& r=Runtime();const auto before=r.driveCursor.credited;Run();
        SetY(ObservedY+float(r.driveCursor.credited-before));AlienReplicaNativePhysicsTick();AlienReplicaNativeSchedulerTick(P(body));
        assert(!r.fault&&!r.driveCursor.count&&!r.row.held);
        baseD=drive.displacement;baseY=r.row.root[1];driveStep=NativeDt;
        // Prime the planar interval at this actual source point; no source
        // clock is changed to create the later native receipt.
        Publish(baseY,baseD,50);AlienReplicaNativeSchedulerTick(P(body));Run();
    }
    void TailSource(double sign=1.,uint32_t elapsed=78){
        Publish(baseY+float(sign*Tail),baseD+sign*Tail,elapsed);
        aimp::AlienReplicaNativeSchedulerTick(P(body));
    }
    void MovePlanar(uint32_t elapsed=78){
        // At78ms, this measured-speed lane asks for roughly150 nativeZ:
        // the real180 tuple wasY=.586494982,Z=-150.0810139 before native cap.
        source.root[2]-=.49703f;source.physics[2]=source.root[2];
        Publish(source.root[1],drive.displacement,elapsed);
        aimp::AlienReplicaNativeSchedulerTick(P(body));
    }
};
void OldReturnedVerticalTailReservesPlanarBudget(){
    using namespace aimp;
    {
        ReturnedTailFixture f;auto& r=f.Runtime();
        f.source.root[2]=f.source.physics[2]=-.49703f;f.TailSource();
        assert(r.driveCursor.count==1&&!r.driveCursor.pending[0].attempted);
        const auto at=r.driveCursor.pending[0].queuedAt;const auto credit=r.driveCursor.credited;
        float travelled[4]{};
        RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),f.Packet(),motionBase+0x3FF97B,100.f,travelled,1);
        // The original solver can block Y independently while accepting X/Z.
        // Only this explicit world-step double moves the physical/root pair.
        F(body,0x78,travelled[2]*driveStep);F(physical,0x128,travelled[2]*driveStep);AlienReplicaNativePhysicsTick();
        float initial[3]{};memcpy(initial,f.Packet()+0xA0,12);
        assert(!r.driveReservation.selected&&std::fabs(initial[2])>100&&initial[1]>.58f&&initial[1]<.60f);
        assert(r.driveCursor.pending[0].attempted&&r.driveCursor.pending[0].firstAttemptedAt==now&&r.driveCursor.pending[0].queuedAt==at);
        assert(r.driveCursor.credited==credit&&std::fabs(r.driveCursor.Debt()-ReturnedTailFixture::Tail)<1e-12);
        f.MovePlanar();assert(!r.fault&&!r.row.held);f.Run();
        float reserved[3]{};memcpy(reserved,f.Packet()+0xA0,12);
        assert(r.driveReservation.selected&&r.driveReservation.queuedAt==at&&r.driveReservation.sourceMs==at);
        assert(reserved[1]==initial[1]&&reserved[2]<0&&std::fabs(reserved[2])<100&&
            std::fabs(r.driveReservation.planarBefore[1])>100);
        assert(std::sqrt(double(reserved[0])*reserved[0]+double(reserved[1])*reserved[1]+double(reserved[2])*reserved[2])<100.);
        assert(!r.fault&&!r.driveCursor.count&&std::fabs((r.driveCursor.credited-credit)-ReturnedTailFixture::Tail)<=AlienDriveLedger::CommandEpsilon);
        // The native command receipt alone is not physical convergence.
        // Integrate Y only, deliberately blocking horizontal travel.
        SetY(f.baseY+float(r.driveCursor.credited-credit));AlienReplicaNativePhysicsTick();
        assert(r.row.rootPhysicsError==0&&r.row.error>.5f&&!r.row.converged);
        AlienReplicaNativeSchedulerTick(P(body));assert(!r.row.converged); // Y receipt does not hide horizontal drift
        f.source.root[2]-=.3f;f.source.physics[2]=f.source.root[2];f.Publish(f.source.root[1],f.drive.displacement,50);
        AlienReplicaNativeSchedulerTick(P(body));
        // A newer measured6m/s source interval may continue from the exact
        // prior executed target's physical receipt. It does not claim that
        // this newer target has converged or renew the receipt after an input.
        assert(!r.fault&&r.row.error>.75f&&!r.row.converged&&!r.correctionPending&&!r.driveCursor.count&&!resets);
        assert(MotionPhysicalFollowing(r,f.Selected()));
        f.Run(); // Original controller return, but horizontal world travel remains blocked.
        AlienReplicaNativePhysicsTick();AlienReplicaNativeSchedulerTick(P(body));
        assert(!r.fault&&r.row.error>.75f&&!r.row.converged&&r.correctionPending&&!r.driveCursor.count&&!resets);
        assert(!strcmp(r.row.state,"awaiting_controller_baseline")); // unchanged .75m correction admission, not convergence
        assert(AlienReplicaNativeJson().find("\"firstAttemptedAt\":")!=std::string::npos);
    }
    {
        ReturnedTailFixture f;auto& r=f.Runtime();f.TailSource();f.Run(0);
        const auto at=r.driveCursor.pending[0].queuedAt;const auto attemptedAt=r.driveCursor.pending[0].firstAttemptedAt;
        const auto debt=r.driveCursor.Debt(),credit=r.driveCursor.credited;
        f.MovePlanar();
        RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),f.Packet(),motionBase+0x3FF97B,100.f,nullptr,-1);
        assert(r.driveReservation.selected);float opposed=0;memcpy(&opposed,physical+0x1B4,4);assert(opposed<0);
        assert(r.driveCursor.Debt()==debt&&r.driveCursor.credited==credit&&r.driveCursor.pending[0].queuedAt==at);
        // Keep authentic ordinary input fresh/stationary while the original
        // debt ages. Extrapolated planar motion would separately require a
        // correction and refuse an unpaid reset before this deadline case.
        f.Publish(f.source.root[1],f.drive.displacement,at+250-now);
        AlienReplicaNativeSchedulerTick(P(body));f.Run(0);
        assert(!r.fault&&r.driveCursor.pending[0].queuedAt==at&&r.driveCursor.pending[0].firstAttemptedAt==attemptedAt);
        now=at+251;AlienReplicaNativeSchedulerTick(P(body));
        assert(r.fault&&!strcmp(r.row.state,"native_drive_debt_expired")); // original collision still blocks/ages debt
    }
    {
        ReturnedTailFixture f;auto& r=f.Runtime();f.TailSource(-1);f.Run(0);const auto credit=r.driveCursor.credited;
        f.MovePlanar();f.Run();assert(r.driveReservation.selected&&r.driveInputY<0&&!r.driveCursor.count);
        assert(std::fabs((r.driveCursor.credited-credit)+ReturnedTailFixture::Tail)<=AlienDriveLedger::CommandEpsilon);
    }
}
void FollowingCommandSegmentAndDeathInvalidateAnchor(){
    using namespace aimp;
    for(unsigned death=0;death<2;++death){
        FollowingCommandFixture f;auto& r=f.Runtime();const auto at=r.driveCursor.pending[0].queuedAt;
        const auto debt=r.driveCursor.Debt();
        if(death)f.source.health=0;else ++f.drive.segment;
        f.Publish(FollowingCommandFixture::TargetY,FollowingCommandFixture::TargetD,125);
        AlienReplicaNativeSchedulerTick(P(body));
        assert(!r.commandAnchorValid&&!r.row.converged&&!resets&&r.driveCursor.pending[0].queuedAt==at);
        assert(r.driveCursor.Debt()==debt); // neither boundary reprimes away old unaccepted work
        if(death)assert(!r.fault&&r.row.held&&!strcmp(r.row.state,"authoritative_death_hold"));
        else assert(r.fault&&!strcmp(r.row.state,"native_drive_debt_crosses_discontinuity"));
    }
}
void NativeSourceFinalCapture(){
    using namespace aimp;Setup();AlienReplicaNativeObserveSource(&binding.actor);
    alignas(16) unsigned char nativeStack[0x340]{};auto* packet=nativeStack+0x280;
    auto* finalVelocity=reinterpret_cast<float*>(nativeStack);
    auto input=[&](){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);};
    auto finish=[&](float y){finalVelocity[0]=0;finalVelocity[1]=y;finalVelocity[2]=0;
        finalVelocity[3]=std::numeric_limits<float>::quiet_NaN();
        const auto token=AlienReplicaNativeSourceVelocityBegin(P(wrapper),motionBase+0x3FFB7C,finalVelocity,.02f);assert(token);
        // Explicit original-call readback double. Native mask7 permits XYZ
        // equality with a different retained W, including an unused NaN input.
        memcpy(physical+0x1B0,finalVelocity,12);F(physical,0x1BC,123.f);
        AlienReplicaNativeSourceVelocityReturned(token);return token;};
    driveLocal=5163.6f;input();alien_drive::Sample first;bool failed=false;
    assert(!AlienReplicaNativeCaptureDrive(binding.actor,first,&failed)&&!failed); // no pre-solver publication
    const auto token=finish(100.f);
    assert(AlienReplicaNativeCaptureDrive(binding.actor,first,&failed)&&!failed);
    alien_drive::Sample associated;assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,associated,&failed)&&!failed);
    SourceWorldCheckpointDouble();assert(AlienReplicaNativeCaptureDriveAtRoot(binding.actor,associated,&failed)&&!failed);
    {DriveSourcePhase active(driveSource);assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,associated,&failed)&&!failed);}
    driveSource.publishing=true;assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,associated,&failed)&&!failed);driveSource.publishing=false;
    assert(first.ordinary&&first.gravity&&std::fabs(first.displacement-2.)<.000001&&std::fabs(first.simulationSeconds-.02)<.000001);
    AlienReplicaNativeSourceVelocityReturned(token);alien_drive::Sample second;
    assert(AlienReplicaNativeCaptureDrive(binding.actor,second)&&alien_drive::Same(first,second));
    now+=20;input();assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,associated,&failed)&&!failed);
    finish(-3.f);assert(AlienReplicaNativeCaptureDrive(binding.actor,second));
    assert(second.sequence==first.sequence+1&&second.segment==first.segment&&std::fabs(second.displacement-1.94)<.000001);
    // Gravity-off is still final bounded native output, not the large original
    // root intent. Audit-only branch changes keep displacement continuous.
    body[0x263]=0;now+=20;input();finish(2.f);assert(AlienReplicaNativeCaptureDrive(binding.actor,second));
    assert(!second.gravity&&second.segment==first.segment&&std::fabs(second.displacement-1.98)<.000001);
    // A genuine explicit physical relocation invalidates even an in-flight
    // phase on the same body. It cannot become the new segment's first sample.
    now+=20;input();finalVelocity[1]=2;
    const auto revoked=AlienReplicaNativeSourceVelocityBegin(P(wrapper),motionBase+0x3FFB7C,finalVelocity,.02f);assert(revoked);
    const auto oldPin=driveTicket.source;const auto oldOperands=driveTicket.operands;
    AlienReplicaNativeSourceRelocated(binding.actor);AlienReplicaNativeSourceVelocityReturned(revoked);
    assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,associated,&failed)&&!failed);
    DrivePublish(oldPin,oldOperands,now);alien_drive::Sample unchanged;
    assert(AlienReplicaNativeCaptureDrive(binding.actor,unchanged)&&alien_drive::Same(second,unchanged));
    now+=20;input();finish(2);assert(AlienReplicaNativeCaptureDrive(binding.actor,unchanged)&&unchanged.segment==second.segment+1);
    // Wrong native callsite never consumes the ticket; a wrong outer stack
    // alias, identity replacement or missing finalcall fails instead of reuse.
    now+=20;input();assert(!AlienReplicaNativeSourceVelocityBegin(P(wrapper),motionBase+0x3ECD09,finalVelocity,.02f));
    assert(!AlienReplicaNativeSourceVelocityBegin(P(wrapper),motionBase+0x3FFB7C,finalVelocity+4,.02f));
    assert(!AlienReplicaNativeCaptureDrive(binding.actor,unchanged,&failed)&&failed);
    Setup();AlienReplicaNativeObserveSource(&binding.actor);input();now+=251;
    assert(!AlienReplicaNativeCaptureDrive(binding.actor,unchanged,&failed)&&failed);
    Setup();AlienReplicaNativeObserveSource(&binding.actor);input();const auto replaced=finish(1);
    now+=20;input();finalVelocity[1]=1;const auto pending=AlienReplicaNativeSourceVelocityBegin(P(wrapper),motionBase+0x3FFB7C,finalVelocity,.02f);assert(pending&&pending!=replaced);
    W(wrapper,16,P(aux));AlienReplicaNativeSourceVelocityReturned(pending);
    assert(!AlienReplicaNativeCaptureDrive(binding.actor,unchanged,&failed)&&failed);
}
void SourceIntegratedCheckpointOwnership(){
    using namespace aimp;Setup();AlienReplicaNativeObserveSource(&binding.actor);
    DriveOperands native;native.body=P(body);native.entry=binding.actor.entry;native.ordinary=true;native.nativeDt=.02f;native.metres=.1;
    DrivePublish(driveSource,native,now);alien_drive::Sample out;bool failed=false;
    assert(AlienReplicaNativeCaptureDrive(binding.actor,out)&&!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out,&failed)&&!failed);
    SourceWorldStartDouble(1);AlienReplicaNativePhysicsTick();
    assert(!driveWorld.pending&&!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out,&failed)&&!failed); // skipped native step
    SourceWorldStartDouble();SourceWorldJoinDouble(2);AlienReplicaNativePhysicsTick();
    assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out,&failed)&&!failed); // failed native join does not advance time
    SourceWorldStartDouble();SourceWorldJoinDouble();
    assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out,&failed)&&!failed); // root readout has not returned
    AlienReplicaNativePhysicsTick();assert(AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out,&failed)&&!failed);
    const auto completed=out;SetY(.001f);assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out,&failed)&&!failed);
    SetY(0);assert(AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out)&&alien_drive::Same(out,completed));
    SourceWorldStartDouble();++now;DrivePublish(driveSource,native,now);
    assert(!DriveWorldJoinBegin(P(physicsWorld),P(jobQueue),0,motionBase+0x3F75D2)&&!driveWorld.pending);
    simulation[0x68]=0;AlienReplicaNativePhysicsTick();
    assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out,&failed)&&!failed); // input advanced after the world-step pin
    SourceWorldCheckpointDouble();assert(AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out));
    W(simulation,0,motionBase+0x10194DC);
    assert(!DriveWorldStart(P(physicsWorld),P(jobQueue),.02f,motionBase+0x3F757A));
    assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out,&failed)&&!failed); // generic noop simulation is not completion
    W(simulation,0,motionBase+0x1019364);SourceWorldStartDouble();now+=251;
    assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out,&failed)&&failed&&!driveWorld.pending);
    assert(!DriveWorldStart(P(physicsWorld),P(jobQueue),.02f,motionBase+0x3F757A)); // missing join is explicit failure, not renewed
    Setup();AlienReplicaNativeObserveSource(&binding.actor);native.entry=binding.actor.entry;DrivePublish(driveSource,native,now);
    const auto token=SourceWorldStartDouble();AlienReplicaNativeObserveSource(nullptr);
    DriveWorldJoined(token,0);assert(!AlienReplicaNativeCaptureDriveAtRoot(binding.actor,out,&failed)&&!failed);
}
void BaselinePinsLatestSourceAndNeutralIntent(){
    using namespace aimp;Setup();motionPlaybackDelayMs=100;
    auto old=Source(1,now,0);assert(SendState(old,2,nullptr,1,1));
    assert(AlienReplicaNativeSubmitDrive(binding,{1,1,now,true,true,0,.02},now));
    now+=100;auto latest=Source(2,now,0);latest.root[1]=latest.physics[1]=.2f;
    assert(SendState(latest,2,nullptr,2,1));SetY(.8f);
    assert(AlienReplicaNativeSubmitDrive(binding,{2,1,now,true,true,.2,.04},now));
    AlienReplicaNativeSchedulerTick(P(body));auto& r=motionSlots[0].runtime;
    assert(r.correctionPending&&r.correctionSource.sequence==2&&r.correctionSource.sampleTimeMs==now);
    // The delayed root0 is outside the unchanged .75m Y envelope; latest .2
    // is within it. The actual native reset uses only that immutable sample.
    AlienReplicaNativePhysicsTick();assert(resets==1&&r.verifying&&std::fabs(r.correctionTarget[1]-.2f)<.00001f);
    alignas(16) unsigned char replicaStack[0x340]{};auto* packet=replicaStack+0x280;driveLocal=5163.6f;
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    float y=0;memcpy(&y,packet+0xA4,4);
    assert(std::fabs(y-3.f)<.0001f&&r.driveNeutral==1&&r.driveCursor.primed&&r.driveCursor.displacement==.2&&!r.driveApplied);
    // Original gravity remains observable and can still fail the native fixed
    // point; neutrality does not label moving physics as a verified reset.
    now+=50;SetY(.561f);AlienReplicaNativePhysicsTick();
    assert(AlienReplicaNativeRead().failed&&!r.row.correctionVerified);
    Setup();Send(1,0);AlienReplicaNativeSchedulerTick(P(body));assert(motionSlots[0].runtime.correctionPending);
    const auto pinned=motionSlots[0].runtime.correctionSource;
    now+=251;Send(2,.2f);AlienReplicaNativeSchedulerTick(P(body));
    assert(motionSlots[0].runtime.correctionSource.sequence==pinned.sequence&&motionSlots[0].runtime.correctionReceivedAt==10000);
    AlienReplicaNativePhysicsTick();assert(!resets&&AlienReplicaNativeRead().failed);
    assert(!strcmp(AlienReplicaNativeRead().state,"native_baseline_source_expired_or_changed"));
}
void ExactBaselineDriveDependency(){
    using namespace aimp;Setup();auto point=Source(1,now,0);point.root[1]=point.physics[1]=.2f;SetY(.8f);
    assert(SendState(point,2,nullptr,1,1));AlienReplicaNativeSchedulerTick(P(body));
    assert(!motionSlots[0].runtime.correctionPending&&!resets); // advertised exact command has not arrived
    alien_drive::Sample newer{2,1,now,true,false,.4,.04},anchor{1,1,now,true,false,.2,.02};
    assert(AlienReplicaNativeSubmitDrive(binding,newer,now));
    assert(AlienReplicaNativeSubmitDrive(binding,anchor,now)); // older dependency does not rewind latest playback
    auto selected=MotionSelected(motionSlots[0],now);
    assert(selected.drive.sample.sequence==1&&selected.baselineDrive.sample.sequence==1&&selected.baselineDrive.sample.displacement==.2);
    assert(motionSlots[0].lastDrive.sequence==2); // retain newer stream history without spending it at the older physical point
    auto changed=anchor;changed.displacement=.25;assert(!AlienReplicaNativeSubmitDrive(binding,changed,now));
    AlienReplicaNativeSchedulerTick(P(body));auto& r=motionSlots[0].runtime;
    assert(r.correctionPending&&r.correctionDrive.sample.sequence==1&&r.correctionReceivedAt==now);
    const auto pinnedAt=now;now+=50;auto later=Source(2,now,0);later.root[1]=later.physics[1]=.3f;
    assert(SendState(later,2,nullptr,3,1));assert(AlienReplicaNativeSubmitDrive(binding,{3,1,now,true,false,.7,.06},now));
    assert(AlienReplicaNativeSubmitDrive(binding,anchor,now)); // duplicate cannot refresh the old raw receipt
    AlienReplicaNativePhysicsTick();assert(resets==1&&r.verifying&&r.correctionSource.sequence==1&&r.correctionReceivedAt==pinnedAt);
    assert(r.driveCursor.primed&&r.driveCursor.displacement==.2&&r.handoffDrive.sample.sequence==1);
    assert(motionSlots[0].rawDrives[1].receivedAt==pinnedAt&&motionSlots[0].lastDrive.sequence==3);
}
void AlienIdleZeroAnimationStepAndNativeSkip(){
    using namespace aimp;Setup();Send(1,0);AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();
    assert(motionSlots[0].runtime.verifying&&!motionSlots[0].runtime.baseline);
    const double zero=0;memcpy(image+0x12410C0,&zero,sizeof(zero));driveLocal=100.f;
    alignas(16) unsigned char replicaStack[0x340]{};auto* packet=replicaStack+0x280;
    auto run=[&](){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);float y=0;memcpy(&y,packet+0xA4,4);return y;};
    assert(std::fabs(run()-3.f)<.0001f); // preserve only the original gravity term
    auto snapshot=AlienReplicaNativeRead();assert(snapshot.driveNeutral==1&&snapshot.drivePhase.eligible);
    assert(snapshot.drivePhase.actionType==1&&snapshot.drivePhase.actionVtableRva==0xEAD858&&snapshot.drivePhase.engineDelta==0);
    assert(!strcmp(snapshot.drivePhase.reason,"neutral_original_gravity"));
    image[0x1307A48+0xAA]=1;assert(run()==0&&!image[0x1307A48+0xAA]);
    snapshot=AlienReplicaNativeRead();assert(snapshot.driveNeutral==1&&snapshot.drivePhase.reset&&!snapshot.drivePhase.ordinary);
    assert(!strcmp(snapshot.drivePhase.reason,"native_reset_skip"));
    W(manager,0xB8,2);assert(run()==0);W(manager,0xB8,0);
    assert(!strcmp(AlienReplicaNativeRead().drivePhase.reason,"native_input_mode_skipped"));
    // Special2DA/type77 is a backstage action, never folded into ordinary
    // idle without the exact matching source activity receipt.
    W(action,0,motionBase+0xDBB1B8);action[0x1A]=77;body[0x2DA]=1;assert(run()==103.f);
    assert(!strcmp(AlienReplicaNativeRead().drivePhase.reason,"native_action_not_admitted"));
    W(action,0,motionBase+0xEAD858);action[0x1A]=1;body[0x2DA]=0;
    W(action,4,P(player));assert(run()==103.f);W(action,4,P(body));
    W(body,0x2CF0,3);assert(run()==103.f);W(body,0x2CF0,1);
    // An exact nested owner claim is not stolen. Record this distinct refusal
    // without altering the outer runtime or pretending an operand was applied.
    motionSlots[0].busy=true;assert(run()==103.f);motionSlots[0].busy=false;
    snapshot=AlienReplicaNativeRead();assert(snapshot.drivePhase.busy==1&&!strcmp(snapshot.drivePhase.reason,"native_owner_busy"));
    assert(snapshot.driveNeutral==1&&!snapshot.driveApplied&&!snapshot.failed);
}
void ExpiredOrdinaryOwnerNeutrality(){
    using namespace aimp;Setup();Baseline();now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));
    assert(motionSlots[0].runtime.requestType==9);alignas(16) unsigned char replicaStack[0x340]{};auto* packet=replicaStack+0x280;
    auto run=[&](){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);float value=0;memcpy(&value,packet+0xA4,4);return value;};
    assert(std::fabs(run()-3.f)<.0001f&&motionSlots[0].runtime.velocityClock.primed);
    now+=251;assert(std::fabs(run()-3.f)<.0001f); // before scheduler cancellation
    assert(motionSlots[0].runtime.driveNeutral==1&&!motionSlots[0].runtime.driveCursor.primed&&!motionSlots[0].runtime.velocityClock.primed);
    AlienReplicaNativeSchedulerTick(P(body));assert(!motionSlots[0].runtime.requestType&&motionSlots[0].runtime.row.held);
    assert(std::fabs(run()-3.f)<.0001f&&motionSlots[0].runtime.driveNeutral==2);
    const auto originalReceipt=motionSlots[0].input.receivedAt;
    npcPairedOwnedTest=[](const NpcPositionActor&,uint64_t){return true;};assert(std::fabs(run()-7.f)<.0001f);npcPairedOwnedTest=nullptr;
    hiding_kill_test::owns=[](const NpcPositionActor&){return true;};assert(std::fabs(run()-7.f)<.0001f);hiding_kill_test::owns=nullptr;
    motionSlots[0].runtime.traversalDraining=true;assert(std::fabs(run()-7.f)<.0001f);motionSlots[0].runtime.traversalDraining=false;
    W(body,0x33C,0);assert(std::fabs(run()-7.f)<.0001f);W(body,0x33C,16000);
    ownerValid=false;assert(std::fabs(run()-7.f)<.0001f);ownerValid=true;
    assert(motionSlots[0].input.receivedAt==originalReceipt&&motionSlots[0].runtime.driveNeutral==2&&!motionSlots[0].runtime.velocityClock.primed);
}
void FixedProofObservesDiscardedHorizontalIntervals(){
    using namespace aimp;Setup();alignas(16) unsigned char stack[0x340]{};auto* packet=stack+0x280;
    float native[4]{};const auto input=[&](){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B,100.f,native);};
    Send(1,0);AlienReplicaNativeSchedulerTick(P(body));auto& r=motionSlots[0].runtime;
    assert(r.correctionPending);input();
    assert(native[0]==0&&native[2]==0&&native[1]==3&&r.velocityClock.previousMs==10000);
    assert(r.row.velocityProbe.clockHold&&!r.row.velocityProbe.clockNeeded&&!r.row.velocityProbe.clockValid);
    AlienReplicaNativePhysicsTick();assert(r.verifying&&resets==1);const auto issuedAt=r.correctionAt;
    now=10050;Send(2,.315f);image[0x1307A48+0xAA]=1;input();
    assert(native[0]==0&&native[1]==0&&native[2]==0&&r.velocityClock.previousMs==10050);
    assert(r.row.velocityProbe.presentationElapsedMs==50&&r.driveApplied==0);
    AlienReplicaNativePhysicsTick();assert(r.verificationTicks==1&&!r.baseline);
    // Native controller phases can run between source packets. Reuse the
    // genuine10050 packet here so the next source velocity spans75ms (the
    // producer requires at least40ms), independently of this neutral tick.
    now=10100;input();
    assert(native[0]==0&&native[2]==0&&native[1]==3&&r.velocityClock.previousMs==10100);
    AlienReplicaNativePhysicsTick();assert(r.baseline&&r.handoff.verifiedAt==10100&&r.correctionAt==issuedAt);
    // v181's first following phase only primed, despite real neutral phases
    // during the proof. Spend only this next25ms, never the100ms held proof.
    now=10125;Send(3,.7875f);AlienReplicaNativeSchedulerTick(P(body));input();
    assert(!r.fault&&native[0]>0&&native[2]==0&&r.row.velocityProbe.presentationElapsedMs==25&&r.row.velocityProbe.clockValid);
    assert(!r.row.converged&&r.handoff.active&&r.handoff.verifiedAt==10100&&r.correctionAt==issuedAt&&resets==1);
    const auto previous=r.velocityClock.previousMs;input();
    assert(native[0]==0&&native[2]==0&&!r.row.velocityProbe.clockValid&&r.velocityClock.previousMs==previous);
    // Wrong stack/action cannot carry a neutral receipt through a setter.
    Setup();Send(1,0);AlienReplicaNativeSchedulerTick(P(body));
    DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    auto& refused=motionSlots[0].runtime;assert(refused.driveReceipt.clockObserved&&refused.velocityClock.primed);
    float foreign[4]={1,-2,3,7},held[4]{};
    assert(AlienReplicaNativePrepareVelocity(P(wrapper),motionBase+0x3FFB7C,foreign,driveStep,held));
    assert(!refused.velocityClock.primed&&held[0]==0&&held[1]==-2&&held[2]==0&&held[3]==7);
}
void OrdinaryRequestBoundaryNeutrality(){
    using namespace aimp;
    // A running request may finish in the original manager after the pre-list
    // scheduler saw state2. Renew only its exact strong handle at return,
    // avoiding an extra neutral input/manager cycle and preserving real clocks.
    for(unsigned kind=0;kind<4;++kind){
        Setup();Baseline();now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));
        auto& r=motionSlots[0].runtime;assert(r.requestType==9&&MotionOwnedRequest(r));
        const auto clock=r.velocityClock;const auto received=motionSlots[0].input.receivedAt;
        completeRetiredMovement=kind!=1;
        if(kind==3)motionSlots[0].input.close=true;
        MotionRequestUpdateRun(body+0x2CD0,motionBase+(kind==2?0x28875E:0x28875D));
        assert(requestUpdates==1&&motionSlots[0].input.receivedAt==received);
        if(kind==0){assert(!r.fault&&!r.movementRenewalPending&&r.requestType==9&&creates==2&&submits==2);
            assert(stops==1&&releases==1&&MotionWord(r.handle.request+0xC)==2);
            assert(r.velocityClock.primed==clock.primed&&r.velocityClock.previousMs==clock.previousMs);
        }else assert(creates==1&&submits==1&&stops==0&&releases==0);
    }
    for(const auto state:{1u,3u,4u,5u,6u}){
        Setup();Baseline();now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));
        W(body,0x2CD4,P(requestSentinel));W(requestSentinel,0,P(requestSentinel));
        auto& r=motionSlots[0].runtime;assert(r.requestType==9&&MotionOwnedRequest(r));
        const auto received=motionSlots[0].input.receivedAt;
        W(allocation,24,state);alignas(16) unsigned char stack[0x340]{};float result[4]{};
        RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),stack+0x280,motionBase+0x3FF97B,100,result);
        auto snapshot=AlienReplicaNativeRead();
        assert(!r.fault&&snapshot.drivePhase.eligible&&snapshot.drivePhase.neutral&&snapshot.drivePhase.requestOwned);
        assert(snapshot.drivePhase.requestType==9&&snapshot.drivePhase.requestState==state);
        assert(result[0]==0&&result[2]==0&&result[1]==3&&r.driveNeutral==1&&!r.physicalStep.token);
        assert(motionSlots[0].input.receivedAt==received);
        if(state!=1){const auto clock=r.velocityClock;AlienReplicaNativeSchedulerTick(P(body));
            assert(!r.fault&&!r.requestType&&r.movementRenewalPending&&stops==1&&releases==1&&creates==1&&submits==1);
            assert(r.velocityClock.primed==clock.primed&&r.velocityClock.previousMs==clock.previousMs);
            AlienReplicaNativeSchedulerTick(P(body));assert(r.movementRenewalPending&&creates==1);
            completeRetiredMovement=true;
            MotionRequestUpdateRun(body+0x2CD0,motionBase+0x28875E);
            assert(r.movementRenewalPending&&creates==1&&requestUpdates==1);
            MotionRequestUpdateRun(body+0x2CD0,motionBase+0x28875D);
            assert(!r.fault&&!r.movementRenewalPending&&r.requestType==9&&creates==2&&submits==2&&requestUpdates==2);
            assert(MotionWord(r.handle.request+0xC)==2&&r.velocityClock.previousMs==clock.previousMs);
            completeRetiredMovement=false;
            RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),stack+0x280,motionBase+0x3FF97B,100,result);
            assert(!r.fault&&r.driveNeutral==1&&!AlienReplicaNativeRead().drivePhase.neutral&&result[0]==0&&result[2]==0);
            AlienReplicaNativeSchedulerTick(P(body));assert(!r.fault&&r.requestType==9&&creates==2&&submits==2);
        }else W(allocation,24,2);
        now+=20;RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),stack+0x280,motionBase+0x3FF97B,100,result);
        assert(!r.fault&&!AlienReplicaNativeRead().drivePhase.neutral);
    }
    // A nonrunning request is still an exact strong reference, never a lease
    // on a replacement actor, another manager or a released control block.
    for(unsigned change=0;change<5;++change){
        Setup();Baseline();now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));W(allocation,24,6);
        DriveScope scope;scope.claimed=true;scope.runtime=motionSlots[0].runtime;scope.input=MotionSelected(motionSlots[0],now);
        assert(DriveNeutral(scope));
        if(change==0)W(allocation,4,0);
        if(change==1)W(allocation,12+0x14,P(player)+0x2CD0);
        if(change==2)++generation;
        if(change==3)ownerValid=false;
        if(change==4)W(allocation,24,7);
        assert(!DriveNeutral(scope));
    }
    Setup();Baseline();now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));
    auto& r=motionSlots[0].runtime;double offered=0;
    assert(!r.driveCursor.Offer({{1,1,10125,true,false,0,.01},10125,true,false},now,offered));
    assert(r.driveCursor.Offer({{2,1,10175,true,false,.05,.02},10175,true,false},now,offered));
    const auto debt=r.driveCursor.Debt(),credit=r.driveCursor.credited;const auto queued=r.driveCursor.pending[0].queuedAt;
    W(allocation,24,6);alignas(16) unsigned char stack[0x340]{};float output[4]{};
    RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),stack+0x280,motionBase+0x3FF97B,100,output);
    assert(!r.fault&&r.driveCursor.Debt()==debt&&r.driveCursor.credited==credit&&r.driveCursor.pending[0].queuedAt==queued);
    now+=251;DriveRun(reinterpret_cast<void*>(binding.actor.entry),stack+0x280,motionBase+0x3FF97B);
    assert(r.fault&&!strcmp(r.row.state,"native_drive_debt_expired")&&r.driveCursor.Debt()==debt);
}
void OrdinaryRetiredOwnerTransition(){using namespace aimp;
    Setup();Baseline();now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));
    auto& r=motionSlots[0].runtime;assert(r.requestType==9);
    W(body,0x2CD4,P(requestSentinel));W(requestSentinel,0,P(requestSentinel));
    SetX(1.1025f);now+=50;Send(5,1.1025f);AlienReplicaNativeSchedulerTick(P(body));
    assert(!r.fault&&!r.handoff.pinned&&!r.requestType&&!r.handle.control&&!strcmp(r.row.state,"following_idle_no_heading"));
    // A new moving host point arrives before the next native scheduler phase.
    now+=50;Send(6,1.35f);auto source=MotionSelected(motionSlots[0],now);assert(source.velocityValid&&source.velocity[0]>.05f);
    alignas(16) unsigned char stack[0x340]{};float result[4]{};
    const auto run=[&](){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),stack+0x280,motionBase+0x3FF97B,100,result);};
    run();assert(!r.fault&&!r.requestType&&r.driveNeutral==1&&result[0]==0&&result[2]==0&&result[1]==3&&!r.physicalStep.token);
    assert(!strcmp(AlienReplicaNativeRead().drivePhase.ownerState,"following_idle_no_heading"));
    DriveScope scope;scope.claimed=true;scope.runtime=r;scope.input=MotionSelected(motionSlots[0],now);
    assert(DriveNeutral(scope));W(body,0x2CD8,1);assert(!DriveNeutral(scope));W(body,0x2CD8,0);
    ownerValid=false;assert(!DriveNeutral(scope));ownerValid=true;
    AlienReplicaNativeSchedulerTick(P(body));assert(!r.fault&&r.requestType==9&&creates==2);
    now+=20;run();assert(!r.fault&&!AlienReplicaNativeRead().drivePhase.neutral&&r.physicalStep.token);
}
struct PhysicalHandoffFixture {
    alignas(16) unsigned char stack[0x340]{};
    float returned[4]{};uint32_t sequence=0;bool withDrive=false;
    void Publish(float x){
        using namespace aimp;alien_activity::Sample activity{now,75,true,true,false};
        activity.actionRevision=1;activity.target[0]=10;
        ++sequence;assert(SendState(Source(sequence,now,x),2,&activity,withDrive?sequence:0,withDrive?1:0));
        if(withDrive)assert(AlienReplicaNativeSubmitDrive(binding,{sequence,1,now,true,false,0,.02*sequence},now));
    }
    void Input(){using namespace aimp;RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),stack+0x280,motionBase+0x3FF97B,100.f,returned);}
    PhysicalHandoffFixture(bool drive=false):withDrive(drive){
        using namespace aimp;Setup();EnterHidden(action,nullptr);Publish(0);
        AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();
        now=10050;Publish(.315f);Input();AlienReplicaNativePhysicsTick();
        now=10100;Publish(.630f);Input();AlienReplicaNativePhysicsTick();
        auto& r=motionSlots[0].runtime;assert(r.baseline&&r.handoff.verifiedAt==10100&&resets==1);
        now=10175;Publish(1.1025f);AlienReplicaNativeSchedulerTick(P(body));
        assert(r.handoff.active&&r.handoff.error>.75f);
        driveStep=withDrive?.00665f:.0045f;Input();
        assert(returned[0]>99.f&&returned[1]==0&&returned[2]==0&&r.physicalStep.token&&r.physicalStep.returnedAt==now);
        // The original setter receipt is not physical convergence. Only the
        // explicit world integration double below moves either native point.
        assert(r.handoff.active&&r.handoff.completed==0&&X()==0);
    }
    void Integrate(){SetX(X()+returned[0]*driveStep);}
};
void HandoffConsumesActualPostPhysicsStep(){
    using namespace aimp;PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;
    const auto target=r.physicalStep.selectedSource;const auto returnedAt=r.physicalStep.returnedAt;
    // Neither scheduling nor original785160 return can acknowledge this step.
    assert(r.lastAppliedSequence!=target.sequence);
    f.Integrate();assert(npc_position::Distance(target.root,r.row.root)>.75f); // row has not been measured yet
    // A packet may arrive before the post4031B0 observer. It does not rewrite
    // the target already selected by the actual returned native command.
    now=10225;f.Publish(1.4175f);
    assert(motionSlots[0].input.desired.root[0]-X()>.75f&&r.physicalStep.returnedAt==returnedAt);
    AlienReplicaNativePhysicsTick();
    auto proof=AlienReplicaNativeRead().application;
    assert(proof.valid&&!proof.baseline&&proof.token&&proof.source.sequence==target.sequence);
    assert(proof.source.sampleTimeMs==target.sampleTimeMs&&proof.returnedAt==returnedAt&&proof.readbackAt==now);
    assert(proof.source.root[0]==target.root[0]&&proof.root[0]==X()&&proof.physics[0]==X());
    assert(r.lastAppliedSequence==target.sequence&&r.lastAppliedSequence!=motionSlots[0].input.desired.sequence);
    assert(!r.fault&&!r.handoff.active&&!r.handoff.pinned&&r.handoff.completed==1&&!r.physicalStep.token);
    assert(r.handoff.error<=.75f&&r.row.rootPhysicsError==0&&!r.row.converged&&resets==1);
    assert(r.handoff.correctedAt==10000&&r.handoff.verifiedAt==10100);
    AlienReplicaNativePhysicsTick();assert(r.handoff.completed==1);
    assert(AlienReplicaNativeRead().application.token==proof.token); // no invented second original return
}
void HandoffPostPhysicsRefusesBorrowedOrLateProof(){
    using namespace aimp;
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;
        AlienReplicaNativePhysicsTick();assert(r.handoff.active&&!r.handoff.completed&&!r.physicalStep.token);
        // The native command returned but collision kept the body stationary.
        now=10351;f.Publish(2.2113f);AlienReplicaNativeSchedulerTick(P(body));
        assert(r.fault&&r.handoff.expired==1&&!strcmp(r.row.state,"baseline_follow_handoff_expired"));}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();
        now=10350;f.Publish(2.205f);AlienReplicaNativePhysicsTick();
        assert(!r.fault&&r.handoff.completed==1&&!r.handoff.pinned);}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();
        now=10351;f.Publish(2.2113f);AlienReplicaNativePhysicsTick();
        assert(r.fault&&r.handoff.expired==1&&!r.handoff.completed);}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();
        ++nativeActionRevision;AlienReplicaNativePhysicsTick();assert(r.handoff.active&&!r.handoff.completed);}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();
        now=10225;alien_activity::Sample changed{now,75,true,true,false};changed.actionRevision=2;changed.target[0]=20;
        assert(SendState(Source(++f.sequence,now,1.4175f),2,&changed));
        AlienReplicaNativePhysicsTick();assert(r.handoff.active&&!r.handoff.completed);}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();
        const auto original=r.handoff.origin;r.handoff.Pin(original,generation,now);r.handoff.Verified(now);
        AlienReplicaNativePhysicsTick();assert(!r.handoff.used&&!r.handoff.completed&&!r.physicalStep.token);}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();
        // A subsequent genuine input phase invalidates the earlier return,
        // even when a native AA bypass leaves its final vector neutral.
        now=10176;image[0x1307A48+0xAA]=1;f.Input();
        assert(!r.physicalStep.token);AlienReplicaNativePhysicsTick();assert(r.handoff.active&&!r.handoff.completed);}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();
        F(physical,0x120,X()+.1001f);AlienReplicaNativePhysicsTick();assert(r.handoff.active&&!r.handoff.completed);}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();
        ownerValid=false;AlienReplicaNativePhysicsTick();assert(!r.handoff.completed);}
}
void PhysicalFollowingUsesOnlyNextMeasuredSourceInterval(){
    using namespace aimp;PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;
    f.Integrate();AlienReplicaNativePhysicsTick();assert(r.followStep.token&&r.handoff.completed==1);
    for(unsigned i=1;i<=5;++i){
        now=10175+i*50;f.Publish(1.1025f+float(i)*.315f);
        const auto token=r.followStep.token;
        AlienReplicaNativeSchedulerTick(P(body));assert(!r.fault&&!r.correctionPending&&resets==1);
        if(i==1)assert(r.row.error>.75f); // New target, not drift from executed target.
        f.Input();assert(f.returned[0]>0&&!r.followStep.token&&r.physicalStep.token!=token);
        f.Integrate();AlienReplicaNativePhysicsTick();
        assert(!r.fault&&r.followStep.token&&r.row.error<=.75f&&r.handoff.completed==1&&resets==1);
    }
    // A measured reversal is allowed; it remains a new source interval and
    // still uses original native input/collision, not signed credit cancellation.
    now+=50;f.Publish(1.1025f+5.f*.315f-.315f);AlienReplicaNativeSchedulerTick(P(body));
    f.Input();assert(f.returned[0]<0&&!r.followStep.token);

    //199's real hidden samples led their immutable source by.37-.43m at
    //6.3m/s with62-78ms controller intervals. Exercise the actual production
    //input/return/readback path against varying cadence: feed-forward advances
    //between source endpoints; correction repays only the preceding residual.
    PhysicalHandoffFixture steady(true);auto& motion=motionSlots[0].runtime;
    steady.Integrate();AlienReplicaNativePhysicsTick();driveStep=.0048f; // actual100 cap limits a78ms source step
    float point=1.1025f;
    for(unsigned i=0;i<60;++i){
        const uint32_t elapsed=i%3==0?78u:i%3==1?62u:65u;
        now+=elapsed;point+=6.3f*(elapsed*.001f);steady.Publish(point);
        AlienReplicaNativeSchedulerTick(P(body));assert(!motion.fault&&!motion.correctionPending);
        steady.Input();steady.Integrate();AlienReplicaNativePhysicsTick();
        const auto receipt=AlienReplicaNativeRead().application;
        assert(!motion.fault&&receipt.valid&&!receipt.baseline&&receipt.source.root[0]==point);
        if(i>=25)assert(std::fabs(receipt.root[0]-point)<.02f);
        assert(resets==1&&motion.driveCursor.Debt()==0);
    }
    const auto previous=motion.followStep;const auto received=motionSlots[0].input.receivedAt;
    now+=145;motionPlaybackDelayMs=100; // actual recorded-playback held-point path
    AlienReplicaNativeSchedulerTick(P(body));steady.Input();steady.Integrate();AlienReplicaNativePhysicsTick();
    assert(!motion.fault&&std::fabs(X()-point)<.02f&&motion.followStep.token!=previous.token);
    assert(motion.followStep.selectedSource.sampleTimeMs==previous.selectedSource.sampleTimeMs&&
        motionSlots[0].input.receivedAt==received&&resets==1); // held point has no second advance
}
void PhysicalFollowingRejectsMissingOrChangedReadback(){
    using namespace aimp;
    const auto selected=[](){auto& r=motionSlots[0].runtime;const auto in=MotionSelected(motionSlots[0],now);
        MotionTarget(r,in,now);assert(MotionMeasure(r));return in;};
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();
        now=10225;f.Publish(1.4175f);const auto in=selected();
        assert(r.physicalStep.token&&!r.followStep.token&&!MotionPhysicalFollowing(r,in));}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();AlienReplicaNativePhysicsTick();
        now=10225;f.Publish(1.4175f);auto in=selected();assert(MotionPhysicalFollowing(r,in));
        SetX(X()+.001f);in=selected();assert(!MotionPhysicalFollowing(r,in));}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();AlienReplicaNativePhysicsTick();
        now=10225;f.Publish(1.4175f);auto in=selected();F(physical,0x120,X()+.001f);
        in=selected();assert(!MotionPhysicalFollowing(r,in));}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();AlienReplicaNativePhysicsTick();
        now=10426;f.Publish(2.6838f);assert(!MotionPhysicalFollowing(r,selected()));}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();AlienReplicaNativePhysicsTick();
        now=10225;f.Publish(2.1025f);assert(!MotionPhysicalFollowing(r,selected()));}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();AlienReplicaNativePhysicsTick();
        now=10225;f.Publish(1.4175f);auto in=selected();assert(MotionPhysicalFollowing(r,in));
        in.extrapolationMs=1;assert(!MotionPhysicalFollowing(r,in));}
    {PhysicalHandoffFixture f;auto& r=motionSlots[0].runtime;f.Integrate();AlienReplicaNativePhysicsTick();
        now=10225;f.Publish(1.4175f);AlienReplicaNativeSchedulerTick(P(body));f.Input();
        // Accepted velocity with blocked physical travel cannot publish the
        // next anchor, and no earlier successful step survives this visit.
        AlienReplicaNativePhysicsTick();assert(!r.followStep.token&&r.row.error>.75f);}
}
struct ActionHandoffFixture:PhysicalHandoffFixture {
    ActionHandoffFixture():PhysicalHandoffFixture(true){using namespace aimp;Integrate();AlienReplicaNativePhysicsTick();
        assert(motionSlots[0].runtime.followStep.token&&motionSlots[0].runtime.handoff.completed==1);}
    void Emergence(){using namespace aimp;now=10285;driveStep=.02f;
        auto source=Source(++sequence,now,1.1025f+.414f);source.root[1]=source.physics[1]=.669f;
        alien_activity::Sample activity{now,18,true,true,false};activity.actionRevision=2;activity.descriptor.captured=true;
        assert(SendState(source,2,&activity,sequence,1));
        assert(AlienReplicaNativeSubmitDrive(binding,{sequence,1,now,true,false,.669,.02*sequence},now));
        AlienReplicaNativeSchedulerTick(P(body));}
};
void PhysicalSampleKeepsItsExactDriveDependency(){using namespace aimp;Setup();MotionSlot slot;
    const alien_drive::Sample first{138,1,10000,true,false,17.2033443,1.80371825};
    const alien_drive::Sample last{139,1,10062,true,false,18.421309,1.81804657};
    slot.rawDrives[0]={first,10000};slot.rawDrives[1]={last,10062};slot.rawDriveCount=2;
    assert(slot.drive.Push(first)&&slot.drive.Push(last));slot.activityCount=2;
    for(unsigned i=0;i<2;++i){auto& row=slot.activities[i];row.motion=Source(135+i,10016+i*62,0);
        row.sample={row.motion.sampleTimeMs,18,false,false,false};row.sample.actionRevision=9;row.sample.descriptor.captured=true;
        row.sourceMode=2;row.driveSequence=138+i;row.driveSegment=1;}
    MotionIntent in;in.desired=slot.activities[0].motion;in.driveDependencySequence=139;
    assert(slot.drive.At(in.desired.sampleTimeMs).sample.displacement>first.displacement);
    const auto exact=MotionSelectedDrive(slot,in,10078);assert(exact.valid&&!exact.interpolated&&alien_drive::Same(exact.sample,first));
    in.desired.sampleTimeMs=10047;const auto middle=MotionSelectedDrive(slot,in,10078);
    assert(middle.valid&&middle.interpolated&&middle.time==10031&&
        std::fabs(middle.sample.displacement-(first.displacement+last.displacement)*.5)<1e-9);
    in.desired=slot.activities[1].motion;assert(alien_drive::Same(MotionSelectedDrive(slot,in,10078).sample,last));
    slot.rawDrives[1].sample.sequence=140;assert(!MotionSelectedDrive(slot,in,10078).valid);
    slot.rawDrives[1].sample=last;in.desired=slot.activities[0].motion;
    assert(!MotionSelectedDrive(slot,in,10251).valid); // newer neighbour cannot renew the exact dependency
    in.desired.sampleTimeMs=10047;slot.activities[0].sample.actionRevision=8;
    assert(!MotionSelectedDrive(slot,in,10078).valid); // no blending across actions
}
void MissingDriveWaitsWithoutRenewingDebt(){using namespace aimp;
    for(unsigned scenario=0;scenario<4;++scenario){PhysicalHandoffFixture f(true);auto& slot=motionSlots[0];auto& r=slot.runtime;
        f.Integrate();AlienReplicaNativePhysicsTick();
        const auto publish=[&](uint32_t seq,bool command=true){auto state=Source(seq,now,1.3f);state.root[1]=state.physics[1]=.5f;
            alien_activity::Sample activity{now,75,true,true,false};activity.actionRevision=1;activity.target[0]=10;
            assert(SendState(state,2,&activity,seq,1));
            if(command)assert(AlienReplicaNativeSubmitDrive(binding,{seq,1,now,true,false,.5,.02*seq},now));};
        now=10225;publish(5);AlienReplicaNativeSchedulerTick(P(body));driveStep=.004f;f.Input();
        f.Integrate();SetY(f.returned[1]*driveStep);AlienReplicaNativePhysicsTick();
        assert(!r.fault&&r.driveCursor.count&&r.followStep.token);
        const auto debt=r.driveCursor.Debt(),credit=r.driveCursor.credited;
        const auto queued=r.driveCursor.pending[0].queuedAt,returned=r.driveCursor.returned,before=resets;
        // The turning point has a small/zero measured slope, so the existing
        // timeline can predict it while the older capped Y command is owed.
        now=10300;publish(6,false);
        now=10450;motionPlaybackDelayMs=100;
        assert(slot.timeline.At(motionTimelineClock.At(now,100),12.f,3.f).extrapolationMs);
        auto in=MotionSelected(slot,now);assert(!in.extrapolationMs&&!in.drive.valid&&MotionMissingDrive(in));
        if(scenario==1){
            // The same ownership behavior applies when a real motion point
            // arrives before its declared drive dependency.
            motionPlaybackDelayMs=0;publish(7,false);
            in=MotionSelected(slot,now);assert(!in.extrapolationMs&&MotionMissingDrive(in));
        }
        if(scenario!=2)AlienReplicaNativeSchedulerTick(P(body)); // input can race ahead of scheduler
        f.Input();assert(!r.fault&&f.returned[0]==0&&f.returned[2]==0);
        assert(r.driveCursor.Debt()==debt&&r.driveCursor.credited==credit&&r.driveCursor.returned==returned&&
            r.driveCursor.pending[0].queuedAt==queued&&resets==before);
        if(scenario==3){now=queued+251;AlienReplicaNativeSchedulerTick(P(body));
            assert(r.fault&&!strcmp(r.row.state,"native_drive_debt_expired"));continue;}
        now=10460;motionPlaybackDelayMs=0;publish(8);AlienReplicaNativeSchedulerTick(P(body));f.Input();
        assert(!r.fault&&r.driveCursor.returned==returned+1&&r.driveCursor.Debt()<debt&&resets==before);
    }
}
void CommandTrajectoryHoldsActualSourcePoint(){using namespace aimp;PhysicalHandoffFixture f(true);
    auto& slot=motionSlots[0];auto& r=slot.runtime;
    f.Integrate();AlienReplicaNativePhysicsTick();assert(r.followStep.token);
    now=10225;f.Publish(1.4175f);AlienReplicaNativeSchedulerTick(P(body));f.Input();
    f.Integrate();AlienReplicaNativePhysicsTick();assert(r.followStep.token&&!r.fault);
    const auto original=slot.input.desired;const auto received=slot.input.receivedAt;
    const auto returns=r.driveCursor.returned,before=resets;
    now=10375;motionPlaybackDelayMs=100;
    const auto predicted=slot.timeline.At(motionTimelineClock.At(now,100),12.f,3.f);
    assert(predicted.extrapolationMs==50&&predicted.state.root[0]>original.root[0]);
    const auto held=MotionSelected(slot,now);
    assert(held.timelineValid&&!held.extrapolationMs&&!held.interpolated&&held.velocityValid&&held.drive.valid);
    assert(!memcmp(held.velocity,predicted.velocity,12)); // measured past interval, not a new predicted source point
    assert(held.desired.sampleTimeMs==original.sampleTimeMs&&held.presentationTime==original.sampleTimeMs&&
        held.receivedAt==received&&!memcmp(held.desired.root,original.root,12));
    AlienReplicaNativeSchedulerTick(P(body));assert(!r.fault&&!r.row.held&&!r.correctionPending);
    f.Input();assert(!r.fault&&r.driveCursor.returned==returns+1&&r.physicalStep.token&&resets==before);
    f.Integrate();AlienReplicaNativePhysicsTick();assert(r.followStep.token);
    now=10390;f.Publish(1.7325f);AlienReplicaNativeSchedulerTick(P(body));f.Input();
    assert(!r.fault&&!r.row.held&&resets==before);
    // Holding an actual point does not renew its source or native dependency.
    now+=251;const auto stale=MotionSelected(slot,now);assert(!stale.drive.valid&&!MotionFresh(stale,now));
}
void HiddenFollowingUsesNativeSourceInterval(){using namespace aimp;
    // Retained194 action75 corner, source sequences33 ->35: the native
    // accepted interval explains both rising Y and the turn into the corridor.
    // Receipt/physical doubles remain separate and retain the final100 cap.
    for(unsigned fault=0;fault<10;++fault){PhysicalHandoffFixture f(true);auto& r=motionSlots[0].runtime;
        f.Integrate();AlienReplicaNativePhysicsTick();assert(r.followStep.token&&MotionHiddenOwner(r));
        const auto prior=r.followStep;now+=188;
        auto source=Source(++f.sequence,now,1.1025f);
        source.root[1]=source.physics[1]=17.7530613f-17.0671844f;
        source.root[2]=source.physics[2]=-1.56563711f+.792892277f;
        alien_activity::Sample activity{now,75,true,true,false};activity.actionRevision=1;activity.target[0]=10;
        auto drive=prior.selectedDrive.sample;drive.sequence=f.sequence;drive.sourceMs=now;
        drive.displacement+=17.7530698-17.0672197;drive.simulationSeconds+=.182435836-.171112389;
        assert(SendState(source,2,&activity,drive.sequence,1)&&AlienReplicaNativeSubmitDrive(binding,drive,now));
        auto in=MotionSelected(motionSlots[0],now);MotionTarget(r,in,now);assert(MotionMeasure(r));MotionQueueCommand(r,in);
        assert(r.row.error>.75f&&!MotionCommandAdmission(r,in)&&MotionNativeSourceStep(prior,in)&&MotionPhysicalFollowing(r,in));
        switch(fault){
        case 0:{const auto before=resets;driveStep=.00665f;AlienReplicaNativeSchedulerTick(P(body));
            assert(!r.fault&&!r.row.held&&!r.correctionPending);f.Input();
            assert(f.returned[1]>0&&f.returned[2]<0&&r.driveCursor.Debt()>0);
            assert(std::hypot(std::hypot(f.returned[0],f.returned[1]),f.returned[2])<=100.0001f);
            assert(!r.followStep.token&&r.physicalStep.token); // return is not physical proof
            f.Integrate();SetY(f.returned[1]*driveStep);F(body,0x78,f.returned[2]*driveStep);F(physical,0x128,f.returned[2]*driveStep);
            AlienReplicaNativePhysicsTick();assert(!r.fault&&r.followStep.token&&r.row.error<=.75f&&resets==before);break;}
        case 1:r.followStep={};assert(!MotionPhysicalFollowing(r,in));break;
        case 2:r.row.root[0]+=.001f;assert(!MotionPhysicalFollowing(r,in));break;
        case 3:in.drive.sample.simulationSeconds-=.009;assert(!MotionPhysicalFollowing(r,in));break;
        case 4:++in.drive.sample.segment;assert(!MotionPhysicalFollowing(r,in));break;
        case 5:++nativeActionRevision;assert(!MotionPhysicalFollowing(r,in));break;
        case 6:now+=251;assert(!MotionPhysicalFollowing(r,in));break;
        case 7:in.activity.hiddenMode=false;assert(!MotionNativeSourceStep(prior,in));break;
        case 8:in.activity.actionType=77;in.activity.hidden77=true;assert(!MotionNativeSourceStep(prior,in));break;
        case 9:in.activity.actionType=56;in.activity.hiddenBody=in.activity.hiddenMode=false;assert(!MotionNativeSourceStep(prior,in));break;
        }
    }
}
void ScriptedFollowingConsumesMeasuredVerticalStep(){using namespace aimp;
    for(unsigned fault=0;fault<7;++fault){ActionHandoffFixture f;auto& r=motionSlots[0].runtime;
        now=10225;driveStep=.03f;auto source=Source(++f.sequence,now,1.1025f);
        alien_activity::Sample activity{now,18,true,true,false};activity.actionRevision=2;activity.descriptor.captured=true;
        assert(SendState(source,2,&activity,f.sequence,1));
        alien_drive::Sample drive{f.sequence,1,now,true,false,0,.02*f.sequence};
        assert(AlienReplicaNativeSubmitDrive(binding,drive,now));AlienReplicaNativeSchedulerTick(P(body));
        f.Input();f.Integrate();AlienReplicaNativePhysicsTick();
        assert(!r.fault&&r.followStep.token&&r.followStep.sourceActionType==18&&!r.driveCursor.count);
        const auto previous=r.followStep;now+=62;++source.sequence;source.sampleTimeMs=now;
        source.root[0]=source.physics[0]=1.1025f+.7536278f;source.root[1]=source.physics[1]=1.2179375f;
        source.root[2]=source.physics[2]=.0398731f;activity.sourceMs=now;
        drive.sequence=f.sequence+1;drive.sourceMs=now;drive.displacement=1.2179647;drive.simulationSeconds+=.01432832;
        assert(SendState(source,2,&activity,drive.sequence,1)&&AlienReplicaNativeSubmitDrive(binding,drive,now));
        AlienReplicaNativeSchedulerTick(P(body));auto in=MotionSelected(motionSlots[0],now);
        assert(!r.fault&&!r.row.held&&!r.correctionPending&&r.row.error>.75f&&r.driveCursor.Debt()>1.2);
        assert(MotionPhysicalFollowing(r,in)&&MotionNativeSourceStep(previous,in));
        switch(fault){
        case 0:{const auto before=resets;f.Input();assert(f.returned[0]>0&&f.returned[1]>0&&!r.fault);
            f.Integrate();SetY(f.returned[1]*driveStep);F(body,0x78,f.returned[2]*driveStep);F(physical,0x128,f.returned[2]*driveStep);
            AlienReplicaNativePhysicsTick();
            if(!(r.followStep.token&&r.row.error<=.75f&&!r.driveCursor.count&&resets==before))
                std::fprintf(stderr,"scripted following: token=%llu error=%f debt=%f resets=%u/%u state=%s returned=%f/%f/%f root=%f/%f/%f\n",
                    static_cast<unsigned long long>(r.followStep.token),r.row.error,r.driveCursor.Debt(),resets,before,r.row.state,
                    f.returned[0],f.returned[1],f.returned[2],r.row.root[0],r.row.root[1],r.row.root[2]);
            assert(r.followStep.token&&r.row.error<=.75f&&!r.driveCursor.count&&resets==before);break;}
        case 1:r.followStep={};assert(!MotionPhysicalFollowing(r,in));break;
        case 2:r.row.root[0]+=.001f;assert(!MotionPhysicalFollowing(r,in));break;
        case 3:in.drive.sample.simulationSeconds-=.014;assert(!MotionPhysicalFollowing(r,in));break;
        case 4:++in.drive.sample.segment;assert(!MotionPhysicalFollowing(r,in));break;
        case 5:++nativeActionRevision;assert(!MotionPhysicalFollowing(r,in));break;
        case 6:now+=251;assert(!MotionPhysicalFollowing(r,in));break;
        }
    }
}
void NativeActionHandoffDispatchRequiresPhysicalProof(){using namespace aimp;
    {ActionHandoffFixture f;f.Emergence();auto& r=motionSlots[0].runtime;
        assert(!r.fault&&r.actionHandoff.pending&&!r.correctionPending&&resets==1&&r.row.error>.75f);
        const auto debt=r.driveCursor.Debt();const auto returns=r.driveCursor.returned;assert(debt>.66);
        f.Input();assert(!r.actionHandoff.pending&&r.physicalStep.token&&f.returned[0]>0&&f.returned[1]>0);
        assert(!r.row.converged&&r.driveCursor.returned==returns+1); // Receipt does not move the body.
        f.Integrate();SetY(f.returned[1]*driveStep);AlienReplicaNativePhysicsTick();
        assert(!r.fault&&r.followStep.token&&r.row.error<=.75f&&resets==1);}
    {ActionHandoffFixture f;f.Emergence();auto& r=motionSlots[0].runtime;f.Input();
        AlienReplicaNativePhysicsTick();assert(!r.followStep.token&&!r.actionHandoff.pending&&r.row.error>.75f);}
    // Every rejection tests the real admission predicate, with an actual
    // constructor transition and authentic command interval already queued.
    for(unsigned fault=0;fault<9;++fault){ActionHandoffFixture f;f.Emergence();auto& r=motionSlots[0].runtime;
        auto in=MotionSelected(motionSlots[0],now);assert(MotionActionHandoffAllows(r,in));
        switch(fault){
        case 0:++in.desired.sequence;break;
        case 1:++nativeActionRevision;break;
        case 2:++r.velocityClock.previousMs;break;
        case 3:r.row.root[0]+=.001f;break;
        case 4:r.row.physics[0]+=.001f;break;
        case 5:in.extrapolationMs=1;break;
        case 6:r.driveCursor.pending[0].attempted=true;break;
        case 7:now+=251;break;
        case 8:in.drive.sample.displacement+=.01;break;}
        assert(!MotionActionHandoffAllows(r,in));}
    {ActionHandoffFixture f;f.Emergence();auto& r=motionSlots[0].runtime;const auto returns=r.driveCursor.returned;
        image[0x1307A48+0xAA]=1;f.Input();assert(!r.actionHandoff.pending&&!r.physicalStep.token&&r.driveCursor.returned==returns);}
    {ActionHandoffFixture f;auto& r=motionSlots[0].runtime;--r.lastAppliedSequence;f.Emergence();
        assert(!r.actionHandoff.pending&&r.fault&&!strcmp(r.row.state,"native_reset_with_unaccepted_command"));}
    {ActionHandoffFixture f;animationFailAfterConstruction=true;f.Emergence();
        assert(motionSlots[0].runtime.fault&&!motionSlots[0].runtime.actionHandoff.pending);}
}
void HiddenSuccessorUsesExactFirstEndpoint(){using namespace aimp;
    for(const auto type:{75,76}){ActionHandoffFixture f;auto& r=motionSlots[0].runtime;
        // Genuine preceding native input/physical proof already exists. Its
        // residual is still counted; a new action cannot reset it to zero.
        now=10285;driveStep=.006f;auto source=Source(++f.sequence,now,1.66f);
        alien_activity::Sample next{now,uint8_t(type),true,true,false};next.actionRevision=2;next.target[0]=10;
        const uint32_t mode=type==76?5:2;
        assert(SendState(source,mode,&next,f.sequence,1));
        assert(AlienReplicaNativeSubmitDrive(binding,{f.sequence,1,now,true,false,0,.02*f.sequence},now));
        motionPlaybackDelayMs=100;now+=100;AlienReplicaNativeSchedulerTick(P(body));
        const auto in=MotionSelected(motionSlots[0],now);assert(!in.velocityValid&&in.desired.sequence==source.sequence);
        assert(!r.fault&&r.actionHandoff.pending&&MotionActionHandoffAllows(r,in)&&MotionHiddenOwner(r));
        auto changed=in;changed.activity.actionType=type==75?76:75;assert(!MotionActionHandoffAllows(r,changed));
        const auto oldCredit=r.driveCursor.credited;const auto oldRoot=X();f.Input();
        assert(!r.fault&&!r.actionHandoff.pending&&r.physicalStep.token&&f.returned[0]>99.f&&f.returned[1]==0);
        assert(r.driveCursor.credited==oldCredit&&X()==oldRoot); // no synthetic Y credit or physical application
        f.Integrate();AlienReplicaNativePhysicsTick();assert(!r.fault&&r.row.error<.40f&&resets==1);
    }
    //209's real18 ->75 climb begins with a source command-backed rise. The
    // exact authored request must retire, including deferred native mode
    // recomputation, without discarding the prior completed physical point.
    for(const bool deferred:{false,true}){ActionHandoffFixture f;f.Emergence();auto& r=motionSlots[0].runtime;
        f.Input();f.Integrate();SetY(f.returned[1]*driveStep);AlienReplicaNativePhysicsTick();
        assert(MotionScriptedOwner(r)&&r.followStep.token&&!r.driveCursor.count);
        const auto priorSource=r.application.source;const auto priorY=r.row.root[1];
        const double command=r.driveCursor.displacement+.925;
        now+=62;driveStep=.02f;auto source=Source(++f.sequence,now,priorSource.root[0]+.25f);
        source.root[1]=source.physics[1]=priorSource.root[1]+.925f;
        alien_activity::Sample next{now,75,true,true,false};next.actionRevision=3;next.target[0]=10;
        assert(SendState(source,2,&next,f.sequence,1));
        assert(AlienReplicaNativeSubmitDrive(binding,{f.sequence,1,now,true,false,command,.02*f.sequence},now));
        deferRequestMode=deferred;AlienReplicaNativeSchedulerTick(P(body));
        if(deferred){assert(r.activityTransition&&!r.requestType&&MotionCancelledScriptedOwner(r));
            MotionRequestUpdateRun(body+0x2CD0,motionBase+0x28875D);}
        assert(!r.fault&&r.actionHandoff.pending&&MotionHiddenOwner(r));
        assert(MotionActionHandoffAllows(r,MotionSelected(motionSlots[0],now)));
        const auto returned=r.driveCursor.returned;f.Input();
        assert(!r.fault&&!r.actionHandoff.pending&&r.driveCursor.returned==returned+1&&f.returned[1]>0);
        f.Integrate();SetY(priorY+f.returned[1]*driveStep);AlienReplicaNativePhysicsTick();
        assert(!r.fault&&r.followStep.token&&r.row.error<=.75f&&resets==1);
    }
}
void NativeActivityHorizontalClockContinuity(){
    using namespace aimp;Setup();EnterHidden(action,nullptr);hiddenEnters=0;
    alignas(16) unsigned char stack[0x340]{};auto* packet=stack+0x280;float native[4]{};
    const auto publish=[&](uint32_t sequence,uint32_t revision,uint8_t type,float x){
        alien_activity::Sample activity{now,type,true,true,type==77};activity.actionRevision=revision;
        if(type==75)activity.target[0]=10;
        assert(SendState(Source(sequence,now,x),2,&activity));};
    const auto input=[&](){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B,100.f,native);};
    publish(1,1,77,0);AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();
    now=10050;publish(2,1,77,0);input();AlienReplicaNativePhysicsTick();
    now=10100;publish(3,1,77,0);input();AlienReplicaNativePhysicsTick();AlienReplicaNativeSchedulerTick(P(body));input();
    auto& r=motionSlots[0].runtime;assert(r.baseline&&!r.handoff.pinned&&r.velocityClock.previousMs==10100);
    now=10130;publish(4,2,75,.3f);AlienReplicaNativeSchedulerTick(P(body));
    assert(targetTransitions==1&&r.activityNativeRevision==nativeActionRevision&&r.velocityClock.previousMs==10100);
    input();assert(native[0]>0&&native[2]==0&&r.row.velocityProbe.presentationElapsedMs==30&&!r.fault);
    SetX(.3f); // explicit position double, independent of native-return credit
    now=10160;publish(5,3,77,.3f);AlienReplicaNativeSchedulerTick(P(body));
    assert(hiddenEnters==1&&activityCancels==1&&r.velocityClock.previousMs==10130);
    input();assert(native[0]==0&&native[2]==0&&r.velocityClock.previousMs==10160);
    now=10190;publish(6,4,75,.6f);AlienReplicaNativeSchedulerTick(P(body));
    assert(targetTransitions==2&&r.velocityClock.previousMs==10160);
    input();assert(native[0]>0&&native[2]==0&&r.row.velocityProbe.presentationElapsedMs==30&&!r.fault);
    SetX(.6f);now=10220;publish(7,4,75,.63f);AlienReplicaNativeSchedulerTick(P(body));
    image[0x1307A48+0xAA]=1;input();assert(native[0]==0&&native[1]==0&&native[2]==0&&r.velocityClock.previousMs==10220);
    // Alternate/AA phases discard elapsed time, never bank it for following.
    now=10240;publish(8,4,75,.65f);AlienReplicaNativeSchedulerTick(P(body));input();
    assert(r.row.velocityProbe.presentationElapsedMs==20&&r.velocityClock.previousMs==10240&&!r.fault);
    const auto prior=r.velocityClock.previousMs;const auto original=driveOriginals;
    DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3F6D43);
    assert(driveOriginals==original+1&&r.velocityClock.previousMs==prior&&!r.driveReceipt.pending);
    now+=251;input();assert(!r.velocityClock.primed&&native[0]==0&&native[2]==0); // no freshness renewal
    publish(9,4,75,.7f);AlienReplicaNativeSchedulerTick(P(body));input();
    assert(!r.fault&&native[0]==0&&native[2]==0&&r.velocityClock.primed&&!r.row.velocityProbe.presentationElapsedMs);
    // Failed native transition must not restore a saved same-address clock.
    now+=20;publish(10,5,77,.7f);activityWorks=false;AlienReplicaNativeSchedulerTick(P(body));
    assert(r.fault&&!r.velocityClock.primed&&!strcmp(r.row.state,"native_activity_transition_readback_failed"));
}
void NeutralClockDiscardBoundaries(){
    using namespace aimp;Setup();alignas(16) unsigned char stack[0x340]{};auto* packet=stack+0x280;float native[4]{};
    const auto input=[&](){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B,100.f,native);
        assert(native[0]==0&&native[2]==0);};
    Send(1,0);AlienReplicaNativeSchedulerTick(P(body));input();auto& r=motionSlots[0].runtime;
    const auto originalSource=r.correctionSource.sampleTimeMs,originalReceived=r.correctionReceivedAt;
    now+=80;Send(2,0);input();assert(r.velocityClock.previousMs==10080&&r.row.velocityProbe.presentationElapsedMs==80);
    // An authority presentation remap behind the spent high-water mark cannot
    // replay an interval. Returning to that mark is still a duplicate.
    motionPlaybackDelayMs=1;input();assert(r.velocityClock.previousMs==10080&&!r.row.velocityProbe.presentationElapsedMs);
    motionPlaybackDelayMs=0;input();assert(r.velocityClock.previousMs==10080&&!r.row.velocityProbe.presentationElapsedMs);
    now+=15;Send(3,0);input();assert(r.velocityClock.previousMs==10095&&r.row.velocityProbe.presentationElapsedMs==15);
    now+=15;Send(4,0);W(manager,0xB8,2);input();W(manager,0xB8,0);
    assert(native[1]==0&&r.velocityClock.previousMs==10110&&r.row.velocityProbe.presentationElapsedMs==15);
    // Fresh receipt after a native callback gap anchors only, even while the
    // same actor remains owned. Its paused251ms never becomes movement.
    now+=251;Send(5,0);input();assert(r.velocityClock.previousMs==10361&&!r.row.velocityProbe.presentationElapsedMs);
    assert(r.correctionSource.sampleTimeMs==originalSource&&r.correctionReceivedAt==originalReceived&&!resets&&!r.row.applied);
    ownerValid=false;DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);ownerValid=true;
    assert(!r.velocityClock.primed&&!r.driveReceipt.pending); // authority loss does not carry the high-water anchor
    input();assert(r.velocityClock.primed&&!r.row.velocityProbe.presentationElapsedMs);
    npcPairedOwnedTest=[](const NpcPositionActor&,uint64_t){return true;};
    DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);npcPairedOwnedTest=nullptr;
    assert(!r.velocityClock.primed&&!r.driveReceipt.pending);
    input();assert(r.velocityClock.primed);
    r.traversalDraining=true;DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);r.traversalDraining=false;
    assert(!r.velocityClock.primed&&!r.driveReceipt.pending);
    input();assert(r.velocityClock.primed);
    AlienReplicaNativeReset();DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    assert(!r.velocityClock.primed&&!r.driveReceipt.pending&&motionSlots[0].input.close);
}
void HiddenActivityBaselineAndCommandContinuity(){
    using namespace aimp;Setup();EnterHidden(action,nullptr);hiddenEnters=0;
    auto publish=[&](uint32_t seq,float y,double metres){auto s=Source(seq,now,0);s.root[1]=s.physics[1]=y;
        alien_activity::Sample a{now,77,true,true,true};assert(SendState(s,2,&a,seq,1));
        assert(AlienReplicaNativeSubmitDrive(binding,{seq,1,now,true,false,metres,.02*seq},now));};
    publish(1,.5f,.5);AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();
    auto& r=motionSlots[0].runtime;assert(r.verifying&&r.hidden77Owned&&r.driveBaselinePinned&&resets==1&&!creates&&!hiddenEnters);
    alignas(16) unsigned char replicaStack[0x340]{};auto* packet=replicaStack+0x280;driveLocal=5000.f;
    auto input=[&](){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);float y=0;memcpy(&y,packet+0xA4,4);return y;};
    assert(input()==0&&r.driveCursor.primed&&r.driveCursor.displacement==.5); // native gravity is already off in77
    image[0x1307A48+0xAA]=1;assert(input()==0&&r.driveCursor.primed); // real reset bypass cannot discard baseline anchor
    now+=50;publish(2,.7f,.7);assert(input()==0);AlienReplicaNativePhysicsTick();
    now+=50;publish(3,.9f,.9);assert(input()==0);AlienReplicaNativePhysicsTick();assert(r.baseline&&r.row.correctionVerified==1);
    AlienReplicaNativeSchedulerTick(P(body));assert(!strcmp(r.row.state,"following_native_hidden_movement")&&!creates&&!r.requestType);
    const auto velocity=input();assert(std::fabs(velocity-20.f)<.0001f&&r.driveApplied==1); // all .4m since actual baseline, once
    SetY(.5f+velocity*.02f);AlienReplicaNativePhysicsTick();assert(!r.fault&&std::fabs(r.row.root[1]-.9f)<.0001f);
    assert(input()==0); // duplicate presentation interval spends no command
    now+=251;assert(input()==0); // stale exact77 holds competing target, no artificial source freshness
    assert(r.driveApplied==2);assert(!hiddenExits&&!idleTransitions);
    AlienReplicaNativeReset();AlienReplicaNativeSchedulerTick(P(body));assert(!AlienReplicaNativeBusy());
    assert(body[0x2DA]&&action[0x1A]==77&&!hiddenExits); // cleanup does not pretend source unhide
}
void HiddenMovingHandoffSpendsPinnedDriveOnce(){
    using namespace aimp;Setup();EnterHidden(action,nullptr);hiddenEnters=0;
    auto publish=[&](uint32_t seq){const auto elapsed=(now-10000)*.001f;auto s=Source(seq,now,6.3f*elapsed);
        s.root[1]=s.physics[1]=.5f+elapsed;alien_activity::Sample a{now,77,true,true,true};
        assert(SendState(s,2,&a,seq,1));assert(AlienReplicaNativeSubmitDrive(binding,{seq,1,now,true,false,.5+double(now-10000)*.001,.02*seq},now));};
    publish(1);AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();
    now=10050;publish(2);AlienReplicaNativePhysicsTick();now=10100;publish(3);AlienReplicaNativePhysicsTick();
    auto& r=motionSlots[0].runtime;assert(r.baseline&&r.driveBaselinePinned&&r.driveCursor.displacement==.5);
    alignas(16) unsigned char replicaStack[0x340]{};auto* packet=replicaStack+0x280;driveLocal=5000.f;
    auto input=[&](){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);float y=0;memcpy(&y,packet+0xA4,4);return y;};
    // A temporary native root/physics difference is still outside the handoff
    // proof's unchanged .10m bound, but below the ordinary divergence fault.
    // The scheduler offers authentic work before the position guard. Its Wait
    // and the subsequent native AA bypass accept none of that queued command;
    // neither changes the fixed baseline or either original deadline.
    now=10125;publish(4);F(physical,0x120,.11f);AlienReplicaNativeSchedulerTick(P(body));
    assert(!strcmp(r.row.state,"awaiting_exact_source_handoff")&&r.row.held&&r.driveBaselinePinned);
    assert(input()==0&&r.driveCursor.displacement==.625&&r.driveCursor.count==1);
    assert(r.driveCursor.Debt()==.125&&r.driveCursor.credited==0&&!r.driveCursor.returned&&r.driveCursor.pending[0].queuedAt==10125);
    assert(r.commandAnchorValid&&r.commandAnchorDrive.sample.displacement==.5&&r.handoff.correctedAt==10000&&r.handoff.verifiedAt==10100);
    image[0x1307A48+0xAA]=1;assert(input()==0&&r.driveBaselinePinned&&r.driveCursor.displacement==.625);
    assert(r.driveCursor.Debt()==.125&&r.driveCursor.credited==0&&!r.driveCursor.returned&&r.driveCursor.pending[0].queuedAt==10125);
    assert(r.commandAnchorDrive.sample.displacement==.5&&r.handoff.correctedAt==10000&&r.handoff.verifiedAt==10100);
    F(physical,0x120,0);now=10175;publish(5);AlienReplicaNativeSchedulerTick(P(body));
    assert(r.handoff.active&&r.row.error>.75f&&!r.row.held&&!r.requestType&&!creates);
    assert(!strcmp(r.row.state,"following_native_hidden_movement"));
    const auto neutral=r.driveNeutral;const float y=input();
    assert(std::fabs(y-8.75f)<.0001f&&r.driveNeutral==neutral&&r.driveApplied==1&&!r.driveBaselinePinned);
    assert(std::fabs(r.driveCursor.displacement-.675)<.0000001&&input()==0&&r.driveApplied==2);
    // Successful input application does not renew the physical deadline or
    // claim convergence. A blocked body still expires at the original bound.
    now=10351;publish(6);AlienReplicaNativeSchedulerTick(P(body));
    assert(r.fault&&!strcmp(r.row.state,"baseline_follow_handoff_expired")&&resets==1);
}
struct HiddenBoundaryRemainderFixture {
    alignas(16) unsigned char stack[0x340]{};
    float returned[4]{};
    void Input(){using namespace aimp;RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),stack+0x280,motionBase+0x3FF97B,100.f,returned);}
    HiddenBoundaryRemainderFixture(uint8_t nextType=77){using namespace aimp;
        Setup();EnterHidden(action,nullptr);SetY(13.7906656f);
        AlienReplicaBirth birth;birth.source=Source(7,now-50,0);
        birth.source.root[1]=birth.source.physics[1]=13.7906656f;
        birth.activity={birth.source.sampleTimeMs,76,true,true,false};birth.activity.actionRevision=2;
        birth.activity.target[0]=-27.9922085f;birth.activity.target[1]=12.1972046f;birth.activity.target[2]=-54.1120987f;birth.activity.speedIndex=2;
        birth.drive={6,1,now-50,true,false,13.7904386,.137948636};birth.sourceMode=5;
        birth.receivedAt=now-50;birth.factoryAt=now;birth.factoryBody=P(body);birth.factoryId=binding.actor.id;birth.factoryGeneration=generation;
        memcpy(birth.factoryRoot,birth.source.root,12);memcpy(birth.factoryPhysics,birth.source.physics,12);
        assert(AlienReplicaNativeSubmitBirth(binding,birth));Input();AlienReplicaNativePhysicsTick();
        now=10050;auto point=Source(10,now,0);point.root[1]=point.physics[1]=17.7536411f;
        auto activity=birth.activity;activity.sourceMs=now;
        assert(SendState(point,5,&activity,9,1));
        assert(AlienReplicaNativeSubmitDrive(binding,{9,1,now,true,false,17.7533578,.207643185},now));
        AlienReplicaNativeSchedulerTick(P(body));auto& r=motionSlots[0].runtime;
        assert(!r.fault&&r.handoff.active&&MotionHiddenOwner(r));
        driveStep=.030f;Input();assert(returned[1]>99.99f&&r.driveCursor.returned==1&&r.driveCursor.count==1);
        SetY(13.7906656f+returned[1]*driveStep);AlienReplicaNativePhysicsTick();
        assert(r.row.error>.96f&&r.handoff.active&&!r.handoff.completed);
        now=10100;point.sequence=11;point.sampleTimeMs=now;
        activity={now,nextType,true,true,nextType==77};activity.actionRevision=nextType==76?2:3;
        if(nextType!=77){memcpy(activity.target,birth.activity.target,12);activity.speedIndex=nextType==76?2:0;}
        assert(SendState(point,nextType==76?5:2,&activity,10,1));
        assert(AlienReplicaNativeSubmitDrive(binding,{10,1,now,true,false,17.7533578,.23098306},now));
        // Hold the real endpoint at76->77/75, or just before76->75. None
        // supplies an interpolated slope; all retain genuine unaccepted work.
        if(nextType==76){auto following=point;following.sequence++;following.sampleTimeMs+=50;
            auto next=activity;next.sourceMs=following.sampleTimeMs;next.actionType=75;next.actionRevision++;next.speedIndex=0;
            now=following.sampleTimeMs;
            assert(SendState(following,2,&next,10,1));}
        motionPlaybackDelayMs=100;now=10200;AlienReplicaNativeSchedulerTick(P(body));
        const auto in=MotionSelected(motionSlots[0],now);
        assert(!in.velocityValid&&in.activity.actionType==nextType&&in.desired.sequence==11);
        if(r.fault||r.row.held||!r.handoff.active||!MotionHiddenOwner(r)||r.requestType!=(nextType==76?5:0))
            std::fprintf(stderr,"hidden boundary%u: fault%d held%d active%d owner%d request%u state%s handoff%s debt%.9g mode%u native%u\n",
                unsigned(nextType),r.fault,r.row.held,r.handoff.active,MotionHiddenOwner(r),r.requestType,r.row.state,r.handoff.state,r.driveCursor.Debt(),MotionWord(P(body)+0x2CF0),unsigned(action[0x1A]));
        assert(!r.fault&&!r.row.held&&r.handoff.active&&MotionHiddenOwner(r)&&r.requestType==(nextType==76?5:0));
        if(nextType==77)assert(activityCancels==1&&stops==1&&releases==1&&hiddenEnters==2);
        assert(!resets);
        assert(MotionHandoffCommandRemainder(r,in)&&r.driveCursor.pending[0].queuedAt==10050);
    }
};
void HiddenBoundaryFinishesReturnedCommand(){using namespace aimp;
    for(const auto type:{77,76,75}){HiddenBoundaryRemainderFixture f{uint8_t(type)};auto& r=motionSlots[0].runtime;
    const auto y=r.row.root[1];const auto verified=r.handoff.verifiedAt,corrected=r.handoff.correctedAt;
    const auto debt=r.driveCursor.Debt(),credited=r.driveCursor.credited;f.Input();
    assert(!r.fault&&!r.driveCursor.count&&r.driveCursor.returned==2&&r.physicalStep.token);
    assert(std::fabs((r.driveCursor.credited-credited)-debt)<.000001&&r.handoff.active&&!r.handoff.completed);
    SetY(y+f.returned[1]*driveStep);AlienReplicaNativePhysicsTick();
    assert(!r.fault&&!r.handoff.pinned&&r.handoff.completed==1&&r.row.error<.001f);
    assert(r.handoff.verifiedAt==verified&&r.handoff.correctedAt==corrected&&!resets);}
}
void HiddenBoundaryRemainderRefusals(){using namespace aimp;
    HiddenBoundaryRemainderFixture f;auto& r=motionSlots[0].runtime;const auto good=MotionSelected(motionSlots[0],now);
    auto bad=good;bad.drive.sample.segment++;assert(!MotionHandoffCommandRemainder(r,bad));
    bad=good;bad.activity.actionRevision++;assert(!MotionHandoffCommandRemainder(r,bad));
    bad=good;bad.desired.health=0;assert(!MotionHandoffCommandRemainder(r,bad));
    bad=good;bad.desired.paired=true;assert(!MotionHandoffCommandRemainder(r,bad));
    bad=good;bad.extrapolationMs=1;assert(!MotionHandoffCommandRemainder(r,bad));
    auto altered=r;altered.driveCursor.pending[0].attempted=false;assert(!MotionHandoffCommandRemainder(altered,good));
    altered=r;altered.driveCursor.returned=0;assert(!MotionHandoffCommandRemainder(altered,good));
    altered=r;altered.row.rootPhysicsError=.10001f;assert(!MotionHandoffCommandRemainder(altered,good));
    altered=r;altered.row.root[0]+=.751f;assert(!MotionHandoffCommandRemainder(altered,good));
    ++nativeActionRevision;assert(!MotionHandoffCommandRemainder(r,good));--nativeActionRevision;
    ownerValid=false;assert(!MotionHandoffCommandRemainder(r,good));ownerValid=true;
    now=10251;assert(!MotionHandoffCommandRemainder(r,good));
    AlienReplicaNativeSchedulerTick(P(body));assert(r.fault&&r.handoff.expired==1&&!r.handoff.completed);
    // Actual command acceptance without physical travel cannot finish the
    // handoff; the original physical deadline remains authoritative.
    HiddenBoundaryRemainderFixture blocked;auto& b=motionSlots[0].runtime;blocked.Input();
    AlienReplicaNativePhysicsTick();assert(b.handoff.active&&!b.handoff.completed);
    now=10251;AlienReplicaNativeSchedulerTick(P(body));assert(b.fault&&b.handoff.expired==1&&!b.handoff.completed);
}
void GroundCommandFragmentPreservesDebt(){using namespace aimp;
    alignas(16) unsigned char context[0x50]{},registry[0x50]{},ground[0x30]{},stack[0x340]{};
    auto* packet=stack+0x280;float returned[4]{};
    const auto input=[&](int support=2){RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B,100.f,returned,support);};
    const auto prepare=[&](){Setup();memset(context,0,sizeof(context));memset(registry,0,sizeof(registry));memset(ground,0,sizeof(ground));memset(stack,0,sizeof(stack));
        W(image,0x1307A48+0x10,P(context));W(context,0xC,P(registry));W(registry,8,P(ground));
        W(ground,0,motionBase+0xEF8F94);W(image,0xEF8F94+0x18,motionBase+0x3F4250);F(image,0xDBB1A0,.001f);
        F(packet,0x14,1);F(packet,0x54,1);F(packet,0xB4,-31.3920021f);driveStep=.005f;
        const auto publish=[&](unsigned seq,float x,double y){auto source=Source(seq,now,x);source.root[1]=source.physics[1]=float(y);
            assert(SendState(source,2,nullptr,seq,1));assert(AlienReplicaNativeSubmitDrive(binding,{seq,1,now,true,true,y,.005*seq},now));};
        publish(1,0,0);AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();
        now=10050;publish(2,0,0);input();AlienReplicaNativePhysicsTick();
        now=10100;publish(3,0,0);input();AlienReplicaNativePhysicsTick();
        now=10175;publish(4,.25f,.000012);AlienReplicaNativeSchedulerTick(P(body));
        assert(motionSlots[0].runtime.requestType==9&&motionSlots[0].runtime.solver.returned);
    };
    prepare();auto& r=motionSlots[0].runtime;const auto queued=now; // ordinary command queues at actual input
    input();assert(!r.fault&&r.driveCursor.count==1&&returned[1]>0&&returned[1]<=.001f);
    assert(r.driveCursor.credited>0&&r.driveCursor.Debt()>.0000069&&r.driveCursor.pending[0].queuedAt==queued);
    const auto before=r.driveCursor.credited;
    now+=60;input();assert(!r.fault&&r.driveCursor.count==1&&r.driveCursor.credited>before&&r.driveCursor.pending[0].queuedAt==queued);
    now+=60;input();assert(!r.fault&&!r.driveCursor.count&&std::fabs(r.driveCursor.credited-.000012)<AlienDriveLedger::CommandEpsilon);
    assert(r.row.root[1]==0); // accepted command still does not prove world travel
    // No solver return/contact acceptance means no credit, even with a prefix.
    prepare();input(1);assert(!r.fault&&r.driveCursor.credited==0&&r.driveCursor.count==1);
    now+=251;input(1);assert(r.fault&&r.driveCursor.failed&&!strcmp(r.driveCursor.reason,"native_drive_debt_expired"));
    // A changed native support/owner/lifetime or absent original return cannot
    // invoke the narrow flat-ground fragment contract.
    prepare();DriveScope good;good.runtime=r;good.input=MotionSelected(motionSlots[0],now);good.metres=.000012;good.runtime.driveValid=true;
    auto bounded=good;DriveGroundFragment(bounded,.005f);assert(bounded.metres<good.metres&&bounded.metres>0);
    // Actual203 receiver support has zero gravity after duplicate-gravity
    // suppression. It uses the same original projection predicate.
    auto playback=good;playback.runtime.solver.gravity[1]=0;DriveGroundFragment(playback,.005f);
    assert(playback.metres==bounded.metres);
    playback=good;playback.runtime.solver.gravity[1]=1;DriveGroundFragment(playback,.005f);assert(playback.metres==good.metres);
    for(unsigned fault=0;fault<14;++fault){auto bad=good;
        switch(fault){case 0:bad.runtime.solver.returned=false;break;case 1:bad.runtime.solver.state=4;break;
        case 2:bad.runtime.solver.normal[0]=.01f;break;case 3:bad.runtime.solver.surfaceVelocity[1]=.01f;break;
        case 4:bad.runtime.solver.stateFlags16=1;break;case 5:bad.runtime.solver.filtered=true;break;
        case 6:bad.runtime.solver.body++;break;case 7:bad.runtime.solver.generation++;break;
        case 8:bad.runtime.solver.returnedAt=now-251;break;case 9:bad.runtime.solver.updateRva++;break;
        case 10:bad.runtime.requestType=5;break;case 11:bad.input.drive.sample.gravity=false;break;
        case 12:bad.metres=-good.metres;break;case 13:bad.runtime.solver.thread++;break;}
        const auto original=bad.metres;DriveGroundFragment(bad,.005f);assert(bad.metres==original);
    }
    ground[0x16]=1;auto changed=good;DriveGroundFragment(changed,.005f);assert(changed.metres==good.metres);ground[0x16]=0;
    F(image,0xDBB1A0,.002f);changed=good;DriveGroundFragment(changed,.005f);assert(changed.metres==good.metres);
}
void PreCollisionHorizontalNativeReceipt(){
    using namespace aimp;
    alignas(16) unsigned char stack[0x340]{};auto* packet=stack+0x280;auto* finalVelocity=reinterpret_cast<float*>(stack);
    const auto prime=[&](){Setup();Baseline();now=10175;Send(4,1.1025f);AlienReplicaNativeSchedulerTick(P(body));
        float first[4]{};FollowingVelocity(.02f,first);assert(first[0]==0&&first[2]==0);
        now+=43;Send(5,6.3f*((now-10000)*.001f));AlienReplicaNativeSchedulerTick(P(body));};
    prime();DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    auto& r=motionSlots[0].runtime;float intended[3]{};memcpy(intended,packet+0xA0,12);
    assert(intended[0]>0&&intended[2]==0&&intended[0]!=37.f); // no autonomous37/-43 input reaches support
    assert(r.driveReceipt.pending&&r.driveReceipt.horizontal&&!r.driveReceipt.neutral);
    const auto clock=r.velocityClock.previousMs;const auto sequence=r.driveReceipt.token;
    // A contact/state solver can redirect the proposed vector. The setter
    // must preserve that actual result, rather than reinstall host intent.
    finalVelocity[0]=.25f;finalVelocity[1]=-2;finalVelocity[2]=-.1f;finalVelocity[3]=7;
    float replacement[4]={8,8,8,8};
    assert(!AlienReplicaNativePrepareVelocity(P(wrapper),motionBase+0x3FFB7C,finalVelocity,driveStep,replacement));
    assert(replacement[0]==8&&r.velocityClock.previousMs==clock&&r.driveReceipt.token==sequence);
    const auto token=AlienReplicaNativeVelocityBegin(P(wrapper),motionBase+0x3FFB7C,finalVelocity,finalVelocity,driveStep);assert(token);
    memcpy(physical+0x1B0,finalVelocity,12);AlienReplicaNativeVelocityReturned(token);
    assert(!r.fault&&!r.driveReceipt.pending&&r.velocityClock.previousMs==clock);
    // A duplicate outer setter cannot spend that source interval again or
    // fall back to the former post-cap following implementation.
    const auto returned=r.driveCursor.returned;const auto credited=r.driveCursor.credited;
    assert(AlienReplicaNativePrepareVelocity(P(wrapper),motionBase+0x3FFB7C,finalVelocity,driveStep,replacement));
    assert(r.fault&&!strcmp(r.row.state,"native_horizontal_input_receipt_missing_or_changed"));
    assert(replacement[0]==0&&replacement[2]==0&&replacement[1]==-2&&replacement[3]==7);
    assert(!r.velocityClock.primed&&r.velocityClock.previousMs==0&&
        r.driveCursor.returned==returned&&r.driveCursor.credited==credited); // fault holds/reset, no second application

    prime();const auto before=motionSlots[0].runtime.velocityClock.previousMs;
    image[0x1307A48+0xAA]=1;RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    assert(!motionSlots[0].runtime.fault&&!motionSlots[0].runtime.driveReceipt.pending&&
        motionSlots[0].runtime.velocityClock.previousMs==now&&now-before==43&&
        motionSlots[0].runtime.row.velocityProbe.presentationElapsedMs==43); // discard the native AA interval

    prime();DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    finalVelocity[0]=12;finalVelocity[1]=-2;finalVelocity[2]=-9;finalVelocity[3]=7;++nativeActionRevision;
    assert(AlienReplicaNativePrepareVelocity(P(wrapper),motionBase+0x3FFB7C,finalVelocity,driveStep,replacement));
    assert(replacement[0]==0&&replacement[2]==0&&replacement[1]==-2&&replacement[3]==7);
    assert(!AlienReplicaNativeVelocityBegin(P(wrapper),motionBase+0x3FFB7C,finalVelocity,replacement,driveStep));
    memcpy(physical+0x1B0,replacement,12); // original receives the hold, never the superseded action's XYZ
    assert(MotionWord(P(physical)+0x1B0)==0&&MotionWord(P(physical)+0x1B8)==0);
    assert(motionSlots[0].runtime.fault); // different actual native constructor, same address

    prime();DriveRun(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3F6D43);
    assert(!motionSlots[0].runtime.driveReceipt.pending);
    assert(AlienReplicaNativePrepareVelocity(P(wrapper),motionBase+0x3FFB7C,finalVelocity,driveStep,replacement));
    assert(motionSlots[0].runtime.fault); // excluded nested/reset call cannot authorize ordinary following
}
void FixedBaselineRejectsAutonomousHorizontalInput(){
    using namespace aimp;Setup();EnterHidden(action,nullptr);
    const auto publish=[](uint32_t seq,uint8_t type){auto s=Source(seq,now,0);s.root[1]=s.physics[1]=.5f;
        alien_activity::Sample activity{now,type,true,true,type==77};assert(SendState(s,2,&activity));};
    publish(1,77);AlienReplicaNativeSchedulerTick(P(body));
    auto& r=motionSlots[0].runtime;assert(r.correctionPending&&!resets);
    // v179's genuine75 command escaped the closed baseline as -91.4845m/s,
    // moving the reset point .4013m in one native step. This is only a setter
    // and integration double: actual collision/native readback needs replay.
    const float incoming[4]={14.f,-2.f,-91.4844666f,7.f};float selected[4]{};
    const auto neutral=[&](){const auto beforeCalls=r.row.velocityCalls;
        assert(AlienReplicaNativePrepareVelocity(P(wrapper),motionBase+0x3FFB7C,incoming,.00438612467f,selected));
        assert(selected[0]==0&&selected[2]==0&&selected[1]==incoming[1]&&selected[3]==incoming[3]);
        assert(incoming[0]==14.f&&incoming[2]==-91.4844666f&&r.row.velocityCalls==beforeCalls+1);
        assert(r.row.velocityProbe.replaced&&!r.row.velocityProbe.clockNeeded&&!r.row.velocityProbe.clockValid);
        SetX(X()+selected[0]*.00438612467f);
        float z=0;memcpy(&z,body+0x78,4);z+=selected[2]*.00438612467f;F(body,0x78,z);F(physical,0x128,z);
    };
    neutral();assert(r.correctionPending&&!resets&&!r.row.correctionVerified);
    AlienReplicaNativePhysicsTick();assert(r.verifying&&resets==1);
    const auto originalAt=r.correctionAt;
    // New source activity cannot move the fixed point or renew its clock.
    now+=50;publish(2,75);AlienReplicaNativeSchedulerTick(P(body));neutral();AlienReplicaNativePhysicsTick();
    assert(r.verifying&&r.verificationTicks==1&&r.correctionAt==originalAt);
    ownerValid=false;assert(!AlienReplicaNativePrepareVelocity(P(wrapper),motionBase+0x3FFB7C,incoming,.01f,selected));ownerValid=true;
    npcPairedOwnedTest=[](const NpcPositionActor&,uint64_t){return true;};
    assert(!AlienReplicaNativePrepareVelocity(P(wrapper),motionBase+0x3FFB7C,incoming,.01f,selected));npcPairedOwnedTest=nullptr;
    assert(!AlienReplicaNativePrepareVelocity(P(player),motionBase+0x3FFB7C,incoming,.01f,selected));
    now+=50;publish(3,75);neutral();AlienReplicaNativePhysicsTick();
    assert(r.baseline&&!r.verifying&&!r.fault&&r.row.correctionVerified==1&&resets==1&&r.correctionAt==originalAt);
}
void IssuedBaselineReceiptSurvivesNewSourceActivity(){
    PreCollisionHorizontalNativeReceipt();
    FixedBaselineRejectsAutonomousHorizontalInput();
    using namespace aimp;
    const auto begin=[](){Setup();EnterHidden(action,nullptr);hiddenEnters=0;
        auto source=Source(1,now,0);source.root[1]=source.physics[1]=.5f;
        alien_activity::Sample hidden{now,77,true,true,true};assert(SendState(source,2,&hidden));
        AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();
        assert(motionSlots[0].runtime.verifying&&resets==1);};
    const auto change=[](uint32_t sequence){auto source=Source(sequence,now,0);source.root[1]=source.physics[1]=.6f;
        alien_activity::Sample backstage{now,75,true,true,false};assert(SendState(source,2,&backstage));
        AlienReplicaNativeSchedulerTick(P(body));};
    begin();now+=50;change(2);AlienReplicaNativePhysicsTick();
    assert(motionSlots[0].runtime.verifying&&motionSlots[0].runtime.verificationTicks==1);
    now+=50;change(3);AlienReplicaNativePhysicsTick();const auto& verified=motionSlots[0].runtime;
    assert(verified.baseline&&!verified.verifying&&verified.row.correctionVerified==1);
    assert(verified.handoff.correctedAt==10000&&verified.handoff.verifiedAt==10100);
    assert(resets==1&&!hiddenExits&&!idleTransitions&&!creates); // no activity is synthesized by readback
    begin();now+=251;change(2);AlienReplicaNativePhysicsTick();const auto& expired=motionSlots[0].runtime;
    assert(expired.fault&&!expired.verifying&&!expired.baseline&&!expired.row.correctionVerified);
    assert(!strcmp(expired.row.state,"native_baseline_readback_expired")&&resets==1);
}
void NativeActivityTransitionsAndExactAdmission(){
    using namespace aimp;Setup();
    auto state=Source(1,now,0);alien_activity::Sample hidden{now,77,true,true,true};hidden.actionRevision=1;
    // An activity receipt alone cannot authorize any motion or native call.
    assert(AlienReplicaNativeSubmitActivity(binding,hidden,now));AlienReplicaNativeSchedulerTick(P(body));assert(!hiddenEnters&&!resets);
    auto wrong=state;wrong.sampleTimeMs++;assert(!AlienReplicaNativeSubmit(binding,wrong,now,2));
    assert(AlienReplicaNativeSubmit(binding,state,now,2));AlienReplicaNativeSchedulerTick(P(body));
    assert(hiddenEnters==1&&body[0x2DA]&&action[0x1A]==77&&!creates);
    AlienReplicaNativeSchedulerTick(P(body));assert(hiddenEnters==1); // stable source does not reconstruct77
    now+=50;auto visible=Source(2,now,0);alien_activity::Sample transitional{now,77,false,false,true};
    assert(SendState(visible,2,&transitional));AlienReplicaNativeSchedulerTick(P(body));
    assert(hiddenExits==1&&visibleRestores==1&&idleTransitions==1&&action[0x1A]==1&&!body[0x2DA]&&body[0x263]);
    auto snap=AlienReplicaNativeRead();assert(snap.activityReadbackValid&&snap.activityVerified==2&&!snap.hidden77Owned&&!snap.failed);
    assert(snap.activity.actionType==77&&snap.nativeActivity.actionType==1); // explicit native retirement, not fabricated host action
    Setup();EnterHidden(action,nullptr);hiddenEnters=0;
    alien_activity::Sample constructing{now,0,false,false,false};assert(SendState(Source(1,now,0),0,&constructing));
    AlienReplicaNativeSchedulerTick(P(body));assert(!hiddenExits&&action[0x1A]==77); // uninitialized source mode does not unhide
    Setup();activityWorks=false;assert(SendState(Source(1,now,0),2,&hidden));AlienReplicaNativeSchedulerTick(P(body));
    assert(AlienReplicaNativeRead().failed&&hiddenEnters==1);AlienReplicaNativeSchedulerTick(P(body));assert(hiddenEnters==1);
    Setup();auto foreign=binding;foreign.epoch.hostNonce++;
    assert(!AlienReplicaNativeSubmitActivity(foreign,hidden,now)&&!AlienReplicaNativeBusy());
    Setup();EnterHidden(action,nullptr);hiddenEnters=0;assert(SendState(Source(1,now,0),2,&hidden));
    AlienReplicaNativeSchedulerTick(P(body));now+=50;transitional.sourceMs=now;revokeOnUnhide=true;
    assert(SendState(Source(2,now,0),2,&transitional));AlienReplicaNativeSchedulerTick(P(body));
    assert(hiddenExits==1&&!visibleRestores&&!idleTransitions&&motionSlots[0].input.close);
}
void ActivityTimelineBoundary(){
    using namespace aimp;Setup();motionPlaybackDelayMs=100;
    alien_activity::Sample h{now,77,true,true,true};assert(SendState(Source(1,now,0),2,&h));
    assert(AlienReplicaNativeSubmitDrive(binding,{1,1,now,true,false,0,.02},now));
    now+=100;alien_activity::Sample v{now,1,false,false,false};assert(SendState(Source(2,now,4),2,&v));
    assert(AlienReplicaNativeSubmitDrive(binding,{2,1,now,true,true,.4,.04},now));
    auto& s=motionSlots[0];s.runtime.baseline=true;
    // Source clock10050 lies across actual10000hidden/10100visible boundary.
    // Both movement and drive retain the authentic pre-boundary endpoint.
    now+=50;auto selected=MotionSelected(s,now);assert(selected.activity.hidden77&&selected.desired.root[0]==0);
    assert(!selected.interpolated&&!selected.velocityValid&&selected.drive.valid&&selected.presentationTime==10000&&selected.drive.time==10000&&selected.drive.sample.displacement==0);
    now+=50;selected=MotionSelected(s,now);assert(!selected.activity.hidden77&&selected.desired.root[0]==4&&!selected.velocityValid);
    assert(selected.drive.valid&&selected.trajectorySupported); // command evidence does not fabricate positional velocity
    now+=10;assert(SendState(Source(3,now,4.1f)));selected=MotionSelected(s,now);
    assert(!selected.activity.hidden77&&selected.desired.root[0]>=4&&selected.desired.root[0]<4.1f); // same-phase interpolation resumes

    Setup();motionPlaybackDelayMs=100;assert(SendState(Source(1,now,0)));
    assert(AlienReplicaNativeSubmitDrive(binding,{1,1,now,true,false,0,.02},now));
    auto first=MotionSelected(motionSlots[0],now+100);
    assert(first.drive.valid&&!first.velocityValid&&first.trajectorySupported);
    now+=100;auto rising=Source(2,now,.2f);rising.root[1]=rising.physics[1]=1;assert(SendState(rising));
    // A genuine same-phase10m/s Y slope is refused without its native command
    // receipt, then admitted with that receipt. Horizontal feed-forward stays2m/s.
    const auto savedDrive=motionSlots[0].drive;motionSlots[0].drive.Clear();auto noDrive=MotionSelected(motionSlots[0],now+50);
    assert(!noDrive.drive.valid&&!noDrive.velocityValid&&!noDrive.trajectorySupported);
    motionSlots[0].drive=savedDrive;
    assert(AlienReplicaNativeSubmitDrive(binding,{2,1,now,true,true,1,.04},now));
    auto supported=MotionSelected(motionSlots[0],now+50);
    assert(supported.drive.valid&&supported.velocityValid&&supported.trajectorySupported);
    assert(std::fabs(supported.velocity[0]-2.f)<.001f&&std::fabs(supported.velocity[1]-10.f)<.001f);
}
void BackstageTypedActivityAndSourceLane(){
    using namespace aimp;Setup();EnterHidden(action,nullptr);hiddenEnters=0;
    alien_activity::Sample sweep{now,76,true,true,false};sweep.actionRevision=1;sweep.target[0]=10;sweep.target[1]=18;sweep.target[2]=-28;sweep.speedIndex=2;
    auto source=Source(1,now,0);source.root[1]=source.physics[1]=.5f;
    assert(SendState(source,5,&sweep,1,1));assert(AlienReplicaNativeSubmitDrive(binding,{1,1,now,true,false,0,.02},now));
    AlienReplicaNativeSchedulerTick(P(body));auto view=AlienReplicaNativeRead();
    assert(!view.failed&&sweepTransitions==1&&creates==1&&submits==1&&MotionOwnedRequest(motionSlots[0].runtime));
    assert(MotionRequest5(P(body),76,P(allocation)+12)&&view.typedRequestOwned&&view.nativeTargetMatches&&view.nativeIncarnationValid);
    assert(view.nativeActivity.speedIndex==2&&view.nativeActivity.actionType==76&&view.sourceMode==5&&view.nativeMode==5);
    AlienReplicaNativePhysicsTick();assert(resets==1&&motionSlots[0].runtime.verifying);
    alignas(16) unsigned char replicaStack[0x340]{};auto* packet=replicaStack+0x280;
    for(unsigned n=2;n<=3;++n){now+=50;source.sequence=n;source.sampleTimeMs=now;sweep.sourceMs=now;
        assert(SendState(source,5,&sweep));assert(AlienReplicaNativeSubmitDrive(binding,{n,1,now,true,false,.001*(now-10000),.02*n},now));
        AlienReplicaNativeSchedulerTick(P(body));RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
        AlienReplicaNativePhysicsTick();}
    assert(motionSlots[0].runtime.baseline&&motionSlots[0].runtime.driveNeutral==2&&creates==1&&sweepTransitions==1&&!stops);
    now+=25;source.sequence=4;source.sampleTimeMs=now;source.root[1]=source.physics[1]=.625f;sweep.sourceMs=now;
    assert(SendState(source,5,&sweep));assert(AlienReplicaNativeSubmitDrive(binding,{4,1,now,true,false,.125,.08},now));
    AlienReplicaNativeSchedulerTick(P(body));RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    view=AlienReplicaNativeRead();assert(!view.failed&&view.driveApplied==1&&view.typedRequestOwned&&view.nativeTargetMatches);
    assert(!strcmp(view.state,"following_native_hidden_movement")&&sweepTransitions==1);
    now+=251;AlienReplicaNativeSchedulerTick(P(body));assert(stops==1&&releases==1&&motionSlots[0].runtime.row.held);
    const auto neutralBefore=motionSlots[0].runtime.driveNeutral;RunReplicaDrive(reinterpret_cast<void*>(binding.actor.entry),packet,motionBase+0x3FF97B);
    assert(motionSlots[0].runtime.driveNeutral==neutralBefore+1&&motionSlots[0].runtime.driveApplied==1);
    // Cancelling our5 does not reopen local75/76 root intent while its exact
    // action remains alive. Stale hold never renews/spends the host command.
    // Real75 hidden-controller lane has no fabricated type5. It retires only
    // our old76 request and uses the full native transition once per revision.
    now+=50;source.sequence=5;source.sampleTimeMs=now;alien_activity::Sample target{now,75,true,true,false};
    target.actionRevision=2;target.target[0]=3;target.target[1]=18;target.target[2]=-20;
    assert(SendState(source,2,&target));AlienReplicaNativeSchedulerTick(P(body));view=AlienReplicaNativeRead();
    assert(!view.failed&&targetTransitions==1&&stops==1&&releases==1&&!view.typedRequestOwned&&view.nativeTargetMatches);
    AlienReplicaNativeSchedulerTick(P(body));assert(targetTransitions==1);
    auto changed=target;changed.target[0]+=1;changed.sourceMs=++now;source.sampleTimeMs=now;++source.sequence;
    assert(!SendState(source,2,&changed)); // immutable source revision cannot acquire a different native target
    //256 native constructions can reuse the byte serial but not the exact
    // constructor journal token. No silent reconstruction of an old host action.
    nativeActionRevision+=256;AlienReplicaNativeSchedulerTick(P(body));assert(AlienReplicaNativeRead().failed&&targetTransitions==1);
    AlienReplicaNativeReset();AlienReplicaNativeSchedulerTick(P(body));assert(!AlienReplicaNativeBusy());

    // Final-command capture must admit mode5 only with the actual active5
    // head, exact native76 class/target and the proven request flags.
    Setup();sweep.sourceMs=now;assert(SendState(Source(1,now,0),5,&sweep));AlienReplicaNativeSchedulerTick(P(body));
    AlienReplicaNativeObserveSource(&binding.actor);DriveSource pin=driveSource;DriveOperands operands;operands.ordinary=true;operands.nativeDt=.02f;operands.metres=.1;
    DrivePublish(pin,operands,now);alien_drive::Sample captured;assert(AlienReplicaNativeCaptureDrive(binding.actor,captured)&&captured.ordinary);
    allocation[12+0x21]=0;now+=20;DrivePublish(pin,operands,now);
    assert(AlienReplicaNativeCaptureDrive(binding.actor,captured)&&!captured.ordinary);
}
void DeferredRequestManagerContinuation(){
    using namespace aimp;
    for(unsigned refusal=0;refusal<4;++refusal){
        Setup();deferRequestMode=true;EnterHidden(action,nullptr);
        alien_activity::Sample sweep{now,76,true,true,false};sweep.actionRevision=1;sweep.target[1]=18;
        assert(SendState(Source(1,now,0),5,&sweep));AlienReplicaNativeSchedulerTick(P(body));
        auto& r=motionSlots[0].runtime;assert(MotionHiddenOwner(r));
        // The baseline receipt is independent of the request retirement.
        r.correctionPending=false;r.baseline=true;
        r.driveCursor.pending[0]={.2,now,now};r.driveCursor.count=1;
        const auto debtAt=now;now+=125;
        alien_activity::Sample target{now,75,true,true,false};target.actionRevision=2;target.target[1]=18;
        assert(SendState(Source(2,now,0),2,&target));AlienReplicaNativeSchedulerTick(P(body));
        assert(stops==1&&releases==1&&activityCancels==1&&(action[8]&6)==6&&MotionWord(P(body)+0x2CF0)==5&&r.activityTransition&&!targetTransitions);
        assert(r.driveCursor.count==1&&r.driveCursor.pending[0].queuedAt==debtAt);
        AlienReplicaNativeSchedulerTick(P(body));
        assert(!r.fault&&activityCancels==1&&stops==1&&!targetTransitions&&r.activityCancelled);
        if(refusal==1)ownerValid=false;
        if(refusal==2)now=debtAt+251;
        MotionRequestUpdateRun(body+0x2CD0,motionBase+(refusal==3?0x28875E:0x28875D));
        assert(requestUpdates==1&&MotionWord(P(body)+0x2CF0)==1);
        if(!refusal){assert(targetTransitions==1&&!r.activityTransition&&!r.fault&&!(action[8]&6)&&!r.activityCancelled&&activityCancels==1);
            assert(r.driveCursor.count==1&&r.driveCursor.pending[0].queuedAt==debtAt&&r.driveCursor.Debt()==.2);
            MotionRequestUpdateRun(body+0x2CD0,motionBase+0x28875D);assert(requestUpdates==2&&targetTransitions==1);
        }else assert(!targetTransitions);
        if(refusal==2)assert(r.fault&&!strcmp(r.row.state,"native_drive_debt_expired"));
    }
    for(unsigned refusal=0;refusal<3;++refusal){
        Setup();deferRequestMode=true;EnterHidden(action,nullptr);
        alien_activity::Sample sweep{now,76,true,true,false};sweep.actionRevision=1;sweep.target[1]=18;
        assert(SendState(Source(1,now,0),5,&sweep));AlienReplicaNativeSchedulerTick(P(body));
        auto& r=motionSlots[0].runtime;r.correctionPending=false;r.baseline=true;
        now+=50;alien_activity::Sample target{now,75,true,true,false};target.actionRevision=2;target.target[1]=18;
        assert(SendState(Source(2,now,0),2,&target));
        if(refusal==0)cancelChangesFlags=false;
        if(refusal==1)++nativeActionRevision;
        if(refusal==2)W(image,0xDBB360+0x34,motionBase+0x16F0);
        AlienReplicaNativeSchedulerTick(P(body));
        assert(r.fault&&!stops&&!targetTransitions&&activityCancels==(refusal==0?1u:0u));
    }
    // Real stale request release leaves mode5 until the native exit guard
    // observes cancellation. New fresh source may retire only that exact
    // retained action; releasing the request must not erase action ownership.
    for(unsigned foreign=0;foreign<2;++foreign){
    Setup();deferRequestMode=true;EnterHidden(action,nullptr);
    alien_activity::Sample sweep{now,76,true,true,false};sweep.actionRevision=1;sweep.target[1]=18;
    assert(SendState(Source(1,now,0),5,&sweep));AlienReplicaNativeSchedulerTick(P(body));
    auto& stale=motionSlots[0].runtime;stale.correctionPending=false;stale.baseline=true;
    now+=251;AlienReplicaNativeSchedulerTick(P(body));
    assert(stops==1&&!stale.handle.control&&!activityCancels&&MotionWord(P(body)+0x2CF0)==5);
    if(foreign)W(body,0x2CE4,1);
    ++now;alien_activity::Sample target{now,75,true,true,false};target.actionRevision=2;target.target[1]=18;
    assert(SendState(Source(2,now,0),2,&target));AlienReplicaNativeSchedulerTick(P(body));
    if(foreign){assert(stale.fault&&!activityCancels&&!targetTransitions);continue;}
    assert(!stale.fault&&activityCancels==1&&stops==1&&!targetTransitions);
    MotionRequestUpdateRun(body+0x2CD0,motionBase+0x28875D);
    assert(!stale.fault&&targetTransitions==1&&activityCancels==1);
    }
}
void AuthoredAnimationOwnershipAndRetirement(){
    using namespace aimp;Setup();EnterHidden(action,nullptr);hiddenEnters=0;
    alien_activity::Sample hidden{now,77,true,true,true};auto s=Source(1,now,0);
    assert(SendState(s,2,&hidden));AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();
    for(unsigned n=2;n<=3;++n){now+=50;s.sequence=n;s.sampleTimeMs=now;hidden.sourceMs=now;assert(SendState(s,2,&hidden));AlienReplicaNativePhysicsTick();}
    now+=10;s.sequence=4;s.sampleTimeMs=now;alien_activity::Sample animation{now,18,true,true,false};
    animation.actionRevision=2;animation.descriptor.captured=true;assert(SendState(s,2,&animation));AlienReplicaNativeSchedulerTick(P(body));
    auto view=AlienReplicaNativeRead();assert(!view.failed&&view.scriptedOwned&&view.activityValid&&view.nativeActivity.actionType==18);
    assert(view.typedRequestOwned&&view.nativeMode==5&&MotionRequest5(P(body),18,P(allocation)+12));
    // Native18 may unhide before the next exact source flag transition. Keep
    // physical ownership, but never acknowledge mismatched activity flags.
    body[0x2D9]=body[0x2DA]=0;AlienReplicaNativeSchedulerTick(P(body));view=AlienReplicaNativeRead();
    assert(view.scriptedOwned&&!view.activityValid&&!view.failed);
    now+=50;s.sequence=5;s.sampleTimeMs=now;animation.sourceMs=now;animation.hiddenBody=animation.hiddenMode=false;
    assert(SendState(s,2,&animation));AlienReplicaNativeSchedulerTick(P(body));assert(AlienReplicaNativeRead().activityValid);
    const auto revision=nativeActionRevision;AlienReplicaNativeReset();assert(AlienReplicaNativeBusy());
    // Physics cannot manufacture the native action cleanup transition.
    AlienReplicaNativePhysicsTick();assert(nativeActionRevision==revision&&AlienReplicaNativeBusy());
    body[0x263]=1;AlienReplicaNativeSchedulerTick(P(body));assert(nativeActionRevision==revision+1&&!AlienReplicaNativeBusy());
}
void AuthoredAnimationVisibilityUsesOriginalOperation(){
    using namespace aimp;
    for(unsigned failure=0;failure<3;++failure){
        Setup();Baseline();now+=10;
        alien_activity::Sample animation{now,18,true,true,false};animation.actionRevision=2;animation.descriptor.captured=true;
        assert(SendState(Source(4,now,X()),2,&animation));AlienReplicaNativeSchedulerTick(P(body));
        auto& r=motionSlots[0].runtime;assert(MotionScriptedOwner(r));
        body[0x2D9]=body[0x2DA]=1;
        const auto revision=nativeActionRevision,createCount=creates,submitCount=submits;
        now+=50;animation.sourceMs=now;animation.hiddenBody=animation.hiddenMode=false;
        assert(SendState(Source(5,now,X()),2,&animation));
        if(failure==1)activityWorks=false;
        if(failure==2)revokeOnUnhide=true;
        AlienReplicaNativeSchedulerTick(P(body));
        assert(hiddenExits==1&&!visibleRestores&&!idleTransitions&&nativeActionRevision==revision);
        assert(creates==createCount&&submits==submitCount&&!stops&&!releases);
        if(failure){assert(r.fault&&!AlienReplicaNativeRead().activityValid);continue;}
        assert(!r.fault&&MotionScriptedOwner(r)&&AlienReplicaNativeRead().activityValid);
        AlienReplicaNativeSchedulerTick(P(body));assert(hiddenExits==1);
    }
}
void FailedAnimationConstructionStillRetires(){
    using namespace aimp;Setup();Baseline();now+=10;
    alien_activity::Sample animation{now,18,false,false,false};animation.actionRevision=2;animation.descriptor.captured=true;
    animationFailAfterConstruction=true;assert(SendState(Source(4,now,X()),2,&animation));
    AlienReplicaNativeSchedulerTick(P(body));const auto failed=AlienReplicaNativeRead();
    assert(failed.failed&&!failed.scriptedOwned&&animationRevision==2&&MotionWord(P(action))==motionBase+0xEADB58);
    const auto revision=nativeActionRevision;
    // The failed initialization never reached MotionActivityPin. Its native
    // constructor receipt must nevertheless retain the actor until scheduler
    // cleanup invokes the normal transition; physics cannot dispatch it.
    AlienReplicaNativeReset();AlienReplicaNativePhysicsTick();
    assert(nativeActionRevision==revision&&AlienReplicaNativeBusy()&&motionSlots[0].runtime.gate);
    AlienReplicaNativeSchedulerTick(P(body));
    assert(nativeActionRevision==revision+1&&idleTransitions==1&&!AlienReplicaNativeBusy());
}
void InterruptibleAnimationKeepsAuthoredRequest(){
    using namespace aimp;
    for(bool closing:{false,true}){
        Setup();Baseline();now+=10;
        alien_activity::Sample animation{now,18,false,false,false};animation.actionRevision=2;
        animation.descriptor.captured=true;animation.descriptor.flags=0x20;
        assert(SendState(Source(4,now,X()),2,&animation));AlienReplicaNativeSchedulerTick(P(body));
        auto& r=motionSlots[0].runtime;assert(MotionScriptedOwner(r)&&r.requestType==5&&MotionWord(P(body)+0x2CF0)==5);
        assert((action[8]&6)==2&&MotionRequest5(P(body),18,r.handle.request));
        const auto native=nativeActionRevision;
        // Original manager must see the authored request while interruptible
        // bit1 is set. A constructor/animation-instance receipt alone is not
        // this native ownership contract.
        RequestUpdate(body+0x2CD0,nullptr);assert(MotionScriptedOwner(r)&&nativeActionRevision==native);
        float result[4]{};FollowingVelocity(.02f,result);assert(!r.fault&&AlienReplicaNativeRead().drivePhase.eligible);
        W(allocation,12+0x1C,75);assert(!MotionScriptedOwner(r));W(allocation,12+0x1C,18);
        ++nativeActionRevision;assert(!MotionScriptedOwner(r));--nativeActionRevision;
        deferRequestMode=true;
        if(closing){AlienReplicaNativeReset();AlienReplicaNativeSchedulerTick(P(body));
            assert(!AlienReplicaNativeBusy()&&activityCancels==1&&stops==1&&releases==1&&idleTransitions==1);
        }else{
            now+=50;alien_activity::Sample visible{now,55,false,false,false};visible.actionRevision=3;
            assert(SendState(Source(5,now,X()),2,&visible));AlienReplicaNativeSchedulerTick(P(body));
            assert(!r.fault&&r.activityTransition&&r.activityCancelled&&activityCancels==1&&stops==1&&releases==1&&!idleTransitions);
            // The original request manager, not Stop283DB0, changes mode5.
            MotionRequestUpdateRun(body+0x2CD0,motionBase+0x28875D);
            if(r.fault||activityCancels!=1||stops!=1||releases!=1||idleTransitions!=1)
                std::fprintf(stderr,"animation exit: state=%s cancel=%u stop=%u release=%u idle=%u mode=%u type=%u cancelled=%d request=%u\n",
                    r.row.state,activityCancels,stops,releases,idleTransitions,MotionWord(P(body)+0x2CF0),unsigned(action[0x1A]),int(r.activityCancelled),r.requestType);
            assert(!r.fault&&activityCancels==1&&stops==1&&releases==1&&idleTransitions==1);
            assert(action[0x1A]==1&&!r.scriptedOwned&&nativeActionRevision==native+1);
            AlienReplicaNativeSchedulerTick(P(body));assert(!r.fault);
        }
    }
}
aimp::alien_relocation::Event Relocation(){
    aimp::alien_relocation::Event e;e.revision=1;e.sourceMs=e.beganMs=now;e.target[0]=2;e.target[1]=9;
    e.yawValid=true;e.yaw=1.25f;return e;
}
void ExplicitRelocationNativeReceipt(){
    using namespace aimp;Setup();auto e=Relocation();
    // No ordinary sample is fabricated to allocate this event's native owner.
    assert(AlienReplicaNativeSubmitRelocation(binding,e,now));AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();
    auto row=AlienReplicaNativeRead();assert(!row.failed&&alien_relocation::Same(row.relocationApplied,e)&&resets==1&&yawSets==1);
    assert(!row.row.applied&&!row.row.converged&&row.row.held&&row.baseline);
    assert(AlienReplicaNativeSubmitRelocation(binding,e,now));AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();assert(resets==1&&yawSets==1);
    assert(!SendState(Source(1,now-1,0)));
    auto after=Source(2,now+1,2);after.root[1]=after.physics[1]=9;assert(SendState(after));
    Setup();e=Relocation();yawWorks=false;assert(AlienReplicaNativeSubmitRelocation(binding,e,now));
    AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();row=AlienReplicaNativeRead();
    assert(row.failed&&!row.relocationApplied.revision&&resets==1&&yawSets==1);
    AlienReplicaNativePhysicsTick();assert(resets==1); // failed full readback cannot retry native reset
    Setup();e=Relocation();e.origin[1]=.751f;assert(AlienReplicaNativeSubmitRelocation(binding,e,now));
    AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();assert(AlienReplicaNativeRead().failed&&!resets);
    Setup();e=Relocation();assert(AlienReplicaNativeSubmitRelocation(binding,e,now));now+=251;
    AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();assert(AlienReplicaNativeRead().failed&&!resets);
}
void RelocationDrainsExistingTraversalEnd(){
    using namespace aimp;Setup();Baseline();alien_traversal::Event path;
    path.revision=1;path.sequence=1;path.sourceMs=path.beganMs=now;path.goal[0]=2;
    assert(AlienReplicaNativeSubmitTraversal(binding,path,now));AlienReplicaNativeSchedulerTick(P(body));
    assert(AlienReplicaNativeRead().traversalOwned);auto e=Relocation();assert(AlienReplicaNativeSubmitRelocation(binding,e,now));
    path.sequence++;path.phase=alien_traversal::Phase::Ended;path.end=alien_traversal::End::Completed;
    W(allocation,24,3);assert(AlienReplicaNativeSubmitTraversal(binding,path,now));
    AlienReplicaNativeSchedulerTick(P(body));assert(stops==1&&releases==1&&resets==1);
    AlienReplicaNativeSchedulerTick(P(body));AlienReplicaNativePhysicsTick();const auto row=AlienReplicaNativeRead();
    assert(!row.failed&&!row.traversalOwned&&row.traversalApplied.phase==alien_traversal::Phase::Ended);
    assert(alien_relocation::Same(row.relocationApplied,e)&&resets==2&&yawSets==1);
}
}
namespace aimp {
uint32_t CharacterSpawnGeneration(){return generation;}
void AlienReplicaOwnerActorPhase(uintptr_t){}
void AlienLifecycleNativeBirthActorPhase(uintptr_t){}
bool AlienLifecycleNativeBirthControllerPending(uintptr_t entry){return birthControllerCandidate&&entry==binding.actor.entry;}
void AlienLifecycleNativeBirthControllerPhase(uintptr_t entry){
    assert(entry==binding.actor.entry&&birthControllerCandidate&&!motionSlots[0].allocated);
    assert(TryAcquireSRWLockExclusive(&motionLock));ReleaseSRWLockExclusive(&motionLock);
    ++birthControllerCalls;assert(AlienReplicaNativeSubmitBirth(binding,deferredBirth));birthControllerCandidate=false;
}
bool AlienReplicaOwnerIdentity(const AlienReplicaOwnerBinding& b,bool){return ownerValid&&b.authority==binding.authority&&b.self==binding.self&&
    b.epoch==binding.epoch&&b.incarnation==binding.incarnation&&b.actor.body==binding.actor.body&&b.actor.id==binding.actor.id&&b.actor.generation==generation;}
AlienReplicaOwnerSnapshot AlienReplicaOwnerRead(){AlienReplicaOwnerSnapshot s;s.available=true;s.registered=s.identityValid=s.requestsQuiet=ownerValid;return s;}
void AlienReplicaOwnerForgetRequest(uintptr_t b,uintptr_t r){assert(b==P(body)&&r==P(allocation)+12);++forgets;}
AlienReplicaRequestPermit::AlienReplicaRequestPermit(const AlienReplicaOwnerBinding& b,uintptr_t r){active_=AlienReplicaOwnerIdentity(b)&&r==P(allocation)+12;if(active_)++permits;}
AlienReplicaRequestPermit::~AlienReplicaRequestPermit(){}
bool AlienLifecycleNativeActionRevision(const NpcPositionActor& a,uintptr_t nativeAction,uint32_t& revision){
    if(a.body!=P(body)||a.id!=binding.actor.id||a.generation!=generation||nativeAction!=P(action))return false;
    revision=nativeActionRevision;return true;
}
bool AlienActivityAnimationInstall(uintptr_t){return true;}
bool AlienActivityAnimationApply(const AlienReplicaOwnerBinding& b,uint32_t revision,const AlienActivityDescriptor& d){
    if(!AlienReplicaOwnerIdentity(b)||!AlienActivityDescriptorValid(d))return false;
    assert(MotionRequest5(P(body),18,P(allocation)+12)); // authored request precedes the full transition
    animationRevision=revision;animationRetiring=false;++nativeActionRevision;++action[0x19];
    action[8]=uint8_t((d.flags>>4)&2);
    W(action,0,motionBase+0xEADB58);action[0x1A]=18;return !animationFailAfterConstruction;
}
bool AlienActivityAnimationMatches(const AlienReplicaOwnerBinding& b,uint32_t revision){return AlienReplicaOwnerIdentity(b)&&
    !animationRetiring&&revision==animationRevision&&MotionWord(P(action))==motionBase+0xEADB58;}
void AlienActivityAnimationRetire(){animationRetiring=true;}
bool AlienActivityAnimationForget(){const bool had=animationRevision!=0;animationRevision=0;animationRetiring=false;return had;}
bool AlienActivityAnimationRetirementTarget(const AlienReplicaOwnerBinding& b,uintptr_t& out,uint32_t& revision){
    out=0;revision=0;if(!AlienReplicaOwnerIdentity(b,true)||!animationRevision||MotionWord(P(action))!=motionBase+0xEADB58)return false;
    out=P(action);revision=nativeActionRevision;return true;
}
bool AlienActivityAnimationBusy(){if(MotionWord(P(action))!=motionBase+0xEADB58){animationRevision=0;return false;}return animationRevision!=0;}
bool AlienTraversalNativeAvailable(){return true;}
bool AlienTraversalNativeInstall(uintptr_t){return false;}
bool AlienRelocationNativeInstall(uintptr_t){return false;}
bool HookFunction(void*,void*,void**){return false;}
}
int main(){_set_error_mode(_OUT_TO_STDERR);_CrtSetReportMode(_CRT_ASSERT,_CRTDBG_MODE_FILE);_CrtSetReportFile(_CRT_ASSERT,_CRTDBG_FILE_STDERR);_set_abort_behavior(0,_WRITE_ABORT_MSG|_CALL_REPORTFAULT);CommandLedgerPreservesLimitedIntervals();GroundCommandFragmentPreservesDebt();DeferredBirthControllerBoundary();AdjustedFactoryBirthRequiresNativeAlignment();FactoryBirthAndAcceptedDebt();FollowingCommandAdmissionAndNativeReceipt();FollowingCommandAdmissionRefusals();FollowingCommandCreditIsNotWorldTravel();FollowingCommandCollisionDeadlineAndReversal();FollowingCommandUsesHeldSourcePoint();FollowingCommandHorizontalAdmission();OldReturnedVerticalTailReservesPlanarBudget();FollowingCommandSegmentAndDeathInvalidateAnchor();MeasuredMovingHandoff();BlockedNativeBodyExpires();OrdinaryCorrectionIntervalKeepsNativeNeutralReceipt();ExactEvidenceAndExpiry();TraversalSpendsHandoff();NativeDriveOperandAndLease();NativeSourceFinalCapture();SourceIntegratedCheckpointOwnership();BaselinePinsLatestSourceAndNeutralIntent();ExactBaselineDriveDependency();AlienIdleZeroAnimationStepAndNativeSkip();ExpiredOrdinaryOwnerNeutrality();OrdinaryRequestBoundaryNeutrality();OrdinaryRetiredOwnerTransition();FixedProofObservesDiscardedHorizontalIntervals();HandoffConsumesActualPostPhysicsStep();HandoffPostPhysicsRefusesBorrowedOrLateProof();PhysicalFollowingUsesOnlyNextMeasuredSourceInterval();PhysicalFollowingRejectsMissingOrChangedReadback();PhysicalSampleKeepsItsExactDriveDependency();MissingDriveWaitsWithoutRenewingDebt();CommandTrajectoryHoldsActualSourcePoint();HiddenFollowingUsesNativeSourceInterval();ScriptedFollowingConsumesMeasuredVerticalStep();NativeActionHandoffDispatchRequiresPhysicalProof();HiddenSuccessorUsesExactFirstEndpoint();NativeActivityHorizontalClockContinuity();NeutralClockDiscardBoundaries();HiddenActivityBaselineAndCommandContinuity();HiddenMovingHandoffSpendsPinnedDriveOnce();HiddenBoundaryFinishesReturnedCommand();HiddenBoundaryRemainderRefusals();IssuedBaselineReceiptSurvivesNewSourceActivity();NativeActivityTransitionsAndExactAdmission();ActivityTimelineBoundary();BackstageTypedActivityAndSourceLane();DeferredRequestManagerContinuation();AuthoredAnimationOwnershipAndRetirement();AuthoredAnimationVisibilityUsesOriginalOperation();FailedAnimationConstructionStillRetires();InterruptibleAnimationKeepsAuthoredRequest();ExplicitRelocationNativeReceipt();RelocationDrainsExistingTraversalEnd();std::puts("alien_replica_native: native hidden77 ownership/transitions, full-command continuity, immutable baseline and activity identity PASS (native calls/physics doubled)");}
