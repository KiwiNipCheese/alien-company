#include "game/alien_perception.h"
#include "game/second_alien_gate.h"
#include "game/alien_replica_owner.h"
#include "game/npc_position_roster.h"
#include "game/character_spawn.h"
#include "game/full_player_copy.h"
#include "game/full_player_equipment.h"
#include "game/player_hiding_native.h"
#include "game/alien_hint_turn.h"
#include "game/alien_director_policy.h"
#include "game/director_exposure.h"
#include "game/full_player_input.h"
#include "game/npc_kind.h"
#include "game/npc_notice.h"
#include "game/npc_chatter.h"
#include "game/nearer_player.h"
#include "game/spectate_gate.h"
#include "game/copy_sight.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/config.h"
#include <windows.h>
#include <intrin.h>
#include <cmath>
#include <cstring>
#include <sstream>

namespace aimp { namespace {
uintptr_t image=0;bool attempted=false,installed=false,directorInstalled=false,exposureInstalled=false;
SRWLOCK mutex=SRWLOCK_INIT;
struct Target {
    uintptr_t body=0,local=0,profile=0,link=0,controller=0;
    uint64_t peer=0,epoch=0;
    uint32_t generation=0,id=0,localId=0;
    uintptr_t entry=0,wrapper=0,physical=0,service=0;
};
struct Ray {
    uintptr_t manager=0,row=0,list=0,node=0,job=0;
    NpcPositionActor observer;Target target;
    uint64_t admission=0;uint32_t queuedAt=0;
};
AlienPerceptionSnapshot status;
struct ObserverSlot {
    bool occupied=false,remoteTurn=true,dispatching=false;
    uintptr_t row=0;NpcPositionActor actor;Ray pending;
    NpcPlayerPerceptionRow readback;
};
std::array<ObserverSlot,18> observers;
uint64_t admission=0;
struct Scope {bool remote=false;Target target;uint64_t admission=0;};
thread_local Scope scope;
struct Scoped {Scope previous;Scoped(const Target& target,uint64_t key):previous(scope){scope={true,target,key};}~Scoped(){scope=previous;}};
struct SuspendScope {Scope previous=scope;SuspendScope(){scope={};}~SuspendScope(){scope=previous;}};
using Query=void(__thiscall*)(void*,uintptr_t);
using Player=uintptr_t(__cdecl*)();
using Result=void(__thiscall*)(void*,uintptr_t,uint32_t,uint32_t,uint32_t,float);
using Failed=void(__thiscall*)(void*,uintptr_t,float);
using Destroy=void*(__thiscall*)(void*,uint32_t);
using Anchor=float*(__thiscall*)(void*,float*,uint8_t);
using ContactCharacter=uintptr_t(__cdecl*)(uint32_t);
Query queryOriginal=nullptr;Player playerOriginal=nullptr;ContactCharacter contactOriginal=nullptr;
Result resultOriginal=nullptr;Failed failedOriginal=nullptr;Destroy destroyOriginal=nullptr;Anchor anchorOriginal=nullptr;
bool Copy(uintptr_t at,void* out,size_t bytes){if(!at)return false;
    __try{std::memcpy(out,reinterpret_cast<void*>(at),bytes);return true;}__except(EXCEPTION_EXECUTE_HANDLER){return false;}}
bool Read(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t v=0;Read(at,&v);return v;}
bool Byte(uintptr_t at){uint8_t v=0;return Copy(at,&v,1)&&v!=0;}
struct Execution {
    CRITICAL_SECTION* section=nullptr;
    Execution(){if(!image)return;const auto manager=Word(image+0x134EF40);if(!manager)return;
        auto* candidate=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);EnterCriticalSection(candidate);
        if(Word(image+0x134EF40)!=manager){LeaveCriticalSection(candidate);return;}section=candidate;}
    ~Execution(){if(section)LeaveCriticalSection(section);}
};
bool Admitted(uint64_t key){AcquireSRWLockShared(&mutex);const bool valid=installed&&status.active&&!status.failed&&admission==key&&
    status.authority==status.self&&status.generation==CharacterSpawnGeneration();ReleaseSRWLockShared(&mutex);return valid;}
bool TargetCurrent(const Target& t,const char** reason=nullptr){
    const auto refuse=[&](const char* why){if(reason)*reason=why;return false;};
    if(!t.body||t.generation!=CharacterSpawnGeneration()||Word(t.body)!=image+0xEF5D80||Word(t.body+0x50)!=t.id||
       Word(t.body+0x64)!=t.profile||Word(t.profile+4)!=0||Word(t.body+0x7C8)!=t.link||Word(t.body+0x1100)!=t.controller||
       !(Word(t.body+0x33C)&65535)||npc_position_native::NativePlayer(image,Read)!=t.local||Word(t.local+0x50)!=t.localId)return refuse("native_target_identity");
    FullPlayerNativeContext c;const auto r=FullPlayerRemoteGetSnapshot();
    if(!FullPlayerCopyContext(c)||c.body!=t.body||c.id!=t.id||c.local!=t.local||c.localId!=t.localId||c.generation!=t.generation||
       !r.active||!r.bound||!r.verified||r.actorId!=t.id||r.restartRequired||r.inputRevoked||r.peerId!=t.peer||r.epoch!=t.epoch||r.generation!=t.generation)return refuse("native_target_context");
    if(r.scriptedHeld)return PlayerHidingNativeCurrent(r.peerId,r.epoch,r.generation,r.scriptedHold);
    if(r.pairedHeld)return Byte(t.body+0x297); // retained native pair owns its current body pose
    // Visibility is a property of the current native participant, including a
    // neutral-input frame. PresentedInput intentionally refuses disabled input
    // for weapons/actions; using it here made a physically valid player vanish
    // from NPC queries whenever the source stopped presenting device input.
    // Retain the same250ms lease, now proved by the original physics callback,
    // and pin every native controller identity through asynchronous completion.
    const auto& p=r.phase;
    if(!r.baseline||!r.rootValid||!r.physicsValid||!p.fresh||!p.controllerRead||!p.pinned||!p.lease||
       uint32_t(GetTickCount()-p.atMs)>250||p.moduleBase!=image||p.body!=t.body||p.link!=t.link||
       !t.entry||!t.wrapper||!t.physical||!t.service||p.entry!=t.entry||p.wrapper!=t.wrapper||p.physical!=t.physical||p.service!=t.service||
       p.entry!=p.pinnedEntry||p.wrapper!=p.pinnedWrapper||p.physical!=p.pinnedPhysical||p.service!=p.pinnedService||p.link!=p.pinnedLink||
       Word(t.entry)!=t.body||Word(t.entry+12)!=t.wrapper||Word(t.wrapper+16)!=t.physical||Word(t.body+0x3AD0)!=t.service)
        return refuse("native_target_physical_receipt");
    return true;
}
bool CaptureTarget(Target& out,const char** reason=nullptr){
    out={};FullPlayerNativeContext c;const auto r=FullPlayerRemoteGetSnapshot();
    if(!FullPlayerCopyContext(c)||!r.active||!r.bound||!r.verified||!r.peerId||!r.epoch||r.restartRequired||r.inputRevoked){
        if(reason)*reason="native_target_not_bound";return false;}
    out={c.body,c.local,Word(c.body+0x64),Word(c.body+0x7C8),Word(c.body+0x1100),r.peerId,r.epoch,c.generation,c.id,c.localId,
        r.phase.entry,r.phase.wrapper,r.phase.physical,r.phase.service};
    if(!out.profile||!out.link||!out.controller){if(reason)*reason="native_target_components";return false;}
    return TargetCurrent(out,reason);
}
bool SameObserver(const NpcPositionActor& a,const NpcPositionActor& b){return a.body==b.body&&a.id==b.id&&a.generation==b.generation&&
    a.entry==b.entry&&a.physical==b.physical&&npc_position_native::SamePath(a.path,b.path);}
bool Observer(uintptr_t row,NpcPositionActor& out){
    out={};if(!row)return false;
    const auto body=Word(row+8),id=Word(row+12),profile=Word(body+0x64);
    if(!body||!id||!profile)return false;
    if(Word(profile+4)==1){
        // The legacy channel's registered owner, else (generic NPC sync, the
        // default) the same full binding the generic capture
        // uses: registry entry, script pair -> authored path, executor, physics.
        if(!AlienReplicaOwnerCapture(out)){
            bool found=false;const auto generation=CharacterSpawnGeneration();
            for(unsigned i=0;i<18;++i){const auto entry=image+0x1307A48+i*0xB0;
                if(Word(entry)!=body)continue;
                if(found||!npc_position_native::CaptureGeneric(image,entry,generation,Read,out))return false;
                found=true;
            }
            if(!found||generation!=CharacterSpawnGeneration())return false;
        }
    }else if(Word(profile+4)==2&&!Config::Get().ownershipNpcSenseCopy){
        // Reuse the actual Android roster/path/registry/executor/physics
        // binding, not a body profile or an old slot number as an identity.
        bool found=false;const auto generation=CharacterSpawnGeneration();
        for(unsigned i=0;i<18;++i){const auto entry=image+0x1307A48+i*0xB0;
            if(Word(entry)!=body)continue;
            if(found||!npc_position_native::CaptureActor(image,entry,generation,npc_position_native::Roster().data,
                static_cast<unsigned>(npc_position_native::Roster().count),Read,out))return false;
            found=true;
        }
        if(!found||generation!=CharacterSpawnGeneration())return false;
    }else if(Word(profile+4)>=2&&Word(profile+4)<=npc_kind::MaxKind&&Config::Get().ownershipNpcSenseCopy){
        // [ownership] npc_sense_copy: every generic NPC kind (roster and mission
        // Joes, heavy Joes, humans) by the same full binding the generic NPC
        // sync uses: registry entry, script pair -> authored path, executor,
        // physics. Only the 31F3F0 local-player query alternates; the target
        // choice stays native.
        bool found=false;const auto generation=CharacterSpawnGeneration();
        for(unsigned i=0;i<18;++i){const auto entry=image+0x1307A48+i*0xB0;
            if(Word(entry)!=body)continue;
            if(found||!npc_position_native::CaptureGeneric(image,entry,generation,Read,out))return false;
            found=true;
        }
        if(!found||generation!=CharacterSpawnGeneration())return false;
        AcquireSRWLockExclusive(&mutex);++status.sense.genericVisits;ReleaseSRWLockExclusive(&mutex);
    }else return false;
    return out.body==body&&out.id==id&&out.health!=0;
}
// All slot access is under mutex; native dispatch is additionally serialized
// by the real CATHODE execution section. Never reuse a slot with an owned job.
bool Pending(){for(const auto& s:observers)if(s.pending.job||s.dispatching)return true;return false;}
void Fault(const char* reason){status.failed=true;status.active=false;status.state=reason;}
int JobSlot(uintptr_t job){if(job)for(unsigned i=0;i<observers.size();++i)if(observers[i].pending.job==job)return int(i);return -1;}
int RowSlot(uintptr_t row){for(unsigned i=0;i<observers.size();++i)if(observers[i].occupied&&observers[i].row==row)return int(i);return -1;}
int BindObserver(uintptr_t row,const NpcPositionActor& actor){
    int reusable=-1;
    for(unsigned i=0;i<observers.size();++i){auto& s=observers[i];
        if(s.occupied&&(s.row==row||s.actor.body==actor.body)){
            if(s.row==row&&SameObserver(s.actor,actor))return int(i);
            if(s.dispatching){Fault("native_perception_observer_replaced");return -1;}
            if(s.pending.job){
                // Same level: the observer was replaced (Joe death, despawn,
                // row reuse) while its remote ray is pending. Apply the stale
                // rule: untrack it; a late native callback then runs unscoped.
                // A job from an earlier level stays a fatal lifetime hazard.
                if(s.pending.target.generation!=CharacterSpawnGeneration()){Fault("native_perception_observer_replaced");return -1;}
                s.pending={};s.readback.job=0;++status.staleDropped;
            }
            reusable=int(i);break;
        }
        if(!s.occupied&&reusable<0)reusable=int(i);
    }
    // Unloaded observers with no job may retire. Their replacements still
    // need a fresh full authored binding; pending allocations never transfer.
    if(reusable<0)for(unsigned i=0;i<observers.size();++i){auto& s=observers[i];
        if(!s.pending.job&&!s.dispatching&&
           (s.actor.generation!=CharacterSpawnGeneration()||Word(s.actor.entry)!=s.actor.body||
            Word(s.actor.body+0x50)!=s.actor.id)){reusable=int(i);break;}}
    if(reusable<0){Fault("native_perception_observer_capacity");return -1;}
    auto& s=observers[reusable];s={};s.occupied=true;s.row=row;s.actor=actor;
    s.readback.path=actor.path;s.readback.body=actor.body;s.readback.row=row;
    s.readback.id=actor.id;s.readback.generation=actor.generation;s.readback.species=Word(Word(actor.body+0x64)+4);
    return reusable;
}
void ObserveSelection(ObserverSlot& s,const Target& target){
    const auto system=Word(s.actor.body+0x34A8);
    if(!system||Word(system+4)!=s.actor.body+0x33E0)return;
    // Existing A3D0 getter contract: system+10 is the selected AI record;
    // record+42C/+430 is its body/id. Read only; no force-target/alert writes.
    const auto record=Word(system+0x10),body=Word(record+0x42C),id=Word(record+0x430);
    if(record&&(!body||!id||Word(body+0x50)!=id||!Word(record+0x14)||Word(record+0x14)>=10000))return;
    if(Word(s.actor.body+0x34A8)!=system||Word(system+0x10)!=record)return;
    auto& r=s.readback;r.selectedTargetId=id;++r.selectionReadbacks;
    if(body==target.body&&id==target.id)++r.remoteTargetReadbacks;
    if(body==target.local&&id==target.localId)++r.localTargetReadbacks;
}
bool RayCurrent(const Ray& r,uintptr_t job,uintptr_t observer){
    if(!r.job||r.job!=job||r.observer.body!=observer||r.observer.generation!=CharacterSpawnGeneration()||
       Word(job)!=image+0xEBE458||Word(r.row+8)!=observer||Word(r.row+12)!=r.observer.id||Word(r.row+0x1C)!=r.list||
       Word(r.list+4)!=1||Word(r.list+0xC)!=r.node||Word(r.node)!=job)return false;
    NpcPositionActor current;return Observer(r.row,current)&&SameObserver(current,r.observer);
}
void __fastcall QueryPlayers(void* manager,void*,uintptr_t row){
    SuspendScope suspend;Execution execution;
    AcquireSRWLockExclusive(&mutex);if(status.active){++status.queryVisits;if(!execution.section)++status.phaseRefused;}ReleaseSRWLockExclusive(&mutex);
    if(!execution.section){queryOriginal(manager,row);return;}
    Ray tracked;bool active=false;uint64_t key=0;
    AcquireSRWLockShared(&mutex);const auto trackedIndex=RowSlot(row);
    if(trackedIndex>=0)tracked=observers[trackedIndex].pending;
    active=status.active&&!status.failed&&status.authority==status.self&&status.generation==CharacterSpawnGeneration();
    key=admission;ReleaseSRWLockShared(&mutex);
    // A remote job keeps its original participant through native completion,
    // even after revocation. A revoked getter yields0, never the host player.
    if(tracked.job&&tracked.row==row){
        if(!RayCurrent(tracked,tracked.job,Word(row+8))){
            // Same-level replacement: untrack the old ray (stale rule) and run
            // this visit unscoped; it never inherits the old remote target.
            bool untracked=false;AcquireSRWLockExclusive(&mutex);
            if(tracked.target.generation!=CharacterSpawnGeneration())Fault("native_perception_observer_replaced");
            else{untracked=true;
                if(trackedIndex>=0&&observers[trackedIndex].pending.job==tracked.job){
                    observers[trackedIndex].pending={};observers[trackedIndex].readback.job=0;++status.staleDropped;}}
            ReleaseSRWLockExclusive(&mutex);
            if(untracked){queryOriginal(manager,row);return;}
        }
        Scoped selected(tracked.target,tracked.admission);queryOriginal(manager,row);return;}
    if(!active||!manager){queryOriginal(manager,row);return;}
    NpcPositionActor observer;Target target;
    if(!Observer(row,observer)){AcquireSRWLockExclusive(&mutex);++status.observerRefused;ReleaseSRWLockExclusive(&mutex);queryOriginal(manager,row);return;}
    const char* why="none";
    if(!CaptureTarget(target,&why)){AcquireSRWLockExclusive(&mutex);++status.targetRefused;status.targetRefusal=why;ReleaseSRWLockExclusive(&mutex);queryOriginal(manager,row);return;}
    const auto list=Word(row+0x1C);
    if(!list||Word(list+4)!=0){AcquireSRWLockExclusive(&mutex);++status.queueBusy;ReleaseSRWLockExclusive(&mutex);queryOriginal(manager,row);return;}
    bool remote=false;int index=-1;AcquireSRWLockExclusive(&mutex);
    if(status.active&&admission==key&&(index=BindObserver(row,observer))>=0){auto& s=observers[index];
        ObserveSelection(s,target);
        if(!s.dispatching&&!s.pending.job){remote=s.remoteTurn&&Config::Get().debugAlienRemotePerception;s.remoteTurn=!s.remoteTurn;s.dispatching=remote;
            status.observerId=observer.id;
            if(remote){++status.remoteQueries;++s.readback.remoteQueries;}
            else{++status.localQueries;++s.readback.localQueries;}}
    }
    ReleaseSRWLockExclusive(&mutex);
    if(!remote){queryOriginal(manager,row);return;}
    Scoped selected(target,key);queryOriginal(manager,row);
    //31F3F0 either emits its native immediate event, or constructs exactly one
    // EBE458 job under row+1C. Associate only that genuine job; allocate none.
    const auto count=Word(list+4),node=Word(list+0xC),job=Word(node);
    const bool exact=count==1&&Word(row+0x1C)==list&&Word(row+8)==observer.body&&Word(row+12)==observer.id&&
        node&&job&&Word(job)==image+0xEBE458;
    AcquireSRWLockExclusive(&mutex);
    auto& s=observers[index];s.dispatching=false;
    if(count){
        if(exact&&!s.pending.job&&JobSlot(job)<0){s.pending={reinterpret_cast<uintptr_t>(manager),row,list,node,job,observer,target,key,GetTickCount()};
            s.readback.job=job;status.targetId=target.id;status.state="native_remote_ray_pending";}
        // Same call, same level: a job that cannot be associated exactly is
        // left untracked (stale rule); its callbacks run unscoped.
        else ++status.staleDropped;
    }
    ReleaseSRWLockExclusive(&mutex);
}
// Director focus. The Alien's pacing jobs
// ask 38BAF0 for "the player" and get the local one: the STALK sweep box
// (3586A0 -> 3586B1), the STALK objective (357270 -> 357278), the job
// activity's position and urgency (357320 -> 35732B, 358AA0 -> 358AFC) and the
// HIDING_PLAYER end-of-search hint (363E80, an inline player[0] read; HintGate).
// When a local Alien's own selection (system body+34A8, record +10 -> +42C)
// is the remote player's current copy, those sites get the copy instead: the
// retail code then centres the search and the hint on the player it hunts, as
// it does for a local player in single player. No global player pointer,
// camera or target record is written; any doubt returns the retail answer.
uintptr_t DirectorCopy(uintptr_t alien){
    if(!alien||Config::Get().directorFocus!="target"||Word(alien)!=image+0xEF5D80)return 0;
    const auto spec=Word(alien+0x64);if(!spec||Word(spec+4)!=1||!Byte(spec+0x1F))return 0;  // a local Alien
    {uintptr_t sent=0;const int own=second_alien_gate::SentTo(alien,sent);if(own>=0)return own?sent:0;}   // the second Alien: to its prey
    // The host's player is down ([net] spectate): the copy is the only player there is to stalk.
    if(spectate_gate::shielded[0].load(std::memory_order_relaxed)){
        uint64_t key=0;AcquireSRWLockShared(&mutex);key=admission;ReleaseSRWLockShared(&mutex);Target target;
        if(Admitted(key)&&CaptureTarget(target)&&spectate_gate::Shielded(target.local)&&!spectate_gate::Shielded(target.body))return target.body;}
    const auto system=Word(alien+0x34A8);if(!system||Word(system+4)!=alien+0x33E0)return 0;
    const auto record=Word(system+0x10),body=record?Word(record+0x42C):0,id=record?Word(record+0x430):0;
    if(!body||!id||Word(body+0x50)!=id)return 0;
    uint64_t key=0;AcquireSRWLockShared(&mutex);key=admission;ReleaseSRWLockShared(&mutex);
    Target target;if(!Admitted(key)||!CaptureTarget(target)||target.body!=body||target.id!=id)return 0;
    return body;
}
// While it hunts neither player: alien_hint_turn.h. One state, for the level's own Alien (the second one is sent to its prey above).
alien_hint::State hintState;uintptr_t hintAlien=0;uint32_t hintAlienId=0;uint64_t hintKey=0;
uintptr_t DirectorSubject(uintptr_t alien){
    const auto hunted=DirectorCopy(alien);const auto& cfg=Config::Get();
    if(!alien||!cfg.directorTurns||cfg.directorFocus!="target"||Word(alien)!=image+0xEF5D80)return hunted;
    const auto spec=Word(alien+0x64);if(!spec||Word(spec+4)!=1||!Byte(spec+0x1F))return hunted;
    {uintptr_t sent=0;if(second_alien_gate::SentTo(alien,sent)>=0)return hunted;}
    uint64_t key=0;AcquireSRWLockShared(&mutex);key=admission;ReleaseSRWLockShared(&mutex);
    Target target;if(!Admitted(key)||!CaptureTarget(target))return hunted;
    if(spectate_gate::Shielded(target.local)||spectate_gate::Shielded(target.body))return hunted;   // one is down: the other is the only one
    const auto system=Word(alien+0x34A8),record=system&&Word(system+4)==alien+0x33E0?Word(system+0x10):0;
    const auto body=record?Word(record+0x42C):0,id=record?Word(record+0x430):0;
    const bool valid=body&&id&&Word(body+0x50)==id;
    const auto hunts=hunted?alien_hint::Who::Copy:valid&&body==target.local?alien_hint::Who::Host:alien_hint::Who::None;
    AcquireSRWLockExclusive(&mutex);
    if(hintAlien!=alien||hintAlienId!=Word(alien+0x50)||hintKey!=key){hintState={};hintAlien=alien;hintAlienId=Word(alien+0x50);hintKey=key;}
    const auto before=hintState.turn;const auto who=cfg.debugAlienHintMs?alien_hint::Subject(hintState,hunts,GetTickCount(),cfg.debugAlienHintMs,cfg.debugAlienHintMs):alien_hint::Subject(hintState,hunts,GetTickCount());
    const bool turned=hintState.turn!=before&&hintState.turn!=alien_hint::Who::None;
    if(status.active&&hunts==alien_hint::Who::None)++(who==alien_hint::Who::Copy?status.director.idleCopy:status.director.idleHost);
    ReleaseSRWLockExclusive(&mutex);
    if(turned)AIMP_INFO("alien director: it hunts nobody, its hints now point at the %s",who==alien_hint::Who::Copy?"friend":"host");
    return who==alien_hint::Who::Copy?target.body:0;
}
void DirectorCount(unsigned seam,bool copy){if(seam>=AlienDirectorSeams)return;AcquireSRWLockExclusive(&mutex);
    if(status.active){auto& c=copy?status.director.copy[seam]:status.director.host[seam];++c;}ReleaseSRWLockExclusive(&mutex);}
// ---------------------------------------------------------------------------
// NPC senses of the copy ([ownership] npc_sense_copy, host only).
// Retail answers these reads with players[0] (38BAF0) or the global camera:
// - 331BE0, the per-record update (ecx = esi = a target record: +8 observer,
//   +42C/+430 target body/id; +495 set by the sight result 2E2900): if
//   +495, it takes "the player's" torch point (2CF280 -> 38BAF0 at 2CF280,
//   return 2CF285, called from 332029), then 38BAF0 at 332032 and tests that
//   player's torch byte +2BA at 33203F; lit and visible (2FC990) -> a
//   flashlight stimulus (32F1C0) on THIS record. So a record of the copy was
//   tested against the host's torch. For a record whose target is the current
//   copy, 2CF285 answers the copy (its controller +70/+90 are its own eye and
//   look point) and the 33203F
//   gate reads the partner's torch level, which travels in the PLR State
//   (byte 125). The copy's own body+2BA stays 0 on purpose (full_player_torch.h).
// - 31B140, the AI director's per-frame proximity/flashlight pass (from the
//   AI frame 3D4F30): a period timer +C, per agent entry (+18, stride 6C) a
//   mark +60 and two floats +64/+68; marked agents get message 0x11 with the
//   player's pair and position. After the retail pass it runs once more for
//   the copy, with the copy's own timer and marks swapped in and out (keyed by
//   agent), 38BAF0 at 31B166 answering the copy and the torch read 31B332
//   answering the partner's level. (The radius +28C is -1 at TECH_COMMS, so
//   only the torch marks.)
// - 385BF0 (only caller 2D33D0, ConditionAngleFromTargetAgainstTargetCamera-
//   DirnLessThan, the humans' SEEN_PLAYER_AIM_WEAPON): a player-class body's
//   "camera direction" is the global camera (the host's aim); for the copy it
//   is the copy's replicated aim direction.
// Nothing here writes a target, an alertness or a relation: the NPC's own
// tree decides what it does with what it now perceives.
thread_local bool directorCopyPass=false;thread_local Target directorTarget;
bool SenseEnabled(){return Config::Get().ownershipNpcSenseCopy;}
bool SenseTarget(Target& out){uint64_t key=0;AcquireSRWLockShared(&mutex);key=admission;ReleaseSRWLockShared(&mutex);
    return SenseEnabled()&&Admitted(key)&&CaptureTarget(out);}
bool RecordTargetsCopy(uintptr_t record,Target& out){
    // Cheap pre-filter first (every record with +495 passes here): the target
    // is a player-class body this process does not own (spec+1C && !spec+1F).
    const auto body=record?Word(record+0x42C):0,spec=body?Word(body+0x64):0;
    if(!SenseEnabled()||!spec||!Byte(spec+0x1C)||Byte(spec+0x1F))return false;
    return SenseTarget(out)&&Word(record+0x42C)==out.body&&Word(record+0x430)==out.id&&
        Word(record+8)&&Word(record+8)!=out.body&&Word(record+8)!=out.local;}
uint8_t PartnerTorch(uintptr_t copy){uint8_t torch=0;FullPlayerAimState aim{};bool fresh=false;
    return FullPlayerRemoteTorchSample(copy,torch,aim,fresh)&&torch?1:0;}
void SenseCount(uint32_t NpcSenseCopyCounts::*field){AcquireSRWLockExclusive(&mutex);if(status.active)++(status.sense.*field);ReleaseSRWLockExclusive(&mutex);}
// 33203F gate: 1 = the tested player's torch is on (continue 33204C), 0 = off (332106).
uint32_t __stdcall TorchGateDecide(uintptr_t record,uintptr_t player){
    Target t;
    if(RecordTargetsCopy(record,t)){const auto on=PartnerTorch(t.body);SenseCount(&NpcSenseCopyCounts::torchRecords);
        if(on)SenseCount(&NpcSenseCopyCounts::torchOn);return on;}
    return Byte(player+0x2BA)?1u:0u;
}
uintptr_t torchGateOriginal=0,torchOnContinue=0,torchOffContinue=0;
__declspec(naked) void TorchGate(){
    __asm pushfd
    __asm pushad
    __asm mov ebx,esp
    __asm sub esp,528
    __asm and esp,0fffffff0h
    __asm fxsave [esp]
    __asm push dword ptr [ebx+28]   // eax: the player 38BAF0 returned
    __asm push dword ptr [ebx+4]    // esi: the record
    __asm call TorchGateDecide
    __asm test eax,eax
    __asm jz torch_off
    __asm fxrstor [esp]
    __asm mov esp,ebx
    __asm popad
    __asm popfd
    __asm jmp dword ptr [torchOnContinue]
torch_off:
    __asm fxrstor [esp]
    __asm mov esp,ebx
    __asm popad
    __asm popfd
    __asm jmp dword ptr [torchOffContinue]
}
// 31B332 gate: al = the player's torch byte (the copy's: the partner's level).
uint32_t __stdcall DirectorTorchByte(uintptr_t player){
    if(directorCopyPass&&player&&player==directorTarget.body)return PartnerTorch(player);
    return Byte(player+0x2BA)?1u:0u;
}
uintptr_t directorGateOriginal=0,directorGateContinue=0;
__declspec(naked) void DirectorTorchGate(){
    __asm pushfd
    __asm pushad
    __asm mov ebx,esp
    __asm sub esp,528
    __asm and esp,0fffffff0h
    __asm fxsave [esp]
    __asm push dword ptr [ebx+4]    // esi: the player
    __asm call DirectorTorchByte
    __asm mov byte ptr [ebx+28],al  // the saved eax's low byte: mov al,[esi+2BA]
    __asm fxrstor [esp]
    __asm mov esp,ebx
    __asm popad
    __asm popfd
    __asm jmp dword ptr [directorGateContinue]
}
// The copy pass's own director state, keyed by agent.
struct DirectorMark {uintptr_t agent=0;uint8_t bytes[12]{};};
constexpr unsigned kDirectorAgents=64;
DirectorMark copyMarks[kDirectorAgents];unsigned copyMarkCount=0;float copyTimer=-1.0e30f;uint32_t copyGeneration=0;
using DirectorFn=void(__thiscall*)(void*);DirectorFn directorOriginal=nullptr;
void __fastcall DirectorPass(void* self,void*){
    directorOriginal(self);
    if(directorCopyPass||!SenseEnabled())return;
    Target t;if(!SenseTarget(t))return;
    const auto d=reinterpret_cast<uintptr_t>(self),entries=Word(d+0x18),count=Word(d+0x1C);
    if(!entries||count>kDirectorAgents)return;
    if(copyGeneration!=t.generation){copyGeneration=t.generation;copyMarkCount=0;copyTimer=-1.0e30f;}
    // Save the retail (local player) state, swap the copy's in.
    DirectorMark host[kDirectorAgents];uint8_t hostTimer[4]{};
    if(!Copy(d+0xC,hostTimer,4))return;
    for(uint32_t i=0;i<count;++i){const auto e=entries+i*0x6C;host[i].agent=Word(e+4);if(!Copy(e+0x60,host[i].bytes,12))return;}
    auto* raw=reinterpret_cast<uint8_t*>(d);
    std::memcpy(raw+0xC,&copyTimer,4);
    for(uint32_t i=0;i<count;++i){auto* e=reinterpret_cast<uint8_t*>(entries+i*0x6C);
        const DirectorMark* own=nullptr;for(unsigned k=0;k<copyMarkCount;++k)if(copyMarks[k].agent&&copyMarks[k].agent==host[i].agent)own=&copyMarks[k];
        if(own)std::memcpy(e+0x60,own->bytes,12);else e[0x60]=0;}
    {directorCopyPass=true;directorTarget=t;
     struct Clear{~Clear(){directorCopyPass=false;directorTarget={};}} clear;
     directorOriginal(self);}
    // Keep the copy's state; restore the retail one.
    const auto after=Word(d+0x1C),afterEntries=Word(d+0x18);
    uint32_t marked=0;
    // 31B140 never adds or removes entries (it only clears a dead agent's +4).
    std::memcpy(&copyTimer,raw+0xC,4);copyMarkCount=0;
    if(afterEntries==entries){const auto n=after<count?after:count;copyMarkCount=n;
        for(uint32_t i=0;i<n;++i){auto* e=reinterpret_cast<uint8_t*>(entries+i*0x6C);
            copyMarks[i].agent=Word(entries+i*0x6C+4);std::memcpy(copyMarks[i].bytes,e+0x60,12);marked+=e[0x60]!=0;
            std::memcpy(e+0x60,host[i].bytes,12);}
    }
    std::memcpy(raw+0xC,hostTimer,4);
    const bool torch=PartnerTorch(t.body)!=0;
    AcquireSRWLockExclusive(&mutex);if(status.active){++status.sense.directorPasses;status.sense.directorTorch+=torch;status.sense.directorMarked+=marked;}
    ReleaseSRWLockExclusive(&mutex);
}
// 385BF0 (thiscall body, out[4]; RET 4).
using AimDirFn=float*(__thiscall*)(void*,float*);AimDirFn aimOriginal=nullptr;
float* __fastcall AimDirection(void* body,void*,float* out){
    Target t;
    if(out&&SenseTarget(t)&&reinterpret_cast<uintptr_t>(body)==t.body){
        uint8_t torch=0;FullPlayerAimState aim{};bool fresh=false;
        if(FullPlayerRemoteTorchSample(t.body,torch,aim,fresh)&&aim.valid){
            const float* v=aim.direction;const float n=std::sqrt(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]);
            if(n>0.5f&&std::isfinite(n)){out[0]=v[0]/n;out[1]=v[1]/n;out[2]=v[2]/n;out[3]=0;
                SenseCount(&NpcSenseCopyCounts::aimCopy);return out;}
        }
    }
    return aimOriginal(body,out);
}
// ---------------------------------------------------------------------------
// View cones that watch "the player" ([ownership] npc_cone_copy, host only).
// TriggerViewCone (game vtable E1F500, update vt+200 = 170F10: thiscall on the
// interface esi = entity+18, RET 8) keeps a target list (its `target` pin,
// resolved by 170B10 -> 905DE0) and tests one entry per cycle: with +20 == 9,
// 170B10 takes list[+18 % n] into +1C (a handle); every frame 8B4760(+1C)
// resolves that handle to a body (a VariableThePlayer handle: interface vt+B0 =
// 931A0 -> 3866E0, the local user's character) and counts visibility hits in
// +24; at +20 == 6 a body with >= 2 hits is visible (8: enter 0x1000000 unless
// the handle is inside already) else not (7: exit if inside); then +20 = 9 and
// +1C is released. The CCTV_Camera archetype feeds it VariableThePlayer
// (TriggerSelect_4, DetectPlayerOnly = True), so a camera only ever tested the
// host's player; its full alarm starts NPC_SuspiciousItem (ShouldMakeAggressive)
// on the Androids (TriggerBindAllCharactersOfType), whose 323340 then calls
// SetAlertness(2): the native "spotted while trespassing" path to hostility.
// Here such a cone tests the two players in turn: the VariableThePlayer entity
// it watches answers the copy for whole cycles (every provider read of that
// entity: the cone's own test, the point tracker's aim, TargetCharacter) and
// switches player only after a cycle that did not see the current one, so a
// visible player keeps the cone (the single handle never flaps between enter
// and exit). No other VariableThePlayer and nothing of the cone is written.
struct ConeRow {uintptr_t cone=0,entity=0;bool copy=false,decided=false,lastVisible=false;NpcConeWatchRow stats;};
constexpr unsigned kCones=16;
ConeRow cones[kCones];uint32_t coneGeneration=0,coneUpdates=0,coneScoped=0,coneBound=0,coneStarts=0,coneStops=0;bool coneInstalled=false;
// Census: TriggerViewCone start 120BD0 / stop 120C60 (vt+28C/+290: +14 running, +20 = 9, update-list add/remove).
using ConeSwitchFn=uint32_t(__thiscall*)(void*,uintptr_t,uintptr_t);ConeSwitchFn coneStartOriginal=nullptr,coneStopOriginal=nullptr;
uint32_t __fastcall ConeStart(void* self,void*,uintptr_t a,uintptr_t b){InterlockedIncrement(reinterpret_cast<volatile LONG*>(&coneStarts));return coneStartOriginal(self,a,b);}
uint32_t __fastcall ConeStop(void* self,void*,uintptr_t a,uintptr_t b){InterlockedIncrement(reinterpret_cast<volatile LONG*>(&coneStops));return coneStopOriginal(self,a,b);}
SRWLOCK coneMutex=SRWLOCK_INIT;
thread_local uintptr_t coneScope=0;
using ConeFn=uint32_t(__thiscall*)(void*,uintptr_t,uintptr_t);ConeFn coneOriginal=nullptr;
bool ConeEnabled(){return Config::Get().ownershipNpcConeCopy;}
ConeRow* ConeByCone(uintptr_t cone){for(auto& c:cones)if(c.cone&&c.cone==cone)return &c;return nullptr;}
ConeRow* ConeByEntity(uintptr_t entity){for(auto& c:cones)if(c.entity&&c.entity==entity)return &c;return nullptr;}
void ConeGenerationLocked(){const auto g=CharacterSpawnGeneration();if(g!=coneGeneration){coneGeneration=g;for(auto& c:cones)c={};}}
uint32_t __fastcall ConeUpdate(void* self,void*,uintptr_t infos,uintptr_t arg){
    // With the switch off the cone stays retail (local player only); the census still runs.
    const auto cone=reinterpret_cast<uintptr_t>(self);
    const auto before=Word(cone+0x20);
    bool bound=false;
    AcquireSRWLockExclusive(&coneMutex);ConeGenerationLocked();++coneUpdates;bound=ConeByCone(cone)!=nullptr;ReleaseSRWLockExclusive(&coneMutex);
    if(bound&&before==9){
        // 170B10 starts this cone's next test cycle inside the original.
        Target t;const bool copy=ConeEnabled()&&SenseTarget(t);
        AcquireSRWLockExclusive(&coneMutex);
        if(auto* c=ConeByCone(cone)){
            if(!copy){if(c->copy){c->copy=false;++c->stats.flips;}}
            else if(c->decided&&!c->lastVisible){c->copy=!c->copy;++c->stats.flips;}
            c->decided=false;++c->stats.tests;if(c->copy)++c->stats.copyTests;
        }
        ReleaseSRWLockExclusive(&coneMutex);
    }
    const auto saved=coneScope;coneScope=cone;
    const auto result=coneOriginal(self,infos,arg);
    coneScope=saved;
    if(before<=5&&Word(cone+0x20)==9){
        const bool visible=Word(cone+0x24)>=2;
        AcquireSRWLockExclusive(&coneMutex);
        if(auto* c=ConeByCone(cone)){c->decided=true;c->lastVisible=visible;
            if(visible){if(c->copy)++c->stats.copySeen;else ++c->stats.localSeen;}}
        ReleaseSRWLockExclusive(&coneMutex);
    }
    return result;
}
}
bool AlienPerceptionConePlayer(uintptr_t entity,uintptr_t& body){
    body=0;if(!coneInstalled||!entity)return false;
    bool copy=false;
    AcquireSRWLockExclusive(&coneMutex);ConeGenerationLocked();
    if(coneScope){
        auto* c=ConeByCone(coneScope);
        if(!c&&!ConeByEntity(entity))for(auto& r:cones)if(!r.cone){r={};r.cone=coneScope;r.entity=entity;c=&r;++coneBound;break;}
        if(c&&c->entity==entity)++coneScoped;
    }
    if(auto* c=ConeByEntity(entity))copy=c->copy;
    ReleaseSRWLockExclusive(&coneMutex);
    if(!copy||!ConeEnabled())return false;
    Target t;if(!SenseTarget(t))return false;
    AcquireSRWLockExclusive(&coneMutex);if(auto* c=ConeByEntity(entity))++c->stats.copyAnswers;ReleaseSRWLockExclusive(&coneMutex);
    body=t.body;return true;
}
bool AlienPerceptionNoticeCopy(uintptr_t& body,uint32_t& generation){
    body=0;generation=0;if(!installed)return false;
    uint64_t key=0;AcquireSRWLockShared(&mutex);key=admission;ReleaseSRWLockShared(&mutex);
    Target t;if(!Admitted(key)||!CaptureTarget(t))return false;
    body=t.body;generation=t.generation;return true;
}
bool AlienPerceptionCopyBody(uintptr_t& body,uint32_t& generation){
    body=0;generation=0;if(!installed)return false;
    uint64_t key=0;AcquireSRWLockShared(&mutex);key=admission;ReleaseSRWLockShared(&mutex);
    FullPlayerNativeContext c;const auto r=FullPlayerRemoteGetSnapshot();
    if(!Admitted(key)||!FullPlayerCopyContext(c)||!r.active||!r.bound||!r.verified||r.actorId!=c.id||r.restartRequired||r.inputRevoked||
       r.scriptedHeld||r.pairedHeld||r.generation!=c.generation||c.generation!=CharacterSpawnGeneration()||
       Word(c.body)!=image+0xEF5D80||!(Word(c.body+0x33C)&65535))return false;
    body=c.body;generation=c.generation;return true;
}
NpcConeWatchCounts AlienPerceptionConeRead(){
    NpcConeWatchCounts out;out.installed=coneInstalled;out.enabled=ConeEnabled();out.starts=coneStarts;out.stops=coneStops;
    AcquireSRWLockShared(&coneMutex);out.updates=coneUpdates;out.scoped=coneScoped;out.bound=coneBound;
    for(const auto& c:cones)if(c.cone&&out.count<8){auto r=c.stats;r.cone=uint32_t(c.cone);r.entity=uint32_t(c.entity);r.copy=c.copy;r.lastVisible=c.lastVisible;out.rows[out.count++]=r;}
    ReleaseSRWLockShared(&coneMutex);return out;
}
namespace {
uintptr_t SelectedPlayerForCaller(uintptr_t caller,uintptr_t ebp=0,uintptr_t esi=0,uintptr_t ecx=0,uintptr_t outer=0){
    // 30E700's notice sites in the copy's pass (npc_notice.h).
    {uintptr_t body=0;if(NpcNoticePlayerForCaller(caller,body))return body;}
    // 2DF340's squad chatter reads (npc_chatter.h): the player nearer to the squad.
    {uintptr_t body=0;if(NpcChatterPlayerForCaller(caller,ebp,body))return body;}
    if(scope.remote&&(caller==0x31F41D||caller==0x2CF285||caller==0x31FD3F||caller==0x31FE8F))
        return Admitted(scope.admission)&&TargetCurrent(scope.target)?scope.target.body:0;
    if(caller==0x31B16B&&directorCopyPass)return TargetCurrent(directorTarget)?directorTarget.body:0;
    // 2CF280's first instruction is the call; its caller's esi is the record.
    if(caller==0x2CF285&&outer==0x33202E&&torchGateOriginal){Target t;
        if(RecordTargetsCopy(esi,t)){SenseCount(&NpcSenseCopyCounts::torchPoints);return t.body;}}
    unsigned seam=AlienDirectorSeams;uintptr_t alien=0;
    switch(caller){
    case 0x3586B1:seam=0;alien=Word(ebp+8);break;              // cdecl(alien,out): [ebp+8]
    case 0x357278:seam=1;alien=Word(esi+0x10);break;           // esi = the STALK job, +10 its Alien
    case 0x35732B:seam=2;alien=Word(Word(ecx+4)+0x10);break;   // ecx = the job activity, +4 its job
    case 0x358AFC:seam=3;alien=Word(Word(esi+4)+0x10);break;   // esi = the job activity
    default:break;}
    if(seam<AlienDirectorSeams&&directorInstalled){const auto copy=DirectorSubject(alien);
        if(Word(alien)==image+0xEF5D80&&Word(Word(alien+0x64)+4)==1)DirectorCount(seam,copy!=0);
        if(copy)return copy;}
    const auto native=FullPlayerHeldMonitorPlayer(caller,playerOriginal());
    // 00C1C0's idle fallback (nearer_player.h): esi is its state machine, +0 the NPC.
    if(caller==0xC296)return NearerPlayerIdle(esi,native);
    return native;
}
uintptr_t __cdecl SelectedPlayerRegs(uintptr_t ret,uintptr_t outer,uintptr_t ebp,uintptr_t esi,uintptr_t ecx){
    return SelectedPlayerForCaller(ret-image,ebp,esi,ecx,outer-image);}
// 38BAF0 is cdecl with no arguments; the director sites identify their Alien
// only through the caller's registers at the call (ebp, esi, ecx), so the
// entry keeps them for the delegate. The callers already treat 38BAF0 as a
// call that clobbers eax/ecx/edx (the previous C++ detour did). `outer` is the
// caller's next stack slot: for 2CF280, whose first instruction is the call,
// that is 2CF280's own return address (a plain stack read for other callers).
__declspec(naked) uintptr_t SelectedPlayer(){
    __asm push ecx
    __asm push esi
    __asm push ebp
    __asm push dword ptr [esp+16]
    __asm push dword ptr [esp+16]
    __asm call SelectedPlayerRegs
    __asm add esp,20
    __asm ret
}
// 363E80 (the HIDING_PLAYER job's end, vtable ED7458 +54) loads player[0] into
// edi at 363E9F..363EBB, then: SHOULD_BREAKOUT if that player hides (flag 13),
// and refreshes the Alien's record of it (2D57F0, +484 = now, 2C4560). At
// 363EBF (esi = the job, +10 its Alien) edi becomes the copy when the Alien's
// own selection is the copy, so the hint and the breakout follow the hider it
// searched for. The host's own record is then untouched, as retail leaves a
// player it did not search for.
uintptr_t __stdcall HintPlayer(uintptr_t player,uintptr_t job){
    const auto alien=Word(job+0x10);if(Word(alien)!=image+0xEF5D80||Word(Word(alien+0x64)+4)!=1)return player;
    const auto copy=DirectorSubject(alien);DirectorCount(4,copy!=0);return copy?copy:player;}
// Menace: 2FBEB0, the menace manager's
// update (thiscall, body+34D0 of each Alien; its only caller is the AI
// component update 3342A0), fills the RETREAT gauge from the LOCAL camera only.
// After it runs, a local Alien gets the same fill for the client's view, at
// most once per frame together with the local camera: the native amount
// dt*(1-k)/menace_gauge_seconds_to_fill (2E2DC0 on the preset body+42A4), k =
// d^2/64 to the copy within 8 m (2CEC00), less what the local camera added this
// frame, through the one native gauge add 2F4720: activation, menace counts,
// back-off and withdrawal stay native. Two sources say whether the client sees it:
// - Reported ([alien] director_exposure_probe, a live DXP1 stream): the client ran
//   retail's frustum and ray leaves against its own camera on its replica of this
//   Alien (director_exposure.cpp) and its latest report is fresh and "seen".
//   The Alien's selection must be a player (2FBEB0's own target gate).
// - Approximation (no live stream): a local Alien whose selection is the current
//   copy sees it (its record's visibility +474 > 0, written within the last
//   second, +478) and the copy's replicated camera (presented input aim: camera
//   position and direction) faces it. No ray test: a hidden copy (not seen by
//   the Alien) never menaces; retail's hidden local camera does.
// The same update on a client's held replica (spec+1F = 0) runs the probe.
using MenaceUpdateFn=void(__thiscall*)(void*);MenaceUpdateFn menaceOriginal=nullptr;
using MenaceRangeFn=bool(__thiscall*)(void*,uintptr_t,float*);MenaceRangeFn menaceRange=nullptr;
using MenaceFillFn=float(__thiscall*)(void*,uint32_t);MenaceFillFn menaceFill=nullptr;
using MenaceAddFn=void(__thiscall*)(void*,float);MenaceAddFn menaceAdd=nullptr;
bool Real(uintptr_t at,float& out){return Copy(at,&out,4)&&std::isfinite(out);}
double Clock(uintptr_t rva){double v=0;Copy(image+rva,&v,8);return v;}
uint8_t U8(uintptr_t at){uint8_t v=0;Copy(at,&v,1);return v;}
// The selected target when it is a player (2FBEB0: record +42C/+430 live, [target+31C]+48).
uintptr_t SelectedPlayerTarget(uintptr_t alien){
    const auto system=Word(alien+0x34A8);if(!system||Word(system+4)!=alien+0x33E0)return 0;
    const auto record=Word(system+0x10),body=record?Word(record+0x42C):0,id=record?Word(record+0x430):0;
    if(!body||!id||Word(body+0x50)!=id)return 0;
    const auto kind=Word(body+0x31C);return kind&&Byte(kind+0x48)?body:0;
}
// The client's current copy, for an Alien whose selection is a player (either one).
uintptr_t ExposureCopy(uintptr_t alien){
    if(!SelectedPlayerTarget(alien))return 0;
    uint64_t key=0;AcquireSRWLockShared(&mutex);key=admission;ReleaseSRWLockShared(&mutex);
    Target target;if(!Admitted(key)||!CaptureTarget(target))return 0;
    return target.body;
}
AlienDirectorCounts::Menace ReadMenace(uintptr_t menace,uintptr_t alien,uintptr_t gauge){
    AlienDirectorCounts::Menace m;m.valid=Real(gauge+0x68,m.value);Real(gauge+0x6C,m.pending);m.level=Word(gauge+0x74);
    m.phase=Word(menace+0x1E4);m.menaces=U8(menace+0x1F5);m.sweeps=U8(menace+0x1F6);m.perMenace=U8(menace+0x1F7);
    m.maxReached=U8(menace+0x1F4);m.suspended=U8(menace+0x1F1);m.sticky=U8(menace+0x1F3);m.hidden=U8(alien+0x2DA);
    // The withdraw state [[body+34F0]+18]+0 (3334E0 writes 1 there): 0 not, 1 needs to, 2 withdrawing.
    const auto withdraw=Word(Word(alien+0x34F0)+0x18);m.withdraw=withdraw?Word(withdraw):0;
    return m;
}
void __fastcall MenaceUpdate(void* self,void*){
    const auto menace=reinterpret_cast<uintptr_t>(self);
    menaceOriginal(self);
    const auto alien=Word(menace+0x1D0),gauge=Word(menace+0x1E0);
    if(!alien||!gauge||Word(alien)!=image+0xEF5D80)return;
    const auto spec=Word(alien+0x64);if(!spec||Word(spec+4)!=1)return;
    if(!Byte(spec+0x1F)){DirectorExposureProbe(menace);return;}   // a held replica: the client's own view
    second_alien_gate::Ai(alien);
    const double nowD=Clock(0x12410A8);const float now=float(nowD),dt=float(Clock(0x12410C0));
    auto m=ReadMenace(menace,alien,gauge);
    {AcquireSRWLockExclusive(&mutex);
     if(status.active){auto& d=status.director;
        if(d.menace.valid&&m.menaces>d.menace.menaces)d.otherMenaces+=m.menaces-d.menace.menaces;
        if(d.menace.valid&&m.withdraw!=d.menace.withdraw)++d.withdrawChanges;
        m.frames=d.menace.frames+1;d.menace=m;}
     ReleaseSRWLockExclusive(&mutex);}
    if(!Config::Get().directorExposure)return;
    // 2FBEB0's own gates: the Alien not hidden (37A300), one of its executor
    // flags, the world byte; a player-class target below.
    const auto executor=Word(alien+0x34D8);
    if(Byte(alien+0x2DA)||!Byte(image+0x12F0C8C)||!executor||!(Byte(executor+0x85)||Byte(executor+0x63)||Byte(executor+0x64)))return;
    const auto presets=Word(Word(image+0x12F0C88)+0x84);if(!presets)return;
    const float fill=menaceFill(reinterpret_cast<void*>(presets),Word(alien+0x42A4));
    // What the local camera added this frame (the gauge shows no trace of it: alien_director::NativeAdded).
    float seenStamp=0,kTarget=1;Real(menace+0x1EC,seenStamp);
    const auto selected=SelectedPlayerTarget(alien);
    const bool targetInRange=selected&&menaceRange(self,selected,&kTarget);
    const float native=alien_director::NativeAdded(seenStamp,now,targetInRange,kTarget,dt,fill);
    if(native>0){AcquireSRWLockExclusive(&mutex);if(status.active){++status.director.nativeFrames;status.director.nativeAdded+=native;}ReleaseSRWLockExclusive(&mutex);}
    const auto report=DirectorExposureLatest(Word(alien+0x54),Word(alien+0x58));
    const auto source=alien_director::ExposureSource(Config::Get().directorExposureProbe,report.live);
    const bool reported=source==alien_director::Source::Reported;
    uintptr_t copy=0;float k=0;
    if(reported){
        copy=ExposureCopy(alien);
        if(!copy||!report.fresh||!report.seen||!menaceRange(self,copy,&k)){
            AcquireSRWLockExclusive(&mutex);if(status.active){++status.director.reportedIdle;status.director.source="reported";}ReleaseSRWLockExclusive(&mutex);
            return;}
    }else{
        copy=DirectorCopy(alien);if(!copy)return;
        const auto kind=Word(copy+0x31C);if(!kind||!Byte(kind+0x48))return;
        if(!menaceRange(self,copy,&k))return;
        const auto record=Word(Word(alien+0x34A8)+0x10);float visible=0,at=0;
        if(Word(record+0x42C)!=copy||!Real(record+0x474,visible)||!(visible>0)||!Real(record+0x478,at)||nowD-at>1.0)return;
        full_player_input::Frame frame;float root[3]{},target[3]{};
        if(!FullPlayerCopyPresentedInput(copy,frame)||!frame.aim.valid||!Copy(copy+0x70,root,12)||!Copy(alien+0x70,target,12))return;
        const float eye[3]={root[0]+frame.aim.cameraOffset[0],root[1]+frame.aim.cameraOffset[1],root[2]+frame.aim.cameraOffset[2]};
        target[1]+=alien_director::kAlienHeight;
        if(!alien_director::Faces(frame.aim.direction,eye,target))return;
        AcquireSRWLockExclusive(&mutex);if(status.active)++status.director.seen;ReleaseSRWLockExclusive(&mutex);
    }
    const float add=alien_director::TopUp(dt,k,fill,native);
    if(!(add>0))return;
    const auto phaseBefore=Word(menace+0x1E4);const auto menacesBefore=U8(menace+0x1F5);
    menaceAdd(self,add);
    auto after=ReadMenace(menace,alien,gauge);
    const bool activated=alien_director::Activated(phaseBefore,after.phase,menacesBefore,after.menaces);
    bool log=false;uint32_t frames=0;float total=0;
    AcquireSRWLockExclusive(&mutex);
    if(status.active){auto& d=status.director;
        if(reported){frames=++d.reportedFrames;total=(d.reportedAdded+=add);d.source="reported";if(activated)++d.reportedActivations;}
        else{frames=++d.exposed;total=(d.added+=add);d.source="approx";if(activated)++d.approxActivations;}
        log=frames==1||activated;
        d.gauge=after.value+after.pending;d.menaces=after.menaces;d.phase=after.phase?1:0;
        after.frames=d.menace.frames;d.menace=after;}   // an activation is this add's, not another rise
    ReleaseSRWLockExclusive(&mutex);
    // The first top-up of each source and each activation (twin evidence; at most a few per minute).
    if(log)AIMP_INFO("alien director: copy exposure (%s) frames=%u added=%.3f gauge=%.3f level=%u menaces=%u phase=%s k=%.2f%s",
        reported?"client probe":"approximation",frames,total,after.value+after.pending,after.level,unsigned(after.menaces),
        after.phase?"approach":"back_off",k,activated?" ACTIVATED":"");
}
uintptr_t hintOriginal=0;
__declspec(naked) void HintGate(){
    __asm pushfd
    __asm pushad
    __asm mov ebx,esp
    __asm sub esp,528
    __asm and esp,0fffffff0h
    __asm fxsave [esp]
    __asm push dword ptr [ebx+4]
    __asm push dword ptr [ebx]
    __asm call HintPlayer
    __asm mov dword ptr [ebx],eax
    __asm fxrstor [esp]
    __asm mov esp,ebx
    __asm popad
    __asm popfd
    __asm jmp dword ptr [hintOriginal]
}
void __fastcall RayResult(void* job,void*,uintptr_t observer,uint32_t visible,uint32_t blocked,uint32_t hit,float dt){
    SuspendScope suspend;Execution execution;
    Ray tracked;AcquireSRWLockShared(&mutex);const auto index=JobSlot(reinterpret_cast<uintptr_t>(job));
    if(index>=0)tracked=observers[index].pending;ReleaseSRWLockShared(&mutex);
    if(index<0){resultOriginal(job,observer,visible,blocked,hit,dt);return;}
    const bool valid=RayCurrent(tracked,reinterpret_cast<uintptr_t>(job),observer)&&Admitted(tracked.admission)&&TargetCurrent(tracked.target);
    // Scope remains explicitly remote even when revoked; original callback's
    // player-null branch suppresses attribution while native queue cleanup runs.
    Scoped selected(valid?tracked.target:Target{},tracked.admission);resultOriginal(job,observer,visible,blocked,hit,dt);
    AcquireSRWLockExclusive(&mutex);if(valid){++status.remoteResults;++observers[index].readback.remoteResults;}
    else{++status.revokedResults;++observers[index].readback.revokedResults;}ReleaseSRWLockExclusive(&mutex);
}
void __fastcall RayFailed(void* job,void*,uintptr_t observer,float dt){
    SuspendScope suspend;Execution execution;
    Ray tracked;AcquireSRWLockShared(&mutex);const auto index=JobSlot(reinterpret_cast<uintptr_t>(job));
    if(index>=0)tracked=observers[index].pending;ReleaseSRWLockShared(&mutex);
    if(index<0){failedOriginal(job,observer,dt);return;}
    const bool valid=RayCurrent(tracked,reinterpret_cast<uintptr_t>(job),observer)&&Admitted(tracked.admission)&&TargetCurrent(tracked.target);
    Scoped selected(valid?tracked.target:Target{},tracked.admission);failedOriginal(job,observer,dt);
    AcquireSRWLockExclusive(&mutex);if(valid){++status.remoteResults;++observers[index].readback.remoteResults;}
    else{++status.revokedResults;++observers[index].readback.revokedResults;}ReleaseSRWLockExclusive(&mutex);
}
void* __fastcall RayDestroy(void* job,void*,uint32_t flags){
    SuspendScope suspend;Execution execution;
    const auto generation=CharacterSpawnGeneration();const bool exact=Word(reinterpret_cast<uintptr_t>(job))==image+0xEBE458;
    auto* result=destroyOriginal(job,flags);
    AcquireSRWLockExclusive(&mutex);const auto index=JobSlot(reinterpret_cast<uintptr_t>(job));if(index>=0){auto& s=observers[index];
        if(s.pending.target.generation==generation&&generation==CharacterSpawnGeneration()&&exact){
            s.pending={};s.readback.job=0;
            if(!Pending()){status.targetId=0;if(!status.failed)status.state=status.active?"native_queries_ready":"idle";}
        }else Fault("native_perception_destructor_lifetime_changed");
    }ReleaseSRWLockExclusive(&mutex);return result;
}
// 3B8590 (thiscall body, out, native only): a player's head as others see it, asked by the sight points (3CAEF0), by NPCs that turn
// their heads and weapons to it and by conditions (21 callers). For the partner's copy it is its owner's own eye (copy_sight.h);
// failing that the copy's own body, never retail's early answer for a player: the camera of THIS machine while its player leans.
float* __fastcall ActorAnchor(void* body,void*,float* out,uint8_t forceNative){
    if(!forceNative&&FullPlayerCopyOwnsBody(reinterpret_cast<uintptr_t>(body))){
        if(CopySightAnchor(reinterpret_cast<uintptr_t>(body),out))return out;
        forceNative=1;AcquireSRWLockExclusive(&mutex);++status.nativeAnchors;ReleaseSRWLockExclusive(&mutex);
    }
    return anchorOriginal(body,out,forceNative);
}
// 3F45D0 (cdecl(slot), called only by the character contact handler 3FFC80 for the contact's own body):
// the character table (1308838, 18 slots of 30h, script pair +C/+10) slot as a CATHODE CHARACTER
// (2544E0). The copy's pair is a LOGIC_CHARACTER without that interface, so the native result is null
// and the handler skipped its whole player branch, touch exchange included: message 3 to the touched
// NPC (3FEE70 -> 331060 case 3 -> 32F000 -> TOUCHED), which is how the Alien first notices a player
// that bumps into it or stands in its way. Only a null result for the slot holding the copy's own
// pair becomes the copy; every other slot and every native result pass through.
uintptr_t __cdecl ContactCharacterHook(uint32_t slot){
    const auto native=contactOriginal(slot);
    if(native||slot>=0x12||!Config::Get().debugAlienRemotePerception)return native;
    uint64_t key=0;AcquireSRWLockShared(&mutex);key=admission;ReleaseSRWLockShared(&mutex);
    const auto table=Word(image+0x1308838);Target target;
    if(!table||!Admitted(key)||!CaptureTarget(target)||Word(table+slot*0x30+0xC)!=Word(target.body+0x54)||
       Word(table+slot*0x30+0x10)!=Word(target.body+0x58))return 0;
    AcquireSRWLockExclusive(&mutex);++status.copyContacts;ReleaseSRWLockExclusive(&mutex);
    return target.body;
}
}
void AlienPerceptionInstall(){
    if(attempted)return;attempted=true;image=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    auto match=[](uintptr_t rva,const char* bytes,size_t n){uint8_t actual[16]{};return Copy(image+rva,actual,n)&&!std::memcmp(actual,bytes,n);};
    if(!match(0x31F3F0,"\x55\x8B\xEC\x83\xE4\xF0",6)||!match(0x38BAF0,"\xA1",1)||
       Word(image+0x38BAF1)!=image+0x12F0C88||!match(0x31FD20,"\x64\xA1\0\0\0\0",6)||
       !match(0x31FE70,"\x64\xA1\0\0\0\0",6)||!match(0x2CBBB0,"\x6A\xFF\x68",3)||
       !match(0x3B8590,"\x55\x8B\xEC\x83\xE4\xF0",6)||!match(0x3F45D0,"\x83\xEC\x08\x8B\x44\x24\x0C",7)||
       Word(image+0x3F45DF)!=image+0x1308838||!match(0x3FFD48,"\xE8",1)||Word(image+0x3FFD49)!=uint32_t(0x3F45D0-0x3FFD4D)||
       Word(image+0xEBE458)!=image+0x2CBBB0||Word(image+0xEBE458+0x14)!=image+0x31FD20||Word(image+0xEBE458+0x18)!=image+0x31FE70)return;
    installed=HookFunction(reinterpret_cast<void*>(image+0x31F3F0),reinterpret_cast<void*>(&QueryPlayers),reinterpret_cast<void**>(&queryOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x38BAF0),reinterpret_cast<void*>(&SelectedPlayer),reinterpret_cast<void**>(&playerOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x31FD20),reinterpret_cast<void*>(&RayResult),reinterpret_cast<void**>(&resultOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x31FE70),reinterpret_cast<void*>(&RayFailed),reinterpret_cast<void**>(&failedOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x2CBBB0),reinterpret_cast<void*>(&RayDestroy),reinterpret_cast<void**>(&destroyOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x3B8590),reinterpret_cast<void*>(&ActorAnchor),reinterpret_cast<void**>(&anchorOriginal))&&
        HookFunction(reinterpret_cast<void*>(image+0x3F45D0),reinterpret_cast<void*>(&ContactCharacterHook),reinterpret_cast<void**>(&contactOriginal));
    // The director sites: each a direct call to 38BAF0 returning to the listed
    // RVA, and 363E80's inline player[0] load ending at 363EBF.
    auto calls=[&](uintptr_t ret){return match(ret-5,"\xE8",1)&&Word(image+ret-4)==uint32_t(0x38BAF0-ret);};
    if(installed&&calls(0x3586B1)&&calls(0x357278)&&calls(0x35732B)&&calls(0x358AFC)&&
       match(0x363E9F,"\xA1",1)&&Word(image+0x363EA0)==image+0x12F0C88&&match(0x363EB9,"\x8B\x39\xEB\x02\x33\xFF",6)&&
       match(0x363EBF,"\xF3\x0F\x10\x8E\xB8\x00\x00\x00",8)&&match(0x363F6C,"\x57",1))
        directorInstalled=HookFunction(reinterpret_cast<void*>(image+0x363EBF),reinterpret_cast<void*>(&HintGate),reinterpret_cast<void**>(&hintOriginal));
    // Menace: 2FBEB0's prologue, its leaves 2CEC00 (range, ret 8), 2E2DC0
    // (seconds to fill) and 2F4720 (the gauge add), as 2FBEB0 calls them.
    if(directorInstalled&&match(0x2FBEB0,"\x83\xEC\x1C\x53\x56\x8B\xF1",7)&&match(0x2FBF88,"\xE8",1)&&Word(image+0x2FBF89)==uint32_t(0x2CEC00-0x2FBF8D)&&
       match(0x2FC016,"\xE8",1)&&Word(image+0x2FC017)==uint32_t(0x2E2DC0-0x2FC01B)&&match(0x2FC039,"\xE8",1)&&Word(image+0x2FC03A)==uint32_t(0x2F4720-0x2FC03E)&&
       match(0x3761E0,"\x8B\x89\xA4\x42\x00\x00",6)){
        menaceRange=reinterpret_cast<MenaceRangeFn>(image+0x2CEC00);menaceFill=reinterpret_cast<MenaceFillFn>(image+0x2E2DC0);
        menaceAdd=reinterpret_cast<MenaceAddFn>(image+0x2F4720);
        exposureInstalled=HookFunction(reinterpret_cast<void*>(image+0x2FBEB0),reinterpret_cast<void*>(&MenaceUpdate),reinterpret_cast<void**>(&menaceOriginal));
    }
    // NPC senses of the copy (see "NPC senses of the copy" above). The switch is
    // read per call, so the hooks are installed regardless of it.
    if(!installed)return;
    // 331BE0: 332029 call 2CF280; 332032 call 38BAF0; 33203F cmp byte [eax+2BA],0; je 332106.
    if(calls(0x332037)&&match(0x332029,"\xE8",1)&&Word(image+0x33202A)==uint32_t(0x2CF280-0x33202E)&&
       match(0x2CF280,"\xE8",1)&&Word(image+0x2CF281)==uint32_t(0x38BAF0-0x2CF285)&&
       match(0x33203F,"\x80\xB8\xBA\x02\x00\x00\x00\x0F\x84",9)&&Word(image+0x332048)==uint32_t(0x332106-0x33204C)){
        torchOnContinue=image+0x33204C;torchOffContinue=image+0x332106;
        if(!HookFunction(reinterpret_cast<void*>(image+0x33203F),reinterpret_cast<void*>(&TorchGate),reinterpret_cast<void**>(&torchGateOriginal)))torchGateOriginal=0;
    }
    // 31B140: prologue; 31B166 call 38BAF0 (esi = the player); 31B332 mov al,[esi+2BA]; mov [esp+17],al.
    if(calls(0x31B16B)&&match(0x31B140,"\x55\x8B\xEC\x83\xE4\xF0\x64\xA1\x00\x00\x00\x00",12)&&match(0x31B16B,"\x8B\xF0",2)&&
       match(0x31B332,"\x8A\x86\xBA\x02\x00\x00\x88\x44\x24\x17",10)){
        directorGateContinue=image+0x31B338;
        if(HookFunction(reinterpret_cast<void*>(image+0x31B332),reinterpret_cast<void*>(&DirectorTorchGate),reinterpret_cast<void**>(&directorGateOriginal))&&
           !HookFunction(reinterpret_cast<void*>(image+0x31B140),reinterpret_cast<void*>(&DirectorPass),reinterpret_cast<void**>(&directorOriginal)))
            directorOriginal=nullptr;
    }
    // 385BF0: push ebp; mov ebp,esp; and esp,-16; mov eax,[ecx+31C].
    if(match(0x385BF0,"\x55\x8B\xEC\x83\xE4\xF0\x8B\x81\x1C\x03\x00\x00",12))
        HookFunction(reinterpret_cast<void*>(image+0x385BF0),reinterpret_cast<void*>(&AimDirection),reinterpret_cast<void**>(&aimOriginal));
    // View cones (see "View cones" above): 170F10 is TriggerViewCone's vt+200
    // (game vtable E1F500); mov eax,fs:[0]; push -1; push 1123C40; ...;
    // 170F2B cmp [esi+20],9; 170F3F call 170B10; 170F72 call 4B4760 (the body
    // of +1C); the VariableThePlayer interface's vt+B0 is the provider 931A0.
    if(Word(image+0xE1F500+0x200)==image+0x170F10&&match(0x170F10,"\x64\xA1\x00\x00\x00\x00\x6A\xFF\x68",9)&&
       Word(image+0x170F19)==image+0xD23C40&&match(0x170F2B,"\x83\x7E\x20\x09",4)&&
       match(0x170F3F,"\xE8",1)&&Word(image+0x170F40)==uint32_t(0x170B10-0x170F44)&&
       match(0x170F6E,"\x8D\x46\x1C\x50\xE8",5)&&Word(image+0x170F73)==uint32_t(0x4B4760-0x170F77)&&
       Word(image+0xDD1028+0xB0)==image+0x931A0)
        coneInstalled=HookFunction(reinterpret_cast<void*>(image+0x170F10),reinterpret_cast<void*>(&ConeUpdate),reinterpret_cast<void**>(&coneOriginal));
    if(coneInstalled&&Word(image+0xE1F500+0x28C)==image+0x120BD0&&Word(image+0xE1F500+0x290)==image+0x120C60){
        HookFunction(reinterpret_cast<void*>(image+0x120BD0),reinterpret_cast<void*>(&ConeStart),reinterpret_cast<void**>(&coneStartOriginal));
        HookFunction(reinterpret_cast<void*>(image+0x120C60),reinterpret_cast<void*>(&ConeStop),reinterpret_cast<void**>(&coneStopOriginal));}
    AIMP_INFO("alien perception: view-cone watch (170F10) installed=%d",coneInstalled?1:0);
}
bool AlienPerceptionBegin(uint64_t authority,uint64_t self,const npc_position::Epoch& epoch,uint32_t generation){
    if(!installed||!authority||!self||!epoch.Valid()||generation!=CharacterSpawnGeneration()||
       generation!=(authority==self?epoch.hostGeneration:epoch.clientGeneration)||!NpcPositionScopeMatches())return false;
    Execution execution;if(!execution.section)return false;AcquireSRWLockExclusive(&mutex);
    if(status.active){const bool same=!status.failed&&status.authority==authority&&status.self==self&&status.epoch==epoch&&status.generation==generation;
        ReleaseSRWLockExclusive(&mutex);return same;}
    if(status.failed||Pending()){ReleaseSRWLockExclusive(&mutex);return false;}
    status={};status.available=true;status.active=authority==self;status.authority=authority;status.self=self;status.epoch=epoch;status.generation=generation;
    ++admission;observers={};status.state=status.active?"native_queries_ready":"replica_perception_owned";ReleaseSRWLockExclusive(&mutex);return true;
}
void AlienPerceptionReset(){Execution execution;AcquireSRWLockExclusive(&mutex);status.active=false;++admission;
    if(!status.failed)status.state=Pending()?"draining_native_rays":"idle";ReleaseSRWLockExclusive(&mutex);}
