#include "game/fresh_checkpoint.h"
#include "game/after_kill.h"
#include "game/burning.h"
#include "game/second_alien.h"
#include "game/join_arrival.h"
#include "game/door_trace.h"
#include "game/door_catalog.h"
#include "game/door_binding.h"
#include "game/door_use_source.h"
#include "game/door_hold.h"
#include "game/access_catalog.h"
#include "game/access_native.h"
#include "net/door_channel.h"
#include "net/frame_window.h"
#include "game/authored_alien.h"
#include "game/player_swap.h"
#include "game/session_guards.h"
#include "game/npc_weapon_relay.h"
#include "game/alien_lifecycle_native.h"
#include "game/npc_lifecycle_native.h"
#include "game/npc_hearing.h"
#include "game/npc_voice.h"
#include "game/story_triggers.h"
#include "game/lift_rides.h"
#include "game/scene_relay.h"
#include "game/beat_relay.h"
#include "game/npc_held.h"
#include "game/movie_relay.h"
#include "game/rewire_relay.h"
#include "game/container_doors.h"
#include "game/ending.h"
#include "game/own_death.h"
#include "game/device_screens.h"
#include "game/container_doors.h"
#include "game/vent_ambush.h"
#include "game/device_in_use.h"
#include "game/prompt_mark.h"
#include "game/give_item.h"
#include "game/shared_recordings.h"
#include "game/spectate.h"
#include "game/npc_eyes.h"
#include "game/objective_mirror.h"
#include "net/ping.h"
#include "game/player_keys.h"
#include "game/full_player_equipment.h"
#include "game/full_player_copy.h"
#include "game/pickup_native.h"
#include "game/tool_native.h"
#include "game/player_hiding_native.h"
#include "game/own_equipment.h"
#include "game/own_acts.h"
#include "game/copy_hidden.h"
#include "game/copy_wound.h"
#include "game/copy_item_look.h"
#include "game/full_player_torch.h"
#include "game/full_player_protection.h"
#include "game/full_player_traversal.h"
#include "game/twin_items.h"
#include "core/twin.h"
#include "game/entity_path.h"
#include "game/character_spawn.h"
#include "game/trigger_phase.h"
#include "game/pause_native.h"
#include "game/running_screens.h"
#include "core/hooks.h"
#include "core/log.h"
#include <windows.h>
#include <intrin.h>
#include <cstdio>
#include <cstring>
#include <cmath>
#include <atomic>
#include <algorithm>

