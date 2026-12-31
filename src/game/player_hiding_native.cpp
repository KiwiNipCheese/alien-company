#include "game/world_animation.h"
#include "game/after_kill.h"
#include "game/burning.h"
#include "game/full_player_traversal.h"
#include "game/fresh_checkpoint.h"
#include "game/player_hiding_native.h"
#include "game/hiding_drag.h"
#include "game/copy_camera_gate.h"
#include "game/copy_hidden.h"
#include "game/story_triggers.h"
#include "net/session_timeouts.h"
#include "net/frame_window.h"
#include "game/private_hiding_graph.h"
#include "game/player_hiding_kill_native.h"
#include "game/native_health_sync.h"
#include "game/full_player_copy.h"
#include "game/player_hiding_match.h"
#include "game/full_player_audio.h"
#include "game/locker_presentation.h"
#include "game/device_stages.h"
#include "game/container_doors.h"
#include "game/device_screens.h"
#include "game/container_doors.h"
#include "game/vent_ambush.h"
#include "core/config.h"
#include "game/full_player_identity.h"
#include "game/character_spawn.h"
#include "game/npc_position_native.h"
#include "game/npc_replica_ai.h"
#include "game/alien_replica_owner.h"
#include "game/alien_perception.h"
#include "game/door_binding.h"
#include "game/scene_relay.h"
#include "game/beat_relay.h"
#include "game/ending.h"
#include "game/spectate.h"
#include "game/movie_relay.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/twin.h"
#include "net/hiding_search_wire.h"
#include <windows.h>
#include <intrin.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <algorithm>
using namespace aimp::session_timeouts;