void AlienPerceptionRecover(){Execution execution;AcquireSRWLockExclusive(&mutex);
    if(status.failed){for(auto& s:observers)if(!s.dispatching&&s.pending.job){s.pending={};s.readback.job=0;++status.staleDropped;}
        status.failed=status.active=false;++admission;status.state=Pending()?"draining_native_rays":"idle";}
    ReleaseSRWLockExclusive(&mutex);}
void AlienPerceptionForget(){Execution execution;AcquireSRWLockExclusive(&mutex);
    for(auto& s:observers)if(!s.dispatching&&s.pending.job){s.pending={};s.readback.job=0;++status.staleDropped;}   // a late answer of the engine then runs unscoped
    status.failed=status.active=false;++admission;status.state=Pending()?"draining_native_rays":"idle";ReleaseSRWLockExclusive(&mutex);}
bool AlienPerceptionQuiescent(){AcquireSRWLockShared(&mutex);const bool idle=!Pending();ReleaseSRWLockShared(&mutex);return idle;}
AlienPerceptionSnapshot AlienPerceptionRead(){
    AcquireSRWLockExclusive(&mutex);for(auto& s:observers)if(s.pending.job){
        // A job from an earlier level is a real lifetime hazard. A same-level
        // remote ray the engine has not answered in 5 s is not: stop tracking
        // it (a late native callback then runs unscoped, as for any untracked
        // job) instead of ending the whole session. Twin runs at ~10 fps hit
        // this within a minute.
        if(s.pending.target.generation!=CharacterSpawnGeneration())Fault("native_perception_cleanup_timeout_restart_required");
        else if(GetTickCount()-s.pending.queuedAt>5000){s.pending={};s.readback.job=0;++status.staleDropped;
            if(!Pending()&&!status.failed){status.targetId=0;status.state=status.active?"native_queries_ready":"idle";}}
    }
    auto out=status;out.available=installed;out.pending=Pending();out.director.installed=directorInstalled;out.director.exposureInstalled=exposureInstalled;
    out.sense.torchGate=torchGateOriginal!=0;out.sense.directorHook=directorOriginal!=nullptr;out.sense.directorGate=directorGateOriginal!=0;out.sense.aimHook=aimOriginal!=nullptr;
    for(unsigned i=0;i<observers.size();++i)out.observers[i]=observers[i].readback;
    ReleaseSRWLockExclusive(&mutex);return out;
}
std::string AlienPerceptionJson(){const auto s=AlienPerceptionRead();std::ostringstream o;
    o<<"{\"active\":"<<(s.active?"true":"false")<<",\"failed\":"<<(s.failed?"true":"false")
     <<",\"pending\":"<<(s.pending?"true":"false")<<",\"state\":\""<<s.state
     <<"\",\"admission\":{\"queryVisits\":"<<s.queryVisits<<",\"phaseRefused\":"<<s.phaseRefused
     <<",\"observerRefused\":"<<s.observerRefused<<",\"targetRefused\":"<<s.targetRefused
     <<",\"queueBusy\":"<<s.queueBusy<<",\"staleDropped\":"<<s.staleDropped<<",\"targetRefusal\":\""<<s.targetRefusal
     <<"\"},\"nativeAnchors\":"<<s.nativeAnchors<<",\"copyContacts\":"<<s.copyContacts
     <<",\"senseCopy\":{\"enabled\":"<<(Config::Get().ownershipNpcSenseCopy?"true":"false")<<",\"torchGate\":"<<(s.sense.torchGate?"true":"false")
     <<",\"directorHook\":"<<(s.sense.directorHook?"true":"false")<<",\"directorGate\":"<<(s.sense.directorGate?"true":"false")<<",\"aimHook\":"<<(s.sense.aimHook?"true":"false")
     <<",\"genericVisits\":"<<s.sense.genericVisits<<",\"torchRecords\":"<<s.sense.torchRecords<<",\"torchOn\":"<<s.sense.torchOn<<",\"torchPoints\":"<<s.sense.torchPoints
     <<",\"directorPasses\":"<<s.sense.directorPasses<<",\"directorTorch\":"<<s.sense.directorTorch<<",\"directorMarked\":"<<s.sense.directorMarked<<",\"aimCopy\":"<<s.sense.aimCopy;
    {const auto c=AlienPerceptionConeRead();
     o<<",\"cone\":{\"installed\":"<<(c.installed?"true":"false")<<",\"enabled\":"<<(c.enabled?"true":"false")<<",\"updates\":"<<c.updates
      <<",\"scoped\":"<<c.scoped<<",\"bound\":"<<c.bound<<",\"starts\":"<<c.starts<<",\"stops\":"<<c.stops<<",\"rows\":[";
     for(uint32_t i=0;i<c.count;++i){const auto& r=c.rows[i];
        o<<(i?",":"")<<"{\"cone\":"<<r.cone<<",\"entity\":"<<r.entity<<",\"copy\":"<<(r.copy?"true":"false")<<",\"lastVisible\":"<<(r.lastVisible?"true":"false")
         <<",\"tests\":"<<r.tests<<",\"copyTests\":"<<r.copyTests<<",\"localSeen\":"<<r.localSeen<<",\"copySeen\":"<<r.copySeen
         <<",\"flips\":"<<r.flips<<",\"copyAnswers\":"<<r.copyAnswers<<"}";}
     o<<"]}}";}
    o
     <<",\"director\":{\"installed\":"<<(s.director.installed?"true":"false")<<",\"focus\":\""<<Config::Get().directorFocus<<"\"";
    static const char* seams[AlienDirectorSeams]={"box","objective","activity","urgency","hint"};
    for(const char* side:{"copy","host"}){o<<",\""<<side<<"\":{";const auto* v=side[0]=='c'?s.director.copy:s.director.host;
        for(unsigned i=0;i<AlienDirectorSeams;++i)o<<(i?",":"")<<"\""<<seams[i]<<"\":"<<v[i];o<<"}";}
    o<<",\"exposure\":{\"installed\":"<<(s.director.exposureInstalled?"true":"false")<<",\"enabled\":"<<(Config::Get().directorExposure?"true":"false")
     <<",\"seen\":"<<s.director.seen<<",\"exposed\":"<<s.director.exposed<<",\"added\":"<<s.director.added<<",\"gauge\":"<<s.director.gauge
     <<",\"menaces\":"<<unsigned(s.director.menaces)<<",\"phase\":"<<unsigned(s.director.phase)
     <<",\"probe\":"<<(Config::Get().directorExposureProbe?"true":"false")<<",\"source\":\""<<s.director.source<<"\""
     <<",\"reportedFrames\":"<<s.director.reportedFrames<<",\"reportedIdle\":"<<s.director.reportedIdle<<",\"reportedAdded\":"<<s.director.reportedAdded
     <<",\"nativeFrames\":"<<s.director.nativeFrames<<",\"nativeAdded\":"<<s.director.nativeAdded
     <<",\"idleHost\":"<<s.director.idleHost<<",\"idleCopy\":"<<s.director.idleCopy<<",\"reportedActivations\":"<<s.director.reportedActivations<<",\"approxActivations\":"<<s.director.approxActivations
     <<",\"otherMenaces\":"<<s.director.otherMenaces<<",\"withdrawChanges\":"<<s.director.withdrawChanges;
    {const auto& m=s.director.menace;
     o<<",\"menace\":{\"valid\":"<<(m.valid?"true":"false")<<",\"frames\":"<<m.frames<<",\"value\":"<<m.value<<",\"pending\":"<<m.pending
      <<",\"level\":"<<m.level<<",\"phase\":"<<m.phase<<",\"menaces\":"<<unsigned(m.menaces)<<",\"sweeps\":"<<unsigned(m.sweeps)
      <<",\"perMenace\":"<<unsigned(m.perMenace)<<",\"maxReached\":"<<unsigned(m.maxReached)<<",\"suspended\":"<<unsigned(m.suspended)
      <<",\"sticky\":"<<unsigned(m.sticky)<<",\"hidden\":"<<unsigned(m.hidden)<<",\"withdraw\":"<<m.withdraw<<"}";}
    o<<",\"wire\":"<<DirectorExposureJson()<<"}";
    o<<"},\"observers\":[";
    bool first=true;for(const auto& r:s.observers)if(r.body){if(!first)o<<',';first=false;
        o<<"{\"body\":"<<r.body<<",\"id\":"<<r.id<<",\"generation\":"<<r.generation<<",\"species\":"<<r.species
         <<",\"row\":"<<r.row<<",\"job\":"<<r.job<<",\"localQueries\":"<<r.localQueries<<",\"remoteQueries\":"<<r.remoteQueries
         <<",\"remoteResults\":"<<r.remoteResults<<",\"revokedResults\":"<<r.revokedResults
         <<",\"selectedTargetId\":"<<r.selectedTargetId<<",\"selectionReadbacks\":"<<r.selectionReadbacks
         <<",\"remoteTargetReadbacks\":"<<r.remoteTargetReadbacks<<",\"localTargetReadbacks\":"<<r.localTargetReadbacks<<",\"path\":[";
        for(unsigned i=0;i<r.path.count;++i){if(i)o<<',';o<<r.path.ids[i];}o<<"]}";}
    o<<"]}";return o.str();
}
}