namespace aimp { namespace {
// Authored paths are identities. Native references are scoped to one engine
// trigger-processing phase and released with the engine's assignment routines.
uintptr_t base=0;
SRWLOCK lock=SRWLOCK_INIT;
bool installed=false,active=false;
DWORD until=0;
unsigned count=0,dropped=0,epoch=0;
bool echoClose=false;
struct OpenAttempt {
    DoorOpenSnapshot report;entity_path::Path path;unsigned allocation=0,generation=0;
    unsigned player=0,playerId=0,playerLink=0;DWORD until=0;bool pending=false;
    uint64_t peer=0,playerEpoch=0,admissionLease=0,worldLease=0;uint32_t expectedFlags=0;
};
OpenAttempt openAttempt;
bool applying=false;
struct Event {
    DWORD tick,thread;unsigned kind,caller,subject,allocation,entity,trigger;
    unsigned argument,result,before,after,valid,traceEpoch;
    unsigned words[16];
    entity_path::Path path;
};
Event events[2048];
struct DoorIdentity {unsigned entity=0,allocation=0;};
bool Copy(uintptr_t at,void* out,size_t size) {
    __try {memcpy(out,reinterpret_cast<void*>(at),size);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
unsigned Word(uintptr_t at){unsigned n=0;Copy(at,&n,4);return n;}
bool SamePath(unsigned entity,const entity_path::Path& expected){
    entity_path::Path current;
    return entity_path::Capture(entity,[](uintptr_t at,uint32_t* out){return Copy(at,out,4);},current) &&
        current.count==expected.count && current.ids==expected.ids;
}
bool LiveDoor(const DoorIdentity& door,const entity_path::Path& path){
    return door.entity&&Word(door.entity)==base+0xDE04F0&&
        Word(door.entity+0x18)==base+0xDE0138&&Word(door.allocation+0xC)==door.entity&&SamePath(door.entity,path);
}
bool ResolveCurrentDoor(uint32_t generation,const entity_path::Path& path,DoorPathSnapshot& out){
    out={};if(!installed||!generation||generation!=CharacterSpawnGeneration())return false;
    npc_position_native::LogicalBinding binding;
    if(!door_binding::Resolve(base,path,[](uintptr_t at,uint32_t* word){return Copy(at,word,4);},binding))return false;
    uint32_t flags=0;
    if(!Copy(binding.entity+4,&flags,4)||!LiveDoor({binding.entity,binding.allocation},path)||
       generation!=CharacterSpawnGeneration())return false;
    out={generation,binding.entity,binding.allocation,flags};return true;
}
int ObserveDoor(uintptr_t handle){
    const unsigned allocation=Word(handle),entity=allocation?Word(allocation+0xC):0;
    if(!entity||Word(entity)!=base+0xDE04F0||Word(entity+0x18)!=base+0xDE0138)return -1;
    entity_path::Path path;if(!entity_path::Capture(entity,[](uintptr_t at,uint32_t* out){return Copy(at,out,4);},path))return -1;
    const int index=door_catalog::Index(path);if(index<0)return -1;
    const auto generation=CharacterSpawnGeneration();if(!generation)return -1;
    return index;
}
unsigned NativePlayer(){const auto world=Word(base+0x12F0C88);const auto manager=world?Word(world+8):0;
    return manager&&Word(manager+0x84)?Word(Word(manager+0x80)):0;}
float Distance(const float* a,const float* b){float sum=0;for(unsigned i=0;i<3;++i){
    if(!std::isfinite(a[i])||!std::isfinite(b[i])||std::fabs(a[i])>100000||std::fabs(b[i])>100000)return -1;
    const auto d=a[i]-b[i];sum+=d*d;}return std::sqrt(sum);}
bool Enabled(){AcquireSRWLockShared(&lock);const bool yes=active && static_cast<LONG>(until-GetTickCount())>0;ReleaseSRWLockShared(&lock);return yes;}
Event Begin(unsigned kind,uintptr_t subject,uintptr_t handle,uintptr_t trigger,uintptr_t caller,unsigned arg) {
    Event e{};e.tick=GetTickCount();e.thread=GetCurrentThreadId();e.kind=kind;
    AcquireSRWLockShared(&lock);e.traceEpoch=epoch;ReleaseSRWLockShared(&lock);
    e.caller=static_cast<unsigned>(caller-base);e.subject=subject;e.trigger=trigger;e.argument=arg;
    e.allocation=Word(handle);e.entity=e.allocation?Word(e.allocation+0xC):0;
    e.valid=e.entity && Copy(e.entity,e.words,sizeof(e.words));
    if(e.valid)entity_path::Capture(e.entity,[](uintptr_t at,uint32_t* out){return Copy(at,out,4);},e.path);
    if(e.valid)e.before=Word(e.entity+4);
    return e;
}
void End(Event& e,unsigned result) {
    e.result=result;
    if(e.valid && Word(e.allocation+0xC)==e.entity)e.after=Word(e.entity+4);else e.valid=0;
    if(e.kind==5 && e.before==e.after)return;
    AcquireSRWLockExclusive(&lock);
    if(active && epoch==e.traceEpoch){if(count<_countof(events))events[count++]=e;else ++dropped;}
    ReleaseSRWLockExclusive(&lock);
}
using RequestFn=unsigned (__thiscall*)(void*,void*,void*);
RequestFn original[4]{};RequestFn forceOpen=nullptr;
// The Door open/close helpers (538F60/539330, thiscall on entity+4) are where
// every aperture change starts: request handlers, the auto logic (E6EE0), the
// update's auto-close (E6D20) and force_open/force_close. On the client (door
// gate closed) only the host's state may move a catalogued door: our own native
// application runs them on this thread with the operation it applies.
using HelperFn=bool (__thiscall*)(void*,void*,void*);
HelperFn originalOpenHelper=nullptr,originalCloseHelper=nullptr;
std::atomic<DWORD> applyingThread{0};std::atomic<int> applyingOperation{-1};std::atomic<bool> applyingPeer{false};
std::atomic<unsigned> helperBlocked[2]{},helperCaptured{0},helperFollowed{0},helperHeld{0};
struct ApplyScope {ApplyScope(DoorOperation op,bool peer=false){applyingOperation.store(int(op));applyingPeer.store(peer);applyingThread.store(GetCurrentThreadId());}
    ~ApplyScope(){applyingThread.store(0);applyingOperation.store(-1);applyingPeer.store(false);}};
// A door with flag 80000 (the Array low vents) is closed again at once by its
// auto logic (E6EE0, close call returning to E70D4) when it has no occupant.
// The friend's copy is no occupant of the host's vent (its PlayerTriggerBox sees
// only the host's player), so the host's request_open for the friend opened the
// vent and shut it in the same call (flags 100845C1 ->
// 900845C1, bit 31 = "flags changed"). While the host applies a friend's open,
// that immediate close is refused and the door's ordinary auto-close timer is
// armed instead (539DC0(handle, trigger, 1), what E6EE0 does for other doors):
// its update E6D20 closes it after auto_close_delay, as for the host's player.
using ArmCloseFn=bool (__thiscall*)(void*,void*,void*,unsigned);
ArmCloseFn armAutoClose=nullptr;std::atomic<bool> immediateCloseRefused{false};std::atomic<unsigned> immediateCloses{0};
using ProcessFn=void (__thiscall*)(void*,unsigned);
ProcessFn originalProcess=nullptr;
using AssignFn=void* (__thiscall*)(void*,const void*);
AssignFn assignHandle=nullptr,assignTrigger=nullptr;
using CallbackFn=void* (__thiscall*)(void*,unsigned*,const unsigned*,unsigned,unsigned,const void*);
CallbackFn makeCallback=nullptr;
using MatrixFn=void* (__thiscall*)(void*,float*);
MatrixFn worldMatrix=nullptr;
using UiStartFn=void (__thiscall*)(void*,void*,void*,double);
UiStartFn originalUiStart=nullptr;
struct UiSource {uint32_t message=0,generation=0,tick=0,entity=0,allocation=0,pool=0;entity_path::Path door;};
UiSource uiSources[4];
std::atomic<unsigned> uiSourceReferences{0};std::atomic<bool> retireUiSources{false},uiSourceReferenceFailed{false};
// All accesses occur under the game's recursive CATHODE critical section. The
// engine owns each retained message; no TriggerInfo is manufactured or copied.
void RetireUiSources(){
    const auto generation=CharacterSpawnGeneration();const auto now=GetTickCount();const bool retire=retireUiSources.exchange(false,std::memory_order_acq_rel);
    for(auto& source:uiSources)if(source.message){
        // AA130 releases into the global native TriggerInfo pool. A replaced
        // pool cannot own this retained reference: fence it, never free through
        // the new pool. Coordinated loads wait for references before commit.
        if(source.generation!=generation||!source.pool||source.pool!=Word(base+0x134EF3C)){uiSourceReferenceFailed.store(true,std::memory_order_release);continue;}
        if(retire||now-source.tick>250||DoorChannelAllowsNativeRequest(generation)||Word(source.allocation+0xC)!=source.entity){
            uint32_t empty=0;assignTrigger(&source.message,&empty);source={};uiSourceReferences.fetch_sub(1,std::memory_order_release);
        }
    }
}
void __fastcall UiStart(void* subject,void*,void* handle,void* trigger,double delay){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(critical);
    RetireUiSources();
    const auto generation=CharacterSpawnGeneration(),allocation=Word(reinterpret_cast<uintptr_t>(handle));
    const auto entity=allocation?Word(allocation+0xC):0,message=Word(reinterpret_cast<uintptr_t>(trigger));
    // A friend's lift button ([net] lift_relay): a request to the host instead of its own lift (lift_rides.h).
    if(caller==base+0x16C606&&delay==0&&entity&&reinterpret_cast<uintptr_t>(subject)==entity+0x14&&LiftRidesLocalUse(entity,message)){
        LeaveCriticalSection(critical);return;
    }
    if(caller==base+0x16C606&&delay==0&&entity&&reinterpret_cast<uintptr_t>(subject)==entity+0x14){DeviceLogUse(entity);DeviceInUsePressed(base,entity);GiveItemPromptUsed();}
    entity_path::Path icon,door;
    // 16BFE0 emits start ONLY after its native enabled check and event type3.
    // Scripted broadcasted_start/type0x21 is a different native output.
    if(!uiSourceReferenceFailed.load(std::memory_order_acquire)&&caller==base+0x16C606&&!DoorChannelAllowsNativeRequest(generation)&&delay==0&&entity&&message&&Word(base+0x134EF3C)&&
       reinterpret_cast<uintptr_t>(subject)==entity+0x14&&Word(entity)==base+0xE3D018&&
       Word(entity+0x14)==base+0xE3CC50&&Word(entity+0x10)==0x5669DD46&&
       (Word(message+0x20)&0x20ffff)==0x200003&&Word(message+0x24)&&Word(message+8)==allocation&&
       entity_path::Capture(entity,[](uintptr_t at,uint32_t* out){return Copy(at,out,4);},icon)&&
       door_use_source::DoorForIcon(icon,door)){
        for(auto& source:uiSources)if(!source.message){
            source.generation=generation;source.tick=GetTickCount();source.entity=entity;source.allocation=allocation;source.pool=Word(base+0x134EF3C);source.door=door;
            assignTrigger(&source.message,trigger);uiSourceReferences.fetch_add(1,std::memory_order_release);break;
        }
    }
    originalUiStart(subject,handle,trigger,delay);
    LeaveCriticalSection(critical);
}
}  // namespace
// The UI_Icon start output itself (4D24F0 through the hook's trampoline): the host pressing a
// friend's lift button (lift_rides.cpp) as its HUD would, without passing the local-use capture.
bool DoorTraceUiStartOriginal(void* subject,void* handle,void* trigger){
    if(!originalUiStart||!subject||!handle||!trigger)return false;
    originalUiStart(subject,handle,trigger,0.0);return true;
}
namespace {
bool ConsumeUiSource(const entity_path::Path& path,uintptr_t trigger,uint32_t& captured){
    RetireUiSources();if(uiSourceReferenceFailed.load(std::memory_order_acquire))return false;const auto message=Word(trigger);
    for(auto& source:uiSources)if(source.message&&source.door.count==path.count&&source.door.ids==path.ids&&
        door_use_source::DescendsFrom(message,source.message,[](uintptr_t at,uint32_t* out){return Copy(at,out,4);})){ 
        captured=source.tick;uint32_t empty=0;assignTrigger(&source.message,&empty);source={};uiSourceReferences.fetch_sub(1,std::memory_order_release);return true;
    }
    return false;
}
bool AttemptPlayer(const OpenAttempt& attempt){
    if(attempt.worldLease)return !attempt.peer&&CharacterSpawnGeneration()==attempt.generation&&DoorChannelWorldApplyActive(attempt.worldLease,attempt.generation);
    if(CharacterSpawnGeneration()!=attempt.generation||Word(attempt.player+0x50)!=attempt.playerId||
       Word(attempt.player+0x7C8)!=attempt.playerLink||!(Word(attempt.player+0x33C)&0xffff))return false;
    if(!attempt.peer)return NativePlayer()==attempt.player;
    if(!DoorChannelPeerRequestActive(attempt.admissionLease,attempt.generation))return false;
    FullPlayerNativeContext context;const auto native=FullPlayerRemoteGetSnapshot();full_player_input::Frame input;
    return native.active&&native.bound&&native.baseline&&native.verified&&!native.restartRequired&&!native.inputRevoked&&!native.pairedHeld&&
        native.peerId==attempt.peer&&native.epoch==attempt.playerEpoch&&native.generation==attempt.generation&&
        FullPlayerCopyContext(context)&&context.body==attempt.player&&context.id==attempt.playerId&&
        FullPlayerCopyPresentedInput(context.body,input);
}
unsigned ProcessDoorVisit(void* subject,void* handle,void* trigger,unsigned result){
    OpenAttempt attempt;
    AcquireSRWLockExclusive(&lock);
    if(!openAttempt.pending){ReleaseSRWLockExclusive(&lock);return result;}
    ++openAttempt.report.visits;
    if(static_cast<LONG>(openAttempt.until-GetTickCount())<=0){openAttempt.pending=false;openAttempt.report.state="timed_out";ReleaseSRWLockExclusive(&lock);return result;}
    if(reinterpret_cast<uintptr_t>(subject)!=openAttempt.report.entity){ReleaseSRWLockExclusive(&lock);return result;}
    attempt=openAttempt;openAttempt.pending=false;applying=true;openAttempt.report.state="checking_native_context";
    ReleaseSRWLockExclusive(&lock);
    const auto entity=attempt.report.entity;
    const auto allocation=Word(reinterpret_cast<uintptr_t>(handle));
    const bool valid=allocation==attempt.allocation && Word(allocation+0xC)==entity &&
        CharacterSpawnGeneration()==attempt.generation && Word(entity)==base+0xDE04F0 && Word(entity+0x18)==base+0xDE0138 && SamePath(entity,attempt.path) &&
        AttemptPlayer(attempt);
    const char* state="identity_changed";unsigned before=0,after=0,native=0;float distance=-1;bool waits=false;
    if(valid){
        // Native entity world-transform accessor (used by door E30E0).
        // Its 3x4 translation lives in words 3/7/11. Called only at the
        // engine trigger phase under its native lock.
        if(!attempt.worldLease){float matrix[12]={},playerPosition[3]={};worldMatrix(subject,matrix);
            const float doorPosition[]={matrix[3],matrix[7],matrix[11]};
            if(attempt.player&&Copy(attempt.player+0x70,playerPosition,sizeof(playerPosition)))distance=Distance(doorPosition,playerPosition);}
        before=Word(entity+4);state="outside_distance_limit";
        // Authenticated settled host state is a world result, not a local use
        // request. Native Door methods have no player/range operand. Diagnostic
        // and peer-use paths retain their original physical 8 m admission.
        // A friend's force_open (brace, floor vent) needs the copy at the door itself.
        const float limit=attempt.report.operation==DoorOperation::ForceOpen?4.0f:8.0f;
        if(attempt.worldLease||(distance>=0 && distance<=limit)){
            state="locked_or_wrong_state";
            const auto request=unsigned(attempt.report.operation);
            if(attempt.peer&&(before&0x30260)!=(attempt.expectedFlags&0x30260))state="request_precondition_changed";
            else if(DoorOperationNeeded(attempt.report.operation,before)&&(request<4||(request==4?forceOpen!=nullptr:originalOpenHelper!=nullptr))&&
                    AttemptPlayer(attempt)&&(!attempt.peer||int32_t(attempt.until-GetTickCount())>0)){
                // Target and callback message are owned for this operation.
                auto event=Begin(request+1,entity+0x18,reinterpret_cast<uintptr_t>(handle),
                    reinterpret_cast<uintptr_t>(trigger),base,0);
                immediateCloseRefused.store(false);
                // On the host an open as the authority is a friend's too (net/door_channel.cpp OpenForFriend).
                const bool forFriend=attempt.peer!=0||(attempt.worldLease&&DoorChannelAllowsNativeRequest(attempt.generation)&&
                    (attempt.report.operation==DoorOperation::Open||attempt.report.operation==DoorOperation::OpenNow));
                {ApplyScope scope(attempt.report.operation,forFriend);
                // OpenNow: the aperture helper alone, on the Door's own state (entity+4), as its update E6D20 calls it.
                native=(request==5?unsigned(originalOpenHelper(reinterpret_cast<void*>(entity+4),handle,trigger)):
                    (request<4?original[request]:forceOpen)(reinterpret_cast<void*>(entity+0x18),handle,trigger))&255;
                // The friend's open stays open: arm the door's own auto-close (see armAutoClose; E6EE0 tests flag 80000 at E705B: clear -> 539DC0 arm, set -> 539330 close returning to E70D4).
                if(immediateCloseRefused.exchange(false)&&armAutoClose){armAutoClose(nullptr,handle,trigger,1);++immediateCloses;
                    AIMP_INFO("door open: entity=%08X no host occupant: immediate close refused, auto-close timer armed",entity);}}
                End(event,native);
                const char* requested[]={"native_open_requested","native_close_requested","native_lock_requested","native_unlock_requested","native_force_open_requested","native_open_now_requested"};
                after=Word(entity+4);waits=request==0&&DoorWaitsForZone(after);
                // The helper answers 1 for a door without an opening animation and 0 for one that opens now: its flags say.
                state=(request==5?!(after&0x40):native==1)?requested[request]:"native_request_refused";
            }
        }
    }
    AcquireSRWLockExclusive(&lock);
    openAttempt.report.state=state;openAttempt.report.before=before;openAttempt.report.after=after;
    openAttempt.report.result=native;openAttempt.report.distance=distance;
    ReleaseSRWLockExclusive(&lock);
    AIMP_INFO("door open: entity=%08X state=%s distance=%.3f before=%08X after=%08X AL=%u%s",entity,state,distance,before,after,native,
        waits?" (it waits for the zone behind it; its own update opens it then)":"");
    return result;
}
// Diagnostics for trigger_phase.h: passes seen per kind, and for immediate
// triggers the engine call site that fired 530820.
std::atomic<unsigned> phaseCounts[5]{};
std::atomic<unsigned> immediateLogged{0};
// 530820 calls 52CE20(4) from 5308FB with a fixed frame (EBP = slot + 0x30), so
// its own return address sits 0x34 above ours. Verified against our return
// address first; 0 when the caller is anything else.
uintptr_t ImmediateTriggerCaller(void* const* slot){
    uintptr_t returned=0,caller=0;
    if(!Copy(reinterpret_cast<uintptr_t>(slot),&returned,4)||returned!=base+0x530900)return 0;
    if(!Copy(reinterpret_cast<uintptr_t>(slot)+0x34,&caller,4)||caller<base||caller-base>0x2000000)return 0;
    return caller-base;
}
void NoteTriggerPhase(trigger_phase::Phase phase,unsigned mode,const trigger_phase::Queues& queues,void* const* slot,bool deferred){
    const auto index=static_cast<unsigned>(phase);if(index<5)++phaseCounts[index];
    if(phase==trigger_phase::Phase::Frame||phase==trigger_phase::Phase::Inactive)return;
    if(phase!=trigger_phase::Phase::Immediate){
        if(phaseCounts[index].load()==1)AIMP_INFO("trigger phase: first %s pass mode=%u savedQueues=%u current=%08X pause=%08X; deferred native phases run in it",
            trigger_phase::Name(phase),mode,queues.saved,queues.current,queues.pause);
        return;
    }
    const auto n=++immediateLogged;
    if(n<=16||!(n&255))AIMP_INFO("trigger phase: immediate trigger pass #%u mode=%u savedQueues=%u temporary=%08X frames=%u firedFromRva=%06X; deferred native phases %s",
        n,mode,queues.saved,queues.current,phaseCounts[static_cast<unsigned>(trigger_phase::Phase::Frame)].load(),
        static_cast<unsigned>(ImmediateTriggerCaller(slot)),deferred?"wait for the frame pass":"RUN in the temporary queue");
}
void __fastcall ProcessTriggers(void* manager,void*,unsigned mode){
    originalProcess(manager,mode);
    auto* sourceCritical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(sourceCritical);
    RetireUiSources();
    const auto queues=trigger_phase::ReadQueues(reinterpret_cast<uintptr_t>(manager),[](uintptr_t at,uint32_t* out){return Copy(at,out,4);});
    LeaveCriticalSection(sourceCritical);
    const auto phase=trigger_phase::Classify(mode,queues);
    const bool deferred=!trigger_phase::RunsDeferredWork(phase);
    NoteTriggerPhase(phase,mode,queues,reinterpret_cast<void* const*>(_AddressOfReturnAddress()),deferred);
    // Everything below may schedule triggers into the current queue. Inside an
    // immediate trigger (530820) that queue is destroyed when the call returns,
    // so the work waits on our side for the frame pass (trigger_phase.h).
    if(deferred)return;
    // Co-op pause: a queued open/close of the native pause menu runs on the game thread
    // (frame or pause pass; net/pause_sync.h, game/pause_native.h).
    PauseNativeTriggerPhase(base);RunningScreensPhase(base);
    NpcHearingTriggerPhase(base,manager,mode);
    NpcVoiceTriggerPhase(base,manager,mode);
    StoryTriggersPhase(base,manager,mode);
    LiftRidesPhase(base,manager,mode);
    SceneRelayPhase(base,manager,mode);
    BeatRelayPhase(base,manager,mode);NpcHeldPhase(base,manager,mode);
    MovieRelayPhase(base,manager,mode);
    RewireRelayPhase(base,manager,mode);
    ContainerDoorsPhase(base,manager,mode);EndingPhase(base,manager,mode);OwnDeathPhase(base,manager,mode);DeviceScreensPhase(base,manager,mode);
    VentAmbushPhase(base,manager,mode);
    DeviceInUsePhase(base,manager,mode);
    GiveItemPhase(base,manager,mode);
    SharedRecordingsPhase();
    ObjectiveMirrorPhase(base,manager,mode);
    FullPlayerEquipmentPhase(base,manager,mode);
    PickupNativePhase(base,manager,mode);
    ToolNativePhase(base,manager,mode);
    AccessNativePhase(base,manager,mode);
    PlayerHidingNativePhase(base,manager,mode);CopyHiddenPhase(base,manager,mode);CopyWoundPhase(base,manager,mode);
    if(phase==trigger_phase::Phase::Frame)OwnActsPhase(base,manager,mode);   // the friend's throws and shots its copy did not do (game/own_acts.h)
    FullPlayerTorchPhase(base,manager,mode);
    if(phase==trigger_phase::Phase::Frame)OwnEquipmentPhase(base,manager,mode);   // the own light and an item slot left empty
    FullPlayerProtectionPhase(base,manager,mode);
    FullPlayerTraversalPhase(base,manager,mode);
    if(phase==trigger_phase::Phase::Frame)CopyItemLookPhase(base,manager,mode);
    // A hidden local player runs no input update: keep its State and equipment source alive.
    FullPlayerSourceHiddenPhase(base,manager,mode);
    AuthoredAlienTriggerPhase(manager,mode,base,assignHandle,assignTrigger,makeCallback);
    SessionGuardsTriggerPhase(base,manager,mode);
    if(phase==trigger_phase::Phase::Frame)PlayerSwapPhase(base,manager,mode);
    NpcWeaponRelayTriggerPhase(base,manager,mode);
    // A host's fresh checkpoint image (rejoin): only the frame's own pass, never
    // the pause menu's, so the serializer sees the world as 532040 does.
    if(phase==trigger_phase::Phase::Frame)FreshCheckpointPhase(base,manager,mode);
    // Twin item levers (twin_items.h): own-player grant/select/use/throw, Frame pass only.
    if(phase==trigger_phase::Phase::Frame&&twin::Active())TwinItemsPhase(base,manager,mode);
    // The joining client's arrival beside the host: the host's standing trail and, while a client
    // joins its running world, the navmesh point it is sent (game/join_arrival.h).
    if(phase==trigger_phase::Phase::Frame)JoinArrivalHostPhase(base);
    // A player that is down: hide, watch, return beside the partner (game/spectate.h).
    if(phase==trigger_phase::Phase::Frame)SpectatePhase(base,manager,mode);
    // What a kill leaves behind when nobody dies of it (game/after_kill.h).
    if(phase==trigger_phase::Phase::Frame)AfterKillPhase(base,manager,mode);
    // This player burns and stands in no fire (game/burning.h).
    if(phase==trigger_phase::Phase::Frame)BurningPhase(base,manager,mode);
    // The host's aggressive Joes have red eyes here too (game/npc_eyes.h).
    if(phase==trigger_phase::Phase::Frame)NpcEyesPhase(base,manager);
    // What a player marked for both (net/ping.h).
    if(phase==trigger_phase::Phase::Frame)PingPhase(base,manager,mode);
    // The help keys: to the partner, through walls, back to a safe place (game/player_keys.h).
    if(phase==trigger_phase::Phase::Frame)PlayerKeysPhase(base,manager,mode);
    AcquireSRWLockExclusive(&lock);
    const bool pending=openAttempt.pending;const auto attempt=openAttempt;
    if(pending&&mode!=1&&mode!=2)applying=true;
    ReleaseSRWLockExclusive(&lock);
    if(!pending || mode==1 || mode==2)return;
    // Same lock used by process_triggers and the callback factory. Reacquire
    // after the original phase has finished; never hold our SRW lock across it.
    auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
    EnterCriticalSection(critical);
    const auto entity=attempt.report.entity;
    const auto pool=Word(base+0x134EF3C);
    DoorPathSnapshot resolved;
    if(CharacterSpawnGeneration()==attempt.generation && pool && Word(pool+4) && Word(base+0x134EF40)==reinterpret_cast<uintptr_t>(manager) &&
       static_cast<LONG>(attempt.until-GetTickCount())>0 &&
       ResolveCurrentDoor(attempt.generation,attempt.path,resolved)&&resolved.entity==entity&&resolved.allocation==attempt.allocation&&
       Word(attempt.allocation+0xC)==entity && Word(entity)==base+0xDE04F0 &&
       SamePath(entity,attempt.path) && AttemptPlayer(attempt)){
        unsigned handle=0,message=0,empty=0;
        assignHandle(&handle,&attempt.allocation);
        // Native factory used by entity initialization (527700): callback
        // context 0x4000000, no payload. It owns its target and uses manager time.
        // No synthetic struct, stale TriggerInfo, or raw door state writes.
        makeCallback(manager,&message,&handle,0x4000000,0,nullptr);
        if(message){
            ProcessDoorVisit(reinterpret_cast<void*>(entity),&handle,&message,0);
            assignTrigger(&message,&empty);
        }
        assignHandle(&handle,&empty);
    }
    LeaveCriticalSection(critical);
    AcquireSRWLockExclusive(&lock);applying=false;ReleaseSRWLockExclusive(&lock);
}
void CaptureLocalOpen(uint32_t generation,int index,uint32_t entity,bool force);
bool Predictable(uint32_t generation,int index,uint32_t entity);
void NoteAsk(int index,uint32_t entity);
template<unsigned N> unsigned __fastcall Request(void* subject,void*,void* handle,void* trigger) {
    const int index=ObserveDoor(reinterpret_cast<uintptr_t>(handle));
    // Native replica submissions call the original handler below on the owned
    // trigger phase. Client-local requests cannot compete after host handshake.
    // The pre-load client gate also covers startup before the first handshake.
    if(index>=0&&!DoorChannelAllowsNativeRequest(CharacterSpawnGeneration())){
        if constexpr(N==0){
            // An ordinary unlocked door opens for its user at once, as in retail; the host hears of it and follows (HelperGate).
            {const auto generation=CharacterSpawnGeneration();const auto allocation=Word(reinterpret_cast<uintptr_t>(handle)),entity=allocation?Word(allocation+0xC):0;
             if(entity&&reinterpret_cast<uintptr_t>(subject)==entity+0x18)NoteAsk(index,entity);
             if(entity&&reinterpret_cast<uintptr_t>(subject)==entity+0x18&&Predictable(generation,index,entity)){
                const auto result=original[0](subject,handle,trigger);
                // It waits for the zone behind it: the host's may begin meanwhile.
                if(DoorWaitsForZone(Word(entity+4)))CaptureLocalOpen(generation,index,entity,false);
                return result;}}
            auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(critical);
            const auto generation=CharacterSpawnGeneration(),player=NativePlayer();DoorPathSnapshot door;uint32_t captured=0;
            bool panel=false;
            if((panel=ConsumeUiSource(door_catalog::Paths()[index],reinterpret_cast<uintptr_t>(trigger),captured))&&
               player&&Word(player)==base+0xEF5D80&&Word(player+0x50)&&Word(player+0x7C8)&&(Word(player+0x33C)&0xffff)&&
               ResolveCurrentDoor(generation,door_catalog::Paths()[index],door)&&Word(reinterpret_cast<uintptr_t>(handle))==door.allocation&&
               reinterpret_cast<uintptr_t>(subject)==door.entity+0x18&&!(door.flags&0x30200)&&(door.flags&0x60)==0x40){
                float matrix[12]{},position[3]{};worldMatrix(reinterpret_cast<void*>(door.entity),matrix);
                const float target[]={matrix[3],matrix[7],matrix[11]};
                const float distance=Copy(player+0x70,position,sizeof(position))?Distance(target,position):-1;
                if(distance>=0&&distance<=8)DoorChannelCaptureRequest(generation,door_catalog::Paths()[index],false,captured);
            }else if(!panel){
                // Any other local request_open of a requestable door near the
                // friend (low vent use or trigger box, a mechanism's UseMechanism
                // whose UI ancestry did not survive): the host decides.
                const auto allocation=Word(reinterpret_cast<uintptr_t>(handle)),entity=allocation?Word(allocation+0xC):0;
                if(entity&&reinterpret_cast<uintptr_t>(subject)==entity+0x18)CaptureLocalOpen(generation,index,entity,false);
            }
            LeaveCriticalSection(critical);
        }
        return 0;
    }
    if(!Enabled())return original[N](subject,handle,trigger);
    auto e=Begin(N+1,reinterpret_cast<uintptr_t>(subject),reinterpret_cast<uintptr_t>(handle),
        reinterpret_cast<uintptr_t>(trigger),reinterpret_cast<uintptr_t>(_ReturnAddress()),0);
    const auto result=original[N](subject,handle,trigger);End(e,result&255);
    if constexpr(N==1){
        // Explicit diagnostic: duplicate ONE close in its original native call
        // context, after it has already reached closed/closing. No retained
        // handles, invented TriggerInfo, asynchronous calls, or network writes.
        auto again=Begin(6,reinterpret_cast<uintptr_t>(subject),reinterpret_cast<uintptr_t>(handle),
            reinterpret_cast<uintptr_t>(trigger),reinterpret_cast<uintptr_t>(_ReturnAddress()),0);
        const bool same=again.valid && again.path.count>1 && again.path.count==e.path.count &&
            again.path.ids==e.path.ids && again.entity==e.entity && again.allocation==e.allocation &&
            again.subject==again.entity+0x18 && Word(again.subject)==base+0xDE0138 && (again.before&0x20040);
        AcquireSRWLockExclusive(&lock);
        const bool replay=same && active && epoch==e.traceEpoch && echoClose && static_cast<LONG>(until-GetTickCount())>0;
        if(replay)echoClose=false;
        ReleaseSRWLockExclusive(&lock);
        if(replay){const auto duplicate=original[N](subject,handle,trigger);End(again,duplicate&255);}
    }
    return result;
}
// Door root (proxy +40) to the local player's root; <0 unknown.
float LocalDistance(uint32_t entity){
    const auto player=NativePlayer();const auto proxy=Word(entity+0x28);float door[3]{},position[3]{};
    if(!player||!proxy||!Copy(proxy+0x40,door,sizeof(door))||!Copy(player+0x70,position,sizeof(position)))return -1;
    return Distance(door,position);
}
// A friend's own open of a requestable catalogued door (an automatic door it
// walks into, a low vent, a brace's force_open) goes to the host, which opens
// it if the copy is there; throttled per door.
uint32_t lastCapture[door_catalog::Capacity]{};
void CaptureLocalOpen(uint32_t generation,int index,uint32_t entity,bool force){
    if(index<0||!access_catalog::Requestable(unsigned(index)))return;
    uint32_t flags=0;if(!Copy(entity+4,&flags,4)||(flags&0x30000)||!(flags&0x40)||(!force&&(flags&0x200)))return;
    const float distance=LocalDistance(entity);if(distance<0||distance>access_catalog::LocalCaptureReachM)return;
    if(DoorChannelHostWantsOpen(generation,unsigned(index)))return;   // nothing to ask: the host's is open, this one is being opened
    const auto now=GetTickCount();if(now-lastCapture[index]<400)return;lastCapture[index]=now;
    // An occupant-less door's own open (flag 80000) arms the channel's bounded retry (net/door_retry.h).
    const bool retry=!force&&(flags&0x80000);
    if(DoorChannelCaptureRequest(generation,door_catalog::Paths()[index],false,now,force,retry)){++helperCaptured;
        AIMP_INFO("door gate: friend's own %s of door %d (%s, %.2f m) goes to the host",force?"force_open":"open",index,
            access_catalog::DoorKindName(access_catalog::KindOfDoor(unsigned(index))),distance);}
}
// The friend's own open of an ordinary door: unlocked on both machines as far as this one knows, and the friend at it.
bool Predictable(uint32_t generation,int index,uint32_t entity){
    if(index<0||!access_catalog::Requestable(unsigned(index))||!DoorChannelMayPredict(generation,unsigned(index)))return false;
    uint32_t flags=0;if(!Copy(entity+4,&flags,4)||(flags&0x30200)||!(flags&0x40))return false;
    const float distance=LocalDistance(entity);return distance>=0&&distance<=access_catalog::LocalCaptureReachM;
}
// Host: this iris wants to shut by itself and the friend is in its way (door_hold.h). Refused, its update asks again next frame.
door_hold::Hold irisHold[door_catalog::Capacity]{};
bool HeldForFriend(uint32_t generation,uint32_t entity){
    if(Word(entity)!=base+0xDE04F0||Word(entity+0x18)!=base+0xDE0138)return false;
    entity_path::Path path;if(!entity_path::Capture(entity,[](uintptr_t at,uint32_t* out){return Copy(at,out,4);},path))return false;
    const int index=door_catalog::Index(path);if(index<0||access_catalog::KindOfDoor(unsigned(index))!=access_catalog::DoorKind::Iris)return false;
    // Where the friend itself says it is, not its copy: that may hang behind.
    const auto friendNow=FullPlayerRemoteGetSnapshot();const auto proxy=Word(entity+0x28);float door[3]{};const auto now=GetTickCount();
    const bool inWay=friendNow.bound&&friendNow.received&&friendNow.generation==generation&&proxy&&Copy(proxy+0x40,door,sizeof(door))&&door_hold::InWay(door,friendNow.target);
    const auto since=irisHold[index].since;
    switch(door_hold::Tick(irisHold[index],inWay,now)){
    case door_hold::Step::Begin:++helperHeld;AIMP_INFO("door gate: iris %d stays open, the friend is in its way",index);return true;
    case door_hold::Step::Keep:return true;
    case door_hold::Step::End:AIMP_INFO("door gate: iris %d may shut, it was kept open for the friend for %u ms",index,now-since);return false;
    case door_hold::Step::Close:break;}
    return false;
}
// true = refuse this native aperture change.
bool HelperGate(void* self,bool open,uintptr_t caller){
    // Host or client: the auto logic's immediate close inside our own application of a
    // friend's open (an occupant-less flag-80000 door; see armAutoClose; E6EE0 tests flag 80000 at E705B: clear -> 539DC0 arm, set -> 539330 close returning to E70D4).
    if(!open&&caller==base+0xE70D4&&armAutoClose&&applyingPeer.load()&&applyingThread.load()==GetCurrentThreadId()){
        const auto op=applyingOperation.load();
        if(op==int(DoorOperation::Open)||op==int(DoorOperation::ForceOpen)||op==int(DoorOperation::OpenNow)){immediateCloseRefused.store(true);return true;}
    }
    const auto generation=CharacterSpawnGeneration();
    const auto entity=uint32_t(reinterpret_cast<uintptr_t>(self))-4;
    // Only what the door does by itself: its update (E6D20, returns to E6E6A) and its auto logic (E6EE0). A close the story asks for goes through.
    if(!open&&generation&&(caller==base+0xE6E6A||caller==base+0xE70D4)&&DoorChannelAllowsNativeRequest(generation))return HeldForFriend(generation,entity);
    if(!generation||DoorChannelAllowsNativeRequest(generation))return false;
    if(Word(entity)!=base+0xDE04F0||Word(entity+0x18)!=base+0xDE0138)return false;
    if(applyingThread.load()==GetCurrentThreadId()){
        const auto op=applyingOperation.load();
        if(open?(op==int(DoorOperation::Open)||op==int(DoorOperation::ForceOpen)):op==int(DoorOperation::Close))return false;
    }
    entity_path::Path path;if(!entity_path::Capture(entity,[](uintptr_t at,uint32_t* out){return Copy(at,out,4);},path))return false;
    const int index=door_catalog::Index(path);if(index<0)return false;
    if(open)NoteAsk(index,entity);
    // The host's door is open: this one may open whenever its own logic gets to it. A door that waited for the zone behind
    // it is opened by its update (E6D20, returns to E6DBD), outside our application; refused, it stayed shut for good
    // (door 59 of the upper hospital, 39 s and again after the rejoin).
    if(open&&DoorChannelHostWantsOpen(generation,unsigned(index))){++helperFollowed;
        AIMP_INFO("door gate: door %d opens here by its own %s, as the host's has",index,caller==base+0xE6DBD?"update (the zone behind it is there)":"logic");return false;}
    // Not a force_open: that is for locked doors, which only the host decides.
    if(open&&caller!=base+0xE8FAE&&Predictable(generation,index,entity)&&
       DoorChannelCaptureRequest(generation,door_catalog::Paths()[index],false,GetTickCount(),false,false,true)){
        AIMP_INFO("door gate: door %d opens here at once (%s, %.2f m); the host is told",index,access_catalog::DoorKindName(access_catalog::KindOfDoor(unsigned(index))),LocalDistance(entity));
        return false;}
    ++helperBlocked[open?0:1];
    if(open)CaptureLocalOpen(generation,index,entity,caller==base+0xE8FAE);
    return true;
}
bool __fastcall OpenHelper(void* self,void*,void* handle,void* trigger){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    return HelperGate(self,true,caller)?false:originalOpenHelper(self,handle,trigger);
}
bool __fastcall CloseHelper(void* self,void*,void* handle,void* trigger){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    return HelperGate(self,false,caller)?false:originalCloseHelper(self,handle,trigger);
}
// Client: how long a door kept the friend waiting, from the first time its own game wanted it open (its sensor, a use, the wait for
// the zone behind it) to the moment it begins to move, whoever moved it. The number a player feels.
uint32_t askedAt[door_catalog::Capacity]{};
std::atomic<uint32_t> startCount{0},startLast{0},startMax{0},startSlow{0};std::atomic<int> startDoor{-1};
void NoteAsk(int index,uint32_t entity){
    if(index<0)return;const auto now=GetTickCount();if(askedAt[index]&&now-askedAt[index]<15000)return;
    const auto generation=CharacterSpawnGeneration();if(!generation||DoorChannelAllowsNativeRequest(generation))return;
    uint32_t flags=0;if(!Copy(entity+4,&flags,4)||(flags&0x30200)||!(flags&0x40))return;
    const float distance=LocalDistance(entity);if(distance<0||distance>access_catalog::LocalCaptureReachM)return;
    askedAt[index]=now|1;
}
void NoteStart(int index){
    if(index<0||!askedAt[index])return;const auto waited=uint32_t((std::max)(0,int32_t(GetTickCount()-askedAt[index])));askedAt[index]=0;
    if(waited>=15000)return;   // the friend asked, went away, and the door opened for another reason
    startCount.fetch_add(1);startLast.store(waited);startDoor.store(index);if(waited>startMax.load())startMax.store(waited);
    if(waited>200){startSlow.fetch_add(1);AIMP_INFO("door gate: door %d began to open %u ms after the friend wanted it",index,waited);}
}
using DispatchFn=unsigned (__thiscall*)(void*,void*,void*,void*,void*);
DispatchFn dispatch=nullptr;
unsigned __fastcall Dispatch(void* subject,void*,void* method,void* result,void* handle,void* trigger) {
    if(!Enabled())return dispatch(subject,method,result,handle,trigger);
    auto e=Begin(0,reinterpret_cast<uintptr_t>(subject),reinterpret_cast<uintptr_t>(handle),
        reinterpret_cast<uintptr_t>(trigger),reinterpret_cast<uintptr_t>(_ReturnAddress()),Word(reinterpret_cast<uintptr_t>(method)));
    const auto native=dispatch(subject,method,result,handle,trigger);End(e,native&255);return native;
}
using FlagsFn=void (__thiscall*)(void*,void*,void*,unsigned,unsigned);
FlagsFn flags=nullptr;
void __fastcall Flags(void* subject,void*,void* handle,void* trigger,unsigned mask,unsigned set) {
    if(!NpcLifecycleNativeAllowFlags(reinterpret_cast<uintptr_t>(subject),reinterpret_cast<uintptr_t>(handle),
        reinterpret_cast<uintptr_t>(trigger),mask,set))return;
    if(!AlienLifecycleNativeAllowFlags(reinterpret_cast<uintptr_t>(subject),reinterpret_cast<uintptr_t>(handle),
        reinterpret_cast<uintptr_t>(trigger),mask,set))return;
    const auto allocation=(mask&0x70260)?Word(reinterpret_cast<uintptr_t>(handle)):0;
    const auto entity=allocation?Word(allocation+0xC):0;
    const bool concrete=(mask&0x30260)&&entity&&Word(entity+0x18)==base+0xDE0138;
    const bool capture=concrete&&Enabled();
    Event e{};if(capture)e=Begin(5,reinterpret_cast<uintptr_t>(subject),reinterpret_cast<uintptr_t>(handle),
        reinterpret_cast<uintptr_t>(trigger),reinterpret_cast<uintptr_t>(_ReturnAddress()),mask);
    flags(subject,handle,trigger,mask,set);
    const int door=concrete?ObserveDoor(reinterpret_cast<uintptr_t>(handle)):-1;
    if(door>=0&&(mask&0x10000)&&set)NoteStart(door);
    if((mask&0x40000)&&set&&entity&&Word(entity+0x18)==base+0xDE0138)NoteAsk(ObserveDoor(reinterpret_cast<uintptr_t>(handle)),entity);
    if(capture)End(e,set);
    if(entity && (mask&0x60) && set){AcquireSRWLockExclusive(&lock);
        if(entity==openAttempt.report.entity && allocation==openAttempt.allocation){
            if(mask&0x20)openAttempt.report.opened=true;
            if(mask&0x40)openAttempt.report.closed=true;
        }
        ReleaseSRWLockExclusive(&lock);}
}
bool Entry(uintptr_t rva,uintptr_t seh,bool frame) {
    unsigned char expected[10]={0x55,0x8B,0xEC,0x6A,0xFF,0x68};
    const auto value=static_cast<unsigned>(base+seh);
    if(frame)memcpy(expected+6,&value,4);
    else {expected[0]=0x6A;expected[1]=0xFF;expected[2]=0x68;memcpy(expected+3,&value,4);}
    unsigned char actual[10]{};const auto n=frame?10:7;
    return Copy(base+rva,actual,n)&&!memcmp(actual,expected,n);
}
}
void DoorTraceInstall(){
    if(installed)return;base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    const uintptr_t rvas[]={0xE8B00,0xE8C10,0xE8D10,0xE8E10};
    for(auto r:rvas)if(!Entry(r,0xD22318,false)){AIMP_WARN("door trace: request signature mismatch");return;}
    if(!Entry(0x515D10,0xD35D40,true)||!Entry(0x537670,0xD37D90,true)||!Entry(0xE6EE0,0xD22000,false)||!Entry(0xE6D20,0xD21FD0,false)){AIMP_WARN("door trace: dispatch/flags signature mismatch");return;}
    // Full getter prefix including the parent-allocation test; retail x86 only.
    const unsigned char matrixExpected[]={0x55,0x8B,0xEC,0x8B,0x41,0x08,0x56,0x8D,0x71,0x08,0x85,0xC0,0x75,0x73};
    unsigned char matrixCode[sizeof(matrixExpected)]{};
    if(!Copy(base+0x4C2900,matrixCode,sizeof(matrixCode))||memcmp(matrixCode,matrixExpected,sizeof(matrixExpected)))return;
    worldMatrix=reinterpret_cast<MatrixFn>(base+0x4C2900);
    if(!Entry(0x52CE20,0xD371B0,true)||!Entry(0x526FF0,0xD36A2F,true))return;
    const unsigned char assignExpected[]={0x56,0x57,0x8B,0x7C,0x24,0x0C,0x8B,0xF1,0x3B,0xFE};
    unsigned char assignCode[sizeof(assignExpected)]{};
    if(!Copy(base+0xAA130,assignCode,sizeof(assignCode))||memcmp(assignCode,assignExpected,sizeof(assignExpected)))return;
    assignHandle=reinterpret_cast<AssignFn>(base+0x673C0);
    const unsigned char handleExpected[]={0x55,0x8B,0x6C,0x24,0x08,0x56,0x8B,0xF1,0x3B,0xEE,0x74};
    unsigned char handleCode[sizeof(handleExpected)]{};
    if(!Copy(base+0x673C0,handleCode,sizeof(handleCode))||memcmp(handleCode,handleExpected,sizeof(handleExpected)))return;
    assignTrigger=reinterpret_cast<AssignFn>(base+0xAA130);
    makeCallback=reinterpret_cast<CallbackFn>(base+0x526FF0);
    const unsigned char uiExpected[]={0x55,0x8B,0xEC,0xDD,0x45,0x10,0x8B,0x45,0x0C,0x8B,0x55,0x08};
    unsigned char uiCode[sizeof(uiExpected)]{};
    if(!Copy(base+0x4D24F0,uiCode,sizeof(uiCode))||memcmp(uiCode,uiExpected,sizeof(uiExpected)))return;
    void* detours[]={reinterpret_cast<void*>(&Request<0>),reinterpret_cast<void*>(&Request<1>),reinterpret_cast<void*>(&Request<2>),reinterpret_cast<void*>(&Request<3>)};
    bool ok=true;
    for(unsigned i=0;i<4;++i)ok=HookFunction(reinterpret_cast<void*>(base+rvas[i]),detours[i],reinterpret_cast<void**>(&original[i]))&&ok;
    ok=HookFunction(reinterpret_cast<void*>(base+0x515D10),reinterpret_cast<void*>(&Dispatch),reinterpret_cast<void**>(&dispatch))&&ok;
    ok=HookFunction(reinterpret_cast<void*>(base+0x537670),reinterpret_cast<void*>(&Flags),reinterpret_cast<void**>(&flags))&&ok;
    ok=HookFunction(reinterpret_cast<void*>(base+0x52CE20),reinterpret_cast<void*>(&ProcessTriggers),reinterpret_cast<void**>(&originalProcess))&&ok;
    ok=HookFunction(reinterpret_cast<void*>(base+0x4D24F0),reinterpret_cast<void*>(&UiStart),reinterpret_cast<void**>(&originalUiStart))&&ok;
    // Door aperture helpers (client door gate) and force_open (a friend's brace
    // or floor vent request, applied by the host).
    if(Entry(0x538F60,0xD37DC8,true)&&Entry(0x539330,0xD37DC8,true)&&Entry(0xE8F20,0xD22318,false)){
        forceOpen=reinterpret_cast<RequestFn>(base+0xE8F20);
        // Auto-close timer arm (thiscall, ecx unused; handle*, trigger, arm; ret C).
        if(Entry(0x539DC0,0xD37E88,true))armAutoClose=reinterpret_cast<ArmCloseFn>(base+0x539DC0);
        else AIMP_WARN("door trace: auto-close arm signature mismatch; a friend's open of an occupant-less vent stays refused");
        ok=HookFunction(reinterpret_cast<void*>(base+0x538F60),reinterpret_cast<void*>(&OpenHelper),reinterpret_cast<void**>(&originalOpenHelper))&&ok;
        ok=HookFunction(reinterpret_cast<void*>(base+0x539330),reinterpret_cast<void*>(&CloseHelper),reinterpret_cast<void**>(&originalCloseHelper))&&ok;
    }else AIMP_WARN("door trace: aperture helper signature mismatch; client door gate covers request handlers only");
    installed=ok;NpcLifecycleNativeSetFlagsHook(installed);
    if(installed){PickupNativeInstall(base);ToolNativeInstall(base);AccessNativeInstall(base);RewireRelayInstall(base);DeviceInUseInstall(base);PromptMarkInstall(base);VentAmbushInstall(base);AlienLifecycleNativeInstall();PlayerHidingNativeInstall();NpcLifecycleNativeInstall();SecondAlienInstall(base);}
    AIMP_INFO("door trace: installed=%d; opt-in capture; duplicate-close diagnostic requires explicit arm",ok);
}
bool DoorTraceBegin(bool echo){
    AcquireSRWLockExclusive(&lock);
    if(!installed || active){ReleaseSRWLockExclusive(&lock);return false;}
    count=0;dropped=0;++epoch;until=GetTickCount()+120000;active=true;echoClose=echo;
    ReleaseSRWLockExclusive(&lock);return true;
}
bool DoorTraceEnd(){
    // Present/mailbox owner is the only caller. Stop producers before file I/O.
    AcquireSRWLockExclusive(&lock);active=false;const auto n=count,lost=dropped,id=epoch;ReleaseSRWLockExclusive(&lock);
    const auto path=ModuleDir()+"\\aimp-agent\\door-trace.jsonl";const auto temporary=path+".tmp";
    FILE* file=nullptr;fopen_s(&file,temporary.c_str(),"wb");if(!file)return false;
    fprintf(file,"{\"schema\":1,\"pid\":%lu,\"epoch\":%u,\"events\":%u,\"dropped\":%u,\"imageBase\":%u}\n",GetCurrentProcessId(),id,n,lost,static_cast<unsigned>(base));
    for(unsigned i=0;i<n;++i){const auto& e=events[i];
        fprintf(file,"{\"tick\":%lu,\"thread\":%lu,\"kind\":%u,\"callerRva\":%u,\"subject\":%u,\"allocation\":%u,\"entity\":%u,\"trigger\":%u,\"argument\":%u,\"result\":%u,\"before\":%u,\"after\":%u,\"valid\":%u,\"words\":[",e.tick,e.thread,e.kind,e.caller,e.subject,e.allocation,e.entity,e.trigger,e.argument,e.result,e.before,e.after,e.valid);
        for(unsigned j=0;j<_countof(e.words);++j)fprintf(file,"%s%u",j?",":"",e.words[j]);fprintf(file,"],\"path\":[");
        for(unsigned j=0;j<e.path.count;++j)fprintf(file,"%s%u",j?",":"",e.path.ids[j]);fprintf(file,"]}\n");
    }
    const bool written=ferror(file)==0;const bool closed=fclose(file)==0;
    if(!written || !closed || !MoveFileExA(temporary.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING)){
        DeleteFileA(temporary.c_str());AIMP_WARN("door trace: report write failed");return false;
    }
    AIMP_INFO("door trace: epoch=%u events=%u dropped=%u saved %s",id,n,lost,path.c_str());return true;
}
void DoorTracePoll(){AcquireSRWLockShared(&lock);const bool expired=active && static_cast<LONG>(until-GetTickCount())<=0;ReleaseSRWLockShared(&lock);if(expired)DoorTraceEnd();}
const char* DoorOpenNearest(uint32_t generation,uintptr_t player,bool close){
    if(!installed || !generation || !player || NativePlayer()!=player)return "no_live_player_or_hooks";
    float position[3];if(!Copy(player+0x70,position,sizeof(position)))return "unreadable_player";
    AcquireSRWLockExclusive(&lock);
    if(openAttempt.pending || applying){ReleaseSRWLockExclusive(&lock);return "open_already_pending";}
    OpenAttempt selected;float best=1e10f;
    for(unsigned i=0;i<door_catalog::Count();++i){const auto& path=door_catalog::Paths()[i];DoorPathSnapshot e;
        if(!ResolveCurrentDoor(generation,path,e))continue;
        const auto proxy=Word(e.entity+0x28);float candidate[3];
        if(!proxy || !Copy(proxy+0x40,candidate,sizeof(candidate)))continue;
        const auto distance=Distance(position,candidate);if(distance<0 || distance>=best)continue;
        best=distance;selected.report.entity=e.entity;selected.path=path;selected.allocation=e.allocation;
    }
    if(!selected.report.entity || best>8){ReleaseSRWLockExclusive(&lock);return "no_observed_door_within_8m";}
    selected.player=player;selected.playerId=player?Word(player+0x50):0;selected.playerLink=player?Word(player+0x7C8):0;
    selected.report.distance=best;selected.report.before=Word(selected.report.entity+4);selected.generation=generation;selected.report.close=close;
    selected.report.operation=close?DoorOperation::Close:DoorOperation::Open;
    selected.report.state="queued_for_trigger_phase";selected.pending=true;selected.until=GetTickCount()+10000;
    openAttempt=selected;active=true;echoClose=false;until=GetTickCount()+30000;
    ReleaseSRWLockExclusive(&lock);
    AIMP_INFO("door open: queued nearest observed entity=%08X distance=%.3fm; 10s callback deadline",selected.report.entity,best);
    return "queued";
}
static const char* RequestOperation(uint32_t generation,uintptr_t player,const entity_path::Path& path,DoorOperation operation,
    uint32_t expectedEntity=0,uint32_t expectedAllocation=0,uint64_t peer=0,uint64_t playerEpoch=0,
    uint64_t admissionLease=0,uint64_t transaction=0,uint32_t expectedFlags=0,uint32_t sourceDeadline=0,uint64_t worldLease=0){
    const auto index=door_catalog::Index(path);
    if(!installed || !generation || generation!=CharacterSpawnGeneration() ||
       (worldLease?(!expectedEntity||!expectedAllocation||peer||!DoorChannelWorldApplyActive(worldLease,generation)):(!player||(!peer&&NativePlayer()!=player))) || index<0 || unsigned(operation)>5||
       (operation==DoorOperation::ForceOpen&&(!peer||!forceOpen))||(operation==DoorOperation::OpenNow&&(!worldLease||!originalOpenHelper))||
       // A peer deadline lies inside the requester's movement lease (250 ms at
       // 20+ fps on both ends; at most frame_window::kLeaseMaxMs).
       (peer&&((operation!=DoorOperation::Open&&operation!=DoorOperation::ForceOpen)||int32_t(sourceDeadline-GetTickCount())<=0||uint32_t(sourceDeadline-GetTickCount())>frame_window::kLeaseMaxMs||!transaction||!DoorChannelPeerRequestActive(admissionLease,generation))))return "invalid_context_or_path";
    AcquireSRWLockExclusive(&lock);
    if(openAttempt.pending || applying){ReleaseSRWLockExclusive(&lock);return "open_already_pending";}
    OpenAttempt selected;
    DoorPathSnapshot e;
    if(!ResolveCurrentDoor(generation,path,e)){ReleaseSRWLockExclusive(&lock);return "unresolved_authored_path";}
    if((expectedEntity&&expectedEntity!=e.entity)||(expectedAllocation&&expectedAllocation!=e.allocation)){
        ReleaseSRWLockExclusive(&lock);return "native_binding_changed";
    }
    selected.report.entity=e.entity;selected.path=path;selected.allocation=e.allocation;
    if(!selected.report.entity){ReleaseSRWLockExclusive(&lock);return "unresolved_authored_path";}
    selected.player=player;selected.playerId=player?Word(player+0x50):0;selected.playerLink=player?Word(player+0x7C8):0;
    selected.peer=peer;selected.playerEpoch=playerEpoch;selected.admissionLease=admissionLease;selected.expectedFlags=expectedFlags;selected.worldLease=worldLease;
    selected.report.transaction=transaction;
    selected.report.before=Word(selected.report.entity+4);selected.generation=generation;
    if(peer&&!AttemptPlayer(selected)){ReleaseSRWLockExclusive(&lock);return "peer_native_lifetime_changed";}
    selected.report.operation=operation;selected.report.close=operation==DoorOperation::Close;
    selected.report.state="queued_for_trigger_phase";selected.pending=true;selected.until=peer?sourceDeadline:GetTickCount()+10000;
    openAttempt=selected;active=true;echoClose=false;until=GetTickCount()+30000;
    ReleaseSRWLockExclusive(&lock);return "queued";
}
const char* DoorRequestPath(uint32_t generation,uintptr_t player,const entity_path::Path& path,bool close){
    return RequestOperation(generation,player,path,close?DoorOperation::Close:DoorOperation::Open);
}
bool DoorNativeReferencesIdle(){return uiSourceReferences.load(std::memory_order_acquire)==0;}
bool DoorNativeReferencesRecover(){
    if(!base)return false;auto* critical=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(critical);
    const auto generation=CharacterSpawnGeneration();const auto pool=Word(base+0x134EF3C);
    for(auto& source:uiSources)if(source.message&&(source.generation!=generation||!source.pool||source.pool!=pool)){
        source={};uiSourceReferences.fetch_sub(1,std::memory_order_release);}
    uiSourceReferenceFailed.store(false,std::memory_order_release);LeaveCriticalSection(critical);return true;}
bool DoorNativeReferencesFailed(){return uiSourceReferenceFailed.load(std::memory_order_acquire);}
void DoorRetireUseSources(){retireUiSources.store(true,std::memory_order_release);}
bool DoorCancelPending(){
    DoorRetireUseSources();
    AcquireSRWLockExclusive(&lock);
    const bool canCancel=!applying;
    // Retire queued intent even when a trigger phase has claimed it. That phase
    // may still fail validation before ProcessDoorVisit, so leaving pending=true
    // could execute an old command on a later phase after Session has stopped.
    // An already executing native call still requires the caller's drain barrier.
    if(openAttempt.pending){openAttempt.pending=false;openAttempt.report.state=canCancel?"cancelled":"cancel_pending_native_completion";}
    ReleaseSRWLockExclusive(&lock);return canCancel&&DoorNativeReferencesIdle();
}
bool DoorPathFlags(const entity_path::Path& path,uint32_t& flags){
    DoorPathSnapshot snapshot;const bool valid=DoorPathRead(path,snapshot);flags=snapshot.flags;return valid;
}
bool DoorPathRead(const entity_path::Path& path,DoorPathSnapshot& out){
    // Resolve from the current map every time; callback timing and a previous
    // generation's still-readable allocation never establish present ownership.
    return ResolveCurrentDoor(CharacterSpawnGeneration(),path,out);
}
unsigned DoorObservedCount(uint32_t generation){
    unsigned count=0;DoorPathSnapshot current;
    for(const auto& path:door_catalog::Paths())count+=ResolveCurrentDoor(generation,path,current);
    return generation==CharacterSpawnGeneration()?count:0;
}
const char* DoorApplyPath(uint32_t generation,const entity_path::Path& path,bool close){
    return DoorRequestPath(generation,NativePlayer(),path,close);
}
const char* DoorApplyOperation(uint32_t generation,const entity_path::Path& path,DoorOperation operation,
    uint32_t expectedEntity,uint32_t expectedAllocation){
    return RequestOperation(generation,NativePlayer(),path,operation,expectedEntity,expectedAllocation);
}
const char* DoorApplyAuthoritativeOperation(uint32_t generation,uint64_t lease,const entity_path::Path& path,DoorOperation operation,
    uint32_t entity,uint32_t allocation){
    return RequestOperation(generation,0,path,operation,entity,allocation,0,0,0,0,0,0,lease);
}
const char* DoorApplyPeerRequest(uint32_t generation,uint64_t peer,uint64_t playerEpoch,uint64_t admissionLease,
    uint64_t transaction,const entity_path::Path& path,bool close,uint32_t expectedEntity,uint32_t expectedAllocation,uint32_t expectedFlags,uint32_t sourceDeadline,bool force){
    FullPlayerNativeContext context;if(!FullPlayerCopyContext(context))return "peer_native_context_unavailable";
    return RequestOperation(generation,context.body,path,force?DoorOperation::ForceOpen:close?DoorOperation::Close:DoorOperation::Open,expectedEntity,expectedAllocation,
        peer,playerEpoch,admissionLease,transaction,expectedFlags,sourceDeadline);
}
unsigned DoorGateFollowed(){return helperFollowed.load();}
unsigned DoorGateHeld(){return helperHeld.load();}
bool DoorOwnPlayerInWay(uint32_t generation,const entity_path::Path& path){
    const int index=door_catalog::Index(path);DoorPathSnapshot door;
    if(index<0||access_catalog::KindOfDoor(unsigned(index))!=access_catalog::DoorKind::Iris||!ResolveCurrentDoor(generation,path,door))return false;
    const auto player=NativePlayer();const auto proxy=Word(door.entity+0x28);float at[3]{},own[3]{};
    return player&&proxy&&Copy(proxy+0x40,at,sizeof(at))&&Copy(player+0x70,own,sizeof(own))&&door_hold::InWay(at,own);
}
DoorStarts DoorStartsRead(){return {startCount.load(),startLast.load(),startMax.load(),startSlow.load(),startDoor.load()};}
float DoorDistanceTo(uint32_t entity,const float* point){
    const auto proxy=entity?Word(entity+0x28):0;float door[3]{};
    return point&&proxy&&Copy(proxy+0x40,door,sizeof(door))?Distance(door,point):-1;
}
void DoorGateCounters(unsigned& blockedOpens,unsigned& blockedCloses,unsigned& captured){
    blockedOpens=helperBlocked[0].load();blockedCloses=helperBlocked[1].load();captured=helperCaptured.load();
}
bool DoorRetryEligible(uint32_t generation,const entity_path::Path& path,uint32_t* flagsOut,float* distanceOut){
    // The same conditions CaptureLocalOpen sends a friend's own open under (the flag-80000 test was made
    // when the slot was armed).
    if(flagsOut)*flagsOut=0;if(distanceOut)*distanceOut=-1;
    const int index=door_catalog::Index(path);DoorPathSnapshot door;
    if(index<0||!access_catalog::Requestable(unsigned(index))||!generation||!ResolveCurrentDoor(generation,path,door))return false;
    const uint32_t flags=door.flags;
    const float distance=LocalDistance(door.entity);if(flagsOut)*flagsOut=flags;if(distanceOut)*distanceOut=distance;
    if((flags&0x30200)||!(flags&0x40))return false;
    return distance>=0&&distance<=access_catalog::LocalCaptureReachM;
}
bool DoorCancelRequest(uint64_t transaction){
    AcquireSRWLockExclusive(&lock);
    const bool own=transaction&&openAttempt.report.transaction==transaction;
    if(own&&openAttempt.pending){openAttempt.pending=false;openAttempt.report.state="cancelled_peer_request";}
    const bool done=!own||!applying;ReleaseSRWLockExclusive(&lock);return done;
}
DoorOpenSnapshot DoorOpenRead(uint32_t generation){
    AcquireSRWLockExclusive(&lock);
    if(openAttempt.generation && openAttempt.generation!=generation){openAttempt.pending=false;openAttempt.report.state="level_changed";}
    if(openAttempt.pending && static_cast<LONG>(openAttempt.until-GetTickCount())<=0){openAttempt.pending=false;openAttempt.report.state="timed_out";}
    DoorPathSnapshot current;
    const bool binding=openAttempt.report.entity&&generation==openAttempt.generation&&
        ResolveCurrentDoor(generation,openAttempt.path,current)&&current.entity==openAttempt.report.entity&&current.allocation==openAttempt.allocation;
    auto result=openAttempt.report;result.current=binding?current.flags:0;
    result.generation=openAttempt.generation;result.allocation=openAttempt.allocation;result.path=openAttempt.path;
    result.bindingValid=binding;result.pending=openAttempt.pending;result.applying=applying;
    result.referencesIdle=DoorNativeReferencesIdle();result.referencesFailed=DoorNativeReferencesFailed();
    ReleaseSRWLockExclusive(&lock);return result;
}
}
