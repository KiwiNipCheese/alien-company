#include "game/npc_replica_native.h"
#include "game/npc_replica_rest.h"
#include "game/npc_walk_ahead.h"
#include "game/own_player_pin.h"
#include "game/alien_replica_native.h"
#include "game/npc_replica_ai.h"
#include "game/native_health_sync.h"
#include "game/native_motion_clock.h"
#include "game/npc_paired_native.h"
#include "game/player_hiding_kill_native.h"
#include "game/npc_native_action.h"
#include "net/npc_timeline.h"
#include "net/playback_delay.h"
#include <atomic>
#include "net/frame_window.h"
#include "game/character_spawn.h"
#include "core/log.h"
#include "core/hooks.h"
#include "core/twin_fault.h"
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <sstream>
#include <iomanip>
#include <intrin.h>

namespace aimp {namespace {
// RVAs refer only to the retail image pinned by NpcPositionScopeMatches.
// Ownership and request writes follow clone_walk.cpp/native EB00, while reset
// 3ECCA0's all-controller-shape propagation is covered by test_native_teleport.
// NPC reset persistence remains a live acceptance test, not a signature claim.
uintptr_t replicaBase=0;bool replicaInstalled=false,replicaVelocityInstalled=false;
bool replicaYawInstalled=false;
SRWLOCK replicaLock=SRWLOCK_INIT;
npc_timeline::Clock replicaTimelineClock;
constexpr uint32_t kMostDelayMs=100,kLeastDelayMs=60;constexpr int32_t kSpareMs=5;
uint32_t replicaPlaybackDelayMs=kMostDelayMs;   // under replicaLock
// [net] adaptive_delay: the delay follows the host's samples as they arrive, between kLeastDelayMs and the fixed 100 ms of before.
std::atomic<uint32_t> replicaDelayAsked{0};     // twin-npc-delay:<ms>
std::atomic<bool> replicaDelayAdapts{false};playback_delay::Adaptive replicaDelay;
// Initial placement is a separately verified absolute controller reset, not an
// ongoing trajectory correction, onto a point the host's actor stands on: any distance and
// height. A friend who joins a running world loads an image that has this actor where its
// script put it, not where it has wandered to since: a Joe 20-24 m off and 1 m higher was
// refused for good, and the friend's whole admission timed out on it. The following envelope (8 m for
// walkers) stays per species, npc_kind::Drive; a replica left outside it for
// OutsideRebaselineMs is placed again.
constexpr float InitialBaselineMetres=1.0e6f;
// (3 s until 0.10.15: a Joe its level had set down elsewhere was seen at the old place for that long.)
constexpr uint32_t OutsideRebaselineMs=300;
// A grab or drag-out must not begin on a replica this far from the host's place: it is placed first. (A Joe's begin wants it within 3 m of
// its victim; one stood further off for the whole second its begin may wait, and the grab was never seen.)
constexpr float PairedFarMetres=2.0f;
// A species that walks into its grabs is put at the host's place first when it stands further off than this. With 2 m a Joe that had just come out of its last
// break began where it stood, the hold drew the host's copy to it, and both were 3 m from the host's for the whole grab.
constexpr float PairedPlaceMetres=.75f;
// A fault ends by itself: the drive starts anew with a placement after 1 s, then 2, 4 ... FaultPauseMaxMs. Until 0.10.15 every one was
// for the rest of the character's life, and nothing said so: the Joe stood where it was while the host's walked on. Not after an exception
// inside the engine or a lost lifetime.
constexpr uint32_t FaultPauseMs=1000,FaultPauseMaxMs=16000;
struct ReplicaHandle {uint32_t request=0,control=0;};
using ReplicaCreate=ReplicaHandle*(__thiscall*)(void*,ReplicaHandle*);
using ReplicaSubmit=bool(__thiscall*)(void*);
using ReplicaStop=void(__thiscall*)(void*);
using ReplicaRelease=void(__thiscall*)(ReplicaHandle*);
using ReplicaReset=void(__thiscall*)(void*,const float*);
// Hidden state (npc_kind::Drive::visibility): 38B140(body,hidden) writes +2DA and
// +2D9 and the animator/weapon visibility (the call authored action 18 makes on a
// vent exit, 256C20); 3C0220(body) is the Character's leave-hidden reset; 25BDD0
// (action) is the complete in-place transition of the current action to idle.
// 3C0070(body) is the Character's enter-hidden counterpart of 3C0220: the
// enters of the backstage actions 75/76/77 (1FC0/2000/15A0) call it right after
// 38B140(true). It sets +2D9/+266/+267/+268, clears +260 and +262/+263 (the
// controller input 3F6890's root-motion addend and gravity) and the physics
// proxy's +174; 3C0220 restores them. Without it a hidden replica keeps its
// gravity and drops out of the vent between resets (2.1-2.5 m below the host's
// Alien).
using ReplicaHiddenSet=void(__thiscall*)(void*,bool);
using ReplicaTransition=void(__thiscall*)(void*);
ReplicaCreate replicaCreate=nullptr,replicaCreateHeading=nullptr,replicaCreateActivity=nullptr;ReplicaSubmit replicaSubmit=nullptr;ReplicaStop replicaStop=nullptr;
ReplicaRelease replicaRelease=nullptr;ReplicaReset replicaReset=nullptr;
ReplicaHiddenSet replicaHiddenSet=nullptr;ReplicaTransition replicaLeaveHidden=nullptr,replicaIdleTransition=nullptr,replicaEnterHidden=nullptr;
constexpr uintptr_t kHidden77Vtable=0xDBB1B8;   // the hidden-idle action (type 77) the Alien spawns backstage in
uint32_t ReplicaClock(){return GetTickCount();}uint32_t(*replicaNow)()=ReplicaClock;
bool ReplicaCopy(uintptr_t at,void* out,size_t n){
    __try{memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ReplicaRead(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&ReplicaCopy(at,out,4);}
uint32_t ReplicaWord(uintptr_t at){uint32_t n=0;ReplicaRead(at,&n);return n;}
struct ReplicaExecution {
    CRITICAL_SECTION* section=nullptr;
    ReplicaExecution(){
        if(!replicaBase)return;
        const auto manager=ReplicaWord(replicaBase+0x134EF40);if(!manager)return;
        auto* candidate=reinterpret_cast<CRITICAL_SECTION*>(replicaBase+0x134EF48);
        EnterCriticalSection(candidate);
        if(ReplicaWord(replicaBase+0x134EF40)!=manager){LeaveCriticalSection(candidate);return;}
        section=candidate;
    }
    ~ReplicaExecution(){if(section)LeaveCriticalSection(section);}
};
template<class T> bool ReplicaPut(uintptr_t at,const T& value){
    __try{memcpy(reinterpret_cast<void*>(at),&value,sizeof(value));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ReplicaPoint(uintptr_t at,float out[3]){return ReplicaCopy(at,out,12)&&npc_position::ValidVector(out);}
struct ReplicaOwner {
    NpcPositionActor actor;uint32_t player=0,playerId=0,playerLink=0;
    uint32_t leaf=0,parent=0,link=0,profile=0,executor=0,wrapper=0,steering=0,steeringControl=0;
    uint32_t shapes[14]{},shapeVtables[14]{};
};
struct ReplicaIntent {
    npc_position::State desired;uint32_t receivedAt=0;bool close=false,velocityValid=false,retainGate=false;
    bool timelineValid=true,interpolated=false;uint32_t presentationTime=0,presentationClock=0,extrapolationMs=0;
    float velocity[3]{};
};
struct ReplicaRuntime {
    ReplicaOwner owner;NpcReplicaNativeRow row;ReplicaHandle handle;
    uint32_t requestType=0; // One owned request: native movement9 OR stationary turn4.
    bool gate=false,speedOwned=false,baseline=false,correctionPending=false,verifying=false,fault=false;
    uint32_t previousSpeed=0,correctionAt=0,lastCorrection=0,verificationTicks=0,lastAppliedSequence=0;
    bool haveAppliedSequence=false;
    int64_t velocityQpc=0;bool velocityHistory=false;
    NativeMotionClockCursor velocityClock;
    float correctionTarget[3]{};
    uint32_t outsideSince=0;     // outside the following envelope since (0: inside)
    uint32_t faultAt=0,faultCount=0;bool faultForGood=false;const char* faultWhy="";
    uint32_t lastHiddenExit=0;   // npc_kind::Drive::visibility: one hidden exit per correction cooldown
    bool hiddenCorrection=false; // the pending/verifying reset follows a Character-hidden replica (no gravity)
    // A replayed vent action 18 that starts from hidden is first reset onto the
    // host's begin root (once per begin root): its drop starts where the host's did.
    bool action18AlignPending=false,action18Aligned=false;float action18Target[3]{};
    // npc_kind::Drive::alignPairedBegin: the replica stands at the host's paired
    // sample (or its one alignment reset completed) since the host turned paired.
    bool pairedAligned=false,pairedAlignPending=false;
    npc_replica_rest::Landings landings;   // the host stands where this body cannot
};
struct ReplicaSlot {bool allocated=false,busy=false;uint64_t serial=0;ReplicaIntent input;ReplicaRuntime runtime;npc_timeline::Buffer timeline;NpcReplicaMovingHeading movingHeading;};
ReplicaSlot replicaSlots[18];uint64_t replicaSerial=0;
uint32_t totalSubmitted=0,totalCorrected=0,totalVerified=0,totalErrors=0;
// Why authoritative states were refused (npc-sync.json native.refusals). A
// replica that keeps refusing stays in stale_input_hold; the reason names the
// check, the last refusal carries the timeline clock it was judged by.
enum ReplicaRefusalReason : unsigned {
    RefuseUnavailable,RefuseInvalidState,RefuseIdentity,RefuseReceiptStale,RefuseSlotClosing,RefuseActorChanged,
    RefuseEpochChanged,RefuseOlderIncarnation,RefuseSequenceNotNewer,RefuseNoFreeSlot,RefusePin,RefuseClockDiscontinuity,
    RefuseTimelineNotNewer,RefuseReasonCount};
constexpr const char* kRefusalNames[RefuseReasonCount]={"unavailable","invalid_state","identity_mismatch","receipt_stale","slot_closing",
    "actor_changed","epoch_changed","older_incarnation","sequence_not_newer","no_free_slot","pin_refused","clock_discontinuity",
    "timeline_not_newer"};
struct ReplicaRefusals {
    uint32_t counts[RefuseReasonCount]{};
    unsigned last=RefuseReasonCount;uint32_t lastAt=0,lastSequence=0,lastSampleMs=0,lastReceivedAt=0;entity_path::Path lastPath;
};
ReplicaRefusals replicaRefusals; // replicaLock
std::string ReplicaRefusalJson(){
    std::ostringstream o;AcquireSRWLockShared(&replicaLock);const auto r=replicaRefusals;const auto c=replicaTimelineClock;ReleaseSRWLockShared(&replicaLock);
    uint32_t total=0;for(const auto n:r.counts)total+=n;
    o<<"{\"total\":"<<total<<",\"byReason\":{";bool first=true;
    for(unsigned i=0;i<RefuseReasonCount;++i)if(r.counts[i]){o<<(first?"":",")<<'"'<<kRefusalNames[i]<<"\":"<<r.counts[i];first=false;}
    o<<"},\"last\":";
    if(r.last<RefuseReasonCount){
        o<<"{\"reason\":\""<<kRefusalNames[r.last]<<"\",\"ageMs\":"<<uint32_t(replicaNow()-r.lastAt)<<",\"sequence\":"<<r.lastSequence
         <<",\"sampleMs\":"<<r.lastSampleMs<<",\"receivedAt\":"<<r.lastReceivedAt<<",\"path\":\"";
        for(unsigned j=0;j<r.lastPath.count;++j){if(j)o<<'/';o<<std::hex<<std::uppercase<<std::setw(8)<<std::setfill('0')<<r.lastPath.ids[j];}
        o<<std::dec<<"\"}";
    }else o<<"null";
    o<<",\"clock\":{\"ready\":"<<(c.ready?"true":"false")<<",\"source\":"<<c.source<<",\"local\":"<<c.local<<",\"lastAhead\":"<<c.lastAhead
     <<",\"jumps\":"<<c.jumps<<",\"refused\":"<<c.refused<<",\"candidates\":"<<c.candidateCount<<"}}";
    return o.str();
}
// Caller holds replicaLock exclusively.
bool ReplicaRefuse(ReplicaRefusalReason reason,const NpcPositionActor& a,const npc_position::State& desired,uint32_t receivedAt){
    auto& r=replicaRefusals;const bool first=!r.counts[reason];++r.counts[reason];
    r.last=reason;r.lastAt=replicaNow();r.lastSequence=desired.sequence;r.lastSampleMs=desired.sampleTimeMs;r.lastReceivedAt=receivedAt;r.lastPath=a.path;
    if(first)AIMP_WARN("npc replica: first refusal %s id=%u sequence=%u sample=%u received=%u clock source=%u local=%u ahead=%d",
        kRefusalNames[reason],a.id,desired.sequence,desired.sampleTimeMs,receivedAt,replicaTimelineClock.source,replicaTimelineClock.local,
        replicaTimelineClock.lastAhead);
    return false;
}
// The replica's steering object is not the own player's. (A replaced player's memory is somebody else's by now.)
bool OwnSteering(const ReplicaOwner& o){const auto own=npc_position_native::NativePlayer(replicaBase,ReplicaRead);return own&&o.steering==ReplicaWord(own+0x42A8);}
bool ReplicaSame(const ReplicaOwner& o){
    const auto& a=o.actor;
    if(!a.generation||a.generation!=CharacterSpawnGeneration()||!a.body||!a.id||
       !o.player||a.body==o.player||!own_player::Same(replicaBase,a.generation,{o.player,o.playerId,o.playerLink},ReplicaRead)||
       ReplicaWord(a.body)!=replicaBase+0xEF5D80||ReplicaWord(a.body+0x50)!=a.id||
       ReplicaWord(a.body+0x54)!=o.leaf||ReplicaWord(a.body+0x58)!=o.parent||ReplicaWord(a.body+0x7C8)!=o.link||
       ReplicaWord(a.body+0x64)!=o.profile||ReplicaWord(o.profile+4)!=a.kind||!npc_kind::Generic(a.kind)||
       ReplicaWord(a.entry)!=a.body||ReplicaWord(a.entry+12)!=o.wrapper||ReplicaWord(o.wrapper+16)!=a.physical||
       ReplicaWord(a.physical)!=replicaBase+0x1013974||ReplicaWord(a.body+0x34D8)!=o.executor||
       ReplicaWord(o.executor)!=replicaBase+0xEEDF24||ReplicaWord(o.executor+12)!=a.body||ReplicaWord(o.executor+16)!=a.id||
       ReplicaWord(a.body+0x2CD0)!=a.body||ReplicaWord(a.body+0x42A8)!=o.steering||
       ReplicaWord(a.body+0x42AC)!=o.steeringControl||OwnSteering(o))return false;
    unsigned matches=0,ids=0;
    for(unsigned i=0;i<18;++i){const auto body=ReplicaWord(replicaBase+0x1307A48+i*0xB0);matches+=body==a.body;if(body)ids+=ReplicaWord(body+0x50)==a.id;}
    return matches==1&&ids==1;
}
bool ReplicaLiving(const ReplicaOwner& o){
    const auto body=o.actor.body;const auto mode=ReplicaWord(body+0x2CF0);
    return (ReplicaWord(body+0x33C)&0xffff)&&!(ReplicaWord(body+0x294)>>24)&&(mode==1||mode==2);
}
// Why this body cannot begin a grab now; null: it can. Mode 5 is no reason: a Joe grabs out of its last grab or a stagger in it on the host as well.
const char* ReplicaBeginObstacle(const ReplicaOwner& o){
    const auto body=o.actor.body;const auto mode=ReplicaWord(body+0x2CF0);
    return !(ReplicaWord(body+0x33C)&0xffff)?"replica_dead":(ReplicaWord(body+0x294)>>24)?"replica_held_in_another_pair":
        mode==1||mode==2||mode==5?nullptr:"replica_in_another_movement";
}
bool ReplicaPin(const NpcPositionActor& a,ReplicaOwner& o){
    o={};o.actor=a;o.player=npc_position_native::NativePlayer(replicaBase,ReplicaRead);
    o.playerId=ReplicaWord(o.player+0x50);o.playerLink=ReplicaWord(o.player+0x7C8);
    o.leaf=ReplicaWord(a.body+0x54);o.parent=ReplicaWord(a.body+0x58);o.link=ReplicaWord(a.body+0x7C8);
    o.profile=ReplicaWord(a.body+0x64);o.executor=ReplicaWord(a.body+0x34D8);o.wrapper=ReplicaWord(a.entry+12);
    o.steering=ReplicaWord(a.body+0x42A8);o.steeringControl=ReplicaWord(a.body+0x42AC);
    if(!o.leaf||!o.parent||!o.profile||!o.executor||!o.wrapper||!o.steering||!o.steeringControl||
       !o.playerId||!o.playerLink||ReplicaWord(o.steering+0x194)>3||!ReplicaSame(o)||!(ReplicaWord(a.body+0x33C)&0xffff))return false;
    for(unsigned i=0;i<14;++i){const auto object=i==0?a.physical:(i==1?ReplicaWord(a.entry+0x44):ReplicaWord(a.entry+0x14+(i-2)*4));
        o.shapes[i]=static_cast<uint32_t>(object);o.shapeVtables[i]=object?ReplicaWord(object+0xE0):0;
    }
    return true;
}
bool ReplicaResetGuard(const ReplicaOwner& o){
    uint8_t enabled=0;if(!ReplicaSame(o)||!ReplicaLiving(o)||!ReplicaCopy(o.actor.entry+0xA8,&enabled,1)||!enabled)return false;
    for(unsigned i=0;i<14;++i){const auto object=i==0?o.actor.physical:(i==1?ReplicaWord(o.actor.entry+0x44):ReplicaWord(o.actor.entry+0x14+(i-2)*4));
        if(object!=o.shapes[i])return false;if(!object){if(i<2)return false;continue;}
        const auto vt=ReplicaWord(object+0xE0);
        if(!ReplicaWord(object+8)||!vt||vt!=o.shapeVtables[i]||!ReplicaWord(vt+0x30)||!ReplicaWord(vt+0x40))return false;
    }
    return true;
}
bool ReplicaVelocityGuard(const ReplicaOwner& o){
    uint8_t enabled=0;
    return ReplicaSame(o)&&ReplicaLiving(o)&&ReplicaCopy(o.actor.entry+0xA8,&enabled,1)&&enabled&&
        ReplicaWord(o.actor.physical+8)!=0;
}
bool ReplicaOwnedRequest(const ReplicaRuntime& r){const auto h=r.handle;
    const auto vtable=r.requestType==9?0xEB19AC:r.requestType==4?0xEB19CC:r.requestType==5?0xEB198C:0;
    return h.request&&h.control&&h.request==h.control+12&&ReplicaWord(h.control)==replicaBase+0xEC23C0&&
        vtable&&ReplicaWord(h.control+4)>0&&ReplicaWord(h.request)==replicaBase+vtable&&ReplicaWord(h.request+0x10)==r.requestType&&
        ReplicaWord(h.request+0x14)==r.owner.actor.body+0x2CD0;
}
void ReplicaReadHeadingProbe(ReplicaRuntime& r){
    NpcReplicaHeadingProbe p;p.sampledMs=replicaNow();p.thread=GetCurrentThreadId();
    p.visits=r.row.headingProbe.visits+1;
    if(!ReplicaSame(r.owner)){r.row.headingProbe=p;return;}
    const auto body=r.owner.actor.body,steering=r.owner.steering;
    p.bindingValid=true;p.owned=r.gate&&NpcReplicaGateOwned(body,r.owner.actor.id,r.owner.actor.generation);
    // These are existing native steering fields: type9 callback2813A0 writes
    // +0/+4; ordinary type4 consumer50940 selects +8 and facing+1C.
    p.steeringValid=ReplicaCopy(steering,&p.steeringYaw,4)&&ReplicaCopy(steering+4,&p.steeringRemaining,4)&&
        ReplicaCopy(steering+8,&p.steering8,4)&&ReplicaCopy(steering+0x1C,&p.steeringFacing,4)&&
        std::isfinite(p.steeringYaw)&&std::isfinite(p.steeringRemaining)&&std::isfinite(p.steeringFacing);
    if(!p.steeringValid){p.steeringYaw=p.steeringRemaining=p.steeringFacing=0;p.steering8=0;}
    const auto request=r.handle.request;
    if(p.owned&&ReplicaOwnedRequest(r)){
        p.requestType=r.requestType;
        // Type4 absolute yaw is+28 and its+34 is a dword mode. Type9 yaw is
        // +1C and+34 is one refresh byte; adjacent padding is not interpreted.
        uint8_t refresh=0;
        p.requestValid=ReplicaCopy(request+0xC,&p.requestState,4)&&
            ReplicaCopy(request+(r.requestType==4?0x28:0x1C),&p.requestYaw,4)&&std::isfinite(p.requestYaw)&&
            (r.requestType==4?ReplicaCopy(request+0x34,&p.request34,4):ReplicaCopy(request+0x34,&refresh,1));
        if(r.requestType==9)p.request34=refresh;
        p.requestValid=p.requestValid&&ReplicaOwnedRequest(r);
    }
    if(!p.requestValid){p.requestType=p.requestState=p.request34=0;p.requestYaw=0;}
    // Action identity is dynamic, unlike the pinned steering object. Sample
    // only a stable action pointer/vtable in the verified image; never retain
    // or call it. Type byte+1A is read by the native stationary-turn consumer.
    const auto action=ReplicaWord(body+0x36C),vtable=action?ReplicaWord(action):0;
    uint8_t actionType=0;
    p.actionValid=action&&vtable>=replicaBase&&vtable<replicaBase+0x1F81000&&
        ReplicaCopy(action+0x1A,&actionType,1)&&ReplicaWord(body+0x36C)==action&&ReplicaWord(action)==vtable;
    if(p.actionValid)p.actionType=actionType;
    if(!ReplicaSame(r.owner)){
        const auto visits=p.visits;p={};p.sampledMs=replicaNow();p.thread=GetCurrentThreadId();p.visits=visits;
    }
    r.row.headingProbe=p;
}
bool ReplicaCreateCall(uintptr_t body,ReplicaHandle& h,uint32_t type){__try{
    const auto create=type==4?replicaCreateHeading:type==5?replicaCreateActivity:replicaCreate;
    if(!create)return false;create(reinterpret_cast<void*>(body+0x2CD0),&h);return true;
}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool ReplicaSubmitCall(uintptr_t request,bool& accepted){__try{accepted=replicaSubmit(reinterpret_cast<void*>(request));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool ReplicaStopCall(uintptr_t request){__try{replicaStop(reinterpret_cast<void*>(request));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool ReplicaReleaseCall(ReplicaHandle& h){__try{replicaRelease(&h);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool ReplicaResetCall(uintptr_t entry,const float* target){__try{replicaReset(reinterpret_cast<void*>(entry),target);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool ReplicaHiddenCall(uintptr_t body,bool hidden){__try{replicaHiddenSet(reinterpret_cast<void*>(body),hidden);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool ReplicaTransitionCall(ReplicaTransition fn,uintptr_t self){__try{fn(reinterpret_cast<void*>(self));return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
void ReplicaHold(ReplicaRuntime& r,const char* why){r.velocityClock.Reset();r.row.state=why;r.row.held=true;r.row.converged=r.row.headingConverged=r.row.headingRequested=false;}
void ReplicaFault(ReplicaRuntime& r,const char* why){
    if(!r.fault){++r.row.errors;++r.faultCount;r.faultAt=replicaNow();r.faultWhy=why;
        static uint32_t told=0;
        if(told<40){++told;AIMP_WARN("npc replica: id=%u %08X:%08X stops: %s (fault %u of this body, %.2f m from the host's place)",r.owner.actor.id,
            r.owner.leaf,r.owner.parent,why,r.faultCount,r.row.error);}}
    r.fault=true;r.faultForGood=r.faultForGood||std::strstr(why,"_no_retry")||std::strstr(why,"_no_native_calls");ReplicaHold(r,why);
}
// True: the drive may go on, from a placement at the host's place.
bool ReplicaFaultOver(ReplicaRuntime& r){
    const auto pause=(std::min)(FaultPauseMaxMs,FaultPauseMs<<(std::min)(r.faultCount?r.faultCount-1:0u,8u));
    if(r.faultForGood||r.handle.control||uint32_t(replicaNow()-r.faultAt)<pause)return false;
    r.fault=r.baseline=r.verifying=r.correctionPending=r.hiddenCorrection=r.action18AlignPending=r.pairedAlignPending=false;
    r.outsideSince=r.lastCorrection=0;r.velocityHistory=false;++r.row.rebaselines;
    if(r.faultCount<=8)AIMP_INFO("npc replica: id=%u goes on from the host's place, %u ms after %s",r.owner.actor.id,uint32_t(replicaNow()-r.faultAt),r.faultWhy);
    return true;
}
bool ReplicaStopOwned(ReplicaRuntime& r);
// The Character's own hidden state (3C0070 entered, 3C0220 not yet run): its
// gravity +263 clear. (+266 is no marker: it is the airborne flag beside the fall
// timer +1D0, cleared by the character update 3CC400 and by every controller
// reset 3ECCA0.) A native action exit (action 18's 256990) restores gravity.
bool ReplicaCharacterHidden(uintptr_t body){
    uint8_t gravity=1;
    return ReplicaCopy(body+0x263,&gravity,1)&&!gravity;
}
// Host-driven show/hide (npc_kind::Drive::visibility: the Alien), in the
// replica's own scheduler phase with its decisions gated. The Alien spawns
// backstage in the hidden-idle action 77 (body+2D9/+2DA set) and hides for vent
// travel; its passive replica's stopped behaviour tree would never leave or
// enter that state. Host hidden: hide the body through 38B140(true) and keep
// following by resets. Host visible: the native leave sequence the legacy
// Alien receiver also used: 38B140(false), then from action 77 the Character
// reset 3C0220 and the complete in-place idle transition 25BDD0 (readback:
// visible, not 77). Returns false while this phase must not schedule motion.
// The engine also hides an Alien body that is inside a vent by itself (the replica entered 77 with no 38B140(true) call), so a
// host that already left the vent must not unhide a replica still standing at
// the old vent point: the exit waits until the drive placed the replica at the
// host's position, and runs at most once per correction cooldown.
bool ReplicaVisibility(ReplicaRuntime& r,const ReplicaIntent& in){
    const auto drive=npc_kind::DriveOf(r.owner.actor.kind);
    if(!replicaHiddenSet||!drive.visibility)return true;
    const auto body=r.owner.actor.body;uint8_t flags[2]{},type=0;
    const auto action=ReplicaWord(body+0x36C);
    if(!ReplicaCopy(body+0x2D9,flags,2)||!action||ReplicaWord(action+4)!=body||!ReplicaCopy(action+0x1A,&type,1))return true;
    const bool hidden77=type==77&&ReplicaWord(action)==replicaBase+kHidden77Vtable;
    const bool wasHidden=r.row.hidden;
    r.row.hidden=flags[0]||flags[1]||hidden77;
    if(r.row.hidden&&!wasHidden)++r.row.nativeHides;   // hidden by the engine, not by this drive (ours set row.hidden)
    if(in.desired.hidden){
        // As the backstage actions' enters do (1FC0/2000/15A0): 38B140(true),
        // then the Character's enter-hidden 3C0070 (no gravity, no root-motion
        // addend). The host's Alien travels its vents in that state.
        if(!(flags[0]&&flags[1])){
            if(!ReplicaHiddenCall(body,true)){ReplicaFault(r,"native_hide_exception_no_retry");return false;}
            ++r.row.visibilityApplied;++r.row.hides;r.row.hidden=true;
            if(r.row.hides<=4)AIMP_INFO("npc replica: id=%u hidden with the host (38B140) action=%u",r.owner.actor.id,unsigned(type));
        }
        if(replicaEnterHidden&&!ReplicaCharacterHidden(body)){
            if(!ReplicaTransitionCall(replicaEnterHidden,body)){ReplicaFault(r,"native_enter_hidden_exception_no_retry");return false;}
            ++r.row.characterHides;
            if(r.row.characterHides<=4||r.row.characterHides%25==0)
                AIMP_INFO("npc replica: id=%u entered hidden with the host (3C0070 #%u) action=%u gravity_off=%u",
                          r.owner.actor.id,r.row.characterHides,unsigned(type),unsigned(ReplicaCharacterHidden(body)));
        }
        return true;
    }
    if(!r.row.hidden)return true;
    float root[3]{};const auto now=replicaNow();
    if(!ReplicaPoint(body+0x70,root)||npc_position::Distance(root,in.desired.root)>.75f||
       (r.lastHiddenExit&&uint32_t(now-r.lastHiddenExit)<drive.correctionCooldownMs)){
        r.row.state="hidden_exit_waiting_host_position";return true;   // the correction below places it first
    }
    if(hidden77&&(!replicaLeaveHidden||!replicaIdleTransition)){ReplicaHold(r,"hidden_idle_transition_unavailable");return false;}
    // The idle transition branches on the actor's special condition (+31C/+48);
    // wait for it to clear, as the engine's own transition owner does.
    const auto condition=ReplicaWord(body+0x31C);uint8_t special=0;
    if(hidden77&&condition&&(!ReplicaCopy(condition+0x48,&special,1)||special)){ReplicaHold(r,"hidden_exit_waiting_special_condition");return false;}
    if(!ReplicaStopOwned(r))return false;
    if(!ReplicaHiddenCall(body,false)){ReplicaFault(r,"native_show_exception_no_retry");return false;}
    if(hidden77){
        if(ReplicaWord(body+0x36C)!=action||!ReplicaTransitionCall(replicaLeaveHidden,body)||
           ReplicaWord(body+0x36C)!=action||!ReplicaTransitionCall(replicaIdleTransition,action)){
            ReplicaFault(r,"native_hidden_exit_transition_failed");return false;}
    }else{
        // Hidden by 38B140 + 3C0070 (above) in an ordinary action: the
        // Character's leave-hidden 3C0220 restores gravity and collision.
        if(replicaLeaveHidden&&ReplicaCharacterHidden(body)){
            if(!ReplicaTransitionCall(replicaLeaveHidden,body)){ReplicaFault(r,"native_leave_hidden_exception_no_retry");return false;}
            ++r.row.characterShows;
        }
    }
    const auto after=ReplicaWord(body+0x36C);uint8_t afterType=0;
    if(!ReplicaCopy(body+0x2D9,flags,2)||flags[0]||flags[1]||!after||!ReplicaCopy(after+0x1A,&afterType,1)||afterType==77){
        ReplicaFault(r,"native_hidden_exit_readback_failed");return false;}
    ++r.row.visibilityApplied;++r.row.hiddenExits;r.row.hidden=false;r.lastHiddenExit=now;
    if(r.row.hiddenExits<=4||r.row.hiddenExits%25==0)
        AIMP_INFO("npc replica: id=%u left hidden with the host (exit %u, from action %u, engine re-hides %u)",
                  r.owner.actor.id,r.row.hiddenExits,unsigned(type),r.row.nativeHides);
    return true;
}
// The body's native hidden state as the begin must see it: +2D9/+2DA, or the
// hidden-idle action 77 (a grab must never start on an invisible replica).
bool ReplicaBodyHidden(uintptr_t body){
    uint8_t flags[2]{},type=0;const auto action=ReplicaWord(body+0x36C);
    return (ReplicaCopy(body+0x2D9,flags,2)&&(flags[0]||flags[1]))||
        (action&&ReplicaCopy(action+0x1A,&type,1)&&type==77&&ReplicaWord(action)==replicaBase+kHidden77Vtable);
}
void ReplicaRestoreSpeed(ReplicaRuntime& r){
    if(r.speedOwned&&ReplicaSame(r.owner))InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(r.owner.steering+0x194),r.previousSpeed,1);
    r.speedOwned=false;
}
bool ReplicaStopOwned(ReplicaRuntime& r){
    r.velocityClock.Reset();
    r.row.headingRequested=false;
    if(!r.handle.control){r.requestType=0;ReplicaRestoreSpeed(r);return true;}
    // No destructor call through an unloaded heap or a replaced control block.
    if(!ReplicaSame(r.owner)||!ReplicaOwnedRequest(r)){++r.row.abandoned;r.handle={};r.speedOwned=false;ReplicaFault(r,"owned_handle_lifetime_lost");return false;}
    const auto request=r.handle.request;
    if(!ReplicaStopCall(request)){ReplicaFault(r,"native_stop_exception_no_retry");r.handle={};++r.row.abandoned;return false;}
    ++r.row.stops;NpcReplicaGateForgetRequest(r.owner.actor.body,request);
    if(!ReplicaReleaseCall(r.handle)){ReplicaFault(r,"native_release_exception_no_retry");r.handle={};++r.row.abandoned;return false;}
    ++r.row.releases;r.handle={};r.requestType=0;ReplicaRestoreSpeed(r);return true;
}
bool ReplicaMeasure(ReplicaRuntime& r){
    if(!ReplicaPoint(r.owner.actor.body+0x70,r.row.root)||!ReplicaPoint(r.owner.actor.physical+0x120,r.row.physics))return false;
    r.row.error=npc_position::Distance(r.row.target,r.row.root);r.row.rootPhysicsError=npc_position::Distance(r.row.root,r.row.physics);
    r.row.gravityOff=ReplicaCharacterHidden(r.owner.actor.body);
    r.row.converged=r.baseline&&!r.fault&&!r.row.held&&r.row.error<=.25f&&r.row.rootPhysicsError<=.10f;
    float yaw=0;r.row.yawReadbackValid=ReplicaCopy(r.owner.actor.body+0x174,&yaw,4)&&std::isfinite(yaw)&&std::fabs(yaw)<=6.283186f;
    r.row.bodyYaw=r.row.yawReadbackValid?yaw:0;
    r.row.headingError=r.row.yawReadbackValid&&r.row.targetYawValid?std::fabs(std::remainder(r.row.targetYaw-yaw,6.283185307f)):0;
    r.row.headingConverged=r.baseline&&!r.fault&&!r.row.held&&r.row.yawReadbackValid&&r.row.targetYawValid&&r.row.headingError<=.05f;
    return true;
}
// Timeline selection with the species' own sample-speed bound (npc_kind::Drive,
// the same bound ReplicaDeriveVelocity applies to arrivals). The buffer's
// default (4 m/s) silently dropped the feed-forward velocity of a running Alien
// (5-8 m/s): its drive fell back to 3/s feedback alone (~330 ms steady lag) and
// to stop-and-reset once 0.75 m behind.
npc_timeline::Sample ReplicaTimelineAt(const ReplicaSlot& s,uint32_t tick){
    return s.timeline.At(tick,npc_kind::DriveOf(s.runtime.owner.actor.kind).maxSampleSpeed,3.f);
}
// Caller holds replicaLock. Both locomotion and yaw select from this one
// source clock; selection never renews receipt time or advances a packet lease.
ReplicaIntent ReplicaSelected(const ReplicaSlot& s,uint32_t now){
    auto intent=s.input;
    intent.presentationClock=now;
    if(replicaPlaybackDelayMs&&!intent.close){
        intent.presentationClock=replicaTimelineClock.At(now,replicaPlaybackDelayMs);
        auto selected=ReplicaTimelineAt(s,intent.presentationClock);
        intent.timelineValid=selected.valid;intent.interpolated=selected.interpolated;
        intent.presentationTime=selected.sourceTime;
        intent.extrapolationMs=selected.extrapolationMs;
        if(selected.valid){
            // Latest action/death observations halt immediately; they are not
            // interpolated or treated as authoritative native outcome writes.
            const auto health=intent.desired.health;const auto paired=intent.desired.paired;
            intent.desired=selected.state;intent.desired.health=health;intent.desired.paired=paired;
            intent.velocityValid=selected.velocityValid;memcpy(intent.velocity,selected.velocity,12);
        }
    }
    return intent;
}
bool ReplicaTake(unsigned index,ReplicaRuntime& runtime,ReplicaIntent& intent,uint64_t& serial){
    AcquireSRWLockExclusive(&replicaLock);auto& s=replicaSlots[index];
    if(!s.allocated||s.busy){ReleaseSRWLockExclusive(&replicaLock);return false;}
    s.busy=true;runtime=s.runtime;intent=ReplicaSelected(s,replicaNow());serial=s.serial;
    ReleaseSRWLockExclusive(&replicaLock);return true;
}
void ReplicaCommit(unsigned index,uint64_t serial,const ReplicaRuntime& r,bool finished=false){
    AcquireSRWLockExclusive(&replicaLock);auto& s=replicaSlots[index];
    if(s.serial==serial&&s.busy){
        totalSubmitted+=r.row.submitted-s.runtime.row.submitted;totalCorrected+=r.row.corrected-s.runtime.row.corrected;
        totalVerified+=r.row.correctionVerified-s.runtime.row.correctionVerified;totalErrors+=r.row.errors-s.runtime.row.errors;
        s.runtime=r;s.busy=false;if(finished)s.allocated=false;
    }
    ReleaseSRWLockExclusive(&replicaLock);
}
bool ReplicaGate(ReplicaRuntime& r){
    const auto& a=r.owner.actor;
    if(!r.gate){if(!NpcReplicaGateAcquire(a)){r.row.state="acquiring_decision_gate";return false;}r.gate=true;}
    if(!NpcReplicaGateOwned(a.body,a.id,a.generation)){
        ReplicaStopOwned(r);ReplicaHold(r,"reacquiring_decision_gate");return false;
    }
    return true;
}
// The host samples once per its frame: 250 ms at 20+ fps on both ends, the
// host's measured frame and ours below that (net/frame_window.h PeerLeaseMs).
bool ReplicaFresh(const ReplicaIntent& in,uint32_t now){return in.timelineValid&&uint32_t(now-in.receivedAt)<=frame_window::PeerLeaseMs(250);}
using ReplicaYawUpdate=void(__thiscall*)(void*,float);
ReplicaYawUpdate replicaYawUpdate=nullptr;
using ReplicaYawCommit=void(__thiscall*)(void*,float);
ReplicaYawCommit replicaYawCommit=nullptr;
void* replicaYawOperandResume=nullptr;
struct ReplicaYawScope {
    unsigned index=0;uint64_t serial=0;
    ReplicaOwner owner;ReplicaHandle handle;ReplicaIntent input;
    uintptr_t action=0;uint8_t actionSerial=0,actionType=0;
    uint32_t requestType=0,steeringMode=0,commitVisits=0,committed=0,commitHolds=0;
    bool visited=false,replaced=false,selected=false,rotationEnabled=false;
    float target=0,delta=0;
    const char* state="native_rotation_branch_skipped";
};
thread_local ReplicaYawScope* replicaYawScope=nullptr;
bool ReplicaYawAction(const ReplicaYawScope& scope){
    const auto action=scope.action,body=scope.owner.actor.body;
    uint8_t identity[2]{};
    return action&&ReplicaWord(body+0x36C)==action&&ReplicaWord(action+4)==body&&
        ReplicaCopy(action+0x19,identity,2)&&identity[0]==scope.actionSerial&&identity[1]==scope.actionType&&
        NpcReplicaOrdinaryYawAction(replicaBase,scope.actionType,ReplicaWord(action));
}
bool ReplicaYawOwner(const ReplicaRuntime& r){
    return r.gate&&r.baseline&&!r.fault&&!r.correctionPending&&!r.verifying&&(r.requestType==4||r.requestType==9)&&
        ReplicaVelocityGuard(r.owner)&&ReplicaOwnedRequest(r)&&ReplicaWord(r.handle.request+0xC)==2&&
        NpcReplicaGateOwned(r.owner.actor.body,r.owner.actor.id,r.owner.actor.generation);
}
bool ReplicaYawStart(unsigned index,ReplicaYawScope& scope){
    ReplicaRuntime r;ReplicaIntent in;uint64_t serial=0;
    AcquireSRWLockShared(&replicaLock);const auto& slot=replicaSlots[index];
    const bool candidate=slot.allocated&&!slot.busy&&!slot.input.close;
    if(candidate){r=slot.runtime;in=ReplicaSelected(slot,replicaNow());serial=slot.serial;}
    ReleaseSRWLockShared(&replicaLock);
    if(!candidate||NpcPairedNativeOwned(r.owner.actor)||!ReplicaYawOwner(r))return false;
    scope.index=index;scope.serial=serial;scope.owner=r.owner;scope.handle=r.handle;scope.input=in;
    scope.requestType=r.requestType;scope.steeringMode=ReplicaWord(r.owner.steering+8);
    uint8_t rotation=0;scope.rotationEnabled=ReplicaCopy(r.owner.actor.body+0x261,&rotation,1)&&rotation!=0;
    scope.action=ReplicaWord(r.owner.actor.body+0x36C);uint8_t identity[2]{};
    if(!scope.action||!ReplicaCopy(scope.action+0x19,identity,2))return false;
    scope.actionSerial=identity[0];scope.actionType=identity[1];return ReplicaYawAction(scope);
}
bool ReplicaYawCurrent(const ReplicaYawScope& scope){
    // The CATHODE fence protects revocation/paired native execution. Do not
    // hold replicaLock across gate/pair checks or the original engine call.
    ReplicaRuntime r;bool current=false;
    AcquireSRWLockShared(&replicaLock);const auto& slot=replicaSlots[scope.index];
    current=slot.allocated&&!slot.busy&&!slot.input.close&&slot.serial==scope.serial&&
        slot.input.desired.epoch==scope.input.desired.epoch&&
        slot.input.desired.incarnation==scope.input.desired.incarnation&&
        slot.input.desired.health&&!slot.input.desired.paired&&
        slot.runtime.requestType==scope.requestType&&slot.runtime.handle.request==scope.handle.request&&slot.runtime.handle.control==scope.handle.control;
    if(current)r=slot.runtime;ReleaseSRWLockShared(&replicaLock);
    return current&&!NpcPairedNativeOwned(scope.owner.actor)&&ReplicaYawOwner(r)&&ReplicaYawAction(scope);
}
void __stdcall ReplicaYawOperand(uintptr_t body,float* delta){
    auto* scope=replicaYawScope;
    if(!scope||scope->owner.actor.body!=body){AlienReplicaNativeYawOperand(body,delta);return;}
    scope->visited=true;
    if(!ReplicaYawCurrent(*scope)){scope->state="yaw_owner_changed";return;}
    float yaw=0;
    if(!ReplicaCopy(body+0x174,&yaw,4)||!std::isfinite(yaw)||std::fabs(yaw)>6.283186f){scope->state="native_yaw_invalid";return;}
    const auto& in=scope->input;
    scope->selected=ReplicaFresh(in,replicaNow())&&in.desired.health&&!in.desired.paired&&in.desired.yawValid&&
        std::isfinite(in.desired.yaw);
    scope->target=scope->selected?in.desired.yaw:yaw;
    scope->delta=scope->selected?std::remainder(scope->target-yaw,6.283185307f):0;
    // Native3C67B0's stack-local angular delta, NOT body+760/body+174 or
    // action memory. The retail ADDSS, wrap, rate clamp, yaw store, transform
    // and collision branches below this operand execute without modification.
    scope->replaced=ReplicaPut(reinterpret_cast<uintptr_t>(delta),scope->delta);
    scope->state=!scope->replaced?"yaw_operand_unavailable":scope->selected?"native_yaw_operand_applied":"stale_yaw_neutral";
}
bool ReplicaYawCommitArgument(uintptr_t root,uintptr_t caller,float& yaw){
    auto* scope=replicaYawScope;
    if(!scope||root!=scope->owner.actor.body+0x70)return AlienReplicaNativeYawCommit(root,caller,yaw);
    if(caller!=replicaBase+0x3C6E49&&caller!=replicaBase+0x3C6FFC)return false;
    ++scope->commitVisits;
    // Steering modes2/7 call14C0 after the angular operand, copying their
    // smoothed facing back over body+174. Keep this original native setter,
    // changing only its value for the same successfully owned invocation.
    // No operand visit means the native261 predicate declined rotation.
    if(!scope->visited||!scope->replaced||!ReplicaYawCurrent(*scope))return false;
    if(!ReplicaFresh(scope->input,replicaNow())){
        float current=0;
        if(!ReplicaCopy(scope->owner.actor.body+0x174,&current,4)||!std::isfinite(current)||std::fabs(current)>6.283186f)return false;
        scope->selected=false;scope->target=current;scope->state="stale_yaw_commit_neutral";
    }
    yaw=scope->target;++scope->committed;scope->commitHolds+=!scope->selected;
    return true;
}
void __fastcall ReplicaYawCommitHook(void* root,void*,float yaw){
    ReplicaYawCommitArgument(reinterpret_cast<uintptr_t>(root),reinterpret_cast<uintptr_t>(_ReturnAddress()),yaw);
    replicaYawCommit(root,yaw); // Original RET4 normalization/store, exactly once.
}
__declspec(naked) void ReplicaYawOperandGate(){
    __asm pushfd
    __asm pushad
    __asm mov ebx,esp
    __asm sub esp,528
    __asm and esp,0fffffff0h
    __asm fxsave [esp]
    // Saved stack is originalESP-36. Native local delta is originalESP+1C.
    __asm lea eax,[ebx+40h]
    __asm push eax
    __asm push esi
    __asm call ReplicaYawOperand
    __asm fxrstor [esp]
    __asm mov esp,ebx
    __asm popad
    __asm popfd
    __asm jmp dword ptr [replicaYawOperandResume]
}
void ReplicaYawReadback(const ReplicaYawScope& scope){
    const bool current=ReplicaYawCurrent(scope);float yaw=0;
    const bool read=current&&ReplicaCopy(scope.owner.actor.body+0x174,&yaw,4)&&std::isfinite(yaw)&&std::fabs(yaw)<=6.283186f;
    const auto error=read&&scope.selected?std::fabs(std::remainder(scope.target-yaw,6.283185307f)):0.f;
    AcquireSRWLockExclusive(&replicaLock);auto& slot=replicaSlots[scope.index];
    if(slot.allocated&&slot.serial==scope.serial){auto& out=slot.movingHeading;
        ++out.passes;out.operandVisits+=scope.visited;out.applied+=scope.replaced&&scope.selected;
        out.holds+=scope.replaced&&!scope.selected;out.sampledMs=replicaNow();
        out.commitVisits+=scope.commitVisits;out.committed+=scope.committed;out.commitHolds+=scope.commitHolds;
        out.sourceTimeMs=scope.input.presentationTime?scope.input.presentationTime:scope.input.desired.sampleTimeMs;
        out.sequence=scope.input.desired.sequence;out.actionType=scope.actionType;out.requestType=scope.requestType;
        out.steeringMode=scope.steeringMode;out.rotationEnabled=scope.rotationEnabled;
        out.selectedValid=scope.selected;out.targetYaw=scope.selected?scope.target:0;out.delta=scope.replaced?scope.delta:0;
        out.readbackValid=read;out.bodyYaw=read?yaw:0;out.error=error;
        out.converged=read&&scope.selected&&scope.replaced&&error<=.05f;out.verified+=out.converged;
        out.state=!current?"yaw_owner_changed":out.converged?"native_yaw_verified":scope.state;
    }
    ReleaseSRWLockExclusive(&replicaLock);
}
void __fastcall ReplicaYawUpdateHook(void* self,void*,float dt){
    // Nested non-owned updates suspend, rather than inherit, the outer scope.
    auto* previous=replicaYawScope;replicaYawScope=nullptr;
    const auto body=reinterpret_cast<uintptr_t>(self);unsigned index=18;
    const auto alienToken=AlienReplicaNativeYawBegin(std::isfinite(dt)&&dt>0&&dt<=.1f?body:0);
    if(replicaYawInstalled&&std::isfinite(dt)&&dt>0&&dt<=.1f){
        AcquireSRWLockShared(&replicaLock);
        for(unsigned i=0;i<18;++i)if(replicaSlots[i].allocated&&!replicaSlots[i].input.close&&replicaSlots[i].runtime.owner.actor.body==body){index=i;break;}
        ReleaseSRWLockShared(&replicaLock);
    }
    if(index<18){
        ReplicaExecution execution;ReplicaYawScope scope;
        if(execution.section&&ReplicaYawStart(index,scope)&&scope.owner.actor.body==body)replicaYawScope=&scope;
        replicaYawUpdate(self,dt);
        if(replicaYawScope==&scope)ReplicaYawReadback(scope);
        AlienReplicaNativeYawEnd(alienToken);replicaYawScope=previous;return;
    }
    replicaYawUpdate(self,dt);AlienReplicaNativeYawEnd(alienToken);replicaYawScope=previous;
}
void ReplicaDeriveVelocity(ReplicaIntent& next,const ReplicaIntent& previous,uint32_t kind){
    next.velocityValid=false;memset(next.velocity,0,sizeof(next.velocity));
    if(!(next.desired.epoch==previous.desired.epoch)||next.desired.incarnation!=previous.desired.incarnation)return;
    const auto delta=uint32_t(next.desired.sampleTimeMs-previous.desired.sampleTimeMs);
    if(!delta){
        if(npc_position::Distance(next.desired.root,previous.desired.root)<.001f){next.velocityValid=previous.velocityValid;memcpy(next.velocity,previous.velocity,12);}return;
    }
    // Source time, never arrival spacing. A long gap or a position discontinuity
    // is not a measured velocity and must not become feed-forward motion. The
    // bound is per species (npc_kind::Drive): a sprinting Alien is not a jump.
    if(delta<40||delta>250)return;
    for(unsigned axis=0;axis<3;++axis)next.velocity[axis]=(next.desired.root[axis]-previous.desired.root[axis])*(1000.0f/float(delta));
    const float horizontal=std::hypot(next.velocity[0],next.velocity[2]);
    if(!npc_position::ValidVector(next.velocity)||horizontal>npc_kind::DriveOf(kind).maxSampleSpeed||std::fabs(next.velocity[1])>3.0f){memset(next.velocity,0,12);return;}
    next.velocityValid=true;
}
void ReplicaTarget(ReplicaRuntime& r,const ReplicaIntent& in,uint32_t now){
    memcpy(r.row.target,in.desired.root,12);r.row.velocityValid=in.velocityValid;memcpy(r.row.sourceVelocity,in.velocity,12);
    // Bounded between-packet prediction. This does not estimate network transit
    // time and is not a claim of a synchronized host/client clock mapping.
    r.row.presentationTimeMs=in.presentationTime;r.row.interpolated=in.interpolated;r.row.extrapolationMs=in.extrapolationMs;
    r.row.targetYaw=in.desired.yaw;r.row.targetYawValid=in.desired.yawValid;
    r.row.predictionMs=!replicaPlaybackDelayMs&&in.velocityValid?(std::min)(uint32_t(now-in.receivedAt),100u):0;
    r.row.target[0]+=in.velocity[0]*(r.row.predictionMs*.001f);
    r.row.target[2]+=in.velocity[2]*(r.row.predictionMs*.001f);
}
void ReplicaDesiredHorizontal(const ReplicaRuntime& r,const ReplicaIntent& in,float& x,float& z){
    x=(in.velocityValid?in.velocity[0]:0.0f)+3.0f*(r.row.target[0]-r.row.root[0]);
    z=(in.velocityValid?in.velocity[2]:0.0f)+3.0f*(r.row.target[2]-r.row.root[2]);
    const float speed=std::hypot(x,z);
    // Metres per source-clock second: both measured feed-forward and the 3/s
    // feedback above use the source timeline. Convert only after this envelope;
    // the native simulation-second limit is a separate boundary below. The cap
    // is the species' (npc_kind::Drive): 3 m/s for walkers, 12 for the Alien.
    const float cap=npc_kind::DriveOf(r.owner.actor.kind).maxSpeed;
    if(speed>cap){x*=cap/speed;z*=cap/speed;}
}
// The distance of a walk request (npc_walk_ahead.h): more than this Alien needs to come to rest, or the engine stops it in the frame after its start.
float ReplicaWalkAhead(const ReplicaRuntime& r){
    float table[npc_walk_ahead::kRows]{};const auto kind=r.owner.actor.kind;
    if(!ReplicaCopy(r.owner.steering+npc_walk_ahead::kTable,table,sizeof(table)))return npc_walk_ahead::kBefore;
    const bool on=kind==npc_kind::Alien&&npc_walk_ahead::walkOn.load(std::memory_order_relaxed);const float ahead=npc_walk_ahead::Distance(table,on);
    static uint32_t told=0;const uint32_t bit=1u<<(kind&31);     // once for each kind
    if(!(told&bit)){told|=bit;AIMP_INFO("npc replica: a followed %s (%u) is asked to walk %.2f m ahead; it comes to rest within %.2f, %.2f, %.2f, %.2f m",
        npc_kind::Name(kind),r.owner.actor.id,ahead,table[0],table[1],table[2],table[3]);}
    return ahead;
}
// Largest correction the replica may bridge now: the initial placement or,
// once following, the species' envelope (the Alien relocates without bound).
float ReplicaCorrectionLimit(const ReplicaRuntime& r){
    const auto drive=npc_kind::DriveOf(r.owner.actor.kind);
    return r.baseline?drive.followCorrection:(std::max)(InitialBaselineMetres,drive.followCorrection);
}
float ReplicaVerticalLimit(const ReplicaRuntime& r){
    const auto drive=npc_kind::DriveOf(r.owner.actor.kind);
    return r.baseline?drive.verticalCorrection:(std::max)(InitialBaselineMetres,drive.verticalCorrection);
}
void ReplicaApplied(ReplicaRuntime& r,uint32_t sequence){
    r.row.applied=true;if(!r.haveAppliedSequence||sequence!=r.lastAppliedSequence){++r.row.appliedSamples;r.lastAppliedSequence=sequence;r.haveAppliedSequence=true;}
}
void ReplicaStationaryHeading(ReplicaRuntime& r){
    // Authored ActionIdleTimeFacingTarget producer308CC0 uses factory282450,
    // request+28 radians,+30=1 (absolute heading),+2C angular tolerance, then
    // submit283CE0 and active+18=1. Dispatcher286F20 and target279A50 consume
    // these fields normally; no actor yaw/action/animation memory is written.
    if(r.handle.control&&r.requestType!=4&&!ReplicaStopOwned(r))return;
    if(!r.row.targetYawValid||!r.row.yawReadbackValid){
        if(!ReplicaStopOwned(r))return;r.row.state="following_idle_no_heading";return;
    }
    if(!replicaCreateHeading){
        if(!ReplicaStopOwned(r))return;r.row.headingConverged=false;r.row.state="heading_unavailable";return;
    }
    if(r.handle.control){
        if(!ReplicaOwnedRequest(r)){ReplicaFault(r,"heading_handle_lifetime_lost");ReplicaStopOwned(r);return;}
        const auto state=ReplicaWord(r.handle.request+0xC);
        if(state!=1&&state!=2){if(!ReplicaStopOwned(r))return;}
    }
    if(!r.handle.control){
        if(r.row.headingConverged){r.row.state="following_idle_heading_verified";return;}
        r.requestType=4;
        if(!ReplicaCreateCall(r.owner.actor.body,r.handle,4)||!ReplicaOwnedRequest(r)){
            ReplicaFault(r,"heading_factory_failed");ReplicaStopOwned(r);return;
        }
        // This is a requested acceptance tolerance, not a recovered constant.
        // Native authored producers supply their own threshold in this field.
        const float tolerance=.05f;const uint32_t absolute=1;
        if(!ReplicaPut(r.handle.request+0x28,r.row.targetYaw)||!ReplicaPut(r.handle.request+0x2C,tolerance)||!ReplicaPut(r.handle.request+0x30,absolute)){
            ReplicaFault(r,"owned_heading_write_failed");ReplicaStopOwned(r);return;
        }
        bool accepted=false,ok=false;const auto& a=r.owner.actor;
        {NpcReplicaGatePermit permit(a.body,a.id,a.generation,r.handle.request);ok=ReplicaSubmitCall(r.handle.request,accepted);}
        if(!ok||!accepted){ReplicaFault(r,"native_heading_submission_refused");ReplicaStopOwned(r);return;}
        ++r.row.submitted;++r.row.headingSubmitted;const uint8_t active=1;
        if(!ReplicaPut(r.handle.request+0x18,active)){ReplicaFault(r,"heading_activation_write_failed");ReplicaStopOwned(r);return;}
    }else if(!ReplicaPut(r.handle.request+0x28,r.row.targetYaw)){
        ReplicaFault(r,"heading_refresh_failed");ReplicaStopOwned(r);return;
    }
    r.row.headingRequested=true;r.row.state="following_native_stationary_heading";
}
// npc_kind::Drive::alignPairedBegin (the Alien). Returns true while this phase
// holds for the alignment: one reset onto the host's latest (paired) sample is
// queued for the physics phase (outside the correction cooldown; the begin
// waits for it, NpcReplicaNativeBeginPairedReady), or its readback is pending.
constexpr float PairedAlignMetres=.5f;
// Hidden follow (ReplicaSchedule): reset a Character-hidden replica whenever it
// is this far from the host's presented point; its verification needs 50 ms.
constexpr float HiddenFollowMetres=.15f;
// A replayed host action 18 (npc_native_action.cpp): the manager request the
// authored producer 286010 submits before its 2579F0 (factory 282410, selector
// +1C = 18, +22/+18 = 1), so the interruptible 18 is not returned to idle by
// the replica's own movement manager. Held until the replayed 18 retires.
bool ReplicaActivityRequest(ReplicaRuntime& r){
    if(!replicaCreateActivity)return true;   // without the factory the 18 still plays, unprotected
    if(r.handle.control&&!ReplicaStopOwned(r))return false;
    r.requestType=5;const auto& a=r.owner.actor;
    if(!ReplicaCreateCall(a.body,r.handle,5)||!ReplicaOwnedRequest(r)){ReplicaFault(r,"activity_request_factory_failed");ReplicaStopOwned(r);return false;}
    const uint32_t selector=18;const uint8_t active=1,interrupt=0;
    if(!ReplicaPut(r.handle.request+0x1C,selector)||!ReplicaPut(r.handle.request+0x21,interrupt)||!ReplicaPut(r.handle.request+0x22,active)||
       !ReplicaPut(r.handle.request+0x18,active)){ReplicaFault(r,"activity_request_description_failed");ReplicaStopOwned(r);return false;}
    bool accepted=false,ok=false;
    {NpcReplicaGatePermit permit(a.body,a.id,a.generation,r.handle.request);ok=ReplicaSubmitCall(r.handle.request,accepted);}
    if(!ok||!accepted){ReplicaStopOwned(r);return false;}
    ++r.row.submitted;return true;
}
bool ReplicaAlignPaired(ReplicaRuntime& r,const ReplicaIntent& in){
    const auto& a=r.owner.actor;
    if(r.pairedAligned||NpcPairedNativeOwned(a))return false;
    if(r.pairedAlignPending){ReplicaHold(r,"aligning_paired_begin");return true;}
    if(!ReplicaMeasure(r)){ReplicaFault(r,"position_read_failed");return true;}
    // The other species walk into their grabs: only one that is not there at all is placed first.
    if(!npc_kind::DriveOf(a.kind).alignPairedBegin&&npc_position::Distance(r.row.root,in.desired.root)<=PairedPlaceMetres)return false;
    if(npc_position::Distance(r.row.root,in.desired.root)<=PairedAlignMetres){r.pairedAligned=true;++r.row.pairedInPlace;return false;}
    r.correctionPending=r.pairedAlignPending=true;r.hiddenCorrection=r.action18AlignPending=false;ReplicaHold(r,"aligning_paired_begin");return true;
}
// The replayed 18 (npc_native_action.cpp) is cancelled and goes over into the action's own idle. True: it has left +36C.
bool ReplicaRetireAction18(ReplicaRuntime& r){
    const auto& a=r.owner.actor;
    if(r.requestType==5)ReplicaStopOwned(r);   // the manager request goes first, as before a 77 exit
    const auto action=ReplicaWord(a.body+0x36C);bool moved=false;
    const auto condition=ReplicaWord(a.body+0x31C);uint8_t special=0;
    const bool waiting=condition&&(!ReplicaCopy(condition+0x48,&special,1)||special);
    if(!waiting&&NpcNativeActionCancel(a)&&replicaIdleTransition&&ReplicaWord(a.body+0x36C)==action)
        moved=ReplicaTransitionCall(replicaIdleTransition,action)&&ReplicaWord(a.body+0x36C)!=action;
    NpcNativeActionRetired(a,moved);return moved||!NpcNativeActionOwns(a);   // (gone in place: the destructor has run)
}
// A closing replica still plays the host's 18. Nobody else ends it: the body is passive, so no decision of its own replaces it, and its
// records (alien_activity_descriptor.cpp) wait for the action's destructor. A level change right after the Alien had come out of its vent
// waited for that for good. Bounded: 30 refusals (NpcNativeActionRetired), then only the records go.
bool ReplicaKeepsAction18(const ReplicaRuntime& r,const ReplicaIntent& in){
    return (!in.retainGate||NpcNativeActionWindingDown())&&(ReplicaWord(r.owner.actor.body+0x33C)&0xffff)&&NpcNativeActionOwns(r.owner.actor);
}
void ReplicaSchedule(ReplicaRuntime& r,const ReplicaIntent& in){
    const auto& a=r.owner.actor;const auto now=replicaNow();
    r.row.headingRequested=false;r.row.headingConverged=false;
    if(!ReplicaSame(r.owner)){if(r.handle.control)++r.row.abandoned;r.handle={};r.requestType=0;r.speedOwned=false;ReplicaFault(r,"actor_lifetime_changed_no_native_calls");return;}
    if(in.close){
        if(!ReplicaStopOwned(r))return;
        // Pair cleanup follows this movement commit and can span several
        // native phases. Keep autonomous decisions fenced until both exact
        // participants have left the native grab/break lifetime, including
        // HP0 while the original death callbacks are still releasing it.
        if(NpcPairedNativeOwned(a)){
            r.correctionPending=false;r.row.active=true;
            ReplicaHold(r,"closing_native_pair_cleanup");return;
        }
        if(ReplicaKeepsAction18(r,in)&&!ReplicaRetireAction18(r)){
            r.correctionPending=false;r.row.active=true;ReplicaHold(r,"closing_native_action18");return;}
        if(!in.retainGate){NpcReplicaGateRemove(a.path);r.gate=false;}
        r.row.active=false;r.row.state=in.retainGate?"retired_waiting_native_despawn":"released";return;
    }
    if(r.fault){ReplicaStopOwned(r);if(!ReplicaFaultOver(r))return;}
    if(!ReplicaFresh(in,now)||!in.desired.health){
        ReplicaStopOwned(r);ReplicaHold(r,ReplicaFresh(in,now)?"authoritative_death_hold":"stale_input_hold");return;
    }
    if(!in.desired.paired)r.pairedAligned=r.pairedAlignPending=false;
    // A replicated hiding kill (player_hiding_kill_native.cpp) owns the replica's
    // motion and animation from its queued begin until its native retirement.
    if(PlayerHidingKillNativeOwns(a)){ReplicaStopOwned(r);r.correctionPending=false;ReplicaHold(r,"hiding_kill_owns_motion");return;}
    // A host vent entry/exit (npc_native_action.cpp NAC1) replays natively at its
    // presented time: steering, corrections and the show/hide transitions stand
    // aside until the replica's own 18 retires (256BE0 shows the body itself).
    if(!in.desired.paired){
        const auto phase=NpcNativeActionSchedulePhase(a,in.presentationClock);
        if(phase==NpcNativeActionPhase::Retire){
            const bool moved=ReplicaRetireAction18(r);
            r.correctionPending=false;ReplicaHold(r,moved?"native_action18_retired":"native_action18_retiring");return;}
        if(phase==NpcNativeActionPhase::Owns){
            if(r.requestType!=5||!ReplicaOwnedRequest(r))ReplicaStopOwned(r);
            r.correctionPending=false;ReplicaHold(r,"native_action18_owns_motion");return;}
        // A vent exit: the hidden replica is reset onto the host's begin root
        // first (once per begin root), so the replayed drop starts where the
        // host's did, not where the last hidden-follow reset left it.
        float begin[3]{};
        if(phase==NpcNativeActionPhase::Start&&r.baseline&&!r.verifying&&npc_kind::DriveOf(a.kind).visibility&&r.row.hidden&&
           ReplicaCharacterHidden(a.body)&&NpcNativeActionPendingRoot(a,begin)&&!(r.action18Aligned&&!memcmp(begin,r.action18Target,12))&&
           ReplicaMeasure(r)&&npc_position::Distance(r.row.root,begin)>HiddenFollowMetres){
            if(!ReplicaStopOwned(r))return;
            memcpy(r.action18Target,begin,12);r.action18Aligned=true;
            r.action18AlignPending=r.correctionPending=r.hiddenCorrection=true;++r.row.action18Aligns;
            ReplicaHold(r,"aligning_native_action18");return;
        }
        if(phase==NpcNativeActionPhase::Start&&r.baseline&&!r.verifying&&ReplicaStopOwned(r)&&ReplicaGate(r)){
            if(ReplicaActivityRequest(r)&&NpcNativeActionStart(a)){r.correctionPending=false;ReplicaHold(r,"native_action18_owns_motion");return;}
            if(r.fault)return;
            ReplicaStopOwned(r);   // refused: the ordinary follow below
        }
    }
    if(in.desired.paired&&r.baseline&&!r.verifying){
        // Native paired begin needs an established physical baseline and the
        // old steering request fully retired. A not-yet-executed correction is
        // obsolete; an already executed reset must finish its readback first.
        ReplicaStopOwned(r);
        if(ReplicaAlignPaired(r,in))return;
        r.correctionPending=false;
        // An aligned replica that is still hidden (a grab straight out of a
        // vent) is shown at the host's point before the begin.
        if(npc_kind::DriveOf(a.kind).alignPairedBegin&&!NpcPairedNativeOwned(a)&&(!ReplicaGate(r)||!ReplicaVisibility(r,in)))return;
        ReplicaHold(r,"paired_action_owns_motion");return;
    }
    if(!ReplicaGate(r))return;
    if(!ReplicaVisibility(r,in))return;
    if(!ReplicaLiving(r.owner)){ReplicaStopOwned(r);ReplicaHold(r,"waiting_native_action_quiescence");return;}
    if(r.verifying){ReplicaMeasure(r);return;}
    if(r.row.incarnation&&r.row.incarnation!=in.desired.incarnation){ReplicaStopOwned(r);r.baseline=false;}
    r.row.held=false;r.row.sequence=in.desired.sequence;r.row.incarnation=in.desired.incarnation;
    ReplicaTarget(r,in,now);if(!ReplicaMeasure(r)){ReplicaFault(r,"position_read_failed");ReplicaStopOwned(r);return;}
    if(r.row.rootPhysicsError>.5f){ReplicaFault(r,"root_physics_diverged");ReplicaStopOwned(r);return;}
    const float vertical=std::fabs(r.row.target[1]-r.row.root[1]);
    const auto drive=npc_kind::DriveOf(a.kind);
    if(r.row.error>ReplicaCorrectionLimit(r)||vertical>ReplicaVerticalLimit(r)){
        if(!r.outsideSince)r.outsideSince=now?now:1;
        else if(uint32_t(now-r.outsideSince)>=OutsideRebaselineMs){r.outsideSince=r.lastCorrection=0;r.baseline=false;++r.row.rebaselines;}   // at once
        ReplicaStopOwned(r);ReplicaHold(r,"baseline_outside_correction_envelope");return;}
    r.outsideSince=0;
    // A Character-hidden replica (no gravity, not drawn) follows the host's
    // backstage travel by resets alone, closely and without the cooldown: it
    // stays where it was put, and its vent action 18 or exit starts from there.
    const bool hiddenFollow=drive.visibility&&r.baseline&&r.row.hidden&&ReplicaCharacterHidden(a.body);
    if(r.row.error<=.35f&&uint32_t(now-r.lastCorrection)>npc_replica_rest::kStaysMs)r.landings.Stays();
    if(r.baseline&&!hiddenFollow&&!drive.landingTolerant&&!r.verifying&&!r.correctionPending&&r.row.error>.75f&&r.landings.Rests(r.row.target,r.row.error)){
        ReplicaStationaryHeading(r);if(!r.fault){ReplicaApplied(r,in.desired.sequence);r.row.state="stands_beside_the_host_s_place";}return;}
    if(!r.baseline||r.row.error>(hiddenFollow?HiddenFollowMetres:.75f)){
        if(!ReplicaStopOwned(r))return;
        if(!r.verifying&&(hiddenFollow||!r.lastCorrection||uint32_t(now-r.lastCorrection)>=drive.correctionCooldownMs)){
            r.correctionPending=true;r.hiddenCorrection=hiddenFollow;r.action18AlignPending=false;}
        r.row.state=r.verifying?"verifying_native_baseline":hiddenFollow?"following_hidden_by_reset":"awaiting_controller_baseline";
        if(hiddenFollow)ReplicaApplied(r,in.desired.sequence);
        return;
    }
    if(r.verifying||r.correctionPending){ReplicaStopOwned(r);return;}
    // A hidden host body (the Alien in its vents) travels on authored backstage
    // actions, not on the navmesh: the hidden replica follows by resets alone and
    // never submits ground steering into its hidden-idle action.
    if(in.desired.hidden&&drive.visibility){if(!ReplicaStopOwned(r))return;ReplicaApplied(r,in.desired.sequence);r.row.state="following_hidden_by_reset";return;}
    const float dx=r.row.target[0]-r.row.root[0],dz=r.row.target[2]-r.row.root[2];const float horizontal=std::sqrt(dx*dx+dz*dz);
    const bool hostMoving=in.velocityValid&&std::hypot(in.velocity[0],in.velocity[2])>.05f;
    // Reaching one moving sample is not an authoritative stop. Retaining the
    // same request avoids stop/deceleration/restart at every packet boundary.
    if(horizontal<=.10f&&!hostMoving){ReplicaStationaryHeading(r);if(!r.fault)ReplicaApplied(r,in.desired.sequence);return;}
    // A single lease switches from native turn to movement only after the old
    // request's exact native cancel/release. It never owns both concurrently.
    if(r.handle.control&&r.requestType!=9&&!ReplicaStopOwned(r))return;
    if(ReplicaWord(r.owner.steering+0x190)!=0||(r.speedOwned&&ReplicaWord(r.owner.steering+0x194)!=1)){
        ReplicaStopOwned(r);ReplicaFault(r,"steering_ownership_changed");return;
    }
    float desiredX=0,desiredZ=0;ReplicaDesiredHorizontal(r,in,desiredX,desiredZ);
    const float yaw=std::atan2(desiredX,desiredZ);
    if(!r.handle.control){
        // ReplicaLiving admits idle/decelerating modes 1/2; the gate already
        // proves no competing movement request. Type9's native predicate
        // AA70F0 returns true. Let the real manager accept/refuse this request
        // instead of waiting for animation mode1 as the old diagnostic did.
        r.requestType=9;
        if(!ReplicaCreateCall(a.body,r.handle,9)||!ReplicaOwnedRequest(r)){ReplicaFault(r,"movement_factory_failed");ReplicaStopOwned(r);return;}
        r.previousSpeed=ReplicaWord(r.owner.steering+0x194);
        if(r.previousSpeed>3||InterlockedCompareExchange(reinterpret_cast<volatile LONG*>(r.owner.steering+0x194),1,r.previousSpeed)!=LONG(r.previousSpeed)){
            ReplicaFault(r,"speed_acquisition_failed");ReplicaStopOwned(r);return;
        }
        r.speedOwned=true;
        const float one=1.0f,distance=ReplicaWalkAhead(r);const uint8_t refresh=1;
        if(!ReplicaPut(r.handle.request+0x1C,yaw)||!ReplicaPut(r.handle.request+0x20,one)||!ReplicaPut(r.handle.request+0x24,distance)||!ReplicaPut(r.handle.request+0x34,refresh)){
            ReplicaFault(r,"owned_request_write_failed");ReplicaStopOwned(r);return;
        }
        bool accepted=false,ok=false;
        {NpcReplicaGatePermit permit(a.body,a.id,a.generation,r.handle.request);ok=ReplicaSubmitCall(r.handle.request,accepted);}
        if(!ok||!accepted){ReplicaFault(r,"native_movement_submission_refused");ReplicaStopOwned(r);return;}
        ++r.row.submitted;if(!ReplicaPut(r.handle.request+0x18,refresh)){ReplicaFault(r,"request_activation_write_failed");ReplicaStopOwned(r);return;}
    }else{
        const auto state=ReplicaWord(r.handle.request+0xC);
        if(!ReplicaOwnedRequest(r)||(state!=1&&state!=2)){ReplicaStopOwned(r);r.row.state="native_movement_finished";return;}
        const uint8_t refresh=1;if(!ReplicaPut(r.handle.request+0x1C,yaw)||!ReplicaPut(r.handle.request+0x34,refresh)){ReplicaFault(r,"steering_refresh_failed");ReplicaStopOwned(r);return;}
    }
    ReplicaApplied(r,in.desired.sequence);r.row.state="following_native_movement";
}
void ReplicaPhysics(ReplicaRuntime& r,const ReplicaIntent& in){
    const auto& a=r.owner.actor;const auto now=replicaNow();
    if(!ReplicaSame(r.owner)){if(r.handle.control)++r.row.abandoned;r.handle={};r.speedOwned=false;r.row.active=false;ReplicaFault(r,"actor_lifetime_changed_no_native_calls");return;}
    // A released/expired command must not freeze diagnostic readback. Continue
    // observing coast, collision and falling while all mutation guards hold.
    if(!ReplicaMeasure(r)){if(!r.fault)ReplicaFault(r,"physics_read_failed");return;}
    if(in.close&&!r.handle.control){
        if(NpcPairedNativeOwned(a)){
            r.correctionPending=false;r.row.active=true;
            ReplicaHold(r,"closing_native_pair_cleanup");return;
        }
        if(ReplicaKeepsAction18(r,in)){r.correctionPending=false;r.row.active=true;ReplicaHold(r,"closing_native_action18");return;}   // the scheduler's to end
        // No native request remains. Releasing the software gate/slot needs no
        // request-list callback once exact native pair ownership also ended.
        if(!in.retainGate){NpcReplicaGateRemove(a.path);r.gate=false;}
        r.row.active=false;r.row.state=in.retainGate?"retired_waiting_native_despawn":"released";return;
    }
    // Receipt may occur after scheduler queued correctionPending, or while a
    // reset awaits readback. Latest host outcome guards apply in this phase as
    // well; neither placement nor verification may run from the older sample.
    // The one exception is the paired alignment reset (ReplicaAlignPaired),
    // whose target is exactly the latest paired sample.
    if(PlayerHidingKillNativeOwns(a)){r.correctionPending=false;ReplicaHold(r,"hiding_kill_owns_motion");return;}
    if(NpcNativeActionOwns(a)){r.correctionPending=false;ReplicaHold(r,"native_action18_owns_motion");return;}
    const bool aligning=r.pairedAlignPending&&r.correctionPending&&in.desired.paired&&in.desired.health;
    if(!aligning&&(!in.desired.health||(in.desired.paired&&r.baseline&&!r.verifying))){
        ReplicaHold(r,in.desired.health?"paired_action_owns_motion":"authoritative_death_hold");return;}
    if(in.close||r.fault||!ReplicaFresh(in,now)||!r.gate||!NpcReplicaGateOwned(a.body,a.id,a.generation)){
        r.row.converged=false;r.row.headingConverged=false;return;
    }
    if(r.verifying){
        if(uint32_t(now-r.correctionAt)<50)return;
        const auto aligned=[&](){if(r.pairedAlignPending){r.pairedAlignPending=false;r.pairedAligned=true;++r.row.pairedAligns;r.row.state="paired_begin_aligned";}};
        if(!ReplicaLiving(r.owner)||r.row.rootPhysicsError>.10f||npc_position::Distance(r.row.root,r.correctionTarget)>.35f){
            // The Alien's targets include animated vent exits whose root is no
            // reachable floor point: physics lands it elsewhere. Accept where it
            // landed as the baseline; the next correction (cooldown) follows on.
            // Any other species can land beside its point too (furniture, another body in the way: a Joe 0.58 m off).
            // A fault there is for good: the actor never becomes ready and the friend's
            // whole admission times out on it. Near enough is a baseline for them as well.
            // Only sideways: a drop means there is no floor there (its zone not streamed in).
            constexpr float kLandedNearM=2.f,kLandedDropM=.75f;
            const bool landedNear=std::fabs(r.row.root[1]-r.correctionTarget[1])<=kLandedDropM&&
                npc_position::Distance(r.row.root,r.correctionTarget)<=kLandedNearM;
            if((npc_kind::DriveOf(a.kind).landingTolerant||landedNear)&&ReplicaLiving(r.owner)&&r.row.rootPhysicsError<=.10f){
                r.verifying=false;r.baseline=true;++r.row.landedOffTarget;r.row.state="native_baseline_landed_off_target";aligned();return;}
            // Nowhere near, or through a floor that is not streamed in here yet: try again after the cooldown. (A fault is for
            // good and would cost a joining friend the whole admission; npc_position_channel.cpp admits past it.)
            if(ReplicaLiving(r.owner)&&r.row.rootPhysicsError<=.10f){r.verifying=false;r.baseline=false;++r.row.landingRetries;r.row.state="native_baseline_landing_retry";return;}
            ReplicaFault(r,"native_baseline_readback_diverged");r.verifying=false;return;}
        ++r.verificationTicks;
        // A hidden-follow reset (no gravity) is read back once, after 50 ms.
        if(r.hiddenCorrection||(uint32_t(now-r.correctionAt)>=100&&r.verificationTicks>=2)){
            r.verifying=false;r.baseline=true;ReplicaApplied(r,r.row.sequence);++r.row.correctionVerified;r.row.hiddenFollowResets+=r.hiddenCorrection;
            r.row.state=r.hiddenCorrection?"following_hidden_by_reset":"native_baseline_verified";aligned();}
        return;
    }
    if(!r.correctionPending||r.handle.control)return;
    // The authoritative sample itself supplies a previously observed actor point
    // (or, before a replayed 18 out of the vent, the host's begin root).
    // Any distance for initial placement, eight metres for correction (the Alien:
    // unbounded, npc_kind::Drive); neither is a grounding guarantee. All
    // shape/phase and persistent readback checks stay.
    const float* point=r.action18AlignPending?r.action18Target:in.desired.root;r.action18AlignPending=false;
    // The host's place can be another one by now than when the scheduler asked (its script set it down 58 m away: twin, where this was a fault and the Joe never moved again), and a body can be busy for a moment. The scheduler
    // asks again, with the envelope of what it sees then.
    if(!aligning&&(npc_position::Distance(point,r.row.root)>ReplicaCorrectionLimit(r)||std::fabs(point[1]-r.row.root[1])>ReplicaVerticalLimit(r))){
        r.correctionPending=false;ReplicaHold(r,"correction_target_moved");return;}
    if(!ReplicaResetGuard(r.owner)){r.correctionPending=r.pairedAlignPending=false;ReplicaHold(r,"controller_reset_waits");return;}
    memcpy(r.correctionTarget,point,12);memcpy(r.row.target,point,12);
    alignas(16) float target[4]={r.correctionTarget[0],r.correctionTarget[1],r.correctionTarget[2],0};
    r.correctionPending=false;r.correctionAt=r.lastCorrection=now;++r.row.corrected;
    if(!ReplicaResetCall(a.entry,target)){ReplicaFault(r,"native_reset_exception_no_retry");return;}
    if(!aligning&&!r.hiddenCorrection)r.landings.SetDown(r.correctionTarget);
    r.verifying=true;r.verificationTicks=0;r.row.state="verifying_native_baseline";
}
}
void NpcReplicaNativeInstall(){
    AlienReplicaNativeInstall();
    if(replicaInstalled)return;replicaBase=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uint8_t factory[]={0x51,0x56,0x8B,0x74,0x24,0x0C,0x56};
    const uint8_t submit[]={0x8B,0x06,0x8B,0x50,0x04,0xFF,0xD2},cancel[]={0x83,0x7E,0x0C,0x00,0xC6,0x46,0x18,0x00};
    const uint8_t release[]={0x56,0x8B,0x71,0x04,0x85,0xF6,0x74,0x34},reset[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC,0x44,0x53,0x56};
    auto matches=[](uintptr_t rva,const uint8_t* expected,size_t size){uint8_t actual[16]{};return ReplicaCopy(replicaBase+rva,actual,size)&&!memcmp(actual,expected,size);};
    if(!matches(0x2823B0,factory,sizeof(factory))||!matches(0x283CFB,submit,sizeof(submit))||!matches(0x283DCB,cancel,sizeof(cancel))||
       !matches(0xD770,release,sizeof(release))||!matches(0x3ECCA0,reset,sizeof(reset))||ReplicaWord(replicaBase+0xEB19AC)!=replicaBase+0x27F830||
       ReplicaWord(replicaBase+0xEB19B0)!=replicaBase+0xAA70F0||
       !matches(0xAA70F0,reinterpret_cast<const uint8_t*>("\xB0\x01\xC3"),3)||
       ReplicaWord(replicaBase+0xEB19B4)!=replicaBase+0x2815A0||ReplicaWord(replicaBase+0xEB19B8)!=replicaBase+0x2813A0)return;
    replicaCreate=reinterpret_cast<ReplicaCreate>(replicaBase+0x2823B0);replicaSubmit=reinterpret_cast<ReplicaSubmit>(replicaBase+0x283CE0);
    // Heading availability is independent: a failed new signature must not
    // disable the established eight-actor movement/correction receiver.
    replicaCreateHeading=nullptr;
    if(matches(0x282450,factory,sizeof(factory))&&ReplicaWord(replicaBase+0xEB19CC)==replicaBase+0x27F830&&
       ReplicaWord(replicaBase+0xEB19D0)==replicaBase+0xAA70F0&&ReplicaWord(replicaBase+0xEB19D4)==replicaBase+0x2777E0&&
       ReplicaWord(replicaBase+0xEB19D8)==replicaBase+0x74D3F0)
        replicaCreateHeading=reinterpret_cast<ReplicaCreate>(replicaBase+0x282450);
    // Type 5 (activity, vtable EB198C) for a replayed action 18 (ReplicaActivityRequest).
    replicaCreateActivity=nullptr;
    if(matches(0x282410,factory,sizeof(factory))&&ReplicaWord(replicaBase+0xEB198C)==replicaBase+0x27F830)
        replicaCreateActivity=reinterpret_cast<ReplicaCreate>(replicaBase+0x282410);
    replicaStop=reinterpret_cast<ReplicaStop>(replicaBase+0x283DB0);replicaRelease=reinterpret_cast<ReplicaRelease>(replicaBase+0xD770);
    replicaReset=reinterpret_cast<ReplicaReset>(replicaBase+0x3ECCA0);replicaInstalled=true;
    // Hidden state (the Alien). Independent of the movement receiver: without it
    // the Alien replica still follows, it only cannot leave/enter hiding with the
    // host. 38B140: mov [esi+2DA],bl; mov [esi+2D9],bl. 3C0220/25BDD0: SEH frames
    // with their exact handler immediates (D29758, D2D932).
    const uint8_t hiddenSet[]={0x53,0x8B,0x5C,0x24,0x08,0x56,0x8B,0xF1,0x8D,0x8E,0xF0,0x03,0x00,0x00,0x88,0x9E};
    const uint8_t hiddenSetTail[]={0xDA,0x02,0x00,0x00,0x88,0x9E,0xD9,0x02,0x00,0x00};
    const uint8_t leaveHidden[]={0x64,0xA1,0,0,0,0,0x6A,0xFF,0x68},idleTransition[]={0x6A,0xFF,0x68};
    replicaHiddenSet=nullptr;replicaLeaveHidden=replicaIdleTransition=replicaEnterHidden=nullptr;
    if(matches(0x38B140,hiddenSet,sizeof(hiddenSet))&&matches(0x38B140+sizeof(hiddenSet),hiddenSetTail,sizeof(hiddenSetTail))){
        replicaHiddenSet=reinterpret_cast<ReplicaHiddenSet>(replicaBase+0x38B140);
        if(matches(0x3C0220,leaveHidden,sizeof(leaveHidden))&&ReplicaWord(replicaBase+0x3C0229)==replicaBase+0xD29758&&
           matches(0x25BDD0,idleTransition,sizeof(idleTransition))&&ReplicaWord(replicaBase+0x25BDD3)==replicaBase+0xD2D932){
            replicaLeaveHidden=reinterpret_cast<ReplicaTransition>(replicaBase+0x3C0220);
            replicaIdleTransition=reinterpret_cast<ReplicaTransition>(replicaBase+0x25BDD0);
            // 3C0070: the same SEH frame, then mov byte [esi+2D9],1 and the
            // word store of +262/+263 (root-motion addend, gravity) = 0.
            const uint8_t enterHidden2D9[]={0xC6,0x86,0xD9,0x02,0x00,0x00,0x01},enterHidden262[]={0x66,0x89,0x9E,0x62,0x02,0x00,0x00};
            if(matches(0x3C0070,leaveHidden,sizeof(leaveHidden))&&ReplicaWord(replicaBase+0x3C0079)==replicaBase+0xD29758&&
               matches(0x3C0095,enterHidden2D9,sizeof(enterHidden2D9))&&matches(0x3C00FF,enterHidden262,sizeof(enterHidden262)))
                replicaEnterHidden=reinterpret_cast<ReplicaTransition>(replicaBase+0x3C0070);
        }
    }
    // Retail character rotation, not an authored-graph completion event.
    // 291F60 adjusts animation+370 (body+760), 3C67B0 reads that angular
    // delta into local+1C, and this exact operand precedes its native yaw
    // normalization/store and 3C6330/3C2710 transform/controller dispatch.
    const uint8_t yawEntry[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0};
    const uint8_t yawOperand[]={0xF3,0x0F,0x10,0x86,0x74,0x01,0x00,0x00};
    const uint8_t yawAdd[]={0xF3,0x0F,0x58,0x44,0x24,0x1C};
    const uint8_t yawPredicate[]={0x80,0xBE,0x61,0x02,0,0,0,0x0F,0x84,0x45,0x01,0,0};
    const uint8_t yawStore[]={0xF3,0x0F,0x11,0x9E,0x74,0x01,0x00,0x00};
    const uint8_t yawCommitEntry[]={0xF3,0x0F,0x10,0x4C,0x24,0x04};
    const uint8_t yawCommitStore[]={0xF3,0x0F,0x11,0x89,0x04,0x01,0x00,0x00,0xC2,0x04,0x00};
    const uint8_t yawCommitFirst[]={0xE8,0x77,0xA6,0xC3,0xFF},yawCommitSecond[]={0xE8,0xC4,0xA4,0xC3,0xFF};
    if(matches(0x3C67B0,yawEntry,sizeof(yawEntry))&&matches(0x3C6C36,yawOperand,sizeof(yawOperand))&&
       matches(0x3C6C3E,yawAdd,sizeof(yawAdd))&&matches(0x3C6C29,yawPredicate,sizeof(yawPredicate))&&
       matches(0x3C6CB1,yawStore,sizeof(yawStore))&&matches(0x14C0,yawCommitEntry,sizeof(yawCommitEntry))&&
       matches(0x150E,yawCommitStore,sizeof(yawCommitStore))&&matches(0x3C6E44,yawCommitFirst,sizeof(yawCommitFirst))&&
       matches(0x3C6FF7,yawCommitSecond,sizeof(yawCommitSecond))&&
       HookFunction(reinterpret_cast<void*>(replicaBase+0x14C0),reinterpret_cast<void*>(&ReplicaYawCommitHook),reinterpret_cast<void**>(&replicaYawCommit))&&
       HookFunction(reinterpret_cast<void*>(replicaBase+0x3C6C36),reinterpret_cast<void*>(&ReplicaYawOperandGate),&replicaYawOperandResume)&&
       HookFunction(reinterpret_cast<void*>(replicaBase+0x3C67B0),reinterpret_cast<void*>(&ReplicaYawUpdateHook),reinterpret_cast<void**>(&replicaYawUpdate)))
        replicaYawInstalled=true;
    AlienReplicaNativeSetYawHook(replicaYawInstalled);
    NativeHealthSyncInstall(replicaBase);
}
bool NpcReplicaNativeAvailable(){return replicaInstalled&&NpcReplicaGateRead().available;}
bool NpcReplicaNativeSubmit(const NpcPositionActor& a,const npc_position::State& desired,uint32_t receivedAt){
    ReplicaRefusalReason early=RefuseReasonCount;
    if(!replicaInstalled)early=RefuseUnavailable;
    else if(!npc_position::Valid(desired))early=RefuseInvalidState;
    else if(!npc_position::SamePath(a.path,desired.path)||a.generation!=CharacterSpawnGeneration()||!a.id||!a.body||!a.health)early=RefuseIdentity;
    else if(uint32_t(replicaNow()-receivedAt)>250)early=RefuseReceiptStale;
    if(twin::Has(twin::Fault::NpcStill))return true;
    AcquireSRWLockExclusive(&replicaLock);
    const auto refuse=[&](ReplicaRefusalReason reason){ReplicaRefuse(reason,a,desired,receivedAt);ReleaseSRWLockExclusive(&replicaLock);return false;};
    if(early!=RefuseReasonCount)return refuse(early);
    ReplicaSlot* found=nullptr;ReplicaSlot* free=nullptr;
    for(auto& s:replicaSlots){if(s.allocated&&npc_position::SamePath(s.runtime.owner.actor.path,a.path)){found=&s;break;}if(!s.allocated&&!s.busy&&!free)free=&s;}
    if(found){
        const auto& old=found->runtime.owner.actor;
        if(found->input.close)return refuse(RefuseSlotClosing);
        if(old.body!=a.body||old.id!=a.id||old.generation!=a.generation||old.entry!=a.entry||old.physical!=a.physical)return refuse(RefuseActorChanged);
        if(!(found->input.desired.epoch==desired.epoch))return refuse(RefuseEpochChanged);
        if(desired.incarnation<found->input.desired.incarnation)return refuse(RefuseOlderIncarnation);
        if(desired.incarnation==found->input.desired.incarnation&&!npc_position::Newer(desired.sequence,found->input.desired.sequence))
            return refuse(RefuseSequenceNotNewer);
    }
    // A new slot is allocated only for a sample the clock accepts: a slot left
    // without input would refuse every later sample as another epoch.
    ReplicaOwner owner;
    if(!found){
        if(!free)return refuse(RefuseNoFreeSlot);
        if(!ReplicaPin(a,owner)){
            static uint32_t told=0;if(told<8){++told;AIMP_INFO("npc replica: pin refused id=%u pair=%08X/%08X executor=%08X steering=%08X control=%08X speed=%u",a.id,
                owner.leaf,owner.parent,uint32_t(owner.executor),uint32_t(owner.steering),uint32_t(owner.steeringControl),ReplicaWord(owner.steering+0x194));}
            return refuse(RefusePin);}
    }
    if(replicaPlaybackDelayMs){
        auto clock=replicaTimelineClock;
        if(!clock.Observe(desired.epoch,desired.sampleTimeMs,receivedAt)){
            // Keep the refusal's discontinuity evidence: repeated arrivals of the
            // same offset are what re-anchor a clock that started on a late sample.
            replicaTimelineClock=clock;return refuse(RefuseClockDiscontinuity);
        }
        if(found&&!found->timeline.Push(desired))return refuse(RefuseTimelineNotNewer);
        if(clock.jumps!=replicaTimelineClock.jumps)
            AIMP_WARN("npc replica: shared timeline clock re-anchored %d ms ahead (jump %u after %u refused samples; the previous anchor arrived late)",
                clock.lastAhead,clock.jumps,clock.refused);
        // Drift slews are a few ms per minute; name only a route change.
        if(clock.slews!=replicaTimelineClock.slews&&clock.slewRemaining>=20)
            AIMP_INFO("npc replica: shared timeline clock slewing %u ms later (every arrival for %u ms was late: a slower route or clock drift; slew %u, %u ms so far)",
                clock.slewRemaining,npc_timeline::Clock::WindowMs,clock.slews,clock.slewedMs);
        replicaTimelineClock=clock;
        if(const auto asked=replicaDelayAsked.load(std::memory_order_relaxed)){static uint32_t at=0;     // one ms per step of the clock
            if(at!=receivedAt&&replicaPlaybackDelayMs!=asked){at=receivedAt;replicaPlaybackDelayMs+=replicaPlaybackDelayMs<asked?1:-1;}
        }else if(replicaDelayAdapts.load(std::memory_order_relaxed)&&found){
            const auto before=found->input.desired.sampleTimeMs;const auto spacing=uint32_t(desired.sampleTimeMs-before);
            if(spacing&&spacing<=250)replicaPlaybackDelayMs=replicaDelay.Arrived(int32_t(clock.At(receivedAt,0)-before),receivedAt,kSpareMs,kLeastDelayMs,kMostDelayMs);}
    }
    if(!found){
        found=free;*found={};found->allocated=true;found->serial=++replicaSerial;found->runtime.owner=owner;
        auto& row=found->runtime.row;row.path=a.path;row.id=a.id;row.generation=a.generation;row.active=true;row.state="baseline_queued";
        if(replicaPlaybackDelayMs)found->timeline.Push(desired);
    }
    ReplicaIntent next;next.desired=desired;next.receivedAt=receivedAt;
    ReplicaDeriveVelocity(next,found->input,a.kind);found->input=next;ReleaseSRWLockExclusive(&replicaLock);return true;
}
void NpcReplicaNativeAdaptiveDelay(bool on){
    if(replicaDelayAdapts.exchange(on)==on)return;
    AcquireSRWLockExclusive(&replicaLock);replicaDelay.Reset();if(replicaPlaybackDelayMs)replicaPlaybackDelayMs=kMostDelayMs;ReleaseSRWLockExclusive(&replicaLock);
}
const char* NpcReplicaNativeDelayCommand(const char* text){const int ms=atoi(text);if(ms<0||ms>200)return "npc_delay_bad_command";replicaDelayAsked=uint32_t(ms);return "npc_delay_set";}
uint32_t NpcReplicaNativeDelayMs(){AcquireSRWLockShared(&replicaLock);const auto delay=replicaPlaybackDelayMs;ReleaseSRWLockShared(&replicaLock);return delay;}
bool NpcReplicaNativePresentationClock(uint32_t& hostMs){
    AcquireSRWLockShared(&replicaLock);const auto clock=replicaTimelineClock;const auto delay=replicaPlaybackDelayMs;ReleaseSRWLockShared(&replicaLock);
    hostMs=clock.ready?clock.At(replicaNow(),delay):0;return clock.ready;
}
bool NpcReplicaNativePresentation(const NpcPositionActor& actor,npc_position::State& selected,uint32_t& presentationMs){
    selected={};presentationMs=0;bool valid=false;
    // Paired begin owns its lock while checking our cancellation fence. Never
    // invert that order by calling back into it with replicaLock held.
    const bool paired=NpcPairedNativeOwned(actor);
    AcquireSRWLockShared(&replicaLock);
    for(const auto& slot:replicaSlots){const auto& r=slot.runtime;const auto& a=r.owner.actor;
        if(!slot.allocated||slot.input.close||a.body!=actor.body||a.id!=actor.id||a.generation!=actor.generation||
           a.entry!=actor.entry||a.physical!=actor.physical||!npc_position::SamePath(a.path,actor.path))continue;
        if(!r.baseline||r.fault||!r.gate||!ReplicaSame(r.owner)||
           (!paired&&!NpcReplicaGateOwned(a.body,a.id,a.generation))||!ReplicaFresh(slot.input,replicaNow()))break;
        const auto sample=ReplicaTimelineAt(slot,replicaTimelineClock.At(replicaNow(),replicaPlaybackDelayMs));
        if(sample.valid){selected=sample.state;presentationMs=sample.sourceTime;valid=true;}break;
    }
    ReleaseSRWLockShared(&replicaLock);return valid;
}
bool NpcReplicaNativeHostPlace(const NpcPositionActor& actor,float& apart,bool& paired){
    float root[3]{};bool known=false;AcquireSRWLockShared(&replicaLock);
    for(const auto& slot:replicaSlots){const auto& a=slot.runtime.owner.actor;
        if(!slot.allocated||slot.input.close||a.body!=actor.body||a.id!=actor.id||a.generation!=actor.generation)continue;
        known=ReplicaFresh(slot.input,replicaNow());memcpy(root,slot.input.desired.root,12);paired=slot.input.desired.paired;break;}
    ReleaseSRWLockShared(&replicaLock);
    float here[3]{};if(!known||!ReplicaCopy(actor.body+0x70,here,12)||!npc_position::ValidVector(here))return false;
    apart=npc_position::Distance(here,root);return true;
}
thread_local const char* pairedReadyRefusal="none";
bool NpcReplicaNativeBeginPairedReady(const NpcPositionActor& actor){
    bool ready=false;const char* why="replica_slot_missing_busy_or_closing";AcquireSRWLockShared(&replicaLock);
    for(const auto& slot:replicaSlots){const auto& r=slot.runtime;const auto& a=r.owner.actor;
        if(!slot.allocated||slot.busy||slot.input.close||a.body!=actor.body||a.id!=actor.id||a.generation!=actor.generation||
           a.entry!=actor.entry||a.physical!=actor.physical||!npc_position::SamePath(a.path,actor.path))continue;
        // The same conjunction as before, reporting its first false term.
        const auto drive=npc_kind::DriveOf(a.kind);
        why=!r.baseline?"replica_no_baseline":r.fault?"replica_fault":!r.gate?"replica_gate_missing":
            r.handle.control?"replica_movement_control_owned":r.handle.request?"replica_movement_request_owned":
            r.correctionPending?"replica_correction_pending":r.verifying?"replica_verifying":
            !slot.input.desired.paired?"replica_host_sample_not_paired":!slot.input.desired.health?"replica_host_sample_no_health":
            drive.alignPairedBegin&&!r.pairedAligned?"replica_aligning_paired_begin":
            !r.pairedAligned&&npc_position::Distance(r.row.root,slot.input.desired.root)>PairedPlaceMetres?"replica_far_from_paired_begin":
            drive.visibility&&ReplicaBodyHidden(a.body)?"replica_hidden":
            !ReplicaSame(r.owner)?"replica_identity":ReplicaBeginObstacle(r.owner)?ReplicaBeginObstacle(r.owner):
            !ReplicaFresh(slot.input,replicaNow())?"replica_host_sample_stale":
            !NpcReplicaGateOwned(a.body,a.id,a.generation)?"replica_decisions_not_gated":nullptr;
        ready=why==nullptr;break;
    }
    ReleaseSRWLockShared(&replicaLock);pairedReadyRefusal=ready?"none":why;return ready;
}
const char* NpcReplicaNativeBeginPairedRefusal(){return pairedReadyRefusal;}
bool NpcReplicaNativeBeginHidingKillReady(const NpcPositionActor& actor){
    // Both owners take their own locks; never call them with replicaLock held.
    if(PlayerHidingKillNativeOwns(actor)||NpcPairedNativeOwned(actor))return false;
    bool ready=false;AcquireSRWLockShared(&replicaLock);
    for(const auto& slot:replicaSlots){const auto& r=slot.runtime;const auto& a=r.owner.actor;
        if(!slot.allocated||a.body!=actor.body||a.id!=actor.id||a.generation!=actor.generation||
           a.entry!=actor.entry||a.physical!=actor.physical||!npc_position::SamePath(a.path,actor.path))continue;
        ready=!slot.busy&&!slot.input.close&&r.baseline&&!r.fault&&r.gate&&!r.correctionPending&&!r.verifying&&
            npc_position::Distance(r.row.root,slot.input.desired.root)<=PairedFarMetres&&
            ReplicaSame(r.owner)&&ReplicaLiving(r.owner)&&!ReplicaBodyHidden(a.body)&&NpcReplicaGateOwned(a.body,a.id,a.generation);
        break;
    }
    ReleaseSRWLockShared(&replicaLock);return ready;
}
bool NpcReplicaNativeOwnsRequest(const NpcPositionActor& actor){
    bool owns=false;AcquireSRWLockShared(&replicaLock);
    for(const auto& slot:replicaSlots)if(slot.allocated&&slot.runtime.owner.actor.body==actor.body&&
        npc_position::SamePath(slot.runtime.owner.actor.path,actor.path)){owns=slot.busy||slot.runtime.handle.control!=0;break;}
    ReleaseSRWLockShared(&replicaLock);return owns;
}
void NpcReplicaNativeReset(){ReplicaExecution execution;AcquireSRWLockExclusive(&replicaLock);for(auto& s:replicaSlots)if(s.allocated)s.input.close=true;ReleaseSRWLockExclusive(&replicaLock);}
void NpcReplicaNativeRemove(const entity_path::Path& path){ReplicaExecution execution;AcquireSRWLockExclusive(&replicaLock);for(auto& s:replicaSlots)if(s.allocated&&npc_position::SamePath(s.runtime.owner.actor.path,path))s.input.close=true;ReleaseSRWLockExclusive(&replicaLock);}
void NpcReplicaNativeRemoveForLifecycle(const entity_path::Path& path){ReplicaExecution execution;AcquireSRWLockExclusive(&replicaLock);for(auto& s:replicaSlots)if(s.allocated&&npc_position::SamePath(s.runtime.owner.actor.path,path)){s.input.close=true;s.input.retainGate=true;}ReleaseSRWLockExclusive(&replicaLock);}
bool NpcReplicaNativeLifecycleQuiescent(const NpcPositionActor& actor){
    AcquireSRWLockShared(&replicaLock);bool quiet=true;
    for(const auto& s:replicaSlots)if(s.allocated&&npc_position::SamePath(s.runtime.owner.actor.path,actor.path)){
        const auto& a=s.runtime.owner.actor;
        quiet=a.body==actor.body&&a.id==actor.id&&a.generation==actor.generation&&a.entry==actor.entry&&a.physical==actor.physical&&
            !s.busy&&s.input.close&&s.input.retainGate&&!s.runtime.handle.control&&!s.runtime.row.active;
        break;
    }ReleaseSRWLockShared(&replicaLock);return quiet;
}
void NpcReplicaNativeSchedulerTick(uintptr_t actor){
    ReplicaExecution execution;
    AlienReplicaOwnerActorPhase(actor);
    NpcReplicaBootstrapActorPhase(actor);
    NativeHealthSyncActorPhase(actor);
    for(unsigned i=0;i<18;++i){ReplicaRuntime r;ReplicaIntent in;uint64_t serial=0;if(!ReplicaTake(i,r,in,serial))continue;
        if(r.owner.actor.body==actor){
            // Observe the previous native pass before refreshing the request;
            // after Schedule, type9+34 would always be our newly written1.
            ReplicaReadHeadingProbe(r);ReplicaSchedule(r,in);
        }
        const bool vanished=!ReplicaSame(r.owner);
        if(vanished){if(r.handle.control)++r.row.abandoned;r.handle={};r.row.active=false;ReplicaFault(r,"actor_lifetime_changed_no_native_calls");}
        ReplicaCommit(i,serial,r,vanished||(in.close&&r.owner.actor.body==actor&&!r.row.active));
    }
    AlienReplicaNativeSchedulerTick(actor);
    NpcPairedNativeTick(actor);
}
void NpcReplicaNativePhysicsTick(){
    ReplicaExecution execution;
    for(unsigned i=0;i<18;++i){ReplicaRuntime r;ReplicaIntent in;uint64_t serial=0;if(!ReplicaTake(i,r,in,serial))continue;
        ReplicaPhysics(r,in);ReplicaCommit(i,serial,r,!r.row.active);
    }
    AlienReplicaNativePhysicsTick();
}
void NpcReplicaNativeSetVelocityHook(bool available){replicaVelocityInstalled=available;}
bool NpcReplicaNativeVelocityCandidate(uintptr_t wrapper,uintptr_t caller){
    if(!replicaInstalled||!replicaVelocityInstalled||!wrapper||caller!=replicaBase+0x3FFB7C)return false;
    bool candidate=false;AcquireSRWLockShared(&replicaLock);
    for(const auto& slot:replicaSlots)if(slot.allocated&&slot.runtime.owner.wrapper==wrapper){candidate=true;break;}
    ReleaseSRWLockShared(&replicaLock);return candidate;
}
bool NpcReplicaNativePrepareVelocity(uintptr_t wrapper,uintptr_t caller,const float* velocity,float dt,float replacement[4],NpcReplicaVelocityToken* receipt){
    if(receipt)*receipt={};
    if(!replicaInstalled||!replicaVelocityInstalled||!velocity||!replacement||caller!=replicaBase+0x3FFB7C||
       !std::isfinite(dt)||dt<=0||dt>.1f)return false;
    float incoming[4]{};if(!ReplicaCopy(reinterpret_cast<uintptr_t>(velocity),incoming,sizeof(incoming)))return false;
    for(float v:incoming)if(!std::isfinite(v))return false;
    // Snapshot under our lock, run ownership/gate checks without holding it.
    // The real wrapper invocation remains the caller's sole native call.
    for(unsigned i=0;i<18;++i){ReplicaRuntime r;ReplicaIntent in;uint64_t serial=0;if(!ReplicaTake(i,r,in,serial))continue;
        bool replace=false;
        // A paired native action owns controller/root motion until its exact
        // lifetime ends. A stale ordinary motion sample must not turn that
        // action's velocity into our horizontal hold.
        if(r.owner.wrapper==wrapper&&!NpcPairedNativeOwned(r.owner.actor)&&!PlayerHidingKillNativeOwns(r.owner.actor)&&!NpcNativeActionOwns(r.owner.actor)&&ReplicaVelocityGuard(r.owner)&&!in.close&&
           r.gate&&NpcReplicaGateOwned(r.owner.actor.body,r.owner.actor.id,r.owner.actor.generation)){
            const auto now=replicaNow();
            NativeMotionClock motionClock;bool clockNeeded=false,clockHold=false;
            float sourceX=0,sourceZ=0;
            if(!r.fault&&(r.verifying||r.correctionPending)){
                // Keep the exact actor's fixed reset proof closed to native
                // horizontal steering. Collision/gravity and W stay native.
                r.velocityClock.Reset();memcpy(replacement,incoming,sizeof(incoming));
                replacement[0]=replacement[2]=0;replace=true;
                ++r.row.velocityCalls;++r.row.velocityHolds;
                r.row.appliedVelocity[0]=r.row.appliedVelocity[2]=0;r.row.appliedVelocity[1]=incoming[1];
            }else if(!r.fault&&r.baseline&&ReplicaMeasure(r)){
                ReplicaTarget(r,in,now);ReplicaMeasure(r);float x=0,z=0;
                const bool held=!ReplicaFresh(in,now)||!in.desired.health||in.desired.paired||r.row.held;
                const bool hostMoving=in.velocityValid&&std::hypot(in.velocity[0],in.velocity[2])>.05f;
                const float error=std::hypot(r.row.target[0]-r.row.root[0],r.row.target[2]-r.row.root[2]);
                const bool idle=!hostMoving&&error<=.10f;
                if(held){r.velocityClock.Reset();replace=true;++r.row.velocityHolds;}
                else if(idle){
                    r.velocityClock.Step(in.desired.epoch,in.desired.incarnation,r.owner.actor.generation,in.presentationClock,motionClock);
                    replace=true;++r.row.velocityHolds;
                }
                else if(r.requestType==9&&r.handle.control&&ReplicaOwnedRequest(r)&&r.row.error<=.75f&&r.row.rootPhysicsError<=.10f){
                    r.velocityClock.Step(in.desired.epoch,in.desired.incarnation,r.owner.actor.generation,in.presentationClock,motionClock);
                    ReplicaDesiredHorizontal(r,in,x,z);sourceX=x;sourceZ=z;replace=true;clockNeeded=x!=0||z!=0;
                    if(clockNeeded&&!NativeMotionClockVelocity(replicaBase,ReplicaCopy,dt,incoming[1],x,z,motionClock)){
                        x=z=0;clockHold=true;++r.row.velocityHolds;
                    }
                }else r.velocityClock.Reset();
                if(replace){memcpy(replacement,incoming,sizeof(incoming));replacement[0]=x;replacement[2]=z;
                    r.row.appliedVelocity[0]=x;r.row.appliedVelocity[1]=incoming[1];r.row.appliedVelocity[2]=z;++r.row.velocityCalls;}
            }else r.velocityClock.Reset();
            // QPC remains evidence only. Conversion spends one bounded exact
            // presentation-clock interval; source packet leases stay unchanged.
            auto& p=r.row.velocityProbe;const auto previous=p;
            LARGE_INTEGER qpc{},frequency{};const bool timing=QueryPerformanceCounter(&qpc)&&QueryPerformanceFrequency(&frequency)&&frequency.QuadPart>0;
            p.calls++;p.sampledMs=now;p.returnedMs=0;p.thread=GetCurrentThreadId();
            p.nativeDt=dt;p.previousNativeDt=previous.nativeDt;p.replaced=replace;p.returned=false;
            p.engineDelta=motionClock.engineDelta;p.previousEngineDelta=previous.engineDelta;
            p.clockRatio=motionClock.ratio;p.previousClockRatio=previous.clockRatio;p.nativeRate=motionClock.rate;p.readNativeDt=motionClock.readStep;
            p.presentationClockMs=motionClock.presentationMs;p.presentationElapsedMs=motionClock.presentationElapsedMs;
            p.previousPresentationElapsedMs=previous.presentationElapsedMs;
            p.clockNeeded=clockNeeded;p.clockValid=motionClock.valid;p.clockHold=clockHold;p.nativeLimited=motionClock.limited;
            p.clockHolds+=clockHold;p.nativeLimitCalls+=motionClock.limited;
            p.sourceRequested[0]=sourceX;p.sourceRequested[1]=0;p.sourceRequested[2]=sourceZ;
            p.wallIntervalMs=r.velocityHistory?uint32_t(now-previous.sampledMs):0;
            p.wallIntervalUs=timing&&r.velocityHistory&&qpc.QuadPart>=r.velocityQpc?
                uint64_t(double(qpc.QuadPart-r.velocityQpc)*1000000.0/double(frequency.QuadPart)):0;
            p.inputValid=true;memcpy(p.input,incoming,sizeof(p.input));memcpy(p.requested,replace?replacement:incoming,sizeof(p.requested));
            p.beforeValid=ReplicaPoint(r.owner.actor.physical+0x120,p.physicalBefore)&&
                ReplicaCopy(r.owner.actor.physical+0x1B0,p.beforeVelocity,sizeof(p.beforeVelocity));
            for(float value:p.beforeVelocity)if(!std::isfinite(value))p.beforeValid=false;
            if(!p.beforeValid){memset(p.beforeVelocity,0,sizeof(p.beforeVelocity));memset(p.physicalBefore,0,sizeof(p.physicalBefore));}
            p.deltaValid=p.beforeValid&&r.velocityHistory&&previous.beforeValid&&previous.returned&&previous.returnedValid;
            for(unsigned axis=0;axis<3;++axis)p.physicalDelta[axis]=p.deltaValid?p.physicalBefore[axis]-previous.physicalBefore[axis]:0;
            memcpy(p.intervalRequested,previous.requested,sizeof(p.intervalRequested));
            memcpy(p.intervalReturnedVelocity,previous.returnedVelocity,sizeof(p.intervalReturnedVelocity));
            p.eligible=replace&&!clockHold&&!r.fault&&!r.row.held&&!r.verifying&&!r.correctionPending&&ReplicaFresh(in,now);
            p.continuous=p.deltaValid&&p.wallIntervalUs>0&&p.wallIntervalUs<=250000&&p.wallIntervalMs<=250&&
                previous.eligible&&p.eligible&&previous.clockValid&&p.clockValid;
            if(p.continuous){++p.intervals;p.totalWallUs+=p.wallIntervalUs;p.totalNativeSeconds+=previous.nativeDt;p.totalEngineSeconds+=previous.engineDelta;
                p.totalPresentationSeconds+=previous.presentationElapsedMs*.001;
                p.totalPhysicalTravel+=std::hypot(p.physicalDelta[0],p.physicalDelta[2]);
                p.totalRequestedStep+=std::hypot(previous.requested[0],previous.requested[2])*previous.nativeDt;
                p.totalReturnedStep+=std::hypot(previous.returnedVelocity[0],previous.returnedVelocity[2])*previous.nativeDt;}
            memset(p.returnedVelocity,0,sizeof(p.returnedVelocity));memset(p.physicalAfter,0,sizeof(p.physicalAfter));p.returnedValid=false;
            r.velocityHistory=timing&&p.beforeValid;r.velocityQpc=timing?qpc.QuadPart:0;
            if(receipt)*receipt={serial,wrapper,r.owner.actor.body,r.owner.actor.id,r.owner.actor.generation,p.calls,i};
        }else if(r.owner.wrapper==wrapper)r.velocityClock.Reset();
        ReplicaCommit(i,serial,r);if(replace)return true;
    }
    return false;
}
void NpcReplicaNativeVelocityReturned(const NpcReplicaVelocityToken& receipt){
    if(!receipt.serial||!receipt.receipt||receipt.slot>=18)return;
    ReplicaRuntime r;ReplicaIntent in;uint64_t serial=0;if(!ReplicaTake(receipt.slot,r,in,serial))return;
    const bool same=serial==receipt.serial&&r.owner.wrapper==receipt.wrapper&&r.owner.actor.body==receipt.body&&
        r.owner.actor.id==receipt.id&&r.owner.actor.generation==receipt.generation;
    if(same){auto& p=r.row.velocityProbe;
        if(p.calls==receipt.receipt&&!p.returned&&ReplicaSame(r.owner)){
            ++p.returns;p.returned=true;p.returnedMs=replicaNow();
            p.returnedValid=ReplicaPoint(r.owner.actor.physical+0x120,p.physicalAfter)&&
                ReplicaCopy(r.owner.actor.physical+0x1B0,p.returnedVelocity,sizeof(p.returnedVelocity));
            for(float value:p.returnedVelocity)if(!std::isfinite(value))p.returnedValid=false;
            if(!p.returnedValid){memset(p.returnedVelocity,0,sizeof(p.returnedVelocity));memset(p.physicalAfter,0,sizeof(p.physicalAfter));}
        }else ++p.rejectedReturns;
    }
    ReplicaCommit(receipt.slot,serial,r);
}
NpcReplicaNativeSnapshot NpcReplicaNativeRead(){
    NpcReplicaNativeSnapshot out;out.available=out.movementAvailable=out.correctionAvailable=NpcReplicaNativeAvailable();
    out.velocityAvailable=replicaVelocityInstalled;
    out.headingAvailable=out.available&&replicaCreateHeading;
    out.movingHeadingAvailable=out.available&&replicaYawInstalled;
    AcquireSRWLockShared(&replicaLock);out.submitted=totalSubmitted;out.corrected=totalCorrected;out.correctionVerified=totalVerified;out.errors=totalErrors;
    out.timelineReady=replicaTimelineClock.ready;out.timelineJumps=replicaTimelineClock.jumps;out.timelineSlews=replicaTimelineClock.slews;
    out.timelineSlewedMs=replicaTimelineClock.slewedMs;out.timelineSlewPendingMs=replicaTimelineClock.slewRemaining;
    out.timelineOffset=replicaTimelineClock.ready?int32_t(replicaTimelineClock.source-replicaTimelineClock.local):0;
    unsigned index=0;for(const auto& s:replicaSlots)if(s.allocated){++out.bound;out.active+=s.runtime.row.active;out.held+=s.runtime.row.held;
        auto row=s.runtime.row;row.movingHeading=s.movingHeading;row.owned=s.runtime.gate;row.ownedRequests=s.runtime.handle.control?1:0;out.ownedRequests+=row.ownedRequests;out.rows[index++]=row;}
    ReleaseSRWLockShared(&replicaLock);
    // Gate refresh can take its own lock. Never call it while replicaLock is held.
    for(unsigned i=0;i<out.bound;++i){auto& row=out.rows[i];
        if(row.owned){uintptr_t body=0;
            AcquireSRWLockShared(&replicaLock);for(const auto& slot:replicaSlots)if(slot.allocated&&slot.runtime.owner.actor.id==row.id&&slot.runtime.owner.actor.generation==row.generation){body=slot.runtime.owner.actor.body;break;}ReleaseSRWLockShared(&replicaLock);
            row.owned=body&&NpcReplicaGateOwned(body,row.id,row.generation);
        }out.activeOwners+=row.owned;
    }
    out.state=!replicaInstalled?"unavailable":out.bound?(out.held?"holding":"replicating"):"idle";return out;
}
static std::string ReplicaVelocityJson(const NpcReplicaVelocityProbe& p){
    std::ostringstream o;o<<std::setprecision(9);
    o<<"{\"phase\":\"ordinary_native_wrapper_785160\",\"calls\":"<<p.calls<<",\"returns\":"<<p.returns
     <<",\"rejectedReturns\":"<<p.rejectedReturns<<",\"intervals\":"<<p.intervals
     <<",\"clockHolds\":"<<p.clockHolds<<",\"nativeLimitCalls\":"<<p.nativeLimitCalls
     <<",\"sampledMs\":"<<p.sampledMs<<",\"returnedMs\":"<<p.returnedMs<<",\"thread\":"<<p.thread
     <<",\"nativeDt\":"<<p.nativeDt<<",\"previousNativeDt\":"<<p.previousNativeDt
     <<",\"engineDelta\":"<<p.engineDelta<<",\"previousEngineDelta\":"<<p.previousEngineDelta
     <<",\"clockRatio\":"<<p.clockRatio<<",\"previousClockRatio\":"<<p.previousClockRatio<<",\"nativeRate\":"<<p.nativeRate<<",\"readNativeDt\":"<<p.readNativeDt
     <<",\"presentationClockMs\":"<<p.presentationClockMs<<",\"presentationElapsedMs\":"<<p.presentationElapsedMs<<",\"previousPresentationElapsedMs\":"<<p.previousPresentationElapsedMs
     <<",\"clockNeeded\":"<<(p.clockNeeded?"true":"false")<<",\"clockValid\":"<<(p.clockValid?"true":"false")
     <<",\"clockHold\":"<<(p.clockHold?"true":"false")<<",\"nativeLimited\":"<<(p.nativeLimited?"true":"false")
     <<",\"wallIntervalMs\":"<<p.wallIntervalMs<<",\"wallIntervalUs\":"<<p.wallIntervalUs
     <<",\"totalWallUs\":"<<p.totalWallUs<<",\"totalNativeSeconds\":"<<p.totalNativeSeconds<<",\"totalEngineSeconds\":"<<p.totalEngineSeconds
     <<",\"totalPresentationSeconds\":"<<p.totalPresentationSeconds
     <<",\"totalPhysicalTravel\":"<<p.totalPhysicalTravel<<",\"totalRequestedStep\":"<<p.totalRequestedStep<<",\"totalReturnedStep\":"<<p.totalReturnedStep
     <<",\"replaced\":"<<(p.replaced?"true":"false")<<",\"returned\":"<<(p.returned?"true":"false")
     <<",\"continuous\":"<<(p.continuous?"true":"false")<<",\"eligible\":"<<(p.eligible?"true":"false")<<",\"inputValid\":"<<(p.inputValid?"true":"false")
     <<",\"beforeValid\":"<<(p.beforeValid?"true":"false")<<",\"returnedValid\":"<<(p.returnedValid?"true":"false")
     <<",\"deltaValid\":"<<(p.deltaValid?"true":"false");
    auto values=[&](const char* name,const float* v,unsigned n){o<<",\""<<name<<"\":[";for(unsigned i=0;i<n;++i){if(i)o<<',';o<<v[i];}o<<']';};
    values("input",p.input,4);values("requested",p.requested,4);values("sourceRequested",p.sourceRequested,3);values("beforeVelocity",p.beforeVelocity,4);
    values("returnedVelocity",p.returnedVelocity,4);values("physicalBefore",p.physicalBefore,3);
    values("intervalRequested",p.intervalRequested,4);values("intervalReturnedVelocity",p.intervalReturnedVelocity,4);
    values("physicalAfter",p.physicalAfter,3);values("physicalDelta",p.physicalDelta,3);o<<'}';return o.str();
}
std::string NpcReplicaNativeJson(){
    const auto s=NpcReplicaNativeRead();const auto gate=NpcReplicaGateRead();std::ostringstream o;o<<std::setprecision(8);
    o<<"{\"available\":"<<(s.available?"true":"false")<<",\"headingAvailable\":"<<(s.headingAvailable?"true":"false")<<",\"movingHeadingAvailable\":"<<(s.movingHeadingAvailable?"true":"false")<<",\"velocityAvailable\":"<<(s.velocityAvailable?"true":"false")<<",\"active\":"<<s.active<<",\"bound\":"<<s.bound<<",\"held\":"<<s.held
     <<",\"activeOwners\":"<<s.activeOwners<<",\"ownedRequests\":"<<s.ownedRequests<<",\"submitted\":"<<s.submitted<<",\"corrected\":"<<s.corrected<<",\"correctionVerified\":"<<s.correctionVerified<<",\"errors\":"<<s.errors<<",\"state\":\""<<s.state
     <<"\",\"timeline\":{\"ready\":"<<(s.timelineReady?"true":"false")<<",\"jumps\":"<<s.timelineJumps<<",\"slews\":"<<s.timelineSlews
     <<",\"slewedMs\":"<<s.timelineSlewedMs<<",\"slewPendingMs\":"<<s.timelineSlewPendingMs<<"}"
     <<",\"refusals\":"<<ReplicaRefusalJson()
     <<",\"gate\":{\"available\":"<<(gate.available?"true":"false")<<",\"actors\":"<<gate.actors<<",\"quiescing\":"<<gate.quiescing<<",\"denied\":"<<gate.denied<<",\"permitted\":"<<gate.permitted<<",\"idleHits\":"<<gate.idleHits<<",\"attackDenied\":"<<gate.attackDenied<<",\"conflicts\":"<<gate.conflicts<<",\"scriptFenced\":"<<gate.scriptFenced<<"},\"actors\":[";
    for(unsigned i=0;i<s.bound;++i){const auto& r=s.rows[i];if(i)o<<',';o<<"{\"path\":\"";
        for(unsigned j=0;j<r.path.count;++j){if(j)o<<'/';o<<std::hex<<std::uppercase<<std::setw(8)<<std::setfill('0')<<r.path.ids[j];}o<<std::dec;
        o<<"\",\"id\":"<<r.id<<",\"generation\":"<<r.generation<<",\"state\":\""<<r.state<<"\",\"active\":"<<(r.active?"true":"false")
         <<",\"bound\":true,\"owned\":"<<(r.owned?"true":"false")<<",\"ownedRequests\":"<<r.ownedRequests<<",\"held\":"<<(r.held?"true":"false")<<",\"applied\":"<<(r.applied?"true":"false")<<",\"appliedSamples\":"<<r.appliedSamples<<",\"converged\":"<<(r.converged?"true":"false")
         <<",\"velocityValid\":"<<(r.velocityValid?"true":"false")<<",\"velocityCalls\":"<<r.velocityCalls<<",\"velocityHolds\":"<<r.velocityHolds<<",\"predictionMs\":"<<r.predictionMs
         <<",\"velocityProbe\":"<<ReplicaVelocityJson(r.velocityProbe)
         <<",\"presentationTimeMs\":"<<r.presentationTimeMs<<",\"interpolated\":"<<(r.interpolated?"true":"false")
         <<",\"extrapolationMs\":"<<r.extrapolationMs
         <<",\"targetYawValid\":"<<(r.targetYawValid?"true":"false")<<",\"targetYaw\":"<<r.targetYaw
         <<",\"headingRequested\":"<<(r.headingRequested?"true":"false")<<",\"headingSubmitted\":"<<r.headingSubmitted
         <<",\"yawReadbackValid\":"<<(r.yawReadbackValid?"true":"false")<<",\"bodyYaw\":"<<r.bodyYaw
         <<",\"headingError\":"<<r.headingError<<",\"headingConverged\":"<<(r.headingConverged?"true":"false")
         <<",\"movingHeading\":{\"phase\":\"character_yaw_accumulation\",\"state\":\""<<r.movingHeading.state<<"\",\"passes\":"<<r.movingHeading.passes
         <<",\"operandVisits\":"<<r.movingHeading.operandVisits<<",\"applied\":"<<r.movingHeading.applied<<",\"verified\":"<<r.movingHeading.verified<<",\"holds\":"<<r.movingHeading.holds
         <<",\"commitVisits\":"<<r.movingHeading.commitVisits<<",\"committed\":"<<r.movingHeading.committed<<",\"commitHolds\":"<<r.movingHeading.commitHolds
         <<",\"sampledMs\":"<<r.movingHeading.sampledMs<<",\"sourceTimeMs\":"<<r.movingHeading.sourceTimeMs<<",\"sequence\":"<<r.movingHeading.sequence<<",\"actionType\":"<<r.movingHeading.actionType
         <<",\"requestType\":"<<r.movingHeading.requestType<<",\"steeringMode\":"<<r.movingHeading.steeringMode<<",\"rotationEnabled\":"<<(r.movingHeading.rotationEnabled?"true":"false")
         <<",\"selectedValid\":"<<(r.movingHeading.selectedValid?"true":"false")<<",\"readbackValid\":"<<(r.movingHeading.readbackValid?"true":"false")<<",\"converged\":"<<(r.movingHeading.converged?"true":"false")
         <<",\"targetYaw\":"<<r.movingHeading.targetYaw<<",\"delta\":"<<r.movingHeading.delta<<",\"bodyYaw\":"<<r.movingHeading.bodyYaw<<",\"error\":"<<r.movingHeading.error<<'}'
         <<",\"headingProbe\":{\"phase\":\"before_replica_schedule\",\"sampledMs\":"<<r.headingProbe.sampledMs<<",\"thread\":"<<r.headingProbe.thread<<",\"visits\":"<<r.headingProbe.visits
         <<",\"bindingValid\":"<<(r.headingProbe.bindingValid?"true":"false")<<",\"owned\":"<<(r.headingProbe.owned?"true":"false")
         <<",\"requestValid\":"<<(r.headingProbe.requestValid?"true":"false")<<",\"steeringValid\":"<<(r.headingProbe.steeringValid?"true":"false")<<",\"actionValid\":"<<(r.headingProbe.actionValid?"true":"false")
         <<",\"requestType\":"<<r.headingProbe.requestType<<",\"requestState\":"<<r.headingProbe.requestState<<",\"requestYaw\":"<<r.headingProbe.requestYaw<<",\"request34\":"<<r.headingProbe.request34
         <<",\"steeringYaw\":"<<r.headingProbe.steeringYaw<<",\"steeringRemaining\":"<<r.headingProbe.steeringRemaining<<",\"steering8\":"<<r.headingProbe.steering8<<",\"steeringFacing\":"<<r.headingProbe.steeringFacing<<",\"actionType\":"<<r.headingProbe.actionType<<'}'
         <<",\"sourceVelocity\":["<<r.sourceVelocity[0]<<','<<r.sourceVelocity[1]<<','<<r.sourceVelocity[2]<<"],\"appliedVelocity\":["<<r.appliedVelocity[0]<<','<<r.appliedVelocity[1]<<','<<r.appliedVelocity[2]<<']'
         <<",\"submitted\":"<<r.submitted<<",\"calls\":"<<r.corrected<<",\"corrected\":"<<r.corrected<<",\"correctionVerified\":"<<r.correctionVerified
         <<",\"stops\":"<<r.stops<<",\"releases\":"<<r.releases<<",\"errors\":"<<r.errors<<",\"abandoned\":"<<r.abandoned
         <<",\"hidden\":"<<(r.hidden?"true":"false")<<",\"visibilityApplied\":"<<r.visibilityApplied
         <<",\"hiddenExits\":"<<r.hiddenExits<<",\"hides\":"<<r.hides<<",\"nativeHides\":"<<r.nativeHides<<",\"landedOffTarget\":"<<r.landedOffTarget<<",\"landingRetries\":"<<r.landingRetries<<",\"rebaselines\":"<<r.rebaselines
         <<",\"characterHides\":"<<r.characterHides<<",\"characterShows\":"<<r.characterShows<<",\"hiddenFollowResets\":"<<r.hiddenFollowResets
         <<",\"action18Aligns\":"<<r.action18Aligns<<",\"gravityOff\":"<<(r.gravityOff?"true":"false")
         <<",\"pairedAligns\":"<<r.pairedAligns<<",\"pairedInPlace\":"<<r.pairedInPlace
         <<",\"root\":["<<r.root[0]<<','<<r.root[1]<<','<<r.root[2]<<"],\"physics\":["<<r.physics[0]<<','<<r.physics[1]<<','<<r.physics[2]
         <<"],\"target\":["<<r.target[0]<<','<<r.target[1]<<','<<r.target[2]<<"],\"targetRoot\":["<<r.target[0]<<','<<r.target[1]<<','<<r.target[2]<<"],\"error\":"<<r.error<<",\"rootPhysicsError\":"<<r.rootPhysicsError<<'}';
    }o<<"]}";return o.str();
}
}
