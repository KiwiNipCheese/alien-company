#include "game/fresh_checkpoint.h"
#include "game/player_hiding_kill_native.h"
#include "net/session_timeouts.h"
#include "net/frame_window.h"
#include "game/private_hiding_graph.h"
#include "game/native_health_sync.h"
#include "game/spectate_gate.h"
#include "game/player_hiding_native.h"
#include "game/full_player_copy.h"
#include "game/full_player_traversal.h"
#include "game/world_animation.h"
#include "game/alien_replica_native.h"
#include "game/npc_replica_native.h"
#include "game/character_spawn.h"
#include "game/alien_perception.h"
#include "core/hooks.h"
#include "core/config.h"
#include "core/twin.h"
#include "core/log.h"
#include "game/hiding_search_flare_policy.h"
#include "net/hiding_search_wire.h"
#include <windows.h>
#include <atomic>
#include <cstring>
#include <algorithm>
#include <cmath>
using namespace aimp::session_timeouts;
namespace aimp {static bool CaptureAlien(uintptr_t body,NpcPositionActor& out);}

namespace aimp { namespace {
namespace hk=hiding_kill;
uintptr_t image=0,manager=0;bool attempted=false,installed=false,sourceEnabled=false;
uint64_t authority=0,selfId=0,peerId=0,peerEpoch=0,nextRevision=0;
npc_position::Epoch epoch;uint32_t generation=0,sourceGeneration=0;
PlayerHidingKillNativeSnapshot snapshot;
bool Copy(uintptr_t p,void* o,size_t n){if(!p)return false;__try{std::memcpy(o,reinterpret_cast<void*>(p),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t p,uint32_t* v){return p&&Copy(p,v,4);}uint32_t Word(uintptr_t p){uint32_t v=0;Read(p,&v);return v;}
uint8_t Byte(uintptr_t p){uint8_t v=0;Copy(p,&v,1);return v;}
struct Execution {CRITICAL_SECTION* section=nullptr;Execution(){if(!image||!Word(image+0x134EF40))return;const auto m=Word(image+0x134EF40);
    auto* p=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(p);if(Word(image+0x134EF40)!=m){LeaveCriticalSection(p);return;}section=p;}~Execution(){if(section)LeaveCriticalSection(section);}};
using Assign=void*(__thiscall*)(void*,const void*);using Typed=bool(__thiscall*)(void*,void*,void*);
// 279150 (reached through 2795E0's jmp): the Character command queue's per-frame
// call the behaviour-tree leaf ATOMIC_SCRIPT makes in its running state
// (2D28A4: push 1; lea ecx,[edi+3570]; call 2795E0). thiscall(queue, byte), RET4.
using QueuePump=void(__thiscall*)(void*,uint32_t);QueuePump queuePump=nullptr;
bool QueuePumpCall(uintptr_t queue){__try{queuePump(reinterpret_cast<void*>(queue),1);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
void Retain(uintptr_t& to,uintptr_t from,bool message=false){reinterpret_cast<Assign>(image+(message?0xAA130:0x673C0))(&to,&from);}
void Release(uintptr_t& to,bool message=false){if(to)Retain(to,0,message);}
uintptr_t Entity(uintptr_t h){return Word(h+12);}
uintptr_t Bound(uintptr_t message){uintptr_t h=0;const auto p=Word(message);if(!p)return 0;
    using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*);reinterpret_cast<Resolve>(image+0x5263A0)(reinterpret_cast<void*>(p),&h);
    using Body=uintptr_t(__cdecl*)(void*);const auto b=reinterpret_cast<Body>(image+0x4B4810)(&h);Release(h);return b;}
bool Child(uintptr_t parent,uint32_t id,uintptr_t& out){Release(out);if(Word(Entity(parent))!=image+0xFE1D2C)return false;
    using Find=uintptr_t*(__thiscall*)(void*,uintptr_t*,const uint32_t*);reinterpret_cast<Find>(image+0x561EF0)(reinterpret_cast<void*>(Entity(parent)),&out,&id);
    return out&&Word(Entity(out)+12)==id&&Word(Entity(out)+8)==parent;}
struct Pin {uintptr_t body=0,profile=0,link=0;uint32_t id=0,leaf=0,parent=0;};
Pin PinBody(uintptr_t body){return {body,Word(body+0x64),Word(body+0x7C8),Word(body+0x50),Word(body+0x54),Word(body+0x58)};}
bool Exact(const Pin& p){return p.body&&CharacterSpawnGeneration()==generation&&Word(image+0x134EF40)==manager&&Word(p.body)==image+0xEF5D80&&
    Word(p.body+0x50)==p.id&&Word(p.body+0x64)==p.profile&&Word(p.body+0x7C8)==p.link&&Word(p.body+0x54)==p.leaf&&Word(p.body+0x58)==p.parent;}
struct Identity {NpcPositionActor actor;Pin victim;uint32_t generation=0;bool active=false,remote=false;};
SRWLOCK identityLock=SRWLOCK_INIT;Identity published;
// Host: the victim whose own drag-out has played and whose death leaf (CMD_Die 3A674AF9) is queued: the next lethal
// commit on it is that leaf's (27C8E0 -> 3D0C10), which [net] spectate may turn into a down. Read inside the commit.
std::atomic<uintptr_t> dyingBody{0};
void PublishIdentity(const Identity& next){AcquireSRWLockExclusive(&identityLock);published=next;ReleaseSRWLockExclusive(&identityLock);}
struct Command {uintptr_t handle=0,trigger=0,actorHandle=0,request=0;uint32_t incarnation=0,pairs[4]{};unsigned slot=0;uint8_t type=7;
    uintptr_t control=0,controlHandle=0;Pin actor;bool callback=false,finished=false,stopSent=false,started=false,drained=false;
    uint32_t startedAt=0,readyAt=0,callbackAt=0;uint16_t event=0;float root[3]{};
    uint32_t loadAt=0,loadedAt=0,loadState=0,sharedState=0;uintptr_t shared=0;
    // The copy's victim command where the level gives the copy no script identity (most levels): it names this machine's own player
    // (`named`) and goes to the copy's processor, as the hiding commands do (full_player_traversal.h CopyBegin). Never the attacker's.
    uintptr_t processor=0,named=0;uint32_t leftAt=0;bool skipped=false;};      // skipped: it cannot be shown; the action goes on without it
struct Action {hk::Event event,wanted;NpcPositionActor alien;AlienReplicaOwnerBinding binding;Pin attacker,victim;
    Command commands[3];uint32_t slotSerial[4]{},startedAt=0,retireAt=0,queuedAt=0;uintptr_t sourceBranch=0;
    uintptr_t sourceBranchHandle=0;   // retained, host's own hider only: its cupboard branch, for the reset after a down
    bool used=false,custom=false,remote=false,source=false,activePublished=false,closing=false,deathStarted=false,handoff=false;
    // A client's generic-path Alien replica (npc_replica_native.cpp) instead of the legacy owner binding.
    bool generic=false,loadTimedOut=false,pulloutCounted=false;
    // The host's own player dragged out by a Joe: retail's own fan-out does all of it. It is watched and told, never touched or stopped.
    bool witness=false,shown=false;      // shown: its door and the copy, once
    uint32_t lateAt=0;};                 // the hider's part is over and the attacker's has never begun
Action action;
struct Receipt {hk::Event event;NpcPositionActor alien;};Receipt journal[64];unsigned journalHead=0,journalCount=0;
private_hiding_graph::Lease graphLease;
bool graphClosing=false,graphReferencesReleased=false,recoverable=false;
uintptr_t graph=0,branch=0;bool graphAttempted=false;uint32_t graphGeneration=0;
thread_local uintptr_t controlCommand=0;
constexpr uint32_t AlienLeaves[]={0x3CF6B536,0x63765EF9,0xB46BA55C,0x8DDA548A};
constexpr uint32_t PlayerLeaves[]={0x0860D7B8,0x90B415FF,0xC26471EA,0xCFA0720C};
// The Android pull-out (hiding_kill::PulloutVariant): NPC_SetAlertness_1.triggered starts
// android_death_android_v_1 on the Joe and (TriggerBindCharacter_4 on VariableThePlayer)
// android_death_player_v_1 on the hider; both ManualLoading CMD_PlayAnimation, no death leaf.
constexpr uint32_t PulloutAttackerLeaf=0x99F69EF1,PulloutVictimLeaf=0xB5B56238;
uint32_t AttackerLeaf(uint8_t variant){return hk::Pullout(variant)?PulloutAttackerLeaf:AlienLeaves[(variant-1)&3];}
uint32_t VictimLeaf(uint8_t variant){return hk::Pullout(variant)?PulloutVictimLeaf:PlayerLeaves[(variant-1)&3];}
bool Pulling(){return hk::Pullout(action.event.variant);}
void Fail(const char* reason){if(!snapshot.failed)AIMP_WARN("hiding kill: failed here: %s%s",reason,action.remote&&!recoverable?" (the partner's body goes with it)":"");snapshot.failed=true;snapshot.pending=false;snapshot.retiring=true;snapshot.reason=reason;action.closing=true;
    if(action.remote&&!recoverable)FullPlayerRemoteScriptedFailure();}
bool Host(){return authority&&authority==selfId;}
bool ActorExact(){return Exact(action.attacker)&&Word(action.alien.entry)==action.alien.body&&action.alien.generation==generation;}
bool Lifetime(){return action.used&&ActorExact()&&Exact(action.victim)&&(!action.binding.incarnation||AlienReplicaOwnerIdentity(action.binding,true));}
void Queue(hk::Phase phase,hk::End end=hk::End::None){if(!action.source||!sourceEnabled)return;if(journalCount==64){Fail("hiding_kill_source_overflow");return;}
    auto e=action.event;e.phase=phase;e.end=end;e.sourceMs=GetTickCount();
    e.sequence=phase==hk::Phase::Begin?1:phase==hk::Phase::Active?2:action.activePublished?3:2;
    journal[(journalHead+journalCount)%64]={e,action.alien};++journalCount;action.event=e;snapshot.sourceQueued=journalCount;
    if(phase==hk::Phase::Active)action.activePublished=true;}
unsigned Slot(uintptr_t request){if(request==action.attacker.body+0x3580)return 0;if(request==action.attacker.body+0x36D0)return 1;
    if(request==action.victim.body+0x3580)return 2;if(request==action.victim.body+0x36D0)return 3;return 4;}
bool RequestExact(const Command& c){return c.started&&Exact(c.actor)&&c.slot<4&&action.slotSerial[c.slot]==c.incarnation&&
    Word(c.request)==image+(c.type==7?0xEB1788:0xEB1398)&&Word(c.request+0x28)==c.type&&(!Word(c.request+0x24)||Word(c.request+0x24)==c.actor.body)&&
    Word(c.request+0x34)==c.pairs[0]&&Word(c.request+0x38)==c.pairs[1]&&Word(c.request+0x3C)==c.pairs[2]&&Word(c.request+0x40)==c.pairs[3];}
bool BindingsEmpty(const Command& c){const auto e=Entity(c.handle),vt=Word(e);if(!e||!vt)return false;
    using Count=unsigned(__thiscall*)(void*,void*);return reinterpret_cast<Count>(Word(vt+0x88))(reinterpret_cast<void*>(e),const_cast<uintptr_t*>(&c.handle))==0;}
bool Done(Command& c){if(!c.started)return true;if(c.drained)return true;if(!Exact(c.actor)){Fail("hiding_kill_command_actor_replaced");return false;}
    // A borrowed command's end may name nobody the callback could be matched with: it is over once its request has left the copy.
    if(c.processor&&!c.callback){const bool there=RequestExact(c)&&(Word(c.actor.body+0x3570)==c.request||Word(c.actor.body+0x3574)==c.request);
        if(there||(RequestExact(c)&&Word(c.request+0x48)))c.leftAt=0;
        else{const auto now=(std::max)(uint32_t(GetTickCount()),1u);if(!c.leftAt)c.leftAt=now;
            if(now-c.leftAt>world_animation::kStopGraceMs){c.callback=true;c.callbackAt=c.leftAt;if(!c.stopSent)c.finished=true;++snapshot.borrowedEnds;}}}
    // Callback and native bound-actor count prove retirement before touching
    // reused inline storage. A changed slot is never cancelled as the old one.
    if(c.callback&&BindingsEmpty(c)){
        if(c.slot<4&&action.slotSerial[c.slot]==c.incarnation){if(!RequestExact(c)){Fail("hiding_kill_command_identity_changed");return false;}
            if(Word(c.actor.body+0x3570)==c.request||Word(c.actor.body+0x3574)==c.request||(c.type==7&&Word(c.request+0x48)))return false;}
        c.drained=true;Release(c.trigger,true);Release(c.actorHandle);Release(c.handle);Release(c.shared);return true;}
    if(!RequestExact(c)){
        // Native completion can recycle an inline slot before its queued
        // callback is dispatched. Wait without touching/cancelling the new slot.
        if(GetTickCount()-action.startedAt>15000)Fail("hiding_kill_command_replaced_without_callback");return false;}return false;}
bool Stop(Command& c){if(Done(c))return true;if(snapshot.failed&&!RequestExact(c))return false;
    if(!c.stopSent){const auto e=Entity(c.handle);if(!e||!c.trigger||!RequestExact(c))return false;
        if(c.processor)FullPlayerTraversalCopyStop(c.processor,c.handle,c.trigger);
        else reinterpret_cast<Typed>(image+0x12C9A0)(reinterpret_cast<void*>(e+(c.type==7?0x20:0x18)),&c.handle,&c.trigger);c.stopSent=true;}return Done(c);}
// The authored animation plays on its actor: our exact request names the actor
// and the actor's current action is the hiding action18 (EADB58) of that body
// (the same readback as the receiver, player_hiding_native.cpp AnimationPlaying).
bool ActionReady(const Command& c){if(!RequestExact(c)||c.type!=7||Word(c.request+0x24)!=c.actor.body)return false;
    const auto a=Word(c.actor.body+0x36C);
    return (Word(c.actor.body+0x3570)==c.request||Word(c.actor.body+0x3574)==c.request)&&Word(a)==image+0xEADB58&&Word(a+4)==c.actor.body;}
bool KillGraphQuiet();
bool MakeGraph(){
    if(graphClosing)return false;
    if(graphLease.retired&&!private_hiding_graph::RearmIfRetired(graphLease))return false;
    if(graphLease.attempted){if(graphLease.ownerBody!=action.victim.body||graphLease.ownerId!=action.victim.id)return false;}
    else {graphLease.ownerBody=action.victim.body;graphLease.ownerId=action.victim.id;}
    const bool ready=private_hiding_graph::Create(graphLease,image,generation,Read);
    graphAttempted=graphLease.attempted;graphGeneration=graphLease.generation;
    graph=graphLease.composite;return ready&&KillGraphQuiet();
}
// The copy's part cannot be shown here: the attacker plays alone, the copy is outside at the end, as its owner is. Never a failure.
void SkipVictim(Command& c,const char* why){c.skipped=true;++snapshot.victimSkipped;snapshot.victimSkip=why;
    AIMP_WARN("hiding kill: the drag-out cannot be shown on the copy (%s); it is only put outside",why);}
bool PrepareCommand(Command& c,uint32_t leaf,const Pin& actor,uint8_t type){if(!MakeGraph())return false;
    if(!branch&&!Child(graph,action.event.hiding.path.ids[action.event.hiding.path.count-1],branch))return false;
    using Position=void(__cdecl*)(void*,const float*);reinterpret_cast<Position>(image+0x4BC500)(&branch,action.event.hiding.matrix);
    if(!Child(branch,leaf,c.handle))return false;const auto e=Entity(c.handle);const uintptr_t offset=type==7?0x20:0x18;
    if(Word(e+offset)!=image+(type==7?0xE34960:0xE32EE8))return false;c.actor=actor;c.type=type;
    using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);reinterpret_cast<Resolve>(image+0x5236A0)(reinterpret_cast<void*>(manager),&c.actorHandle,reinterpret_cast<void*>(actor.body+0x54));
    using Body=uintptr_t(__cdecl*)(void*);c.processor=c.named=0;
    if(action.remote&&type==7&&actor.body==action.victim.body&&(!c.actorHandle||reinterpret_cast<Body>(image+0x4B4810)(&c.actorHandle)!=actor.body)){
        FullPlayerNativeContext copy;const char* why="copy_not_current";
        if(!FullPlayerCopyContext(copy)||copy.body!=actor.body||(why=FullPlayerTraversalCopyActor(copy,c.actorHandle,c.processor))!=nullptr){
            c.processor=0;Release(c.actorHandle);SkipVictim(c,why);return true;}
        c.named=copy.local;}
    using Message=uintptr_t*(__thiscall*)(void*,uintptr_t*,void*,uint32_t,uint32_t,const void*);
    reinterpret_cast<Message>(image+0x526FF0)(reinterpret_cast<void*>(manager),&c.trigger,&c.actorHandle,0x10000000,0,nullptr);
    if(!c.trigger||Bound(reinterpret_cast<uintptr_t>(&c.trigger))!=(c.named?c.named:actor.body))return false;
    // Entity+88/+8C (checked here) are zero on idle and started
    // PlayAnimation commands alike (player_hiding_native.cpp PrepareCommand).
    if(c.processor)FullPlayerTraversalCopyPrepare(c.processor,c.handle,c.trigger);
    else if(type==7)reinterpret_cast<Typed>(image+0x130720)(reinterpret_cast<void*>(e+offset),&c.handle,&c.trigger);
    return true;}
bool Prepared(Command& c,uint32_t leaf,const Pin& actor,uint8_t type){
    if(!graph&& !MakeGraph()){if(!snapshot.failed&&graph)return false;Fail("hiding_kill_graph_factory_failed");return false;}
    if(!KillGraphQuiet())return false;
    if(!c.handle&&!c.skipped&&!PrepareCommand(c,leaf,actor,type)){Fail("hiding_kill_authored_command_prepare_failed");return false;}return true;}
// The request a start left on its actor (from the 14B210 hook, or after a borrowed start, which that hook leaves alone).
bool TakeRequest(Command& c,const Pin& actor,unsigned index,uintptr_t request){const auto slot=Slot(request);
    if(slot>=4||Word(request+0x28)!=(index==2?2:7)||(Word(request+0x24)&&Word(request+0x24)!=actor.body))return false;
    c.actor=actor;c.type=index==2?2:7;c.request=request;c.slot=slot;c.incarnation=action.slotSerial[slot];Copy(request+0x34,c.pairs,sizeof(c.pairs));c.started=true;
    c.startedAt=GetTickCount();Copy(actor.body+0x70,c.root,sizeof(c.root));++snapshot.started;return true;}
bool StartCommand(Command& c,uint32_t leaf,const Pin& actor,uint8_t type){if(c.started||c.skipped)return true;
    if(Word(actor.body+0x3570)||Word(actor.body+0x3574))return false;
    if(!Prepared(c,leaf,actor,type))return false;if(c.skipped)return true;
    if(c.processor){FullPlayerNativeContext copy;
        const bool on=FullPlayerCopyContext(copy)&&copy.body==actor.body&&FullPlayerTraversalCopyBegin(copy,c.processor,c.handle,c.trigger);
        const auto request=Word(actor.body+0x3574);
        if(on&&request&&TakeRequest(c,actor,1,request)&&RequestExact(c)){++snapshot.borrowedStarts;return true;}
        if(!c.started){Release(c.trigger,true);Release(c.actorHandle);Release(c.handle);Release(c.shared);SkipVictim(c,on?"start_made_no_request":"start_reached_nobody");return true;}
        Fail("hiding_kill_borrowed_request_changed");return false;}
    reinterpret_cast<Typed>(image+0x14B210)(reinterpret_cast<void*>(Entity(c.handle)+(type==7?0x20:0x18)),&c.handle,&c.trigger);
    if(!c.started||!RequestExact(c)){Fail("hiding_kill_native_command_not_enqueued");return false;}return true;}
// The kill leaves are ManualLoading CMD_PlayAnimation nodes: their interface
// load state (entity+0x20 +7C) stays 0 until a request_load completes (8), and
// the authored apply_start (130A70) starts only a loaded one. 14B210 does not
// check it: an unloaded kill animation finishes ~110 ms after its start, with
// nothing played. The authored graph requests the
// loads ahead (TriggerSelect_3 -> Alien leaf request_load -> load_requested ->
// player leaf request_load), links this private graph never runs, so request
// both here (PlayAnimation dispatcher 50E9A0: request_load -> vt+3D8 17A4F0)
// with the actor-bound trigger, and start once both read loaded. Only the
// level's shared instance loads (the private one stays 0); with it the host's kill of the copy plays 3.1 s
// like a native one.
constexpr uint32_t kKillLoadMs=4000,kAttackerLateMs=300;
// The level's own shared Hiding_logic instance (89BAE737, no parent link; the
// one the native graph loads its kill leaves in when an Alien spawns while the
// local player hides). Its matching leaf, retained in `out`.
bool SharedLeaf(uint32_t branchId,uint32_t leaf,uintptr_t& out){Release(out);
    const auto owner=Word(image+0x1354678),map=owner?Word(owner):0,count=map?Word(map+8):0,entries=map?Word(map+12):0;
    if(!entries||count>200000)return false;
    for(uint32_t i=0;i<count;++i){const auto allocation=Word(entries+8*i),e=Entity(allocation);
        if(!e||Word(e)!=image+0xFE1D2C||Word(e+0x10)!=0x89BAE737u||Word(e+8))continue;
        uintptr_t b=0;const bool found=Child(allocation,branchId,b)&&Child(b,leaf,out);Release(b);
        if(found&&Word(Entity(out)+0x20)==image+0xE34960)return true;Release(out);return false;}
    return false;}
bool Loaded(Command& c,uint32_t leaf,const Pin& actor){
    if(!Prepared(c,leaf,actor,7))return false;if(c.skipped)return true;const auto iface=Entity(c.handle)+0x20;
    if(!c.loadAt){c.loadState=Word(iface+0x7C);c.loadAt=GetTickCount();
        if(c.loadState!=8)reinterpret_cast<Typed>(image+0x17A4F0)(reinterpret_cast<void*>(iface),&c.handle,&c.trigger);
        // The private instance belongs to no streaming zone (entity vt+D4 walks
        // the parent chain; 17A4F0 loads only a zoned anim): also ask the level's
        // shared instance, whose load makes the same animation resident.
        if(c.loadState!=8&&SharedLeaf(action.event.hiding.path.ids[action.event.hiding.path.count-1],leaf,c.shared)){
            const auto shared=Entity(c.shared)+0x20;c.sharedState=Word(shared+0x7C);
            if(c.sharedState!=8)reinterpret_cast<Typed>(image+0x17A4F0)(reinterpret_cast<void*>(shared),&c.shared,&c.trigger);}}
    const bool sharedLoaded=c.shared&&Word(Entity(c.shared)+0x20+0x7C)==8;
    if(Word(iface+0x7C)!=8&&!sharedLoaded)return false;if(!c.loadedAt)c.loadedAt=GetTickCount();return true;}
// Twin evidence of what the kill's commands did (PlayerHidingKillNativeSnapshot::timeline).
void PublishTimeline(){const auto now=GetTickCount();
    for(unsigned i=0;i<3;++i){const auto& c=action.commands[i];auto& t=snapshot.timeline[i];t.started=c.started;
        t.loadState=c.loadState;t.sharedState=c.sharedState;t.loadMs=c.loadAt&&c.loadedAt?c.loadedAt-c.loadAt:0;if(!c.started)continue;
        t.ageMs=now-c.startedAt;t.readyMs=c.readyAt?c.readyAt-c.startedAt:0;t.callbackMs=c.callbackAt?c.callbackAt-c.startedAt:0;t.event=c.event;}
    const auto& v=action.commands[1];float root[3]{};
    if(v.started&&Copy(action.victim.body+0x70,root,sizeof(root))){
        const float dx=root[0]-v.root[0],dy=root[1]-v.root[1],dz=root[2]-v.root[2],d=sqrtf(dx*dx+dy*dy+dz*dz);
        if(d>snapshot.victimMoveM)snapshot.victimMoveM=d;}}
void ResetTimeline(){for(auto& t:snapshot.timeline)t={};snapshot.victimMoveM=0;}
// [net] spectate (game/spectate.h): the death leaf's blow downed the victim instead. CMD_Die itself ends either way (27C840
// answers "finished" without looking at the victim), so the kill drains like a pull-out: Ended(NativeComplete), alive.
bool Downed(){return action.source&&action.deathStarted&&(Word(action.victim.body+0x33C)&65535)&&spectate_gate::Shielded(action.victim.body);}
// The host's own drag-out by a Joe is over, or was not seen to its end: only references go back. Its commands and flags are the game's.
void WitnessEnd(bool complete){
    const bool world=manager&&Word(image+0x134EF40)==manager&&generation==CharacterSpawnGeneration();
    if(world&&sourceEnabled)Queue(hk::Phase::Ended,complete?hk::End::NativeComplete:hk::End::Cancelled);
    if(world)PublishTimeline();
    for(auto& c:action.commands){if(world){Release(c.trigger,true);Release(c.actorHandle);Release(c.handle);Release(c.shared);}c={};}
    if(world)Release(action.sourceBranchHandle);
    if(complete){++snapshot.completed;++snapshot.pullout.completed;snapshot.applied=action.event;}
    snapshot.pullout.reason=complete?"pullout_own_player_told":"pullout_own_player_not_seen_to_its_end";
    action={};snapshot.active=false;snapshot.retiring=false;snapshot.reason=snapshot.pullout.reason;}
constexpr uint32_t kWitnessStartMs=8000,kWitnessMs=15000;
void WitnessStep(){const auto age=GetTickCount()-action.startedAt;auto& a=action.commands[0];auto& v=action.commands[1];
    if(action.closing||snapshot.failed||!Lifetime()){WitnessEnd(false);return;}
    for(unsigned i=0;i<2;++i){auto& c=action.commands[i];if(c.started&&!c.readyAt&&ActionReady(c))c.readyAt=GetTickCount();}
    PublishTimeline();
    if(v.started&&!action.activePublished&&a.started)Queue(hk::Phase::Active);
    if(a.started&&v.started&&v.callback&&(a.callback||GetTickCount()-v.callbackAt>1000)){WitnessEnd(true);return;}
    if((!v.started&&age>kWitnessStartMs)||age>kWitnessMs)WitnessEnd(false);}
void Finish(){const bool dead=(Word(action.victim.body+0x33C)&65535)==0;PublishTimeline();dyingBody.store(0,std::memory_order_relaxed);
    // This machine's own player survives a pull-out (the client's) or an Alien's drag-out that downed it (either side's): its
    // own cupboard graph resets as after a retail drag-out (GetOut: Reset, Stop_camera, the owning locker's reset) before
    // the stance is published outside.
    if(Pulling()&&!action.source&&!action.remote&&!dead){
        if(PlayerHidingNativePulloutReset(action.victim.body))++snapshot.pullout.resets;else snapshot.pullout.reason="pullout_own_graph_reset_missing";}
    else if(!Pulling()&&!action.remote&&!dead&&!action.closing&&PlayerHidingNativePulloutReset(action.victim.body,action.sourceBranchHandle))++snapshot.survivedResets;
    Release(action.sourceBranchHandle);
    if(!Pulling()&&!dead&&!action.closing){++snapshot.survived;AIMP_INFO("hiding kill: the %s was dragged out and is down, not dead",action.remote?"copy":"own player");}
    if(!PlayerHidingNativeKillRetired(action.victim.body,dead,action.closing)){Fail("hiding_kill_stance_retirement_failed");return;}
    if(Pulling()){++snapshot.pullout.completed;if(!dead)snapshot.pullout.reason="pullout_completed_victim_outside";}
    if(action.source){if(sourceEnabled){Queue(hk::Phase::Ended,dead?hk::End::Dead:action.closing?hk::End::Cancelled:hk::End::NativeComplete);snapshot.applied=action.event;}}
    else {snapshot.applied=action.wanted;snapshot.pending=false;}
    ++snapshot.completed;snapshot.active=false;PublishIdentity({});action.used=false;Release(branch);
    // A completed kill cannot lend its native graph to a different participant.
    // Retire it immediately, while its original owner still exists, and only
    // permit the next action after the exact descendant/allocator receipts.
    // After a pull-out the Joe and the hider live on and their command requests keep the finished leaves:
    // the retirement hands those nodes over to them (private_hiding_graph Lease::handOverHeld).
    // The same holds for a victim that was downed instead of killed.
    graphLease.handOverHeld=Pulling()||!dead;
    if(graphLease.attempted&&!private_hiding_graph::RetireReady(graphLease)){graphClosing=true;graphReferencesReleased=false;}
    snapshot.retiring=graphClosing;snapshot.reason=graphClosing?"draining_completed_hiding_kill_graph":"native_hiding_kill_retired";}

// Only selected private hiding graph links execute. Box/pressure-pad/logic
// retain their original native filtering and bound Alien; UI/camera/global
// fan-out and all client-origin kill selection remain excluded.
struct Volume {uintptr_t graph=0,branch=0,box[2]{},array=0,volume[2]{};uint32_t ids[2]{},pairs[2][2]{};uint32_t idleAt=0,revision=0;bool valid=false,exposed=false,flareLive=false,flareOffered=false,hostSeen=false;};Volume volume,killVolume;
bool VolumeExact(const Volume& volume,unsigned i){return volume.box[i]&&Word(image+0x1308838)==volume.array&&Word(Entity(volume.box[i])+0x28)==volume.ids[i]&&
    volume.volume[i]==volume.array+volume.ids[i]*0x30&&Word(volume.volume[i]+0xC)==volume.pairs[i][0]&&Word(volume.volume[i]+0x10)==volume.pairs[i][1];}
bool BoxSet(Volume& volume,unsigned i,bool enable){if(!VolumeExact(volume,i)){Fail("hiding_kill_volume_identity_changed");return false;}
    if(bool(Word(volume.volume[i])&0x10000000u)!=enable)return true;
    uintptr_t trigger=0;reinterpret_cast<Typed>(image+(enable?0x15FF10:0x15FFB0))(reinterpret_cast<void*>(Entity(volume.box[i])+0x18),&volume.box[i],&trigger);
    return bool(Word(volume.volume[i])&0x10000000u)!=enable;}
bool InitVolume(Volume& volume,uintptr_t root){if(volume.graph)return volume.graph==root;if(!root)return true;volume.graph=root;volume.array=Word(image+0x1308838);
    const uint32_t branches[]={0xDEF5FEC9,0x57E3ABD8};for(unsigned i=0;i<2;++i){uintptr_t b=0;
        if(!Child(root,branches[i],b)||!Child(b,0xD23502D2,volume.box[i])){Release(b);Fail("hiding_kill_volume_missing");return false;}Release(b);
        const auto e=Entity(volume.box[i]);if(Word(e)!=image+0xE39150||Word(e+0x18)!=image+0xE38D90){Fail("hiding_kill_volume_type_changed");return false;}
        volume.ids[i]=Word(e+0x28);if(volume.ids[i]>65535||!volume.array){Fail("hiding_kill_volume_id_invalid");return false;}
        volume.volume[i]=volume.array+volume.ids[i]*0x30;volume.pairs[i][0]=Word(volume.volume[i]+0xC);volume.pairs[i][1]=Word(volume.volume[i]+0x10);}
    volume.valid=true;return true;}
bool KillGraphQuiet(){if(!graph)return true;if(!InitVolume(killVolume,graph))return false;bool quiet=true;
    for(unsigned i=0;i<2;++i)quiet=BoxSet(killVolume,i,false)&&quiet;return quiet;}
// Diagnostic: an Alien this host simulates (kind 1, spec+1F) whose own target
// selection (system body+34A8, record +10, target +42C) is the hidden copy.
// The authored kill volume's LogicGate_14 is allowed by LogicGateOr_2 =
// was_player_seen_hiding (2D88A3AF) || MT_Active (231C1C27); being hunted is
// not enough (a still hider is safe, `alien_hide_kill_host`).
bool AlienHuntsVictim(uintptr_t victim){if(!victim)return false;
    for(unsigned i=0;i<18;++i){const auto body=Word(image+0x1307A48+i*0xB0);if(!body||Word(body)!=image+0xEF5D80)continue;
        const auto spec=Word(body+0x64);if(!spec||Word(spec+4)!=1||!Byte(spec+0x1F))continue;
        const auto system=Word(body+0x34A8),record=system?Word(system+0x10):0;
        if(record&&Word(record+0x42C)==victim&&Word(record+0x430)==Word(victim+0x50))return true;}
    return false;}
// Host stand-in for the hidden copy's "Can NME NPC see Player" (Thinker_WhileGettingIn -> GatherAllnearbyNPCs
// -> FilterIsEnemyOfPlayer && FilterCanSeeTarget -> BustPlayer -> was_player_seen_hiding): the copy's private
// branch never runs it, and the client's own graph sees only passive replicas. An NPC this host simulates
// (Android or human, kind 2..9, spec+1F) whose own target selection is the copy while it climbs in saw it.
bool NpcHuntsVictim(uintptr_t victim){if(!victim)return false;
    for(unsigned i=0;i<18;++i){const auto body=Word(image+0x1307A48+i*0xB0);if(!body||body==victim||Word(body)!=image+0xEF5D80)continue;
        const auto spec=Word(body+0x64),kind=spec?Word(spec+4):0;if(kind<2||kind>9||!Byte(spec+0x1F)||!(Word(body+0x33C)&65535))continue;
        const auto system=Word(body+0x34A8),record=system?Word(system+0x10):0;
        if(record&&Word(record+0x42C)==victim&&Word(record+0x430)==Word(victim+0x50))return true;}
    return false;}
// Sets a branch VariableBool (interface EA1748, set_true 212FA0 / set_false
// 212FC0) to `want` and reads it back.
bool Mirror(uintptr_t branchHandle,uint32_t id,bool want,bool& value){uintptr_t h=0,trigger=0;
    if(!Child(branchHandle,id,h)||Word(Entity(h)+0x14)!=image+0xEA1748){Release(h);Fail("hiding_kill_verdict_flag_missing");return false;}
    if(bool(Byte(Entity(h)+0x20))!=want)reinterpret_cast<Typed>(image+(want?0x212FA0:0x212FC0))(reinterpret_cast<void*>(Entity(h)+0x14),&h,&trigger);
    value=Byte(Entity(h)+0x20)!=0;Release(h);if(value!=want){Fail("hiding_kill_verdict_flag_readback_failed");return false;}return true;}
// The copy's occupied-spot search flare (hiding_search_flare_policy.h). A local
// hide offers it on intro.command_started through the TriggerRandom
// Randomise_WhetherSearchHappens: 3 in 4 allow, 1 in 4 suspend (twin: in the private branch that link fires before the
// receiver publishes the hide, so the gate never saw an offer). VolumeTick
// makes the same draw once per hide and runs the Combi's own allow/suspend: the
// generic entity methods 51D9F0 -> 538E10 (allow: entity state +4 &= ~0x800) /
// 538DE0 (suspend: |= 0x800). Suspended again when the copy leaves (Exit) or
// the volume stops (Outside, the kill, retirement), as the branch's Exit/Reset
// do for a local hider; those authored sources never run in the private branch.
// searchFlare: 1 suspended, 0 allowed, -1 unknown.
using EntityState=bool(__stdcall*)(uintptr_t*,uintptr_t*);EntityState flareSuspend=nullptr,flareAllow=nullptr;
uint32_t flareSeed=0;
int FlareState(uintptr_t branchHandle){uintptr_t h=0;int state=-1;
    if(Child(branchHandle,hiding_search_flare::Combi,h))state=(Word(Entity(h)+4)&0x800)?1:0;Release(h);return state;}
bool FlareCall(uintptr_t branchHandle,EntityState method){uintptr_t h=0,trigger=0;bool done=false;
    if(method&&Child(branchHandle,hiding_search_flare::Combi,h)){method(&h,&trigger);done=true;}Release(h);return done;}
// The Combi's descendants (composite children: entity+2C -> +8 count, +C
// allocations): how many there are and how many still carry the suspended bit
// once the Combi itself is allowed; `allow` clears them through the same 538E10.
void FlareDescend(uintptr_t allocation,unsigned depth,bool allow){const auto e=Entity(allocation);if(!e||depth>8)return;
    const auto state=Word(e+4);++snapshot.searchNodes;snapshot.searchStateOr|=state;
    if(depth&&(state&0x800)){++snapshot.searchNodesSuspended;
        if(allow&&flareAllow){uintptr_t h=0,trigger=0;Retain(h,allocation);flareAllow(&h,&trigger);Release(h);
            if(!(Word(e+4)&0x800))++snapshot.searchNodesAllowed;}}
    if(Word(e)!=image+0xFE1D2C)return;
    const auto list=Word(e+0x2C),count=list?Word(list+8):0,items=list?Word(list+12):0;
    if(!items||count>512)return;
    for(uint32_t i=0;i<count;++i)FlareDescend(Word(items+4*i),depth+1,allow);}
void FlareOffer(Volume& v,uintptr_t branchHandle){if(v.flareOffered)return;v.flareOffered=true;++snapshot.searchOffers;
    if(!flareSeed)flareSeed=GetTickCount()|1;flareSeed=flareSeed*1103515245u+12345u;
    if(((flareSeed>>16)&3)==1){++snapshot.searchSuspended;return;}   // Random_2: the flare stays suspended
    if(FlareCall(branchHandle,flareAllow)){++snapshot.searchAllowed;v.flareLive=true;
        // The allowed Combi was never searched (search.started 0 in ten hunts). Measure
        // whether its children stay suspended (538E10 sets only the Combi; an authored allow arrives
        // through the composite's link dispatch). Clearing them (allow=true) is not validated live yet.
        uintptr_t h=0;snapshot.searchNodes=snapshot.searchNodesSuspended=snapshot.searchNodesAllowed=snapshot.searchStateOr=0;
        if(Child(branchHandle,hiding_search_flare::Combi,h))FlareDescend(h,0,false);Release(h);}}
void FlareSuspend(Volume& v){v.flareOffered=false;if(!v.flareLive||!v.branch)return;v.flareLive=false;
    if(FlareState(v.branch)==0&&FlareCall(v.branch,flareSuspend))++snapshot.searchCancelled;}
// The FlareTask entities (entity vt EA72E0) under a Combi and their native task
// ([[entity+24]]: its area +18, registered +24, position +28; 356B30 sets it).
struct FlareTaskSeen {uintptr_t entity=0,task=0,area=0;uint32_t kind=0,state=0,registered=0;float pos[3]{},world[3]{};};
bool EntityWorld(uintptr_t entity,float out[3]){float m[12]{};using Matrix=float*(__thiscall*)(void*,float*);
    __try{reinterpret_cast<Matrix>(image+0x4C2900)(reinterpret_cast<void*>(entity),m);}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    out[0]=m[3];out[1]=m[7];out[2]=m[11];return true;}
// Twin evidence: where each Box_1 (D23502D2) stands, the copy's private one
// (volume.box) and the level's shared instance's (89BAE737, what a local hider's
// kill uses): the entity's world matrix (4C2900) and its trigger-volume entry
// ([1308838] + id*30h). A private box placed differently from the shared one
// would take the Alien at a different distance than retail.
bool SharedChild(uint32_t branchId,uint32_t leaf,uintptr_t& out){Release(out);
    const auto owner=Word(image+0x1354678),map=owner?Word(owner):0,count=map?Word(map+8):0,entries=map?Word(map+12):0;
    if(!entries||count>200000)return false;
    for(uint32_t i=0;i<count;++i){const auto allocation=Word(entries+8*i),e=Entity(allocation);
        if(!e||Word(e)!=image+0xFE1D2C||Word(e+0x10)!=0x89BAE737u||Word(e+8))continue;
        uintptr_t b=0;const bool found=Child(allocation,branchId,b)&&Child(b,leaf,out);Release(b);return found;}
    return false;}
void BoxSee(uintptr_t handle,PlayerHidingKillNativeSnapshot::BoxSeen& s){s={};const auto e=Entity(handle);if(!e||Word(e)!=image+0xE39150)return;
    using Matrix=float*(__thiscall*)(void*,float*);
    __try{reinterpret_cast<Matrix>(image+0x4C2900)(reinterpret_cast<void*>(e),s.matrix);}__except(EXCEPTION_EXECUTE_HANDLER){return;}
    s.id=Word(e+0x28);const auto array=Word(image+0x1308838);if(array&&s.id<65536)Copy(array+s.id*0x30,s.entry,sizeof(s.entry));
    if(s.entry[8])Copy(s.entry[8],s.shape,sizeof(s.shape));s.valid=true;}
uint32_t boxSeenAt=0;
void BoxProbe(){const auto now=GetTickCount();if(boxSeenAt&&now-boxSeenAt<2000)return;boxSeenAt=now;
    const uint32_t branches[]={0xDEF5FEC9,0x57E3ABD8};
    for(unsigned i=0;i<2;++i){if(volume.box[i])BoxSee(volume.box[i],snapshot.boxPrivate[i]);
        uintptr_t h=0;if(SharedChild(branches[i],0xD23502D2,h))BoxSee(h,snapshot.boxShared[i]);Release(h);}}
unsigned FlareTasks(uintptr_t allocation,unsigned depth,FlareTaskSeen* out,unsigned n,unsigned max){const auto e=Entity(allocation);if(!e||depth>8||n>=max)return n;
    if(Word(e)==image+0xEA72E0){auto& s=out[n++];s.entity=e;s.state=Word(e+4);const auto holder=Word(e+0x24);s.task=holder?Word(holder):0;EntityWorld(e,s.world);
        if(s.task){s.kind=Word(s.task+0x10);s.area=Word(s.task+0x18);s.registered=Word(s.task+0x24);Copy(s.task+0x28,s.pos,sizeof(s.pos));}return n;}
    if(Word(e)!=image+0xFE1D2C)return n;
    const auto list=Word(e+0x2C),count=list?Word(list+8):0,items=list?Word(list+12):0;
    if(!items||count>512)return n;
    for(uint32_t i=0;i<count&&n<max;++i)n=FlareTasks(Word(items+4*i),depth+1,out,n,max);return n;}
// The private Combi's flare task at the copy's cupboard (hiding_search_flare_policy.h
// TaskPoint). Without this it kept the world point of the private graph's spawn
// at the identity matrix, 52 m from the copy, and the Alien's HIDING_PLAYER job
// never had the occupied cupboard as a candidate: no natural locker search.
using SetTaskPosition=void(__thiscall*)(void*,const float*);SetTaskPosition taskPosition=nullptr;
uint32_t flareSyncAt=0;
void FlareSync(uintptr_t selected,const PlayerHidingState& state,uintptr_t victim){namespace hsf=hiding_search_flare;
    const auto now=GetTickCount();if(!taskPosition||(flareSyncAt&&now-flareSyncAt<500))return;flareSyncAt=now;
    float v[3]{};if(!victim||!Copy(victim+0x70,v,sizeof(v)))return;
    FlareTaskSeen t[8];unsigned n=0;{uintptr_t h=0;if(Child(selected,hsf::Combi,h))n=FlareTasks(h,0,t,0,8);Release(h);}
    snapshot.searchTasks=0;
    for(unsigned i=0;i<n;++i){if(!t[i].task)continue;++snapshot.searchTasks;float placed[3]{};
        if(!hsf::TaskPoint(t[i].world,state.matrix,v,placed)){++snapshot.searchTaskUnplaced;snapshot.searchTaskDistance=hsf::Distance(t[i].pos,v);continue;}
        if(hsf::TaskStale(t[i].pos,placed)){taskPosition(reinterpret_cast<void*>(t[i].task),placed);
            float back[3]{};Copy(t[i].task+0x28,back,sizeof(back));
            if(hsf::TaskStale(back,placed)){Fail("hiding_kill_flare_task_readback_failed");return;}++snapshot.searchTaskMoves;
            AIMP_INFO("hiding search: the copy's flare task %08X moved from %.2f %.2f %.2f to %.2f %.2f %.2f (%.2f m from the copy, area %08X)",
                unsigned(t[i].task),t[i].pos[0],t[i].pos[1],t[i].pos[2],back[0],back[1],back[2],hsf::Distance(back,v),unsigned(t[i].area));
            std::memcpy(t[i].pos,back,sizeof(back));}
        snapshot.searchTaskDistance=hsf::Distance(t[i].pos,v);}}
// Retail's adaptive Alien gates the occupied-cupboard search itself. The
// HIDING_PLAYER job (vtable ED7458) scores the occupied flare as its kind-6
// candidate (36B9B0), admitted only once the job's +94 timer has run out
// (2C47A0); its select step 36E2A0 restarts that timer (10 s, EF1C18) on every
// step unless 411770([world 12F0C88]+A8, body, 0x80) holds: the Alien
// progression object's flag 0x80, or the mode [[world+88]+28] == 3. 4117C0 sets
// 0x80 once the count at +10 reaches 5 (10 in mode 4); the only increment of +10
// is 411AF0 from the job's begin 357E50 (one per HIDING_PLAYER search begun by an
// Alien, whichever player it hunts). TECH_COMMS CHSV01 starts at 0 (host dumps:
// flags 0, count 0, mode 1), so an Alien first searches a
// hider's cupboard after its fifth hiding search; a twin hunt sees one or two.
// Twin only: [debug] alien_locker_search_learned starts the host's Alien
// learned, through that same native increment.
using Learn=void(__thiscall*)(void*);Learn learnHidingSearch=nullptr;
void ReadProgression(){const auto world=Word(image+0x12F0C88),p=world?Word(world+0xA8):0,m=world?Word(world+0x88):0;
    snapshot.progressionValid=p!=0;if(!p)return;snapshot.progressionFlags=Word(p+4);snapshot.progressionSearches=Word(p+0x10);
    snapshot.progressionMode=m?Word(m+0x28):0;snapshot.lockerSearchLearned=snapshot.progressionMode==3||(snapshot.progressionFlags&0x80);}
void LearnLockerSearch(){ReadProgression();
    if(!learnHidingSearch||!twin::Active()||!Config::Get().debugAlienLockerSearchLearned||!Host()||!snapshot.progressionValid)return;
    const auto p=Word(Word(image+0x12F0C88)+0xA8);
    for(unsigned i=0;i<12&&!(Word(p+4)&0x80);++i){learnHidingSearch(reinterpret_cast<void*>(p));++snapshot.progressionLearned;}
    const bool was=snapshot.lockerSearchLearned;ReadProgression();
    if(!was&&snapshot.lockerSearchLearned)AIMP_WARN("hiding search: [debug] alien_locker_search_learned (twin only): the Alien progression counts %u hiding searches, flags %08X",
        snapshot.progressionSearches,snapshot.progressionFlags);}
// Evidence: HIDING_PLAYER jobs (type 6: [[[body+34DC]+424]+4]+C) begun by an
// Alien this host simulates while its own selection is the hidden copy.
uintptr_t hidingJob[18]{};
void HidingJobs(uintptr_t victim){
    for(unsigned i=0;i<18;++i){const auto body=Word(image+0x1307A48+i*0xB0);uintptr_t job=0;
        if(body&&Word(body)==image+0xEF5D80){const auto spec=Word(body+0x64),system=Word(body+0x34A8),record=system?Word(system+0x10):0;
            if(spec&&Word(spec+4)==1&&Byte(spec+0x1F)&&record&&Word(record+0x42C)==victim){const auto mgr=Word(body+0x34DC),role=mgr?Word(mgr+0x424):0;
                job=role?Word(role+4):0;if(job&&Word(job+0xC)!=6)job=0;}}
        if(job&&job!=hidingJob[i])++snapshot.searchHidingJobs;hidingJob[i]=job;}}
// The locker search of the copy's cupboard, relayed to the client (HKS1,
// net/hiding_search_wire.h). Retail: the occupied spot's Combi flare fires
// Alien_started -> StartedLockerSearch; the hider's breath-hold QTE (its own
// pad) decides; FailQTE -> TriggerBindCharacter_14 (AttackingCharacter, the
// searcher) -> ClosestNPC_Attacks. Here the copy's private branch never runs
// StartedLockerSearch (its outputs stay denied: the host's own QTE monitors
// would start); the client runs it on its own player and returns its graph's
// verdict, and a Failed verdict triggers this branch's ClosestNPC_Attacks
// (LogicOnce trigger, interface vt+284 = 1B4A00) with a TriggerInfo bound to
// the searching Alien. Its on_success is then the ordinary DE4F553F grant
// (PlayerHidingKillNativeOutput) and HKL1. No verdict = survived.
namespace sw=hiding_search_wire;
constexpr uint32_t kLeverSearchMs=6000;
struct Search {PlayerHidingSearchSnapshot s;uint32_t hide=0;Pin alienPin;uintptr_t naturalAlien=0;uint32_t naturalAt=0;bool naturalEnd=false;};
Search search;uint32_t searchSerial=0,searchHide=0;
uintptr_t HuntingAlien(uintptr_t victim,float& distance){distance=-1;if(!victim)return 0;float v[3]{};if(!Copy(victim+0x70,v,sizeof(v)))return 0;
    for(unsigned i=0;i<18;++i){const auto body=Word(image+0x1307A48+i*0xB0);if(!body||Word(body)!=image+0xEF5D80)continue;
        const auto spec=Word(body+0x64);if(!spec||Word(spec+4)!=1||!Byte(spec+0x1F)||!(Word(body+0x33C)&65535))continue;
        const auto system=Word(body+0x34A8),record=system?Word(system+0x10):0;
        if(!record||Word(record+0x42C)!=victim||Word(record+0x430)!=Word(victim+0x50))continue;
        float a[3]{};if(!Copy(body+0x70,a,sizeof(a)))continue;const float dx=a[0]-v[0],dy=a[1]-v[1],dz=a[2]-v[2];
        distance=sqrtf(dx*dx+dy*dy+dz*dz);return body;}
    return 0;}
void SearchBegin(uintptr_t alien,const PlayerHidingState& state,bool natural){auto& s=search.s;
    NpcPositionActor actor;if(!CaptureAlien(alien,actor)||!actor.health){s.reason="search_alien_not_captured";return;}
    const bool lever=s.leverArmed;const float radius=s.leverRadius;const auto counters=s;
    s={};s.begins=counters.begins+1;s.ends=counters.ends;s.started=counters.started;s.won=counters.won;s.failed=counters.failed;s.refused=counters.refused;
    s.timeouts=counters.timeouts;s.grants=counters.grants;s.late=counters.late;s.leverArmed=false;s.leverRadius=radius;(void)lever;
    s.serial=++searchSerial;s.hidingRevision=state.revision;s.startedMs=GetTickCount();s.active=true;s.natural=natural;s.alien=actor;
    search.alienPin=PinBody(alien);search.hide=searchHide;search.naturalEnd=false;s.reason=natural?"searching_natural":"searching_lever";
    AIMP_INFO("hiding search: serial %u %s search of the copy's cupboard by Alien %u (hiding revision %u)",s.serial,natural?"natural":"lever",actor.id,state.revision);}
void SearchEnd(const char* why){auto& s=search.s;if(!s.active)return;s.active=false;s.ended=true;s.endedMs=GetTickCount();++s.ends;s.reason=why;}
// Triggers the selected branch's ClosestNPC_Attacks with the searching Alien bound.
bool SearchGrant(uintptr_t selected){const auto alien=search.alienPin.body;
    if(!Exact(search.alienPin)||!(Word(alien+0x33C)&65535))return false;
    uintptr_t once=0,actor=0,trigger=0;bool done=false;
    if(Child(selected,0x3A94A641,once)&&Word(Entity(once))==image+0xE62738&&Word(Entity(once)+0x14)==image+0xE62398){
        using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);reinterpret_cast<Resolve>(image+0x5236A0)(reinterpret_cast<void*>(manager),&actor,reinterpret_cast<void*>(alien+0x54));
        using Message=uintptr_t*(__thiscall*)(void*,uintptr_t*,void*,uint32_t,uint32_t,const void*);
        if(actor)reinterpret_cast<Message>(image+0x526FF0)(reinterpret_cast<void*>(manager),&trigger,&actor,0x10000000,0,nullptr);
        if(trigger&&Bound(reinterpret_cast<uintptr_t>(&trigger))==alien){const auto iface=Entity(once)+0x14;
            reinterpret_cast<Typed>(Word(Word(iface)+0x284))(reinterpret_cast<void*>(iface),&once,&trigger);done=true;}}
    Release(trigger,true);Release(actor);Release(once);return done;}
// No hidden copy (it left, the kill runs, the receiver retired): the search
// ends; a verdict still settles it, a Failed one too late to kill.
void SearchIdle(){auto& s=search.s;SearchEnd("search_ended_hider_left");search.naturalAlien=0;
    if(!s.serial||s.resolved==s.serial)return;
    if(sw::Final(sw::Verdict(s.verdict))){if(s.verdict==uint8_t(sw::Verdict::Failed)&&!s.applied){s.applied=true;++s.late;s.reason="qte_failed_after_hide_changed";}s.resolved=s.serial;return;}
    if(GetTickCount()-s.startedMs>kPeerReceiptMs){++s.timeouts;s.timedOut=true;s.resolved=s.serial;s.reason="qte_verdict_timeout_survived";}}
void SearchTick(uintptr_t selected,const PlayerHidingState& state,uintptr_t victim){auto& s=search.s;const auto now=GetTickCount();
    if(volume.revision&&volume.revision!=searchHide){searchHide=volume.revision;}
    float distance=-1;const auto hunter=HuntingAlien(victim,distance);s.alienDistance=distance;
    // A new hide may be searched again (CanStartQTE is reset by the branch's Reset).
    const bool searchedThisHide=s.serial&&search.hide==searchHide;
    if(!s.active&&!searchedThisHide&&state.phase==PlayerHidingPhase::Idle){
        if(search.naturalAlien&&now-search.naturalAt<2000)SearchBegin(search.naturalAlien,state,true);
        else if(s.leverArmed&&hunter&&distance>=0&&distance<=s.leverRadius){SearchBegin(hunter,state,false);s.leverArmed=false;}}
    search.naturalAlien=0;
    if(s.active){
        if(state.phase!=PlayerHidingPhase::Idle)SearchEnd("search_ended_hider_moved");
        else if(s.natural?search.naturalEnd:now-s.startedMs>=kLeverSearchMs)SearchEnd("search_ended");}
    if(!s.serial||s.resolved==s.serial)return;
    // The client's verdict. Failed: the authored FailQTE -> ClosestNPC_Attacks,
    // for the same hide only, while the searcher lives.
    if(s.verdict==uint8_t(sw::Verdict::Failed)&&!s.applied){s.applied=true;s.resolved=s.serial;
        if(search.hide!=searchHide||state.phase!=PlayerHidingPhase::Idle){++s.late;s.reason="qte_failed_after_hide_changed";return;}
        if(SearchGrant(selected)){++s.grants;s.reason="qte_failed_closest_npc_attacks";}else s.reason="qte_failed_searcher_gone";return;}
    if(sw::Final(sw::Verdict(s.verdict))){s.resolved=s.serial;return;}
    // No verdict (the client stalled or never received the search): the search
    // passes, as for a hider who held its breath. Bounded by the peer receipt window.
    if(now-s.startedMs>kPeerReceiptMs){++s.timeouts;s.timedOut=true;s.resolved=s.serial;s.reason="qte_verdict_timeout_survived";}
}
bool VolumeTick(){uintptr_t root=0,selected=0,victim=0;PlayerHidingState state;
    const bool active=PlayerHidingNativeKillVolume(root,selected,state,victim)&&Host()&&sourceEnabled&&!action.used&&!snapshot.failed&&!snapshot.retiring;
    ++snapshot.volumeTicks;snapshot.volumeActive=active;snapshot.volumeBox=-1;
    if(twin::Active())BoxProbe();
    snapshot.busted=active&&volume.idleAt&&GetTickCount()-volume.idleAt>=1000;
    if(!InitVolume(volume,root))return false;bool quiet=true;if(!volume.graph)return true;
    for(unsigned i=0;i<2;++i){const bool enabled=active&&Word(Entity(selected)+12)==(i?0x57E3ABD8:0xDEF5FEC9);
        if(enabled)snapshot.volumeBox=int(i);
        if(enabled){if(state.phase==PlayerHidingPhase::Enter&&volume.revision!=state.revision){
            uintptr_t once=0,trigger=0;if(!Child(selected,0x3A94A641,once)||Word(Entity(once))!=image+0xE62738||Word(Entity(once)+0x14)!=image+0xE62398){Release(once);Fail("hiding_kill_logic_once_missing");return false;}
            reinterpret_cast<Typed>(image+0x128520)(reinterpret_cast<void*>(Entity(once)+0x14),&once,&trigger);
            if(Byte(Entity(once)+0x20)){Release(once);Fail("hiding_kill_logic_once_reset_failed");return false;}Release(once);volume.revision=state.revision;}
            if(state.phase==PlayerHidingPhase::Enter)volume.idleAt=0;else if(state.phase==PlayerHidingPhase::Idle&&!volume.idleAt)volume.idleAt=GetTickCount();
            uintptr_t h=0;int variant=state.alienVariant-1;using SetInt=bool(__thiscall*)(void*,void*,const int*);
            if(!Child(selected,0x850C6DFF,h)||Word(Entity(h)+0x14)!=image+0xE7FD40){Release(h);Fail("hiding_kill_variant_missing");return false;}
            // No Alien yet (variant 0): the branch keeps its authored default; only a Joe can take the box then.
            if(state.alienVariant){reinterpret_cast<SetInt>(image+0x1F4A40)(reinterpret_cast<void*>(Entity(h)+0x14),&h,&variant);
                if(int32_t(Word(Entity(h)+0x20))!=variant){Release(h);Fail("hiding_kill_variant_readback_failed");return false;}}Release(h);
            if(!Child(selected,0x795739D3,h)||Word(Entity(h)+0x14)!=image+0xEA1748){Release(h);Fail("hiding_kill_hiding_flag_missing");return false;}
            uintptr_t trigger=0;reinterpret_cast<Typed>(image+0x212FA0)(reinterpret_cast<void*>(Entity(h)+0x14),&h,&trigger);
            if(!Byte(Entity(h)+0x20)){Release(h);Fail("hiding_kill_flag_readback_failed");return false;}Release(h);volume.branch=selected;
            if(!Child(selected,0x63C3FCA2,h)||Word(Entity(h)+0x14)!=image+0xE62880){Release(h);Fail("hiding_kill_logic_switch_missing");return false;}
            const bool busted=volume.idleAt&&GetTickCount()-volume.idleAt>=1000;
            reinterpret_cast<Typed>(image+(busted?0x1B4D20:0x1B4D60))(reinterpret_cast<void*>(Entity(h)+0x14),&h,&trigger);
            if(bool(Byte(Entity(h)+0x20))!=busted){Release(h);Fail("hiding_kill_logic_switch_readback_failed");return false;}Release(h);
            snapshot.hunted=AlienHuntsVictim(victim);
            SearchTick(selected,state,victim);
            if(Config::Get().hidingSearchFlare){
                if(state.phase==PlayerHidingPhase::Exit)FlareSuspend(volume);
                else if(state.phase==PlayerHidingPhase::Enter||state.phase==PlayerHidingPhase::Idle)FlareOffer(volume,selected);
                snapshot.searchFlare=FlareState(selected);
                if(state.phase==PlayerHidingPhase::Enter||state.phase==PlayerHidingPhase::Idle){FlareSync(selected,state,victim);HidingJobs(victim);}}
            // The client's own game decides whether it gave itself away, exactly
            // as for a local hider: BustPlayer (it tried to leave with an enemy
            // right outside) sets was_player_seen_hiding, the raised motion
            // tracker MT_Active. Mirror both into this branch; a new exposure
            // re-fires the box like the authored TriggerBindCharacter_17
            // (Box_1 disable + enable), so an Alien already inside counts.
            // The host's own NPCs decide whether one saw the copy climb in (NpcHuntsVictim, the getting-in
            // window: Enter and the first second idle, as Thinker_WhileGettingIn until FinishedEntering).
            if(!volume.hostSeen&&(state.phase==PlayerHidingPhase::Enter||(state.phase==PlayerHidingPhase::Idle&&volume.idleAt&&
               GetTickCount()-volume.idleAt<1000))&&NpcHuntsVictim(victim)){volume.hostSeen=true;++snapshot.pullout.hostSeen;
                AIMP_INFO("hiding pull-out: a hunting NPC saw the copy climb in (was_player_seen_hiding, hiding revision %u)",state.revision);}
            const bool seen=state.seen||volume.hostSeen;
            if(!Mirror(selected,0x2D88A3AF,seen,snapshot.seenHiding)||!Mirror(selected,0x231C1C27,state.motionTracker,snapshot.motionTracker))return false;
            const bool exposed=seen||state.motionTracker;
            if(exposed&&!volume.exposed){++snapshot.exposures;if(!BoxSet(volume,i,false))quiet=false;}
            volume.exposed=exposed;
        }
        if(!BoxSet(volume,i,enabled))quiet=false;
    }if(!active){volume.exposed=false;volume.hostSeen=false;FlareSuspend(volume);SearchIdle();}return quiet;
}
// A cancelled or failed action whose own clean-up does not end: everything of ours is given back, the victim is freed, the engine
// keeps the rest (the graph hands over nodes a request still names). It used to hold the copy, and so the host, for good.
void Abandon(const char* why){
    const bool world=manager&&Word(image+0x134EF40)==manager&&generation==CharacterSpawnGeneration();
    AIMP_WARN("hiding kill: the action is given up: %s (%s)",why,snapshot.reason);
    for(auto& c:action.commands){
        if(world){
            if(c.started&&!c.drained&&RequestExact(c)&&Word(c.actor.body+0x3570)==c.request)*reinterpret_cast<volatile uint32_t*>(c.request+0x2C)=4u;
            Release(c.trigger,true);Release(c.actorHandle);Release(c.handle);Release(c.shared);}
        c={};}
    const bool victim=world&&Exact(action.victim);
    if(victim)PlayerHidingNativeKillRetired(action.victim.body,(Word(action.victim.body+0x33C)&65535)==0,true);
    if(world){Release(action.sourceBranchHandle);Release(branch);}else action.sourceBranchHandle=branch=0;
    dyingBody.store(0,std::memory_order_relaxed);PublishIdentity({});
    action.used=action.closing=false;snapshot.active=snapshot.pending=false;graphLease.handOverHeld=true;
    if(graphLease.attempted&&!private_hiding_graph::RetireReady(graphLease)){graphClosing=true;graphReferencesReleased=false;}
    snapshot.retiring=graphClosing;}
void Settled(){if(snapshot.failed&&!snapshot.prepared&&!sourceEnabled&&!action.used&&!snapshot.retiring&&!graphClosing)snapshot.failed=false;}
constexpr uint32_t kAbandonMs=10000;
void RetireGraphs(){
    if(!graphClosing||action.used)return;
    if(!graphReferencesReleased){
        for(const auto& c:action.commands)if(c.started&&!c.drained){Fail("hiding_kill_command_borrower_not_drained");return;}
        // The graph of a drag-out that is over has been taken down already, and only the boxes borrowed since are left to give back. Asked for its retirement once more it
        // refuses: this half then failed in every frame anew, a restart of hiding waited 15 s for it, and no later drag-out was shown here.
        const bool gone=private_hiding_graph::RetireReady(graphLease)&&!PlayerHidingNativeTwinUnrepaired();
        if(!gone&&!private_hiding_graph::PrepareRetirement(graphLease,image,CharacterSpawnGeneration())){
            Fail(private_hiding_graph::Read(graphLease).reason);return;}
        // Borrowed ordinary-root Box pins must drain before its own adapter
        // captures/releases that graph. Own-root pins are retained independently
        // by this lease's complete descendant closure before they are dropped.
        for(auto* v:{&volume,&killVolume}){for(auto& box:v->box)Release(box);*v={};}
        for(auto& c:action.commands){
            Release(c.trigger,true);Release(c.actorHandle);Release(c.handle);Release(c.shared);}
        Release(branch);graph=0;graphReferencesReleased=true;
    }
    const auto result=private_hiding_graph::Retire(graphLease,image,CharacterSpawnGeneration());
    if(result==private_hiding_graph::Retirement::Refused){Fail(private_hiding_graph::Read(graphLease).reason);return;}
    if(result==private_hiding_graph::Retirement::Ready){graphClosing=false;snapshot.retiring=false;snapshot.reason="native_hiding_kill_graph_retired";}
    else snapshot.retiring=true;
}
bool AllowedLeaf(uint32_t id){switch(id){case 0x492C620E:case 0x1A3B30BC:case 0x0FE3F8AE:case 0x63C3FCA2:case 0x29FA433A:
    case 0x5A869750:case 0x3A94A641:case 0x795739D3:case 0x6799591B:case 0x2A47DFD0:case 0x95BAB42E:return true;default:return false;}}
// The authored occupied-spot search flare of the selected branch
// (hiding_search_flare_policy.h). frame: 4BE0D0's ebp; [ebp+C] -> the output key.
bool SearchFlareLink(uintptr_t source,uintptr_t target,uintptr_t frame){
    if(!target||!Config::Get().hidingSearchFlare)return false;
    uintptr_t root=0,selected=0,victim=0;PlayerHidingState state;
    // The receiver's own selected branch, not volume.branch: the intro's
    // command_started may fire before this frame's VolumeTick saw the Enter.
    if(!PlayerHidingNativeKillVolume(root,selected,state,victim)||!selected)return false;
    namespace hsf=hiding_search_flare;
    const auto kind=hsf::Classify(hsf::Describe(source,selected,Word),hsf::Describe(target,selected,Word));
    switch(kind){
    case hsf::Link::Offer:break;  // drawn by FlareOffer instead
    case hsf::Link::Decide:if(Word(Word(frame+0xC))==hsf::Random2)++snapshot.searchSuspended;else ++snapshot.searchAllowed;break;
    case hsf::Link::Internal:++snapshot.searchInternal;break;
    // The searcher is the output's bound character (4BE0D0's message, [ebp+10]).
    case hsf::Link::Searched:++snapshot.searchStarted;snapshot.lastSearchMs=GetTickCount();
        search.naturalAlien=Bound(Word(frame+0x10));search.naturalAt=GetTickCount();break;
    case hsf::Link::Finished:++snapshot.searchFinished;search.naturalEnd=true;break;
    default:break;}
    return hsf::Allowed(kind);
}
uintptr_t __stdcall LinkTarget(uintptr_t sourceHandle,uintptr_t link,uintptr_t frame){const auto source=Entity(Word(sourceHandle));
    if(PlayerHidingKillNativePrivate(source))return 0;
    if(!PlayerHidingNativePrivateEntity(source))return 1;
    if(!Host()||!sourceEnabled||action.used||snapshot.failed||snapshot.retiring){++snapshot.linksDenied;return 0;}
    const auto parent=Word(source+8),target=Entity(Word(link+8));
    const bool allowed=(parent==volume.branch&&target&&Word(target+8)==parent&&AllowedLeaf(Word(target+12)))||
        SearchFlareLink(source,target,frame);
    ++(allowed?snapshot.linksAllowed:snapshot.linksDenied);return allowed;}
using Construct=void*(__thiscall*)(void*,uint32_t);Construct constructOriginal=nullptr;
void* __fastcall ConstructCommand(void* self,void*,uint32_t type){const unsigned slot=Slot(reinterpret_cast<uintptr_t>(self));if(action.used&&slot<4)++action.slotSerial[slot];return constructOriginal(self,type);}
using Control=void(__thiscall*)(void*);Control controlOriginal=nullptr;
void __fastcall ControlScope(void* self,void*){const auto previous=controlCommand;controlCommand=0;
    for(const auto& c:action.commands)if(RequestExact(c)&&c.type==7&&c.request==reinterpret_cast<uintptr_t>(self))controlCommand=c.request;
    controlOriginal(self);controlCommand=previous;}
uintptr_t linkOriginal=0,linkSkip=0,viewEntryOriginal=0,viewEntrySkip=0,viewEndOriginal=0,viewEndSkip=0;
uintptr_t __stdcall RemoteView(uintptr_t nativeAction){if(!action.used||!action.remote||!Lifetime())return 0;
    const auto& c=action.commands[1];return c.started&&Word(nativeAction+4)==action.victim.body&&Word(action.victim.body+0x36C)==nativeAction&&
        Word(nativeAction)==image+0xEADB58&&Byte(nativeAction+0x1A)==0x12;}
#define SAVE_KILL \
    __asm pushfd \
    __asm pushad \
    __asm mov ebx,esp \
    __asm sub esp,528 \
    __asm and esp,0fffffff0h \
    __asm fxsave [esp]
#define RESTORE_KILL \
    __asm fxrstor [esp] \
    __asm mov esp,ebx \
    __asm popad \
    __asm popfd
__declspec(naked) void LinkGate(){SAVE_KILL
    __asm push dword ptr [ebx+8]
    __asm push dword ptr [ebx+4]
    __asm push dword ptr [ebx+16]
    __asm call LinkTarget
    __asm test eax,eax
    __asm jz denied
    RESTORE_KILL
    __asm jmp dword ptr [linkOriginal]
    denied: RESTORE_KILL
    __asm jmp dword ptr [linkSkip]
}
__declspec(naked) void EntryViewGate(){SAVE_KILL
    __asm push dword ptr [ebx+4]
    __asm call RemoteView
    __asm test eax,eax
    __asm jnz skip
    RESTORE_KILL
    __asm jmp dword ptr [viewEntryOriginal]
    skip: RESTORE_KILL
    __asm jmp dword ptr [viewEntrySkip]
}
__declspec(naked) void EndViewGate(){SAVE_KILL
    __asm push dword ptr [ebx+4]
    __asm call RemoteView
    __asm test eax,eax
    __asm jnz skip
    RESTORE_KILL
    __asm jmp dword ptr [viewEndOriginal]
    skip: RESTORE_KILL
    __asm jmp dword ptr [viewEndSkip]
}
#undef SAVE_KILL
#undef RESTORE_KILL
} }
namespace aimp {
void PlayerHidingKillNativeInstall(uintptr_t base){if(attempted)return;attempted=true;image=base;
    auto signature=[](uintptr_t r,const char* bytes,unsigned n){char got[16]{};return Copy(image+r,got,n)&&!std::memcmp(got,bytes,n);};
    if(!signature(0x277A40,"\x8B\xC1\x8B\x4C\x24\x04",6)||!signature(0x286010,"\x64\xA1\0\0\0\0",6)||
       !signature(0x4BE1F0,"\xD9\x46\x04\x8B\x03",5)||!signature(0x26CB80,"\x8B\x0D",2)||Word(image+0x26CB82)!=image+0x12F0C88||
       Byte(image+0x256B2E)!=0xA1||Word(image+0x256B2F)!=image+0x12F0C88||Word(image+0xE32EE8+0x3A0)!=image+0x14B210||
       Word(image+0xEB1788+0x90)!=image+0x286010||Word(image+0xE62398+0x398)!=image+0x128520||
       // PlayAnimation request_load: dispatcher 50E9A0 (interface vt+1F8) maps it to vt+3D8 = 17A4F0.
       Word(image+0xE34960+0x1F8)!=image+0x50E9A0||!signature(0x50EB02,"\x8B\x92\xD8\x03\0\0",6)||
       Word(image+0xE34960+0x3D8)!=image+0x17A4F0||!signature(0x17A4F0,"\x64\xA1\0\0\0\0",6))return;
    linkSkip=image+0x4BE280;viewEntrySkip=image+0x26CB92;viewEndSkip=image+0x256B3E;
    installed=HookFunction(reinterpret_cast<void*>(image+0x277A40),reinterpret_cast<void*>(&ConstructCommand),reinterpret_cast<void**>(&constructOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x286010),reinterpret_cast<void*>(&ControlScope),reinterpret_cast<void**>(&controlOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x4BE1F0),reinterpret_cast<void*>(&LinkGate),reinterpret_cast<void**>(&linkOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x26CB80),reinterpret_cast<void*>(&EntryViewGate),reinterpret_cast<void**>(&viewEntryOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x256B2E),reinterpret_cast<void*>(&EndViewGate),reinterpret_cast<void**>(&viewEndOriginal));
    snapshot.available=installed;snapshot.reason=installed?"idle":"native_hiding_kill_hooks_unavailable";
    // The replica pump is optional: without it the client's kill still ends on
    // host HP0, only its replica Alien does not animate (the pre-2026-12 state).
    if(installed&&signature(0x279150,"\x56\x8B\xF1\x8B\x06\x57\xBF\x04\0\0\0",11)&&signature(0x2795E0,"\xE9\x6B\xFB\xFF\xFF",5)&&
       signature(0x2D28A4,"\x6A\x01\x8D\x8F\x70\x35\0\0\xE8",9)&&Word(image+0x2D28AD)==uint32_t(0x2795E0u-0x2D28B1u))
        queuePump=reinterpret_cast<QueuePump>(image+0x279150);
    snapshot.replicaPump=queuePump?"idle":"queue_pump_signature_mismatch";
    // Optional: without it a copy's allowed flare stays offered after it leaves.
    if(installed&&signature(0x538DE0,"\x55\x8B\xEC\x8B\x4D\x08\x8B\x01\x85\xC0\x74\x05\x8B\x40\x0C\xEB",16)&&signature(0x538DF6,"\x6A\x01\x68\x00\x08\x00\x00",7))
        flareSuspend=reinterpret_cast<EntityState>(image+0x538DE0);
    if(installed&&signature(0x538E10,"\x55\x8B\xEC\x8B\x4D\x08\x8B\x01\x85\xC0\x74\x05\x8B\x40\x0C\xEB",16)&&signature(0x538E26,"\x6A\x00\x68\x00\x08\x00\x00",7))
        flareAllow=reinterpret_cast<EntityState>(image+0x538E10);
    // The flare task's position setter (fld/fstp [ecx+28..30], ret 4).
    if(installed&&signature(0x356B30,"\x8B\x44\x24\x04\xD9\x00\xD9\x59\x28\xD9\x40\x04\xD9\x59\x2C\xD9",16)&&signature(0x356B40,"\x40\x08\xD9\x59\x30\xC2\x04\x00",8))
        taskPosition=reinterpret_cast<SetTaskPosition>(image+0x356B30);
    // 411AF0: inc [ecx+10]; jmp 4117C0 (the progression recompute).
    if(installed&&signature(0x011AF0,"\xFF\x41\x10\xE9",4)&&int32_t(Word(image+0x011AF4))==int32_t(0x0117C0-0x011AF8)&&signature(0x0117C0,"\x51\xA1",2)&&Word(image+0x0117C2)==image+0x12F0C88)
        learnHidingSearch=reinterpret_cast<Learn>(image+0x011AF0);
}
static std::atomic<uintptr_t> twinScripts{0};static uint32_t twinScriptsGeneration=0;
bool PlayerHidingKillNativeTwinScripts(uint32_t id){
    for(unsigned i=0;i<18&&twin::Active()&&queuePump&&id;++i){const auto body=Word(image+0x1307A48+i*0xB0);
        if(body&&Word(body)==image+0xEF5D80&&Word(body+0x50)==id&&Word(Word(body+0x64)+4)){twinScriptsGeneration=CharacterSpawnGeneration();twinScripts=body;return true;}}
    return false;}
void PlayerHidingKillNativeReplicaPump(uintptr_t body){
    if(!queuePump||!body)return;
    if(body==twinScripts.load(std::memory_order_relaxed)){Execution e;
        if(e.section&&twinScriptsGeneration==CharacterSpawnGeneration()&&Word(body)==image+0xEF5D80&&(Word(body+0x3570)||Word(body+0x3574)))QueuePumpCall(body+0x3570);
        return;}
    // Unlocked prefilter on every AI update: only the published kill attacker.
    {AcquireSRWLockShared(&identityLock);const bool mine=published.active&&published.actor.body==body;ReleaseSRWLockShared(&identityLock);if(!mine)return;}
    Execution e;if(!e.section||!action.used||action.source||Host()||action.attacker.body!=body)return;
    auto& c=action.commands[0];
    const char* skip=nullptr;
    if(!Lifetime())skip="participant_not_exact";
    // A body whose own tree runs (spec+1F = 1: the legacy owner or the replica
    // switch off) dispatches through ATOMIC_SCRIPT itself; never twice.
    else if(Byte(Word(body+0x64)+0x1F))skip="replica_not_passive";
    else if(!c.started||c.drained)skip="command_not_queued";
    else if(!RequestExact(c))skip="command_identity_changed";
    else{const auto current=Word(body+0x3570),pending=Word(body+0x3574);
        // Only this kill's own request: a foreign script command is the replica
        // gate's (NpcReplicaBootstrapScriptStart), never dispatched here.
        if((current&&current!=c.request)||(pending&&pending!=c.request)||(!current&&!pending))skip="queue_not_exact";}
    if(skip){snapshot.replicaPump=skip;return;}
    if(!QueuePumpCall(body+0x3570)){Fail("hiding_kill_replica_pump_exception");return;}
    ++snapshot.replicaPumps;snapshot.replicaPump="dispatched";
}
bool PlayerHidingKillNativePrepare(uint64_t host,uint64_t self,const npc_position::Epoch& value,uint64_t peer,uint64_t inputEpoch,uint32_t gen){Execution e;
    if(!e.section||!installed||!host||!self||!peer||!inputEpoch||gen!=CharacterSpawnGeneration()||snapshot.failed)return false;
    if(snapshot.prepared)return authority==host&&selfId==self&&peerId==peer&&peerEpoch==inputEpoch&&epoch==value&&generation==gen;
    if(action.used||snapshot.retiring||graphClosing)return false;graphReferencesReleased=false;
    authority=host;selfId=self;peerId=peer;peerEpoch=inputEpoch;epoch=value;generation=gen;manager=Word(image+0x134EF40);
    snapshot.prepared=true;snapshot.reason="native_hiding_kill_prepared";return true;
}
bool PlayerHidingKillNativeSourceBegin(uint32_t gen){Execution e;if(!e.section||!installed||gen!=CharacterSpawnGeneration()||snapshot.failed||snapshot.retiring)return false;
    if(sourceEnabled)return sourceGeneration==gen;if(action.used||journalCount||graphClosing)return false;graphReferencesReleased=false;sourceEnabled=true;sourceGeneration=gen;
    if(!snapshot.prepared){generation=gen;manager=Word(image+0x134EF40);}return true;
}
void PlayerHidingKillNativeSourceEnd(){Execution e;if(!e.section)return;sourceEnabled=false;
    if(action.used&&action.source){action.closing=true;snapshot.retiring=true;snapshot.reason="draining_stopped_hiding_kill_source";}}
bool PlayerHidingKillNativeCapture(hk::Event& event,NpcPositionActor& actor){Execution e;event={};actor={};if(!e.section||!journalCount)return false;
    event=journal[journalHead].event;actor=journal[journalHead].alien;return true;}
void PlayerHidingKillNativeCaptured(const hk::Event& event){Execution e;if(e.section&&journalCount&&hk::Same(event,journal[journalHead].event)){
    journalHead=(journalHead+1)%64;--journalCount;snapshot.sourceQueued=journalCount;}}
bool PlayerHidingKillNativeOwns(const NpcPositionActor& actor){AcquireSRWLockShared(&identityLock);const auto p=published;ReleaseSRWLockShared(&identityLock);
    return p.active&&p.actor.body==actor.body&&p.actor.id==actor.id&&p.actor.entry==actor.entry&&p.actor.physical==actor.physical&&p.actor.generation==actor.generation&&
        npc_position_native::SamePath(p.actor.path,actor.path);}
bool PlayerHidingKillNativeOwnsVictim(uintptr_t body){AcquireSRWLockShared(&identityLock);const auto p=published;ReleaseSRWLockShared(&identityLock);
    return body&&p.active&&p.victim.body==body&&p.generation==CharacterSpawnGeneration()&&Word(body+0x50)==p.victim.id&&Word(body+0x64)==p.victim.profile&&Word(body+0x7C8)==p.victim.link;}
bool PlayerHidingKillNativeDeathBlow(uintptr_t body){return body&&dyingBody.load(std::memory_order_acquire)==body&&PlayerHidingKillNativeOwnsVictim(body);}
bool PlayerHidingKillNativeControlAllowed(uintptr_t request){if(!request||!action.used||!Lifetime())return false;
    for(auto& c:action.commands)if(c.type==7&&RequestExact(c)&&Word(c.request+0x48)==request&&Word(c.request+0x4C)&&
        Word(request+0x10)==5&&Word(request+0x14)==c.actor.body+0x2CD0&&Word(c.actor.body+0x2CD0)==c.actor.body&&Word(request+0x1C)==0x12){
        // Initial submission exists only within the original286010 window;
        // subsequent native gate visits retain the same command/control pair.
        if(controlCommand==c.request){c.control=request;c.controlHandle=Word(c.request+0x4C);return true;}
        if(c.control==request&&c.controlHandle==Word(c.request+0x4C))return true;}
    return false;
}
bool PlayerHidingKillNativePrivate(uintptr_t entity){return private_hiding_graph::RetainedEntity(graphLease,entity);}
bool PlayerHidingKillNativeVariable(uintptr_t entity,uintptr_t& victim){victim=0;if(!PlayerHidingKillNativePrivate(entity))return false;
    if(action.used&&!action.closing&&!snapshot.failed&&Lifetime())victim=action.victim.body;return true;}
void PlayerHidingKillNativeStarted(uintptr_t entity,uintptr_t handle,uintptr_t trigger,uintptr_t body){if(!action.used||!Lifetime())return;
    const auto leaf=Word(entity+12);unsigned index=3;
    if(leaf==AttackerLeaf(action.event.variant)&&body==action.attacker.body)index=0;
    if(leaf==VictimLeaf(action.event.variant)&&body==action.victim.body)index=1;
    if(leaf==0x3A674AF9&&body==action.victim.body&&!Pulling())index=2;
    if(index==3)return;if(action.custom?!PlayerHidingKillNativePrivate(entity):Entity(Word(entity+8))!=action.sourceBranch)return;
    auto& c=action.commands[index];if(c.started)return;
    if(!TakeRequest(c,index?action.victim:action.attacker,index,Word(body+0x3574))){if(!action.witness)Fail("hiding_kill_native_started_identity_invalid");return;}
    Retain(c.handle,handle);Retain(c.trigger,trigger,true);
    if(index==2){action.deathStarted=true;if(action.source)dyingBody.store(body,std::memory_order_release);}
}
void PlayerHidingKillNativeCallback(uintptr_t entity,uintptr_t body,uint32_t event){if(!action.used||!(event&0x100000)||!Lifetime())return;
    for(auto& c:action.commands)if(c.started&&Entity(c.handle)==entity&&(c.actor.body==body||(c.named&&c.named==body))){
        if(uint16_t(event)==4||uint16_t(event)==9){c.callback=true;if(!c.callbackAt){c.callbackAt=GetTickCount();c.event=uint16_t(event);}}
        // Native PlayAnimation completion has stop/finished callbacks; the
        // original callback retires bindings before this observation.
        if(uint16_t(event)==4)c.finished=true;}
}
// The host's Alien bound in the kill message: the legacy channel's registered
// owner, else (generic NPC sync, the default) the same full binding the generic
// capture uses: registry entry, script pair -> authored path, executor, physics.
static bool CaptureAlien(uintptr_t body,NpcPositionActor& out){
    if(AlienReplicaOwnerCapture(out))return out.body==body;
    out={};if(!body)return false;bool found=false;const auto gen=CharacterSpawnGeneration();
    for(unsigned i=0;i<18;++i){const auto entry=image+0x1307A48+i*0xB0;if(Word(entry)!=body)continue;
        if(found||!npc_position_native::CaptureGeneric(image,entry,gen,Read,out))return false;found=true;}
    return found&&out.body==body&&out.kind==1;
}
// The host's Android bound in a pull-out grant: the generic capture of the NPC
// this host simulates (registry entry, script pair -> authored path), kind 2.
static bool CaptureAndroid(uintptr_t body,NpcPositionActor& out){
    out={};if(!body)return false;bool found=false;const auto gen=CharacterSpawnGeneration();
    for(unsigned i=0;i<18;++i){const auto entry=image+0x1307A48+i*0xB0;if(Word(entry)!=body)continue;
        if(found||!npc_position_native::CaptureGeneric(image,entry,gen,Read,out))return false;found=true;}
    return found&&out.body==body&&out.kind==2;
}
bool PlayerHidingKillNativeOutput(uintptr_t entity,uintptr_t key,uintptr_t message){if(PlayerHidingKillNativePrivate(entity))return true;
    const bool privateGraph=PlayerHidingNativePrivateEntity(entity);
    if(Word(entity+12)!=0x3A94A641||Word(key)!=0xDE4F553F)return privateGraph&&(!Host()||!sourceEnabled||snapshot.failed||snapshot.retiring);
    if(privateGraph)++snapshot.outputs;
    PlayerHidingState hiding;uintptr_t victim=0;bool remote=false;
    if(snapshot.prepared&&!Host()&&PlayerHidingNativeOwnUnlisted(entity))return true;    // the host decides, and it cannot kill in a place it does not know
    if(!PlayerHidingNativeKillSource(entity,hiding,victim,remote))return privateGraph;
    // Client original authored graph may animate the local hiding stance, but
    // its autonomous Alien volume must never choose a host-owned kill.
    if(snapshot.prepared&&!Host())return true;
    if(!sourceEnabled||sourceGeneration!=CharacterSpawnGeneration()||action.used||snapshot.failed)return privateGraph;
    const auto bound=Bound(message);const auto boundSpec=bound&&Word(bound)==image+0xEF5D80?Word(bound+0x64):0;
    if(snapshot.retiring||graphClosing)return remote||!boundSpec||Word(boundSpec+4)!=2; // This managed native grant cannot cross the prior graph's retirement.
    if(remote)snapshot.lastBoundKind=boundSpec?Word(boundSpec+4):0xFFFFFFFE;
    // An Android (profile kind 2) in the copy's box: Hiding_logic's NPC branch (TriggerFilter_3 ->
    // NPC_SetAlertness_1) drags the hider out. Its authored fan-out acts on VariableThePlayer and stays
    // isolated in this private graph; the grant is replayed as a pull-out (hiding_kill::PulloutVariant) on
    // the bound Joe and the copy here, and on the client's replica Joe and own player (HKL1).
    // The host's own hider (shared graph) keeps the retail fan-out (remote false: returned unchanged); it is told to the client,
    // which plays the pull-out on its copy of the host (Action::witness).
    const bool pullout=boundSpec&&Word(boundSpec+4)==2;
    if(pullout&&!remote&&!snapshot.prepared)return false;
    NpcPositionActor alien;
    if(pullout){++snapshot.pullout.grants;
        if(!CaptureAndroid(bound,alien)||!alien.health||alien.path.count<1||alien.path.count>hk::MaxAttackerPath){
            ++snapshot.pullout.refused;snapshot.pullout.reason="pullout_joe_not_captured";return privateGraph;}
        snapshot.pullout.attacker=alien.id;}
    else if(!CaptureAlien(bound,alien)||!alien.health||!hiding.alienVariant){if(remote)++snapshot.captureRefused;return privateGraph;}
    if(remote)++snapshot.grants;

    if(nextRevision==UINT64_MAX){Fail("hiding_kill_source_revision_overflow");return true;}
    action={};ResetTimeline();action.used=true;action.custom=remote;action.remote=remote;action.source=true;action.alien=alien;
    action.attacker=PinBody(alien.body);action.victim=PinBody(victim);action.sourceBranch=Entity(Word(entity+8));if(!remote)Retain(action.sourceBranchHandle,Word(entity+8));action.startedAt=action.queuedAt=GetTickCount();
    action.event.revision=++nextRevision;action.event.hiding=hiding;action.event.hidingRevision=hiding.revision;
    action.event.variant=pullout?hk::PulloutVariant:hiding.alienVariant;
    if(pullout&&!remote){++snapshot.pullout.begins;action.witness=true;action.event.victim=npc_paired::Victim::HostPlayer;action.event.alienPath=alien.path;
        snapshot.active=true;snapshot.reason=snapshot.pullout.reason="pullout_own_player_watched";Queue(hk::Phase::Begin);
        AIMP_INFO("hiding pull-out: Joe %u drags this machine's own player out of its cupboard (hiding revision %u); told to the partner",alien.id,hiding.revision);
        return false;}
    if(pullout){++snapshot.pullout.begins;snapshot.pullout.reason="pullout_host_granted";
        AIMP_INFO("hiding pull-out: Joe %u drags the hidden copy out of its cupboard (hiding revision %u)",alien.id,hiding.revision);}
    action.event.victim=remote?npc_paired::Victim::ClientPlayer:npc_paired::Victim::HostPlayer;action.event.alienPath=alien.path;
    PublishIdentity({alien,action.victim,generation,true,remote});snapshot.active=true;snapshot.reason="native_hiding_kill_host_granted";Queue(hk::Phase::Begin);
    // The local authored route runs unchanged. Remote victim uses the same
    // native descriptors with explicit participant binding and isolated UI.
    return remote;
}
// Caller holds Execution and validated the attacker's identity (legacy owner
// binding, or the generic replica of the same path and host incarnation).
// windowMs: the channel's admission window (net/frame_window.h), capped.
static bool SubmitValidated(const NpcPositionActor& actor,const AlienReplicaOwnerBinding* binding,const hk::Event& event,uint32_t receivedAt,uint32_t windowMs){
    if(hk::Same(snapshot.applied,event))return true;
    if(action.used){if(!hk::SameAction(action.event,event)||event.sequence!=action.wanted.sequence+1||snapshot.pending)return false;
        if(event.phase==hk::Phase::Begin||action.wanted.phase==hk::Phase::Ended)return false;
        action.wanted=event;action.queuedAt=GetTickCount();snapshot.pending=true;if(event.phase==hk::Phase::Ended&&event.end==hk::End::Cancelled)action.closing=true;return true;}
    if(event.phase!=hk::Phase::Begin||event.sequence!=1||GetTickCount()-receivedAt>(std::min)(windowMs,frame_window::kLeaseMaxMs)||
       !(binding?AlienReplicaNativeBeginHidingKillReady(actor):NpcReplicaNativeBeginHidingKillReady(actor)))return false;
    const bool remote=event.victim==npc_paired::Victim::HostPlayer;uintptr_t victim=0;
    if(!PlayerHidingNativeKillReceiver(event.hiding,remote,victim))return false;
    action={};ResetTimeline();action.used=action.custom=true;action.remote=remote;action.alien=actor;if(binding)action.binding=*binding;action.generic=!binding;
    action.attacker=PinBody(actor.body);action.victim=PinBody(victim);action.event=action.wanted=event;action.startedAt=action.queuedAt=GetTickCount();
    PublishIdentity({actor,action.victim,generation,true,remote});snapshot.active=snapshot.pending=true;snapshot.reason="native_hiding_kill_queued";return true;
}
bool PlayerHidingKillNativeSubmit(const AlienReplicaOwnerBinding& binding,const hk::Event& event,uint32_t receivedAt,uint32_t windowMs){Execution e;
    if(!e.section||!snapshot.prepared||Host()||snapshot.failed||snapshot.retiring||!hk::Valid(event)||binding.authority!=authority||binding.self!=selfId||
       !(binding.epoch==epoch)||binding.incarnation!=event.alienIncarnation||binding.actor.generation!=generation||!AlienReplicaOwnerMatches(binding))return false;
    return SubmitValidated(binding.actor,&binding,event,receivedAt,windowMs);
}
bool PlayerHidingKillNativeSubmitGeneric(const NpcPositionActor& replica,uint32_t incarnation,const hk::Event& event,uint32_t receivedAt,uint32_t windowMs){Execution e;
    if(!e.section||!snapshot.prepared||Host()||snapshot.failed||snapshot.retiring||!hk::Valid(event)||!incarnation||
       incarnation!=event.alienIncarnation||replica.generation!=generation||replica.kind!=(hk::Pullout(event.variant)?2u:1u)||
       !npc_position_native::SamePath(replica.path,event.alienPath))return false;
    // A generic replica keeps no legacy owner binding; its exact lifetime is the
    // attacker pin below (ActorExact) plus the replica gate's own identity.
    return SubmitValidated(replica,nullptr,event,receivedAt,windowMs);
}
void PlayerHidingKillNativePhase(uintptr_t base,void* nativeManager,unsigned mode){if(base!=image||!installed||mode==1||mode==2)return;Execution e;
    if(!e.section||Word(image+0x134EF40)!=reinterpret_cast<uintptr_t>(nativeManager))return;
    if(action.witness&&(manager!=reinterpret_cast<uintptr_t>(nativeManager)||generation!=CharacterSpawnGeneration()))WitnessEnd(false);
    if((snapshot.prepared||sourceEnabled||action.used)&&(!manager||manager!=reinterpret_cast<uintptr_t>(nativeManager)||generation!=CharacterSpawnGeneration())){Fail("hiding_kill_native_lifetime_changed");return;}
    if(!action.used&&graphReferencesReleased&&graphClosing){RetireGraphs();Settled();return;}
    if(!action.used&&graphReferencesReleased&&!sourceEnabled&&!snapshot.prepared){Settled();return;}
    LearnLockerSearch();
    const bool volumesQuiet=VolumeTick()&&KillGraphQuiet();if(!action.used){
        if(graphClosing){if(volumesQuiet)RetireGraphs();}
        else if(snapshot.retiring&&volumesQuiet)snapshot.retiring=false;
        Settled();return;}
    if(action.witness){WitnessStep();return;}
    if(!Lifetime()){if(!action.closing)Fail("hiding_kill_participant_replaced");if(!action.retireAt)action.retireAt=(std::max)(uint32_t(GetTickCount()),1u);
        if(GetTickCount()-action.retireAt>1000)Abandon("a participant is gone");return;}
    if(GetTickCount()-action.startedAt>15000&&!action.closing){Fail("hiding_kill_native_action_timeout");}
    if(snapshot.pending&&GetTickCount()-action.queuedAt>5000&&!action.closing)Fail("hiding_kill_native_receipt_timeout");
    if(action.closing){if(!action.retireAt)action.retireAt=GetTickCount();bool done=volumesQuiet;for(auto& c:action.commands)done=Stop(c)&&done;
        if(done){Finish();return;}if(GetTickCount()-action.retireAt>kAbandonMs)Abandon("its commands did not end");return;}
    if(action.custom){if(!action.handoff){if(!PlayerHidingNativeKillSuspend(action.victim.body,action.event.hiding))return;action.handoff=true;
            // Client, pull-out: the own cupboard graph stops listening to the pad (retail NPC_SetAlertness_1
            // -> DisableActionMaps), so no exit or tracker press runs its own exit chain during the drag-out.
            if(Pulling()&&!action.source&&!action.remote){
                if(PlayerHidingNativePulloutBegin(action.victim.body))++snapshot.pullout.disables;else snapshot.pullout.reason="pullout_action_maps_missing";}
            // The same for an Alien's drag-out the hider may survive (retail's fan-out runs the whole Reset at this point).
            else if(!action.source&&!action.remote&&Config::Get().spectate)PlayerHidingNativePulloutBegin(action.victim.body);}
        if(action.binding.incarnation){const auto movement=AlienReplicaNativeRead();if(movement.row.ownedRequests||movement.traversalOwned)return;}
        // The generic replica drive yields to the kill (npc_replica_native.cpp) and
        // releases its own steering request first.
        if(action.generic&&NpcReplicaNativeOwnsRequest(action.alien))return;
        if(!action.commands[0].started){
            const bool alienLoaded=Loaded(action.commands[0],AttackerLeaf(action.event.variant),action.attacker);if(snapshot.failed)return;
            const bool playerLoaded=Loaded(action.commands[1],VictimLeaf(action.event.variant),action.victim);if(snapshot.failed)return;
            if(!(alienLoaded&&playerLoaded)){
                // A load that never completes keeps the old immediate start (the
                // gameplay outcome stays; the animation may not play).
                const auto at=action.commands[0].loadAt?action.commands[0].loadAt:action.commands[1].loadAt;
                if(!at||GetTickCount()-at<=kKillLoadMs)return;if(!action.loadTimedOut){action.loadTimedOut=true;++snapshot.loadTimeouts;}}}
        if(!StartCommand(action.commands[0],AttackerLeaf(action.event.variant),action.attacker,7))return;
        if(!StartCommand(action.commands[1],VictimLeaf(action.event.variant),action.victim,7))return;
        if(!action.shown){action.shown=true;PlayerHidingNativeDragged(nativeManager,action.victim.body,action.event.hiding,action.event.variant,action.remote);}
        if(Pulling()&&!action.pulloutCounted){action.pulloutCounted=true;snapshot.pullout.started+=2;}
        if(snapshot.pending&&action.wanted.phase==hk::Phase::Begin){snapshot.applied=action.wanted;snapshot.pending=false;snapshot.reason="native_hiding_kill_commands_bound";}
    }
    for(unsigned i=0;i<2;++i){auto& c=action.commands[i];if(c.started&&!c.readyAt&&ActionReady(c))c.readyAt=GetTickCount();}
    const bool victimOn=action.commands[1].started||action.commands[1].skipped,victimThrough=action.commands[1].finished||action.commands[1].skipped;
    const bool active=ActionReady(action.commands[0])&&(action.commands[1].skipped||ActionReady(action.commands[1]));PublishTimeline();
    if(active&&action.source&&!action.activePublished)Queue(hk::Phase::Active);
    if(active&&snapshot.pending&&action.wanted.phase==hk::Phase::Active){snapshot.applied=action.wanted;snapshot.pending=false;snapshot.reason="native_hiding_kill_animation_applied";}
    bool alienDone=Done(action.commands[0]);const bool playerDone=Done(action.commands[1]);
    // An attacker whose own script never lets its command run (ENG_TOWPLATFORM's Joe) must not keep the hider in the
    // cupboard's state until the action times out: the command is stopped, then let go, and the drag-out ends as it does for everybody.
    if(auto& at=action.commands[0];action.custom&&at.started&&!alienDone&&!at.readyAt&&victimThrough&&playerDone){
        const auto now=(std::max)(uint32_t(GetTickCount()),1u);if(!action.lateAt)action.lateAt=now;
        if(now-action.lateAt>kAttackerLateMs)alienDone=Stop(at);if(snapshot.failed)return;
        if(!alienDone&&now-action.lateAt>2*kAttackerLateMs+world_animation::kStopGraceMs){
            if(RequestExact(at))*reinterpret_cast<volatile uint32_t*>(at.request+0x2C)=world_animation::kRequestEnded;
            Release(at.trigger,true);Release(at.actorHandle);Release(at.handle);Release(at.shared);at={};at.skipped=alienDone=true;++snapshot.attackerLetGo;
            AIMP_WARN("hiding kill: attacker %u never ran its part of the drag-out; it is let go, the hider is out",action.attacker.id);}}
    // A pull-out has no death leaf: the hider is outside once both leaves ended.
    if(action.custom&&action.source&&playerDone&&victimOn&&(!action.commands[1].skipped||alienDone)&&!action.deathStarted&&!Pulling()){
        if(!victimThrough){action.closing=true;return;}
        // Offered to [net] spectate before CMD_Die: its damage event (27C8E0, type 1B) would also start a death reaction
        // (action EAC340) on the copy, which a survivor never leaves (its input stayed held).
        dyingBody.store(action.victim.body,std::memory_order_release);
        if(NativeHealthDownInsteadOfDeath(action.victim.body))action.deathStarted=true;
        // CMD_Die names its victim by script identity too, and it must never find another one: without one the same blow is given directly.
        else if(action.commands[1].processor||action.commands[1].skipped){NativeHealthScriptedDeath(action.victim.body);action.deathStarted=true;}
        else{if(!StartCommand(action.commands[2],0x3A674AF9,action.victim,2))return;action.deathStarted=true;}}
    const bool died=(Word(action.victim.body+0x33C)&65535)==0;
    if(action.source&&Pulling()){if(alienDone&&playerDone&&victimOn){
        if(!victimThrough)action.closing=true;else Finish();}}
    else if(action.source){if(alienDone&&playerDone&&action.deathStarted&&Done(action.commands[2])&&(died||Downed()))Finish();}
    else if(action.wanted.phase==hk::Phase::Ended&&alienDone&&playerDone&&
        (action.wanted.end!=hk::End::Dead||died))Finish();
}
PlayerHidingKillNativeSnapshot PlayerHidingKillNativeRead(){Execution e;auto out=snapshot;out.available=installed;out.sourceQueued=journalCount;
    out.graphRetained=(graphLease.attempted&&!private_hiding_graph::RetireReady(graphLease))||volume.graph||killVolume.graph;
    out.graphRetirement=private_hiding_graph::Read(graphLease);return out;}
PlayerHidingSearchSnapshot PlayerHidingKillNativeSearchRead(){Execution e;return search.s;}
void PlayerHidingKillNativeSearchVerdict(uint32_t serial,uint8_t verdict){Execution e;auto& s=search.s;
    if(!e.section||!serial||serial!=s.serial||s.resolved==serial||verdict<uint8_t(sw::Verdict::Started)||verdict>uint8_t(sw::Verdict::Refused))return;
    if(sw::Final(sw::Verdict(s.verdict))||verdict==s.verdict)return;
    s.verdict=verdict;s.verdictMs=GetTickCount();
    switch(sw::Verdict(verdict)){case sw::Verdict::Started:++s.started;break;case sw::Verdict::Won:++s.won;break;
        case sw::Verdict::Failed:++s.failed;break;case sw::Verdict::Refused:++s.refused;break;default:break;}
    AIMP_INFO("hiding search: serial %u client verdict %u after %u ms",serial,unsigned(verdict),s.verdictMs-s.startedMs);}
const char* PlayerHidingKillNativeSearchArm(float radiusM){Execution e;if(!e.section)return "native_phase_busy";
    if(!installed||!Host()||!sourceEnabled)return "host_only";if(!(radiusM>0.f&&radiusM<=60.f))return "invalid_radius";
    search.s.leverArmed=true;search.s.leverRadius=radiusM;search.s.reason="lever_armed";return "armed";}
void PlayerHidingKillNativeSetRecoverable(bool value){Execution e;if(e.section)recoverable=value;}
void PlayerHidingKillNativeClear(bool live){Execution e;if(!e.section)return;if(!live)recoverable=false;search={};sourceEnabled=false;snapshot.prepared=false;snapshot.pending=false;snapshot.retiring=action.used;
    journalHead=journalCount=snapshot.sourceQueued=0; // Explicitly revoke uncaptured source outcomes; cleanup cannot repopulate the journal.
    if(!graphClosing){graphReferencesReleased=false;graphClosing=volume.graph||killVolume.graph||
        (graphLease.attempted&&!private_hiding_graph::RetireReady(graphLease));}
    for(const auto* v:{&volume,&killVolume})for(unsigned i=0;i<2;++i)if(v->box[i]&&(!VolumeExact(*v,i)||!(Word(v->volume[i])&0x10000000u)))snapshot.retiring=true;
    if(action.used)action.closing=true;snapshot.reason=snapshot.retiring?"draining_native_hiding_kill":"idle";Settled();}
bool PlayerHidingKillNativeAwaitsCopyRelease(){Execution e;return e.section&&!action.used&&graphClosing&&graphReferencesReleased&&
    !volume.graph&&!killVolume.graph&&private_hiding_graph::AwaitingOwnerRelease(graphLease);}
bool PlayerHidingKillNativeForget(){Execution e;if(!e.section||snapshot.prepared||sourceEnabled)return false;
    if(PlayerHidingKillNativeRetireReady()&&!snapshot.failed)return true;
    const bool world=graphLease.attempted?graphLease.generation==CharacterSpawnGeneration()&&graphLease.manager==Word(image+0x134EF40):
        manager&&manager==Word(image+0x134EF40)&&generation==CharacterSpawnGeneration();
    if(action.used)Abandon("the friend it belongs to is gone");
    if(!private_hiding_graph::Abandon(graphLease,"hiding kill"))return false;
    for(auto* v:{&volume,&killVolume}){for(auto& box:v->box)if(world)Release(box);else box=0;*v={};}
    if(world)Release(branch);else branch=0;
    for(auto& c:action.commands)c={};
    graph=0;graphGeneration=0;graphAttempted=graphClosing=graphReferencesReleased=recoverable=false;
    snapshot.active=snapshot.pending=snapshot.retiring=snapshot.failed=false;snapshot.reason="last_friends_hiding_kill_forgotten";return true;}
bool PlayerHidingKillNativeRetireReady(){Execution e;return e.section&&!action.used&&!snapshot.retiring&&!graphClosing&&!volume.graph&&!killVolume.graph&&
    private_hiding_graph::RetireReady(graphLease);}
// Frame pass (game/fresh_checkpoint.h): the live private temporary, 0 when none.
uintptr_t PlayerHidingKillPrivateTemporary(){return graphLease.spawned&&!graphLease.failed&&!graphLease.retired?graphLease.temporary:0;}
}