namespace aimp {namespace {
uintptr_t image=0;bool attempted=false,installed=false;
PlayerHidingNativeSnapshot snapshot;
using Assign=void*(__thiscall*)(void*,const void*);
using Typed=bool(__thiscall*)(void*,void*,void*);
using Build=void(__thiscall*)(void*,const void*,const void*,bool,const void*);
using Output=void(__thiscall*)(void*,void*,const void*,void*,double,uint32_t);
Typed commandCallbackOriginal=nullptr;
using Cinematic=void(__thiscall*)(void*,void*);Cinematic cinematicStartOriginal=nullptr,cinematicStopOriginal=nullptr;
Typed startOriginal=nullptr,flagsOriginal=nullptr,invisibleOriginal=nullptr,visibleOriginal=nullptr,nearestOriginal=nullptr;
Build buildOriginal=nullptr;Output outputOriginal=nullptr;
bool Copy(uintptr_t p,void* o,size_t n){if(!p)return false;__try{std::memcpy(o,reinterpret_cast<void*>(p),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t p,uint32_t* v){return p&&Copy(p,v,4);}uint32_t Word(uintptr_t p){uint32_t v=0;Read(p,&v);return v;}
uint8_t Byte(uintptr_t p){uint8_t b=0;Copy(p,&b,1);return b;}
struct Execution {CRITICAL_SECTION* section=nullptr;Execution(){if(!image||!Word(image+0x134EF40))return;
    const auto manager=Word(image+0x134EF40);auto* c=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(c);if(Word(image+0x134EF40)!=manager){LeaveCriticalSection(c);return;}section=c;}
    ~Execution(){if(section)LeaveCriticalSection(section);}};
struct Identity {uintptr_t body=0,local=0,profile=0,link=0,manager=0;uint32_t id=0,localId=0,generation=0;};
Identity identity;
FullPlayerNativeContext graphOwner;
PlayerHidingState desired,applied;
uint32_t admittedAt=0,submittedAt=0,holdToken=0,stopAt=0;bool stopping=false,stopSent=false,stopCallback=false;
private_hiding_graph::Lease graphLease;
bool graphClosing=false,graphReferencesReleased=false;
uintptr_t graph=0,branch=0,command=0,trigger=0,actorHandle=0,request=0;
uint32_t graphGeneration=0,requestPair[4]{},requestIncarnation=0,slotIncarnation[2]{};bool graphAttempted=false;
PlayerHidingPhase commandPhase=PlayerHidingPhase::Outside;uint32_t commandBranch=0;
struct Source {bool enabled=false,overflow=false;uint32_t generation=0,id=0,revision=0,observed=0;
    uintptr_t body=0,parent=0,request=0,command=0,commandHandle=0,manager=0;
    uintptr_t profile=0,link=0,world=0,pool=0;uint32_t leaf=0,actorParent=0;
    uint32_t requestPair[4]{};PlayerHidingState current,rows[64]{};unsigned head=0,count=0;};
Source source;
struct Starting {bool local=false;uintptr_t body=0,entity=0,handle=0;int index=-1;PlayerHidingPhase phase=PlayerHidingPhase::Outside;};
// The local player's newest hiding command, kept whether or not a source is
// recording: a peer that joins while we hide (a rejoin) needs our spot, which
// only the command's start reveals (Observe sees the flags, never the spot).
struct LocalHideMemo {bool valid=false,hasIdle=false;uint32_t generation=0,requestPair[4]{};
    uintptr_t body=0,parent=0,request=0,command=0,commandHandle=0;PlayerHidingState enter,idle;};
LocalHideMemo localMemo;
bool restorePending=false;
// The started command's branch (High/LowMoFo) tells cupboard from trolley, its anchored world marker selects the spot. Evidence order:
// a marker entity of that cupboard at exactly the anchor, else the anchor at its owner's authored offset, else (unverified) the nearest
// owner of that kind, else the place is told as unlisted. The transmitted matrix is the exact anchor of every listed one.
struct DetachedMatch {uint32_t generation=0,branchId=0,instanceId=0;uintptr_t branch=0;float marker[3]{};
    int index=-1;unsigned candidates=0,exact=0,offset=0;const char* method="none";
    struct Closest {int index=-1;float distance=-1,sibling=-1,local[3]{};} closest[3];};
DetachedMatch detached;
// starting.index of a hiding command whose cupboard the catalogue does not know (player_hiding_catalog::Unlisted).
constexpr int kUnlisted=-2;
uint32_t hiddenSince=0,unlistedSeen=0;
thread_local Starting starting;
thread_local bool nativeApplying=false;
hiding_drag::After dragged;std::atomic<uint32_t> passedLate{0};
// Twin only (twin-hiding-drag:<n>): 1 = a state from inside waits when a drag-out begins, 2 = none does and "he is out" comes first, 4 = as before the repair, 8 = the finished
// drag-out keeps the copy's command place until it is shown outside, as it does by chance: no cupboard animation can begin there.
std::atomic<int> dragLever{0};bool placeTaken=false;
bool killSuspended=false,sourceKillSuspended=false,sourceStopSent=false,sourceStopCallback=false;
uint32_t sourceStopAt=0;
bool recoverable=false;uint32_t retireAt=0;
constexpr uint32_t kEarlierPressesMs=1000;uint32_t lateFor=0;
// The copy's hiding command names this machine's own player as its actor, because the level gives the copy no script identity, and is sent
// to the copy's processor (full_player_traversal.h CopyBegin). 0: the command names the copy itself. `borrowed`: such a command was started
// from the private graph in this lifetime. Its outputs carry the own player, so none of them may run.
uintptr_t redirectProcessor=0;bool borrowed=false;
bool HidingLeaf(uint32_t leaf){return leaf==player_hiding_catalog::Enter||leaf==player_hiding_catalog::Idle||leaf==player_hiding_catalog::Exit;}
// The partner's cupboard on this machine (locker_presentation.h).
struct Locker {PlayerHidingPhase phase=PlayerHidingPhase::Outside;uint32_t torn=0,plays=0,own=0,refused=0,dropped=0,posted=0,silent=0,asked=0,muteUntil=0,lastEvent=0;float metres=-1;int spot=-1;uintptr_t node=0;
    uint32_t control=0xFFFFFFFFu,clothes=0;locker_presentation::Progress door;const char* last="idle";locker_presentation::Sounds sounds;
    uintptr_t leafIn=0;uint32_t leaf=0,leafAt=0;std::string leafRows;};
Locker locker;
// The cupboard this machine's own player uses, for the comparison (twin status), and what reached the door monitors here.
struct OwnDoor {int spot=-1;PlayerHidingPhase phase=PlayerHidingPhase::Outside;locker_presentation::Progress door;} ownDoor;
uint32_t monitorOutputs=0,monitorDropped=0;thread_local unsigned privateOutput=0;
constexpr uint32_t kRetireGraceMs=8000;   // a clean-up that has not worked by then is given up: the copy must not stay held
void Release(uintptr_t& h,bool message=false){if(!h)return;uintptr_t zero=0;
    reinterpret_cast<Assign>(image+(message?0xAA130:0x673C0))(&h,&zero);}
uintptr_t Entity(uintptr_t handle){return Word(handle+12);}
bool Private(uintptr_t entity){return private_hiding_graph::RetainedEntity(graphLease,entity);}
// Live TECH_COMMS hiding: every authored cupboard/trolley shares ONE native
// Hiding_logic composite instance (type 89BAE737) without a level parent link.
// Its GlobalPosition "HidingPosHigh"/"HidingPosLow" on_changed -> SetPosition
// writes the used spot's anchor into the High/LowMoFo branch position, then
// triggers Get_in. 4C2900 reads that detached branch as identity; its child
// commands (and setters) report the anchored world transform.
bool DetachedBranch(uintptr_t branch){
    const auto allocation=branch?Word(branch+8):0,instance=allocation?Word(allocation+12):0;
    return branch&&Word(branch)==image+0xFE1D2C&&instance&&Word(instance)==image+0xFE1D2C&&!Word(instance+8)&&
        Word(instance+0x10)==0x89BAE737u;
}
bool Exact(bool alive=false){FullPlayerNativeContext c;return identity.body&&identity.generation==CharacterSpawnGeneration()&&Word(image+0x134EF40)==identity.manager&&
    FullPlayerCopyContext(c,alive)&&c.body==identity.body&&c.id==identity.id&&c.local==identity.local&&c.localId==identity.localId&&
    c.generation==identity.generation&&Word(c.body+0x64)==identity.profile&&Word(c.body+0x7C8)==identity.link;}
bool ReceiverCurrent(){const auto r=FullPlayerRemoteGetSnapshot();
    const bool terminal=r.restartRequired&&!std::strcmp(r.reason,"player_death_restart_required")&&NativePlayerHealthTerminalDrainActive()&&
        (snapshot.terminalRetired||PlayerHidingKillNativeOwnsVictim(identity.body)||
        (applied.phase==PlayerHidingPhase::Outside&&desired.phase==PlayerHidingPhase::Outside));
    return Exact()&&snapshot.armed&&!snapshot.failed&&!snapshot.retiring&&r.bound&&r.verified&&
        (terminal||(r.active&&!r.restartRequired&&!r.inputRevoked))&&r.peerId==snapshot.peer&&r.epoch==snapshot.epoch&&r.generation==snapshot.generation;}

// One line when the partner gets into a hiding place here and one when it leaves: how it was shown.
PlayerHidingState shown;
void LogShown(const char* how){const bool out=desired.phase==PlayerHidingPhase::Outside;
    if(out?shown.phase==PlayerHidingPhase::Outside:shown.phase!=PlayerHidingPhase::Outside)return;
    AIMP_INFO("player hiding: the partner %s a hiding place: %s; %s",out?"left":"entered",PlayerHidingPlace(out?shown:desired,false).c_str(),how);
    shown=out?PlayerHidingState{}:desired;}
void Fail(const char* reason){if(!snapshot.failed&&snapshot.pending){char how[160];_snprintf_s(how,sizeof(how),_TRUNCATE,"not applied: %s",reason);LogShown(how);}
    if(!snapshot.failed)AIMP_WARN("hiding native: receiver failed: %s (phase %u revision %u)",reason,unsigned(desired.phase),desired.revision);
    snapshot.failed=true;snapshot.pending=false;snapshot.retiring=true;snapshot.reason=reason;
    if(!recoverable)FullPlayerRemoteScriptedFailure();}
uint32_t Flags(uintptr_t body){uint32_t flags=0;for(unsigned bit:{13u,14u,21u,31u})if(Byte(body+0x423C+bit))flags|=1u<<bit;return flags;}
bool SourceLifetime(){uint32_t leaf=0,parent=0;return source.generation==CharacterSpawnGeneration()&&source.manager&&source.world&&source.pool&&
    Word(image+0x134EF40)==source.manager&&Word(image+0x12F0C88)==source.world&&Word(image+0x134EF3C)==source.pool&&source.body&&
    npc_position_native::NativePlayer(image,Read)==source.body&&Word(source.body+0x50)==source.id&&
    Word(source.body)==image+0xEF5D80&&source.profile&&source.link&&
    Word(source.body+0x64)==source.profile&&Word(source.body+0x7C8)==source.link&&
    Read(source.body+0x54,&leaf)&&Read(source.body+0x58,&parent)&&leaf==source.leaf&&parent==source.actorParent;}
bool SourceExact(){return source.enabled&&SourceLifetime();}
bool Child(uintptr_t parent,uint32_t id,uintptr_t& out);
uint8_t Variant(uintptr_t parentHandle){uintptr_t h=0;if(!parentHandle||!Child(parentHandle,0x850C6DFF,h))return 0;
    const auto e=Entity(h);uint8_t result=0;if(Word(e+0x14)==image+0xE7FD40){using Get=int(__thiscall*)(void*,void*);
        const auto v=reinterpret_cast<Get>(image+0x123C80)(reinterpret_cast<void*>(e+0x14),&h);if(v>=0&&v<4)result=uint8_t(v+1);}Release(h);return result;}
// A VariableBool (interface EA1748 at +14, value byte +20) of the hiding branch.
bool BranchBool(uintptr_t parentHandle,uint32_t id){uintptr_t h=0;if(!parentHandle||!Child(parentHandle,id,h))return false;
    const auto e=Entity(h);const bool v=Word(e+0x14)==image+0xEA1748&&Byte(e+0x20)!=0;Release(h);return v;}
// The own player's authored verdicts the kill volume gates on (PlayerHidingState::seen/motionTracker).
void Verdicts(uintptr_t parentHandle,PlayerHidingState& s){s.seen=BranchBool(parentHandle,0x2D88A3AF);s.motionTracker=BranchBool(parentHandle,0x231C1C27);}
void Publish(PlayerHidingState next){if(!SourceExact()||source.overflow)return;
    if(next.phase==PlayerHidingPhase::Outside){next.path={};next.alienVariant=0;next.flags=0;next.invisible=false;next.nearestValid=false;next.seen=next.motionTracker=false;
        std::memset(next.matrix,0,sizeof(next.matrix));std::memset(next.nearest,0,sizeof(next.nearest));}
    auto comparable=next;comparable.revision=source.current.revision;comparable.sourceMs=source.current.sourceMs;
    comparable.afterTransitionRevision=source.current.afterTransitionRevision;
    if(source.current.revision&&PlayerHidingStateSame(source.current,comparable))return;
    if(source.count==64||source.revision==UINT32_MAX){source.overflow=true;return;}
    next.revision=++source.revision;next.sourceMs=GetTickCount();next.afterTransitionRevision=source.revision==1&&next.phase==PlayerHidingPhase::Outside?0:FullPlayerSourceTransitionRevision();
    if(!PlayerHidingStateValid(next)){source.overflow=true;return;}
    source.current=next;source.rows[(source.head+source.count)%64]=next;++source.count;snapshot.sourceRevision=next.revision;
}
// The local player is still inside the command the memo recorded.
bool MemoCurrent(){const auto& m=localMemo;if(!m.valid||m.generation!=CharacterSpawnGeneration()||!m.body||m.body!=source.body||
        !Flags(m.body)||!Byte(m.body+0x2D9)||(Word(m.body+0x3570)!=m.request&&Word(m.body+0x3574)!=m.request)||
        Word(m.request)!=image+0xEB1788||Word(m.request+0x28)!=7)return false;
    uint32_t pairs[4]{};return Copy(m.request+0x34,pairs,sizeof(pairs))&&!std::memcmp(pairs,m.requestPair,sizeof(pairs));}
// A source begun while the local player already hides publishes the protocol's
// baseline (revision 1 Outside) and takes over the remembered command; the
// remembered Enter/Idle follow once the peer acknowledged that baseline
// (PlayerHidingNativeSourceRestore, called by the hiding channel).
void RestoreHidden(){
    if(!SourceExact()||source.current.revision||source.count||restorePending||!MemoCurrent())return;
    const auto& m=localMemo;source.parent=m.parent;source.request=m.request;source.command=m.command;source.commandHandle=m.commandHandle;
    std::memcpy(source.requestPair,m.requestPair,sizeof(source.requestPair));sourceStopSent=sourceStopCallback=false;sourceStopAt=0;
    PlayerHidingState outside;outside.phase=PlayerHidingPhase::Outside;Publish(outside);
    restorePending=source.current.revision==1;
    if(restorePending)AIMP_INFO("player hiding: the local player already hides (spot path %u nodes, %s); baseline Outside, its enter/idle follow the peer's ack",
        unsigned(m.enter.path.count),m.hasIdle?"idle":"entering");
}
// "Hidden, here": the player's own place and facing, upright.
void Here(uintptr_t body,float m[12]){float root[3]{},yaw=0;Copy(body+0x70,root,sizeof(root));Copy(body+0x174,&yaw,sizeof(yaw));if(!std::isfinite(yaw))yaw=0;
    for(float& v:root)if(!std::isfinite(v)||std::fabs(v)>100000.f)v=0;
    const float c=std::cos(yaw),s=std::sin(yaw);const float here[12]={c,0,s,root[0],0,1,0,root[1],-s,0,c,root[2]};std::memcpy(m,here,sizeof(here));}
constexpr uint32_t kUnseenHidingMs=1000;
void PublishUnlisted(uint32_t flags){
    PlayerHidingState next;next.path=player_hiding_catalog::Unlisted();next.phase=PlayerHidingPhase::Enter;next.flags=flags;next.invisible=true;
    Here(source.body,next.matrix);source.request=source.parent=source.command=0;++unlistedSeen;
    AIMP_WARN("player hiding: hidden natively and no hiding command seen; told as hidden here (%.2f, %.2f, %.2f)",next.matrix[3],next.matrix[7],next.matrix[11]);
    Publish(next);}
void Observe(){if(!SourceExact())return;PlayerHidingState next=source.current;
    const auto flags=Flags(source.body);const bool invisible=Byte(source.body+0x2D9)!=0;
    // Natively hidden (flag, invisible, the hiding action) and no command of it was seen: still told, after a moment. Not while a peer that
    // came later is about to be told the remembered place, and not in a drag-out (the same action, still hidden at first).
    const bool unseen=next.revision&&next.phase==PlayerHidingPhase::Outside&&invisible&&(flags&(1u<<13))&&Word(Word(source.body+0x36C))==image+0xEADB58&&
        !restorePending&&!MemoCurrent()&&!sourceKillSuspended&&!PlayerHidingKillNativeOwnsVictim(source.body)&&!(twin::Active()&&Config::Get().debugHidingTold==2);
    if(!unseen)hiddenSince=0;
    if(!flags&&!invisible&&(!source.request||(Word(source.body+0x3570)!=source.request&&Word(source.body+0x3574)!=source.request))){
        next={};next.phase=PlayerHidingPhase::Outside;source.request=source.parent=source.command=0;Publish(next);
    }else if(next.phase!=PlayerHidingPhase::Outside&&player_hiding_catalog::IsUnlisted(next.path)){
        next.flags=flags;next.invisible=invisible;if(next.phase==PlayerHidingPhase::Enter&&!source.command)next.phase=PlayerHidingPhase::Idle;Publish(next);
    }else if(unseen){
        const auto now=GetTickCount();if(!hiddenSince)hiddenSince=now?now:1;
        else if(now-hiddenSince>=kUnseenHidingMs){hiddenSince=0;PublishUnlisted(flags);}
    }else if(next.phase!=PlayerHidingPhase::Outside&&source.parent){next.flags=flags;next.invisible=invisible;next.alienVariant=Variant(Word(source.command+8));
        Verdicts(Word(source.command+8),next);Publish(next);}
    bool commandCurrent=source.current.phase==PlayerHidingPhase::Outside||PlayerHidingKillNativeOwnsVictim(source.body);
    if((source.request==source.body+0x3580||source.request==source.body+0x36D0)&&Word(source.request)==image+0xEB1788&&Word(source.request+0x28)==7){uint32_t pairs[4]{};
        commandCurrent=Copy(source.request+0x34,pairs,sizeof(pairs))&&!std::memcmp(pairs,source.requestPair,sizeof(pairs))&&
            (Word(source.body+0x3570)==source.request||Word(source.body+0x3574)==source.request);}
    if(!commandCurrent&&player_hiding_catalog::IsUnlisted(source.current.path)&&flags)commandCurrent=true;
    if(source.current.revision&&commandCurrent){source.observed=GetTickCount();snapshot.sourceObservedMs=source.observed;}
}
uintptr_t BoundBody(void* message){uintptr_t handle=0;const auto triggerObject=Word(reinterpret_cast<uintptr_t>(message));if(!triggerObject)return 0;
    using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*);reinterpret_cast<Resolve>(image+0x5263A0)(reinterpret_cast<void*>(triggerObject),&handle);
    using Body=uintptr_t(__cdecl*)(void*);const auto body=reinterpret_cast<Body>(image+0x4B4810)(&handle);Release(handle);return body;}
int DetachedSpot(uintptr_t entity,uint32_t leaf);
int SpotNode(void* self,void* handle,uint32_t leaf,uint32_t offset);
int SourceNode(void* self,void* handle,void* message,uint32_t leaf,uint32_t offset){
    if(!SourceExact()||BoundBody(message)!=source.body)return -1;return SpotNode(self,handle,leaf,offset);
}
int SpotNode(void* self,void* handle,uint32_t leaf,uint32_t offset){
    const auto allocation=Word(reinterpret_cast<uintptr_t>(handle)),entity=Entity(allocation);
    if(!entity||reinterpret_cast<uintptr_t>(self)!=entity+offset)return -1;entity_path::Path path;
    // The live hiding logic is one shared native instance without a level
    // parent link; its exact authored spot is then resolved by DetachedSpot.
    if(!entity_path::Capture(entity,Read,path))return DetachedSpot(entity,leaf);return player_hiding_catalog::Parent(path,leaf);
}
// Twin diagnostics: the last authored commands started on the local player,
// on the remote copy (copy: traversal measurements, full_player_torch notes)
// or any hiding Enter/Idle/Exit, their catalog spot or -2 for a detached chain.
struct StartProbe {uint32_t at=0,leaf=0,count=0,ids[12]{};int index=-1;bool bound=false,copy=false;};
StartProbe startProbes[6];unsigned startProbeCount=0;
void ProbeStart(void* message,uintptr_t entity,uint32_t leaf,int index){
    if(!twin::Active()||!entity||!source.body)return;
    const auto boundBody=BoundBody(message);
    FullPlayerNativeContext copyContext;const uintptr_t copy=FullPlayerCopyContext(copyContext,false)?copyContext.body:0;
    const bool bound=boundBody==source.body,onCopy=copy&&boundBody==copy;
    const bool hidingLeaf=leaf==player_hiding_catalog::Enter||leaf==player_hiding_catalog::Idle||leaf==player_hiding_catalog::Exit;
    if(!bound&&!onCopy&&!hidingLeaf)return;
    StartProbe p;p.at=GetTickCount();p.leaf=leaf;p.bound=bound;p.copy=onCopy;p.index=index;
    entity_path::Path path;if(entity_path::Capture(entity,Read,path)){p.count=path.count;for(unsigned i=0;i<path.count&&i<12;++i)p.ids[i]=path.ids[i];}
    else{uintptr_t at=entity;while(at&&p.count<12){p.ids[p.count++]=Word(at+12);const auto parent=Word(at+8);at=parent?Word(parent+12):0;}}
    startProbes[startProbeCount++%6]=p;
}
bool __fastcall Start(void* self,void*,void* handle,void* message){Execution e;
    const auto entity=Entity(Word(reinterpret_cast<uintptr_t>(handle))),leaf=Word(entity+12);
    // The replica gate discards a client script start on a replica NPC. A command
    // of the hiding kill's private graph is the host's applied HKL1 kill (only
    // its StartCommand starts those leaves), so the replica Alien must take it.
    bool held=false;if(e.section&&!PlayerHidingKillNativePrivate(entity)&&NpcReplicaBootstrapScriptStart(self,handle,message,held))return held;
    if(e.section&&!FullPlayerTraversalStartingCopy()&&FullPlayerTraversalDropsSceneStart(leaf,BoundBody(message)))return true;
    Starting previous=starting;starting={};
    const bool forCopy=FullPlayerTraversalStartingCopy();     // it may name the own player; it is never the own player's
    const auto phase=forCopy?PlayerHidingPhase::Outside:leaf==player_hiding_catalog::Enter?PlayerHidingPhase::Enter:leaf==player_hiding_catalog::Idle?PlayerHidingPhase::Idle:
        leaf==player_hiding_catalog::Exit?PlayerHidingPhase::Exit:PlayerHidingPhase::Outside;
    int index=-1;
    if(e.section&&phase!=PlayerHidingPhase::Outside&&Word(entity+0x20)==image+0xE34960){
        index=SourceNode(self,handle,message,leaf,0x20);
        // Our own player's hiding command is never dropped because its cupboard is not in the catalogue.
        if(index<0&&SourceExact()&&BoundBody(message)==source.body)index=kUnlisted;
        if(index!=-1&&twin::Active()&&Config::Get().debugHidingTold)index=Config::Get().debugHidingTold==2?-1:kUnlisted;
        if(index!=-1)starting={true,source.body,entity,Word(reinterpret_cast<uintptr_t>(handle)),index,phase};
        // No source recording (no peer, or between admissions): remember the local player's spot anyway.
        else if(!SourceExact()){const auto bound=BoundBody(message);
            if(bound&&bound==npc_position_native::NativePlayer(image,Read)){if((index=SpotNode(self,handle,leaf,0x20))<0)index=kUnlisted;
                starting={true,bound,entity,Word(reinterpret_cast<uintptr_t>(handle)),index,phase};}}}
    if(e.section)ProbeStart(message,entity,leaf,index);
    if(e.section&&!forCopy)FullPlayerTraversalSourceStarted(image,entity,BoundBody(message));
    const bool result=startOriginal(self,handle,message);
    if(e.section&&entity&&!forCopy)PlayerHidingKillNativeStarted(entity,Word(reinterpret_cast<uintptr_t>(handle)),Word(reinterpret_cast<uintptr_t>(message)),BoundBody(message));
    starting=previous;return result;
}
void __fastcall BuildCommand(void* self,void*,const void* participant,const void* callback,bool option,const void* description){
    Execution e;
    buildOriginal(self,participant,callback,option,description);
    if(!e.section)return;
    if(reinterpret_cast<uintptr_t>(self)==identity.body+0x3570&&identity.body){
        const auto made=Word(identity.body+0x3574);const int slot=made==identity.body+0x3580?0:made==identity.body+0x36D0?1:-1;
        if(slot>=0)++slotIncarnation[slot];
    }
    if(!starting.local||reinterpret_cast<uintptr_t>(self)!=starting.body+0x3570)return;
    const auto made=Word(starting.body+0x3574);if((made!=starting.body+0x3580&&made!=starting.body+0x36D0)||Word(made)!=image+0xEB1788||Word(made+0x28)!=7)return;
    PlayerHidingState next;next.path=starting.index>=0?player_hiding_catalog::Paths()[starting.index]:player_hiding_catalog::Unlisted();next.phase=starting.phase;
    const auto parent=Entity(Word(starting.entity+8));
    // A detached shared branch reads as identity through 4C2900; its children
    // carry the spot anchor its SetPosition wrote (Hiding_logic GlobalPosition).
    using Matrix=float*(__thiscall*)(void*,float*);
    reinterpret_cast<Matrix>(image+0x4C2900)(reinterpret_cast<void*>(DetachedBranch(parent)?starting.entity:parent),next.matrix);
    next.flags=Flags(starting.body);next.invisible=Byte(starting.body+0x2D9)!=0;next.alienVariant=Variant(Word(starting.entity+8));
    Verdicts(Word(starting.entity+8),next);
    const bool recording=SourceExact()&&starting.body==source.body;
    if(starting.index<0){Here(starting.body,next.matrix);next.alienVariant=0;next.seen=next.motionTracker=false;
        if(next.phase==PlayerHidingPhase::Enter){++unlistedSeen;
            AIMP_WARN("player hiding: no catalogue place for this cupboard (branch %08X, shared by %08X, marker %.2f, %.2f, %.2f); told as hidden here",
                Word(parent+12),Word(Entity(Word(parent+8))+12),detached.marker[0],detached.marker[1],detached.marker[2]);}}
    // One place from the first command to the last, whatever a later one's own lookup says: the states of one use must follow each other.
    if(recording&&next.phase!=PlayerHidingPhase::Enter&&source.current.phase!=PlayerHidingPhase::Outside&&
       !player_hiding_catalog::Same(next.path,source.current.path)){next.path=source.current.path;std::memcpy(next.matrix,source.current.matrix,sizeof(next.matrix));}
    if(recording&&next.phase==source.current.phase&&player_hiding_catalog::IsUnlisted(next.path))std::memcpy(next.matrix,source.current.matrix,sizeof(next.matrix));
    if(recording){next.nearestValid=source.current.nearestValid;std::memcpy(next.nearest,source.current.nearest,sizeof(next.nearest));}
    if(next.phase==PlayerHidingPhase::Idle&&localMemo.valid&&localMemo.body==starting.body&&!player_hiding_catalog::Same(next.path,localMemo.enter.path)){
        next.path=localMemo.enter.path;std::memcpy(next.matrix,localMemo.enter.matrix,sizeof(next.matrix));}
    if(next.phase==PlayerHidingPhase::Exit)localMemo={};
    else{if(next.phase==PlayerHidingPhase::Enter||!localMemo.valid||localMemo.body!=starting.body){localMemo={};localMemo.enter=next;localMemo.enter.phase=PlayerHidingPhase::Enter;}
        if(next.phase==PlayerHidingPhase::Idle){localMemo.idle=next;localMemo.hasIdle=true;}
        localMemo.valid=true;localMemo.generation=CharacterSpawnGeneration();localMemo.body=starting.body;localMemo.parent=parent;
        localMemo.request=made;localMemo.command=starting.entity;localMemo.commandHandle=starting.handle;Copy(made+0x34,localMemo.requestPair,sizeof(localMemo.requestPair));}
    if(!recording){if(next.phase!=PlayerHidingPhase::Idle)AIMP_INFO("player hiding: own player %s a hiding place: %s; not sent (no partner admitted)",
            next.phase==PlayerHidingPhase::Exit?"leaves":"enters",PlayerHidingPlace(next,true).c_str());return;}
    if(starting.index==locker.spot)locker.muteUntil=0;       // the own player takes that very cupboard: its door is its own again
    source.parent=parent;source.request=made;source.command=starting.entity;source.commandHandle=starting.handle;sourceStopSent=sourceStopCallback=false;sourceStopAt=0;Copy(made+0x34,source.requestPair,sizeof(source.requestPair));
    if(source.current.revision&&source.current.phase==PlayerHidingPhase::Outside&&next.phase!=PlayerHidingPhase::Enter){
        // The recorder began while its player was stepping in (a partner joining at that moment): the peer has "outside", and only an enter
        // follows that. The remembered enter and idle go out by themselves once it has the baseline (restorePending); else the enter goes first.
        if(restorePending||next.phase==PlayerHidingPhase::Exit)return;
        auto enter=next;enter.phase=PlayerHidingPhase::Enter;Publish(enter);}
    Publish(next);
}
bool __fastcall CommandCallback(void* self,void*,void* handle,void* message){Execution e;
    const auto object=Word(reinterpret_cast<uintptr_t>(message)),event=Word(object+0x20);
    const bool own=e.section&&command&&Word(reinterpret_cast<uintptr_t>(handle))==command&&
        reinterpret_cast<uintptr_t>(self)==Entity(command)+0x20&&Private(Entity(command))&&Exact()&&BoundBody(message)==(redirectProcessor?identity.local:identity.body);
    const auto callbackEntity=Entity(Word(reinterpret_cast<uintptr_t>(handle)));const auto callbackBody=e.section?BoundBody(message):0;
    const bool result=commandCallbackOriginal(self,handle,message);
    if(e.section){PlayerHidingKillNativeCallback(callbackEntity,callbackBody,event);
        if(callbackEntity==source.command&&callbackBody==source.body&&(event&0x100000)&&(uint16_t(event)==4||uint16_t(event)==9))sourceStopCallback=true;}
    if(own&&(event&0x100000)&&(uint16_t(event)==4||uint16_t(event)==9))stopCallback=true;
    return result;
}
void __fastcall CinematicStart(void* self,void*,void* handle){Execution e;
    if(e.section&&(Private(Entity(Word(reinterpret_cast<uintptr_t>(handle))))||PlayerHidingKillNativePrivate(Entity(Word(reinterpret_cast<uintptr_t>(handle))))))return;
    cinematicStartOriginal(self,handle);
}
void __fastcall CinematicStop(void* self,void*,void* handle){Execution e;
    if(e.section&&(Private(Entity(Word(reinterpret_cast<uintptr_t>(handle))))||PlayerHidingKillNativePrivate(Entity(Word(reinterpret_cast<uintptr_t>(handle))))))return;
    cinematicStopOriginal(self,handle);
}
bool __fastcall SetFlags(void* self,void*,void* h,void* m){Execution e;int index=-1;
    for(const auto f:player_hiding_catalog::Flags)if((index=SourceNode(self,h,m,f.leaf,0x14))>=0)break;
    const bool result=flagsOriginal(self,h,m);if(e.section&&index>=0)Observe();return result;}
bool __fastcall SetInvisible(void* self,void*,void* h,void* m){Execution e;const int i=SourceNode(self,h,m,player_hiding_catalog::Invisible,0x14);
    const bool r=invisibleOriginal(self,h,m);if(e.section&&i>=0)Observe();return r;}
bool __fastcall SetVisible(void* self,void*,void* h,void* m){Execution e;const int i=SourceNode(self,h,m,player_hiding_catalog::Invisible,0x14);
    const bool r=visibleOriginal(self,h,m);if(e.section&&i>=0)Observe();return r;}
bool __fastcall SetNearest(void* self,void*,void* h,void* m){Execution e;const int i=SourceNode(self,h,m,player_hiding_catalog::Nearest,0x14);
    const bool result=nearestOriginal(self,h,m);if(e.section&&i>=0&&source.current.phase!=PlayerHidingPhase::Outside){
        auto next=source.current;next.nearestValid=Copy(image+0x12B18A8,next.nearest,sizeof(next.nearest));Publish(next);}return result;}
// Locker-search QTE relay, client side (PlayerHidingNativeSearchRelay). The
// own branch's TriggerSimple outputs (interface E61EB8 at +14, "triggered"
// 0FF02876) and LogicDelay EndOfSearchJob (interface E74708, trigger vt+284).
namespace sw=hiding_search_wire;
constexpr uint32_t kTriggered=0x0FF02876u,kStartedLockerSearch=0x1CB57EB8u,kEndOfSearchJob=0x8E885088u,kQteStarted=0xD6F0DD87u,
    kFailQte=0xA1DFADEBu,kWinQte=0xBE1B3AD2u,kSafeToBreathe=0xE14A8CCEu;
struct Relay {PlayerHidingSearchRelaySnapshot s;uint32_t queuedSerial=0;bool queuedEnded=false;uintptr_t searcher=0,branchEntity=0,searcherBody=0;bool pressed=false,released=false;};
Relay relay;
void RelayObserve(uintptr_t entity,const void* key){auto& s=relay.s;
    if(!s.begun||!relay.branchEntity||!key||Word(reinterpret_cast<uintptr_t>(key))!=kTriggered||Entity(Word(entity+8))!=relay.branchEntity)return;
    const uint32_t id=Word(entity+12),now=GetTickCount();const bool final=sw::Final(sw::Verdict(s.verdict));
    if(id==kQteStarted&&!s.qteMs){s.qteMs=now;if(!final){s.verdict=uint8_t(sw::Verdict::Started);s.reason="qte_started";}}
    else if(id==kSafeToBreathe&&!s.safeMs)s.safeMs=now;
    else if(!final&&(id==kFailQte||id==kWinQte)){s.verdict=uint8_t(id==kFailQte?sw::Verdict::Failed:sw::Verdict::Won);s.verdictMs=now;
        s.reason=id==kFailQte?"qte_failed":"qte_won";
        AIMP_INFO("hiding search: serial %u own breath-hold QTE %s %u ms after the search began",s.serial,id==kFailQte?"failed":"won",now-s.startedMs);}
}
// The local player's own locker search: an Alien this game simulates took the
// occupied cupboard's Combi flare of the local player's own branch, whose
// Alien_started fired StartedLockerSearch (retail, no relay). A relayed search
// (RelayFire) fires that output through the original, so every StartedLockerSearch
// seen here is native. Twin evidence (searchRelay.local) and the twin responder.
struct LocalSearch {PlayerHidingLocalSearchSnapshot s;bool pressed=false,released=false;};
LocalSearch localSearch;
void LocalObserve(uintptr_t entity,const void* key,const void* message){auto& s=localSearch.s;
    if(!key||Word(reinterpret_cast<uintptr_t>(key))!=kTriggered||!source.parent||Entity(Word(entity+8))!=source.parent||
       source.current.phase==PlayerHidingPhase::Outside)return;
    const uint32_t id=Word(entity+12),now=GetTickCount();const bool final=s.verdict==uint8_t(sw::Verdict::Won)||s.verdict==uint8_t(sw::Verdict::Failed);
    if(id==kStartedLockerSearch){
        if(s.searchMs&&s.revision==source.current.revision&&!final)return;  // CanStartQTE: once per hide
        const auto searches=s.searches+1;s={};s.searches=searches;s.revision=source.current.revision;s.searchMs=now;
        localSearch.pressed=localSearch.released=false;{const auto b=message?BoundBody(const_cast<void*>(message)):0;s.searcher=b?Word(b+0x50):0;}
        AIMP_INFO("hiding search: the own cupboard is searched natively (StartedLockerSearch, searcher id %u, hiding revision %u)",s.searcher,s.revision);return;}
    if(!s.searchMs)return;
    if(id==kQteStarted&&!s.qteMs){s.qteMs=now;if(!final)s.verdict=uint8_t(sw::Verdict::Started);}
    else if(id==kSafeToBreathe&&!s.safeMs)s.safeMs=now;
    else if(!final&&(id==kFailQte||id==kWinQte)){s.verdict=uint8_t(id==kFailQte?sw::Verdict::Failed:sw::Verdict::Won);s.verdictMs=now;
        AIMP_INFO("hiding search: own breath-hold QTE %s %u ms after the native search began",id==kFailQte?"failed":"won",now-s.searchMs);}
}
void LocalPhase(){auto& s=localSearch.s;
    // The own occupied cupboard's Combi flare as the authored draw left it (Randomise_WhetherSearchHappens:
    // 3 in 4 allow, 1 in 4 suspend; entity state +4 bit 800): 0 allowed, 1 suspended, -1 not hidden.
    {int flare=-1;const auto parentHandle=source.command?Word(source.command+8):0;uintptr_t h=0;
     if(SourceExact()&&source.current.phase==PlayerHidingPhase::Idle&&parentHandle&&Child(parentHandle,0xF795390Fu,h))flare=(Word(Entity(h)+4)&0x800)?1:0;
     Release(h);s.flare=flare;}
    if(!s.searchMs||!twin::QteHold())return;const auto now=GetTickCount();
    const bool final=s.verdict==uint8_t(sw::Verdict::Won)||s.verdict==uint8_t(sw::Verdict::Failed);
    if(s.qteMs&&!localSearch.pressed&&!final){localSearch.pressed=true;s.pressedMs=now;twin::QtePad(true,150);}
    if(localSearch.pressed&&!localSearch.released&&((s.safeMs&&now-s.safeMs>=400)||final)){localSearch.released=true;s.releasedMs=now;twin::QtePad(false);}}
void __fastcall PrivateOutput(void* self,void*,void* handle,const void* key,void* message,double delay,uint32_t argument){
    Execution e;const auto entity=Entity(Word(reinterpret_cast<uintptr_t>(handle)));
    if(AfterKillLoses(entity)||FullPlayerTraversalMuted(entity,key?Word(reinterpret_cast<uintptr_t>(key)):0))return;
    if(key&&e.section&&OwnViewOutput(entity,Word(reinterpret_cast<uintptr_t>(key))))return;
    if(key&&e.section&&StoryVentOutput(entity,Word(reinterpret_cast<uintptr_t>(key))))return;
    if(e.section&&VentAmbushOutput(entity))return;      // the host decides whether this kill was one
    if(key&&e.section&&ContainerDoorsOutput(image,entity,Word(reinterpret_cast<uintptr_t>(key))))return;      // the partner holds this loot container's door
    if(key&&e.section)DeviceScreensOutput(image,entity,Word(reinterpret_cast<uintptr_t>(key)));
    if(e.section&&entity){const auto leaf=Word(entity+12);
        if(borrowed&&HidingLeaf(leaf)&&Private(entity))return;
        if(locker.muteUntil&&entity==locker.node){if(int32_t(GetTickCount()-locker.muteUntil)<=0){++locker.dropped;return;}locker.muteUntil=0;}
        // The copy's graph raises "HidingController" too; the door that listens here is the own player's.
        if(locker_presentation::Monitor(leaf)&&key){++monitorOutputs;if(privateOutput){++monitorDropped;return;}}}
    if(key&&e.section)FullPlayerTraversalOutput(entity,Word(reinterpret_cast<uintptr_t>(key)));
    // A story beat the host decides for both machines (beat_relay.h): relayed, or dropped here.
    if(key){SpectateStationOutput(entity,Word(reinterpret_cast<uintptr_t>(key)));AfterKillOutput(entity,Word(reinterpret_cast<uintptr_t>(key)));BurningOutput(image,entity,Word(reinterpret_cast<uintptr_t>(key)));}
    if(key&&e.section&&EndingOutput(entity,Word(reinterpret_cast<uintptr_t>(key))))return;      // the campaign's last scene waits for either player's press
    if(key&&!BeatRelayOutput(entity,Word(reinterpret_cast<uintptr_t>(key)),reinterpret_cast<uintptr_t>(message)))return;
    // A host scene's camera output where the scene is not this player's (scene_relay.h): dropped.
    if(key&&SceneRelayOutput(entity,Word(reinterpret_cast<uintptr_t>(key))))return;
    if(key)MovieRelayNoteOutput(entity,Word(reinterpret_cast<uintptr_t>(key)));
    if(e.section){RelayObserve(entity,key);LocalObserve(entity,key,message);}
    if(e.section&&PlayerHidingKillNativeOutput(entity,reinterpret_cast<uintptr_t>(key),reinterpret_cast<uintptr_t>(message)))return;
    // The copy's private traversal graph only lends its CMD_PlayAnimation leaves (full_player_traversal.h).
    if(e.section&&FullPlayerTraversalPrivateOutput(entity))return;
    const bool inside=e.section&&entity&&Private(entity);if(inside)++privateOutput;
    outputOriginal(self,handle,key,message,delay,argument);
    if(inside)--privateOutput;
}

bool Child(uintptr_t parent,uint32_t id,uintptr_t& out){Release(out);using Find=uintptr_t*(__thiscall*)(void*,uintptr_t*,const uint32_t*);
    if(!parent||Word(Entity(parent))!=image+0xFE1D2C)return false;
    reinterpret_cast<Find>(image+0x561EF0)(reinterpret_cast<void*>(Entity(parent)),&out,&id);
    return out&&Entity(out)&&Word(Entity(out)+12)==id&&Word(Entity(out)+8)==parent;
}
//30FF20 constructs a native hiding-search query. Only its exact admitted
// remote participant receives private nearest-position operands; no singleton
// vector or asynchronous job is overwritten after construction.
using Search=void(__thiscall*)(void*,uint8_t);
using SearchReuse=bool(__thiscall*)(void*,const float*,const float*);
using SearchQuery=void*(__thiscall*)(void*,const float*,const float*,uint32_t);
Search searchOriginal=nullptr;SearchReuse searchReuseOriginal=nullptr;SearchQuery searchQueryOriginal=nullptr;
thread_local bool searchRemote=false;thread_local float searchPoint[3]{};
// The record's own Alien: the legacy channel's owner, or (generic NPC sync, the
// default) any Alien this host simulates (kind 1, spec+1F set). The target
// record's query 31CFD0 calls 30FF20 for a target with hiding flag 13 and a
// player recognition block (+31C+48), the copy included; without the copy's
// own nearest point it searched the host player's (12B18A8).
// Now (pull-out) any NPC this host simulates (spec+1F set, any kind): a Joe hunting the hidden
// copy otherwise closed in on the host player's nearest hiding point, never on the copy's cupboard.
bool SearchingAlien(uintptr_t observer){NpcPositionActor a;if(AlienReplicaOwnerCapture(a)&&a.body==observer)return true;
    const auto spec=observer&&Word(observer)==image+0xEF5D80?Word(observer+0x64):0;return spec&&Word(spec+4)>=1&&Byte(spec+0x1F);}
void __fastcall SearchRemote(void* self,void*,uint8_t force){Execution e;const bool previous=searchRemote;float old[3];std::memcpy(old,searchPoint,sizeof(old));searchRemote=false;
    const auto target=Word(reinterpret_cast<uintptr_t>(self)+0x42C);const auto observer=Word(reinterpret_cast<uintptr_t>(self)+8);
    const auto perception=AlienPerceptionRead();
    if(e.section&&target==identity.body&&perception.active&&SearchingAlien(observer)){
        if(!PlayerHidingNativeNearest(target,searchPoint)){searchRemote=previous;std::memcpy(searchPoint,old,sizeof(old));return;}
        searchRemote=true;++snapshot.searches;
    }
    searchOriginal(self,force);searchRemote=previous;std::memcpy(searchPoint,old,sizeof(old));
}
uintptr_t __stdcall NearestOperand(unsigned component){return searchRemote?reinterpret_cast<uintptr_t>(&searchPoint[component]):image+0x12B18A8+4*component;}
bool __fastcall SearchReuseRemote(void* self,void*,const float* from,const float* to){
    if(searchRemote&&reinterpret_cast<uintptr_t>(_ReturnAddress())==image+0x3101A1)to=searchPoint;
    return searchReuseOriginal(self,from,to);
}
void* __fastcall SearchQueryRemote(void* self,void*,const float* from,const float* to,uint32_t species){
    if(searchRemote&&reinterpret_cast<uintptr_t>(_ReturnAddress())==image+0x3101C2)to=searchPoint;
    return searchQueryOriginal(self,from,to,species);
}
#define SAVE_HIDING_OPERAND \
    __asm pushfd \
    __asm pushad \
    __asm mov ebx,esp \
    __asm sub esp,528 \
    __asm and esp,0fffffff0h \
    __asm fxsave [esp]
#define LOAD_HIDING_OPERAND(component,resume) \
    SAVE_HIDING_OPERAND \
    __asm push component \
    __asm call NearestOperand \
    __asm fxrstor [esp] \
    __asm mov esp,ebx \
    __asm movss xmm0,dword ptr [eax] \
    __asm popad \
    __asm popfd \
    __asm jmp dword ptr [resume]
uintptr_t nearestResume0=0;void* nearestTrampoline0=nullptr;
__declspec(naked) void NearestGate0(){LOAD_HIDING_OPERAND(0,nearestResume0)}
uintptr_t nearestResume1=0;void* nearestTrampoline1=nullptr;
__declspec(naked) void NearestGate1(){LOAD_HIDING_OPERAND(1,nearestResume1)}
uintptr_t nearestResume2=0;void* nearestTrampoline2=nullptr;
__declspec(naked) void NearestGate2(){LOAD_HIDING_OPERAND(2,nearestResume2)}
uintptr_t nearestResume3=0;void* nearestTrampoline3=nullptr;
__declspec(naked) void NearestGate3(){LOAD_HIDING_OPERAND(0,nearestResume3)}
uintptr_t nearestResume4=0;void* nearestTrampoline4=nullptr;
__declspec(naked) void NearestGate4(){LOAD_HIDING_OPERAND(1,nearestResume4)}
uintptr_t nearestResume5=0;void* nearestTrampoline5=nullptr;
__declspec(naked) void NearestGate5(){LOAD_HIDING_OPERAND(2,nearestResume5)}
uintptr_t nearestResume6=0;void* nearestTrampoline6=nullptr;
__declspec(naked) void NearestGate6(){LOAD_HIDING_OPERAND(0,nearestResume6)}
uintptr_t nearestResume7=0;void* nearestTrampoline7=nullptr;
__declspec(naked) void NearestGate7(){LOAD_HIDING_OPERAND(1,nearestResume7)}
uintptr_t nearestResume8=0;void* nearestTrampoline8=nullptr;
__declspec(naked) void NearestGate8(){LOAD_HIDING_OPERAND(2,nearestResume8)}
#undef SAVE_HIDING_OPERAND
#undef LOAD_HIDING_OPERAND
bool InstallSearch(){
    const uint32_t sites[]={0x30FF46,0x30FF56,0x30FF66,0x310115,0x310125,0x310135,0x310332,0x310342,0x310352};
    for(unsigned i=0;i<9;++i){const auto p=image+sites[i];uint8_t op[4]{};
        if(!Copy(p,op,4)||std::memcmp(op,"\xF3\x0F\x10\x05",4)||Word(p+4)!=image+0x12B18A8+4*(i%3))return false;}
    if(!HookFunction(reinterpret_cast<void*>(image+0x30FF20),reinterpret_cast<void*>(&SearchRemote),reinterpret_cast<void**>(&searchOriginal))||
       !HookFunction(reinterpret_cast<void*>(image+0x2D5650),reinterpret_cast<void*>(&SearchReuseRemote),reinterpret_cast<void**>(&searchReuseOriginal))||
       !HookFunction(reinterpret_cast<void*>(image+0x44370),reinterpret_cast<void*>(&SearchQueryRemote),reinterpret_cast<void**>(&searchQueryOriginal)))return false;
    nearestResume0=image+0x30FF4E;if(!HookFunction(reinterpret_cast<void*>(image+0x30FF46),reinterpret_cast<void*>(&NearestGate0),&nearestTrampoline0))return false;
    nearestResume1=image+0x30FF5E;if(!HookFunction(reinterpret_cast<void*>(image+0x30FF56),reinterpret_cast<void*>(&NearestGate1),&nearestTrampoline1))return false;
    nearestResume2=image+0x30FF6E;if(!HookFunction(reinterpret_cast<void*>(image+0x30FF66),reinterpret_cast<void*>(&NearestGate2),&nearestTrampoline2))return false;
    nearestResume3=image+0x31011D;if(!HookFunction(reinterpret_cast<void*>(image+0x310115),reinterpret_cast<void*>(&NearestGate3),&nearestTrampoline3))return false;
    nearestResume4=image+0x31012D;if(!HookFunction(reinterpret_cast<void*>(image+0x310125),reinterpret_cast<void*>(&NearestGate4),&nearestTrampoline4))return false;
    nearestResume5=image+0x31013D;if(!HookFunction(reinterpret_cast<void*>(image+0x310135),reinterpret_cast<void*>(&NearestGate5),&nearestTrampoline5))return false;
    nearestResume6=image+0x31033A;if(!HookFunction(reinterpret_cast<void*>(image+0x310332),reinterpret_cast<void*>(&NearestGate6),&nearestTrampoline6))return false;
    nearestResume7=image+0x31034A;if(!HookFunction(reinterpret_cast<void*>(image+0x310342),reinterpret_cast<void*>(&NearestGate7),&nearestTrampoline7))return false;
    nearestResume8=image+0x31035A;if(!HookFunction(reinterpret_cast<void*>(image+0x310352),reinterpret_cast<void*>(&NearestGate8),&nearestTrampoline8))return false;
    return true;
}
bool MakeGraph(){
    if(graphClosing)return false;
    if(graphLease.retired&&!private_hiding_graph::RearmIfRetired(graphLease))return false;
    if(graphLease.attempted){if(graphLease.ownerBody!=graphOwner.body||graphLease.ownerId!=graphOwner.id)return false;}
    else {graphLease.ownerBody=graphOwner.body;graphLease.ownerId=graphOwner.id;}
    const bool ready=private_hiding_graph::Create(graphLease,image,CharacterSpawnGeneration(),Read);
    graphAttempted=graphLease.attempted;graphGeneration=graphLease.generation;
    // Borrow the helper's retained composite handle; release remains owned by
    // the complete temporary/composite lifecycle, not this alias.
    graph=graphLease.composite;return ready;
}
bool RequestExact(){const int slot=request==identity.body+0x3580?0:request==identity.body+0x36D0?1:-1;
    uint32_t pairs[4]{};return slot>=0&&requestIncarnation&&requestIncarnation==slotIncarnation[slot]&&Exact()&&Word(request)==image+0xEB1788&&Word(request+0x28)==7&&
    (!Word(request+0x24)||Word(request+0x24)==identity.body)&&Copy(request+0x34,pairs,sizeof(pairs))&&!std::memcmp(pairs,requestPair,sizeof(pairs));}
bool CommandAttached(){return request&&(Word(identity.body+0x3570)==request||Word(identity.body+0x3574)==request);}
constexpr uint32_t kStopForcedMs=4000;   // longer than any authored exit still playing
// retiring: the caller gives up by itself (Retire); nothing here is a failure then.
bool StopCommand(bool retiring=false){const auto refuse=[&](const char* why){if(!retiring)Fail(why);return false;};if(!request){Release(trigger,true);Release(actorHandle);Release(command);return true;}if(!stopAt)stopAt=GetTickCount();
    if(GetTickCount()-stopAt>kNativeApplicationMs)return refuse("hiding_native_stop_callback_timeout");
    if(!RequestExact())return refuse("hiding_native_command_identity_changed");
    if(!CommandAttached()){
        // No executor retains this command. Native cancellation/completion must
        // also have released its animation-controller reference.
        if(Word(request+0x48))return refuse("hiding_native_controller_retained_after_detach");
        // A borrowed command that has left the copy is over; its callback may have named nobody.
        if(!stopCallback&&!(redirectProcessor&&GetTickCount()-stopAt>world_animation::kStopGraceMs))return false;
        // Original12C5C0 removes the bound actor through the command's native
        // interface before deactivating it. Require the same native count
        // readback before releasing the last retained player/trigger handles.
        using Bindings=unsigned(__thiscall*)(void*,void*);
        const auto entity=Entity(command),vt=Word(entity);
        if(!entity||!vt||reinterpret_cast<Bindings>(Word(vt+0x88))(reinterpret_cast<void*>(entity),&command))return false;
        request=0;stopSent=false;stopCallback=false;stopAt=0;commandPhase=PlayerHidingPhase::Outside;++snapshot.nativeStopped;
        Release(trigger,true);Release(actorHandle);Release(command);return true;
    }
    if(!stopSent){if(!command||!trigger||!Private(Entity(command)))return refuse("hiding_native_stop_identity_missing");
        if(redirectProcessor)FullPlayerTraversalCopyStop(redirectProcessor,command,trigger);
        else reinterpret_cast<Typed>(image+0x12C9A0)(reinterpret_cast<void*>(Entity(command)+0x20),&command,&trigger);
        stopSent=true;}
    // Its action never reports the end the smooth stop waits for (world_animation.h AfterStop): ended as the engine ends one.
    else if(GetTickCount()-stopAt>kStopForcedMs&&Word(identity.body+0x3570)==request&&Word(request+0x2C)!=world_animation::kRequestEnded){
        *reinterpret_cast<volatile uint32_t*>(request+0x2C)=world_animation::kRequestEnded;++snapshot.nativeForced;
        AIMP_WARN("hiding native: copy %u's command did not end %u ms after its stop; ended natively",identity.id,GetTickCount()-stopAt);}
    return false;
}
// The copy's actor binding is its private CATHODE Character identity
// (full_player_identity.cpp): the copy is built with that entity's script pair
// and the entity is bound to its body, so 5236A0(body+54) resolves it and the
// authored command's TriggerInfo names the copy (4B4810 -> the copy's body).
// Without an identity (contract mismatch, or the copy built with its synthetic
// pair: most levels) 5236A0 resolves nothing. The command is then started for this
// machine's own player with the copy's processor (redirectProcessor above). If that
// cannot be done either, the receiver applies the authored concealment only: the same native flag/visibility setters and readback, a
// scripted input hold, no enter/idle/exit animation (concealOnly).
constexpr const char* kActorUnbound="hiding_native_prepare_actor";
bool concealOnly=false;
// No command for this state: the copy cannot animate at all, or its owner hides where the catalogue knows no cupboard.
bool Concealed(const PlayerHidingState& s){return concealOnly||player_hiding_catalog::IsUnlisted(s.path);}
// Returns nullptr when the private command is prepared, else the exact step that refused.
const char* PrepareCommand(){if(!MakeGraph())return "hiding_native_prepare_private_graph";const auto id=desired.path.ids[desired.path.count-1];
    if(commandBranch!=id){if(!Child(graph,id,branch))return "hiding_native_prepare_branch";commandBranch=id;}
    using Position=void(__cdecl*)(void*,const float*);reinterpret_cast<Position>(image+0x4BC500)(&branch,desired.matrix);
    const uint32_t leaf=desired.phase==PlayerHidingPhase::Enter?player_hiding_catalog::Enter:
        desired.phase==PlayerHidingPhase::Idle?player_hiding_catalog::Idle:player_hiding_catalog::Exit;
    if(!Child(branch,leaf,command)||Word(Entity(command)+0x20)!=image+0xE34960)return "hiding_native_prepare_command";
    using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);
    reinterpret_cast<Resolve>(image+0x5236A0)(reinterpret_cast<void*>(Word(image+0x134EF40)),&actorHandle,reinterpret_cast<void*>(identity.body+0x54));
    using Body=uintptr_t(__cdecl*)(void*);redirectProcessor=0;
    if(!actorHandle||reinterpret_cast<Body>(image+0x4B4810)(&actorHandle)!=identity.body){
        FullPlayerNativeContext c;if(!Config::Get().remoteLockers||!FullPlayerCopyContext(c)||c.body!=identity.body)return kActorUnbound;
        if(const char* why=FullPlayerTraversalCopyActor(c,actorHandle,redirectProcessor)){redirectProcessor=0;
            AIMP_WARN("hiding native: copy %u's hiding command has no way to it: %s",identity.id,why);return kActorUnbound;}
    }
    using Message=uintptr_t*(__thiscall*)(void*,uintptr_t*,void*,uint32_t,uint32_t,const void*);
    reinterpret_cast<Message>(image+0x526FF0)(reinterpret_cast<void*>(Word(image+0x134EF40)),&trigger,&actorHandle,0x10000000,0,nullptr);
    if(redirectProcessor)return trigger&&BoundBody(&trigger)==identity.local?nullptr:kActorUnbound;     // CopyBegin initialises and starts it
    if(!trigger||BoundBody(&trigger)!=identity.body)return "hiding_native_prepare_trigger";
    // Native authored property initialization (animation names, settings); no
    // descriptor bytes cross the wire. Entity+88/+8C (read here before) are zero on every idle Hiding_logic command, the level's
    // shared instance included, and stay zero after a native start (snapshot
    // emulation): they gate nothing. The start's own request is checked instead.
    reinterpret_cast<Typed>(image+0x130720)(reinterpret_cast<void*>(Entity(command)+0x20),&command,&trigger);
    return nullptr;
}
// The copy's own authored animation, read back on its body: our exact request
// still names the copy (+24) and the copy's current action (+36C) is the
// authored hiding action18 (EADB58) of that body. `readbackMask` keeps the
// terms that were false for the twin status: 1 request state != 2, 2 request
// owner, 4 action vtable, 8 action owner, 10 action kind +1A != 12, 20 action
// flag +8 bit 2, 40 asset selection differs from the request's.
uint32_t readbackMask=0,commandStartedAt=0;bool animationSeen=false,fallingBack=false;const char* fallbackReason="";
// The hiding search point of the copy (PlayerHidingNativeNearest). The authored
// NPC_SetHidingNearestLocation marker the source sends (e.g. 6.1, 13.69, -17.74
// for spot 17) lies on the navmesh (poly 1222), but at CHSV01 inside the Security
// checkpoint room, a sealed navmesh island for the Alien: Door_SML_5's barrier
// poly is disabled (hacking door, locked on reset; only M30 forces it open), so
// every route query to it fails (3245A0 result 2), for the host's own hidden
// player too. The copy's root where its entry began is floor the player
// walked on; the authored marker remains the fallback.
float approach[3]{};bool approachValid=false;
// Authored enter/exit animations take 2-3 s; the receiver lets one finish
// (rather than cutting it for the next phase) for at most this long, and waits
// this long for a started command to show action18 before falling back.
constexpr uint32_t kAnimationSettleMs=4000,kAnimationReadbackMs=8000;
bool AnimationPlaying(){
    const auto animation=Word(identity.body+0x36C);uint32_t m=0;
    if(Word(request+0x2C)!=2)m|=1;if(Word(request+0x24)!=identity.body)m|=2;
    if(Word(animation)!=image+0xEADB58)m|=4;if(Word(animation+4)!=identity.body)m|=8;
    if(Byte(animation+0x1A)!=0x12)m|=0x10;if(!(Byte(animation+8)&4))m|=0x20;
    for(unsigned offset:{0x24u,0x28u,0x2Cu})if(Word(animation+0x44+offset)!=Word(request+0x50+offset))m|=0x40;
    readbackMask=m;return CommandAttached()&&!(m&(2|4|8));
}
// 1 started, 0 retry on a later phase, -1 failed (Fail called), 2 no authored
// actor binding for the copy (see concealOnly).
void ForgetCommand();
int StartCommand(){if(placeTaken)return 0;if(Word(identity.body+0x3570)||Word(identity.body+0x3574))return 0;
    if(const char* why=PrepareCommand()){
        if(why==kActorUnbound){Release(trigger,true);Release(actorHandle);Release(command);return 2;}
        Fail(why);return -1;}
    // Where the copy stood when its authored entry began: the floor in front of the
    // cupboard the real player walked to (the hiding search's approach, below).
    if(desired.phase==PlayerHidingPhase::Enter){float root[3]{};approachValid=Copy(identity.body+0x70,root,sizeof(root));
        for(float v:root)approachValid=approachValid&&std::isfinite(v)&&std::fabs(v)<100000.f;if(approachValid)std::memcpy(approach,root,sizeof(root));}
    stopAt=0;stopCallback=false;nativeApplying=true;
    if(redirectProcessor){FullPlayerNativeContext c;borrowed=true;
        const bool on=FullPlayerCopyContext(c)&&c.body==identity.body&&FullPlayerTraversalCopyBegin(c,redirectProcessor,command,trigger);
        nativeApplying=false;
        if(!on||!Word(identity.body+0x3574)){redirectProcessor=0;Release(trigger,true);Release(actorHandle);Release(command);return 2;}
    }else startOriginal(reinterpret_cast<void*>(Entity(command)+0x20),&command,&trigger);
    nativeApplying=false;
    request=Word(identity.body+0x3574);const int slot=request==identity.body+0x3580?0:request==identity.body+0x36D0?1:-1;
    requestIncarnation=slot>=0?slotIncarnation[slot]:0;Copy(request+0x34,requestPair,sizeof(requestPair));
    if(!RequestExact()){
        // Not the request a redirected start should leave: ended natively, and the copy hides by concealment as before.
        if(redirectProcessor){if(slot>=0)*reinterpret_cast<volatile uint32_t*>(request+0x2C)=world_animation::kRequestEnded;
            redirectProcessor=0;ForgetCommand();return 2;}
        Fail("hiding_native_command_start_failed");return -1;}
    commandPhase=desired.phase;commandStartedAt=GetTickCount();animationSeen=false;++snapshot.nativeStarted;return 1;
}
// A command still playing the phase the copy is leaving: an authored enter
// runs on into its idle, an exit into the visible outside, as on the mover.
bool Settling(PlayerHidingPhase next){
    return request&&animationSeen&&CommandAttached()&&GetTickCount()-commandStartedAt<kAnimationSettleMs&&
        ((commandPhase==PlayerHidingPhase::Enter&&next==PlayerHidingPhase::Idle)||
         (commandPhase==PlayerHidingPhase::Exit&&next==PlayerHidingPhase::Outside));
}
bool ApplyFlags(const PlayerHidingState& value){using Flag=void(__thiscall*)(void*,uint32_t,bool);using Invisible=void(__thiscall*)(void*,bool);
    for(unsigned bit:{13u,14u,21u,31u})if(bool(Flags(identity.body)&(1u<<bit))!=bool(value.flags&(1u<<bit)))
        reinterpret_cast<Flag>(image+0x385B10)(reinterpret_cast<void*>(identity.body),bit,(value.flags&(1u<<bit))!=0);
    if(bool(Byte(identity.body+0x2D9))!=value.invisible)reinterpret_cast<Invisible>(image+0x38B100)(reinterpret_cast<void*>(identity.body),value.invisible);
    return Flags(identity.body)==value.flags&&bool(Byte(identity.body+0x2D9))==value.invisible;
}
// Bookkeeping only. The handles are counted references: given back to the world they came from, forgotten in any other.
void ForgetCommand(){
    if(Word(image+0x134EF40)==identity.manager&&identity.generation==CharacterSpawnGeneration()){Release(trigger,true);Release(actorHandle);Release(command);}
    else trigger=actorHandle=command=0;
    request=0;stopSent=stopCallback=false;stopAt=0;commandPhase=PlayerHidingPhase::Outside;
}
void Retired(){dragged.Forget();placeTaken=false;holdToken=0;snapshot.active=false;snapshot.retiring=false;stopping=killSuspended=fallingBack=approachValid=false;identity={};retireAt=0;
    if(!snapshot.armed)snapshot.failed=false;}
// Takes down what the copy still holds. Never fails for good: a clean-up that failed here used to leave the copy unretirable, and
// the host ended the session 75 s later. A command slot another command has taken, or a body that is gone, is simply not ours.
bool Retire(){if(!identity.body&&!request){Retired();return true;}
    if(!retireAt)retireAt=(std::max)(uint32_t(GetTickCount()),1u);
    const bool exact=Exact(),late=GetTickCount()-retireAt>kRetireGraceMs;
    if(request&&exact&&RequestExact()){
        if(!late){if(!StopCommand(true))return false;}
        else{if(Word(identity.body+0x3570)==request)*reinterpret_cast<volatile uint32_t*>(request+0x2C)=world_animation::kRequestEnded;
            AIMP_WARN("hiding native: copy %u's command did not let go in %u ms; left to the engine",identity.id,GetTickCount()-retireAt);}
    }
    if(request||command||trigger||actorHandle)ForgetCommand();
    if(exact){PlayerHidingState outside;if(!ApplyFlags(outside)&&!late)return false;}
    if(holdToken&&!FullPlayerRemoteScriptedHold(snapshot.peer,snapshot.epoch,snapshot.generation,holdToken,false))FullPlayerRemoteScriptedForget(holdToken);
    Retired();return true;
}
void RetireGraph(){
    if(!graphClosing||request||command||trigger||actorHandle||holdToken)return;
    if(!graphReferencesReleased){
        if(!private_hiding_graph::PrepareRetirement(graphLease,image,CharacterSpawnGeneration())){
            Fail(private_hiding_graph::Read(graphLease).reason);return;}
        Release(branch);graph=0;commandBranch=0;graphReferencesReleased=true;
    }
    const auto result=private_hiding_graph::Retire(graphLease,image,CharacterSpawnGeneration());
    if(result==private_hiding_graph::Retirement::Refused){Fail(private_hiding_graph::Read(graphLease).reason);return;}
    if(result==private_hiding_graph::Retirement::Ready){graphClosing=false;snapshot.retiring=false;snapshot.reason="native_hiding_graph_retired";}
    else snapshot.retiring=true;
}
// Authored hiding spots in the live world (see DetachedBranch). The authored
// owner function entity (catalog depth count-1, e.g. the Hiding_logic_common_1
// reference under its cupboard door) still sits in the level hierarchy at its
// spot. Resolution is read-only: registered composite by full-path hash, then
// existing children, exact owner path re-captured.
uintptr_t HashedComposite(uint32_t key){
    const auto owner=Word(image+0x1354678),container=owner?Word(owner):0;
    const auto count=container?Word(container+8):0,array=container?Word(container+12):0;
    if(!count||count>500000||!array)return 0;
    uint32_t lo=0,hi=count;while(lo<hi){const auto mid=(lo+hi)/2;if(Word(array+mid*8+4)<key)lo=mid+1;else hi=mid;}
    if(lo==count||Word(array+lo*8+4)!=key)return 0;
    const auto allocation=Word(array+lo*8),composite=allocation?Word(allocation+12):0;
    return composite&&Word(composite)==image+0xFE1D2C?composite:0;
}
// Existing unique child of a composite entity by authored id (composite+2C list).
uintptr_t ExistingChild(uintptr_t composite,uint32_t id){
    if(!composite||Word(composite)!=image+0xFE1D2C)return 0;
    const auto children=Word(composite+0x2C),n=children?Word(children+8):0,items=children?Word(children+12):0;
    if(!n||n>4096||!items)return 0;
    uintptr_t found=0;
    for(unsigned i=0;i<n;++i){const auto ref=Word(items+i*4);const auto entity=ref?Word(ref+12):0;
        if(entity&&Word(entity+12)==id){if(found)return 0;found=entity;}}
    return found;
}
uint32_t PrefixHash(const entity_path::Path& path,unsigned k){
    uint32_t value=path.ids[k-1];for(unsigned i=k-1;i>0;--i)value=door_binding::Combine(path.ids[i-1],value);return value;}
uintptr_t ResolveOwner(const entity_path::Path& path){
    if(path.count<3)return 0;
    for(unsigned k=path.count-2;k>=1;--k){
        const auto composite=HashedComposite(PrefixHash(path,k));if(!composite)continue;
        uintptr_t entity=composite;unsigned depth=k;
        while(entity&&depth<path.count-1)entity=ExistingChild(entity,path.ids[depth++]);
        entity_path::Path captured;
        if(!entity||!entity_path::Capture(entity,Read,captured)||captured.count!=path.count-1)return 0;
        for(unsigned i=0;i<captured.count;++i)if(captured.ids[i]!=path.ids[i])return 0;
        return entity;
    }
    return 0;
}
bool WorldMatrix(uintptr_t entity,float m[12]){
    if(!entity)return false;using Matrix=float*(__thiscall*)(void*,float*);
    __try{reinterpret_cast<Matrix>(image+0x4C2900)(reinterpret_cast<void*>(entity),m);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    for(unsigned i=0;i<12;++i)if(!std::isfinite(m[i])||std::fabs(m[i])>100000.f)return false;return true;
}
float Distance(const float* a,float x,float y,float z){const float dx=a[0]-x,dy=a[1]-y,dz=a[2]-z;return std::sqrt(dx*dx+dy*dy+dz*dz);}
// Nearest world position among the existing children of the owner's composite
// (the cupboard door) and of its parent (the cupboard): an authored marker the
// cupboard publishes as the anchor sits there.
float NearestMarker(uintptr_t owner,const float anchor[3]){
    float best=-1;uintptr_t allocation=owner?Word(owner+8):0;
    for(unsigned level=0;level<2&&allocation;++level){
        const auto composite=Word(allocation+12);if(!composite||Word(composite)!=image+0xFE1D2C)break;
        const auto children=Word(composite+0x2C),n=children?Word(children+8):0,items=children?Word(children+12):0;
        for(unsigned i=0;n<=512&&items&&i<n;++i){const auto ref=Word(items+i*4),entity=ref?Word(ref+12):0;
            if(!entity||Word(entity)<=image||Word(entity)>=image+0x1400000||Word(entity+8)!=allocation)continue;
            float m[12]{};if(!WorldMatrix(entity,m))continue;
            const float d=Distance(anchor,m[3],m[7],m[11]);if(best<0||d<best)best=d;}
        allocation=Word(composite+8);
    }
    return best;
}
// The owner whose own marker the command's anchor is (player_hiding_match.h). 4C2900's 3x4 keeps the translation in its fourth
// column, so its columns are the owner's axes (world = M * local + t).
int DetachedSpot(uintptr_t entity,uint32_t leaf){
    const auto branchAllocation=Word(entity+8),branch=branchAllocation?Word(branchAllocation+12):0;
    if(!DetachedBranch(branch)||Word(entity+12)!=leaf)return -1;
    const auto instance=Word(Word(branch+8)+12);
    float m[12]{};if(!WorldMatrix(entity,m))return -1;
    const float marker[3]={m[3],m[7],m[11]};const auto generation=CharacterSpawnGeneration();
    if(detached.generation==generation&&detached.branch==branch&&Distance(detached.marker,marker[0],marker[1],marker[2])<.01f)return detached.index;
    DetachedMatch match;match.generation=generation;match.branch=branch;match.branchId=Word(branch+12);match.instanceId=Word(instance+12);
    std::memcpy(match.marker,marker,sizeof(marker));
    // Not match.instanceId: all owners share that one instance (player_hiding_match.h).
    int exact=-1;player_hiding_match::Pick pick;
    for(unsigned i=0;i<player_hiding_catalog::Count();++i){const auto& path=player_hiding_catalog::Paths()[i];
        const auto* kind=player_hiding_match::OwnerOf(path,match.branchId);if(!kind)continue;
        const auto owner=ResolveOwner(path);float o[12]{};if(!WorldMatrix(owner,o))continue;pick.See(int(i),*kind,o,marker);
        DetachedMatch::Closest row;row.index=int(i);row.distance=Distance(marker,o[3],o[7],o[11]);
        player_hiding_match::Local(o,marker,row.local);
        row.sibling=NearestMarker(owner,marker);
        if(row.sibling>=0&&row.sibling<.05f){++match.exact;exact=int(i);}
        for(unsigned k=0;k<3;++k)if(match.closest[k].index<0||row.distance<match.closest[k].distance){
            for(unsigned j=2;j>k;--j)match.closest[j]=match.closest[j-1];match.closest[k]=row;break;}
    }
    match.candidates=pick.candidates;match.offset=pick.hits;
    if(match.exact==1){match.index=exact;match.method="exact_cupboard_marker";}
    else{match.index=pick.Index();match.method=pick.Method();}
    detached=match;return match.index;
}
// Twin diagnostics: authored spot positions (owner markers) near the player.
struct Spot {int index=-1;float pos[3]{},fwd[3]{};};
Spot spots[player_hiding_catalog::Capacity];unsigned spotCount=0;uint32_t spotGeneration=0,spotAt=0,spotFailures=0;
void ResolveSpots(){
    const auto generation=CharacterSpawnGeneration();
    if(!generation||(spotGeneration==generation&&spotCount)||(spotAt&&GetTickCount()-spotAt<5000))return;
    spotAt=GetTickCount();spotGeneration=generation;spotCount=0;spotFailures=0;
    for(unsigned i=0;i<player_hiding_catalog::Count();++i){
        float m[12]{};if(!WorldMatrix(ResolveOwner(player_hiding_catalog::Paths()[i]),m)){++spotFailures;continue;}
        auto& s=spots[spotCount++];s.index=int(i);s.pos[0]=m[3];s.pos[1]=m[7];s.pos[2]=m[11];
        // Third basis column: the authored owner's local z (its door faces -z).
        s.fwd[0]=m[2];s.fwd[1]=m[6];s.fwd[2]=m[10];
    }
}
// Where a PlayEnvironmentAnimation (vtable DF1628) stands: its controller (+E0), the animation it plays (+D4), the time (+8). -1: nowhere.
uintptr_t NodeOf(const uint32_t pair[2]){using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);uintptr_t handle=0;
    if(!pair[0])return 0;
    reinterpret_cast<Resolve>(image+0x5236A0)(reinterpret_cast<void*>(Word(image+0x134EF40)),&handle,pair);
    const auto entity=handle?Entity(handle):0;Release(handle);return entity&&Word(entity+12)==pair[0]&&Word(entity)==image+0xDF1628?entity:0;}
float NodeTime(const uint32_t pair[2]){const auto entity=NodeOf(pair);const auto controller=entity?Word(entity+0xE0):0;float t=-1;
    if(!controller||!(Word(controller+0x120)&1))return -1;const auto playing=Word(controller+0xD4+((Word(controller+0x11C)>>8)&1)*4);
    return playing&&Copy(playing+8,&t,sizeof(t))?t:-1;}
namespace lp=locker_presentation;
lp::Voice LockerVoice(){const auto& v=Config::Get().lockerSound;return v=="strongbox"?lp::Voice::Strongbox:v=="latch"?lp::Voice::Latch:lp::Voice::Authored;}
// From this machine's own player to the partner's copy; -1 without one of them.
float PartnerMetres(){float own[3]{},copy[3]{};FullPlayerNativeContext c;const uintptr_t body=npc_position_native::NativePlayer(image,Read);
    if(!body||!FullPlayerCopyContext(c,false)||!c.body||!Copy(body+0x70,own,12)||!Copy(c.body+0x70,copy,12))return -1;
    const float d=Distance(own,copy[0],copy[1],copy[2]);return std::isfinite(d)?d:-1;}
// The partner gets into or out of `value`'s cupboard: its door here moves and is heard. Nothing here can fail the hiding.
void LockerUse(void* manager,const PlayerHidingState& value){
    // Once for each way in and out. Within one the state comes again with every flag that changes (5 times).
    if(locker.phase==value.phase)return;locker.phase=value.phase;if(value.phase!=PlayerHidingPhase::Enter&&value.phase!=PlayerHidingPhase::Exit)return;
    const auto* kind=locker_presentation::KindOf(value.path);
    if(!kind){++locker.refused;locker.last="unknown_cupboard";return;}
    const bool enter=value.phase==PlayerHidingPhase::Enter;const int spot=player_hiding_catalog::Index(value.path);
    uint32_t pair[2]{};const bool path=locker_presentation::PairBeside(value.path,enter?kind->enter:kind->exit,pair);locker.door.Begin(pair);locker.spot=spot;
    if(!Config::Get().remoteLockers){locker.last="off";return;}           // the door is still watched (twin evidence)
    locker.sounds.Begin(lp::Cues(*kind,LockerVoice(),enter?lp::Use::In:lp::Use::Out),GetTickCount());
    if(source.current.phase!=PlayerHidingPhase::Outside&&player_hiding_catalog::Index(source.current.path)==spot){++locker.own;locker.last="own_player_is_in_it";return;}
    if(!path){++locker.refused;locker.last="no_path";return;}
    const auto node=NodeOf(pair);
    if(!node){++locker.refused;locker.last="door_not_loaded";return;}
    {const auto in=Word(node+8);locker.leafIn=in?Word(in+12):0;locker.leaf=kind->leaf;}
    locker.node=node;locker.muteUntil=(GetTickCount()+locker_presentation::kDoorOutputMs)|1;
    const char* why=BeatRelayCallPin(manager,pair[0],pair[1],device_stages::kPinStart);
    if(why){++locker.refused;locker.last=why;locker.muteUntil=0;return;}
    ++locker.plays;locker.last=enter?"enter":"exit";
    if(locker.plays<=12)AIMP_INFO("hiding native: the partner's %s (spot %d) moves its door here: %s",kind->name,spot,locker.last);
}
// A drag-out tears the door open. The copy's: its outputs are dropped, as above. The own player's: they are its own door's.
void DoorTorn(void* manager,const PlayerHidingState& value,uint8_t variant,bool remote){
    const auto* kind=locker_presentation::KindOf(value.path);if(!kind||variant<1||variant>5||!Config::Get().remoteLockers)return;
    const int spot=player_hiding_catalog::Index(value.path);uint32_t pair[2]{};if(!locker_presentation::PairBeside(value.path,kind->dragged[variant-1],pair))return;
    if(remote&&source.current.phase!=PlayerHidingPhase::Outside&&player_hiding_catalog::Index(source.current.path)==spot){++locker.own;return;}
    const auto node=NodeOf(pair);if(!node){++locker.refused;locker.last="torn_door_not_loaded";return;}
    locker.sounds.Stop();locker.spot=spot;locker.door.Begin(pair);{const auto in=Word(node+8);locker.leafIn=in?Word(in+12):0;locker.leaf=kind->leaf;}
    if(remote){locker.node=node;locker.muteUntil=(GetTickCount()+locker_presentation::kDoorOutputMs)|1;}
    const char* why=BeatRelayCallPin(manager,pair[0],pair[1],device_stages::kPinStart);
    if(why){++locker.refused;locker.last=why;if(remote)locker.muteUntil=0;return;}
    ++locker.torn;locker.last="torn";if(remote)locker.sounds.Begin(lp::Cues(*kind,LockerVoice(),variant==5?lp::Use::TornByAndroid:lp::Use::TornByAlien),GetTickCount());
    AIMP_INFO("hiding native: the %s's %s (spot %d) is torn open here (variant %u)",remote?"partner":"own player",kind->name,spot,unsigned(variant));
}
void LockerStep(){
    const auto now=GetTickCount();const bool watched=twin::Active()||locker.sounds.cues;
    if(watched&&locker.door.pair[0])locker.door.See(NodeTime(locker.door.pair),now);
    if(const auto cue=locker.sounds.Due(now,locker.door))if(const auto event=lp::Heard(cue,locker.metres=PartnerMetres(),Config::Get().lockerSoundM)){
        const auto id=FullPlayerAudioPostOnCopy(event,false,lp::Authored(event));locker.lastEvent=event;++locker.asked;++(id||event==lp::kBoxStop?locker.posted:locker.silent);   // a stop has nothing to play
        if(event==locker_presentation::kClothes)locker.clothes=id;
        if(twin::Active()&&locker.control==0xFFFFFFFFu)locker.control=FullPlayerAudioPostOnCopy(0xDEADBEEFu,true);
        if(locker.posted+locker.silent<=12)AIMP_INFO("hiding native: cupboard sound %08X on the copy, %.1f m away: playing id %u",event,locker.metres,id);}
    if(!twin::Active())return;
    // Twin evidence for the sounds' moments: where the door leaf stands at each time of its animation.
    if(locker.leaf&&locker.door.Moving(now)&&now-locker.leafAt>=60){locker.leafAt=now;float m[12]{};
        const auto leaf=ExistingChild(locker.leafIn,locker.leaf);
        if(WorldMatrix(leaf,m)){char row[64];_snprintf_s(row,sizeof(row),_TRUNCATE,"%s%.2f:%.0f/%.2f,%.2f",locker.leafRows.empty()?"":" ",locker.door.time,std::atan2(m[2],m[10])*57.29578f,m[3],m[11]);
            if(locker.leafRows.size()<900)locker.leafRows+=row;}}
    else if(!locker.leafRows.empty()&&!locker.door.Moving(now)){AIMP_INFO("hiding native: door leaf of the %s by its time: %s",locker.last,locker.leafRows.c_str());locker.leafRows.clear();}
    const auto phase=source.current.phase;
    if(phase!=ownDoor.phase){ownDoor.phase=phase;const auto* kind=locker_presentation::KindOf(source.current.path);
        if(kind&&(phase==PlayerHidingPhase::Enter||phase==PlayerHidingPhase::Exit)){uint32_t pair[2]{};ownDoor.spot=player_hiding_catalog::Index(source.current.path);
            if(locker_presentation::PairBeside(source.current.path,phase==PlayerHidingPhase::Enter?kind->enter:kind->exit,pair))ownDoor.door.Begin(pair);}}
    if(ownDoor.door.pair[0])ownDoor.door.See(NodeTime(ownDoor.door.pair),now);
}
// A TriggerInfo bound to `body` (5236A0 its script pair, 526FF0), retained in out.
bool BoundMessage(uintptr_t body,uintptr_t& out){out=0;if(!body)return false;uintptr_t actor=0;
    using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);reinterpret_cast<Resolve>(image+0x5236A0)(reinterpret_cast<void*>(source.manager),&actor,reinterpret_cast<void*>(body+0x54));
    using Message=uintptr_t*(__thiscall*)(void*,uintptr_t*,void*,uint32_t,uint32_t,const void*);
    if(actor)reinterpret_cast<Message>(image+0x526FF0)(reinterpret_cast<void*>(source.manager),&out,&actor,0x10000000,0,nullptr);
    Release(actor);if(out&&BoundBody(&out)==body)return true;Release(out,true);return false;}
// Fires the own branch's StartedLockerSearch (its "triggered" output, as the
// Combi's Alien_started link would) or triggers its EndOfSearchJob delay.
bool RelayFire(uint32_t id){const auto parentHandle=source.command?Word(source.command+8):0;uintptr_t h=0,message=0;bool done=false;
    if(!parentHandle||!Child(parentHandle,id,h)){Release(h);return false;}const auto iface=Entity(h)+0x14;
    const bool bound=BoundMessage(relay.searcherBody,message)||BoundMessage(source.body,message);
    if(bound&&id==kStartedLockerSearch&&Word(iface)==image+0xE61EB8){
        outputOriginal(reinterpret_cast<void*>(iface),&h,&kTriggered,&message,0.0,0);done=true;
        relay.s.boundSearcher=BoundBody(&message)==relay.searcherBody&&relay.searcherBody;}
    else if(bound&&id==kEndOfSearchJob&&Word(iface)==image+0xE74708&&Word(Word(iface)+0x284)==image+0x1CA670){
        reinterpret_cast<Typed>(image+0x1CA670)(reinterpret_cast<void*>(iface),&h,&message);done=true;}
    Release(message,true);Release(h);return done;}
// A replicated pull-out of the local hider (PlayerHidingNativePulloutBegin/Reset): one node of the own
// occupied branch (the shared Hiding_logic the native enter started, source.command's parent), bound to
// the hider, through its "triggered" output (interface at +14: a TriggerSimple E61EB8, as RelayFire, or a LogicDelay
// E74708). Not LogicDelay's own trigger 1CA670: that only schedules on_delay_finished (17518AC), while GetOut's links
// hang on "triggered", which the script's link dispatch fires. Through 1CA670 the reset never ran: the cupboard kept
// listening for "use" and a later press played its exit, 39 m away.
// parentHandle: that branch when the caller kept it (the host's own kill runs retail's fan-out, whose Reset has already
// retired source.command by the time the kill ends).
bool OwnBranchFire(uintptr_t victim,uint32_t id,bool delay,uintptr_t parentHandle=0){
    if(!victim||victim!=source.body||!SourceLifetime()||(!parentHandle&&!source.command))return false;
    if(!parentHandle)parentHandle=Word(source.command+8);uintptr_t h=0,message=0;bool done=false;
    if(!parentHandle||!Child(parentHandle,id,h)){Release(h);return false;}const auto iface=Entity(h)+0x14;
    if(BoundMessage(victim,message)){
        if(Word(iface)==image+(delay?0xE74708:0xE61EB8)){outputOriginal(reinterpret_cast<void*>(iface),&h,&kTriggered,&message,0.0,0);done=true;}}
    Release(message,true);Release(h);return done;}
constexpr uint32_t kDisableActionMaps=0xA4B4F843u,kGetOut=0x5FF13FBAu;
void RelayPhase(){auto& s=relay.s;const auto now=GetTickCount();
    if(relay.queuedSerial&&relay.queuedSerial!=s.serial){const auto counters=s;s={};
        s.relayed=counters.relayed;s.refused=counters.refused;s.localEnds=counters.localEnds;
        s.serial=relay.queuedSerial;s.receivedMs=now;relay.pressed=relay.released=false;relay.searcherBody=relay.searcher;relay.branchEntity=0;
        if(!SourceExact()||source.overflow||source.current.phase!=PlayerHidingPhase::Idle||!source.command||!source.parent){
            s.verdict=uint8_t(sw::Verdict::Refused);s.verdictMs=now;++s.refused;s.reason="search_refused_not_hidden";}
        else{relay.branchEntity=source.parent;s.begun=true;s.startedMs=now;
            if(RelayFire(kStartedLockerSearch)){++s.relayed;s.reason="search_started";
                AIMP_INFO("hiding search: serial %u relayed, StartedLockerSearch fired on the own cupboard (searcher %s)",s.serial,s.boundSearcher?"bound":"unbound");}
            else{s.begun=false;relay.branchEntity=0;s.verdict=uint8_t(sw::Verdict::Refused);s.verdictMs=now;++s.refused;s.reason="search_refused_trigger_missing";}}}
    if(!s.begun)return;
    // The host's End, or (its End lost behind a stall) the same end after the peer receipt window.
    const bool hostEnd=relay.queuedEnded&&relay.queuedSerial==s.serial;
    if(!s.ended&&(hostEnd||now-s.startedMs>kPeerReceiptMs)){s.ended=true;s.endMs=now;if(!hostEnd)++s.localEnds;
        if(!RelayFire(kEndOfSearchJob))s.reason="search_end_trigger_missing";}
    // Twin responder ([twin] qte_response = hold): press once the prompt began,
    // let go once it is safe to breathe (or the graph already decided).
    if(twin::QteHold()){const bool final=sw::Final(sw::Verdict(s.verdict));
        if(s.qteMs&&!relay.pressed&&!final){relay.pressed=true;s.responder=true;s.pressedMs=now;twin::QtePad(true,150);}
        if(relay.pressed&&!relay.released&&((s.safeMs&&now-s.safeMs>=400)||final)){relay.released=true;s.releasedMs=now;twin::QtePad(false);}}
}
std::string BodyJson(uintptr_t body){
    if(!body||Word(body)!=image+0xEF5D80)return "null";
    float root[3]{};Copy(body+0x70,root,sizeof(root));uint32_t yawBits=Word(body+0x174);float yaw=0;std::memcpy(&yaw,&yawBits,4);
    const auto action=Word(body+0x36C),actionVt=action?Word(action):0;
    // Stance request table body+3E2C (384DF0): [i] allowed, [i+6] forced, [i+C] requested, [i+18] applied; i=2 crouch.
    uint8_t table[28]{};Copy(body+0x3E2C,table,sizeof(table));char tableHex[60]{};
    for(unsigned i=0;i<sizeof(table);++i)_snprintf_s(tableHex+2*i,sizeof(tableHex)-2*i,_TRUNCATE,"%02X",table[i]);
    char out[512];
    _snprintf_s(out,sizeof(out),_TRUNCATE,"{\"body\":\"%08X\",\"id\":%u,\"crouched\":%u,\"low2B0\":%u,\"low2B2\":%u,\"forcedLow2B4\":%u,\"invisible\":%u,"
        "\"flags\":%u,\"action\":\"%06X\",\"commands\":[%u,%u],\"root\":[%.3f,%.3f,%.3f],\"yaw\":%.4f,\"crouchRequest\":%u,\"stanceTable\":\"%s\"}",
        unsigned(body),Word(body+0x50),Byte(body+0x2AF),Byte(body+0x2B0),Byte(body+0x2B2),Byte(body+0x2B4),Byte(body+0x2D9),Flags(body),
        actionVt>image?unsigned(actionVt-image):0u,Word(body+0x3570)?1u:0u,Word(body+0x3574)?1u:0u,root[0],root[1],root[2],std::isfinite(yaw)?yaw:0.f,
        Byte(body+0x3E3A),tableHex);
    return out;
}
}}
namespace aimp {
void PlayerHidingNativeInstall(){if(attempted)return;attempted=true;image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto sig=[](uintptr_t r,const char* b,unsigned n){char a[16]{};return Copy(image+r,a,n)&&!std::memcmp(a,b,n);};
    if(!sig(0x14B210,"\x6A\xFF\x68",3)||!sig(0x12C5C0,"\x6A\xFF\x68",3)||
       !sig(0x12F870,"\x83\xEC\x14",3)||!sig(0x12F900,"\x83\xEC\x14",3)||!sig(0x27E3B0,"\x56\x8B\xF1\x8B\x4E\x04",6)||
       !sig(0x96780,"\x64\xA1\0\0\0\0",6)||!sig(0x97A50,"\x64\xA1\0\0\0\0",6)||
       !sig(0x97B10,"\x64\xA1\0\0\0\0",6)||!sig(0x96AE0,"\x83\xEC\x30",3)||!sig(0x4BE0D0,"\x55\x8B\xEC\x6A\xFF",5)||
       Word(image+0xE34960+0x3A0)!=image+0x14B210||Word(image+0xEB1788+0x9C)!=image+0x285F30)return;
    installed=HookFunction(reinterpret_cast<void*>(image+0x12C5C0),reinterpret_cast<void*>(&CommandCallback),reinterpret_cast<void**>(&commandCallbackOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x12F870),reinterpret_cast<void*>(&CinematicStart),reinterpret_cast<void**>(&cinematicStartOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x12F900),reinterpret_cast<void*>(&CinematicStop),reinterpret_cast<void**>(&cinematicStopOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x14B210),reinterpret_cast<void*>(&Start),reinterpret_cast<void**>(&startOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x27E3B0),reinterpret_cast<void*>(&BuildCommand),reinterpret_cast<void**>(&buildOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x96780),reinterpret_cast<void*>(&SetFlags),reinterpret_cast<void**>(&flagsOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x97A50),reinterpret_cast<void*>(&SetInvisible),reinterpret_cast<void**>(&invisibleOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x97B10),reinterpret_cast<void*>(&SetVisible),reinterpret_cast<void**>(&visibleOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x96AE0),reinterpret_cast<void*>(&SetNearest),reinterpret_cast<void**>(&nearestOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x4BE0D0),reinterpret_cast<void*>(&PrivateOutput),reinterpret_cast<void**>(&outputOriginal));
    installed=installed&&InstallSearch()&&private_hiding_graph::Install(image);if(installed){PlayerHidingKillNativeInstall(image);installed=PlayerHidingKillNativeRead().available;}
    if(installed)FullPlayerIdentityInstall(image);
    if(installed)FullPlayerTraversalInstall(image);
    FreshCheckpointInstall(image);
    if(installed)NpcReplicaBootstrapSetScriptHook(image,startOriginal);
    snapshot.installed=installed;snapshot.reason=installed?"idle":"native_hiding_hooks_unavailable";
}
bool PlayerHidingNativeArm(uint64_t peer,uint64_t epoch,uint32_t generation){Execution e;if(!e.section||!installed||!peer||!epoch||generation!=CharacterSpawnGeneration())return false;
    if(snapshot.armed)return snapshot.peer==peer&&snapshot.epoch==epoch&&snapshot.generation==generation&&!snapshot.failed;
    if(snapshot.failed||snapshot.retiring||graphClosing||request||holdToken)return false;FullPlayerNativeContext c;const auto n=FullPlayerRemoteGetSnapshot();
    if(!FullPlayerCopyContext(c)||!n.active||!n.bound||!n.verified||n.restartRequired||n.peerId!=peer||n.epoch!=epoch)return false;
    snapshot={};snapshot.installed=installed;desired={};applied={};shown={};dragged.Forget();graphReferencesReleased=false;concealOnly=false;retireAt=0;redirectProcessor=0;borrowed=false;locker.phase=PlayerHidingPhase::Outside;locker.sounds.Stop();
    identity={c.body,c.local,Word(c.body+0x64),Word(c.body+0x7C8),Word(image+0x134EF40),c.id,c.localId,c.generation};
    graphOwner=c;
    snapshot.armed=true;snapshot.peer=peer;snapshot.epoch=epoch;snapshot.generation=generation;snapshot.actorId=c.id;snapshot.reason="awaiting_hiding_baseline";return true;
}
bool PlayerHidingNativeSubmit(uint64_t peer,uint64_t epoch,uint32_t generation,const PlayerHidingState& value,uint32_t observed){Execution e;
    if(!e.section||!PlayerHidingStateValid(value)||snapshot.peer!=peer||snapshot.epoch!=epoch||snapshot.generation!=generation||!ReceiverCurrent())return false;
    if(value.revision==snapshot.received)return PlayerHidingStateSame(value,desired);
    if(value.revision!=snapshot.received+1||snapshot.pending||!PlayerHidingStateFollows(desired,value))return false;
    if(!snapshot.applied&&value.phase!=PlayerHidingPhase::Outside)return false;
    desired=value;snapshot.received=value.revision;snapshot.pending=true;admittedAt=observed;submittedAt=GetTickCount();snapshot.reason="native_hiding_queued";return true;
}
bool PlayerHidingNativeHeartbeat(uint64_t peer,uint64_t epoch,uint32_t generation,uint32_t revision,uint32_t observed,uint32_t windowMs){Execution e;
    if(!e.section||snapshot.peer!=peer||snapshot.epoch!=epoch||snapshot.generation!=generation||revision!=snapshot.received||!ReceiverCurrent()||
       int32_t(observed-admittedAt)<0||GetTickCount()-observed>(std::min)(windowMs,frame_window::kLeaseMaxMs))return false;admittedAt=observed;return true;
}
bool PlayerHidingNativeCurrent(uint64_t peer,uint64_t epoch,uint32_t generation,uint32_t revision){Execution e;
    return e.section&&(snapshot.active||snapshot.pending||PlayerHidingKillNativeOwnsVictim(identity.body))&&snapshot.peer==peer&&snapshot.epoch==epoch&&snapshot.generation==generation&&holdToken==revision&&
        // admittedAt is refreshed by peer heartbeats: this is peer liveness and
        // must not shadow the phase's own kPeerSilenceMs bound below.
        ReceiverCurrent()&&(GetTickCount()-admittedAt<=kPeerSilenceMs||PlayerHidingKillNativeOwnsVictim(identity.body))&&
        (PlayerHidingKillNativeOwnsVictim(identity.body)||
        // Concealment-only receiver (no authored actor binding): the applied flags are the lease.
        (Concealed(applied)&&snapshot.active&&!request)||
        // A command that played on the copy and ran to its native end (control
        // token released) holds until the next phase replaces it.
        ((snapshot.pending&&GetTickCount()-submittedAt<=kNativeApplicationMs&&(!request||RequestExact()))||
         (RequestExact()&&(CommandAttached()||(animationSeen&&!Word(request+0x48))||(Word(request+0x2C)>=3&&Word(request+0x2C)<=4&&!Word(request+0x48))))));
}
uint8_t PlayerHidingNativeOwnSpot(){Execution e;if(!e.section)return 0;
    const auto path=source.enabled&&source.current.phase!=PlayerHidingPhase::Outside?source.current.path:localMemo.valid?localMemo.enter.path:PlayerHidingState{}.path;
    const int index=player_hiding_catalog::Index(path);return index>=0&&index<255?uint8_t(index+1):0;}
bool PlayerHidingNativeNearest(uintptr_t body,float out[3]){Execution e;if(CopyHiddenNearest(body,out))return true;if(!e.section||!out||body!=identity.body||(!applied.nearestValid&&!approachValid)||
    !PlayerHidingNativeCurrent(snapshot.peer,snapshot.epoch,snapshot.generation,holdToken))return false;
    std::memcpy(out,approachValid?approach:applied.nearest,sizeof(approach));return true;}
bool FullPlayerHidingOwnedVariable(uintptr_t entity,FullPlayerNativeContext& owner,uintptr_t& victim){Execution e;owner={};victim=0;
    if(!e.section)return false;
    if(PlayerHidingKillNativeVariable(entity,victim)){owner=graphOwner;return true;}
    if(!Private(entity))return false;owner=graphOwner;
    if(ReceiverCurrent()&&(!holdToken||PlayerHidingNativeCurrent(snapshot.peer,snapshot.epoch,snapshot.generation,holdToken)))victim=identity.body;
    return true;
}
void PlayerHidingNativePhase(uintptr_t base,void* manager,unsigned mode){if(base!=image||!installed||mode==1||mode==2)return;Execution e;
    if(!e.section||Word(image+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return;
    if(twin::Active())ResolveSpots();
    NpcReplicaBootstrapScriptPhase(base,manager,mode);
    PlayerHidingKillNativePhase(base,manager,mode);LockerStep();CopyCameraWatch();
    FullPlayerIdentityPhase(base,manager,mode);
    if(source.enabled){if(!source.body){const auto body=npc_position_native::NativePlayer(image,Read);if(body&&(Word(body+0x33C)&65535)){
            const auto id=Word(body+0x50),profile=Word(body+0x64),link=Word(body+0x7C8);uint32_t leaf=0,parent=0;
            if(id&&profile&&link&&Read(body+0x54,&leaf)&&Read(body+0x58,&parent)&&Word(body)==image+0xEF5D80){source.body=body;source.id=id;
                source.profile=profile;source.link=link;source.leaf=leaf;source.actorParent=parent;}}}RestoreHidden();Observe();RelayPhase();LocalPhase();}
    // A kill graph that waits only for the dead copy's destroy borrows nothing of ours any more.
    const bool killDone=PlayerHidingKillNativeRetireReady()||PlayerHidingKillNativeAwaitsCopyRelease();
    if(graphClosing){if(!killDone)return;if(snapshot.retiring&&!Retire())return;RetireGraph();return;}
    // Its own failure leaves the kill's graph alone: only a kill that has this copy in hand is waited for.
    if(snapshot.retiring){if(recoverable?PlayerHidingKillNativeOwnsVictim(identity.body):!killDone)return;Retire();return;}
    if(!snapshot.armed||snapshot.failed)return;
    if(!ReceiverCurrent()){const auto n=FullPlayerRemoteGetSnapshot();
        // Either player's death retires the copy's lifetime (player_death_restart_required) and ends the
        // session through the terminal health drain; the copy's own retirement (full_player_copy.cpp,
        // PlayerHidingNativeClear) drains a copy that still hides. Not an authority loss: failing here
        // replaced the death and the drain never started (a host grabbed while the client hid).
        if(n.restartRequired&&!std::strcmp(n.reason,"player_death_restart_required"))return;
        Fail("hiding_native_authority_lost");return;}
    if(snapshot.active&&!PlayerHidingKillNativeOwnsVictim(identity.body)&&GetTickCount()-admittedAt>kPeerSilenceMs){Fail("hiding_native_heartbeat_expired");return;}
    const bool outside=desired.phase==PlayerHidingPhase::Outside;
    if(snapshot.pending&&(dragged.Passes(outside)||(killSuspended&&!outside&&(dragLever.load()&2)))){
        ++passedLate;AIMP_INFO("player hiding: the partner was dragged out; what it had said from inside before that (phase %u, revision %u) is passed over",unsigned(desired.phase),desired.revision);
        snapshot.applied=desired.revision;snapshot.pending=false;snapshot.reason="passed_over_after_a_drag_out";return;}
    if(killSuspended&&!outside)return;
    if(!snapshot.pending)return;if(GetTickCount()-submittedAt>kNativeApplicationMs){Fail("hiding_native_application_timeout");return;}
    const auto n=FullPlayerRemoteGetSnapshot();const auto consumed=int32_t(n.transitionApplied-n.transitionRetired)>0?n.transitionApplied:n.transitionRetired;
    if(int32_t(consumed-desired.afterTransitionRevision)<0){
        // Its earlier presses first. But a press runs, and is given up, only on fresh movement samples, and a player inside sends none: one
        // that came with a hitch here stayed queued, and the copy stood in the open for as long as its owner hid (hide_hunted_client: 15 s and on). The hold taken below gives up what is still queued.
        if(desired.phase==PlayerHidingPhase::Outside||holdToken||GetTickCount()-submittedAt<kEarlierPressesMs)return;
        if(lateFor!=desired.revision){lateFor=desired.revision;AIMP_INFO("player hiding: the partner's earlier presses (%u of %u) did not run in %u ms; it is shown hiding without them",
            consumed,desired.afterTransitionRevision,kEarlierPressesMs);}}
    if(desired.phase==PlayerHidingPhase::Outside){if(Settling(desired.phase))return;
        if(!StopCommand())return;if(!ApplyFlags(desired)){Fail("hiding_native_outside_readback_failed");return;}
        if(!PlayerHidingKillNativeOwnsVictim(identity.body)){
            if(holdToken&&!FullPlayerRemoteScriptedHold(snapshot.peer,snapshot.epoch,snapshot.generation,holdToken,false)){Fail("hiding_native_release_failed");return;}
            holdToken=0;}snapshot.active=false;approachValid=false;locker.phase=PlayerHidingPhase::Outside;
    }else{
        if(!holdToken){holdToken=desired.revision;if(!FullPlayerRemoteScriptedHold(snapshot.peer,snapshot.epoch,snapshot.generation,holdToken,true)){holdToken=0;return;}}
        // A command that never showed the animation is stopped natively; the copy
        // then hides by concealment for the rest of this lifetime (no session end).
        if(fallingBack){if(!StopCommand())return;fallingBack=false;concealOnly=true;++snapshot.fallbacks;
            AIMP_WARN("hiding native: copy %u fell back to concealment only: %s (readback %02X)",identity.id,fallbackReason,readbackMask);}
        if(player_hiding_catalog::IsUnlisted(desired.path)&&desired.phase==PlayerHidingPhase::Enter&&!approachValid){
            // Where the copy stands is where an NPC that searches for it goes.
            float root[3]{};approachValid=Copy(identity.body+0x70,root,sizeof(root));
            for(float v:root)approachValid=approachValid&&std::isfinite(v)&&std::fabs(v)<100000.f;if(approachValid)std::memcpy(approach,root,sizeof(root));}
        if(!Concealed(desired)){
            if(request&&commandPhase!=desired.phase){if(Settling(desired.phase))return;if(!StopCommand())return;}
            if(!request){const int started=StartCommand();
                if(started==2){concealOnly=true;AIMP_WARN("hiding native: copy %u has no authored actor binding; concealment only, no enter/idle/exit animation",identity.id);}
                else if(started!=1)return;}
        }
        LockerUse(manager,desired);
        if(!Concealed(desired)){
            if(!RequestExact()){Fail("hiding_native_command_replaced");return;}
            // Native27FC40 releases the temporary type5 control token before
            // publishing state2. Read the resulting action18 on the copy's body,
            // not that already-released request+48 handle. A command can also run
            // to its native end between two phases (an enter is ~2.6 s).
            if(AnimationPlaying())animationSeen=true;
            if(!animationSeen){
                if(CommandAttached()&&GetTickCount()-commandStartedAt<=kAnimationReadbackMs)return;
                fallingBack=true;fallbackReason=CommandAttached()?"hiding_native_animation_readback_timeout":"hiding_native_command_ended_unseen";
                snapshot.reason=fallbackReason;return;}
        }
        if(!ApplyFlags(desired)){Fail("hiding_native_flag_readback_failed");return;}
        snapshot.active=true;
    }
    LogShown(desired.phase==PlayerHidingPhase::Outside?"shown outside again":Concealed(desired)?"concealed only, no animation":"animated");
    dragged.Shown(desired.phase==PlayerHidingPhase::Outside);if(desired.phase==PlayerHidingPhase::Outside)placeTaken=false;
    ++snapshot.flagsApplied;applied=desired;snapshot.applied=desired.revision;snapshot.pending=false;
    snapshot.reason=player_hiding_catalog::IsUnlisted(applied.path)?"native_concealment_of_an_unlisted_place":concealOnly?"native_concealment_readback_applied_without_animation":"native_hiding_readback_applied";
}
void PlayerHidingNativeSetRecoverable(bool value){Execution e;if(e.section)recoverable=value&&snapshot.armed;}
bool PlayerHidingNativeTwinUnrepaired(){return (dragLever.load()&4)!=0;}
bool PlayerHidingNativeTwinStartLate(){return (dragLever.load()&16)!=0;}
const char* PlayerHidingNativeTwinDrag(int how){dragLever=how;return "hiding_drag_set";}
void PlayerHidingNativeTwinFail(){Execution e;if(e.section&&snapshot.armed)Fail("twin_injected_failure");}
void PlayerHidingNativeLetGo(const char* why){Execution e;if(e.section&&snapshot.armed&&holdToken&&recoverable)Fail(why);}
void PlayerHidingNativeRestart(){Execution e;if(!e.section)return;snapshot.armed=false;snapshot.pending=false;
    snapshot.retiring=bool(identity.body||request||holdToken);if(snapshot.retiring)snapshot.reason="restarting_native_hiding";else snapshot.failed=false;}
bool PlayerHidingNativeRestartReady(){Execution e;return e.section&&!snapshot.armed&&!snapshot.retiring&&!snapshot.failed&&!graphClosing&&!request&&!holdToken;}
void PlayerHidingNativeClear(){FullPlayerIdentityClear();Execution e;if(!e.section)return;locker.sounds.Stop();    // its door runs on to its shut end
    snapshot.armed=false;snapshot.pending=false;recoverable=false;
    PlayerHidingKillNativeClear();graphClosing=graphLease.attempted&&!private_hiding_graph::RetireReady(graphLease);
    snapshot.retiring=bool(identity.body||request||holdToken||graphClosing);if(snapshot.retiring)snapshot.reason="draining_native_hiding";else snapshot.failed=false;}
bool PlayerHidingNativeAwaitsCopyRelease(){Execution e;return e.section&&graphClosing&&graphReferencesReleased&&!request&&!command&&
    !trigger&&!actorHandle&&!holdToken&&private_hiding_graph::AwaitingOwnerRelease(graphLease);}
bool PlayerHidingNativeForget(){Execution e;if(!e.section||nativeApplying)return false;if(snapshot.armed)return false;
    if(PlayerHidingNativeRetireReady()&&!snapshot.failed)return true;
    const bool world=graphLease.attempted?graphLease.generation==CharacterSpawnGeneration()&&graphLease.manager==Word(image+0x134EF40):true;
    ForgetCommand();                       // given back in their own world, forgotten in any other
    if(world)Release(branch);else branch=0;
    if(!private_hiding_graph::Abandon(graphLease,"hiding copy"))return false;
    graph=0;commandBranch=0;graphGeneration=0;graphAttempted=graphClosing=graphReferencesReleased=false;
    if(holdToken)FullPlayerRemoteScriptedForget(holdToken);
    snapshot.armed=snapshot.pending=false;Retired();snapshot.failed=false;recoverable=false;snapshot.reason="last_friends_hiding_forgotten";return true;}
bool PlayerHidingNativeRetireReady(){Execution e;return e.section&&!snapshot.retiring&&!graphClosing&&!request&&!holdToken&&private_hiding_graph::RetireReady(graphLease);}
PlayerHidingNativeSnapshot PlayerHidingNativeRead(){Execution e;auto result=snapshot;result.installed=installed;
    result.graphRetained=graphLease.attempted&&!private_hiding_graph::RetireReady(graphLease);result.graphRetirement=private_hiding_graph::Read(graphLease);
    result.callbackDrained=!request&&!command&&!trigger&&!actorHandle;return result;}
bool PlayerHidingNativeSourceBegin(uint32_t generation){Execution e;if(!e.section||!installed||generation!=CharacterSpawnGeneration())return false;
    if(source.enabled)return source.generation==generation&&!source.overflow;
    if(PlayerHidingKillNativeOwnsVictim(source.body))return false; // Do not replace a stopped recorder's retained cleanup identity.
    if(relay.pressed&&!relay.released)twin::QtePad(false);relay={};
    if(localSearch.pressed&&!localSearch.released)twin::QtePad(false);localSearch.pressed=localSearch.released=false;
    source={};restorePending=false;source.enabled=true;source.generation=generation;source.manager=Word(image+0x134EF40);
    source.world=Word(image+0x12F0C88);source.pool=Word(image+0x134EF3C);return true;}
void PlayerHidingNativeSourceEnd(){Execution e;source.enabled=false;restorePending=false;}
bool PlayerHidingNativeSourceRestore(){Execution e;if(!e.section||!restorePending)return false;restorePending=false;
    if(!SourceExact()||source.overflow||source.current.revision!=1||source.current.phase!=PlayerHidingPhase::Outside||!MemoCurrent())return false;
    auto enter=localMemo.enter;enter.nearestValid=false;Publish(enter);
    if(localMemo.hasIdle){auto idle=localMemo.idle;idle.nearestValid=false;idle.flags=Flags(source.body);idle.invisible=Byte(source.body+0x2D9)!=0;Publish(idle);}
    AIMP_INFO("player hiding: restored the hidden local player's %s for the peer (revision %u)",localMemo.hasIdle?"enter and idle":"enter",source.current.revision);
    return true;}
unsigned PlayerHidingNativeDrain(PlayerHidingState* out,unsigned capacity,bool& overflow){Execution e;overflow=source.overflow;if(!e.section||!out)return 0;
    unsigned n=0;while(n<capacity&&source.count){out[n++]=source.rows[source.head];source.head=(source.head+1)%64;--source.count;}return n;}
// The source is observed once per native frame: up to a frame old between
// phases (250 ms floor, net/frame_window.h).
static bool SourceObservedFresh(){return GetTickCount()-source.observed<=frame_window::SourceAge(250,frame_window::LocalFrameMs());}
bool PlayerHidingNativeSourceCurrent(PlayerHidingState& out,uint32_t* observedMs){Execution e;out={};if(observedMs)*observedMs=0;
    if(!e.section||!SourceExact()||source.overflow||!source.current.revision||!SourceObservedFresh())return false;
    out=source.current;if(observedMs)*observedMs=source.observed;return true;}
bool PlayerHidingNativeSourceFinish(PlayerHidingState* out,unsigned capacity,unsigned& count,PlayerHidingState& current){
    Execution e;count=0;current={};if(!e.section)return false;
    const bool valid=out&&SourceExact()&&!source.overflow&&source.current.revision&&SourceObservedFresh()&&source.count<=capacity;
    if(valid){while(source.count){out[count++]=source.rows[source.head];source.head=(source.head+1)%64;--source.count;}current=source.current;}
    source.enabled=false;return valid;
}
bool PlayerHidingNativePrivateEntity(uintptr_t entity){Execution e;return e.section&&Private(entity);}
bool PlayerHidingNativeKillSource(uintptr_t entity,PlayerHidingState& value,uintptr_t& victim,bool& remote){Execution e;value={};victim=0;remote=false;
    if(!e.section||player_hiding_catalog::IsUnlisted(Private(entity)?applied.path:source.current.path))return false;const auto parent=Entity(Word(entity+8));
    // The copy's grant needs no Alien variant: a Joe's pull-out (hiding_kill::PulloutVariant) has none, and
    // PlayerHidingKillNativeOutput refuses an Alien grant without one.
    if(Private(entity)){if(parent!=Entity(branch)||!ReceiverCurrent()||!snapshot.applied||
        !PlayerHidingNativeCurrent(snapshot.peer,snapshot.epoch,snapshot.generation,holdToken))return false;value=applied;victim=identity.body;remote=true;return true;}
    if(!SourceExact()||source.overflow||parent!=source.parent||!SourceObservedFresh()||source.current.phase==PlayerHidingPhase::Outside)return false;
    value=source.current;victim=source.body;return true;
}
// The kill output of the hiding place this machine's own player is in, one the catalogue does not know.
bool PlayerHidingNativeOwnUnlisted(uintptr_t entity){Execution e;
    return e.section&&!Private(entity)&&SourceExact()&&source.current.phase!=PlayerHidingPhase::Outside&&player_hiding_catalog::IsUnlisted(source.current.path)&&
        (!source.parent||Entity(Word(entity+8))==source.parent);}
bool PlayerHidingNativeKillReceiver(const PlayerHidingState& value,bool remote,uintptr_t& victim){Execution e;victim=0;if(!e.section)return false;
    if(remote){if(!ReceiverCurrent()||!PlayerHidingStateSame(value,applied)||!PlayerHidingNativeCurrent(snapshot.peer,snapshot.epoch,snapshot.generation,holdToken))return false;victim=identity.body;return true;}
    if(!SourceExact()||!PlayerHidingStateSame(value,source.current)||!SourceObservedFresh())return false;victim=source.body;return true;
}
bool PlayerHidingNativeKillSuspend(uintptr_t victim,const PlayerHidingState& value){Execution e;if(!e.section)return false;
    if(victim==identity.body&&Exact()){
        if(!killSuspended&&(dragLever.load()&1)&&!snapshot.pending&&desired.phase!=PlayerHidingPhase::Outside){snapshot.pending=true;submittedAt=GetTickCount();
            AIMP_INFO("player hiding: twin: a state from inside (revision %u) waits as the drag-out begins",desired.revision);}
        killSuspended=true;return StopCommand();}
    if(victim!=source.body||!SourceExact()||(!sourceKillSuspended&&!PlayerHidingStateSame(value,source.current)))return false;
    sourceKillSuspended=true;
    if(!source.request)return true;
    uint32_t pairs[4]{};if((source.request!=victim+0x3580&&source.request!=victim+0x36D0)||Word(source.request)!=image+0xEB1788||Word(source.request+0x28)!=7||
        !Copy(source.request+0x34,pairs,sizeof(pairs))||std::memcmp(pairs,source.requestPair,sizeof(pairs)))return false;
    if(!sourceStopAt)sourceStopAt=GetTickCount();if(GetTickCount()-sourceStopAt>5000)return false;
    if(Word(victim+0x3570)==source.request||Word(victim+0x3574)==source.request){if(!sourceStopSent){
        uintptr_t handle=source.commandHandle,message=0,actor=0;using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);
        reinterpret_cast<Resolve>(image+0x5236A0)(reinterpret_cast<void*>(source.manager),&actor,reinterpret_cast<void*>(victim+0x54));
        using Message=uintptr_t*(__thiscall*)(void*,uintptr_t*,void*,uint32_t,uint32_t,const void*);
        reinterpret_cast<Message>(image+0x526FF0)(reinterpret_cast<void*>(source.manager),&message,&actor,0x10000000,0,nullptr);
        if(Entity(handle)==source.command&&message&&BoundBody(&message)==victim){reinterpret_cast<Typed>(image+0x12C9A0)(reinterpret_cast<void*>(source.command+0x20),&handle,&message);sourceStopSent=true;}
        Release(message,true);Release(actor);}return false;}
    if(Word(source.request+0x48)||!sourceStopCallback)return false;
    using Bindings=unsigned(__thiscall*)(void*,void*);const auto vt=Word(source.command);
    if(!vt||Entity(source.commandHandle)!=source.command||reinterpret_cast<Bindings>(Word(vt+0x88))(reinterpret_cast<void*>(source.command),&source.commandHandle))return false;
    source.request=0;return true;
}
bool PlayerHidingNativeKillRetired(uintptr_t victim,bool dead,bool brokenOff){Execution e;if(!e.section)return false;
    if(victim==identity.body&&Exact()){
        if(request&&!StopCommand())return false;PlayerHidingState outside;if(!ApplyFlags(outside))return false;
        if(holdToken&&!FullPlayerRemoteScriptedHold(snapshot.peer,snapshot.epoch,snapshot.generation,holdToken,false))return false;
        holdToken=0;killSuspended=false;snapshot.active=false;snapshot.terminalRetired=dead;
        placeTaken=(dragLever.load()&8)!=0;
        if(!brokenOff&&!(dragLever.load()&4))dragged.Ended(!snapshot.pending&&desired.phase==PlayerHidingPhase::Outside);
        return true;}
    // Recording ingress may already be closed. Only the existing exact kill
    // lease can use this retained source identity to finish native cleanup.
    if(victim!=source.body||!SourceLifetime()||(!source.enabled&&!PlayerHidingKillNativeOwnsVictim(victim)))return false;
    // A completed authored kill retires the stance through its existing native
    // flag consumers; it does not invent an exit animation or a living result.
    if(dead&&(Word(victim+0x33C)&65535))return false;
    using Flag=void(__thiscall*)(void*,uint32_t,bool);using Visible=void(__thiscall*)(void*,bool);
    for(unsigned bit:{13u,14u,21u,31u})reinterpret_cast<Flag>(image+0x385B10)(reinterpret_cast<void*>(victim),bit,false);
    reinterpret_cast<Visible>(image+0x38B100)(reinterpret_cast<void*>(victim),false);
    if(Flags(victim)||Byte(victim+0x2D9))return false;
    source.request=source.parent=source.command=0;sourceKillSuspended=sourceStopSent=sourceStopCallback=false;sourceStopAt=0;
    PlayerHidingState outside;Publish(outside);source.observed=GetTickCount();return true;
}

void PlayerHidingNativeDragged(void* manager,uintptr_t victim,const PlayerHidingState& value,uint8_t variant,bool remote){Execution e;if(!e.section)return;
    if(remote&&victim==identity.body&&Exact()&&Byte(victim+0x2D9)){using Visible=void(__thiscall*)(void*,bool);
        reinterpret_cast<Visible>(image+0x38B100)(reinterpret_cast<void*>(victim),false);}
    DoorTorn(manager,value,variant,remote);}
bool PlayerHidingNativePulloutBegin(uintptr_t victim){Execution e;return e.section&&OwnBranchFire(victim,kDisableActionMaps,false);}
bool PlayerHidingNativePulloutReset(uintptr_t victim,uintptr_t branchHandle){Execution e;if(!e.section)return false;
    if(!branchHandle&&source.command)branchHandle=Word(source.command+8);
    const bool fired=OwnBranchFire(victim,kGetOut,true,branchHandle);
    if(fired)AIMP_INFO("hiding: the own cupboard graph reset (GetOut) after the drag-out; is_player_hiding reads %d",int(BranchBool(branchHandle,0x795739D3)));
    return fired;}

bool PlayerHidingNativeKillVolume(uintptr_t& root,uintptr_t& selected,PlayerHidingState& state,uintptr_t& victim){Execution e;
    root=graph;selected=0;state={};victim=0;
    // No Alien variant needed (none is selected until an Alien spawns): the box also takes a Joe (pull-out).
    if(!e.section||!ReceiverCurrent()||!branch||!snapshot.active||killSuspended||player_hiding_catalog::IsUnlisted(applied.path)||
        !PlayerHidingNativeCurrent(snapshot.peer,snapshot.epoch,snapshot.generation,holdToken))return false;
    selected=branch;state=applied;victim=identity.body;return true;
}

void PlayerHidingNativeSearchRelay(uint32_t serial,bool ended,uintptr_t searcher){Execution e;if(!e.section||!serial)return;
    if(serial<relay.queuedSerial)return;if(serial!=relay.queuedSerial){relay.queuedSerial=serial;relay.queuedEnded=ended;relay.searcher=searcher;return;}
    if(ended)relay.queuedEnded=true;}
PlayerHidingSearchRelaySnapshot PlayerHidingNativeSearchRelayRead(){Execution e;return relay.s;}
PlayerHidingLocalSearchSnapshot PlayerHidingNativeLocalSearchRead(){Execution e;return localSearch.s;}
std::string PlayerHidingPlace(const PlayerHidingState& s,bool own){
    const int spot=player_hiding_catalog::Index(s.path);const uint32_t branch=spot>=0?s.path.ids[s.path.count-1]:own?detached.branchId:0;
    const char* kind=branch==player_hiding_match::Owners[0].branch?"cupboard":branch==player_hiding_match::Owners[1].branch?"trolley":"unknown kind";
    char text[256];
    if(spot>=0)_snprintf_s(text,sizeof(text),_TRUNCATE,"%s, spot %d (%s) at %.2f, %.2f, %.2f",active_level::Manifest().directory,spot,kind,s.matrix[3],s.matrix[7],s.matrix[11]);
    else _snprintf_s(text,sizeof(text),_TRUNCATE,"%s, no catalogue match (%s, shared by %08X) at %.2f, %.2f, %.2f",active_level::Manifest().directory,kind,
        own?detached.instanceId:0u,s.matrix[3],s.matrix[7],s.matrix[11]);
    return text;}
std::string PlayerHidingStanceJson(){
    if(!image)return "null";
    Execution e;if(!e.section)return "null";
    const auto local=npc_position_native::NativePlayer(image,Read);
    FullPlayerNativeContext c;const uintptr_t remote=FullPlayerCopyContext(c,false)&&c.generation==CharacterSpawnGeneration()?c.body:0;
    const auto phase=[](PlayerHidingPhase p){return p==PlayerHidingPhase::Enter?"enter":p==PlayerHidingPhase::Idle?"idle":p==PlayerHidingPhase::Exit?"exit":"outside";};
    const auto now=GetTickCount();
    char sourceJson[512],receiverJson[1024];
    const auto& s=source.current;
    _snprintf_s(sourceJson,sizeof(sourceJson),_TRUNCATE,"{\"enabled\":%s,\"overflow\":%s,\"revision\":%u,\"phase\":\"%s\",\"spot\":%d,\"flags\":%u,\"invisible\":%s,"
        "\"variant\":%u,\"marker\":[%.3f,%.3f,%.3f],\"observedAgeMs\":%u,\"request\":%s,\"seen\":%s,\"motionTracker\":%s,\"unlisted\":%s,\"unlistedSeen\":%u}",
        source.enabled?"true":"false",source.overflow?"true":"false",source.revision,phase(s.phase),player_hiding_catalog::Index(s.path),s.flags,
        s.invisible?"true":"false",s.alienVariant,s.matrix[3],s.matrix[7],s.matrix[11],source.observed?now-source.observed:0u,
        source.request?"true":"false",s.seen?"true":"false",s.motionTracker?"true":"false",player_hiding_catalog::IsUnlisted(s.path)?"true":"false",unlistedSeen);
    const bool attached=request&&CommandAttached();
    _snprintf_s(receiverJson,sizeof(receiverJson),_TRUNCATE,"{\"armed\":%s,\"active\":%s,\"pending\":%s,\"failed\":%s,\"retiring\":%s,\"received\":%u,\"applied\":%u,"
        "\"phase\":\"%s\",\"appliedPhase\":\"%s\",\"spot\":%d,\"marker\":[%.3f,%.3f,%.3f],\"flags\":%u,\"invisible\":%s,\"started\":%u,\"stopped\":%u,"
        "\"flagsApplied\":%u,\"hold\":%u,\"request\":%s,\"commandPhase\":\"%s\",\"concealOnly\":%s,\"reason\":\"%s\","
        "\"attached\":%s,\"requestState\":%u,\"animationSeen\":%s,\"readback\":%u,\"commandAgeMs\":%u,\"fallbacks\":%u,\"variant\":%u,"
        "\"nearestValid\":%s,\"searches\":%u,\"killSuspended\":%s,\"passedLate\":%u,\"nearest\":[%.2f,%.2f,%.2f],\"approach\":%s,\"seen\":%s,\"motionTracker\":%s,\"unlisted\":%s}",
        snapshot.armed?"true":"false",snapshot.active?"true":"false",snapshot.pending?"true":"false",snapshot.failed?"true":"false",snapshot.retiring?"true":"false",
        snapshot.received,snapshot.applied,phase(desired.phase),phase(applied.phase),player_hiding_catalog::Index(applied.path),
        applied.matrix[3],applied.matrix[7],applied.matrix[11],applied.flags,applied.invisible?"true":"false",snapshot.nativeStarted,snapshot.nativeStopped,
        snapshot.flagsApplied,holdToken,request?"true":"false",phase(commandPhase),concealOnly?"true":"false",snapshot.reason?snapshot.reason:"",
        attached?"true":"false",request?Word(request+0x2C):0u,animationSeen?"true":"false",readbackMask,request&&commandStartedAt?now-commandStartedAt:0u,
        snapshot.fallbacks,applied.alienVariant,applied.nearestValid?"true":"false",snapshot.searches,killSuspended?"true":"false",passedLate.load(),
        applied.nearest[0],applied.nearest[1],applied.nearest[2],approachValid?"true":"false",applied.seen?"true":"false",applied.motionTracker?"true":"false",player_hiding_catalog::IsUnlisted(applied.path)?"true":"false");
    std::string nearest;
    float origin[3]{};const bool haveOrigin=local&&Copy(local+0x70,origin,sizeof(origin));
    if(haveOrigin&&spotGeneration==CharacterSpawnGeneration()){
        struct Row {float d;unsigned i;};Row rows[player_hiding_catalog::Capacity];unsigned n=0;
        for(unsigned i=0;i<spotCount;++i)rows[n++]={Distance(origin,spots[i].pos[0],spots[i].pos[1],spots[i].pos[2]),i};
        std::sort(rows,rows+n,[](const Row& a,const Row& b){return a.d<b.d;});
        for(unsigned r=0;r<n&&r<8;++r){const auto& p=spots[rows[r].i];char row[200];
            _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"spot\":%d,\"d\":%.2f,\"pos\":[%.3f,%.3f,%.3f],\"fwd\":[%.3f,%.3f,%.3f]}",nearest.empty()?"":",",
                p.index,rows[r].d,p.pos[0],p.pos[1],p.pos[2],p.fwd[0],p.fwd[1],p.fwd[2]);nearest+=row;}
    }
    char tail[160];_snprintf_s(tail,sizeof(tail),_TRUNCATE,",\"spotsResolved\":%u,\"spotGeneration\":%u,\"spotFailures\":%u",
        spotCount,spotGeneration,spotFailures);
    // Last detached-instance spot resolution (DetachedSpot) of a local hiding start.
    std::string match;{char head[320];_snprintf_s(head,sizeof(head),_TRUNCATE,",\"detached\":{\"generation\":%u,\"branchId\":\"%08X\",\"instanceId\":\"%08X\","
        "\"marker\":[%.3f,%.3f,%.3f],\"spot\":%d,\"method\":\"%s\",\"candidates\":%u,\"exact\":%u,\"offset\":%u,\"nearest\":[",
        detached.generation,detached.branchId,detached.instanceId,detached.marker[0],detached.marker[1],detached.marker[2],
        detached.index,detached.method,detached.candidates,detached.exact,detached.offset);match=head;
        for(unsigned k=0;k<3;++k){const auto& r=detached.closest[k];if(r.index<0)break;char row[200];
            _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"spot\":%d,\"distance\":%.3f,\"sibling\":%.3f,\"local\":[%.3f,%.3f,%.3f]}",k?",":"",
                r.index,r.distance,r.sibling,r.local[0],r.local[1],r.local[2]);match+=row;}
        match+="]}";}
    std::string starts;
    for(unsigned n=0;n<6&&n<startProbeCount;++n){const auto& p=startProbes[(startProbeCount-1-n)%6];char row[300];
        int used=_snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"ageMs\":%u,\"leaf\":\"%08X\",\"bound\":%s,\"copy\":%s,\"spot\":%d,\"path\":\"",
            starts.empty()?"":",",now-p.at,p.leaf,p.bound?"true":"false",p.copy?"true":"false",p.index);
        for(unsigned i=0;i<p.count&&i<12&&used>0&&used<int(sizeof(row))-12;++i)used+=_snprintf_s(row+used,sizeof(row)-used,_TRUNCATE,"%s%08X",i?"/":"",p.ids[i]);
        starts+=row;starts+="\"}";}
    char door[700];_snprintf_s(door,sizeof(door),_TRUNCATE,",\"locker\":{\"spot\":%d,\"torn\":%u,\"plays\":%u,\"ownIn\":%u,\"refused\":%u,\"last\":\"%s\",\"doorTime\":%.2f,\"doorRan\":%.2f,\"control\":%u,\"clothes\":%u,"
        "\"outputsDropped\":%u,\"posted\":%u,\"silent\":%u,\"asked\":%u,\"voice\":%u,\"metres\":%.2f,\"lastEvent\":\"%08X\",\"borrowed\":%s,\"redirect\":%s},"
        "\"ownDoor\":{\"spot\":%d,\"doorTime\":%.2f,\"doorRan\":%.2f},\"doorMonitors\":{\"outputs\":%u,\"dropped\":%u}",
        locker.spot,locker.torn,locker.plays,locker.own,locker.refused,locker.last,locker.door.time,locker.door.advance,locker.control,locker.clothes,locker.dropped,locker.posted,locker.silent,locker.asked,unsigned(LockerVoice()),locker.metres,locker.lastEvent,
        borrowed?"true":"false",redirectProcessor?"true":"false",ownDoor.spot,ownDoor.door.time,ownDoor.door.advance,monitorOutputs,monitorDropped);
    return "{\"local\":"+BodyJson(local)+",\"remote\":"+BodyJson(remote)+",\"source\":"+sourceJson+",\"receiver\":"+receiverJson+
        ",\"identity\":"+FullPlayerIdentityJson()+",\"nearestSpots\":["+nearest+"]"+tail+door+match+",\"starts\":["+starts+"]}";
}

// Frame pass (game/fresh_checkpoint.h): the live private temporary, 0 when none.
uintptr_t PlayerHidingPrivateTemporary(){return graphLease.spawned&&!graphLease.failed&&!graphLease.retired?graphLease.temporary:0;}
}
