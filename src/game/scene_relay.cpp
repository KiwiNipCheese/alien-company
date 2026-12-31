#include "game/scene_relay.h"
#include "game/scene_catalog.h"
#include "game/scene_hold.h"
#include "game/level_scripts.h"
#include "game/trigger_policy.h"
#include "game/entity_path.h"
#include "game/npc_position_native.h"
#include "game/full_player_equipment.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "game/story_triggers.h"
#include "game/beat_relay.h"
#include "game/game_state.h"
#include "net/scene_wire.h"
#include "net/transport.h"
#include "net/session_timeouts.h"
#include "game/spectate_gate.h"
#include "core/config.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <string>

namespace aimp { namespace {
namespace sc=scene_catalog;
namespace sw=scene_wire;
uintptr_t base=0;bool attempted=false,installed=false;
SRWLOCK lock=SRWLOCK_INIT;
struct Lock {Lock(){AcquireSRWLockExclusive(&lock);}~Lock(){ReleaseSRWLockExclusive(&lock);}};
bool Copy(uintptr_t at,void* out,size_t n){if(!at)return false;__try{std::memcpy(out,reinterpret_cast<const void*>(at),n);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
uint32_t Word(uintptr_t at){uint32_t v=0;Copy(at,&v,4);return v;}
bool Read(uintptr_t at,uint32_t* out){return Copy(at,out,4);}
bool Root(uintptr_t body,float out[3]){return body&&Copy(body+0x70,out,12)&&std::isfinite(out[0])&&std::isfinite(out[1])&&std::isfinite(out[2]);}

// CAGEAnimation (RVAs, AI.exe dde66521...): primary vtable, interface vtable at entity+1C, start/stop slots.
constexpr uint32_t kPrimaryVt=0xEA8BF8,kIfaceVt=0xEA8840,kIface=0x1C,kStartSlot=0x28C,kStart=0x242AF0,kStopSlot=0x290,kStop=0x242C40;
// CATHODE: resolve a script pair (5236A0), owned callback factory (526FF0), handle/trigger release, recursive lock.
constexpr uint32_t kResolve=0x5236A0,kCallback=0x526FF0,kAssignHandle=0x673C0,kAssignTrigger=0xAA130,kManager=0x134EF40,kCritical=0x134EF48;
constexpr unsigned kMethodKind=0x4000000;          // a script method call (tool_native.cpp CallSlot)
constexpr float kCameraRadiusM=12.0f;               // the other player shares the scene's view within this of the leader
constexpr uint32_t kLeaderWindowMs=120000;          // the beat's leading volume fired within this before the start
// A run ends at the scene's own animation_finished / animation_interrupted output (their ShortGuids: the interned
// globals 1352074 / 1352078). The timeline plays in game time (a 10 fps twin plays 38 s in ~100 s), so the wall-clock
// cap only ends a run whose end was never seen.
constexpr uint32_t kRunCapFactor=6,kRunSlackMs=30000;
constexpr uint32_t kPropsMs=1500;
constexpr uint32_t kStoppedKey=0x2030D687;           // ShortGuid "stopped": its device let go of it
constexpr uint32_t kFinishedKey=0x1352074,kInterruptedKey=0x1352078;

using StartFn=bool(__thiscall*)(void*,void*,void*);
StartFn startOriginal=nullptr;
thread_local bool replaying=false;
// The scene whose start runs on this thread (its own nested starts pass through untouched; player reads are counted).
thread_local uintptr_t startingEntity=0;
// Census: how a host scene's start reads "the player" (3866E0 callers, VariableThePlayer provider entities).
struct PlayerRead {uint32_t caller=0,leaf=0,parent=0,count=0;};
PlayerRead playerReads[16];unsigned playerReadCount=0;uint32_t nestedStarts=0;

enum class Side : uint8_t {Off,Host,Client};
Side side=Side::Off;

struct Output {uint32_t key=0,count=0,dropped=0,firstMs=0,lastMs=0;};
struct Scene {
    uint32_t leaf=0,parent=0;const sc::Row* row=nullptr;uintptr_t entity=0;
    uint32_t nativeStarts=0,nativeRefused=0,replayStarts=0,replayRefused=0,duplicateRefused=0,relayed=0,stops=0;
    uint32_t startedMs=0,endedMs=0;bool running=false,viaRelay=false;
    bool gathered=false;   // a far player pulled in by [net] scene_gather
    const char* gatherHeld="none";
    bool cameraLocal=true;uint8_t leader=uint8_t(sw::Leader::Unknown);uint32_t leaderAgeMs=0;float leaderAt[3]{},localAt[3]{};
    Output outputs[24];unsigned outputCount=0;uint32_t outputOverflow=0;
    // The scene's character tracks (entity+3C, track vtable EA8D90, bound pair +C/+10) and, where this machine's player is
    // not the scene's, the body its player tracks' VariableThePlayer answer instead (the leader's copy).
    uint32_t binds[16][2]{};unsigned bindCount=0;uintptr_t playerBody=0;uint32_t answered=0;
    bool alone=false;      // a button started it: the player who pressed it is the only one in it (beat_relay.h)
    // This machine's player in it (one of its tracks is a VariableThePlayer): what its body did while the scene ran.
    bool playerTrack=false;uint32_t seenAt=0,gameMs=0,freeMs=0,action=0,mode=0,changes=0,rescues=0;float from[3]{},at[3]{},lowest=0;
    scene_hold::Watch hold;uint32_t ownCommand[2]{},freed=0;      // ownCommand: the command, if any, its own track gave the body
};
Scene scenes[48];unsigned sceneCount=0,sceneOverflow=0;
uint32_t otherStarts=0,outputCalls=0,startCalls=0;

struct EntityPair {uintptr_t entity=0;uint32_t id=0,pair[2]{};bool ok=false;};
EntityPair entityCache[64];unsigned entityNext=0;
bool PairOf(uintptr_t entity,uint32_t pair[2]){
    const auto id=Word(entity+0xC);if(!id)return false;
    for(const auto& c:entityCache)if(c.entity==entity&&c.id==id){pair[0]=c.pair[0];pair[1]=c.pair[1];return c.ok;}
    entity_path::Path path;const bool ok=entity_path::Capture(entity,Read,path)&&trigger_policy::PathPair(path.ids.data(),path.count,pair);
    auto& c=entityCache[entityNext++%std::size(entityCache)];c.entity=entity;c.id=id;c.ok=ok;c.pair[0]=ok?pair[0]:0;c.pair[1]=ok?pair[1]:0;
    return ok;
}
Scene* SceneOf(uint32_t leaf,uint32_t parent,const sc::Row* row){
    for(unsigned i=0;i<sceneCount;++i)if(scenes[i].leaf==leaf&&scenes[i].parent==parent){scenes[i].row=row;return &scenes[i];}
    if(sceneCount>=std::size(scenes)){                        // the per-player ones (levers, pickups) make room, the longest over first
        Scene* old=nullptr;for(auto& s:scenes)if(!s.running&&s.row&&!s.row->host&&(!old||int32_t(s.startedMs-old->startedMs)<0))old=&s;
        if(!old){++sceneOverflow;return nullptr;}
        *old={};old->leaf=leaf;old->parent=parent;old->row=row;return old;}
    auto& s=scenes[sceneCount++];s={};s.leaf=leaf;s.parent=parent;s.row=row;return &s;
}
Scene* SceneByEntity(uintptr_t entity){for(unsigned i=0;i<sceneCount;++i)if(scenes[i].entity==entity)return &scenes[i];return nullptr;}
// A button's scene may stand still until its player presses on (the two-man switch).
bool Running(const Scene& s,uint32_t now){return s.running&&s.row&&now-s.startedMs<=(s.alone?600000u:s.row->lengthMs*kRunCapFactor+kRunSlackMs);}
constexpr uint32_t kTrackVt=0xEA8D90,kCharacterVt=0xEF5D80;
std::atomic<bool> unbound{false};     // a scene runs whose player track was not seen yet
volatile bool redirectArmed=false;   // some scene answers its player tracks with another body
void CollectBinds(Scene& s){
    s.bindCount=0;const auto list=Word(s.entity+0x3C);if(!list)return;
    const auto count=Word(list+8),data=Word(list+0xC);
    for(uint32_t i=0;i<count&&i<64&&s.bindCount<std::size(s.binds);++i){
        const auto mp=Word(data+4*i),track=mp?Word(mp+0xC):0;
        if(!track||Word(track)!=base+kTrackVt)continue;
        const auto leaf=Word(track+0xC),parent=Word(track+0x10);if(!leaf||!parent)continue;
        s.binds[s.bindCount][0]=leaf;s.binds[s.bindCount][1]=parent;++s.bindCount;}
}

// Relay.
struct In {sw::Start s;uint32_t at=0;bool waited=false;};
struct Relay {
    const char* role="off";uint64_t authority=0,stream=0;uint32_t sequence=0;
    sw::Start out[16];unsigned outCount=0;uint32_t queued=0,sent=0,sendFailed=0,overflow=0;
    sw::Receiver receiver;In in[16];unsigned inCount=0;
    uint32_t received=0,rejected=0,duplicate=0,gap=0,newStream=0,queueFull=0,accepted=0,applied=0,applyRefused=0,alreadyRunning=0,
             waitingResource=0,lastApplyMs=0,maxApplyMs=0;
    const char* lastRefusal="none";
} relay;

// The two players' roots on this process: own, and the other player's copy (0 when none).
bool LocalRoot(float out[3]){return Root(npc_position_native::NativePlayer(base,Read),out);}
bool CopyRoot(float out[3]){FullPlayerNativeContext c;return FullPlayerCopyContext(c,false)&&c.body&&c.generation==CharacterSpawnGeneration()&&Root(c.body,out);}
uintptr_t CopyBody(){FullPlayerNativeContext c;return FullPlayerCopyContext(c,false)&&c.body&&c.generation==CharacterSpawnGeneration()&&Word(c.body)==base+kCharacterVt?c.body:0;}

// A run begins (lock held): what this machine's player does from here is compared with where it stood.
void Began(Scene& s){
    const auto now=GetTickCount();s.startedMs=now;s.running=true;s.seenAt=now;s.gameMs=s.freeMs=s.changes=0;s.action=s.mode=0;
    LocalRoot(s.from);std::memcpy(s.at,s.from,sizeof(s.at));s.lowest=s.from[1];
    s.hold.Begin(s.cameraLocal&&s.row&&s.row->timed&&s.row->player==1&&s.row->lengthMs);s.ownCommand[0]=s.ownCommand[1]=0;
}

// Why this machine's far player cannot be pulled into a scene now (nullptr: it can). The scene's player track moves
// and animates it natively, which a dead, hidden, grappled or otherwise scripted player must not get.
const char* GatherHold(){
    const uintptr_t body=npc_position_native::NativePlayer(base,Read);
    if(!body||Word(body)!=base+kCharacterVt)return "no_player";
    if(!(Word(body+0x33C)&0xFFFF)||Word(body+0x2F88)==3)return "dead";
    uint8_t hidden31=0,hidden13=0,invisible=0;
    if(!Copy(body+0x423C+31,&hidden31,1)||!Copy(body+0x423C+13,&hidden13,1)||!Copy(body+0x2D9,&invisible,1))return "unreadable";
    if(hidden31&&hidden13&&invisible)return "hiding";
    if(spectate_gate::InputHeld(body))return "down";   // watching its partner (game/spectate.h): it comes back beside it
    const auto mode=Word(body+0x2CF0);
    if(mode==5||mode==9)return "scripted";          // as the copy's corrections: an owned interaction is running
    if(Word(body+0x294)>>24)return "ragdoll_or_locked";
    return nullptr;
}

// The run is the partner's unless the camera is local: its copy plays the player's part here, and holds the props of a button's scene.
void Partner(Scene& s){
    s.playerBody=s.cameraLocal?0:CopyBody();
    if(!s.playerBody){                                       // no copy to play it: the scene takes this player, so nothing behind it may be left out
        if(s.alone&&s.row&&s.row->player&&BeatRelayTakesAll(s.leaf,s.parent)){s.cameraLocal=true;s.alone=false;
            AIMP_INFO("scene: %s: the partner has no body here; this player is in it, with everything behind it",s.row->name);}
        return;}
    if(s.alone)s.bindCount+=BeatRelaySceneProps(s.leaf,s.parent,s.binds+s.bindCount,unsigned(std::size(s.binds))-s.bindCount);
    redirectArmed=true;
}
// The camera decision of a run that starts now on this process (lock held). host: leader from this process's story
// volumes; client: the relay's leader.
void Decide(Scene& s,bool host,sw::Leader leader,const float* leaderAt){
    s.leader=uint8_t(leader);float local[3]{};const bool haveLocal=LocalRoot(local);
    std::memcpy(s.localAt,local,sizeof(local));
    if(leaderAt)std::memcpy(s.leaderAt,leaderAt,sizeof(s.leaderAt));
    s.cameraLocal=side==Side::Off?true:sw::CameraIsLocal(host,leader,leaderAt,haveLocal?local:nullptr,kCameraRadiusM);
    // [net] scene_gather: nobody misses a story scene. The far player gets it exactly as the leader does: its own
    // scene's player track brings it to the scene's marker and takes its camera.
    s.gathered=false;s.gatherHeld="none";s.alone=sw::Alone(leader);
    if(!s.cameraLocal&&!s.alone&&Config::Get().sceneGather){
        if(const char* hold=GatherHold())s.gatherHeld=hold;
        else s.cameraLocal=s.gathered=true;
        AIMP_INFO("scene relay: this machine's far player %s%s",s.gathered?"is brought into the scene":"stays where it is: ",s.gathered?"":s.gatherHeld);
    }
    // Not this player's scene: its player tracks animate the leader's copy here, never this machine's own player.
    CollectBinds(s);Partner(s);
}

std::atomic<uint64_t> partnersScene{0};std::atomic<uint32_t> partnersUntil{0};
bool PartnersScene(const uint32_t pair[2]){const auto want=partnersScene.load();return want&&want==(uint64_t(pair[0])<<32|pair[1])&&int32_t(GetTickCount()-partnersUntil.load())<0;}
// A scene every machine runs by itself (a volume or a device started it): watched when it takes this machine's player.
bool StartOwn(void* self,uintptr_t entity,const uint32_t pair[2],const sc::Row* row,void* handle,void* message){
    bool partner=false,copy=false;const bool given=PartnersScene(pair);
    if(given){partnersScene=0;if(!CopyBody())return false;}
    {
        Lock l;++otherStarts;auto* s=SceneOf(pair[0],pair[1],row);
        partner=given||(BeatRelaySceneActor(pair[0],pair[1])==2&&Config::Get().debugSceneBodyRule);
        if(s){unbound=true;s->entity=entity;s->outputCount=0;s->playerTrack=false;s->cameraLocal=!partner;s->alone=partner;s->playerBody=0;CollectBinds(*s);Partner(*s);copy=s->playerBody!=0;if(partner&&!copy)partner=false;}
    }
    if(partner)AIMP_INFO("scene: %s is the partner's (its doing): its copy plays it here",row->name);
    const auto outer=startingEntity;startingEntity=entity;
    const bool started=startOriginal(self,handle,message);
    startingEntity=outer;
    bool player=false;
    {
        Lock l;auto* s=SceneOf(pair[0],pair[1],row);if(!s)return started;
        if(!started)++s->nativeRefused;else{++s->nativeStarts;s->viaRelay=false;Began(*s);player=s->playerTrack;}
    }
    if(player)AIMP_INFO("scene: %s started by this machine's own script",row->name);
    return started;
}

bool __fastcall Start(void* self,void*,void* handle,void* message){
    const auto iface=reinterpret_cast<uintptr_t>(self),entity=iface-kIface;
    uint32_t pair[2]{};const sc::Row* row=nullptr;
    if(Word(entity)==base+kPrimaryVt&&PairOf(entity,pair))row=sc::Find(level_scripts::Scenes(),pair[0],pair[1]);
    // A start the scene's own start makes (the replayed method call re-enters +28C once): one run, untouched.
    if(startingEntity==entity){{Lock l;++nestedStarts;}return startOriginal(self,handle,message);}
    if(!row){{Lock l;++otherStarts;}return startOriginal(self,handle,message);}
    if(!row->host)return StartOwn(self,entity,pair,row,handle,message);
    const auto now=GetTickCount();
    bool refuse=false,relayOn=false,camera=true;sw::Start out;
    {
        Lock l;++startCalls;auto* s=SceneOf(pair[0],pair[1],row);
        // Client with the relay: the host decides this scene; a run it already started (the relay) is the only one.
        // With the beats relayed too (beat_relay.h) this script can reach the scene itself: never its own run.
        if(s&&side==Side::Client&&Config::Get().sceneRelay&&!replaying&&(Running(*s,now)||BeatRelayHostDecides())){++s->duplicateRefused;refuse=true;}
        if(s&&!refuse){
            // Decided before the original runs: a timeline output at time 0 fires inside it.
            s->entity=entity;s->outputCount=0;s->leaderAgeMs=0;
            if(side==Side::Host&&Config::Get().sceneRelay){
                bool copy=false;uint32_t age=0;float at[3]{};
                sw::Leader leader=sw::Leader::Unknown;
                if(StoryTriggersLeader(pair[1],kLeaderWindowMs,copy,age))leader=copy?sw::Leader::ClientPlayer:sw::Leader::HostPlayer;
                if(const int doer=BeatRelaySceneActor(pair[0],pair[1]))leader=doer==2?sw::Leader::ClientOnly:sw::Leader::HostOnly;
                const bool haveAt=leader==sw::Leader::ClientPlayer||leader==sw::Leader::ClientOnly?CopyRoot(at):LocalRoot(at);
                s->leaderAgeMs=age;Decide(*s,true,leader,haveAt?at:nullptr);
                out.leader=leader;out.leaf=pair[0];out.parent=pair[1];out.hostMs=now;out.generation=CharacterSpawnGeneration();
                std::memcpy(out.at,at,sizeof(at));relayOn=true;
            }else{Decide(*s,true,sw::Leader::Unknown,nullptr);s->cameraLocal=true;}   // retail, or the client's own start
            camera=s->cameraLocal;
        }
    }
    if(refuse){AIMP_INFO("scene relay: refused the client's own start of %s (the host's run is playing)",row->name);return false;}
    const auto outer=startingEntity;startingEntity=entity;
    const bool started=startOriginal(self,handle,message);
    startingEntity=outer;
    bool queue=false;
    {
        Lock l;auto* s=SceneOf(pair[0],pair[1],row);if(!s)return started;
        if(!started){++s->nativeRefused;return started;}
        ++s->nativeStarts;s->viaRelay=false;Began(*s);
        if(relayOn){queue=true;if(relay.outCount<std::size(relay.out)){relay.out[relay.outCount++]=out;++relay.queued;++s->relayed;}else ++relay.overflow;}
    }
    AIMP_INFO("scene relay: %s started natively (side %d, relay %d, leader %u, camera %s)",row->name,int(side),int(queue),unsigned(out.leader),
              camera?"local":"dropped");
    return started;
}

// Client: one relayed start applied in the frame pass (CATHODE lock held).
const char* ApplyLocked(void* manager,const In& q,bool& retry){
    retry=false;
    const auto* row=sc::Find(level_scripts::Scenes(),q.s.leaf,q.s.parent);
    if(!row||!row->host)return "scene_not_in_catalog";
    const uint32_t key[2]={q.s.leaf,q.s.parent};
    using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);
    using Callback=uintptr_t*(__thiscall*)(void*,uintptr_t*,uintptr_t*,uint32_t,uint32_t,const void*);
    using Assign=void*(__thiscall*)(void*,const void*);
    uintptr_t handle=0,message=0;const uintptr_t empty=0;
    reinterpret_cast<Resolve>(base+kResolve)(manager,&handle,key);
    const auto entity=handle?Word(handle+0xC):0;
    auto release=[&]{if(message)reinterpret_cast<Assign>(base+kAssignTrigger)(&message,&empty);if(handle)reinterpret_cast<Assign>(base+kAssignHandle)(&handle,&empty);};
    if(!entity){release();retry=true;return "scene_unresolved";}
    if(Word(entity)!=base+kPrimaryVt||Word(entity+kIface)!=base+kIfaceVt){release();return "scene_vtable_differs";}
    if(Word(entity+0x38)==0xFFFFFFFFu){release();retry=true;return "scene_resource_not_loaded";}
    const auto now=GetTickCount();
    if(sw::Alone(q.s.leader)&&!sw::CameraIsLocal(false,q.s.leader,nullptr,nullptr,0))BeatRelayScenePartner(q.s.leaf,q.s.parent);
    {
        Lock l;auto* s=SceneOf(q.s.leaf,q.s.parent,row);
        if(s&&Running(*s,now)){release();++relay.alreadyRunning;return "already_running";}
        if(s){s->entity=entity;s->outputCount=0;s->leaderAgeMs=0;Decide(*s,false,q.s.leader,q.s.at);}
    }
    reinterpret_cast<Callback>(base+kCallback)(manager,&message,&handle,kMethodKind,0,nullptr);
    if(!message){release();return "callback_refused";}
    replaying=true;const auto outer=startingEntity;startingEntity=entity;
    const bool started=startOriginal(reinterpret_cast<void*>(entity+kIface),&handle,&message);
    replaying=false;startingEntity=outer;
    release();
    Lock l;auto* s=SceneOf(q.s.leaf,q.s.parent,row);
    if(!started){if(s)++s->replayRefused;retry=true;return "start_refused";}
    if(s){++s->replayStarts;s->viaRelay=true;Began(*s);}
    AIMP_INFO("scene relay: %s started from the host's relay (leader %u, camera %s, %u ms after receipt)",row->name,unsigned(q.s.leader),
              s&&s->cameraLocal?"local":"dropped",now-q.at);
    return nullptr;
}
}  // namespace

namespace {
constexpr uint32_t kAuthoredAction=0xEADB58,kFinishedOut=0x4CCCA0;   // body+36C while a script animates it; "fire animation_finished"
constexpr uint32_t kGameFrameMs=33,kOverdueMs=3000,kFreeMs=2500;
// Ends a scene that let go of this machine's player and never came to its own end: its animation_finished runs, as it would have,
// and gives back the camera, the weapon and the story behind it. Frame pass, CATHODE lock taken here.
const char* Finish(void* manager,uint32_t leaf,uint32_t parent){
    const uint32_t key[2]={leaf,parent};
    using Resolve=uintptr_t*(__thiscall*)(void*,uintptr_t*,const void*);
    using Callback=uintptr_t*(__thiscall*)(void*,uintptr_t*,uintptr_t*,uint32_t,uint32_t,const void*);
    using Assign=void*(__thiscall*)(void*,const void*);using Method=bool(__thiscall*)(void*,void*,void*);using Fire=void(__thiscall*)(void*,void*,void*,double);
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+kCritical);const uintptr_t empty=0;uintptr_t handle=0,message=0;const char* refusal=nullptr;
    EnterCriticalSection(critical);
    reinterpret_cast<Resolve>(base+kResolve)(manager,&handle,key);const auto entity=handle?Word(handle+0xC):0;
    if(!entity||Word(entity)!=base+kPrimaryVt)refusal="scene_unresolved";
    else{
        reinterpret_cast<Callback>(base+kCallback)(manager,&message,&handle,kMethodKind,0,nullptr);
        if(!message)refusal="callback_refused";
        else{auto* iface=reinterpret_cast<void*>(entity+kIface);
            reinterpret_cast<Method>(base+kStop)(iface,&handle,&message);
            reinterpret_cast<Fire>(base+kFinishedOut)(iface,&handle,&message,0.0);}}
    if(message)reinterpret_cast<Assign>(base+kAssignTrigger)(&message,&empty);if(handle)reinterpret_cast<Assign>(base+kAssignHandle)(&handle,&empty);
    LeaveCriticalSection(critical);
    return refusal;
}
// The engine's own end of an authored action (24F290, vt+4, called by its update 256BE0 when its time is up): visible again, done and free to be
// replaced, which the body's next step does. +A8 counts loops still to play.
const char* EndAction(uintptr_t body){
    const uint32_t action=Word(body+0x36C),vt=Word(action);
    if(!action||vt!=base+kAuthoredAction||Word(action+4)!=body||Word(vt+4)!=base+0x24F290)return "action_differs";
    __try{*reinterpret_cast<uint32_t*>(action+0xA8)=0;reinterpret_cast<void(__thiscall*)(uintptr_t,uint32_t)>(base+0x24F290)(action,0);}
    __except(EXCEPTION_EXECUTE_HANDLER){return "action_faulted";}
    return Word(action+8)&4?nullptr:"action_goes_on";
}
// A scene that is over and still holds this machine's player (scene_hold.h). Lock not held.
void LetGo(void* manager,scene_hold::Do step,uint32_t leaf,uint32_t parent,const char* name,uintptr_t body,uint32_t heldMs){
    const uint32_t action=Word(body+0x36C),request=Word(body+0x3570);
    const char* refusal=step==scene_hold::Do::EndScene?Finish(manager,leaf,parent):step==scene_hold::Do::EndAction?EndAction(body):"given up";
    AIMP_WARN("scene: %s is over and has held this player for %u ms with nothing after it; %s: %s (action flags %08X loops %d time %08X, command %08X %08X:%08X, mode %u)",name,heldMs,
        step==scene_hold::Do::EndScene?"the scene is ended":step==scene_hold::Do::EndAction?"its animation is ended":"no way out",refusal?refusal:"ok",
        Word(action+8),int(Word(action+0xA8)),Word(action+0x8C),request,request?Word(request+0x3C):0,request?Word(request+0x40):0,Word(body+0x2CF0));
}
void Watch(void* manager){
    uint32_t leaf=0,parent=0;const char* name="";
    struct {scene_hold::Do step=scene_hold::Do::None;uint32_t leaf=0,parent=0,heldMs=0;const char* name="";uintptr_t body=0;} orphan;
    {
        Lock l;const auto now=GetTickCount();const uintptr_t body=npc_position_native::NativePlayer(base,Read);
        for(unsigned i=0;i<sceneCount;++i){auto& s=scenes[i];
            if(!(s.running||s.hold.live)||!s.playerTrack||!s.cameraLocal||!body)continue;
            const uint32_t step=now-s.seenAt,game=step<kGameFrameMs?step:kGameFrameMs;s.seenAt=now;s.gameMs+=game;
            const uint32_t action=Word(Word(body+0x36C)),mode=Word(body+0x2CF0);LocalRoot(s.at);if(s.at[1]<s.lowest)s.lowest=s.at[1];
            const auto request=Word(body+0x3570),next=Word(body+0x3574);
            if(request&&s.gameMs>=250&&s.gameMs<1500&&!s.ownCommand[0]){s.ownCommand[0]=Word(request+0x3C);s.ownCommand[1]=Word(request+0x40);}
            const bool commanded=next||(request&&(Word(request+0x3C)!=s.ownCommand[0]||Word(request+0x40)!=s.ownCommand[1]));
            const bool alive=(Word(body+0x33C)&0xFFFF)&&!spectate_gate::InputHeld(body);
            if(const auto act=s.hold.See(action==base+kAuthoredAction,commanded||!alive,s.gameMs>s.row->lengthMs,s.running,game);act!=scene_hold::Do::None&&orphan.step==scene_hold::Do::None){
                orphan={act,s.leaf,s.parent,s.hold.heldMs,s.row->name,body};++s.freed;if(act==scene_hold::Do::EndScene){s.running=false;s.endedMs=now;}}
            if(!s.running)continue;
            s.freeMs=action==base+kAuthoredAction?0:s.freeMs+game;
            if((action!=s.action||mode!=s.mode)&&s.changes++<24)
                AIMP_INFO("scene: %s at %u ms (game %u): player action %06X mode %u at (%.2f, %.2f, %.2f)",s.row->name,now-s.startedMs,s.gameMs,unsigned(action-base)&0xFFFFFFu,mode,s.at[0],s.at[1],s.at[2]);
            s.action=action;s.mode=mode;
            if(s.row->timed&&s.row->lengthMs&&s.gameMs>s.row->lengthMs+kOverdueMs&&s.freeMs>kFreeMs&&!leaf){leaf=s.leaf;parent=s.parent;name=s.row->name;s.running=false;s.endedMs=now;++s.rescues;}
        }
    }
    if(Word(base+kManager)!=reinterpret_cast<uintptr_t>(manager))return;
    if(orphan.step!=scene_hold::Do::None)LetGo(manager,orphan.step,orphan.leaf,orphan.parent,orphan.name,orphan.body,orphan.heldMs);
    if(!leaf)return;
    const char* refusal=Finish(manager,leaf,parent);
    AIMP_WARN("scene: %s let go of the player and never ended; ended here (%s)",name,refusal?refusal:"camera and script released");
}
}  // namespace

void SceneRelayInstall(){
    if(attempted)return;attempted=true;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // 64 A1 00 00 00 00 6A FF: mov eax,fs:[0]; push -1 (then a relocated SEH handler push).
    static const uint8_t prologue[]={0x64,0xA1,0x00,0x00,0x00,0x00,0x6A,0xFF};
    uint8_t bytes[sizeof(prologue)]{};
    const bool ok=Copy(base+kStart,bytes,sizeof(bytes))&&!std::memcmp(bytes,prologue,sizeof(prologue))&&
        Word(base+kIfaceVt+kStartSlot)==base+kStart&&Word(base+kIfaceVt+kStopSlot)==base+kStop;
    if(!ok){AIMP_WARN("scene relay: CAGEAnimation start (242AF0 / EA8840+28C) differs; scenes run retail");return;}
    installed=HookFunction(reinterpret_cast<void*>(base+kStart),reinterpret_cast<void*>(&Start),reinterpret_cast<void**>(&startOriginal));
    AIMP_INFO("scene relay: CAGEAnimation start hook installed=%d; catalog %u scene tables; relay=%d",installed,sc::TableCount,Config::Get().sceneRelay);
}

bool SceneRelayOutput(uintptr_t entity,uint32_t key){
    if(!installed||!entity||Word(entity)!=base+kPrimaryVt)return false;
    Lock l;auto* s=SceneByEntity(entity);if(!s||!s->row)return false;
    ++outputCalls;const auto now=GetTickCount();
    Output* o=nullptr;for(unsigned i=0;i<s->outputCount;++i)if(s->outputs[i].key==key)o=&s->outputs[i];
    if(!o&&s->outputCount<std::size(s->outputs)){o=&s->outputs[s->outputCount++];*o={};o->key=key;o->firstMs=now;}
    if(!o)++s->outputOverflow;else{++o->count;o->lastMs=now;}
    if(key&&(key==Word(base+kFinishedKey)||key==Word(base+kInterruptedKey)||key==kStoppedKey)){s->running=false;s->endedMs=now;}
    bool camera=false;for(const auto c:s->row->cameras)camera|=c&&c==key;
    const bool drop=camera&&!s->cameraLocal;
    if(drop&&o)++o->dropped;
    return drop;
}

// The VariableThePlayer a running scene binds is read when its track takes the body, a little after the start.
void SceneRelayPlayerRead(uintptr_t variable){
    if(!unbound.load(std::memory_order_relaxed)||!variable)return;
    uint32_t pair[2]{};if(!PairOf(variable,pair))return;
    Lock l;bool open=false;const auto now=GetTickCount();
    for(unsigned i=0;i<sceneCount;++i){auto& s=scenes[i];if(s.playerTrack||!(s.running||s.entity==startingEntity))continue;
        for(unsigned k=0;k<s.bindCount;++k)if(s.binds[k][0]==pair[0]&&s.binds[k][1]==pair[1]){s.playerTrack=true;
            AIMP_INFO("scene: %s has this machine's player",s.row->name);}
        open|=!s.playerTrack&&now-s.startedMs<5000;}
    if(!open&&!startingEntity)unbound=false;
}
bool SceneRelayPlayer(uintptr_t variable,uintptr_t& body){
    if(!installed||!redirectArmed||!variable)return false;
    uint32_t pair[2]{};if(!PairOf(variable,pair))return false;
    Lock l;const auto now=GetTickCount();bool armed=false;
    for(unsigned i=0;i<sceneCount;++i){auto& s=scenes[i];if(!s.playerBody)continue;
        // The run ended: retail again. The props of a button's scene are taken from the hand by a step behind its last output.
        if(startingEntity!=s.entity&&!Running(s,now)&&!(s.alone&&s.endedMs&&now-s.endedMs<kPropsMs)){s.playerBody=0;continue;}
        armed=true;
        for(unsigned k=0;k<s.bindCount;++k)if(s.binds[k][0]==pair[0]&&s.binds[k][1]==pair[1]){
            if(Word(s.playerBody)!=base+kCharacterVt)return false;
            body=s.playerBody;++s.answered;return true;}}
    if(!armed)redirectArmed=false;
    return false;
}
void SceneRelayPartnerPlays(uint32_t leaf,uint32_t parent){partnersUntil=GetTickCount()+1500;partnersScene=uint64_t(leaf)<<32|parent;}
bool SceneRelayStarting(){return startingEntity!=0;}
void SceneRelayNotePlayerRead(uint32_t callerRva,uintptr_t variable){
    uint32_t pair[2]{};if(variable)PairOf(variable,pair);
    Lock l;
    for(unsigned i=0;i<playerReadCount;++i){auto& r=playerReads[i];if(r.caller==callerRva&&r.leaf==pair[0]&&r.parent==pair[1]){++r.count;return;}}
    if(playerReadCount<std::size(playerReads)){auto& r=playerReads[playerReadCount++];r.caller=callerRva;r.leaf=pair[0];r.parent=pair[1];r.count=1;}
}

void SceneRelayReset(){Lock l;side=Side::Off;relay.role="off";relay.authority=0;relay.outCount=relay.inCount=0;relay.receiver={};relay.stream=0;relay.sequence=0;}

void SceneRelayTick(uint64_t authority,const uint64_t* admitted,unsigned count,bool gameplay){
    const auto self=SteamTransport::Get().SelfSteamId();
    const bool on=Config::Get().sceneRelay&&Config::Get().triggerPolicy;
    sw::Start send[std::size(relay.out)];unsigned sending=0;uint64_t peers[4]{};unsigned peerCount=0;
    for(unsigned i=0;i<count&&peerCount<std::size(peers);++i)if(admitted&&admitted[i]&&admitted[i]!=self)peers[peerCount++]=admitted[i];
    {
        Lock l;
        if(!authority||!self){side=Side::Off;relay.role="off";relay.outCount=0;return;}
        if(relay.authority!=authority){relay.authority=authority;relay.receiver={};relay.inCount=relay.outCount=0;}
        const bool host=authority==self;relay.role=host?"host":"client";
        side=!on||!gameplay?Side::Off:host?(peerCount?Side::Host:Side::Off):Side::Client;
        if(!host||side!=Side::Host){relay.outCount=0;return;}
        if(!relay.stream){LARGE_INTEGER c{};QueryPerformanceCounter(&c);relay.stream=((uint64_t(GetCurrentProcessId())<<32)^uint64_t(c.QuadPart))|1;}
        for(unsigned i=0;i<relay.outCount;++i){auto s=relay.out[i];s.stream=relay.stream;s.sequence=++relay.sequence;if(!s.sequence)s.sequence=++relay.sequence;send[sending++]=s;}
        relay.outCount=0;
    }
    for(unsigned i=0;i<sending;++i){
        uint8_t bytes[sw::Bytes];const auto n=sw::Encode(send[i],bytes,sizeof(bytes));
        bool ok=n!=0;for(unsigned p=0;p<peerCount;++p)ok=SteamTransport::Get().Send(peers[p],bytes,n,P2PSend::Reliable)&&ok;
        Lock l;if(ok)++relay.sent;else ++relay.sendFailed;
    }
}

bool SceneRelayReceive(uint64_t sender,const uint8_t* data,unsigned size){
    if(!data||size<4||sw::Get(data,4)!=sw::Magic)return false;
    sw::Start s;const bool decoded=sw::Decode(data,size,s);
    const auto self=SteamTransport::Get().SelfSteamId();
    Lock l;++relay.received;
    if(!decoded){++relay.rejected;relay.lastRefusal="malformed";return true;}
    if(!relay.authority||relay.authority==self||sender!=relay.authority){++relay.rejected;relay.lastRefusal="sender_is_not_the_host";return true;}
    uint32_t gap=0;const auto verdict=relay.receiver.Admit(s,gap);
    if(verdict==sw::Receiver::Verdict::Duplicate){++relay.duplicate;return true;}
    if(verdict==sw::Receiver::Verdict::NewStream){++relay.newStream;relay.inCount=0;}
    relay.gap+=gap;
    if(relay.inCount>=std::size(relay.in)){++relay.queueFull;relay.lastRefusal="queue_full";return true;}
    relay.in[relay.inCount++]={s,GetTickCount(),false};++relay.accepted;
    return true;
}

void SceneRelayPhase(uintptr_t module,void* manager,unsigned mode){
    if(!installed||module!=base||mode==1||mode==2)return;
    Watch(manager);
    for(unsigned budget=0;budget<4;++budget){
        In q;
        {Lock l;if(side!=Side::Client||!relay.inCount)return;q=relay.in[0];}
        if(Word(base+kManager)!=reinterpret_cast<uintptr_t>(manager))return;
        auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+kCritical);
        EnterCriticalSection(critical);bool retry=false;const char* refusal=ApplyLocked(manager,q,retry);LeaveCriticalSection(critical);
        const auto now=GetTickCount();
        Lock l;
        if(refusal&&retry&&now-q.at<session_timeouts::kNativeApplicationMs){
            if(!relay.in[0].waited){relay.in[0].waited=true;if(!std::strcmp(refusal,"scene_resource_not_loaded"))++relay.waitingResource;}
            relay.lastRefusal=refusal;return;                 // keep order: try again next pass
        }
        std::memmove(relay.in,relay.in+1,sizeof(In)*(relay.inCount-1));--relay.inCount;
        if(refusal&&std::strcmp(refusal,"already_running")){++relay.applyRefused;relay.lastRefusal=refusal;continue;}
        if(!refusal){++relay.applied;relay.lastApplyMs=now-q.at;if(relay.lastApplyMs>relay.maxApplyMs)relay.maxApplyMs=relay.lastApplyMs;}
    }
}

