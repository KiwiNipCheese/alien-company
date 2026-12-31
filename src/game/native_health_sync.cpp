#include "game/native_health_sync.h"
#include "game/character_spawn.h"
#include "game/checkpoint_control.h"
#include "game/full_player_damage.h"
#include "game/full_player_equipment.h"
#include "game/full_player_copy.h"
#include "game/npc_death_fall.h"
#include "game/npc_paired_native.h"
#include "core/hooks.h"
#include "game/full_player_heal.h"
#include "game/spectate_gate.h"
#include "game/grab_gate.h"
#include "core/log.h"
#include "net/session_timeouts.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>

namespace aimp { namespace {
uintptr_t image=0;bool installed=false,attempted=false;
SRWLOCK lock=SRWLOCK_INIT;
using Commit=void(__thiscall*)(void*,uint32_t,uintptr_t);
Commit original=nullptr;
thread_local uintptr_t applying=0;
thread_local bool executionFence=false;
thread_local uintptr_t presentedHit=0;
struct Slot {
    NativeHealthSyncRow row{};NpcPositionActor actor{};
    bool alien=false;AlienReplicaOwnerBinding alienBinding;
    // Species is pinned at admission: 1 for the Alien slot, else the generic
    // kind (npc_kind.h) of the admitted Character.
    uint32_t leaf=0,parent=0,link=0,profile=0,received=0,kind=0;
    uint64_t serial=0;
};
Slot slots[18]{};uint64_t serial=0;
struct PlayerSlot {
    NativePlayerHealthSnapshot row{};
    uintptr_t body=0,local=0;uint32_t id=0,localId=0,link=0,leaf=0,parent=0,desired=0,received=0;
    uint64_t serial=0;
};
PlayerSlot players[2]{};
SRWLOCK sourceLock=SRWLOCK_INIT;
struct AlienHealthSourcePin {
    NpcPositionActor actor;NativeAlienHealthSource result;
    uint32_t leaf=0,parent=0,link=0,profile=0;uint64_t serial=0;
} alienSource;
uint64_t sourceSerial=0;
struct TerminalDrain {
    bool begun=false;uint64_t peer=0,epoch=0;uint32_t generation=0,startedAt=0;
    uint8_t survivorMask=0;
    PlayerSlot local,remote;
};
TerminalDrain terminalDrain;
struct PlayerBootstrap {
    NativePlayerHealthBootstrapSnapshot state;
    uintptr_t body=0;uint32_t leaf=0,parent=0,link=0,profile=0;
};
PlayerBootstrap bootstrap;
NativePlayerHealthBootstrapFailure bootstrapLastFailure;
// Test-only lethal outcome (NativePlayerHealthDebugKill) or start HP
// (NativePlayerHealthDebugSet, desired > 0). Guarded by lock.
struct DebugKill {NativePlayerDebugKillSnapshot row{};uintptr_t body=0;};
DebugKill debugKill;
// Host: the one-time seed of the copy with the client's own HP. Guarded by lock.
struct Seed {NativePlayerHealthSeedSnapshot row{};uintptr_t body=0;uint32_t leaf=0,parent=0,link=0;};
Seed seed;
bool Read(uintptr_t at,uint32_t* out){
    if(!at||at>0xfffffffbULL)return false;
    __try{std::memcpy(out,reinterpret_cast<void*>(at),4);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t Word(uintptr_t at){uint32_t out=0;Read(at,&out);return out;}
bool SourceActorSame(const NpcPositionActor& a,const NpcPositionActor& b){return a.body==b.body&&a.id==b.id&&a.generation==b.generation&&
    a.entry==b.entry&&a.physical==b.physical&&npc_position::SamePath(a.path,b.path);}
bool SourceExact(const AlienHealthSourcePin& s){const auto& a=s.actor;
    return s.result.valid&&a.generation==CharacterSpawnGeneration()&&Word(a.entry)==a.body&&Word(a.body)==image+0xEF5D80&&
        Word(a.body+0x50)==a.id&&Word(a.body+0x54)==s.leaf&&Word(a.body+0x58)==s.parent&&Word(a.body+0x7C8)==s.link&&
        Word(a.body+0x64)==s.profile&&Word(s.profile+4)==1&&Word(a.body+0x344)==a.body;
}
bool BootstrapKey(uint64_t host,uint64_t hostNonce,uint64_t clientNonce,uint32_t sequence,uint32_t generation){
    const auto& s=bootstrap.state;return s.armed&&s.authority==host&&s.hostNonce==hostNonce&&
        s.clientNonce==clientNonce&&s.sequence==sequence&&s.generation==generation;
}
bool BootstrapIdentity(){
    const auto& s=bootstrap.state;const auto body=bootstrap.body;
    return s.bound&&s.generation==CharacterSpawnGeneration()&&npc_position_native::NativePlayer(image,Read)==body&&
        Word(body)==image+0xEF5D80&&Word(body+0x50)==s.id&&Word(body+0x54)==bootstrap.leaf&&
        Word(body+0x58)==bootstrap.parent&&Word(body+0x7C8)==bootstrap.link&&Word(body+0x64)==bootstrap.profile&&
        Word(body+0x344)==body;
}
void FailBootstrap(const char* why,uint32_t now){
    auto& s=bootstrap.state;if(s.failed)return;
    s.failed=true;s.active=false;s.reason=why;s.failedAt=now;
    NativePlayerHealthBootstrapFailure failure;failure.recorded=true;
    failure.authority=s.authority;failure.hostNonce=s.hostNonce;failure.clientNonce=s.clientNonce;
    failure.sequence=s.sequence;failure.generation=s.generation;failure.id=s.id;
    failure.startedAt=s.startedAt;failure.boundAt=s.boundAt;failure.readyAt=s.readyAt;failure.failedAt=s.failedAt;failure.reason=why;
    bootstrapLastFailure=failure;
}
// Own health lock (or the same thread's native execution fence). This only
// observes identity; it neither constructs a player nor writes game memory.
bool ObserveBootstrap(uintptr_t component,bool bind){
    auto& s=bootstrap.state;
    if(!s.armed||s.transferred||s.failed)return false;
    const auto generation=CharacterSpawnGeneration();const auto now=GetTickCount();
    if(generation>s.generation){FailBootstrap("bootstrap_generation_changed",now);return false;}
    if(!s.worldReady&&uint32_t(now-s.startedAt)>135000){FailBootstrap("bootstrap_world_ready_timeout",now);return false;}
    if(s.worldReady&&uint32_t(now-s.readyAt)>session_timeouts::kBootstrapHoldMs){FailBootstrap("bootstrap_local_health_timeout",now);return false;}
    if(generation!=s.generation)return false;
    if(!s.bound&&bind){const auto body=npc_position_native::NativePlayer(image,Read),packed=Word(body+0x33C);
        if(!body||body+0x320!=component||Word(body)!=image+0xEF5D80||Word(body+0x344)!=body||
           !(packed>>16)||!(packed&65535)||(packed&65535)>(packed>>16))return false;
        const auto id=Word(body+0x50),leaf=Word(body+0x54),parent=Word(body+0x58),link=Word(body+0x7C8),profile=Word(body+0x64);
        if(!id||!leaf||!parent||!link||!profile)return false;
        bootstrap.body=body;bootstrap.leaf=leaf;bootstrap.parent=parent;bootstrap.link=link;bootstrap.profile=profile;
        s.boundAt=now;s.id=id;s.bound=s.active=true;s.reason="bootstrap_local_damage_owned";
    }
    if(s.bound&&!BootstrapIdentity()){FailBootstrap("bootstrap_local_identity_changed",now);return false;}
    return s.active&&bootstrap.body+0x320==component;
}
struct NativeExecution {
    CRITICAL_SECTION* section=nullptr;
    NativeExecution(){
        if(!installed||!original||!image)return;
        const auto manager=Word(image+0x134EF40);if(!manager)return;
        auto* candidate=reinterpret_cast<CRITICAL_SECTION*>(image+0x134EF48);
        EnterCriticalSection(candidate);
        if(Word(image+0x134EF40)!=manager){LeaveCriticalSection(candidate);return;}
        section=candidate;
    }
    ~NativeExecution(){if(section)LeaveCriticalSection(section);}
};
bool Same(const Slot& s){
    const auto& a=s.actor;
    return s.row.active&&a.generation&&a.generation==CharacterSpawnGeneration()&&
        a.body&&a.id&&Word(a.entry)==a.body&&Word(a.body)==image+0xEF5D80&&
        Word(a.body+0x50)==a.id&&Word(a.body+0x54)==s.leaf&&Word(a.body+0x58)==s.parent&&
        Word(a.body+0x7C8)==s.link&&Word(a.body+0x64)==s.profile&&Word(s.profile+4)==s.kind&&
        (s.alien?s.kind==npc_kind::Alien:npc_kind::Generic(s.kind))&&
        (!s.alien||AlienReplicaOwnerIdentity(s.alienBinding))&&
        Word(a.body+0x344)==a.body;
}
bool Fresh(const Slot& s){
    if(!Same(s))return false;
    NpcPositionActor now;
    if(s.alien)return AlienReplicaOwnerCapture(now)&&now.body==s.actor.body&&now.id==s.actor.id&&
        now.entry==s.actor.entry&&now.physical==s.actor.physical&&now.generation==s.actor.generation&&
        npc_position_native::SamePath(now.path,s.actor.path)&&Same(s);
    return npc_position_native::CaptureGeneric(image,s.actor.entry,s.actor.generation,Read,now)&&
        now.body==s.actor.body&&now.id==s.actor.id&&now.physical==s.actor.physical&&
        npc_position_native::SamePath(now.path,s.actor.path)&&Same(s);
}
bool SamePlayer(const PlayerSlot& s){
    if(!s.row.active||s.row.generation!=CharacterSpawnGeneration())return false;
    FullPlayerNativeContext c;
    return FullPlayerCopyContext(c,false)&&c.base==image&&c.generation==s.row.generation&&
        c.local==s.local&&c.localId==s.localId&&(s.row.remote?c.body:c.local)==s.body&&
        (s.row.remote?c.id:c.localId)==s.id&&Word(s.body)==image+0xEF5D80&&
        Word(s.body+0x50)==s.id&&Word(s.body+0x54)==s.leaf&&Word(s.body+0x58)==s.parent&&
        Word(s.body+0x7C8)==s.link&&Word(s.body+0x344)==s.body;
}
bool PinPlayer(const FullPlayerNativeContext& c,bool remote,PlayerSlot& out){
    out={};out.row.active=true;out.row.remote=remote;out.row.generation=c.generation;
    out.body=remote?c.body:c.local;out.id=remote?c.id:c.localId;out.local=c.local;out.localId=c.localId;
    out.link=Word(out.body+0x7C8);out.leaf=Word(out.body+0x54);out.parent=Word(out.body+0x58);
    return out.link&&out.leaf&&out.parent&&SamePlayer(out);
}
bool DeathRetired(const FullPlayerRemoteSnapshot& current){
    return !current.active&&current.bound&&current.verified&&current.restartRequired&&!current.nativeDestroyDispatched&&
        std::strcmp(current.reason,"player_death_restart_required")==0;
}
bool TerminalValid(const TerminalDrain& lease,const FullPlayerRemoteSnapshot& current){
    return lease.begun&&uint32_t(GetTickCount()-lease.startedAt)<5000&&DeathRetired(current)&&
        current.peerId==lease.peer&&current.epoch==lease.epoch&&current.generation==lease.generation&&
        current.actorId==lease.remote.id&&SamePlayer(lease.local)&&SamePlayer(lease.remote);
}
// Inspect under health lock. The host's frozen final positive outcome needs
// the same protection as a client replica until the paired HP0 exchange ends.
// Dead bodies remain in their native death pipeline; no HP is ever restored.
bool TerminalSurvivor(uintptr_t component){
    if(!terminalDrain.begun||!terminalDrain.survivorMask)return false;
    const PlayerSlot* survivor=nullptr;
    if((terminalDrain.survivorMask&1)&&terminalDrain.local.body+0x320==component)survivor=&terminalDrain.local;
    else if((terminalDrain.survivorMask&2)&&terminalDrain.remote.body+0x320==component)survivor=&terminalDrain.remote;
    if(!survivor||!survivor->row.current||!TerminalValid(terminalDrain,FullPlayerRemoteGetSnapshot()))return false;
    uint32_t packed=0;
    return Read(survivor->body+0x33C,&packed)&&(packed&65535)&&
        (packed>>16)==survivor->row.maximum&&(packed&65535)<=(packed>>16);
}
bool PlayerAuthority(const PlayerSlot& s,bool ownsHealthLock=false,bool nativeWrite=false){
    const auto current=FullPlayerRemoteGetSnapshot();
    if(current.peerId!=s.row.authority||current.epoch!=s.row.epoch||current.generation!=s.row.generation)return false;
    if(current.active&&current.bound&&current.verified&&!current.restartRequired)return true;
    if(nativeWrite&&s.desired)return false; // A retired lifetime can only commit HP0.
    TerminalDrain lease;
    if(!ownsHealthLock)AcquireSRWLockShared(&lock);
    lease=terminalDrain;
    if(!ownsHealthLock)ReleaseSRWLockShared(&lock);
    return TerminalValid(lease,current);
}
bool DeathAccepted(uintptr_t body){
    const auto request=Word(body+0x2FF4);
    return request&&Word(request)==image+0xEB19DC&&Word(request+0x10)==10&&
        Word(request+0x14)==body+0x2CD0&&Word(request+12)!=4;
}
bool DeathProven(uintptr_t body,uint32_t priorApplied,bool priorDeath){
    // A request can retire after its verified native admission. Keep that
    // proof only in the exact same body/authority row; HP0 alone is not proof.
    return DeathAccepted(body)||(priorApplied&&priorDeath);
}
void PlayerPhase(uintptr_t actor){
    PlayerSlot work;int index=-1;
    AcquireSRWLockShared(&lock);
    for(unsigned i=0;i<2;++i)if(players[i].row.active&&players[i].row.pending&&players[i].body==actor){work=players[i];index=int(i);break;}
    ReleaseSRWLockShared(&lock);if(index<0)return;
    const char* failure=nullptr;const char* waitReason="waiting_native_death_request";bool called=false,death=false,waiting=false;
    uint32_t current=work.row.current,maximum=work.row.maximum;
    if(!PlayerAuthority(work))failure="player_health_authority_revoked";
    else if(!SamePlayer(work))failure="player_health_identity_changed";
    else{
        uint32_t packed=0;const bool readable=Read(actor+0x33C,&packed);
        if(readable){current=packed&65535;maximum=packed>>16;}
        // Latest-wins absolute HP: a late apply is still correct, so the lease
        // covers a local stall of our own native phases (session_timeouts.h).
        const bool expired=uint32_t(GetTickCount()-work.received)>session_timeouts::kNativeApplicationMs;
        // An engine stall does not invalidate a matching native outcome. Read
        // the exact actor even after the mutation lease expires; never execute
        // an old differing value, or acknowledge HP0 without native death proof.
        if(!readable)failure="native_health_readback_unavailable";
        else if(!maximum||current>maximum||work.desired>maximum)failure="player_health_maximum_mismatch";
        else if(!current&&work.desired)failure="native_resurrection_unsupported";
        else if(!current&&!work.desired){
            death=DeathProven(actor,work.row.appliedRevision,work.row.deathRequested);
            if(!death&&expired)failure="native_death_unproven";else waiting=!death;
        }
        else if(current!=work.desired&&expired)failure="player_health_phase_timeout";
        else if(current!=work.desired&&!PlayerAuthority(work,false,true))failure="terminal_health_positive_write_refused";
        // The host's Alien killed this player inside its grab (the kill is the
        // grab's own entry/update). Commit the lethal HP once the replica's
        // grab of this player has begun; the paired lane bounds the wait.
        else if(current!=work.desired&&!work.desired&&!work.row.remote&&NpcPairedNativeVictimBeginPending(actor)){
            waiting=true;waitReason="waiting_paired_grab_before_death";}
        else if(current!=work.desired){
            AcquireSRWLockExclusive(&lock);const auto& queued=players[index];
            if(queued.serial!=work.serial||queued.row.revision!=work.row.revision||!queued.row.active||queued.row.failed||
               queued.row.authority!=work.row.authority||queued.row.epoch!=work.row.epoch||!SamePlayer(work)||!PlayerAuthority(work,true,true)){
                ReleaseSRWLockExclusive(&lock);return;
            }
            executionFence=true;applying=actor+0x320;
            original(reinterpret_cast<void*>(applying),work.desired,0);
            applying=0;executionFence=false;called=true;ReleaseSRWLockExclusive(&lock);
            if(!SamePlayer(work))failure="player_health_identity_changed_after_commit";
            else {uint32_t after=0;if(!Read(actor+0x33C,&after))failure="native_health_readback_unavailable";
                else if((current=after&65535)!=work.desired)failure="native_health_readback_mismatch";
                else if(!current){death=DeathAccepted(actor);if(!death)failure="native_death_request_refused";}}
        }
    }
    AcquireSRWLockExclusive(&lock);auto& slot=players[index];
    if(slot.serial==work.serial&&slot.row.revision==work.row.revision){
        slot.row.current=current;slot.row.maximum=maximum;slot.row.pending=waiting;slot.row.failed=failure!=nullptr;
        slot.row.reason=failure?failure:waiting?waitReason:"native_player_health_readback_applied";
        if(!failure&&!waiting){slot.row.appliedRevision=work.row.revision;slot.row.deathRequested|=death;}
    }
    ReleaseSRWLockExclusive(&lock);
    if(called||failure)AIMP_INFO("native player health sync: remote=%d actor=%08X id=%u generation=%u revision=%u desired=%u readback=%u max=%u deathRequested=%d result=%s thread=%lu phase=288756",
        work.row.remote,actor,work.id,work.row.generation,work.row.revision,work.desired,current,maximum,death,failure?failure:"applied",GetCurrentThreadId());
}
// Test-only lethal outcome, in the exact body's native actor phase under the
// caller's CATHODE section: the same commit/readback as a host HP0 outcome.
void DebugKillPhase(uintptr_t actor){
    DebugKill work;
    AcquireSRWLockShared(&lock);work=debugKill;ReleaseSRWLockShared(&lock);
    if(!work.row.queued||work.body!=actor)return;
    const char* result=nullptr;auto desired=work.row.desired;
    // The test blow takes the same way out as a real one ([net] spectate).
    uint32_t keep=0;const auto packed=Word(actor+0x33C);
    const bool down=!desired&&(packed&65535)&&Word(actor)==image+0xEF5D80&&spectate_gate::Lethal(actor,packed&65535,packed>>16,keep);
    if(down)desired=keep;
    if(work.row.generation!=CharacterSpawnGeneration()||Word(actor)!=image+0xEF5D80||Word(actor+0x50)!=work.row.id||Word(actor+0x344)!=actor)
        result="kill_target_changed";
    else if(uint32_t(GetTickCount()-work.row.queuedAt)>session_timeouts::kNativeApplicationMs)result="kill_native_phase_timeout";
    else if(!(Word(actor+0x33C)&65535))result="already_dead";
    else if(desired>(Word(actor+0x33C)>>16))result="set_above_maximum";
    else{
        AcquireSRWLockExclusive(&lock);
        if(!debugKill.row.queued||debugKill.body!=actor){ReleaseSRWLockExclusive(&lock);return;}
        executionFence=true;applying=actor+0x320;
        original(reinterpret_cast<void*>(applying),desired,0);
        applying=0;executionFence=false;
        ReleaseSRWLockExclusive(&lock);
        const auto after=Word(actor+0x33C)&65535;
        result=down?(after==desired?"down_instead_of_death":"set_readback_mismatch"):desired?(after==desired?"set_native_commit":"set_readback_mismatch"):
            after?"native_commit_kept_health":DeathAccepted(actor)?"killed_native_death_requested":"killed_without_death_request";
    }
    AcquireSRWLockExclusive(&lock);
    if(debugKill.row.queued&&debugKill.body==actor){debugKill.row.queued=false;debugKill.row.state=result;debugKill.row.doneAt=GetTickCount();}
    ReleaseSRWLockExclusive(&lock);
    AIMP_WARN("native player health: TEST %s remote=%d actor=%08X id=%u generation=%u desired=%u result=%s thread=%lu phase=288756",
        desired?"SET":"KILL",work.row.remote,actor,work.row.id,work.row.generation,desired,result,GetCurrentThreadId());
}
// Host: the client's own HP replaces the copy's construction default, once,
// in the copy's own native actor phase (NativePlayerHealthSeedCopy).
void SeedPhase(uintptr_t actor){
    Seed work;
    AcquireSRWLockShared(&lock);work=seed;ReleaseSRWLockShared(&lock);
    if(!work.row.queued||work.body!=actor)return;
    FullPlayerNativeContext c;
    const bool same=work.row.generation==CharacterSpawnGeneration()&&FullPlayerCopyContext(c,false)&&c.base==image&&
        c.body==actor&&c.id==work.row.id&&Word(actor)==image+0xEF5D80&&Word(actor+0x50)==work.row.id&&
        Word(actor+0x54)==work.leaf&&Word(actor+0x58)==work.parent&&Word(actor+0x7C8)==work.link&&Word(actor+0x344)==actor;
    const auto packed=same?Word(actor+0x33C):0u;const auto desired=work.row.desired;
    uint32_t before=packed&65535,after=before;const char* result=nullptr;bool applied=false;
    if(!same)result="seed_copy_identity_changed";
    else if(uint32_t(GetTickCount()-work.row.queuedAt)>session_timeouts::kNativeApplicationMs)result="seed_native_phase_timeout";
    else if(!before)result="seed_copy_dead";
    else if(!desired||desired>(packed>>16))result="seed_above_copy_maximum";
    else if(before==desired){result="seed_copy_already_equal";applied=true;}
    else{
        AcquireSRWLockExclusive(&lock);
        if(!seed.row.queued||seed.body!=actor){ReleaseSRWLockExclusive(&lock);return;}
        executionFence=true;applying=actor+0x320;
        original(reinterpret_cast<void*>(applying),desired,0);
        applying=0;executionFence=false;
        ReleaseSRWLockExclusive(&lock);
        after=Word(actor+0x33C)&65535;applied=after==desired;
        result=applied?"seeded_native_commit":"seed_readback_mismatch";
    }
    AcquireSRWLockExclusive(&lock);
    if(seed.row.queued&&seed.body==actor){auto& row=seed.row;row.queued=false;row.applied=applied;row.failed=!applied;
        row.before=before;row.after=after;row.state=result;row.doneAt=GetTickCount();}
    ReleaseSRWLockExclusive(&lock);
    AIMP_INFO("native player health: client HP seed on the host copy actor=%08X id=%u generation=%u desired=%u before=%u after=%u result=%s thread=%lu phase=288756",
        actor,work.row.id,work.row.generation,desired,before,after,result,GetCurrentThreadId());
}
void __fastcall Health(void* self,void*,uint32_t health,uintptr_t cause){
    const auto component=reinterpret_cast<uintptr_t>(self);
    if(applying!=component&&!FullPlayerHealCommitAllowed(component,health,reinterpret_cast<uintptr_t>(_ReturnAddress()))&&NativeHealthSyncSuppress(component))return;
    // A player's last hit point while its partner is up: it goes down instead ([net] spectate, host; game/spectate.h).
    if(!health&&applying!=component){const auto packed=Word(component+0x1C);uint32_t keep=0;
        // The friend's copy, killed by a grab its own game has not shown yet: that outcome waits ([net] grab_counts_when_shown, net/grab_shown.h).
        if((packed&65535)&&grab_gate::Keeps(Word(component+0x24),cause))health=packed&65535;
        else if(spectate_gate::Lethal(Word(component+0x24),packed&65535,packed>>16,keep))health=keep;}
    // The ordinary host callback can finish either participant between channel
    // samples. Retain only a native HP0 readback from this exact component; the
    // paired source journal determines whether it owns a matching encounter.
    const auto deathBody=!health?Word(component+0x24):0;
    const auto deathGeneration=deathBody?CharacterSpawnGeneration():0;
    const auto deathId=deathBody?Word(deathBody+0x50):0,deathLeaf=deathBody?Word(deathBody+0x54):0;
    const auto deathParent=deathBody?Word(deathBody+0x58):0,deathLink=deathBody?Word(deathBody+0x7C8):0;
    const bool deathPinned=deathBody&&component==deathBody+0x320&&deathId&&deathLeaf&&deathParent&&deathLink&&Word(deathBody)==image+0xEF5D80;
    AlienHealthSourcePin before;
    AcquireSRWLockShared(&sourceLock);
    if(alienSource.result.valid&&alienSource.actor.body+0x320==component)before=alienSource;
    ReleaseSRWLockShared(&sourceLock);
    const bool observed=before.result.valid&&!before.result.failed&&SourceExact(before);
    original(self,health,cause);
    if(observed){
        const bool exact=SourceExact(before);const auto packed=exact?Word(before.actor.body+0x33C):0;
        AcquireSRWLockExclusive(&sourceLock);
        if(alienSource.serial==before.serial){
            if(!exact||!(packed>>16)||(packed&65535)>(packed>>16)||before.result.revision==UINT64_MAX)alienSource.result.failed=true;
            else alienSource.result={true,false,packed&65535,packed>>16,GetTickCount(),before.result.revision+1};
        }
        ReleaseSRWLockExclusive(&sourceLock);
    }
    uint32_t deathPacked=0;
    if(deathPinned&&deathGeneration==CharacterSpawnGeneration()&&Word(deathBody)==image+0xEF5D80&&
       Word(deathBody+0x50)==deathId&&Word(deathBody+0x54)==deathLeaf&&Word(deathBody+0x58)==deathParent&&
       Word(deathBody+0x7C8)==deathLink&&Word(component+0x24)==deathBody&&Read(component+0x1C,&deathPacked)&&
       (deathPacked>>16)&&!(deathPacked&65535))NpcPairedNativeSourceDeath(deathBody,deathId,deathGeneration);
}
}
bool NativeAlienHealthSourceObserve(const NpcPositionActor& actor){
    if(!installed||actor.generation!=CharacterSpawnGeneration())return false;
    NativeExecution execution;if(!execution.section)return false;
    NpcPositionActor fresh;if(!AlienReplicaOwnerCapture(fresh)||!SourceActorSame(actor,fresh))return false;
    AlienHealthSourcePin next;next.actor=fresh;next.result={true,false,fresh.health,fresh.maxHealth,GetTickCount()};
    next.leaf=Word(fresh.body+0x54);next.parent=Word(fresh.body+0x58);next.link=Word(fresh.body+0x7C8);next.profile=Word(fresh.body+0x64);
    if(!next.leaf||!next.parent||!next.link||!next.profile||!SourceExact(next))return false;
    AcquireSRWLockExclusive(&sourceLock);
    const bool same=alienSource.result.valid&&SourceActorSame(alienSource.actor,fresh);
    if(!same){next.serial=++sourceSerial;alienSource=next;}
    const bool valid=!alienSource.result.failed;
    ReleaseSRWLockExclusive(&sourceLock);return valid;
}
NativeAlienHealthSource NativeAlienHealthSourceRead(const NpcPositionActor& actor){
    NativeAlienHealthSource out;
    AcquireSRWLockShared(&sourceLock);
    if(actor.generation==CharacterSpawnGeneration()&&SourceActorSame(alienSource.actor,actor))out=alienSource.result;
    ReleaseSRWLockShared(&sourceLock);return out;
}
void NativeHealthPresentHit(uintptr_t body){presentedHit=body;}
bool NativeHealthSyncSuppress(uintptr_t component){
    if(!installed||applying==component)return false;
    if(presentedHit&&component==presentedHit+0x320)return true;
    // Primed Alien ownership also excludes local outcomes in the small interval
    // between native construction and first authoritative health baseline.
    if(component>=0x320&&AlienReplicaOwnerOwns(component-0x320))return true;
    // Native health callbacks can visit a second admitted component while this
    // thread owns the execution fence. Inspect under that existing exclusive
    // ownership instead of recursively taking a nonrecursive SRW lock.
    if(executionFence){if(TerminalSurvivor(component))return true;
        if(ObserveBootstrap(component,true)){++bootstrap.state.excluded;return true;}
        for(auto& s:slots)if(s.row.active&&!s.row.failed&&s.actor.body+0x320==component&&Same(s)){++s.row.excluded;return true;}
        for(const auto& s:players)if(s.row.active&&!s.row.failed&&s.body+0x320==component&&SamePlayer(s))return true;return false;}
    AcquireSRWLockExclusive(&lock);const bool terminal=TerminalSurvivor(component),provisional=ObserveBootstrap(component,true);
    if(provisional)++bootstrap.state.excluded;ReleaseSRWLockExclusive(&lock);if(terminal||provisional)return true;
    Slot candidate;int index=-1;
    AcquireSRWLockShared(&lock);
    for(unsigned i=0;i<18;++i)if(slots[i].row.active&&!slots[i].row.failed&&slots[i].actor.body+0x320==component){candidate=slots[i];index=int(i);break;}
    if(index<0){
        PlayerSlot player;int playerIndex=-1;
        for(unsigned i=0;i<2;++i)if(players[i].row.active&&!players[i].row.failed&&players[i].body+0x320==component){player=players[i];playerIndex=int(i);break;}
        ReleaseSRWLockShared(&lock);if(playerIndex<0||!SamePlayer(player))return false;
        AcquireSRWLockShared(&lock);const auto& current=players[playerIndex];
        const bool valid=current.serial==player.serial&&current.row.active&&!current.row.failed;
        ReleaseSRWLockShared(&lock);return valid;
    }
    ReleaseSRWLockShared(&lock);if(!Same(candidate))return false;
    AcquireSRWLockExclusive(&lock);
    const bool current=slots[index].serial==candidate.serial&&slots[index].row.active&&!slots[index].row.failed;
    if(current)++slots[index].row.excluded;
    ReleaseSRWLockExclusive(&lock);return current;
}
bool NativeHealthSyncPermitsDeath(uintptr_t body,uintptr_t request){
    if(installed&&request>=12&&NpcDeathFallPermits(body,request))return true;     // the death action's own request, the only one it makes
    return installed&&body&&applying==body+0x320&&request>=12&&
        Word(body+0x2FF4)==request&&Word(request)==image+0xEB19DC&&
        Word(request+0x10)==10&&Word(request+0x14)==body+0x2CD0&&
        Word(body+0x2CD0)==body&&!(Word(body+0x33C)&65535)&&
        Word(request-12)==image+0xEC23C0&&Word(request-8)>0;
}
bool NativeHealthSyncInstall(uintptr_t base){
    if(installed)return image==base;if(attempted||!base)return false;
    const uint8_t prefix[]={0x56,0x8B,0xF1,0x0F,0xB7,0x46,0x1C};
    __try{if(std::memcmp(reinterpret_cast<void*>(base+0x3B4AD0),prefix,sizeof(prefix)))return false;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    // The damage gate must exist as well: gating only the final commit leaves
    // locally predicted reactions and damage publications active on replicas.
    if(!FullPlayerDamageInstall(base))return false;
    attempted=true;image=base;
    installed=HookFunction(reinterpret_cast<void*>(base+0x3B4AD0),reinterpret_cast<void*>(&Health),reinterpret_cast<void**>(&original));
    AIMP_INFO("native health sync: installed=%d commitRva=3B4AD0 preferred=007B4AD0 live=%08X damageRva=3CAAC0; exact admitted authored NPC outcomes",installed,base+0x3B4AD0);
    return installed;
}
namespace {
bool SubmitNpcHealth(const NpcPositionActor& a,uint64_t authority,const npc_position::Epoch& epoch,uint32_t revision,uint32_t health,
                     const AlienReplicaOwnerBinding* alien){
    if(!installed||!authority||!epoch.Valid()||a.generation!=epoch.clientGeneration||health>65535||!a.path.count||!a.body||!a.id)return false;
    Slot candidate;candidate.actor=a;candidate.row.active=true;candidate.alien=alien!=nullptr;
    if(alien){if(!AlienReplicaOwnerMatches(*alien))return false;candidate.alienBinding=*alien;}
    candidate.leaf=Word(a.body+0x54);candidate.parent=Word(a.body+0x58);
    candidate.link=Word(a.body+0x7C8);candidate.profile=Word(a.body+0x64);
    candidate.kind=alien?uint32_t(npc_kind::Alien):Word(candidate.profile+4);
    const auto packed=Word(a.body+0x33C),maximum=packed>>16;
    if(!candidate.leaf||!candidate.parent||(alien&&!candidate.link)||!candidate.profile||!maximum||health>maximum||!Fresh(candidate))return false;
    AcquireSRWLockExclusive(&lock);
    Slot* target=nullptr;Slot* vacant=nullptr;
    for(auto& s:slots){if(!s.row.active){if(!vacant)vacant=&s;continue;}
        if(npc_position_native::SamePath(s.row.path,a.path)){target=&s;break;}}
    if(target){
        const auto& r=target->row;
        if(target->alien!=candidate.alien||(alien&&target->alienBinding.incarnation!=alien->incarnation)||
           r.authority!=authority||r.epoch!=epoch||target->actor.body!=a.body||r.id!=a.id||r.generation!=a.generation||
           target->leaf!=candidate.leaf||target->parent!=candidate.parent||target->link!=candidate.link||target->profile!=candidate.profile||
           target->kind!=candidate.kind){
            ReleaseSRWLockExclusive(&lock);return false;
        }
        if(revision==r.revision){const bool equal=health==r.desired;ReleaseSRWLockExclusive(&lock);return equal;}
        if(static_cast<int32_t>(revision-r.revision)<=0||r.failed){ReleaseSRWLockExclusive(&lock);return false;}
    }else{
        if(!vacant){ReleaseSRWLockExclusive(&lock);return false;}
        target=vacant;*target=candidate;target->serial=++serial;
        target->row.path=a.path;target->row.authority=authority;target->row.epoch=epoch;
        target->row.generation=a.generation;target->row.id=a.id;
    }
    // Movement sequence numbers also identify the absolute health snapshot.
    // Coalesce unchanged pending outcomes without renewing their mutation/death
    // deadline or replacing a phase readback with a Present-thread observation.
    // Each new revision still needs an exact native-phase readback before ACK.
    const bool unchangedPending=target->row.pending&&target->row.desired==health;
    if(!unchangedPending)target->received=GetTickCount();
    target->row.revision=revision;target->row.desired=health;
    if(!target->row.maximum){target->row.current=packed&65535;target->row.maximum=maximum;}
    target->row.pending=true;
    if(!unchangedPending)target->row.reason="queued_native_health_commit";
    ReleaseSRWLockExclusive(&lock);return true;
}
}
bool NativeHealthDownInsteadOfDeath(uintptr_t actor){
    const auto packed=Word(actor+0x33C);uint32_t keep=0;
    if(!image||!original||Word(actor)!=image+0xEF5D80||Word(actor+0x344)!=actor||!(packed&65535)||
       !spectate_gate::Lethal(actor,packed&65535,packed>>16,keep))return false;
    AcquireSRWLockExclusive(&lock);executionFence=true;applying=actor+0x320;
    original(reinterpret_cast<void*>(applying),keep,0);
    applying=0;executionFence=false;ReleaseSRWLockExclusive(&lock);
    const auto after=Word(actor+0x33C)&65535;
    AIMP_INFO("native player health: scripted death of actor=%08X id=%u is a down: HP %u -> %u",unsigned(actor),Word(actor+0x50),packed&65535,after);
    return after!=0;
}
void NativeHealthScriptedDeath(uintptr_t actor){
    if(!image||!original||Word(actor)!=image+0xEF5D80||Word(actor+0x344)!=actor||!(Word(actor+0x33C)&65535))return;
    reinterpret_cast<Commit>(image+0x3B4AD0)(reinterpret_cast<void*>(actor+0x320),0,0);
    AIMP_INFO("native player health: scripted death of actor=%08X id=%u committed: HP %u",unsigned(actor),Word(actor+0x50),Word(actor+0x33C)&65535);
}
bool NativeHealthSyncSubmit(const NpcPositionActor& a,uint64_t authority,const npc_position::Epoch& epoch,uint32_t revision,uint32_t health){
    return SubmitNpcHealth(a,authority,epoch,revision,health,nullptr);
}
bool NativeAlienHealthSyncSubmit(const AlienReplicaOwnerBinding& binding,uint32_t revision,uint32_t health){
    return SubmitNpcHealth(binding.actor,binding.authority,binding.epoch,revision,health,&binding);
}
void NativeHealthSyncActorPhase(uintptr_t actor){
    if(!installed||!actor)return;
    // The original commit can publish CATHODE callbacks; paired dispatch in
    // that same section can enter our damage/health suppression hook. Always
    // acquire CATHODE before the health execution lock, including player work.
    // A missing/retired entity manager cannot authorize a native health write.
    NativeExecution execution;if(!execution.section)return;
    AcquireSRWLockExclusive(&lock);ObserveBootstrap(actor+0x320,true);ReleaseSRWLockExclusive(&lock);
    PlayerPhase(actor);
    DebugKillPhase(actor);
    SeedPhase(actor);
    Slot work;int index=-1;
    AcquireSRWLockShared(&lock);
    for(unsigned i=0;i<18;++i)if(slots[i].row.active&&slots[i].row.pending&&slots[i].actor.body==actor){work=slots[i];index=int(i);break;}
    ReleaseSRWLockShared(&lock);if(index<0)return;
    const char* failure=nullptr;uint32_t current=work.row.current,maximum=work.row.maximum;
    bool called=false,death=false,waiting=false;
    if(!Fresh(work))failure="native_identity_changed";
    else{
        uint32_t packed=0;const bool readable=Read(actor+0x33C,&packed);
        if(readable){current=packed&65535;maximum=packed>>16;}
        const bool expired=uint32_t(GetTickCount()-work.received)>session_timeouts::kNativeApplicationMs;
        if(!readable)failure="native_health_readback_unavailable";
        else if(!maximum||current>maximum||work.row.desired>maximum)failure="native_maximum_mismatch";
        else if(!current&&work.row.desired)failure="native_resurrection_unsupported";
        else if(!current&&!work.row.desired){
            death=DeathProven(actor,work.row.appliedRevision,work.row.deathRequested);
            if(!death&&expired)failure="native_death_unproven";else waiting=!death;
        }
        // This is a dispatch deadline, not an expiration of already matching
        // state. Equality above still requires this exact native phase/readback.
        else if(current!=work.row.desired&&expired)failure="native_phase_timeout";
        else if(current!=work.row.desired){
            // Verified RET8 native commit changes HP, sends the actor health
            // callback and schedules the ordinary type10 death request at0.
            // Cause0 is explicit unattributed authority; peer/native pointers
            // are never synthesized, and kill attribution is not claimed.
            AcquireSRWLockExclusive(&lock);
            const auto& queued=slots[index];
            if(queued.serial!=work.serial||queued.row.revision!=work.row.revision||
               !queued.row.active||queued.row.failed||queued.row.epoch!=work.row.epoch||!Same(work)){
                ReleaseSRWLockExclusive(&lock);return;
            }
            // Reset/remove serialize with the native execution, so revocation
            // cannot return while a copied old-authority outcome is applying.
            executionFence=true;applying=actor+0x320;
            original(reinterpret_cast<void*>(applying),work.row.desired,0);
            applying=0;executionFence=false;called=true;
            ReleaseSRWLockExclusive(&lock);
            if(!Same(work))failure="native_identity_changed_after_commit";
            else {uint32_t after=0;if(!Read(actor+0x33C,&after))failure="native_health_readback_unavailable";
                else if((current=after&65535)!=work.row.desired)failure="native_health_readback_mismatch";
                else if(!current){death=DeathAccepted(actor);if(!death)failure="native_death_request_refused";
                    else if(!work.alien)NpcDeathFallCommitted(actor,work.actor.id,work.actor.generation,work.kind);}}
        }
    }
    AcquireSRWLockExclusive(&lock);auto& slot=slots[index];
    if(slot.serial==work.serial&&slot.row.revision==work.row.revision){
        slot.row.current=current;slot.row.maximum=maximum;slot.row.pending=waiting;
        slot.row.failed=failure!=nullptr;slot.row.reason=failure?failure:waiting?"waiting_native_death_request":"native_health_readback_applied";
        if(!failure&&!waiting){slot.row.appliedRevision=work.row.revision;slot.row.applications+=called;slot.row.deathRequested|=death;}
    }
    ReleaseSRWLockExclusive(&lock);
    if(called||failure)AIMP_INFO("native health sync: actor=%08X id=%u generation=%u revision=%u desired=%u readback=%u max=%u result=%s thread=%lu phase=288756 commit=%08X",
        actor,work.actor.id,work.actor.generation,work.row.revision,work.row.desired,current,maximum,failure?failure:"applied",GetCurrentThreadId(),image+0x3B4AD0);
}
void NativeHealthSyncReset(){AcquireSRWLockExclusive(&lock);for(auto& s:slots)s={};++serial;ReleaseSRWLockExclusive(&lock);
    AcquireSRWLockExclusive(&sourceLock);alienSource={};ReleaseSRWLockExclusive(&sourceLock);}
void NativeHealthSyncResetAndroid(){AcquireSRWLockExclusive(&lock);for(auto& s:slots)if(!s.alien)s={};++serial;ReleaseSRWLockExclusive(&lock);}
void NativeHealthSyncRemove(const entity_path::Path& path){AcquireSRWLockExclusive(&lock);for(auto& s:slots)if(s.row.active&&npc_position_native::SamePath(s.row.path,path))s={};++serial;ReleaseSRWLockExclusive(&lock);
    AcquireSRWLockExclusive(&sourceLock);if(npc_position::SamePath(alienSource.actor.path,path))alienSource={};ReleaseSRWLockExclusive(&sourceLock);}
NativeHealthSyncSnapshot NativeHealthSyncRead(){NativeHealthSyncSnapshot out;out.available=installed;AcquireSRWLockShared(&lock);for(unsigned i=0;i<18;++i)out.rows[i]=slots[i].row;ReleaseSRWLockShared(&lock);return out;}
bool NativePlayerHealthBootstrapBegin(uint64_t host,uint64_t hostNonce,uint64_t clientNonce,uint32_t sequence,uint32_t expectedGeneration,bool runningWorld){
    if(!host||!hostNonce||!clientNonce||!sequence||!expectedGeneration)return false;
    if(!installed&&!NativeHealthSyncInstall(reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr))))return false;
    NativeExecution execution;if(!execution.section)return false;
    AcquireSRWLockExclusive(&lock);
    if(bootstrap.state.armed){
        ObserveBootstrap(0,false);
        const bool same=BootstrapKey(host,hostNonce,clientNonce,sequence,expectedGeneration)&&!bootstrap.state.failed;
        ReleaseSRWLockExclusive(&lock);return same;
    }
    const auto current=CharacterSpawnGeneration();
    if(current==UINT32_MAX||expectedGeneration!=(runningWorld?current:current+1)){ReleaseSRWLockExclusive(&lock);return false;}
    bootstrap={};auto& s=bootstrap.state;
    s.armed=true;s.authority=host;s.hostNonce=hostNonce;s.clientNonce=clientNonce;
    s.sequence=sequence;s.generation=expectedGeneration;s.reason="bootstrap_waiting_for_loaded_local_player";
    s.startedAt=GetTickCount();
    ReleaseSRWLockExclusive(&lock);return true;
}
bool NativePlayerHealthBootstrapWorldReady(uint64_t host,uint64_t hostNonce,uint64_t clientNonce,uint32_t sequence,uint32_t generation){
    if(executionFence)return false;
    NativeExecution execution;if(!execution.section||generation!=CharacterSpawnGeneration())return false;
    AcquireSRWLockExclusive(&lock);ObserveBootstrap(0,false);
    const bool current=BootstrapKey(host,hostNonce,clientNonce,sequence,generation)&&!bootstrap.state.failed;
    const bool observed=current&&bootstrap.state.worldReady;ReleaseSRWLockExclusive(&lock);
    if(!current||observed)return observed;
    // Checkpoint readiness resolves native actors and has its own locks. Never
    // call it while holding the nonrecursive health lock or a native callback.
    if(!CheckpointWorldReady(generation))return false;
    AcquireSRWLockExclusive(&lock);ObserveBootstrap(0,false);
    auto& s=bootstrap.state;
    const bool valid=BootstrapKey(host,hostNonce,clientNonce,sequence,generation)&&!s.failed&&
        generation==CharacterSpawnGeneration();
    if(valid&&!s.worldReady){s.worldReady=true;s.readyAt=GetTickCount();
        s.reason=s.bound?"bootstrap_local_damage_owned":"bootstrap_world_ready_waiting_for_local_player";}
    ReleaseSRWLockExclusive(&lock);return valid;
}
bool NativePlayerHealthBootstrapTransfer(uint64_t host,uint64_t hostNonce,uint64_t clientNonce,uint32_t sequence,uint64_t peerEpoch,uint32_t generation){
    if(!peerEpoch)return false;
    NativeExecution execution;if(!execution.section)return false;
    AcquireSRWLockExclusive(&lock);
    ObserveBootstrap(0,false);const auto& player=players[0];
    const bool valid=BootstrapKey(host,hostNonce,clientNonce,sequence,generation)&&bootstrap.state.worldReady&&bootstrap.state.bound&&!bootstrap.state.failed&&
        BootstrapIdentity()&&player.row.active&&!player.row.failed&&player.row.appliedRevision&&
        player.row.authority==host&&player.row.epoch==peerEpoch&&player.row.generation==generation&&
        player.body==bootstrap.body&&player.id==bootstrap.state.id&&player.leaf==bootstrap.leaf&&player.parent==bootstrap.parent&&
        player.link==bootstrap.link&&SamePlayer(player)&&PlayerAuthority(player,true);
    if(valid){bootstrap.state.active=false;bootstrap.state.transferred=true;bootstrap.state.reason="bootstrap_transferred_to_host_health";}
    ReleaseSRWLockExclusive(&lock);return valid;
}
NativePlayerHealthBootstrapSnapshot NativePlayerHealthBootstrapRead(){
    AcquireSRWLockExclusive(&lock);ObserveBootstrap(0,false);auto out=bootstrap.state;out.lastFailure=bootstrapLastFailure;ReleaseSRWLockExclusive(&lock);return out;
}
void NativePlayerHealthBootstrapClear(){AcquireSRWLockExclusive(&lock);bootstrap={};++serial;ReleaseSRWLockExclusive(&lock);}
bool NativePlayerHealthCapture(bool remote,uint32_t& health,uint32_t& maximum){
    health=maximum=0;const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const auto generation=CharacterSpawnGeneration();FullPlayerNativeContext c;
    const uintptr_t body=remote?(FullPlayerCopyContext(c,false)?c.body:0):npc_position_native::NativePlayer(base,Read);
    if(!body||!generation||Word(body)!=base+0xEF5D80||Word(body+0x344)!=body)return false;
    const auto id=Word(body+0x50),link=Word(body+0x7C8),packed=Word(body+0x33C);
    if(!id||!link||!(packed>>16)||generation!=CharacterSpawnGeneration()||Word(body+0x50)!=id||Word(body+0x7C8)!=link)return false;
    if(remote){FullPlayerNativeContext after;if(!FullPlayerCopyContext(after,false)||after.body!=body||after.id!=id||after.generation!=generation)return false;}
    else if(npc_position_native::NativePlayer(base,Read)!=body)return false;
    health=packed&65535;maximum=packed>>16;return health<=maximum;
}
bool NativePlayerHealthBeginTerminalDrain(uint64_t peer,uint64_t epoch,uint32_t generation){
    if(!installed||!peer||!epoch||generation!=CharacterSpawnGeneration())return false;
    // Freeze the surviving components before the channel captures final HP.
    // Preserve CATHODE -> health lock order with native commit/death callbacks.
    NativeExecution execution;if(!execution.section)return false;
    const auto current=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext c;
    if(!DeathRetired(current)||current.peerId!=peer||current.epoch!=epoch||current.generation!=generation||
       !FullPlayerCopyContext(c,false)||c.generation!=generation||current.actorId!=c.id)return false;
    AcquireSRWLockExclusive(&lock);
    if(!terminalDrain.begun){
        TerminalDrain candidate;candidate.begun=true;candidate.peer=peer;candidate.epoch=epoch;
        candidate.generation=generation;candidate.startedAt=GetTickCount();
        if(!PinPlayer(c,false,candidate.local)||!PinPlayer(c,true,candidate.remote)){
            ReleaseSRWLockExclusive(&lock);return false;}
        PlayerSlot* actors[]={&candidate.local,&candidate.remote};
        for(unsigned lane=0;lane<2;++lane){uint32_t packed=0;auto& actor=*actors[lane];
            if(!Read(actor.body+0x33C,&packed)||!(packed>>16)||(packed&65535)>(packed>>16)){
                ReleaseSRWLockExclusive(&lock);return false;}
            actor.row.current=packed&65535;actor.row.maximum=packed>>16;
            if(actor.row.current)candidate.survivorMask|=uint8_t(1u<<lane);
        }
        // A stale reason string cannot create a survivor-protection lease if
        // neither exact player is actually dead in this native observation.
        if(candidate.survivorMask==3){ReleaseSRWLockExclusive(&lock);return false;}
        if(!TerminalValid(candidate,FullPlayerRemoteGetSnapshot())){ReleaseSRWLockExclusive(&lock);return false;}
        terminalDrain=candidate;
    }
    const bool accepted=TerminalValid(terminalDrain,current);
    ReleaseSRWLockExclusive(&lock);return accepted;
}
bool NativePlayerHealthTerminalDrainActive(){
    TerminalDrain lease;AcquireSRWLockShared(&lock);lease=terminalDrain;ReleaseSRWLockShared(&lock);
    return TerminalValid(lease,FullPlayerRemoteGetSnapshot());
}
bool NativePlayerHealthSubmit(bool remote,uint64_t authority,uint64_t epoch,uint32_t generation,uint32_t revision,uint32_t health){
    if(!installed||!authority||!epoch||!revision||generation!=CharacterSpawnGeneration()||health>65535)return false;
    const auto admitted=FullPlayerRemoteGetSnapshot();FullPlayerNativeContext c;
    // Native pairing/correction temporarily closes input baseline publication.
    // Health retains the exact already-verified lifetime throughout that hold;
    // verified>0 prevents admission before the first physical native readback.
    const bool admission=admitted.bound&&admitted.verified!=0;
    if(!admission||admitted.peerId!=authority||admitted.epoch!=epoch||admitted.generation!=generation||
       !FullPlayerCopyContext(c,false)||c.generation!=generation)return false;
    PlayerSlot candidate;if(!PinPlayer(c,remote,candidate))return false;
    const auto packed=Word(candidate.body+0x33C);
    if(!(packed>>16)||health>(packed>>16))return false;
    AcquireSRWLockExclusive(&lock);auto& slot=players[remote?1:0];
    if(!remote&&bootstrap.state.armed&&!bootstrap.state.transferred){
        ObserveBootstrap(candidate.body+0x320,true);
        if(bootstrap.state.failed||!bootstrap.state.bound||bootstrap.state.authority!=authority||bootstrap.state.generation!=generation||
           candidate.body!=bootstrap.body||candidate.id!=bootstrap.state.id||candidate.leaf!=bootstrap.leaf||
           candidate.parent!=bootstrap.parent||candidate.link!=bootstrap.link){ReleaseSRWLockExclusive(&lock);return false;}
    }
    const bool ordinary=admitted.active&&!admitted.restartRequired;
    const bool terminal=TerminalValid(terminalDrain,admitted)&&(health==0||health==(packed&65535));
    if(!ordinary&&!terminal){ReleaseSRWLockExclusive(&lock);return false;}
    // A final exact outcome may supersede an uncommitted positive snapshot
    // when input retirement won that race. It cannot heal or revive the body.
    const bool recover=terminal&&slot.row.failed&&(slot.desired>0||
        std::strcmp(slot.row.reason,"player_health_authority_revoked")==0);
    if(slot.row.active){
        if(slot.row.authority!=authority||slot.row.epoch!=epoch||slot.row.generation!=generation||slot.body!=candidate.body||slot.id!=candidate.id||slot.link!=candidate.link||(slot.row.failed&&!recover)){
            ReleaseSRWLockExclusive(&lock);return false;}
        if(revision==slot.row.revision&&!recover){const bool equal=health==slot.desired;ReleaseSRWLockExclusive(&lock);return equal;}
        if(static_cast<int32_t>(revision-slot.row.revision)<0||(revision==slot.row.revision&&health!=slot.desired)){ReleaseSRWLockExclusive(&lock);return false;}
    }else{slot=candidate;slot.serial=++serial;slot.row.authority=authority;slot.row.epoch=epoch;}
    const bool unchangedPending=slot.row.pending&&!recover&&slot.desired==health;
    slot.row.revision=revision;
    if(!slot.row.maximum){slot.row.current=packed&65535;slot.row.maximum=packed>>16;}
    slot.row.pending=true;slot.row.failed=false;slot.desired=health;
    if(!unchangedPending){slot.received=GetTickCount();slot.row.reason="queued_native_player_health";}
    ReleaseSRWLockExclusive(&lock);return true;
}
NativePlayerHealthSnapshot NativePlayerHealthRead(bool remote){AcquireSRWLockShared(&lock);auto out=players[remote?1:0].row;ReleaseSRWLockShared(&lock);return out;}
void NativePlayerHealthClear(){AcquireSRWLockExclusive(&lock);for(auto& s:players)s={};terminalDrain={};++serial;ReleaseSRWLockExclusive(&lock);}
bool NativePlayerHealthOwn(uint32_t& health,uint32_t& maximum){
    health=maximum=0;if(!installed||!CharacterSpawnGeneration())return false;
    const auto body=npc_position_native::NativePlayer(image,Read);
    if(!body||Word(body)!=image+0xEF5D80||Word(body+0x344)!=body)return false;
    const auto packed=Word(body+0x33C);health=packed&65535;maximum=packed>>16;return maximum!=0;
}
const char* NativePlayerHealthDebugKill(bool remote){
    if(!installed)return "native_health_sync_unavailable";
    const auto generation=CharacterSpawnGeneration();FullPlayerNativeContext c;
    uintptr_t body=0;uint32_t id=0;
    if(generation&&FullPlayerCopyContext(c,false)&&c.generation==generation&&c.base==image){body=remote?c.body:c.local;id=remote?c.id:c.localId;}
    else if(generation&&!remote){body=npc_position_native::NativePlayer(image,Read);id=body?Word(body+0x50):0;}   // alone: the friend is away
    else return "no_native_player_pair";
    if(!body||!id||Word(body)!=image+0xEF5D80||Word(body+0x50)!=id||Word(body+0x344)!=body)return "player_body_unverified";
    if(!(Word(body+0x33C)&65535))return "player_already_dead";
    AcquireSRWLockExclusive(&lock);
    if(debugKill.row.queued){ReleaseSRWLockExclusive(&lock);return "kill_already_queued";}
    debugKill={};debugKill.body=body;auto& row=debugKill.row;
    row.queued=true;row.remote=remote;row.id=id;row.generation=generation;row.queuedAt=GetTickCount();row.state="queued_for_native_phase";
    ReleaseSRWLockExclusive(&lock);
    AIMP_WARN("native player health: TEST KILL queued remote=%d body=%08X id=%u generation=%u",remote,body,id,generation);
    return "queued";
}
const char* NativeHealthDebugKillNpc(uint32_t id,uint32_t health){
    if(!installed)return "native_health_sync_unavailable";
    uintptr_t body=0;for(unsigned i=0;i<18&&!body;++i){const auto b=Word(image+0x1307A48+i*0xB0);if(b&&Word(b+0x50)==id)body=b;}
    const auto spec=body?Word(body+0x64):0;uint32_t flags=0;
    if(!id||!spec||Word(body)!=image+0xEF5D80||Word(body+0x344)!=body||!Read(spec+0x1C,&flags)||(flags&0xFF))return "kill_no_such_npc";
    if(!(Word(body+0x33C)&65535))return "npc_already_dead";
    AcquireSRWLockExclusive(&lock);
    if(debugKill.row.queued){ReleaseSRWLockExclusive(&lock);return "kill_already_queued";}
    debugKill={};debugKill.body=body;auto& row=debugKill.row;
    row.queued=true;row.id=id;row.desired=health;row.generation=CharacterSpawnGeneration();row.queuedAt=GetTickCount();row.state="queued_for_native_phase";
    ReleaseSRWLockExclusive(&lock);
    return "queued";
}
NativePlayerDebugKillSnapshot NativePlayerDebugKillRead(){AcquireSRWLockShared(&lock);auto out=debugKill.row;ReleaseSRWLockShared(&lock);return out;}
const char* NativePlayerHealthDebugSet(uint32_t health,bool remote){
    if(!installed)return "native_health_sync_unavailable";
    const auto generation=CharacterSpawnGeneration();FullPlayerNativeContext c;
    if(remote&&(!generation||!FullPlayerCopyContext(c,false)||c.generation!=generation||c.base!=image))return "no_native_player_pair";
    const uintptr_t body=remote?c.body:generation?npc_position_native::NativePlayer(image,Read):0;
    const auto id=body?Word(body+0x50):0;const auto packed=body?Word(body+0x33C):0;
    if(!body||!id||Word(body)!=image+0xEF5D80||Word(body+0x344)!=body)return "player_body_unverified";
    if(!(packed&65535))return "player_already_dead";
    if(!health||health>(packed>>16))return "set_outside_living_range";
    AcquireSRWLockExclusive(&lock);
    if(debugKill.row.queued){ReleaseSRWLockExclusive(&lock);return "kill_already_queued";}
    debugKill={};debugKill.body=body;auto& row=debugKill.row;
    row.queued=true;row.remote=remote;row.id=id;row.generation=generation;row.desired=health;row.queuedAt=GetTickCount();row.state="queued_for_native_phase";
    ReleaseSRWLockExclusive(&lock);
    AIMP_WARN("native player health: TEST SET queued body=%08X id=%u generation=%u health=%u",body,id,generation,health);
    return "queued";
}
const char* NativePlayerHealthSeedCopy(uint32_t health,uint32_t maximum){
    if(!installed)return "native_health_sync_unavailable";
    const auto generation=CharacterSpawnGeneration();FullPlayerNativeContext c;
    if(!generation||!FullPlayerCopyContext(c,false)||c.generation!=generation||c.base!=image)return "seed_no_native_copy";
    const auto body=c.body;const auto packed=Word(body+0x33C);
    if(!body||!c.id||Word(body)!=image+0xEF5D80||Word(body+0x50)!=c.id||Word(body+0x344)!=body)return "seed_copy_unverified";
    if(!(packed&65535))return "seed_copy_dead";
    if(!health||!maximum||health>maximum||maximum!=(packed>>16))return "seed_above_copy_maximum";
    AcquireSRWLockExclusive(&lock);
    if(seed.row.queued){ReleaseSRWLockExclusive(&lock);return "seed_already_queued";}
    seed={};seed.body=body;seed.leaf=Word(body+0x54);seed.parent=Word(body+0x58);seed.link=Word(body+0x7C8);
    auto& row=seed.row;row.queued=true;row.id=c.id;row.generation=generation;row.desired=health;row.before=packed&65535;
    row.queuedAt=GetTickCount();row.state="queued_for_copy_actor_phase";
    ReleaseSRWLockExclusive(&lock);
    return "queued";
}
NativePlayerHealthSeedSnapshot NativePlayerHealthSeedRead(){AcquireSRWLockShared(&lock);auto out=seed.row;ReleaseSRWLockShared(&lock);return out;}
void NativePlayerHealthSeedClear(){AcquireSRWLockExclusive(&lock);seed={};ReleaseSRWLockExclusive(&lock);}
}
