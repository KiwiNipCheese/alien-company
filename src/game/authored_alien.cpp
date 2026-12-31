#include "game/authored_alien.h"
#include "game/second_alien.h"
#include "game/authored_alien_policy.h"
#include "game/alien_lifecycle_native.h"
#include "game/npc_lifecycle_native.h"
#include "game/alien_replica_native.h"
#include "game/full_player_copy.h"
#include "game/character_spawn.h"
#include "game/clone_walk.h"
#include "game/clone_pose.h"
#include "game/clone_sight.h"
#include "game/gamepad_demo.h"
#include "game/npc_live.h"
#include "game/npc_target.h"
#include "game/npc_replica_native.h"
#include "game/player_teleport.h"
#include "net/npc_position_channel.h"
#include "net/door_channel.h"
#include "core/log.h"
#include "core/config.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace aimp {namespace {
SRWLOCK mutex=SRWLOCK_INIT;
struct Attempt {
    const char* state="idle";
    uint32_t generation=0,player=0,playerId=0,playerLink=0,entity=0,allocation=0;
    uint32_t flags=0,lifecycle=0,request=0,body=0,bodyId=0,kind=0,controller=0,calls=0,result=0;
    uint32_t samples=0,thread=0;uintptr_t base=0;DWORD deadline=0,lastSample=0;
    uint32_t process=0,sourceStartMs=0;uint64_t serial=0;
    bool pending=false,observing=false,species=false,recording=false,cancelled=false;
};
Attempt attempt;
bool executing=false;uint64_t nextSerial=0;
bool Copy(uintptr_t at,void* out,size_t n){
    __try {std::memcpy(out,reinterpret_cast<void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Read(uintptr_t at,uint32_t* out){return at&&at<=0xfffffffbULL&&Copy(at,out,4);}
uint32_t Word(uintptr_t at){uint32_t v=0;Read(at,&v);return v;}
struct Execution {
    CRITICAL_SECTION* section=nullptr;
    explicit Execution(uintptr_t base){
        const auto manager=base?Word(base+0x134EF40):0;if(!manager)return;
        auto* candidate=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(candidate);
        if(Word(base+0x134EF40)!=manager){LeaveCriticalSection(candidate);return;}section=candidate;
    }
    ~Execution(){if(section)LeaveCriticalSection(section);}
};
bool Isolated(){
    const auto alien=AlienLifecycleNativeRead();
    const auto s=CharacterSpawnGetSnapshot();const auto r=NpcReplicaNativeRead();
    const auto net=NpcPositionChannelRead();const auto t=PlayerTeleportRead();
    return !alien.primed&&!alien.admitted&&!alien.pending&&!alien.registered&&!alien.cleaning&&!alien.failed&&
        !s.poisoned&&!s.requestedId&&!r.bound&&!r.activeOwners&&!r.ownedRequests&&
        !net.enabled&&!net.peers&&!DoorChannelRead().enabled&&
        !NpcDuelRead().active&&!NpcTargetRead().active&&!NpcIdleRead().active&&!NpcLiveRead().active&&
        !CloneWalkBusy()&&!GamepadDemoBusy()&&!ClonePoseActive()&&!CloneSightActive()&&
        t.state!=PlayerTeleportState::Queued&&t.state!=PlayerTeleportState::Verifying;
}
bool RecordingIsolated(const Attempt& a){
    const auto& cfg=Config::Get();const auto n=AlienLifecycleNativeRead();
    const auto r=NpcReplicaNativeRead();const auto p=FullPlayerRemoteGetSnapshot();
    const auto spawn=CharacterSpawnGetSnapshot();
    // This is an explicit offline host recording, never a receiver lease or a
    // relaxation of the normal isolated test command. The lifecycle epoch was
    // created with the exact process + source clock by Alien RecordStartAt.
    return a.recording&&a.process==GetCurrentProcessId()&&a.generation==CharacterSpawnGeneration()&&
        cfg.mode=="off"&&!cfg.multiplayerAlpha&&!cfg.lobbyEnabled&&
        n.admitted&&!n.bootstrap&&!n.pending&&!n.registered&&!n.cleaning&&!n.failed&&
        n.authority==0xfffffffffffffffeULL&&n.self==n.authority&&n.generation==a.generation&&
        n.epoch.hostGeneration==a.generation&&n.epoch.clientGeneration==a.generation&&
        n.epoch.clientNonce==((uint64_t(a.process)<<32)|a.sourceStartMs)&&
        !r.bound&&!r.activeOwners&&!r.ownedRequests&&!AlienReplicaNativeBusy()&&
        !p.active&&!p.constructionAttempted&&!p.restartRequired&&!spawn.poisoned&&!spawn.requestedId;
}
bool RecordingTrialsIdle(){
    // These legacy helpers have their own native-call locks. Keep this check
    // outside CATHODE; the coordinator excludes their commands for the whole
    // recording. Only the current replica/context fence is repeated inside.
    const auto t=PlayerTeleportRead();return !NpcDuelRead().active&&!NpcTargetRead().active&&!NpcIdleRead().active&&!NpcLiveRead().active&&
        !CloneWalkBusy()&&!GamepadDemoBusy()&&!ClonePoseActive()&&!CloneSightActive()&&
        t.state!=PlayerTeleportState::Queued&&t.state!=PlayerTeleportState::Verifying;
}
bool Signatures(uintptr_t base){
    // Complete native spawn-flag command (RVA5389C0 / preferred009389C0).
    // RET8; native dispatcher 51DD99 supplies ECX=entity+4, handle&, trigger&.
    const unsigned char code[]={0x55,0x8B,0xEC,0x8B,0x4D,0x08,0x8B,0x01,0x85,0xC0,0x74,0x05,
        0x8B,0x40,0x0C,0xEB,0x02,0x33,0xC0,0x8B,0x55,0x0C,0x6A,0x01,0x6A,0x02,0x52,0x51,
        0x8D,0x48,0x04,0xE8,0x8C,0xEC,0xFF,0xFF,0xB0,0x01,0x5D,0xC2,0x08,0x00};
    unsigned char actual[sizeof(code)]{};
    return Copy(base+0x5389C0,actual,sizeof(actual))&&!std::memcmp(actual,code,sizeof(code))&&
        Word(base+0xDD0540+0x2CC)==base+0x905C0&&Word(base+0xDD0540+0x200)==base+0xE41F0;
}
bool Bind(uintptr_t base,npc_position_native::LogicalBinding& out){
    entity_path::Path path;const auto& c=authored_alien::Candidate();
    return npc_position_native::Bind(base,c.leaf,c.parent,&c,1,Read,path,&out);
}
void Publish(const Attempt& value){AcquireSRWLockExclusive(&mutex);
    if(attempt.serial==value.serial&&!attempt.cancelled)attempt=value;ReleaseSRWLockExclusive(&mutex);}
bool Matching(const Attempt& a,uint32_t process,uint32_t generation,uint32_t clock){
    return a.recording&&a.process==process&&a.generation==generation&&a.sourceStartMs==clock;
}
void CancelLocked(){attempt.pending=attempt.observing=false;attempt.cancelled=true;attempt.state="observation_cancelled_no_native_cleanup";}
}
bool AuthoredAlienBusy(){AcquireSRWLockShared(&mutex);const bool busy=executing||attempt.pending||attempt.observing;
    ReleaseSRWLockShared(&mutex);return busy;}
bool AuthoredAlienCancelObservation(){
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));Execution execution(base);
    AcquireSRWLockExclusive(&mutex);if(attempt.pending||attempt.observing)CancelLocked();
    ReleaseSRWLockExclusive(&mutex);return true;
}
void AuthoredAlienCancelRecording(uint32_t process,uint32_t generation,uint32_t sourceStartMs){
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));Execution execution(base);
    AcquireSRWLockExclusive(&mutex);if(Matching(attempt,process,generation,sourceStartMs))CancelLocked();ReleaseSRWLockExclusive(&mutex);
}
AuthoredAlienRecordingSnapshot AuthoredAlienRecordingRead(uint32_t process,uint32_t generation,uint32_t sourceStartMs){
    AcquireSRWLockShared(&mutex);const auto a=attempt;ReleaseSRWLockShared(&mutex);
    AuthoredAlienRecordingSnapshot out;out.matching=Matching(a,process,generation,sourceStartMs);
    if(out.matching){out.pending=a.pending;out.observing=a.observing;out.observed=a.species;out.calls=a.calls;out.state=a.state;
        out.failed=!a.pending&&!a.observing&&!a.species;}return out;
}
const char* AuthoredAlienRequestRecording(uint32_t process,uint32_t generation,uint32_t sourceStartMs){
    Attempt a;a.recording=true;a.process=process;a.generation=generation;a.sourceStartMs=sourceStartMs;
    if(!process||!generation||!sourceStartMs||GetTickCount()-sourceStartMs>250||!RecordingIsolated(a)||!RecordingTrialsIdle())return "authored_recording_scope_refused";
    if(!NpcPositionScopeMatches())return "executable_or_archive_mismatch";
    if(!authored_alien::HasCandidate())return "level_has_no_alien_candidate";
    a.base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));Execution execution(a.base);
    if(!execution.section||!Signatures(a.base)||!RecordingIsolated(a))return "authored_recording_native_context_refused";
    npc_position_native::LogicalBinding binding;uint32_t cached=0;
    if(!Bind(a.base,binding)||!authored_alien::ResolveBodyCache(Word(binding.entity+0xE4),Word(binding.entity+0xE8),Read,cached)||
       authored_alien::Refusal(Word(binding.entity+4),Word(binding.entity+0xF0),Word(binding.entity+0xD4),cached,
           Word(a.base+0x134F7C4),Word(a.base+0x134F7C8)))return "authored_recording_requires_native_absence";
    a.player=npc_position_native::NativePlayer(a.base,Read);a.playerId=Word(a.player+0x50);a.playerLink=Word(a.player+0x7C8);
    if(!a.player||!a.playerId||!a.playerLink||!(Word(a.player+0x33C)&65535))return "requires_loaded_player";
    a.entity=binding.entity;a.allocation=binding.allocation;a.deadline=GetTickCount()+5000;a.pending=true;a.state="queued_in_shared_recording";
    AcquireSRWLockExclusive(&mutex);
    const char* refusal=executing||attempt.pending||attempt.observing?"authored_attempt_busy":
        attempt.generation==generation?"one_authored_attempt_per_generation_reload_first":nullptr;
    if(!refusal){a.serial=++nextSerial;attempt=a;}ReleaseSRWLockExclusive(&mutex);
    return refusal?refusal:"authored_spawn_queued";
}
const char* AuthoredAlienRequest(uint32_t generation,uintptr_t player){
    if(!generation||generation!=CharacterSpawnGeneration()||!player)return "requires_loaded_player";
    if(!Isolated())return "disable_sync_and_clear_trials_first";
    if(!NpcPositionScopeMatches())return "executable_or_archive_mismatch";
    if(!authored_alien::HasCandidate())return "level_has_no_alien_candidate";
    const auto base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    if(!Signatures(base))return "authored_spawn_signature_mismatch";
    AcquireSRWLockExclusive(&mutex);
    if(executing||attempt.pending||attempt.observing){ReleaseSRWLockExclusive(&mutex);return "authored_attempt_busy";}
    if(attempt.generation==generation){ReleaseSRWLockExclusive(&mutex);return "one_authored_attempt_per_generation_reload_first";}
    attempt={};attempt.serial=++nextSerial;attempt.generation=generation;attempt.player=static_cast<uint32_t>(player);
    attempt.playerId=Word(player+0x50);attempt.playerLink=Word(player+0x7C8);
    attempt.base=base;attempt.deadline=GetTickCount()+5000;attempt.pending=true;attempt.state="queued";
    ReleaseSRWLockExclusive(&mutex);return "authored_spawn_queued";
}
void AuthoredAlienTriggerPhase(void* manager,unsigned mode,uintptr_t base,
        AuthoredAssignFn assignHandle,AuthoredAssignFn assignTrigger,AuthoredCallbackFn callback){
    if(mode==1||mode==2||!assignHandle||!assignTrigger||!callback)return;
    AlienLifecycleNativeTriggerPhase(manager,mode,base,assignHandle,assignTrigger,callback);
    NpcLifecycleNativePhase(base,manager,mode,assignHandle,assignTrigger,callback);
    SecondAlienPhase(manager,assignHandle,assignTrigger,callback);
    AcquireSRWLockExclusive(&mutex);
    if(executing){ReleaseSRWLockExclusive(&mutex);return;}
    auto a=attempt;
    executing=a.pending||a.observing;ReleaseSRWLockExclusive(&mutex);
    if(!a.pending&&!a.observing)return;
    // Claim before acquiring the native lock: concurrent phase visits cannot
    // consume the same pending request. Never hold the SRW lock in game code.
    struct ReleaseClaim {~ReleaseClaim(){AcquireSRWLockExclusive(&mutex);executing=false;ReleaseSRWLockExclusive(&mutex);}} releaseClaim;
    const auto now=GetTickCount();
    if(a.generation!=CharacterSpawnGeneration()){
        a.pending=a.observing=false;a.state="generation_changed_no_native_cleanup";Publish(a);return;
    }
    if(static_cast<LONG>(a.deadline-now)<=0){a.pending=a.observing=false;
        a.state=a.calls?"observation_finished_requires_checkpoint_recovery":"trigger_phase_timeout";Publish(a);return;}
    if(!a.pending&&now-a.lastSample<100)return;
    if(!(a.recording?(RecordingIsolated(a)&&RecordingTrialsIdle()):Isolated())){a.pending=a.observing=false;a.state="isolation_lost_no_native_cleanup";Publish(a);return;}
    // Same critical section as the existing door adapter and native manager.
    // No mod lock is held across native calls. No references survive this phase.
    Execution execution(base);if(!execution.section){a.pending=a.observing=false;a.state="native_manager_unavailable";Publish(a);return;}
    // Revocation shares CATHODE with the complete native call. A claim copied
    // before cancellation cannot issue a delayed spawn or overwrite its receipt.
    AcquireSRWLockShared(&mutex);const bool current=attempt.serial==a.serial&&!attempt.cancelled;ReleaseSRWLockShared(&mutex);
    if(!current)return;
    if(a.recording&&!RecordingIsolated(a)){a.pending=a.observing=false;a.state="isolation_lost_no_native_cleanup";Publish(a);return;}
    npc_position_native::LogicalBinding binding;
    const auto pool=Word(base+0x134EF3C);
    const bool identity=a.base==base&&a.generation==CharacterSpawnGeneration()&&pool&&Word(pool+4)&&
        Word(base+0x134EF40)==reinterpret_cast<uintptr_t>(manager)&&
        npc_position_native::NativePlayer(base,Read)==a.player&&Word(a.player+0x50)==a.playerId&&
        a.playerLink&&Word(a.player+0x7C8)==a.playerLink&&(Word(a.player+0x33C)&0xffff)&&
        Bind(base,binding)&&(!a.entity||(a.entity==binding.entity&&a.allocation==binding.allocation));
    if(!identity){a.pending=a.observing=false;a.state="binding_or_context_changed";}
    else {
        a.entity=binding.entity;a.allocation=binding.allocation;a.thread=GetCurrentThreadId();
        uint32_t cached=0,tag=0,validatedBody=0,required=0,forbidden=0;
        const bool fields=Read(a.entity+4,&a.flags)&&Read(a.entity+0xF0,&a.lifecycle)&&Read(a.entity+0xD4,&a.request)&&
            Read(a.entity+0xE4,&cached)&&Read(a.entity+0xE8,&tag)&&
            authored_alien::ResolveBodyCache(cached,tag,Read,validatedBody)&&
            Read(base+0x134F7C4,&required)&&Read(base+0x134F7C8,&forbidden);
        if(!fields){a.pending=a.observing=false;a.state="native_state_unreadable";}
        if(a.pending){
            a.pending=false;
            const auto refusal=authored_alien::Refusal(a.flags,a.lifecycle,a.request,validatedBody,
                required,forbidden);
            if(refusal)a.state=refusal;
            else if(!Signatures(base)||Word(a.entity+0x14)!=base+0xDD0540)a.state="native_signature_changed";
            else {
                unsigned handle=0,message=0,empty=0;assignHandle(&handle,&a.allocation);
                callback(manager,&message,&handle,0x4000000,0,nullptr);
                if(message){
                    using SpawnFn=unsigned (__thiscall*)(void*,void*,void*);
                    ++a.calls;
                    a.result=reinterpret_cast<SpawnFn>(base+0x5389C0)(reinterpret_cast<void*>(a.entity+4),&handle,&message)&255;
                    a.observing=true;a.deadline=now+30000;a.state="native_spawn_flag_requested";
                    assignTrigger(&message,&empty);
                }else a.state="native_callback_allocation_failed";
                assignHandle(&handle,&empty);
            }
        }else if(a.observing){
            ++a.samples;a.lastSample=now;
            // Request ID + authored pair + body class + species, not pointer alone.
            if(a.body&&a.bodyId!=a.request){a.observing=false;a.state="request_replaced_no_cleanup";}
            else if(validatedBody&&a.request&&Word(cached)==base+0xEF5D80&&Word(cached+0x50)==a.request&&
               Word(cached+0x54)==authored_alien::Candidate().leaf&&Word(cached+0x58)==authored_alien::Candidate().parent){
                const auto profile=Word(cached+0x64);uint32_t kind=0;
                if(profile&&Read(profile+4,&kind)){
                    if(a.body&&a.body!=cached){a.observing=false;a.state="body_replaced_no_cleanup";}
                    else {a.body=cached;a.bodyId=a.request;a.kind=kind;a.species=kind==1;a.controller=Word(cached+0x7C8);
                        a.state=a.species?"native_alien_body_observed":"wrong_species_no_cleanup";
                        if(!a.species)a.observing=false;}
                }else {a.observing=false;a.state="body_profile_unreadable";}
            }else if(a.body){a.observing=false;a.state="body_departed_no_cleanup";}
        }
    }
    Publish(a);
    if(!a.observing||a.calls&&a.samples==0)AIMP_INFO("authored alien: state=%s entity=%08X generation=%u calls=%u request=%u body=%08X",a.state,a.entity,a.generation,a.calls,a.request,a.body);
}
std::string AuthoredAlienJson(){
    AcquireSRWLockShared(&mutex);auto a=attempt;ReleaseSRWLockShared(&mutex);
    char json[1024];snprintf(json,sizeof(json),
        "{\"state\":\"%s\",\"pending\":%s,\"observing\":%s,\"generation\":%u,\"base\":\"%08X\",\"thread\":%u,"
        "\"recordingLease\":%s,\"process\":%u,\"sourceStartMs\":%u,\"cancelled\":%s,"
        "\"path\":\"4AF05BFE/7560F209/6B437243/0E1D6202/DD350CAA/B360341C\",\"entity\":\"%08X\",\"allocation\":\"%08X\","
        "\"flags\":%u,\"lifecycle\":%u,\"requestId\":%u,\"body\":\"%08X\",\"profileKind\":%u,\"speciesValidated\":%s,"
        "\"controller\":\"%08X\",\"calls\":%u,\"result\":%u,\"samples\":%u,\"behaviorValidated\":false}",
        a.state,a.pending?"true":"false",a.observing?"true":"false",a.generation,static_cast<unsigned>(a.base),a.thread,
        a.recording?"true":"false",a.process,a.sourceStartMs,a.cancelled?"true":"false",
        a.entity,a.allocation,a.flags,a.lifecycle,a.request,a.body,a.kind,a.species?"true":"false",a.controller,a.calls,a.result,a.samples);
    return json;
}
}