const char* SceneRelayRunning(){Lock l;const auto now=GetTickCount();
    for(unsigned i=0;i<sceneCount;++i){const auto& s=scenes[i];if(s.running&&s.row&&s.row->host&&!s.alone&&now-s.startedMs<=s.row->lengthMs+3000u)return s.row->name;}return nullptr;}
std::string SceneRelayJson(){
    std::string out;char row[1800];
    const auto pose=GameState::Get().LocalPose();const bool camValid=GameState::Get().CameraValid();
    float local[3]{},copy[3]{};const bool haveLocal=LocalRoot(local),haveCopy=CopyRoot(copy);
    char a[96],b[96];
    if(haveLocal)_snprintf_s(a,sizeof(a),_TRUNCATE,"[%.3f,%.3f,%.3f]",local[0],local[1],local[2]);else strcpy_s(a,"null");
    if(haveCopy)_snprintf_s(b,sizeof(b),_TRUNCATE,"[%.3f,%.3f,%.3f]",copy[0],copy[1],copy[2]);else strcpy_s(b,"null");
    Lock l;const auto now=GetTickCount();
    _snprintf_s(row,sizeof(row),_TRUNCATE,"{\"installed\":%s,\"relay\":%s,\"side\":\"%s\",\"level\":\"%s\",\"catalog\":%u,\"otherStarts\":%u,\"startCalls\":%u,"
        "\"outputCalls\":%u,\"sceneOverflow\":%u,\"camera\":{\"valid\":%s,\"pos\":[%.3f,%.3f,%.3f],\"yaw\":%.4f,\"pitch\":%.4f},"
        "\"localRoot\":%s,\"copyRoot\":%s,\"scenes\":[",
        installed?"true":"false",Config::Get().sceneRelay?"true":"false",side==Side::Host?"host":side==Side::Client?"client":"off",
        level_scripts::Scenes().level,level_scripts::Scenes().count,otherStarts,startCalls,outputCalls,sceneOverflow,camValid?"true":"false",
        pose.position.x,pose.position.y,pose.position.z,pose.yaw,pose.pitch,a,b);
    out+=row;
    for(unsigned i=0;i<sceneCount;++i){const auto& s=scenes[i];
        uint32_t resource=0,instance=0;uint8_t flag=0;const bool live=s.entity&&Word(s.entity)==base+kPrimaryVt;
        if(live){resource=Word(s.entity+0x38);instance=Word(s.entity+0x44);Copy(s.entity+0x4A,&flag,1);}
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"pair\":\"%08X:%08X\",\"name\":\"%s\",\"host\":%s,\"lengthMs\":%u,\"nativeStarts\":%u,\"nativeRefused\":%u,"
            "\"replayStarts\":%u,\"replayRefused\":%u,\"duplicateRefused\":%u,\"relayed\":%u,\"running\":%s,\"viaRelay\":%s,\"ageMs\":%d,\"endedAgeMs\":%d,"
            "\"cameraLocal\":%s,\"gathered\":%s,\"gatherHeld\":\"%s\",\"alone\":%s,\"leader\":%u,\"leaderAgeMs\":%u,\"leaderAt\":[%.3f,%.3f,%.3f],\"localAt\":[%.3f,%.3f,%.3f],"
            "\"player\":{\"track\":%s,\"gameMs\":%u,\"freeMs\":%u,\"action\":\"%06X\",\"mode\":%u,\"changes\":%u,\"rescues\":%u,\"freed\":%u,\"heldMs\":%u,\"fromY\":%.3f,\"lowestY\":%.3f,\"at\":[%.3f,%.3f,%.3f]},"
            "\"entity\":{\"live\":%s,\"resource\":\"%08X\",\"instance\":\"%08X\",\"flag\":%u},\"binds\":%u,\"playerBody\":\"%08X\",\"answered\":%u,\"outputOverflow\":%u,\"outputs\":[",
            i?",":"",s.leaf,s.parent,s.row?s.row->name:"",s.row&&s.row->host?"true":"false",s.row?s.row->lengthMs:0,s.nativeStarts,s.nativeRefused,
            s.replayStarts,s.replayRefused,s.duplicateRefused,s.relayed,Running(s,now)?"true":"false",s.viaRelay?"true":"false",
            s.startedMs?int(now-s.startedMs):-1,s.endedMs?int(now-s.endedMs):-1,s.cameraLocal?"true":"false",s.gathered?"true":"false",s.gatherHeld,s.alone?"true":"false",unsigned(s.leader),s.leaderAgeMs,s.leaderAt[0],s.leaderAt[1],s.leaderAt[2],
            s.localAt[0],s.localAt[1],s.localAt[2],s.playerTrack?"true":"false",s.gameMs,s.freeMs,s.action?unsigned(s.action-base)&0xFFFFFFu:0u,s.mode,s.changes,s.rescues,s.freed,s.hold.heldMs,
            s.from[1],s.lowest,s.at[0],s.at[1],s.at[2],live?"true":"false",resource,instance,unsigned(flag),s.bindCount,unsigned(s.playerBody),s.answered,s.outputOverflow);
        out+=row;
        for(unsigned k=0;k<s.outputCount;++k){const auto& o=s.outputs[k];
            _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"key\":\"%08X\",\"count\":%u,\"dropped\":%u,\"firstAgeMs\":%d,\"lastAgeMs\":%d}",
                k?",":"",o.key,o.count,o.dropped,int(now-o.firstMs),int(now-o.lastMs));out+=row;}
        out+="]}";
    }
    out+="],\"nestedStarts\":"+std::to_string(nestedStarts)+",\"playerReads\":[";
    for(unsigned i=0;i<playerReadCount;++i){const auto& r=playerReads[i];
        _snprintf_s(row,sizeof(row),_TRUNCATE,"%s{\"caller\":\"%06X\",\"variable\":\"%08X:%08X\",\"count\":%u}",i?",":"",r.caller,r.leaf,r.parent,r.count);out+=row;}
    _snprintf_s(row,sizeof(row),_TRUNCATE,"],\"relayState\":{\"role\":\"%s\",\"stream\":\"%016llX\",\"queued\":%u,\"sent\":%u,\"sendFailed\":%u,\"overflow\":%u,"
        "\"received\":%u,\"rejected\":%u,\"duplicate\":%u,\"gap\":%u,\"newStream\":%u,\"queueFull\":%u,\"accepted\":%u,\"inQueue\":%u,\"applied\":%u,"
        "\"applyRefused\":%u,\"alreadyRunning\":%u,\"waitingResource\":%u,\"lastApplyMs\":%u,\"maxApplyMs\":%u,\"lastRefusal\":\"%s\"}}",
        relay.role,static_cast<unsigned long long>(relay.stream),relay.queued,relay.sent,relay.sendFailed,relay.overflow,relay.received,relay.rejected,
        relay.duplicate,relay.gap,relay.newStream,relay.queueFull,relay.accepted,relay.inCount,relay.applied,relay.applyRefused,relay.alreadyRunning,
        relay.waitingResource,relay.lastApplyMs,relay.maxApplyMs,relay.lastRefusal);
    out+=row;
    return out;
}
}  // namespace aimp
