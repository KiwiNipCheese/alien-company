#include "game/full_player_copy.h"
#include "game/holder_swing.h"
#include "game/native_event_relay.h"
#include "game/copy_minute.h"
#include "game/copy_hidden.h"
#include "game/full_player_retirement.h"
#include "game/full_player_death_retirement.h"
#include "game/full_player_catalog_lifetime.h"
#include "game/full_player_recognition.h"
#include "game/full_player_input.h"
#include "game/spectate_gate.h"
#include "game/screen_gate.h"
#include "game/player_keys_gate.h"
#include "game/full_player_input_phase.h"
#include "game/full_player_equipment.h"
#include "game/player_hiding_native.h"
#include "game/player_hiding_kill_native.h"
#include "game/full_player_identity.h"
#include "game/full_player_traversal.h"
#include "game/full_player_protection.h"
#include "game/full_player_heal.h"
#include "game/full_player_thrown.h"
#include "game/full_player_explosion.h"
#include "game/tool_native.h"
#include "game/pickup_native.h"
#include "game/door_trace.h"
#include "game/struggle_target.h"
#include "game/full_player_paired.h"
#include "game/full_player_audio.h"
#include "game/full_player_damage.h"
#include "game/full_player_death.h"
#include "game/full_player_ownership.h"
#include "game/character_spawn.h"
#include "game/npc_position_native.h"
#include "game/npc_paired_native.h"
#include "game/npc_replica_native.h"
#include "game/npc_lifecycle_native.h"
#include "game/alien_replica_native.h"
#include "game/alien_perception.h"
#include "game/native_health_sync.h"
#include "game/copy_drive.h"
#include "game/together.h"
#include "game/full_player_remote_policy.h"
#include "game/player_teleport.h"
#include "game/copy_smooth.h"
#include "game/copy_sight.h"
#include "game/copy_duck.h"
#include "game/copy_held.h"
#include "game/held_source.h"
#include "game/copy_hands.h"
#include "game/clone_pose.h"
#include "game/clone_sight.h"
#include "game/clone_physics.h"
#include "game/clone_walk.h"
#include "net/session_timeouts.h"
#include "net/joinable_policy.h"
#include "game/partner_leftovers.h"
#include "net/frame_window.h"
#include "core/hooks.h"
#include "core/log.h"
#include "core/config.h"
#include "core/twin_fault.h"
#include <windows.h>
#include <atomic>
#include <intrin.h>
#include <optional>

namespace aimp { namespace {
uintptr_t base=0;
using Recognition=uintptr_t(__thiscall*)(void*,uintptr_t);
using Construct=uintptr_t(__thiscall*)(void*);
using Register=uintptr_t(__thiscall*)(void*,uintptr_t,uint32_t);
using InventoryRelease=void(__thiscall*)(void*,uintptr_t);
using MeleeTarget=uintptr_t(__thiscall*)(void*);
using ServiceUpdate=void(__thiscall*)(void*);
ServiceUpdate originalUpdate=nullptr;
ServiceUpdate originalDeviceOff=nullptr,originalDeviceOn=nullptr;
std::atomic<unsigned> deviceCuts{0};
Recognition originalRecognition=nullptr,privateRecognition=nullptr;
Register originalRegister=nullptr;
InventoryRelease originalRelease=nullptr;
MeleeTarget originalMeleeTarget=nullptr;
void* inputBindOriginal=nullptr;
void* viewActiveOriginal=nullptr;
void* viewIdleOriginal=nullptr;
uintptr_t viewActiveContinue=0,viewIdleContinue=0;
bool installed=false;
std::atomic<bool> used{false};
uint32_t cloneId=0,pair[2]{},generation=0;
uintptr_t local=0,localLink=0,sharedInventory=0,sharedInputRoot=0;
uintptr_t localRecognition=0,localService=0;
std::atomic<uintptr_t> clone{0},recognition{0};
std::atomic<uintptr_t> retainedAimController{0}; // Exact bound scalar; never dereference after DEAD.
std::atomic<unsigned> binds{0},registrations{0},releases{0};
std::atomic<unsigned> meleeCuts{0},viewCuts{0};
thread_local bool inFactory=false;
DWORD nextReport=0;
SRWLOCK frameLock=SRWLOCK_INIT;
// Native input originals may execute outside the actor aim window.
FullPlayerInputPhaseGate privateInputPhase;
bool ReadAimRetirementTargets(FullPlayerAimRetirementTargets&,bool dead);
struct AimRetirementAccess {
    CRITICAL_SECTION* section=nullptr;bool held=false,aimHeld=false;
    std::optional<FullPlayerInputPhaseGate::Drain> inputDrain;
    explicit AimRetirementAccess(bool native=false,bool dead=false){
        // Destruction acquires native execution BEFORE aim exclusion. Never
        // wait for an aim phase while holding CATHODE or the copy frame lock.
        if(native&&base){section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);}
        FullPlayerAimRetirementTargets targets;
        if(native&&!ReadAimRetirementTargets(targets,dead)){FullPlayerAimRetirementRefused("native_retirement_targets_unreadable");return;}
        aimHeld=FullPlayerAimTryRetirementDrain(native?&targets:nullptr);
        if(aimHeld){
            inputDrain.emplace(privateInputPhase);held=inputDrain->held;
            if(!held)FullPlayerAimRetirementRefused("private_input_phase_busy");
            if(held&&native){FullPlayerAimRetirementTargets current;
                if(!ReadAimRetirementTargets(current,dead)||current!=targets){held=false;FullPlayerAimRetirementRefused("native_retirement_targets_changed");}}
            if(!held){inputDrain.reset();FullPlayerAimEndRetirementDrain();aimHeld=false;}
        }
    }
    ~AimRetirementAccess(){inputDrain.reset();if(aimHeld)FullPlayerAimEndRetirementDrain();if(section)LeaveCriticalSection(section);}
};
// Shared only across real private-input access. DEAD shutdown uses a try-only
// exclusive guard, so it never waits under the native CATHODE/death fences.
struct PrivateInputAccess:FullPlayerInputPhaseGate::Access {
    explicit PrivateInputAccess(bool enter=true,bool tryOnly=false):Access(privateInputPhase,enter,tryOnly){}
};
full_player_input::Frame latest{};
full_player_input::Consumer inputConsumer{}; // Owned by native update thread.
uint32_t inputConsumerLease=0;
std::atomic<uint32_t> nativeNeutralLease{0},nativeNeutralSerial{0},remoteBoundService{0},remoteBoundLink{0};
FullPlayerNeutralReceipt nativeNeutralReceipt{}; // Whole original-return receipt under frameLock.
full_player_input::Frame privatePresented{}; // Complete immutable record under frameLock.
full_player_input::Frame privateConsumed{};uint32_t privateConsumedAt=0; // The last applied one, kept while neutral; frameLock.
FullPlayerRemoteState localState{}; // Published only from the local native service.
FullPlayerTransitionJournal<> sourceTransitions;
std::atomic<uint32_t> sourceCompletedTransition{0};
std::atomic<uint32_t> sourceCaptureEpoch{1};
std::atomic<bool> sourceCaptureEnabled{true};
std::atomic<uintptr_t> lastSourceBody{0};
std::atomic<uint32_t> sourceTraversalRefreshes{0},sourceHiddenRefreshes{0},sourceProtectedRefreshes{0};
std::atomic<uint32_t> heldRefreshes{0},heldTimes{0},heldLongestMs{0},heldSince{0};      // held_source.h
// When this machine's own action service last captured the State (CaptureSource), refreshes excluded.
std::atomic<uint32_t> sourceNativeCaptureMs{0};
FullPlayerInputTransition remoteTransitions[64]{};
full_player_remote::EdgePacer edgePacer;full_player_remote::BusyHands busyHands;   // under frameLock
full_player_remote::Trail ownerTrail;      // under frameLock: where its owner went (full_player_remote_policy.h)
uint32_t ownerTrailMs=0;
full_player_remote::WalkIn walkIn;bool walkInWrote=false;   // input thread
unsigned remoteTransitionHead=0,remoteTransitionCount=0;
uint32_t remoteNativeSequence=0,remoteSnapshotSequence=0;
full_player_remote::Inbox remote;
FullPlayerRemoteSnapshot remoteSnapshot{};
void RemoteFailure(const char* why);
bool remoteSpawnQueued=false,remoteSpawnStarted=false,remoteRetireQueued=false;
full_player_remote::Departure departure;std::atomic<const char*> retireBlocker{""};   // PollRemote's thread
std::atomic<bool> twinBodyStays{false};   // FullPlayerCopyTwinStays: as a grab the engine never ends
std::atomic<bool> drainLetsGo{false};   // FullPlayerCopyLetGo; until the next copy is armed
uint32_t retireSince=0,goneSince=0;bool withdrawn=false,holdsForgotten=false,holdsLetGo=false;          // PollRemote's thread: joinable_policy.h
std::atomic<bool> equipmentRetirementRequested{false};
std::atomic<bool> remoteGameplayReady{true};std::atomic<uint32_t> remoteGameplaySince{0};      // since when, 0: not (held_source.h)
std::atomic<uint32_t> bootstrapInputGeneration{0};
DWORD remoteSpawnAt=0;
// Physics state belongs to the serialized original controller phase. Its token
// changes when admission retires, so an old correction cannot resume.
void MarkFinished(uintptr_t action){__try{*reinterpret_cast<volatile uint8_t*>(action+8)|=6;}__except(EXCEPTION_EXECUTE_HANDLER){}}
std::atomic<uint32_t> twinHeldUntil{0};   // twin only: the copy counts as held by an animation until then
std::atomic<bool> twinGrabStuck{false};   // twin only: a grab hold nobody and nothing ends
std::atomic<uint32_t> twinFall{0};        // twin only: 1 the copy is put deep below the world; else it falls, uncorrected, until this tick
std::atomic<bool> twinOneController{false},twinDestroy{false};   // twin only: as before 0.10.24; the engine destroys the copy's body
constexpr float kTwinFallM=400.f;constexpr uint32_t kTwinFallMs=20000,kTwinDriveMs=6000;
copy_held::Watch heldWatch,animationWatch;std::atomic<bool> grabOver{false};std::atomic<uint32_t> ownerPlays{0};   // copy_held.h; the watches are the physics phase's
struct RemotePhysics {
    uint32_t lease=0,link=0,service=0,correctionAt=0,lastCorrection=0,verificationTicks=0,pendingAt=0,flownAt=0;
    full_player_remote::HeldInputs held{};
    full_player_remote::UseOfItem use{};
    uint32_t verifyFailures=0; // Consecutive diverged post-reset readbacks (bounded retry).
    uint32_t gaveUp=0;         // corrections dropped since the last one that held (full_player_remote::CorrectionPauseMs)
    // A pinned controller unreadable: input is held meanwhile, only one that stays so fails. Root and capsule apart (>0.5 m): held, then placed anew.
    full_player_remote::Lasting unreadable{},blind{},apart{},hangs{};bool apartLong=false;
    uint32_t steppedAt=0,resumedAt=0;bool resumed=false;   // when this machine's world last ran on after standing still
    bool pinned=false,baseline=false,verifying=false,failed=false;
    full_player_remote::Controller controller{};
    uint8_t motion[14]{};uint32_t frozenAt=0;   // the motion type (+E8) of each shape when it was pinned; since when they are frozen
    full_player_remote::NeutralFence neutral{};
    full_player_remote::RestDrift rest{};
    FullPlayerNeutralReceipt selectedNeutral{};
    bool inputDrainAcquired=false,inputResetOverlap=false;
    float target[3]{};
    // Native relocations (lift rides, scripted teleports): one correction
    // outside the envelope per detected jump (full_player_remote_policy.h).
    full_player_remote::RelocationLease relocation{};full_player_remote::DesyncWatch desync{};
    float lastOwner[3]{},lastCopy[3]{};
    uint32_t lastOwnerSequence=0,lastOwnerMs=0,lastCopyMs=0;
    uint16_t lastTraversal=0; // owner's traversal cue serial (full_player_traversal.h)
    uint32_t traversalAt=0,traversalStillSince=0; // newest cue's arrival; owner's root still since
    bool traversalGranted=true;
    bool haveOwner=false,haveCopy=false;
    bool relaxed=false; // the queued/verifying correction is a relocation (outside the envelope)
    // Why the queued correction was wanted, for the log and the status (full_player_remote::Tally).
    full_player_remote::Mover owner{},own{};uint32_t ownerSequence=0,climbAt=0;bool climbs=false;float climbFrom[3]{};
    struct Cause {full_player_remote::Why why=full_player_remote::Why::No;float error=0,off=0,behind=0,dy=0,ownerSpeed=0,ownSpeed=0;
        uint32_t still=0,age=0,mode=0,action=0,since=0;} cause{};
} remotePhysics;
full_player_remote::Tally corrections;   // the physics phase's thread
uint32_t overlaps=0;                     // ... placings somebody disturbed
// Once a minute into the log. The input service adds to it under frameLock; the rest is the physics phase's.
struct CopyMinute {
    copy_minute::Every every;copy_minute::Spread age{10},press{10},off{.05f},behind{.1f};
    uint64_t lostSlots=0;uint32_t last=0,seenMs=0,closedMs=0,sprintLostMs=0,applied=0,expired=0,retired=0;
    uint32_t refusedAt=0,refusedUnsaid=0;bool refusedAny=false;                              // corrections the envelope refused
    const char* heldBy=nullptr;uint32_t heldAt=0,heldMode=0,heldAction=0;                    // hold(...)
    bool lease=false;uint32_t leaseAt=0,leaseVerified=0,leaseCorrections=0;const char* leaseCause="none";
} minute;
// Edges the copy will never play: which presses were lost. Under frameLock.
void NoteLostEdges(unsigned count){
    for(unsigned k=0;k<count;++k){const auto& e=remoteTransitions[(remoteTransitionHead+k)%64];
        for(unsigned i=0;i<41;++i)if(e.state.input.actions[i]&full_player_remote::kPressBit)minute.lostSlots|=1ull<<i;}
}
full_player_input::PairedInbox<FullPlayerPairedInputTarget> pairedInbox{}; // Protected by frameLock.
std::atomic<DWORD> loopbackUntil{0};
std::atomic<uint32_t> inputLease{1};
std::atomic<unsigned> inputCaptured{0},inputApplied{0},inputNeutral{0},inputUpdates{0};
std::atomic<DWORD> inputThread{0};
std::atomic<unsigned> pairedVisits{0},pairedOpen{0};
std::atomic<DWORD> pairedThread{0};
std::atomic<unsigned> pairedForeign{0},pairedCrossThread{0},pairedQueued{0},pairedExpired{0};
std::atomic<uintptr_t> pairedOtherCaller{0};
std::atomic<bool> focused{false};
thread_local float inputHeading=0;
thread_local bool applyingInput=false;
full_player_remote::StanceAsk stanceAsk;   // input thread
uintptr_t leanHolds=0;   // the copy's action service whose +50 this module set (input thread)
// These are independent constructor backing stores, NOT copies of a live
// object. Inventory allocation is 3D24 at native 3DA945, align4. Input ctor's
// final store ends at2950. Retain once per process until native destruction of
// all nested contexts is established by FullPlayerRetirement. The next native
// constructors may reuse it only after that exact receipt has been consumed.
// A copy whose retirement cannot be proven keeps its pair of them for good (FullPlayerCopyStartOver): the next one gets another pair.
struct PrivateContexts {alignas(16) uint8_t inventory[0x3D24];alignas(16) uint8_t input[0x2950];};
PrivateContexts firstContexts{};
uint8_t *inventory=firstContexts.inventory,*input=firstContexts.input;   // changed only while there is no copy, under frameLock
uint8_t recognitionBytes[0xD8]{};bool recognitionRead=false;             // the unhooked original 38FB90, for the next pair
unsigned abandonedContexts=0;std::atomic<unsigned> startOvers{0};std::atomic<const char*> restShown{"none"};
bool Copy(uintptr_t at,void* out,size_t n){
    __try{std::memcpy(out,reinterpret_cast<void*>(at),n);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
uint32_t Word(uintptr_t at){uint32_t n=0;Copy(at,&n,4);return n;}
bool Identity(uintptr_t body){
    return body && body!=local && Word(body)==base+0xEF5D80 &&
        Word(body+0x50)==cloneId && Word(body+0x54)==pair[0] && Word(body+0x58)==pair[1];
}
bool ReadAimRetirementTargets(FullPlayerAimRetirementTargets& out,bool dead){
    out={};const auto body=clone.load();
    if(!used.load()||!body||generation!=CharacterSpawnGeneration()||!Identity(body))return false;
    out.body=body;out.id=cloneId;out.generation=generation;
    if(!Copy(body+0x1100,&out.controller,4)||!Copy(body+0x370,out.heads,sizeof(out.heads)))return false;
    uint32_t owner=0;
    if(dead){
        // Only DispatchSealedDeadPlayer passes dead=true, inside its exact
        // original-DEAD/terminal/input-exit receipt.1100 is already freed.
        const auto retained=retainedAimController.load();
        if(out.controller||!retained)return false;
        out.controller=retained;
    }else if(!out.controller||!Copy(out.controller+0x1528,&owner,4)||owner!=body)return false;
    // Native2B2E40 visits all six persistent pairs, independently of36C.
    // DEAD may reconstruct these allocations in place; retain every pointer,
    // including a now-no-op VT, until3B83B0/249580 actually frees the slots.
    for(auto head:out.heads)if(head&&(!Copy(head+4,&owner,4)||owner!=body))return false;
    return true;
}
// The private hiding graphs retired, or shut down and waiting only for this (dead)
// copy's own destroy, which releases the command reference it still holds.
bool HidingReleased(){return (PlayerHidingKillNativeRetireReady()||PlayerHidingKillNativeAwaitsCopyRelease())&&
    (PlayerHidingNativeRetireReady()||PlayerHidingNativeAwaitsCopyRelease());}
bool Bound(uintptr_t body){
    return body==clone.load() && Identity(body) && recognition.load() &&
        Word(body+0x31C)==recognition.load();
}
// The local player's native ownership, pinned when the copy was armed. These
// fields change only when the local Character is constructed/destroyed
// (3B2390 / 3B82F0 -> 3A9FD0), the shared player inventory is reset by a level
// start or reload (3B3220 from 3B6210/3B9220/3BCD40/3D5E60/3D9810), or another
// Character becomes the recognised player (38FB90). The input root [1359B44]
// has no writer in AI.exe's code. Terminal, rewire, keypad and save-terminal
// screens are CATHODE interactions on the same Character (Use, CMD_PlayAnimation,
// 1st_person_animated camera, CMD_HolsterWeapon): none of them reaches those
// writers, so they cannot trip this guard.
const char* LocalChange(){
    const auto world=Word(base+0x12F0C88);
    if(!world)return "world";
    if(Word(world+0x44)!=sharedInventory)return "world+44_shared_inventory";
    if(Word(sharedInventory+0x3BC0)!=local)return "inventory+3BC0_owner";
    if(Word(base+0x1359B44)!=sharedInputRoot)return "input_root_1359B44";
    if(Word(local+0x7C8)!=localLink)return "player+7C8_link";
    if(Word(local+0x31C)!=localRecognition)return "player+31C_recognition";
    if(Word(local+0x3AD0)!=localService)return "player+3AD0_service";
    if(Word(localRecognition+0x44)!=sharedInputRoot+0x48)return "recognition+44_input";
    return nullptr;
}
bool LocalUnchanged(){return LocalChange()==nullptr;}
// Native577090/5770B0 assumes an OS/device owner at input+1050, then reads
// its optional service at+4A80 and invokes virtual+4(false/true). Our native
// private constructor has no device owner. Preserve that absence, not the
// real player's owner pointer; all ordinary input objects run the original.
template<bool On> void __fastcall DeviceService(void* self,void*){
    if(reinterpret_cast<uintptr_t>(self)==reinterpret_cast<uintptr_t>(input)&&!Word(reinterpret_cast<uintptr_t>(self)+0x1050)){
        const auto cuts=++deviceCuts;
        AIMP_INFO("full-player input: omitted device-owner service=%u input=%08X callerRva=%08X cuts=%u; no OS device bound",
            On?1:0,reinterpret_cast<uintptr_t>(self),reinterpret_cast<uintptr_t>(_ReturnAddress())-base,cuts);
        return;
    }
    (On?originalDeviceOn:originalDeviceOff)(self);
}
bool LoopbackActive(DWORD now){
    const auto until=loopbackUntil.load();
    return until && static_cast<int32_t>(until-now)>0 && focused.load();
}
// The friend's new player stands in the host's (net/local_swap.h): it walks a step to `aside` by its own stick, before its controls are
// its player's again. The action service's thread writes, the session's asks.
struct Aside {std::atomic<uint32_t> until{0};std::atomic<float> x{0},z{0};} aside;
void StepAside(uintptr_t body,uint8_t* source,uint32_t now){
    const auto until=aside.until.load();if(!until)return;
    float root[3]{},heading=0;const auto camera=Word(Word(base+0x12F0C88)+0x58);
    if(int32_t(until-now)<=0||!Copy(body+0x70,root,12)||!camera||!Copy(camera+0x204,&heading,4)||!std::isfinite(heading)){aside.until=0;return;}
    const float dx=aside.x.load()-root[0],dz=aside.z.load()-root[2],d=std::sqrt(dx*dx+dz*dz);
    if(!(d>.25f)||d>4.f){aside.until=0;return;}
    constexpr float kStick=0.8f;const float s=std::sin(heading),c=std::cos(heading);
    full_player_input::StoreFloat(source,0xA7C,(dx*c-dz*s)/d*kStick);full_player_input::StoreFloat(source,0xAC0,(dx*s+dz*c)/d*kStick);
    full_player_input::StoreFloat(source,0x2944,kStick);source[0x294D]=1;
}
bool CaptureInput(full_player_input::Frame& f,DWORD now){
    if(!LocalUnchanged() || Word(sharedInputRoot+0x48)!=base+0xFE3B28 ||
       Word(sharedInputRoot+0x48+0x1054)!=41 || !(Word(local+0x33C)&0xFFFF))return false;
    const auto source=sharedInputRoot+0x48;
    f.generation=generation;f.capturedMs=now;f.sequence=inputCaptured.fetch_add(1)+1;
    for(unsigned i=0;i<41;++i)if(!Copy(source+i*0x40+0x3C,&f.actions[i],1))return false;
    const auto world=Word(base+0x12F0C88),camera=Word(world+0x58);
    return Copy(source+0xA7C,&f.lateral,4) && Copy(source+0xAC0,&f.forward,4) &&
        Copy(source+0x2944,&f.magnitude,4) && Copy(source+0x294D,&f.direction,1) &&
        Copy(source+0x105C,&f.enabled,1) && camera && Copy(camera+0x204,&f.heading,4) &&
        Copy(local+0x2BA,&f.torch,1) && ((f.torch=f.torch?1:0),true) &&
        FullPlayerAimCapture(local,source,f.aim) && full_player_input::Valid(f,generation,now);
}
// Resolve the current ORIGINAL player from native session ownership. This
// read-only source works before the remote factory has consumed its contexts.
// Why the own player's last sample was not taken (status playerSync.sourceCaptureState), and when one last was.
std::atomic<const char*> captureRefusal{"never_asked"};std::atomic<uint32_t> captureAsked{0},captureTaken{0},captureTakenAt{0},captureAimless{0};
bool CaptureRefused(const char* why){captureRefusal=why;return false;}
bool CaptureSource(uintptr_t service,FullPlayerRemoteState& out,DWORD now,uint32_t captureEpoch){
    out={};
    const auto gen=CharacterSpawnGeneration();
    const auto world=Word(base+0x12F0C88),ownerInventory=Word(world+0x44);
    const auto sourceBody=Word(ownerInventory+0x3BC0),sourceRoot=Word(base+0x1359B44);
    const auto block=Word(sourceBody+0x31C),source=sourceRoot+0x48;
    if(sourceBody&&Word(sourceBody+0x3AD0)!=service)return false;   // another character's service
    ++captureAsked;
    if(!gen||!world||!ownerInventory||!sourceBody||!sourceRoot||!block)return CaptureRefused("no_own_player");
    if(sourceBody==clone.load()||Word(sourceBody)!=base+0xEF5D80)return CaptureRefused("the_inventory_names_another_body");
    if(Word(service)!=base+0xEB19F0||Word(service+0x24)!=sourceBody)return CaptureRefused("another_action_service");
    if(Word(block+0x44)!=source)return CaptureRefused("the_recognised_player_reads_another_input");
    if(Word(source)!=base+0xFE3B28||Word(source+0x1054)!=41)return CaptureRefused("another_input_object");
    auto& f=out.input;f.generation=gen;f.sequence=inputCaptured.fetch_add(1)+1;f.capturedMs=now;
    for(unsigned i=0;i<41;++i)if(!Copy(source+i*0x40+0x3C,&f.actions[i],1))return false;
    {static full_player_input::UiPress uiPress;   // the action service's thread
     if(uiPress.Owns(Word(Word(base+0x12F0DE8)+0x27084)!=0,f.actions[full_player_input::kReloadSlot]))f.actions[full_player_input::kReloadSlot]=0x10;}
    const auto camera=Word(world+0x58);
    if(!camera||!Copy(source+0xA7C,&f.lateral,4)||!Copy(source+0xAC0,&f.forward,4)||
       !Copy(source+0x2944,&f.magnitude,4)||!Copy(source+0x294D,&f.direction,1)||
       !Copy(source+0x105C,&f.enabled,1)||!Copy(camera+0x204,&f.heading,4)||
       !Copy(sourceBody+0x70,out.root,12))return CaptureRefused("input_unreadable");
    // Where it aims comes from the player's ordinary camera. While a device or a scene has its own (a crank), that camera stays
    // where it was; once the body is 20 m away the aim is out of range, and dropping the whole sample for it made the player
    // stand still for the partner for as long as it lasted (partner_crank_host). Its last good aim
    // goes with the movement then; before there is one, straight ahead.
    static FullPlayerAimState lastAim;static uintptr_t lastAimBody=0;   // the action service's thread
    if(FullPlayerAimCapture(sourceBody,source,f.aim)){lastAim=f.aim;lastAimBody=sourceBody;}
    else{
        ++captureAimless;
        if(lastAimBody==sourceBody)f.aim=lastAim;
        else{f.aim={};f.aim.cameraOffset[1]=1.6f;f.aim.direction[0]=std::sin(f.heading);f.aim.direction[2]=std::cos(f.heading);
            f.aim.distance=10.f;f.aim.bodyYaw=f.heading;f.aim.valid=1;}
        for(auto& r:f.aim.recoil)r=0;for(auto& l:f.aim.look)l=0;
        if(!FullPlayerAimValid(f.aim))return CaptureRefused("aim_unreadable");
    }
    // The flashlight is a level the source's own script keeps on its body (1AC390
    // writes body+2BA); it stays replicated while the pad input is neutralized.
    uint8_t torch=0;if(!Copy(sourceBody+0x2BA,&torch,1))return false;f.torch=torch?1:0;
    uint8_t peek=0;if(!Copy(sourceBody+0x293,&peek,1))return false;f.peek=peek?f.kLeans:0;
    // How it stands: a script crouches a player without a press (a vent's entrance, Chr_PlayerCrouch).
    {uint8_t low=0,vent=0;if(Copy(sourceBody+0x2AF,&low,1)&&low)f.peek|=f.kCrouched;if(Copy(sourceBody+0x2B4,&vent,1)&&vent)f.peek|=f.kInVent;
     uint8_t roof=0;if(Copy(sourceBody+0x2B2,&roof,1)&&roof)f.peek|=f.kNoRoom;}
    // Scripted protection (a keyboard scene's INVINCIBLE + PREVENT_GRAPPLES) is a level on
    // the source's body too; the partner mirrors it onto its copy (full_player_protection.h).
    if(!full_player_protection::Capture(sourceBody,[](uintptr_t at,uint8_t& v){return Copy(at,&v,1);},f.protection))return false;
    f.hidden=CopyHiddenCapture(sourceBody);f.hidingSpot=f.hidden?PlayerHidingNativeOwnSpot():0;
    f.traversal=FullPlayerTraversalSourceCue();
    lastSourceBody=sourceBody;
    if(!focused.load()||!(Word(sourceBody+0x33C)&0xFFFF)){
        f.enabled=0;f.direction=0;f.lateral=f.forward=f.magnitude=0;
        std::memset(f.actions,0x10,sizeof(f.actions));
    }
    out.rootValid=full_player_remote::Point(out.root);
    FullPlayerEquipmentState equipment;
    if(FullPlayerEquipmentCaptureAtInput(equipment,now,sourceCompletedTransition.load(),captureEpoch)){out.equipmentRevision=equipment.revision;out.equipment=equipment;}
    else{   // Its hands cannot be read: the player walks, looks and lives all the same, with the last ones that could.
        static uint32_t unreadableSince=0,told=0;if(!unreadableSince||now-unreadableSince>60000)unreadableSince=now?now:1;
        if(now-unreadableSince>2000&&told!=gen){told=gen;AIMP_WARN("full-player input: this player's equipment cannot be read (%s); it is sent on without it",FullPlayerEquipmentRead().sourceReason);}
        if(FullPlayerEquipmentLastSource(equipment)){out.equipmentRevision=equipment.revision;out.equipment=equipment;}}
    if(!out.rootValid||!full_player_input::Valid(f,gen,now)||gen!=CharacterSpawnGeneration())return CaptureRefused("sample_invalid");
    captureRefusal="taken";++captureTaken;captureTakenAt=now;return true;
}
bool OpenStruggle(uintptr_t body,FullPlayerPairedInputTarget& target){
    target={};
    const auto action=Word(body+0x36C);
    if(!action||Word(action)!=base+0xEAE278||!(Word(recognition.load()+0x48)&0xFF))return false;
    const auto read=[](uintptr_t at,uint32_t* out){return Copy(at,out,4);};
    return FindCloneStruggle(base,body,cloneId,local,Word(local+0x50),read,target)&&
        FullPlayerPairedOwnsAction(target.action,1)&&
        BindFullPlayerPairedInput(base,body,cloneId,read,target);
}
// RVA282830 / preferred00682830: thiscall action service, no stack arguments,
// vtable+50 update. Capture BEFORE native mutable input consumption; apply only
// at the matching clone's same native phase. No engine calls under frameLock.
void __fastcall UpdateService(void* self,void*){
    const auto service=reinterpret_cast<uintptr_t>(self),body=clone.load();
    const bool ownedInput=generation==CharacterSpawnGeneration()&&Bound(body)&&service==Word(body+0x3AD0)&&
        Word(service)==base+0xEB19F0&&Word(service+0x24)==body;
    if(ownedInput&&privateInputPhase.DrainingHere()){
        // A synchronous callback from the original reset must not recursively
        // acquire SRW. Preserve its original once with neutral input, but this
        // overlap invalidates the correction and supplies no completion permit.
        privateInputPhase.Refuse();full_player_input::Neutral(input);
        FullPlayerOwnershipPublishHeading(body,false,0);
        FullPlayerOwnershipEnterInput(body);originalUpdate(self);FullPlayerOwnershipLeaveInput(body);
        return;
    }
    PrivateInputAccess inputAccess(ownedInput,true);
    // Never block a native callback which an exclusive native reset could be
    // flushing. An owned overlap is deferred, not reported as an original
    // return, input application or neutral acknowledgment. Local calls continue.
    if(ownedInput&&!inputAccess.held)return;
    if(ownedInput&&!retainedAimController.load()){
        // Some native construction paths publish the weapon controller after
        // the factory callback. This exact, drain-protected service binding is
        // the fallback observation, not a synthetic controller identity.
        const auto controller=Word(body+0x1100);uintptr_t empty=0;
        if(controller&&Word(controller+0x1528)==body)retainedAimController.compare_exchange_strong(empty,controller);
    }
    if(ownedInput)FullPlayerDeathRetirementInputEntered(service);
    const auto now=GetTickCount();
    const auto sourceBody=Word(service+0x24);
    const bool bootstrapHeld=FullPlayerBootstrapInputHeld(sourceBody)||PlayerHidingKillNativeOwnsVictim(sourceBody)||spectate_gate::InputHeld(sourceBody);
    // The own player looks at the map (running_screens.h): neutral as well, and told to the partner like any letting go of the buttons.
    const bool screenHeld=screen_gate::InputHeld(sourceBody);
    const bool steps=aside.until.load()!=0&&sourceBody==npc_position_native::NativePlayer(base,[](uintptr_t at,uint32_t* v){return Copy(at,v,4);});
    const bool flies=player_keys_gate::InputHeld(sourceBody);      // the own player flies through walls (player_keys.h): told to the partner as letting go
    if((bootstrapHeld||screenHeld||steps||flies)&&Word(sourceBody+0x3AD0)==service&&Word(service)==base+0xEB19F0){
        const auto source=Word(Word(sourceBody+0x31C)+0x44);
        if(source==Word(base+0x1359B44)+0x48&&Word(source)==base+0xFE3B28&&Word(source+0x1054)==41){
            auto* const map=reinterpret_cast<uint8_t*>(source);const uint8_t mapKey=map[full_player_input::kMapSlot*0x40+0x3C];full_player_input::Neutral(map);
            if(screenHeld)map[full_player_input::kMapSlot*0x40+0x3C]=mapKey;
            // The look axes too: lean, aim and struggle read them here (24CC30, 273110, 274A10). The map screen has an input map of its own (+2998). A downed
            // player's stay: it turns its spectator camera with them.
            if(screenHeld){full_player_input::StoreFloat(map,0xB04,0);full_player_input::StoreFloat(map,0xB48,0);}
            if(steps)StepAside(sourceBody,map,now);}
    }
    FullPlayerRemoteState capturedSource;
    const auto captureEpoch=sourceCaptureEpoch.load();
    const bool capturedLocal=sourceCaptureEnabled.load()&&CaptureSource(service,capturedSource,now,captureEpoch);
    if(capturedLocal){
        AcquireSRWLockExclusive(&frameLock);
        if(sourceCaptureEnabled.load()&&captureEpoch==sourceCaptureEpoch.load()){
            // The journal can be prepared before Active is successfully sent.
            // Held neutral samples still feed baseline/equipment capture, but
            // create no pre-commit transition or equipment action dependency.
            if(!bootstrapHeld)sourceTransitions.Capture(capturedSource);
            localState=capturedSource;sourceNativeCaptureMs=now;
        }
        ReleaseSRWLockExclusive(&frameLock);
    }
    if(generation==CharacterSpawnGeneration() && Bound(body)){
        if(service==localService && Word(service+0x24)==local){
            full_player_input::Frame frame;
            frame.lease=inputLease.load();
            const bool captured=LoopbackActive(now)&&CaptureInput(frame,now);
            FullPlayerPairedInputTarget target;
            const bool open=captured&&OpenStruggle(body,target);
            AcquireSRWLockExclusive(&frameLock);
            // A render/mailbox thread can disarm while capture is in flight.
            // Never publish that old sample into a subsequently rearmed lease.
            if(full_player_input::CurrentLease(frame,inputLease.load())){
                latest=captured?frame:full_player_input::Frame{};
                if(pairedInbox.Push(frame,target,generation,now,open))++pairedQueued;
            }
            ReleaseSRWLockExclusive(&frameLock);
        }else if(service==Word(body+0x3AD0) && Word(service)==base+0xEB19F0 &&
                 Word(service+0x24)==body && Word(recognition.load()+0x44)==reinterpret_cast<uintptr_t>(input)){
            ++inputUpdates;inputThread=GetCurrentThreadId();
            const auto updateId=cloneId,updateGeneration=generation;
            const auto updateLink=Word(body+0x7C8);
            full_player_input::Frame frame;bool admitted=false,remoteInput=false,stalled=false;
            uint32_t transitionRevision=0,sourceSequence=0,leaseMs=full_player_input::kMovementLeaseMs;
            const auto equipment=FullPlayerEquipmentRead();
            AcquireSRWLockExclusive(&frameLock);
            frame=remote.active?remote.latest.input:latest;
            remoteInput=remote.active;sourceSequence=frame.sequence;
            if(remoteInput)leaseMs=remote.leaseMs;
            const bool ready=remoteGameplayReady.load()&&remoteSnapshot.bound&&!remoteSnapshot.pairedHeld&&!remoteSnapshot.scriptedHeld;
            admitted=ready&&remoteSnapshot.baseline&&remote.Fresh(generation,now);
            // Used when nothing is admitted: late samples, and the update before the physics phase reopens the baseline.
            stalled=ready&&remoteSnapshot.placed&&!equipment.failed&&remote.Recent(generation,now);
            // Late queued edges (a stall, a backlog or a slow native phase)
            // retire in order instead of ending the session; TransitionRetired
            // ACKs them. An edge older than the ordered window is never applied.
            while(remoteInput&&admitted&&remoteTransitionCount&&!full_player_input::Valid(
                    remoteTransitions[remoteTransitionHead].state.input,generation,now,session_timeouts::kOrderedEventMaxAgeMs)){
                remoteSnapshot.transitionRetired=(std::max)(remoteSnapshot.transitionRetired,remoteTransitions[remoteTransitionHead].revision);
                ++remoteSnapshot.transitionExpired;++remoteSnapshot.transitionRetiredSamples;NoteLostEdges(1);
                remoteTransitionHead=(remoteTransitionHead+1)%64;--remoteTransitionCount;remoteSnapshot.transitionQueued=remoteTransitionCount;
            }
            if(remoteInput&&admitted&&remoteTransitionCount){
                const auto& event=remoteTransitions[remoteTransitionHead];
                remoteSnapshot.transitionHeadRevision=event.revision;remoteSnapshot.transitionHeadEquipment=event.state.equipmentRevision;
                // An edge that cannot run yet (its equipment is not on the copy, or its owner pressed it later after the
                // previous one) leaves the copy on the movement samples with the buttons it holds. Neutral input here let
                // go of everything: the copy lowered its gun under a late packet, and the trigger came with the gun down.
                // A look can be passed over by a newer one (EquipmentPump): what counts is that the copy is not behind the edge's.
                edgePacer.catchUpMs=uint32_t((std::min)((std::max)(Config::Get().edgeCatchUpMs,50),1000));
                const auto kind=edgePacer.Kind(event.state.input.actions,event.state.input.enabled);
                if(equipment.failed){admitted=false;++remoteSnapshot.transitionEquipmentWaits;}
                else if(kind.buttons&&static_cast<int32_t>(event.state.equipmentRevision-equipment.appliedRevision)>0&&
                    !(Config::Get().copyFollowsBusy&&copy_hands::HandsOnly(uint32_t(base),uint32_t(body),Word)&&edgePacer.Due(event.state.input.capturedMs,now,kind)&&busyHands.Goes(kind,now)))
                    ++remoteSnapshot.transitionEquipmentWaits;
                else if(!edgePacer.Due(event.state.input.capturedMs,now,kind))++remoteSnapshot.transitionPaced;
                else{frame=event.state.input;transitionRevision=event.revision;
                    for(auto i:full_player_remote::kTriggerSlots)frame.actions[i]=full_player_remote::LateTrigger(i,frame.actions[i],input[i*0x40+0x3C],now-frame.capturedMs);}
            }
            if(remoteInput){
                // Source sequence validates the wire. Native input has a separate
                // serial so an older queued transition is never skipped merely
                // because a newer movement snapshot arrived first.
                const bool next=admitted&&(transitionRevision||sourceSequence!=remoteSnapshotSequence);
                if(next){if(!++remoteNativeSequence)++remoteNativeSequence;}
                frame.sequence=remoteNativeSequence;
                if(!transitionRevision){
                    // Native consumption owns transient bits between events.
                    // Movement snapshots must neither erase nor re-fire them.
                    for(unsigned i=0;i<41;++i)frame.actions[i]=input[i*0x40+0x3C];
                    // Edges retired as too old never reached the copy, a release among them: once everything up to this
                    // sample is behind it, it lets go of what its owner does not hold.
                    if(full_player_remote::LetsGo(remoteTransitionCount,remoteSnapshot.transitionRetired,remoteSnapshot.transitionApplied,
                                                  remote.latest.transitionRevision))
                        for(unsigned i=0;i<41;++i)if(i!=15&&remote.latest.input.actions[i]==0x10)frame.actions[i]=0x10;
                    if(next&&Config::Get().copyHolds){
                        const auto& t=remoteSnapshot;
                        const uint32_t consumed=static_cast<int32_t>(t.transitionApplied-t.transitionRetired)>=0?t.transitionApplied:t.transitionRetired;
                        for(unsigned i=0;i<41;++i)if(full_player_remote::HoldsAgain(i,remote.latest.input.actions[i],frame.actions[i],remoteTransitionCount,consumed,
                                remote.latest.transitionRevision,full_player_remote::kHoldsAgain|(Config::Get().remoteHand?full_player_remote::kTrackerAgain:0))){
                            frame.actions[i]=uint8_t(remote.latest.input.actions[i]&~full_player_remote::kPressBit);++remoteSnapshot.heldAgain;}
                    }
                }
            }
            if(remoteInput&&twin::Has(twin::Fault::CopyTrigger))for(auto i:full_player_remote::kTriggerSlots)frame.actions[i]=0x10;
            ReleaseSRWLockExclusive(&frameLock);
            const auto lease=inputLease.load();
            if(inputConsumerLease!=lease){inputConsumer={};inputConsumerLease=lease;walkIn={};walkInWrote=false;}
            admitted=admitted&&service==remoteBoundService.load()&&Word(body+0x7C8)==remoteBoundLink.load();
            const bool active=(admitted||LoopbackActive(now)) && full_player_input::CurrentLease(frame,lease) &&
                LocalUnchanged() && (Word(body+0x33C)&0xFFFF);
            // An ordered action edge may be applied up to the ordered window
            // after capture; movement snapshots keep the sample's movement lease
            // (250 ms at 20+ fps on both ends, net/frame_window.h below that).
            const uint32_t window=transitionRevision?session_timeouts::kOrderedEventMaxAgeMs:leaseMs;
            const bool held=stalled&&!active&&service==remoteBoundService.load()&&Word(body+0x7C8)==remoteBoundLink.load()&&
                full_player_input::CurrentLease(frame,lease)&&LocalUnchanged()&&(Word(body+0x33C)&0xFFFF)&&inputConsumer.Stall(input,now);
            const bool applied=!held&&inputConsumer.ApplyNew(input,frame,generation,now,active,window,leaseMs);
            if(applied)++inputApplied;
            // Towards its owner's path, on every sample it takes; not while it leans (no steps) or is held by anything (ready).
            if(remoteInput&&active&&!held&&inputConsumer.presenting&&Config::Get().copySteer&&!(frame.peek&full_player_input::Frame::kLeans)){
                full_player_remote::Trail way;float own[3]{};
                AcquireSRWLockShared(&frameLock);if(remote.active&&remote.latest.rootValid&&ownerTrail.lease==lease)way=ownerTrail;ReleaseSRWLockShared(&frameLock);
                float side=frame.lateral,ahead=frame.forward,size=frame.magnitude;
                const bool known=way.any&&!CopyDriveHolds(now)&&!TogetherRidesAlong()&&Copy(body+0x70,own,12);   // driven by positions its owner's own stick is the right one
                const auto write=[&](bool moves){full_player_input::StoreFloat(input,0xA7C,side);full_player_input::StoreFloat(input,0xAC0,ahead);
                    full_player_input::StoreFloat(input,0x2944,size);if(moves)input[0x294D]=1;};
                // Its owner stopped and it has not arrived: it walks the rest of the way (every update: samples of a standing owner are rare).
                if(known&&!(frame.peek&full_player_input::Frame::kInVent)&&(CopyDriveWalks(side,ahead,size,frame.heading,way,own,now)||walkIn.Step(side,ahead,size,frame.heading,way,own,now))){write(true);walkInWrote=true;}
                else{
                    if(walkInWrote&&!applied&&side==0&&ahead==0&&size==0){write(false);input[0x294D]=0;}
                    walkInWrote=false;
                    if(applied&&known&&full_player_remote::Follow(side,ahead,size,frame.heading,way,own)){
                        if(input[full_player_remote::kSprintSlot*0x40+0x3C]&full_player_remote::kHeldBit){
                            const float turn=full_player_remote::TurnInstead(side,ahead,frame.lateral,frame.forward);
                            inputConsumer.heading+=turn;frame.heading+=turn;frame.aim.bodyYaw=std::remainder(frame.aim.bodyYaw+turn,6.2831853f);}
                        write(false);
                        AcquireSRWLockExclusive(&frameLock);++remoteSnapshot.steered;ReleaseSRWLockExclusive(&frameLock);}
                }
                remoteSnapshot.walkIns=walkIn.walks;
            }else walkInWrote=false;
            // A remote press edge fires on exactly the update that applied its
            // transition; later updates see it consumed (ConsumePressEdges).
            if(remoteInput&&!(transitionRevision&&applied))full_player_input::ConsumePressEdges(input);
            if(!held&&(!active || !full_player_input::Valid(frame,generation,now,window)))++inputNeutral;
            uint8_t sprints=0;Copy(body+0x2B8,&sprints,1);float stick=0;std::memcpy(&stick,input+0x2944,4);   // body+2B8: the engine lets it sprint (279D60)
            AcquireSRWLockExclusive(&frameLock);
            if(remote.active){remoteSnapshot.copySprints=sprints!=0;remoteSnapshot.copyStick=stick;remoteSnapshot.ownerStick=remote.latest.input.magnitude;remoteSnapshot.ownerHeld=remoteSnapshot.copyHeld=0;
                for(unsigned i=0;i<41;++i){if(remote.latest.input.actions[i]!=0x10)remoteSnapshot.ownerHeld|=1ull<<i;if(input[i*0x40+0x3C]!=0x10)remoteSnapshot.copyHeld|=1ull<<i;}}
            if(remote.active&&applied){const float age=float((std::max)(0,int(now-frame.capturedMs)));minute.age.Add(age);if(transitionRevision){minute.press.Add(age);++minute.applied;}}
            if(remote.active){if(applied)++remoteSnapshot.applied;if(held)++remoteSnapshot.stallHeld;else if(!active)++remoteSnapshot.neutral;}
            ReleaseSRWLockExclusive(&frameLock);
            // Heading shares admission and expiry with native movement/buttons.
            // A rejected duplicate must not rotate the body or revive a stopped
            // presentation merely by carrying a newer timestamp/angle.
            inputHeading=inputConsumer.heading;applyingInput=inputConsumer.presenting;
            AcquireSRWLockExclusive(&frameLock);
            if(!applyingInput)privatePresented={};
            else if(applied){privatePresented=privateConsumed=frame;privateConsumedAt=now;}
            ReleaseSRWLockExclusive(&frameLock);
            // Its owner leans: its own CameraPeek set these two (349600: body+293, and 38AFD0 -> 2795A0 the action service's
            // +50, the branch of this update that takes no steps), on the local player only.
            // The copy follows crouch presses. Its owner may be down or up without one (see kCrouched): what still differs after
            // every queued edge is asked of the copy natively (StanceAsk: after 0.7 s, at once in a vent).
            {AcquireSRWLockShared(&frameLock);const bool follows=remoteInput&&applyingInput&&!remoteTransitionCount&&!remoteSnapshot.scriptedHeld&&!remoteSnapshot.pairedHeld;
             const uint8_t ownerPeek=remote.latest.input.peek;const bool low=(ownerPeek&full_player_input::Frame::kCrouched)!=0;ReleaseSRWLockShared(&frameLock);
             uint8_t copyLow=0;const bool differs=follows&&Copy(body+0x2AF,&copyLow,1)&&(copyLow!=0)!=low&&!Word(body+0x3570)&&!Word(body+0x3574);
             if(stanceAsk.Step(differs,ownerPeek,now)){
                 using StanceFn=void(__thiscall*)(void*);reinterpret_cast<StanceFn>(base+(low?0x3CAE20:0x3CAE90))(reinterpret_cast<void*>(body));
                 ++remoteSnapshot.stanceCorrections;if(remoteSnapshot.stanceCorrections<=8)AIMP_INFO("full-player copy: its owner %s without a press; the copy follows (%u)",low?"crouched":"stood up",remoteSnapshot.stanceCorrections);}}
            // Something above a crouched player's head (3FB620, its four rays: +2B2): 277C00 then ignores the crouch button. The copy, a few cm
            // away, got up for it, into the ceiling, until the stance above took it down again 0.9 s later (move_seen).
            if(remoteInput&&applyingInput){const uint8_t roof=(frame.peek&full_player_input::Frame::kNoRoom)?1:0;uint8_t has=0;
                if(Copy(body+0x2B2,&has,1)&&has!=roof)*reinterpret_cast<uint8_t*>(body+0x2B2)=roof;}
            {AcquireSRWLockShared(&frameLock);const uint8_t lean=remoteInput&&applyingInput&&(remote.latest.input.peek&full_player_input::Frame::kLeans)?1:0;ReleaseSRWLockShared(&frameLock);
             uint8_t now293=0;if(Copy(body+0x293,&now293,1)&&now293!=lean)*reinterpret_cast<uint8_t*>(body+0x293)=lean;remoteSnapshot.peek=lean!=0;
             uint8_t still=0;Copy(service+0x50,&still,1);
             if(lean&&!still){*reinterpret_cast<uint8_t*>(service+0x50)=1;leanHolds=service;}
             else if(!lean&&leanHolds==service){if(still)*reinterpret_cast<uint8_t*>(service+0x50)=0;leanHolds=0;}}
            if(remoteInput){AcquireSRWLockShared(&frameLock);const auto owner=remote.latest.input;const bool held=remoteSnapshot.pairedHeld||remoteSnapshot.scriptedHeld;ReleaseSRWLockShared(&frameLock);
                CopyDuckStep(body,owner,owner.sequence&&now-owner.capturedMs<=copy_duck::kFreshMs,held);}
            // The engine-computed locally-owned byte is raised only for this update (full_player_ownership.cpp).
            FullPlayerOwnershipPublishHeading(body,applyingInput,frame.aim.bodyYaw);
            FullPlayerOwnershipEnterInput(body);FullPlayerHeldCopyUpdate(true);
            originalUpdate(self);
            FullPlayerHeldCopyUpdate(false);FullPlayerOwnershipLeaveInput(body);
            CopySightMeasure(base,body,true);
            if(remoteInput&&applied){
                AcquireSRWLockExclusive(&frameLock);
                if(remote.active&&remote.lease==lease&&generation==CharacterSpawnGeneration()&&Bound(body)){
                    if(transitionRevision&&remoteTransitionCount&&remoteTransitions[remoteTransitionHead].revision==transitionRevision){
                        const auto& taken=remoteTransitions[remoteTransitionHead].state.input;edgePacer.Applied(taken.capturedMs,now,taken.actions,taken.enabled);busyHands.Applied();
                        remoteTransitionHead=(remoteTransitionHead+1)%64;--remoteTransitionCount;
                        remoteSnapshot.transitionApplied=transitionRevision;
                        remoteSnapshot.transitionQueued=remoteTransitionCount;
                    }else if(!transitionRevision)remoteSnapshotSequence=sourceSequence;
                }
                ReleaseSRWLockExclusive(&frameLock);
            }
            if(!active&&!held){
                AcquireSRWLockExclusive(&frameLock);
                if(clone.load()==body&&cloneId==updateId&&generation==updateGeneration&&
                   updateGeneration==CharacterSpawnGeneration()&&inputLease.load()==lease&&
                   Bound(body)&&LocalUnchanged()&&Word(body+0x3AD0)==service&&Word(service+0x24)==body&&
                   Word(body+0x7C8)==updateLink&&full_player_input::IsNeutral(input)){
                    auto serial=nativeNeutralSerial.load()+1;if(!serial)++serial;
                    nativeNeutralReceipt={body,service,updateLink,updateId,updateGeneration,lease,serial,
                        GetCurrentThreadId(),GetTickCount()};
                    nativeNeutralLease=lease;nativeNeutralSerial=serial;
                }
                ReleaseSRWLockExclusive(&frameLock);
            }
            applyingInput=false;return;
        }
    }
    originalUpdate(self);
    if(sourceBody==local)CopySightMeasure(base,sourceBody,false,capturedLocal&&capturedSource.input.aim.valid?capturedSource.input.aim.cameraOffset:nullptr);
    if(capturedLocal){
        AcquireSRWLockExclusive(&frameLock);
        if(captureEpoch==sourceCaptureEpoch.load()&&capturedSource.input.generation==CharacterSpawnGeneration())sourceCompletedTransition=capturedSource.transitionRevision;
        ReleaseSRWLockExclusive(&frameLock);
    }
}
uintptr_t __fastcall Recognize(void* self,void*,uintptr_t body){
    if(!inFactory || generation!=CharacterSpawnGeneration() || !Identity(body))
        return originalRecognition(self,body);
    // Called inside the engine's original full body factory/initializer. Native
    // constructors fix their own inline links, unlike memcpy of local contexts.
    clone.store(body);recognition.store(reinterpret_cast<uintptr_t>(self));
    AIMP_INFO("full-player copy: native contexts BEGIN id=%u body=%08X thread=%lu localUnchanged=%d",
        cloneId,body,GetCurrentThreadId(),LocalUnchanged());
    reinterpret_cast<Construct>(base+0x597750)(input);
    reinterpret_cast<Construct>(base+0x3B9220)(inventory);
    const auto result=privateRecognition(self,body);
    AIMP_INFO("full-player copy: recognition READY body=%08X recognition=%08X privateInput=%08X privateInventory=%08X localUnchanged=%d",
        body,reinterpret_cast<uintptr_t>(self),reinterpret_cast<uintptr_t>(input),reinterpret_cast<uintptr_t>(inventory),LocalUnchanged());
    return result;
}
uintptr_t __stdcall InputFor(uintptr_t body,uintptr_t block,uintptr_t nativeInput){
    if(generation==CharacterSpawnGeneration() && body==clone.load() && Identity(body) &&
       block==recognition.load()) {++binds;return reinterpret_cast<uintptr_t>(input);}
    return nativeInput;
}
// Native init 3CC7F3: ESI=body,EAX=recognition,ECX=input pointer. Change only
// this clone's destination value; execute BOTH displaced stores natively.
__declspec(naked) void InputBind(){
    __asm {
        pushfd
        pushad
        mov ebx,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        push ecx
        push eax
        push esi
        call InputFor
        mov [ebx+24],eax
        fxrstor [esp]
        mov esp,ebx
        popad
        popfd
        jmp dword ptr [inputBindOriginal]
    }
}
uintptr_t __fastcall RegisterPlayer(void* self,void*,uintptr_t body,uint32_t id){
    if(Bound(body)){
        ++registrations;
        AIMP_INFO("full-player copy: cut local controller registration id=%u; full player profile/services retained",cloneId);
        return 0; // Native unknown-player-ID result; do not attach local camera/input.
    }
    return originalRegister(self,body,id);
}
void __fastcall ReleaseInventory(void* self,void*,uintptr_t body){
    if(Bound(body)){
        if(!equipmentRetirementRequested.exchange(true))FullPlayerEquipmentClear();
        PlayerHidingKillNativeClear();FullPlayerHealClear();PlayerHidingNativeClear();FullPlayerThrownClear();FullPlayerExplosionClear();
        ToolNativeClear();PickupNativeClear();
        const bool worldReady=DoorCancelPending()&&DoorNativeReferencesIdle()&&ToolNativeRetireReady()&&PickupNativeRetireReady();
        if(!worldReady||!HidingReleased()||!FullPlayerHealRetireReady()||!FullPlayerThrownRetireReady()||!FullPlayerExplosionRetireReady()||!FullPlayerEquipmentRetireReady()){
            AIMP_ERR("full-player copy: native private inventory release deferred; retained native owners not retired id=%u body=%08X generation=%u; restart required",cloneId,body,generation);
            return;
        }
        ++releases;
        AIMP_INFO("full-player copy: native inventory release redirected id=%u body=%08X context=%08X localUnchanged=%d",
            cloneId,body,reinterpret_cast<uintptr_t>(inventory),LocalUnchanged());
        originalRelease(inventory,body);
        return;
    }
    originalRelease(self,body);
}
uintptr_t __fastcall SelectMeleeTarget(void* self,void*){
    const auto caller=reinterpret_cast<uintptr_t>(_ReturnAddress());
    const auto result=originalMeleeTarget(self);
    const auto body=clone.load();
    if(caller==base+0x27B881 && generation==CharacterSpawnGeneration() && Bound(body)){
        const auto container=reinterpret_cast<uintptr_t>(self);
        const auto cloneService=Word(body+0x3AD0);
        if(FullPlayerMeleePair(caller-base,container,result,local,localService,body,cloneService,
            Word(localService+0x24)==local && Word(cloneService+0x24)==body)){
            ++meleeCuts;
            uintptr_t next=0;
            if(Config::Get().ownershipSwingAtHolder){       // whoever else is in reach (holder_swing.h Hide)
                const auto word=[](uintptr_t at){return uint32_t(Word(at));};
                const auto put=[](uintptr_t at,uint32_t v){__try{*reinterpret_cast<uint32_t*>(at)=v;}__except(EXCEPTION_EXECUTE_HANDLER){}};
                bool hidden[holder_swing::kPlaces]{};
                if(holder_swing::Hide(container,uint32_t(result),hidden,word,put)){next=originalMeleeTarget(self);holder_swing::Show(container,uint32_t(result),hidden,word,put);}
                if(next==result)next=0;
            }
            AIMP_INFO("full-player copy: excluded PvP melee target=%08X container=%08X callerRva=27B881 cuts=%u; the next one is %08X",
                result,container,meleeCuts.load(),next);
            return container==cloneService+0x84?NativeEventRelayCopySwing(body,next):next; // 0: original no-target path; no damage/paired action submitted.
        }
        // The one its owner strikes on its own screen, once that is told ([net] friend_blows).
        if(Word(cloneService+0x24)==body && container==cloneService+0x84)return NativeEventRelayCopySwing(body,result);
    }
    return result;
}
uintptr_t __stdcall ViewSource(uintptr_t service,uintptr_t nativeAddress){
    const auto body=clone.load();
    if(generation==CharacterSpawnGeneration() && Bound(body) &&
       Word(body+0x3AD0)==service && Word(service+0x24)==body){
        ++viewCuts;return applyingInput?reinterpret_cast<uintptr_t>(&inputHeading):body+0x174;
    }
    return nativeAddress;
}
// Replace only the global camera-angle load with the clone's own body heading.
// Perform the original FLD (one x87 push) from the selected address, restoring
// every GPR/flag before continuing. No shared camera swap or post-update restore.
__declspec(naked) void ViewActive(){
    __asm {
        pushfd
        pushad
        mov ebx,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        add eax,204h
        push eax
        push edi
        call ViewSource
        fxrstor [esp]
        mov esp,ebx
        fld dword ptr [eax]
        popad
        popfd
        jmp dword ptr [viewActiveContinue]
    }
}
__declspec(naked) void ViewIdle(){
    __asm {
        pushfd
        pushad
        mov ebx,esp
        sub esp,528
        and esp,0fffffff0h
        fxsave [esp]
        add edx,204h
        push edx
        push edi
        call ViewSource
        fxrstor [esp]
        mov esp,ebx
        fld dword ptr [eax]
        popad
        popfd
        jmp dword ptr [viewIdleContinue]
    }
}
bool Signature(uintptr_t rva,const uint8_t* expected,size_t n){
    uint8_t got[32]{};return n<=sizeof(got)&&Copy(base+rva,got,n)&&!std::memcmp(got,expected,n);
}
// The private recognition routine names both contexts as constants: one page of code for each pair. An old page stays where it is.
bool MakeRecognition(uint8_t* newInventory,uint8_t* newInput){
    uint8_t code[sizeof(recognitionBytes)];
    if(!recognitionRead||!full_player_recognition::Make(recognitionBytes,code,static_cast<uint32_t>(base),
            reinterpret_cast<uintptr_t>(newInventory),reinterpret_cast<uintptr_t>(newInput)))return false;
    void* page=VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);if(!page)return false;
    std::memcpy(page,code,sizeof(code));DWORD old=0;
    if(!VirtualProtect(page,4096,PAGE_EXECUTE_READ,&old)){VirtualFree(page,0,MEM_RELEASE);return false;}
    FlushInstructionCache(GetCurrentProcess(),page,sizeof(code));
    privateRecognition=reinterpret_cast<Recognition>(page);return true;
}
} // namespace

namespace {
bool InstallCopyHooks();
}
// ~80 hooks (the adapters below, its own ten, audio, the arm gates): one
// activation instead of one freeze each (25 s of frozen game under CPU load), and live on return: callers arm native
// construction, recording and replay on them in the same tick.
bool FullPlayerCopyInstall(){
    if(installed)return true;
    if(used)return false;
    HookActivationBatch batch;
    const bool ok=InstallCopyHooks();
    if(!batch.Commit()&&ok){
        installed=false;used=true;
        AIMP_ERR("full-player copy: hook activation failed; nothing armed");return false;
    }
    return ok;
}
namespace {
bool InstallCopyHooks(){
    base=reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
    // Source capture queries native reserve inventory before any remote body
    // can be constructed. Install the read/isolated equipment adapter now;
    // deferring it to CopyArm would deadlock the first source baseline.
    if(!NpcPositionScopeMatches()||!FullPlayerCatalogLifetimeInstall(base)||!FullPlayerRetirementInstall(base)||!FullPlayerDeathRetirementInstall(base)||!FullPlayerEquipmentInstall(base)||!FullPlayerAimInstall(base)||!FullPlayerHealInstall(base)||!FullPlayerHealAvailable()||
       !FullPlayerThrownInstall(base)||!FullPlayerThrownAvailable()||
       !FullPlayerExplosionInstall(base)||!FullPlayerExplosionAvailable())return false;
    uint8_t (&live)[0xD8]=recognitionBytes;
    const uint8_t bind[]={0x89,0x48,0x44,0xF3,0x0F,0x11,0x40,0x08};
    const uint8_t inputCtor[]={0x53,0x56,0x57,0x8B,0xF1,0xE8,0x86,0xFD,0xFF,0xFF};
    const uint8_t registration[]={0x8B,0x09,0x8B,0x91,0xC4,0x0A,0,0};
    const uint8_t melee[]={0x55,0x8B,0xEC,0x83,0xE4,0xF0,0x83,0xEC,0x34};
    const uint8_t viewActive[]={0xD9,0x80,0x04,0x02,0,0};
    const uint8_t viewIdle[]={0xD9,0x82,0x04,0x02,0,0};
    const uint8_t update[]={0x56,0x8B,0xF1,0x8B,0x46,0x24};
    const uint8_t device[]={0x8B,0x81,0x50,0x10,0,0,0x8B,0x88,0x80,0x4A,0,0};
    uint8_t release[]={0x6A,0xFF,0x68,0,0,0,0};
    uint32_t seh=static_cast<uint32_t>(base+0xD2E560);std::memcpy(release+3,&seh,4);
    recognitionRead=Copy(base+0x38FB90,live,sizeof(live));
    if(!recognitionRead || !MakeRecognition(inventory,input) ||
       !Signature(0x3CC7F3,bind,sizeof(bind)) || !Signature(0x597750,inputCtor,sizeof(inputCtor)) ||
       !Signature(0x3A37E0,registration,sizeof(registration)) || !Signature(0x3A9FD0,release,sizeof(release)) ||
       !Signature(0x27A290,melee,sizeof(melee)) || !Signature(0x2820E6,viewActive,sizeof(viewActive)) ||
       !Signature(0x28220D,viewIdle,sizeof(viewIdle)) || !Signature(0x282830,update,sizeof(update)) ||
       !Signature(0x577090,device,sizeof(device)) || !Signature(0x5770B0,device,sizeof(device))) {
        AIMP_ERR("full-player copy: retail signatures differ; nothing armed");return false;
    }
    viewActiveContinue=base+0x2820EC;viewIdleContinue=base+0x282213;
    // Hook installation happens once, before arming. Partial installation has
    // no matching actor and therefore leaves every native call unchanged.
    installed=HookFunction(reinterpret_cast<void*>(base+0x38FB90),reinterpret_cast<void*>(&Recognize),reinterpret_cast<void**>(&originalRecognition)) &&
        HookFunction(reinterpret_cast<void*>(base+0x3CC7F3),reinterpret_cast<void*>(&InputBind),&inputBindOriginal) &&
        HookFunction(reinterpret_cast<void*>(base+0x3A37E0),reinterpret_cast<void*>(&RegisterPlayer),reinterpret_cast<void**>(&originalRegister)) &&
        HookFunction(reinterpret_cast<void*>(base+0x3A9FD0),reinterpret_cast<void*>(&ReleaseInventory),reinterpret_cast<void**>(&originalRelease)) &&
        HookFunction(reinterpret_cast<void*>(base+0x27A290),reinterpret_cast<void*>(&SelectMeleeTarget),reinterpret_cast<void**>(&originalMeleeTarget)) &&
        HookFunction(reinterpret_cast<void*>(base+0x2820E6),reinterpret_cast<void*>(&ViewActive),&viewActiveOriginal) &&
        HookFunction(reinterpret_cast<void*>(base+0x28220D),reinterpret_cast<void*>(&ViewIdle),&viewIdleOriginal) &&
        HookFunction(reinterpret_cast<void*>(base+0x282830),reinterpret_cast<void*>(&UpdateService),reinterpret_cast<void**>(&originalUpdate)) &&
        HookFunction(reinterpret_cast<void*>(base+0x577090),reinterpret_cast<void*>(&DeviceService<false>),reinterpret_cast<void**>(&originalDeviceOff)) &&
        HookFunction(reinterpret_cast<void*>(base+0x5770B0),reinterpret_cast<void*>(&DeviceService<true>),reinterpret_cast<void**>(&originalDeviceOn));
    if(!installed)used=true;
    AIMP_INFO("full-player copy: hooks=%d base=%08X recognition RVA38FB90 live=%08X privateCode=%08X; another context requires exact native retirement receipt",
        installed,base,base+0x38FB90,reinterpret_cast<uintptr_t>(privateRecognition));
    // Optional: without it the copy sounds as the engine built it ([spawn] remote_sound).
    if(installed)FullPlayerAudioInstall(base);
    if(installed)FullPlayerCopyPreinstallArmGates();
    return installed;
}
}
// The gates CopyArm needs (paired presentation, no-PvP, death) pass every call
// through until a copy exists. Every hook activation suspends all threads of the
// game and waits until each one has stopped (~130 ms each with the old system-
// wide thread snapshot, seconds when an idle-priority driver thread starved);
// the thirteen the arm used to make froze the spawning frame for up to 17 s. Activate them here, before the native load,
// in ONE freeze.
// A refusal (e.g. the escape producer is not ready yet) leaves CopyArm's own
// batched installation as before.
bool FullPlayerCopyPreinstallArmGates(){
    if(!installed)return false;
    const auto before=HookFreezeTotals();const auto started=GetTickCount();
    bool ok=false,active=false;
    {HookActivationBatch batch;
     ok=FullPlayerPairedInstall(base)&&FullPlayerDamageInstall(base)&&FullPlayerDeathInstall(base);
     active=batch.Commit();}
    const auto after=HookFreezeTotals();
    AIMP_INFO("full-player copy: arm gates preinstalled=%d active=%d in %lu ms (%u hook freezes, %u ms frozen)",
        ok,active,GetTickCount()-started,after.count-before.count,after.totalMs-before.totalMs);
    return ok&&active;
}
bool FullPlayerCopyArm(uint32_t id,const uint32_t key[2],uint32_t gen,uintptr_t player){
    if(used || !id || !key || !gen || gen!=CharacterSpawnGeneration() || !FullPlayerCopyInstall() ||
       !FullPlayerRetirementAllowsConstruction(gen)||!FullPlayerDeathRetirementAllowsConstruction())return false;
    {const auto before=HookFreezeTotals();const auto started=GetTickCount();bool ready=false,active=false;
     // Normally preinstalled (FullPlayerCopyPreinstallArmGates): no freeze here.
     FullPlayerEquipmentSetHand(Config::Get().remoteHand);
     {HookActivationBatch batch;
      ready=FullPlayerEquipmentInstall(base) && FullPlayerPairedInstall(base) && FullPlayerDamageInstall(base) && FullPlayerDeathInstall(base);
      active=batch.Commit();}
     const auto after=HookFreezeTotals();
     AIMP_INFO("full-player copy: arm gates %s in %lu ms (%u hook freezes, %u ms frozen)",
        ready&&active?"ready":"refused",GetTickCount()-started,after.count-before.count,after.totalMs-before.totalMs);
     if(!ready||!active||HookActivationBatchFailures())return false;}
    local=player;const auto world=Word(base+0x12F0C88);
    sharedInventory=Word(world+0x44);sharedInputRoot=Word(base+0x1359B44);
    localLink=Word(local+0x7C8);localRecognition=Word(local+0x31C);localService=Word(local+0x3AD0);
    if(!local || Word(local)!=base+0xEF5D80 || id==Word(local+0x50) || !localLink ||
       !localRecognition || !localService || !LocalUnchanged())return false;
    const auto retired=FullPlayerRetirementRead();
    if(retired.consumedSerial&&gen!=retired.receipt.owner.generation&&
       !FullPlayerCatalogLifetimeClaimConstruction(retired.consumedSerial,gen,id,key))return false;
    cloneId=id;pair[0]=key[0];pair[1]=key[1];generation=gen;used=true;departure.Reset();retireBlocker="";spectate_gate::parked=0;retireSince=goneSince=0;withdrawn=holdsForgotten=holdsLetGo=false;drainLetsGo=twinBodyStays=false;
    AcquireSRWLockExclusive(&frameLock);
    remote.consumed=true;remoteSnapshot.constructionAttempted=true;
    ReleaseSRWLockExclusive(&frameLock);
    AIMP_INFO("full-player copy: ARMED generation=%u id=%u pair=%08X/%08X local=%08X; original THE_PLAYER request, native full factory",
        gen,id,key[0],key[1],local);
    AIMP_INFO("full-player copy: local baseline recognition=%08X service=%08X inventory=%08X input=%08X link=%08X",
        localRecognition,localService,sharedInventory,sharedInputRoot+0x48,localLink);
    return true;
}
void FullPlayerCopyFactoryEnter(const void* descriptor){
    inFactory=false;uint8_t request[0xF0];
    if(!installed || !cloneId || generation!=CharacterSpawnGeneration() ||
       !Copy(reinterpret_cast<uintptr_t>(descriptor),request,sizeof(request)))return;
    uint32_t id=0,key[2]{};std::memcpy(&id,request,4);std::memcpy(key,request+0x28,8);
    inFactory=id==cloneId&&key[0]==pair[0]&&key[1]==pair[1]&&request[0x4C]==1&&
        !std::memcmp(request+0xA4,"THE_PLAYER\0",11);
}
void FullPlayerCopyFactoryExit(uintptr_t body){
    if(inFactory){
        AIMP_INFO("full-player copy: full native factory RETURN body=%08X id=%u owned=%d localUnchanged=%d thread=%lu",
            body,cloneId,Bound(body),LocalUnchanged(),GetCurrentThreadId());
        nextReport=0;
        if(Bound(body)){
            const auto controller=Word(body+0x1100);uintptr_t empty=0;
            if(controller&&Word(controller+0x1528)==body)retainedAimController.compare_exchange_strong(empty,controller);
            // Its sound component was built as the local player's (spec+1F set at
            // factory time); give it the engine's other-player Character_Type.
            FullPlayerAudioCopyCreated(body);
            FullPlayerOwnershipAttach(body);
        }
    }
    inFactory=false;
}
namespace {
void RemoteReason(const char* why){strcpy_s(remoteSnapshot.reason,why);}
// Caller holds frameLock. Preserve the first actual refusal across subsequent
// stop/retire reasons; a new native lifetime resets the containing snapshot.
void RemoteFailure(const char* why){
    if(!remoteSnapshot.firstFailureReason[0]){
        remoteSnapshot.firstFailureAt=GetTickCount();
        remoteSnapshot.firstFailurePhase=remoteSnapshot.phase;
        strcpy_s(remoteSnapshot.firstFailureReason,why);
    }
    RemoteReason(why);
}
// The first reason a sealed dead copy's destroy is refused, logged once per change.
bool DeadDispatchRefused(const char* why){
    static const char* last=nullptr;
    if(why!=last){last=why;AIMP_INFO("full-player copy: sealed dead copy destroy waits: %s",why);}
    return false;
}
bool DispatchSealedDeadPlayer(const FullPlayerNativeContext& pinned,void* armed){
    // Called under the death receipt's CATHODE/execution fence. Recheck the
    // existing borrower/input/spawn guards here, not only before Ready().
    // `armed`: an unstarted death (FullPlayerDeathRetirementTryDispatchUnstarted)
    // still holds its weapon controller, like a living copy.
    AimRetirementAccess aimAccess(true,armed==nullptr);if(!aimAccess.held)return DeadDispatchRefused("aim_retirement_access");
    FullPlayerNativeContext current;
    if(!FullPlayerCopyContext(current,false)||current.body!=pinned.body||current.id!=pinned.id||
       current.generation!=pinned.generation||current.base!=pinned.base||current.local!=pinned.local||
       current.localId!=pinned.localId||current.inventory!=pinned.inventory)return DeadDispatchRefused("context_changed");
    if(NativePlayerHealthTerminalDrainActive())return DeadDispatchRefused("terminal_drain_active");
    if(NpcPairedNativeBusy()||!NpcLifecycleNativeQuiescent()||NpcReplicaNativeRead().activeOwners||NpcReplicaNativeRead().ownedRequests||
       AlienReplicaNativeBusy()||!AlienPerceptionQuiescent())return DeadDispatchRefused("npc_or_alien_busy");
    if(!DoorCancelPending()||!DoorNativeReferencesIdle()||!ToolNativeRetireReady()||!PickupNativeRetireReady())
        return DeadDispatchRefused("world_references_busy");
    if(!HidingReleased()||!FullPlayerHealRetireReady()||!FullPlayerThrownRetireReady()||
       !FullPlayerExplosionRetireReady()||!FullPlayerEquipmentRetireReady())return DeadDispatchRefused("player_systems_busy");
    const auto spawn=CharacterSpawnGetSnapshot();
    AcquireSRWLockShared(&frameLock);
    const bool retained=!remote.active&&remoteRetireQueued&&remote.consumed&&generation==pinned.generation&&
        clone.load()==pinned.body&&cloneId==pinned.id;
    const bool neutral=nativeNeutralLease.load()==inputLease.load();
    ReleaseSRWLockShared(&frameLock);
    if(!retained)return DeadDispatchRefused("remote_not_retired");
    if(!neutral)return DeadDispatchRefused("input_lease_not_neutral");
    if(spawn.generation!=pinned.generation||spawn.requestedId!=pinned.id||spawn.body!=pinned.body||!spawn.verified)
        return DeadDispatchRefused("spawn_record_changed");
    if(!FullPlayerRetirementBegin(pinned,reinterpret_cast<uintptr_t>(input),recognition.load(),Word(pinned.body+0x3AD0)))
        return DeadDispatchRefused("core_retirement_begin_refused");
    CharacterSpawnDespawn();const bool dispatched=CharacterSpawnGetSnapshot().requestedId==0;
    AcquireSRWLockExclusive(&frameLock);
    if(dispatched){remoteRetireQueued=false;remoteSnapshot.nativeDestroyDispatched=true;remoteSnapshot.bound=false;
        remoteSnapshot.rootValid=remoteSnapshot.physicsValid=false;RemoteReason("sealed_dead_native_destroy_dispatched");}
    ReleaseSRWLockExclusive(&frameLock);return dispatched;
}
// The input service of a body in a scripted command does not run: its private input is neutralized here, with every
// native reader of it kept out, as for a dead copy (NeutralizeDeadInput).
bool NeutralizeStalled(uintptr_t body){
    FullPlayerInputPhaseGate::Drain inputDrain(privateInputPhase);if(!inputDrain.held||!Bound(body)||!LocalUnchanged())return false;
    AcquireSRWLockExclusive(&frameLock);const auto lease=inputLease.load();const bool ours=lease&&!remote.active&&remote.consumed;
    if(ours){remoteTransitionHead=remoteTransitionCount=0;remoteSnapshot.transitionQueued=0;full_player_input::Neutral(input);
        inputConsumer={};inputConsumerLease=lease;privatePresented={};latest={};pairedInbox.Clear();
        if(nativeNeutralLease.load()!=lease){nativeNeutralLease=lease;++nativeNeutralSerial;}}
    ReleaseSRWLockExclusive(&frameLock);if(ours)FullPlayerOwnershipPublishHeading(body,false,0);return ours;
}
constexpr uint8_t kHiddenSet[]={0x53,0x8B,0x5C,0x24,0x08,0x56,0x8B,0xF1,0x8D,0x8E,0xF0,0x03,0x00,0x00,0x88,0x9E};
// Hidden and nobody's target while it waits (the game's own invisibility, 38B140; the same the hiding spots use).
void ParkCopy(uintptr_t body){
    if(spectate_gate::parked.load()==body)return;
    using FlagFn=void(__thiscall*)(void*,uint8_t);
    if(!Signature(0x38B140,kHiddenSet,sizeof(kHiddenSet)))return;
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);EnterCriticalSection(section);
    __try{reinterpret_cast<FlagFn>(base+0x38B140)(reinterpret_cast<void*>(body),1);}__except(EXCEPTION_EXECUTE_HANDLER){}
    LeaveCriticalSection(section);
    spectate_gate::parked=body;AIMP_WARN("full-player copy: the body the partner left behind (%08X) cannot be removed yet (%s); hidden and no NPC's target",body,retireBlocker.load());
}
std::atomic<bool> copyNpcsStay{false};
void PollRemote(){
    const uint32_t currentGen=CharacterSpawnGeneration(),now=GetTickCount();
    if(twinDestroy.load()&&twinDestroy.exchange(false))AIMP_WARN("twin: the engine destroys the copy's body: %s",CharacterSpawnTwinDestroy()?"asked":"refused");
    bool shouldSpawn=false,shouldRetire=false;
    FullPlayerRemoteState spawnState;
    AcquireSRWLockExclusive(&frameLock);
    if(remote.active&&remote.generation!=currentGen){
        remote.Retire();inputLease=remote.lease;remoteSnapshot.baseline=remoteSnapshot.placed=false;
        RemoteFailure("load_changed_restart_required");
    }
    if(remote.active&&remoteSpawnQueued){
        if(remote.Fresh(currentGen,now)){
            spawnState=remote.latest;
            remoteSpawnQueued=false;remoteSpawnStarted=true;remoteSpawnAt=now;shouldSpawn=true;
        }else RemoteReason("waiting_fresh_peer_baseline_before_native_construction");
    }
    shouldRetire=remoteRetireQueued;
    if(shouldRetire)FullPlayerTraversalRetire();
    ReleaseSRWLockExclusive(&frameLock);
    if(shouldSpawn){
        // Existing captured THE_PLAYER request + asynchronous native factory.
        // [spawn] remote_appearance selects display + skeleton only (default
        // first_person); the player anim set is always kept, and an
        // unregistered display template falls back to the original recipe.
        CharacterSpawnFullPlayerCopyAt(spawnState.root,spawnState.input.aim.bodyYaw);
        AcquireSRWLockExclusive(&frameLock);
        if(!used)RemoteReason("native_spawn_preflight_refused");
        ReleaseSRWLockExclusive(&frameLock);
    }
    const auto body=clone.load();
    const auto ownership=FullPlayerOwnershipRead();
    const bool exact=generation==currentGen&&Bound(body)&&LocalUnchanged();
    AcquireSRWLockExclusive(&frameLock);
    if(remote.active){
        if(used&&generation!=remote.generation){
            remote.Retire();inputLease=remote.lease;RemoteFailure("native_context_generation_changed_restart_required");
        }else if(body&&!exact){
            const char* change=LocalChange();remoteSnapshot.localChange=change?change:(Bound(body)?"":"copy_binding");
            AIMP_WARN("full-player copy: native actor replaced (%s); restart required",remoteSnapshot.localChange[0]?remoteSnapshot.localChange:"generation");
            remote.Retire();inputLease=remote.lease;RemoteFailure("native_actor_replaced_restart_required");
        }else if(exact){
            if(!(Word(body+0x33C)&0xFFFF)||!(Word(local+0x33C)&0xFFFF)){
                remoteSnapshot.localDied=!(Word(local+0x33C)&0xFFFF);
                remote.Retire();inputLease=remote.lease;remoteRetireQueued=true;
                RemoteReason("player_death_restart_required");
            }else if(ownership.mode!=OwnershipMode::Window||!ownership.attached||
                     !ownership.yawGates||!ownership.updateGate||!ownership.aiGate||!ownership.actionGate||!ownership.weaponInputGates){
                remote.Retire();inputLease=remote.lease;remoteRetireQueued=true;
                RemoteFailure("native_ownership_gate_lost_restart_required");
            }else if(!remoteSnapshot.bound){
                remoteSnapshot.bound=true;remoteSnapshot.actorId=cloneId;
                RemoteReason("bound_waiting_native_physical_baseline");
            }
        }else if(remoteSpawnStarted&&uint32_t(now-remoteSpawnAt)>session_timeouts::kBootstrapReadyMs){
            // Was 10 s: spawning streams the body's assets, which a slow or
            // memory-starved PC can stretch. Admission itself is bounded by the
            // same 45 s (session.cpp gameplay_bootstrap_native_ready_timeout).
            remote.Retire();inputLease=remote.lease;remoteRetireQueued=used;
            RemoteFailure(used?"native_spawn_timeout_restart_required":"native_spawn_unavailable");
        }
    }
    if(!remote.active)remoteSnapshot.baseline=remoteSnapshot.placed=false;
    ReleaseSRWLockExclusive(&frameLock);
    // Native destroy is queued only for the exact body still owned by our
    // factory. A load/replacement drops retirement without calling the new actor.
    if(shouldRetire){
        if(NativePlayerHealthTerminalDrainActive())return;
        // Pair cancellation is asynchronous in its original actor phase. Keep
        // the exact player body/context alive until those native owners retire.
        // Never call pair code under frameLock: it may finish our input hold.
        // The own player is replaced (net/local_swap.h): the NPC channel goes on, and only a grab that is on would be ended.
        const bool npcsStay=copyNpcsStay.load();if(!npcsStay||NpcPairedNativeBusy())NpcPairedNativeClear();
        const bool twinStays=twinBodyStays.load()&&generation==currentGen;
        const bool pairedBusy=NpcPairedNativeBusy()||twinStays;
        if(!retireSince)retireSince=now?now:1;
        const uint32_t retiringMs=now-retireSince;
        // None of these waits is for ever (joinable_policy.h): what a feature still holds is forgotten first, then no longer asked for.
        // Not so a grab: the engine has the body in its hands, and a body destroyed there could take the host's game with it.
        if(retiringMs>=joinable::kForgetMs&&!holdsForgotten){holdsForgotten=true;PartnerForget("",false);}
        const bool letGo=retiringMs>=joinable::kLetGoMs||drainLetsGo.load();
        const auto npc=NpcReplicaNativeRead();
        const bool npcBusy=(!npcsStay&&(npc.activeOwners||npc.ownedRequests||!NpcLifecycleNativeQuiescent()))||AlienReplicaNativeBusy()||!AlienPerceptionQuiescent();
        if(!equipmentRetirementRequested.exchange(true))FullPlayerEquipmentClear();
        // The equipment goes first (a dead body must be unarmed: death retirement
        // DeadBody, +1100 == 0), but the private identity and hiding graphs that the
        // native death phase pins stay until that death completed and stabilized
        // (a host retiring a dead copy without the terminal drain). Bounded.
        if(FullPlayerCopyDeathSettling())return;
        PlayerHidingKillNativeClear();FullPlayerHealClear();PlayerHidingNativeClear();
        FullPlayerThrownClear();
        FullPlayerExplosionClear();
        // Authored interactions can retain the exact peer context or callback
        // ancestry. Revoke their ingress before allowing native destruction;
        // their existing native phases release references on the same lifetime.
        ToolNativeClear();PickupNativeClear();
        if(letGo&&!pairedBusy&&(npcBusy||!FullPlayerEquipmentRetireReady()||!HidingReleased()||!FullPlayerHealRetireReady()||!FullPlayerThrownRetireReady()||
           !FullPlayerExplosionRetireReady()||!DoorNativeReferencesIdle()||!ToolNativeRetireReady()||!PickupNativeRetireReady())&&!holdsLetGo){holdsLetGo=true;
            AIMP_WARN("full-player copy: its body is removed after %u s although something of it has not ended (%s)",retiringMs/1000,retireBlocker.load());}
        const bool worldBusy=!DoorCancelPending()||!DoorNativeReferencesIdle()||!ToolNativeRetireReady()||!PickupNativeRetireReady();
        const bool hidingBusy=!HidingReleased()||!FullPlayerHealRetireReady();
        const bool thrownBusy=!FullPlayerThrownRetireReady();
        const bool explosionBusy=!FullPlayerExplosionRetireReady();
        const bool equipmentBusy=!FullPlayerEquipmentRetireReady();
        AcquireSRWLockExclusive(&frameLock);
        remoteSnapshot.cleanupDeferredForPaired=pairedBusy;remoteSnapshot.cleanupDeferredForNpc=npcBusy;
        remoteSnapshot.cleanupDeferredForEquipment=equipmentBusy||thrownBusy||explosionBusy;
        remoteSnapshot.cleanupDeferredForWorld=worldBusy;
        ReleaseSRWLockExclusive(&frameLock);
        if(pairedBusy||(!letGo&&(npcBusy||equipmentBusy||hidingBusy||thrownBusy||explosionBusy||worldBusy))){
            // Which owner holds a retiring copy (logged when it changes).
            static const char* lastHold=nullptr;
            const char* hold=twinStays?"twin_body_stays":pairedBusy?NpcPairedNativeBusyReason():npcBusy?"npc_or_alien":equipmentBusy?"equipment":
                hidingBusy?"hiding":thrownBusy?"thrown":explosionBusy?"explosion":"world";
            retireBlocker=hold;if(const auto body=clone.load();body&&exact){bool forced;departure.Due(body,false,false,false,GetTickCount(),forced);if(departure.Park(GetTickCount()))ParkCopy(body);}
            if(hold!=lastHold){lastHold=hold;AIMP_INFO("full-player copy: retirement waits for %s%s",pairedBusy?"paired encounter: ":"",hold);}
            return;
        }
        const auto spawn=CharacterSpawnGetSnapshot();
        const auto mode=exact?Word(body+0x2CF0):0;
        const bool ordinary=exact&&(Word(body+0x33C)&0xFFFF)&&!(Word(body+0x294)>>24)&&mode!=5&&mode!=9;
        FullPlayerNativeContext deadContext;
        // A dead body whose native death never comes to an end is removed as any other in the end (no seal, no DEAD receipt).
        const bool deadForced=retiringMs>=joinable::kDeadLetGoMs;
        const bool dead=exact&&!deadForced&&!(Word(body+0x33C)&0xFFFF)&&FullPlayerCopyContext(deadContext,false);
        if(dead){
            // HP0 alone cannot authorize destruction. Require original body
            // death, stable native DEAD and a frozen authoritative seal.
            static int armedTag=1;
            if(!FullPlayerDeathRetirementTryDispatch(deadContext,&DispatchSealedDeadPlayer,nullptr))
                FullPlayerDeathRetirementTryDispatchUnstarted(deadContext,&DispatchSealedDeadPlayer,&armedTag);
        }else if(bool forced=false;exact&&((Word(body+0x33C)&0xFFFF)||deadForced)&&spawn.generation==generation&&spawn.requestedId==cloneId&&spawn.body==body&&spawn.verified&&
           departure.Due(body,ordinary,nativeNeutralLease.load()==inputLease.load(),(mode==5)&&!(Word(body+0x294)>>24),GetTickCount(),forced)&&
           (nativeNeutralLease.load()==inputLease.load()||NeutralizeStalled(body))){
            if(forced)AIMP_WARN("full-player copy: the partner left in a scripted or stalled state (mode %u); its body is removed as the game's own despawn does",mode);
            AimRetirementAccess aimAccess(true);if(!aimAccess.held){retireBlocker="aim_phase";return;}
            FullPlayerNativeContext retiring;const bool known=FullPlayerCopyContext(retiring,false);
            if(!known||!FullPlayerRetirementBegin(retiring,reinterpret_cast<uintptr_t>(input),
                    recognition.load(),Word(body+0x3AD0))){
                if(known&&FullPlayerRetirementBeginWaits()){   // its receipt may still come: destroyed without one, no copy could follow
                    retireBlocker=FullPlayerRetirementBeginRefusal();if(departure.Park(GetTickCount()))ParkCopy(body);return;}
                AcquireSRWLockExclusive(&frameLock);RemoteReason("native_retirement_identity_or_reference_admission_failed");
                ReleaseSRWLockExclusive(&frameLock);
                // Missing reuse proof must not prevent the existing one-shot
                // native body cleanup. Its contexts are abandoned afterwards (FullPlayerCopyStartOver).
            }
            CharacterSpawnDespawn();
            const bool dispatched=CharacterSpawnGetSnapshot().requestedId==0;
            AcquireSRWLockExclusive(&frameLock);
            remoteRetireQueued=false;remoteSnapshot.nativeDestroyDispatched=dispatched;
            if(dispatched){
                // Retain the last coordinates as history, but no live actor or
                // physical binding is claimed after the destroy dispatch.
                remoteSnapshot.bound=false;
                remoteSnapshot.rootValid=remoteSnapshot.physicsValid=false;
            }
            if(!dispatched)RemoteReason("native_detach_refused_restart_required");
            ReleaseSRWLockExclusive(&frameLock);
        }else if(exact){
            // Not yet: say what it is, and after a while take the body out of sight.
            retireBlocker=!(Word(body+0x33C)&0xFFFF)?"dead_body":!spawn.verified||spawn.body!=body?"spawn_record":!ordinary?"scripted_or_falling_body":"input_not_neutral";
            if(departure.Park(GetTickCount()))ParkCopy(body);
        }else if(Config::Get().spawnGuard&&!body&&used.load()&&currentGen==generation&&spawn.requestedId==cloneId&&CharacterSpawnWithdraw()){
            // It never got a body: the level was full. Until 0.10.37 only the host's next load was an end to that.
            withdrawn=true;AcquireSRWLockExclusive(&frameLock);remoteRetireQueued=false;ReleaseSRWLockExclusive(&frameLock);
        }else if(currentGen!=generation||(body&&!exact)){
            AcquireSRWLockExclusive(&frameLock);remoteRetireQueued=false;ReleaseSRWLockExclusive(&frameLock);
        }
    }
}
}
void FullPlayerCopyLetGo(){drainLetsGo=true;}
void FullPlayerCopyTwinStays(){twinBodyStays=true;}
void FullPlayerCopyNpcsStay(bool on){copyNpcsStay=on;}
const char* FullPlayerCopyRetireBlocker(){
    if(!used.load())return "";
    const auto receipt=FullPlayerRetirementRead();
    if(receipt.failed)return receipt.reason;
    if(receipt.active&&!receipt.ready)return receipt.receipt.bodyDestroyed?FullPlayerEquipmentRetirementRead().reason:receipt.reason;
    return retireBlocker.load();}
FullPlayerCopyRest FullPlayerCopyRestRead(){
    // Session tick, with no partner admitted. What stays of the last copy decides whether the next one can be built.
    AcquireSRWLockShared(&frameLock);const bool active=remote.active;ReleaseSRWLockShared(&frameLock);
    joinable::Copy in;const uint32_t now=GetTickCount(),current=CharacterSpawnGeneration();const auto receipt=FullPlayerRetirementRead();
    in.active=active;in.used=used.load();in.generation=current;in.retired=receipt.consumedSerial!=0;
    in.of=in.used?generation:in.retired?receipt.receipt.owner.generation:0;
    in.carried=!in.used&&FullPlayerCatalogLifetimeReservedFor(current);
    const auto equipment=FullPlayerEquipmentRetirementRead();
    if(!in.used&&in.retired&&in.of==current)in.without=equipment.absent;
    if(in.used&&in.of==current&&!active){
        const auto body=clone.load();   // 0: asked for, never seen: the engine may still build it, and only its own world's end is an end to that
        const bool there=body?CharacterSpawnRegistered(body,cloneId):!withdrawn;
        if(there)goneSince=0;else if(!goneSince)goneSince=now?now:1;
        in.goneMs=goneSince?std::max<uint32_t>(now-goneSince,1):0;in.failed=receipt.failed||!receipt.active;in.ready=receipt.ready;
    }else goneSince=0;
    in.deathLatched=!in.used&&FullPlayerDeathRetirementRead().owner.body&&!FullPlayerDeathRetirementAllowsConstruction();
    in.waitedMs=retireSince?now-retireSince:0;
    const auto rest=joinable::Rest(in);restShown=joinable::Name(rest);return rest;
}
bool FullPlayerCopyAllowed(uint32_t gen){return !installed||(FullPlayerRetirementAllowsConstruction(gen)&&FullPlayerDeathRetirementAllowsConstruction());}
bool FullPlayerCopyNone(){
    AcquireSRWLockShared(&frameLock);const bool active=remote.active;ReleaseSRWLockShared(&frameLock);
    return !active&&!used.load()&&FullPlayerCopyRestRead()==FullPlayerCopyRest::None;}
const char* FullPlayerCopyRestName(){return restShown.load();}
unsigned FullPlayerCopyStartOvers(){return startOvers.load();}
bool FullPlayerCopyLost(){const auto rest=FullPlayerCopyRestRead();return rest==FullPlayerCopyRest::NewWorld||rest==FullPlayerCopyRest::Abandon;}
const char* FullPlayerCopyStartOver(const char* why){
    if(!installed||!base||!Word(base+0x134EF40))return "native_hooks";
    auto* section=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
    struct Native {CRITICAL_SECTION* s;explicit Native(CRITICAL_SECTION* c):s(c){EnterCriticalSection(s);}~Native(){LeaveCriticalSection(s);}} native(section);
    const auto current=CharacterSpawnGeneration();
    {AcquireSRWLockShared(&frameLock);const bool active=remote.active;ReleaseSRWLockShared(&frameLock);if(active)return "partner_copy_active";}
    const bool had=used.load();const auto of=generation;const auto oldBody=clone.load();const auto oldId=cloneId;
    if(had&&of==current&&(oldBody?CharacterSpawnRegistered(oldBody,oldId):!withdrawn))return "partner_copy_body";
    // The next pair first: without it nothing is given up.
    PrivateContexts* next=nullptr;
    if(had){next=static_cast<PrivateContexts*>(VirtualAlloc(nullptr,sizeof(PrivateContexts),MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE));if(!next)return "no_memory_for_another_copy";}
    const auto refuse=[&](const char* name){if(next)VirtualFree(next,0,MEM_RELEASE);return name;};
    AimRetirementAccess aimAccess;if(!aimAccess.held)return refuse("aim_phase");
    if(!FullPlayerEquipmentStartOver())return refuse("equipment_callback");
    if(!FullPlayerDeathRetirementStartOver())return refuse("death_phase");
    if(!FullPlayerCatalogLifetimeStartOver())return refuse("catalog_callback");
    if(!FullPlayerRetirementStartOver())return refuse("native_retirement_phase_busy");
    if(next&&!MakeRecognition(next->inventory,next->input))return refuse("private_recognition");
    FullPlayerOwnershipRetirementComplete(oldBody,of);FullPlayerAimStartOver();CharacterSpawnStartOver();
    AcquireSRWLockExclusive(&frameLock);
    if(next){inventory=next->inventory;input=next->input;++abandonedContexts;}
    const auto lease=inputLease.fetch_add(1)+1;remote=full_player_remote::Inbox{};remote.lease=lease?lease:inputLease.fetch_add(1)+1;
    privatePresented={};privateConsumed={};latest={};pairedInbox.Clear();remoteTransitionHead=remoteTransitionCount=0;
    remotePhysics={};remoteSpawnQueued=remoteSpawnStarted=remoteRetireQueued=false;remoteSnapshot={};remoteSnapshot.inputRevoked=true;RemoteReason("started_over");
    clone=0;recognition=0;cloneId=0;pair[0]=pair[1]=0;generation=0;used=false;retainedAimController=0;
    remoteBoundService=remoteBoundLink=0;equipmentRetirementRequested=false;
    ReleaseSRWLockExclusive(&frameLock);
    retireSince=goneSince=0;withdrawn=holdsForgotten=holdsLetGo=false;retireBlocker="";departure.Reset();spectate_gate::parked=0;++startOvers;
    if(had)AIMP_WARN("full-player copy: %s: the last copy (id %u, generation %u, body %08X) is abandoned: its contexts, catalog and graphs stay allocated and are never used again; "
        "the next copy gets its own (generation %u, %u abandoned so far)",why,oldId,of,oldBody,current,abandonedContexts);
    else AIMP_INFO("full-player copy: %s: what the last one kept for the next is dropped; the next copy starts as the first of a process (generation %u)",why,current);
    return "";
}
bool FullPlayerCopyDeathSettling(){
    if(!Config::Get().deathRejoin)return false; // 0.9.6: the session ends on a death
    static uintptr_t waitBody=0;static uint32_t waitSince=0;
    const auto dying=clone.load();if(!dying||generation!=CharacterSpawnGeneration()||!Bound(dying)||(Word(dying+0x33C)&0xFFFF))return false;
    const auto d=FullPlayerDeathRetirementRead();
    if((d.owner.body&&d.owner.body!=dying)||d.failed||d.dispatched||(d.completed&&d.stable))return false;
    if(FullPlayerDeathRetirementUnstartedStalled())return false; // a Joe's strangle: the death never starts
    const auto now=GetTickCount();if(waitBody!=dying){waitBody=dying;waitSince=now;}
    return uint32_t(now-waitSince)<60000;
}
void FullPlayerCopyPoll(){
    FullPlayerCopyCompleteRetirement();
    DWORD foregroundPid=0;GetWindowThreadProcessId(GetForegroundWindow(),&foregroundPid);
    const bool hasFocus=foregroundPid==GetCurrentProcessId();
    if(focused.exchange(hasFocus)&&!hasFocus){
        AcquireSRWLockExclusive(&frameLock);
        // Foreground ownership gates this machine's transmitted input. Remote
        // movement belongs to the admitted peer and has its own expiry clock.
        if(!remote.active)++inputLease;
        latest={};pairedInbox.Clear();localState={};ReleaseSRWLockExclusive(&frameLock);
    }
    PollRemote();
    const auto body=clone.load();const auto now=GetTickCount();
    if(!body || now-nextReport<DiagnosticPeriodMs(1000))return;nextReport=now;
    if(generation!=CharacterSpawnGeneration() || !Bound(body))return;
    const auto block=recognition.load(),service=Word(body+0x3AD0),weapon=Word(body+0x1100),profile=Word(body+0x64);
    const auto action=Word(body+0x36C);
    unsigned pending=0,dropped=0;
    AcquireSRWLockShared(&frameLock);pending=pairedInbox.count;dropped=pairedInbox.dropped;ReleaseSRWLockShared(&frameLock);
    AIMP_INFO("full-player paired ingress: queued=%u pending=%u dropped=%u changedAction=%u foreign=%u otherCallerRva=%08X crossThread=%u",
        pairedQueued.load(),pending,dropped,pairedExpired.load(),pairedForeign.load(),pairedOtherCaller.load(),pairedCrossThread.load());
    AIMP_INFO("full-player paired readback: id=%u localHP=%u cloneHP=%u healthOwner=%08X localHealthOwner=%08X recognized=%u action=%08X actionVtRva=%08X flags=%02X input15=%02X actorFlags=%08X visits=%u open=%u thread=%lu",
        cloneId,Word(local+0x33C)&0xFFFF,Word(body+0x33C)&0xFFFF,Word(body+0x344),Word(local+0x344),
        Word(block+0x48)&0xFF,action,action?Word(action)-base:0,action?Word(action+8)&0xFF:0,input[0x3FC],
        Word(body+0x298),pairedVisits.load(),pairedOpen.load(),pairedThread.load());
    AIMP_INFO("full-player copy: READBACK generation=%u id=%u body=%08X profileFlags=%08X rec=%08X recInput=%08X recInventory=%08X inventoryOwner=%08X service=%08X serviceOwner=%08X weapon=%08X weaponOwner=%08X localUnchanged=%d binds=%u registrationCuts=%u releases=%u HP=%u meleeCuts=%u viewCuts=%u",
        generation,cloneId,body,Word(profile+0x1C),block,Word(block+0x44),Word(block+0x3C),Word(reinterpret_cast<uintptr_t>(inventory)+0x3BC0),
        service,Word(service+0x24),weapon,Word(weapon+0x1528),LocalUnchanged(),binds.load(),registrations.load(),releases.load(),Word(body+0x33C)&0xFFFF,meleeCuts.load(),viewCuts.load());
    full_player_input::Frame frame;bool remoteInput=false;
    AcquireSRWLockShared(&frameLock);remoteInput=remote.active;frame=remoteInput?remote.latest.input:latest;ReleaseSRWLockShared(&frameLock);
    float root[3]{},direction[3]{};Copy(body+0x70,root,sizeof(root));Copy(service+0x40,direction,sizeof(direction));
    AIMP_INFO("full-player input: active=%d captured=%u applied=%u neutral=%u updates=%u thread=%lu seq=%u age=%u axes=%.3f/%.3f gate=%u root=%.3f/%.3f/%.3f direction=%.3f/%.3f/%.3f recFlags=%02X; movement input/readback, gameplay outcomes separate",
        remoteInput||LoopbackActive(now),inputCaptured.load(),inputApplied.load(),inputNeutral.load(),inputUpdates.load(),inputThread.load(),frame.sequence,
        frame.sequence?now-frame.capturedMs:0,frame.lateral,frame.forward,frame.direction,root[0],root[1],root[2],direction[0],direction[1],direction[2],Word(block)&0xFF);
}
const char* FullPlayerCopyLoopback(bool enable){
    AcquireSRWLockShared(&frameLock);const bool owned=remote.active||remote.restartRequired;ReleaseSRWLockShared(&frameLock);
    if(owned)return "remote_player_owns_input_restart_required_after_retirement";
    if(!enable){
        loopbackUntil=0;++inputLease;
        AcquireSRWLockExclusive(&frameLock);latest={};pairedInbox.Clear();ReleaseSRWLockExclusive(&frameLock);
        return "stopping_at_native_input_phase";
    }
    const auto body=clone.load();
    if(generation!=CharacterSpawnGeneration() || !Bound(body) || !LocalUnchanged() || !(Word(body+0x33C)&0xFFFF))
        return "no_verified_full_player_copy";
    loopbackUntil=0;++inputLease;
    AcquireSRWLockExclusive(&frameLock);latest={};pairedInbox.Clear();ReleaseSRWLockExclusive(&frameLock);
    loopbackUntil=GetTickCount()+120000;
    AIMP_INFO("full-player input: explicit local loopback armed120s generation=%u id=%u; phaseRva=282830 live=%08X privateInput=%08X; focus loss/250ms stale data neutralize",
        generation,cloneId,base+0x282830,reinterpret_cast<uintptr_t>(input));
    return "local_input_loopback_armed_120_seconds";
}
bool FullPlayerCopyContext(FullPlayerNativeContext& out,bool requireAlive){
    out={};const auto body=clone.load();
    if(generation!=CharacterSpawnGeneration()||!Bound(body)||!LocalUnchanged()||
       (requireAlive&&(!(Word(body+0x33C)&0xFFFF)||!(Word(local+0x33C)&0xFFFF))))return false;
    out={base,body,local,reinterpret_cast<uintptr_t>(inventory),generation,cloneId,Word(local+0x50)};return true;
}
namespace {
using DeadInputReceipt=bool(*)(const FullPlayerNativeContext&,uintptr_t,uint64_t);
uint32_t NeutralizeDeadInput(const FullPlayerNativeContext& owner,uintptr_t service,uint64_t token,DeadInputReceipt receipt,bool quiet,const char*& why){
    FullPlayerInputPhaseGate::Drain inputDrain(privateInputPhase);if(!inputDrain.held){why="input_phase_drain_unavailable";return 0;}
    FullPlayerNativeContext current;
    if(!receipt(owner,service,token)){why="death_receipt_not_current";return 0;}
    if(!FullPlayerCopyContext(current,false)||
       current.base!=owner.base||current.body!=owner.body||current.local!=owner.local||current.inventory!=owner.inventory||
       current.id!=owner.id||current.localId!=owner.localId||current.generation!=owner.generation){why="copy_context_changed";return 0;}
    if(service!=Word(owner.body+0x3AD0)||Word(service+0x24)!=owner.body||Word(service)!=base+0xEB19F0){why="input_service_changed";return 0;}
    // The dead copy's native death empties its private input's action rows
    // (+1054, the row count native readers loop over: 97D030/97DC60): 41 -> 0,
    // measured live. An input with no rows is
    // inert; the quiet path accepts it (our neutral writes stay in our store).
    const auto rows=Word(reinterpret_cast<uintptr_t>(input)+0x1054);
    if(Word(recognition.load()+0x44)!=reinterpret_cast<uintptr_t>(input)||Word(reinterpret_cast<uintptr_t>(input))!=base+0xFE3B28||
       (rows!=41&&!(quiet&&rows==0))){why="private_input_unbound";
        static bool logged=false;
        if(!logged){logged=true;AIMP_INFO("full-player copy: dead copy private input readback rec=%08X rec+44=%08X input=%08X vtRva=%08X count=%u",
            recognition.load(),Word(recognition.load()+0x44),reinterpret_cast<uintptr_t>(input),Word(reinterpret_cast<uintptr_t>(input))-base,
            Word(reinterpret_cast<uintptr_t>(input)+0x1054));}
        return 0;}
    // An unstarted death (FullPlayerDeathRetirementQuietUnstarted) is still armed: its release frees the weapon.
    if((Word(owner.body+0x33C)&65535)||(Word(owner.body+0x1100)&&!(quiet&&FullPlayerDeathRetirementQuietUnstarted()))){why="body_not_dead_unarmed";return 0;}
    AcquireSRWLockExclusive(&frameLock);
    const auto lease=inputLease.load();
    // A quiet dead copy's input is never updated again: transitions queued before
    // the kill and a paired/scripted hold that the death ended are dropped, not
    // waited for (nothing will ever consume or release them on that body).
    if(quiet&&lease&&!remote.active&&remote.consumed){
        remoteTransitionHead=remoteTransitionCount=0;remoteSnapshot.transitionQueued=0;}
    why=!lease?"no_lease":remote.active?"remote_active":!remote.consumed?"remote_not_consumed":
        !remoteSnapshot.constructionAttempted?"construction_not_attempted":remoteSnapshot.nativeDestroyDispatched?"destroy_dispatched":
        (!quiet&&(remoteSnapshot.pairedHeld||remoteSnapshot.scriptedHeld))?"held":LoopbackActive(GetTickCount())?"loopback_active":
        remoteTransitionCount?"transitions_queued":nullptr;
    uint32_t result=0;
    if(!why&&!receipt(owner,service,token))why="death_receipt_not_current";
    if(!why){
        full_player_input::Neutral(input);
        if(!full_player_input::IsNeutral(input))why="input_not_neutral";
        else if(lease!=inputLease.load())why="lease_changed";
        else{
            inputConsumer={};inputConsumerLease=lease;privatePresented={};latest={};pairedInbox.Clear();
            FullPlayerOwnershipPublishHeading(owner.body,false,0);
            if(nativeNeutralLease.load()!=lease){nativeNeutralLease=lease;++nativeNeutralSerial;}
            result=lease;why="neutral";
        }
    }
    ReleaseSRWLockExclusive(&frameLock);return result;
}
}
uint32_t FullPlayerCopyNeutralizeExitedDeadInput(const FullPlayerNativeContext& owner,uintptr_t service,uint64_t exitSerial){
    const char* why=nullptr;
    return NeutralizeDeadInput(owner,service,exitSerial,&FullPlayerDeathRetirementInputExitCurrent,false,why);
}
uint32_t FullPlayerCopyNeutralizeQuietDeadInput(const FullPlayerNativeContext& owner,uintptr_t service,uint64_t inputEntry,const char** reason){
    const char* why=nullptr;
    const auto lease=NeutralizeDeadInput(owner,service,inputEntry,&FullPlayerDeathRetirementInputQuietCurrent,true,why);
    if(reason)*reason=why?why:"unknown";
    return lease;
}
void FullPlayerCopyPairedInput(uintptr_t actor,uintptr_t callerRva){
    if(privateInputPhase.DrainingHere()){privateInputPhase.Refuse();return;}
    PrivateInputAccess inputAccess(true,true);if(!inputAccess.held)return;
    if(generation!=CharacterSpawnGeneration() || !Bound(actor) ||
       Word(recognition.load()+0x44)!=reinterpret_cast<uintptr_t>(input))return;
    ++pairedVisits;pairedThread=GetCurrentThreadId();
    if(callerRva!=0x322111){++pairedForeign;pairedOtherCaller=callerRva;return;}
    // The source and destination input service are owned by the measured native
    // update thread. Refuse a newly discovered cross-thread producer phase.
    if(inputThread.load()!=GetCurrentThreadId()){++pairedCrossThread;return;}
    const auto now=GetTickCount();
    FullPlayerPairedInputTarget target;
    const bool active=LoopbackActive(now) && LocalUnchanged() &&
        (Word(local+0x33C)&0xFFFF) &&
        OpenStruggle(actor,target);
    if(active)++pairedOpen;
    full_player_input::PairedInbox<FullPlayerPairedInputTarget>::Event event;
    AcquireSRWLockExclusive(&frameLock);
    bool ready=pairedInbox.Pop(generation,now,active,event);
    // Discard retired/changed action samples; never borrow a future grab's key.
    while(ready&&!event.target.SameLifetime(target)){
        ++pairedExpired;ready=pairedInbox.Pop(generation,now,active,event);
    }
    ReleaseSRWLockExclusive(&frameLock);
    // The original producer reads the clone's private input and sends its own
    // native entity key. No global E broadcast or direct progress/HP write.
    input[0x3FC]=ready&&full_player_input::CurrentLease(event.frame,inputLease.load())&&LoopbackActive(GetTickCount())?0x11:0x10;
    if(input[0x3FC]&1)AIMP_INFO("full-player paired input: id=%u seq=%u action=%08X counter=%u/%u; native producer2DC830 owns dispatch",
        cloneId,event.frame.sequence,target.action,target.counter,target.threshold);
}
void FullPlayerCopyPairedInputEnd(uintptr_t actor){
    if(privateInputPhase.DrainingHere()){privateInputPhase.Refuse();return;}
    PrivateInputAccess inputAccess(true,true);if(!inputAccess.held)return;
    // Only our never-reused backing store; no dereference of a retired actor.
    if(actor&&actor==clone.load()&&inputThread.load()==GetCurrentThreadId())input[0x3FC]=0x10;
}
bool FullPlayerCopyOwnsBody(uintptr_t actor){
    return generation==CharacterSpawnGeneration()&&Bound(actor);
}
bool FullPlayerCopyIsLocalPlayer(uintptr_t actor){
    // The player this generation's copy was armed beside (ARMED local=...).
    return actor&&actor==local&&generation==CharacterSpawnGeneration();
}

namespace {
bool CompleteRetirementBookkeeping(const FullPlayerRetirementReceipt& receipt) noexcept {
    // Core Consume holds CATHODE/execution and has validated the exact completed
    // native receipt. Failed phase drain leaves that receipt available to retry.
    AimRetirementAccess aimAccess;if(!aimAccess.held)return false;
    AcquireSRWLockExclusive(&frameLock);
    const bool permitted=receipt.owner.body==clone.load()&&receipt.owner.id==cloneId&&receipt.owner.generation==generation&&
        !remote.active&&remote.consumed&&!remoteRetireQueued&&remoteSnapshot.nativeDestroyDispatched&&remoteSnapshot.constructionAttempted;
    if(!permitted||!FullPlayerAimRetirementReady(receipt)||!remote.CompleteNativeRetirement(remote.peer,remote.epoch,generation,remote.lease)){
        ReleaseSRWLockExclusive(&frameLock);return false;
    }
    inputLease=remote.lease;privatePresented={};latest={};pairedInbox.Clear();remoteTransitionHead=remoteTransitionCount=0;
    FullPlayerAimRetirementComplete(receipt);
    remotePhysics={};remoteSpawnQueued=remoteSpawnStarted=remoteRetireQueued=false;remoteSnapshot={};
    remoteSnapshot.inputRevoked=true;RemoteReason("native_contexts_retired_reusable");
    clone=0;recognition=0;cloneId=0;pair[0]=pair[1]=0;generation=0;used=false;retainedAimController=0;
    remoteBoundService=remoteBoundLink=0;equipmentRetirementRequested=false;
    ReleaseSRWLockExclusive(&frameLock);
    retireSince=goneSince=0;holdsForgotten=holdsLetGo=false;
    return true;
}
}
bool FullPlayerCopyCompleteRetirement(){
    const auto done=FullPlayerRetirementRead();
    if(!done.active||!done.ready||done.failed||done.receipt.owner.body!=clone.load()||
       done.receipt.owner.id!=cloneId||done.receipt.owner.generation!=generation)return false;
    // Detach diagnostics while the old used/restart latch still blocks every
    // new constructor. A failed bookkeeping attempt may safely retry later.
    FullPlayerOwnershipRetirementComplete(done.receipt.owner.body,generation);
    if(!FullPlayerRetirementConsume(done.receipt.serial,&CompleteRetirementBookkeeping))return false;
    // Copy and cross-load admission both check the death latch, including the
    // interval after core bookkeeping and before this exact receipt consumes.
    return FullPlayerDeathRetirementConsumed(done.receipt);
}
uintptr_t FullPlayerCopyPrivateInput(uintptr_t body){
    full_player_input::Frame frame;
    return FullPlayerCopyPresentedInput(body,frame)?reinterpret_cast<uintptr_t>(input):0;
}
bool FullPlayerCopyPresentedInput(uintptr_t body,full_player_input::Frame& out){
    out={};const auto lease=inputLease.load();const auto now=GetTickCount();
    if(!lease||generation!=CharacterSpawnGeneration()||!Bound(body)||!LocalUnchanged()||
       Word(recognition.load()+0x44)!=reinterpret_cast<uintptr_t>(input))return false;
    AcquireSRWLockShared(&frameLock);
    // A copy standing still on held buttons (kStallHoldMs) still aims: its gun would drop otherwise. Doors, pickups and tools
    // ask the snapshot's baseline as well, which needs fresh samples.
    const bool admitted=remoteGameplayReady.load()&&remote.active&&remoteSnapshot.bound&&
        (remoteSnapshot.baseline&&remote.Fresh(generation,now)||remoteSnapshot.placed&&remote.Recent(generation,now))&&
        !remoteSnapshot.pairedHeld&&!remoteSnapshot.scriptedHeld&&!remote.restartRequired;
    const auto frame=privatePresented;
    const auto leaseMs=remote.active?(std::max)(remote.leaseMs,full_player_input::kStallAimMs):full_player_input::kMovementLeaseMs;
    ReleaseSRWLockShared(&frameLock);
    if(!(admitted||LoopbackActive(now))||!frame.enabled||!full_player_input::Valid(frame,generation,now,leaseMs)||
       !full_player_input::CurrentLease(frame,lease)||lease!=inputLease.load())return false;
    out=frame;return true;
}
bool FullPlayerCopyConsumedInput(uintptr_t body,full_player_input::Frame& out,uint32_t* ageMs){
    out={};const auto lease=inputLease.load();const auto now=GetTickCount();
    if(!lease||generation!=CharacterSpawnGeneration()||!Bound(body)||!LocalUnchanged()||
       Word(recognition.load()+0x44)!=reinterpret_cast<uintptr_t>(input))return false;
    AcquireSRWLockShared(&frameLock);
    const bool admitted=remoteGameplayReady.load()&&remote.active&&remoteSnapshot.bound&&
        !remoteSnapshot.pairedHeld&&!remoteSnapshot.scriptedHeld&&!remote.restartRequired;
    const auto frame=privateConsumed;const auto age=now-privateConsumedAt;
    ReleaseSRWLockShared(&frameLock);
    if(!(admitted||LoopbackActive(now))||!frame.enabled||frame.generation!=generation||age>session_timeouts::kOrderedEventMaxAgeMs||
       !full_player_input::CurrentLease(frame,lease)||lease!=inputLease.load())return false;
    out=frame;if(ageMs)*ageMs=age;return true;
}
uint32_t FullPlayerCopyInputLeaseMs(){
    AcquireSRWLockShared(&frameLock);
    const auto leaseMs=remote.active?(std::max)(remote.leaseMs,full_player_input::kStallAimMs):full_player_input::kMovementLeaseMs;
    ReleaseSRWLockShared(&frameLock);return leaseMs;
}
bool FullPlayerRemoteAimFailure(const FullPlayerAimIdentity& owner){
    AcquireSRWLockExclusive(&frameLock);
    // Only retained scalars: the native readback may have returned after a
    // lease revoke. Never dereference its old body or fault a replacement.
    const bool current=owner.Matches(clone.load(),cloneId,generation,inputLease.load());
    const bool accepted=current&&(remote.active||LoopbackActive(GetTickCount()));
    if(accepted&&remote.active){
        remote.restartRequired=true;remoteSnapshot.restartRequired=true;
        remoteSnapshot.inputRevoked=true;remote.latest={};privatePresented={};++inputLease;
        RemoteFailure("native_aim_readback_failed_restart_required");
    }else if(accepted){
        loopbackUntil=0;privatePresented={};latest={};++inputLease;
    }
    ReleaseSRWLockExclusive(&frameLock);return accepted;
}
bool FullPlayerRemoteGameplayAdmitted(){
    AcquireSRWLockShared(&frameLock);
    const bool ok=remoteGameplayReady.load()&&remote.active&&remoteSnapshot.bound&&remoteSnapshot.baseline&&remoteSnapshot.verified&&
        !remoteSnapshot.restartRequired&&!remoteSnapshot.inputRevoked;
    ReleaseSRWLockShared(&frameLock);
    return ok;
}
void FullPlayerRemoteSetGameplayReady(bool ready){
    if(remoteGameplayReady.exchange(ready)!=ready||!ready)remoteGameplaySince=ready?(std::max)(uint32_t(GetTickCount()),1u):0;
    if(!ready){AcquireSRWLockExclusive(&frameLock);privatePresented={};ReleaseSRWLockExclusive(&frameLock);}
}
void FullPlayerBootstrapInputBegin(uint32_t gen){bootstrapInputGeneration=gen;FullPlayerCaptureTransitions(false);FullPlayerRemoteSetGameplayReady(false);}
void FullPlayerBootstrapInputEnd(uint32_t gen){if(bootstrapInputGeneration.load()==gen)bootstrapInputGeneration=0;}
void FullPlayerBootstrapInputClear(){bootstrapInputGeneration=0;}
void FullPlayerStepAside(const float point[3],uint32_t ms){if(!point){aside.until=0;return;}aside.x=point[0];aside.z=point[2];const auto until=GetTickCount()+ms;aside.until=until?until:1;}
bool FullPlayerStepsAside(){return aside.until.load()!=0;}
bool FullPlayerBootstrapInputHeld(uintptr_t body){
    const auto gen=bootstrapInputGeneration.load();
    if(!gen||gen!=CharacterSpawnGeneration()||!body||body==clone.load())return false;
    const auto world=Word(base+0x12F0C88),inventory=Word(world+0x44);
    return world&&inventory&&Word(inventory+0x3BC0)==body&&Word(body)==base+0xEF5D80&&
        Word(body+0x50)&&Word(body+0x7C8);
}
bool FullPlayerRemoteBegin(uint64_t peerId,uint64_t epoch,uint32_t localGeneration){
    if(!peerId||!epoch||!localGeneration||localGeneration!=CharacterSpawnGeneration())return false;
    AcquireSRWLockExclusive(&frameLock);
    if(remote.active){const bool same=remote.Same(peerId,epoch,localGeneration);ReleaseSRWLockExclusive(&frameLock);return same;}
    // A peer State packet can arrive between PollRemote retiring a dead body and
    // the terminal health drain. A retired lifetime keeps its own reason: a
    // death must still read player_death_restart_required, or the drain never
    // starts and the death never reaches the other player.
    if(used){if(!remote.restartRequired)RemoteReason("private_context_already_consumed_restart_required");
        remote.consumed=true;remote.restartRequired=true;}
    const bool blocked=remote.restartRequired||loopbackUntil.load()!=0;
    ReleaseSRWLockExclusive(&frameLock);
    if(blocked)return false;
    const auto spawn=CharacterSpawnGetSnapshot();
    if(spawn.requestedId||spawn.poisoned)return false;
    if(!FullPlayerCopyInstall()||!FullPlayerRetirementAllowsConstruction(localGeneration)||!FullPlayerDeathRetirementAllowsConstruction())return false;
    PlayerTeleportInstall();
    if(!PlayerTeleportAvailable())return false;
    const auto teleport=PlayerTeleportRead();
    if(teleport.state==PlayerTeleportState::Queued||teleport.state==PlayerTeleportState::Verifying)return false;
    FullPlayerOwnershipCommand("ownership-window");
    const auto ownership=FullPlayerOwnershipRead();
    if(ownership.mode!=OwnershipMode::Window||!ownership.yawGates||!Config::Get().ownershipYawGate||!ownership.updateGate||
       !ownership.aiGate||!ownership.actionGate||!ownership.weaponInputGates)return false;
    // The copy's private CATHODE Character comes first (one native frame pass,
    // full_player_identity.h): its create request then carries that script pair.
    if(!FullPlayerIdentityRequest(localGeneration))return false;
    ClonePoseClear();CloneSightClear();ClonePhysicsEnd();CloneWalkCancel();
    AcquireSRWLockExclusive(&frameLock);
    const bool accepted=remote.Begin(peerId,epoch,localGeneration);
    if(accepted){
        remote.lease=inputLease.fetch_add(1)+1;if(!remote.lease)remote.lease=inputLease.fetch_add(1)+1;
        remoteSnapshot={};remoteSnapshot.peerId=peerId;remoteSnapshot.epoch=epoch;
        equipmentRetirementRequested=false;
        remoteSnapshot.generation=localGeneration;remoteSpawnQueued=true;remoteSpawnStarted=false;
        latest={};pairedInbox.Clear();remoteTransitionHead=remoteTransitionCount=0;
        remoteNativeSequence=remoteSnapshotSequence=0;RemoteReason("admitted_native_factory_queued");
    }
    ReleaseSRWLockExclusive(&frameLock);
    return accepted;
}
bool FullPlayerRemoteReceive(uint64_t peerId,uint64_t epoch,uint32_t localGeneration,
                            const FullPlayerRemoteState& state,uint32_t receivedMs,uint32_t leaseMs){
    const auto now=GetTickCount();
    if(localGeneration!=CharacterSpawnGeneration()||uint32_t(now-receivedMs)>leaseMs)return false;
    AcquireSRWLockExclusive(&frameLock);
    const bool accepted=remote.Receive(peerId,epoch,localGeneration,state,receivedMs,leaseMs);
    if(accepted){remoteSnapshot.received=remote.received;memcpy(remoteSnapshot.target,state.root,12);
        const uint32_t made=remote.latest.input.capturedMs;
        if(remote.latest.rootValid){
            CopyDriveSample(remote.lease,remote.latest.root,made,remote.latest.input,ownerTrail.any&&full_player_remote::IsRelocation(ownerTrail.head,remote.latest.root,made-ownerTrailMs));
            ownerTrail.Add(remote.lease,remote.latest.root,ownerTrail.any&&full_player_remote::IsRelocation(ownerTrail.head,remote.latest.root,made-ownerTrailMs));
            ownerTrailMs=made;}
    }
    ReleaseSRWLockExclusive(&frameLock);return accepted;
}
void FullPlayerRemoteClear(){
    bool revoked=false;
    AcquireSRWLockExclusive(&frameLock);
    if(remote.active){
        revoked=true;
        remote.Retire();inputLease=remote.lease;remoteSpawnQueued=false;
        remoteRetireQueued=remote.consumed;remoteSnapshot.baseline=remoteSnapshot.placed=false;
        latest={};pairedInbox.Clear();remoteTransitionHead=remoteTransitionCount=0;remoteSnapshot.transitionQueued=0;remoteSnapshot.pairedHeld=false;
        RemoteReason(remote.restartRequired?"peer_retired_restart_required":"peer_retired_before_construction");
    }
    ReleaseSRWLockExclusive(&frameLock);
    if(revoked)NpcPairedNativeClear();
    PlayerHidingKillNativeClear();FullPlayerHealClear();PlayerHidingNativeClear();
    FullPlayerThrownClear();
    FullPlayerExplosionClear();
    equipmentRetirementRequested=true;
    FullPlayerEquipmentClear();
    if(revoked)FullPlayerOwnershipPublishHeading(clone.load(),false,0);
}
bool FullPlayerRemoteNeutralizeTerminal(uint64_t peerId,uint64_t epoch,uint32_t localGeneration){
    AcquireSRWLockExclusive(&frameLock);
    const bool exact=remote.peer==peerId&&remote.epoch==epoch&&remote.generation==localGeneration&&
        localGeneration==CharacterSpawnGeneration()&&remoteSnapshot.bound&&remoteSnapshot.verified;
    if(exact){
        if(!++remote.lease)++remote.lease;inputLease=remote.lease;
        remote.latest={};latest={};pairedInbox.Clear();remoteTransitionHead=remoteTransitionCount=0;
        remoteSnapshot.transitionQueued=0;remoteSnapshot.baseline=remoteSnapshot.placed=false;
    }
    ReleaseSRWLockExclusive(&frameLock);
    if(exact)FullPlayerOwnershipPublishHeading(clone.load(),false,0);
    return exact;
}
bool FullPlayerRemoteTorchSample(uintptr_t body,uint8_t& torch,FullPlayerAimState& aim,bool& fresh){
    torch=0;aim={};fresh=false;
    if(!body||body!=clone.load()||generation!=CharacterSpawnGeneration())return false;
    const auto now=GetTickCount();
    AcquireSRWLockShared(&frameLock);
    const bool active=remote.active&&remote.generation==generation&&remoteSnapshot.bound&&remote.latest.input.sequence;
    if(active){torch=remote.latest.input.torch;aim=remote.latest.input.aim;fresh=remote.Fresh(generation,now);}
    ReleaseSRWLockShared(&frameLock);
    return active;
}
bool FullPlayerRemoteSightSample(uintptr_t body,copy_sight::Owner& out){
    out={};
    if(!body||body!=clone.load()||generation!=CharacterSpawnGeneration())return false;
    const auto now=GetTickCount();
    AcquireSRWLockShared(&frameLock);
    const auto& l=remote.latest;
    if(remote.active&&remote.generation==generation&&remoteSnapshot.bound&&l.input.sequence&&l.input.aim.valid&&l.rootValid){
        out.valid=true;out.ageMs=now-l.input.capturedMs;out.held=remoteSnapshot.pairedHeld||remoteSnapshot.scriptedHeld;
        std::memcpy(out.look,l.input.aim.direction,12);out.leans=(l.input.peek&full_player_input::Frame::kLeans)!=0;
        std::memcpy(out.root,l.root,12);std::memcpy(out.eye,l.input.aim.cameraOffset,12);}
    ReleaseSRWLockShared(&frameLock);
    return out.valid;
}
bool FullPlayerRemoteProtectionSample(uintptr_t body,uint8_t& protection,bool& fresh){
    protection=0;fresh=false;
    if(!body||body!=clone.load()||generation!=CharacterSpawnGeneration())return false;
    const auto now=GetTickCount();
    AcquireSRWLockShared(&frameLock);
    const bool active=remote.active&&remote.generation==generation&&remoteSnapshot.bound&&remote.latest.input.sequence;
    if(active){protection=remote.latest.input.protection;fresh=remote.Fresh(generation,now);}
    ReleaseSRWLockShared(&frameLock);
    return active;
}
bool FullPlayerRemoteHiddenSample(uintptr_t body,uint8_t& hidden,uint8_t& spot,bool& fresh){
    hidden=spot=0;fresh=false;
    if(!body||body!=clone.load()||generation!=CharacterSpawnGeneration())return false;
    const auto now=GetTickCount();
    AcquireSRWLockShared(&frameLock);
    const bool active=remote.active&&remote.generation==generation&&remoteSnapshot.bound&&remote.latest.input.sequence;
    if(active){hidden=remote.latest.input.hidden;spot=remote.latest.input.hidingSpot;fresh=remote.Fresh(generation,now);}
    ReleaseSRWLockShared(&frameLock);
    return active;
}
std::string FullPlayerSourceCaptureJson(){
    const auto at=captureTakenAt.load(),held=heldSince.load();char out[384];
    _snprintf_s(out,sizeof(out),_TRUNCATE,"{\"state\":\"%s\",\"asked\":%u,\"taken\":%u,\"withoutAim\":%u,\"ageMs\":%d,\"enabled\":%s,\"heldSends\":%u,\"heldTimes\":%u,\"heldLongestMs\":%u,\"heldForMs\":%u}",captureRefusal.load(),captureAsked.load(),
        captureTaken.load(),captureAimless.load(),at?int(GetTickCount()-at):-1,sourceCaptureEnabled.load()?"true":"false",heldRefreshes.load(),heldTimes.load(),heldLongestMs.load(),held?uint32_t(GetTickCount())-held:0u);
    return out;
}
bool FullPlayerRemoteLatestFrame(uintptr_t body,full_player_input::Frame& out,bool& fresh){
    out={};fresh=false;
    if(!body||body!=clone.load()||generation!=CharacterSpawnGeneration())return false;
    const auto now=GetTickCount();
    AcquireSRWLockShared(&frameLock);
    const bool active=remote.active&&remote.generation==generation&&remoteSnapshot.bound&&remote.latest.input.sequence;
    if(active){out=remote.latest.input;fresh=remote.Fresh(generation,now);}
    ReleaseSRWLockShared(&frameLock);
    return active;
}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){
    AcquireSRWLockShared(&frameLock);
    auto result=remoteSnapshot;
    result.active=remote.active;
    // Manual full-player construction and a partial hook-install failure also
    // consume this process's one-shot backing. Admission/load preflight must
    // see that before Begin is called, including after manual despawn.
    result.constructionAttempted=remote.consumed||used.load();
    result.restartRequired=remote.restartRequired||(!remote.active&&result.constructionAttempted);
    result.inputRevoked=!remote.active&&(!result.constructionAttempted||nativeNeutralLease.load()==inputLease.load());
    // The newest capture is up to a frame old between native updates.
    result.sourceReady=full_player_input::Valid(localState.input,CharacterSpawnGeneration(),GetTickCount(),
        frame_window::SourceAge(full_player_input::kMovementLeaseMs,frame_window::LocalFrameMs()));
    ReleaseSRWLockShared(&frameLock);return result;
}
// During an authored traversal the source's action service is not updated, so
// UpdateService/CaptureSource stop and the State stream (movement and the traversal
// cue) went silent until the animation ended.
// The frame pass refreshes the last capture: new sequence and clock, neutral input,
// the body's current root and the newest cue.
bool FullPlayerSourceTraversalRefresh(uint32_t now,uint32_t staleMs){
    const auto body=lastSourceBody.load();float root[3]{};
    if(!body||!Copy(body+0x70,root,12)||!full_player_remote::Point(root))return false;
    // An authored traversal is an Interaction too (PREVENT_GRAPPLES): the level stays current.
    uint8_t protection=0;const bool protectionRead=full_player_protection::Capture(body,[](uintptr_t at,uint8_t& v){return Copy(at,&v,1);},protection);
    AcquireSRWLockExclusive(&frameLock);
    bool refreshed=false;
    auto& f=localState.input;
    if(f.generation&&f.generation==CharacterSpawnGeneration()&&localState.rootValid&&uint32_t(now-f.capturedMs)>=staleMs){
        f.sequence=inputCaptured.fetch_add(1)+1;f.capturedMs=now;
        f.enabled=0;f.direction=0;f.lateral=f.forward=f.magnitude=0;std::memset(f.actions,0x10,sizeof(f.actions));
        f.traversal=FullPlayerTraversalSourceCue();
        if(protectionRead)f.protection=protection;
        std::memcpy(localState.root,root,12);
        refreshed=full_player_input::Valid(f,f.generation,now);
        if(refreshed)++sourceTraversalRefreshes;
    }
    ReleaseSRWLockExclusive(&frameLock);
    return refreshed;
}
// A scripted scene (TECH_COMMS Use_Keyboard_1: PlayerSceneSettings, CMD_PlayAnimation with
// PlayerAnimDrivenView) stops the source's action service exactly while it protects the
// player, so CaptureSource never ran with the protection set and the State stream went
// silent for the whole scene: the partner's copy never saw byte 126 change (host stream stuck at seq 442 from the A press on, wanted=0).
// While no native capture ran for stallMs and the body is (or the last State was)
// protected, the frame pass refreshes the last capture like a traversal: new sequence and
// clock, neutral input, the body's root, its protection and torch. Never in a cupboard
// (the hiding receiver drives that copy) nor for a dead body.
bool FullPlayerSourceProtectedRefresh(uint32_t now,uint32_t stallMs,uint32_t staleMs){
    const auto body=lastSourceBody.load();
    if(!body||Word(body)!=base+0xEF5D80||!(Word(body+0x33C)&0xFFFF))return false;
    const auto native=sourceNativeCaptureMs.load();
    if(!native||uint32_t(now-native)<stallMs)return false;
    uint8_t hidden31=0,hidden13=0,invisible=0;
    if(!Copy(body+0x423C+31,&hidden31,1)||!Copy(body+0x423C+13,&hidden13,1)||!Copy(body+0x2D9,&invisible,1)||(hidden31&&hidden13&&invisible))return false;
    float root[3]{};uint8_t protection=0,torch=0;
    if(!Copy(body+0x70,root,12)||!full_player_remote::Point(root)||!Copy(body+0x2BA,&torch,1)||
       !full_player_protection::Capture(body,[](uintptr_t at,uint8_t& v){return Copy(at,&v,1);},protection))return false;
    AcquireSRWLockExclusive(&frameLock);
    bool refreshed=false;
    auto& f=localState.input;
    if(f.generation&&f.generation==CharacterSpawnGeneration()&&localState.rootValid&&(protection||f.protection)&&
       uint32_t(now-f.capturedMs)>=staleMs){
        f.sequence=inputCaptured.fetch_add(1)+1;f.capturedMs=now;
        f.enabled=0;f.direction=0;f.lateral=f.forward=f.magnitude=0;std::memset(f.actions,0x10,sizeof(f.actions));
        f.protection=protection;f.torch=torch?1:0;f.traversal=FullPlayerTraversalSourceCue();
        std::memcpy(localState.root,root,12);
        refreshed=full_player_input::Valid(f,f.generation,now);
        if(refreshed)++sourceProtectedRefreshes;
    }
    ReleaseSRWLockExclusive(&frameLock);
    return refreshed;
}
uint32_t FullPlayerSourceProtectedRefreshes(){return sourceProtectedRefreshes.load();}
// Only while a peer is being admitted (player channel bound, gameplay not open):
// an admitted peer's copy of a hidden player is driven by the hiding receiver, as
// it always was, never by a neutral State stream from inside the cupboard.
// The same for a player whom its level holds still (an exit already taken, a scene): its action service does not run, so the peer never got a
// first sample and waited 60 s for the body, attempt after attempt. Only once nothing came for kAdmissionStallMs.
constexpr uint32_t kAdmissionStallMs=5000;
// Also while the hiding channel has not told the partner of it (own_acts.cpp OwnActsTick): the sample itself says "hidden" then (Frame::hidden).
std::atomic<bool> hiddenRefreshBit{false};
void FullPlayerSourceHiddenBit(bool untold){hiddenRefreshBit=untold;}
std::atomic<bool> hiddenRefreshAdmission{false};std::atomic<uint32_t> hiddenRefreshSince{0};
void FullPlayerSourceHiddenAdmission(bool admitting){
    if(hiddenRefreshAdmission.exchange(admitting)!=admitting)hiddenRefreshSince=admitting?(std::max)(uint32_t(GetTickCount()),1u):0;}
// One line when it begins and one when it ends, twenty times at most.
static void HeldSourceSaid(uint32_t now,bool on){
    const auto since=heldSince.load();
    if(on){if(!since){heldSince=now?now:1;if(++heldTimes<=20)AIMP_INFO("full-player copy: this player's game takes no input from it (its level holds it); the friend gets its body from where it stands until it goes on");}
        else if(now-since>heldLongestMs.load())heldLongestMs=now-since;return;}
    if(!since)return;heldSince=0;const auto native=sourceNativeCaptureMs.load();
    if(heldTimes.load()<=20)AIMP_INFO("full-player copy: that is over after %u ms (%s)",now-since,native&&now-native<held_source::kSilentMs?"it plays again":"the friend is not in any more");
}
bool FullPlayerSourceHiddenRefresh(uint32_t now,uint32_t staleMs){
    const bool admission=hiddenRefreshAdmission.load();
    // The friend is in: the same for a player its level holds (held_source.h). The cheap half of the question first.
    held_source::Look look;look.playing=!admission&&Config::Get().heldPlayerSent&&remoteGameplayReady.load()&&clone.load();
    look.since=remoteGameplaySince.load();look.native=sourceNativeCaptureMs.load();look.action=held_source::kWalks;
    bool held=held_source::Sends(look,now);
    if(!held)HeldSourceSaid(now,false);
    if(!admission&&!hiddenRefreshBit.load()&&!held)return false;
    // The original player, resolved like CaptureSource (native session ownership).
    const auto gen=CharacterSpawnGeneration();
    const auto world=Word(base+0x12F0C88),ownerInventory=world?Word(world+0x44):0;
    const auto body=ownerInventory?Word(ownerInventory+0x3BC0):0;
    if(!gen||!base||!sourceCaptureEnabled.load()||!body||body==clone.load()||Word(body)!=base+0xEF5D80)return false;
    // Inside a cupboard: concealment bits 31+13 (body+423C) and invisible (2D9).
    uint8_t hidden31=0,hidden13=0,invisible=0;
    if(!Copy(body+0x423C+31,&hidden31,1)||!Copy(body+0x423C+13,&hidden13,1)||!Copy(body+0x2D9,&invisible,1)||
       !(Word(body+0x33C)&0xFFFF))return false;
    if(held){look.hiding=hidden31||hidden13;look.action=Word(Word(body+0x36C))-uint32_t(base);held=held_source::Sends(look,now);if(!held)HeldSourceSaid(now,false);}
    if(!admission&&!held&&(!hidden13||!invisible))return false;
    if(admission&&(!hidden31||!hidden13||!invisible)){
        const auto since=hiddenRefreshSince.load(),native=sourceNativeCaptureMs.load();
        if(!since||uint32_t(now-since)<kAdmissionStallMs||(native&&uint32_t(now-native)<kAdmissionStallMs))return false;
        static uint32_t told=0;if(told!=since){told=since;AIMP_INFO("full-player copy: this player is held by its level; the friend gets its body from where it stands");}
    }
    float root[3]{};if(!Copy(body+0x70,root,12)||!full_player_remote::Point(root))return false;
    const auto camera=Word(world+0x58);float heading=0;
    if(!camera||!Copy(camera+0x204,&heading,4)||!std::isfinite(heading))heading=0;
    uint8_t torch=0;Copy(body+0x2BA,&torch,1);
    uint8_t protection=0;full_player_protection::Capture(body,[](uintptr_t at,uint8_t& v){return Copy(at,&v,1);},protection);
    AcquireSRWLockExclusive(&frameLock);
    bool refreshed=false;
    auto& f=localState.input;
    const bool fresh=f.generation==gen&&localState.rootValid&&uint32_t(now-f.capturedMs)<staleMs;
    if(!fresh){
        // Built from the body when this source journal never captured (a peer
        // joining while we hide); otherwise the last capture, neutral, at the root.
        if(f.generation!=gen||!localState.rootValid){localState={};f.generation=gen;f.aim={};}
        f.sequence=inputCaptured.fetch_add(1)+1;f.capturedMs=now;
        f.enabled=0;f.direction=0;f.lateral=f.forward=f.magnitude=0;std::memset(f.actions,0x10,sizeof(f.actions));
        f.heading=heading;f.torch=torch?1:0;f.protection=protection;f.traversal={};
        if(held){f.traversal=FullPlayerTraversalSourceCue();
            if(!f.aim.valid){f.aim.cameraOffset[1]=1.6f;f.aim.direction[0]=std::sin(heading);f.aim.direction[2]=std::cos(heading);f.aim.distance=10.f;f.aim.bodyYaw=heading;f.aim.valid=1;}}
        f.hidden=CopyHiddenCapture(body);f.hidingSpot=f.hidden?PlayerHidingNativeOwnSpot():0;
        std::memcpy(localState.root,root,12);localState.rootValid=true;
        refreshed=full_player_input::Valid(f,gen,now);
        if(refreshed){++sourceHiddenRefreshes;if(held)++heldRefreshes;}
    }
    ReleaseSRWLockExclusive(&frameLock);
    if(held&&refreshed)HeldSourceSaid(now,true);
    return refreshed;
}
void FullPlayerSourceHiddenPhase(uintptr_t module,void* manager,unsigned mode){
    if(mode==1||mode==2||!module||module!=base||Word(base+0x134EF40)!=reinterpret_cast<uintptr_t>(manager))return;
    const auto now=GetTickCount();
    if(!FullPlayerSourceHiddenRefresh(now,60))return;
    // The equipment journal is captured in the same input phase that never runs
    // inside a cupboard; take it here (the frame's trigger pass, game thread).
    const auto captureEpoch=sourceCaptureEpoch.load();FullPlayerEquipmentState equipment;
    if(!FullPlayerEquipmentCaptureAtInput(equipment,now,sourceCompletedTransition.load(),captureEpoch))return;
    AcquireSRWLockExclusive(&frameLock);
    if(captureEpoch==sourceCaptureEpoch.load()&&localState.input.generation==CharacterSpawnGeneration()){
        localState.equipmentRevision=equipment.revision;localState.equipment=equipment;}
    ReleaseSRWLockExclusive(&frameLock);
}
bool FullPlayerCaptureLocalState(FullPlayerRemoteState& out,uint32_t now,uint32_t maxAgeMs){
    AcquireSRWLockShared(&frameLock);out=localState;ReleaseSRWLockShared(&frameLock);
    if(!full_player_input::Valid(out.input,CharacterSpawnGeneration(),now,maxAgeMs)||!out.rootValid){out={};return false;}
    return true;
}
void FullPlayerCaptureTransitions(bool enable){
    sourceCaptureEnabled=false;const auto captureEpoch=sourceCaptureEpoch.fetch_add(1)+1;
    FullPlayerEquipmentSourceFence(captureEpoch);
    AcquireSRWLockExclusive(&frameLock);
    sourceCompletedTransition=0;sourceTransitions.Begin(enable?CharacterSpawnGeneration():0);localState={};
    ReleaseSRWLockExclusive(&frameLock);
    sourceCaptureEnabled=true;
}
unsigned FullPlayerDrainTransitions(FullPlayerInputTransition* out,unsigned capacity,bool& overflow){
    AcquireSRWLockExclusive(&frameLock);overflow=sourceTransitions.overflow;unsigned count=0;
    if(out)while(count<capacity&&sourceTransitions.Pop(out[count]))++count;
    ReleaseSRWLockExclusive(&frameLock);return count;
}
bool FullPlayerRemoteTransition(uint64_t peerId,uint64_t epoch,uint32_t localGeneration,
                               const FullPlayerInputTransition& transition,uint32_t receivedMs){
    const auto now=GetTickCount();auto event=transition;
    // Ordered edges get the shared ordered-event window (FullPlayerRemoteReceive
    // keeps the 250 ms movement lease); an older edge is retired by the channel.
    if(localGeneration!=CharacterSpawnGeneration()||uint32_t(now-receivedMs)>session_timeouts::kOrderedEventMaxAgeMs)return false;
    AcquireSRWLockExclusive(&frameLock);
    bool accepted=remote.Same(peerId,epoch,localGeneration)&&remoteSnapshot.bound&&remoteSnapshot.verified&&!remoteSnapshot.pairedHeld&&!remoteSnapshot.scriptedHeld&&
        transition.revision==remoteSnapshot.transitionReceived+1&&transition.revision!=0;
    event.state.input.generation=localGeneration;event.state.input.lease=remote.lease;event.state.input.capturedMs=receivedMs;
    // Mash is still a separate, action-incarnation-bound native producer.
    event.state.input.actions[15]=0x10;
    accepted=accepted&&full_player_input::Valid(event.state.input,localGeneration,now,session_timeouts::kOrderedEventMaxAgeMs)&&
        event.state.rootValid&&full_player_remote::Point(event.state.root);
    if(accepted&&remoteTransitionCount==64){
        // Slow native consumer: retire the oldest queued edge, in order, to make
        // room. Sticky overflow is diagnostic only; the session continues.
        remoteSnapshot.transitionOverflow=true;++remoteSnapshot.transitionRetiredSamples;NoteLostEdges(1);
        remoteSnapshot.transitionRetired=(std::max)(remoteSnapshot.transitionRetired,remoteTransitions[remoteTransitionHead].revision);
        remoteTransitionHead=(remoteTransitionHead+1)%64;--remoteTransitionCount;}
    if(accepted){remoteTransitions[(remoteTransitionHead+remoteTransitionCount)%64]=event;++remoteTransitionCount;
        remoteSnapshot.transitionReceived=event.revision;remoteSnapshot.transitionQueued=remoteTransitionCount;}
    ReleaseSRWLockExclusive(&frameLock);return accepted;
}
void FullPlayerRemotePairedHold(bool active){
    bool held=false;
    AcquireSRWLockExclusive(&frameLock);
    if(remote.active&&(!active||(remoteSnapshot.bound&&remoteSnapshot.verified&&!remote.restartRequired&&!remoteSnapshot.scriptedHeld))){
        remoteSnapshot.pairedHeld=active;remoteSnapshot.baseline=remoteSnapshot.placed=false;
        held=active;
        if(active&&remoteTransitionCount){NoteLostEdges(remoteTransitionCount);
            remoteSnapshot.transitionRetired=remoteSnapshot.transitionReceived;
            remoteSnapshot.transitionRetiredSamples+=remoteTransitionCount;
            remoteTransitionHead=remoteTransitionCount=0;remoteSnapshot.transitionQueued=0;
        }
    }
    ReleaseSRWLockExclusive(&frameLock);
    if(held)FullPlayerOwnershipPublishHeading(clone.load(),false,0);
}
uint32_t FullPlayerSourceTransitionRevision(){
    AcquireSRWLockShared(&frameLock);const auto revision=sourceTransitions.revision;
    ReleaseSRWLockShared(&frameLock);return revision;
}
bool FullPlayerRemoteScriptedHold(uint64_t peer,uint64_t epoch,uint32_t gen,uint32_t token,bool active){
    if(!token||gen!=CharacterSpawnGeneration())return false;
    AcquireSRWLockExclusive(&frameLock);
    const bool lifetime=remote.peer==peer&&remote.epoch==epoch&&remote.generation==gen&&remoteSnapshot.bound&&remoteSnapshot.verified;
    const bool accepted=lifetime&&(active?(remote.active&&!remote.restartRequired&&!remoteSnapshot.pairedHeld&&
        (!remoteSnapshot.scriptedHeld||remoteSnapshot.scriptedHold==token)):
        (remoteSnapshot.scriptedHeld&&remoteSnapshot.scriptedHold==token));
    if(accepted){
        remoteSnapshot.scriptedHeld=active;remoteSnapshot.scriptedHold=token;remoteSnapshot.baseline=remoteSnapshot.placed=false;privatePresented={};
        if(active&&remoteTransitionCount){NoteLostEdges(remoteTransitionCount);remoteSnapshot.transitionRetired=remoteSnapshot.transitionReceived;
            remoteSnapshot.transitionRetiredSamples+=remoteTransitionCount;
            remoteTransitionHead=remoteTransitionCount=0;remoteSnapshot.transitionQueued=0;}
    }
    ReleaseSRWLockExclusive(&frameLock);
    if(accepted)FullPlayerOwnershipPublishHeading(clone.load(),false,0);
    return accepted;
}
void FullPlayerRemoteTwinHeld(uint32_t ms){twinHeldUntil=GetTickCount()+ms;}
void FullPlayerRemoteTwinFall(bool oneController){twinOneController=oneController;twinFall=1;}
void FullPlayerRemoteTwinDestroy(){twinDestroy=true;}
void FullPlayerRemoteTwinGrab(bool on,bool stuck){twinGrabStuck=on&&stuck;FullPlayerRemotePairedHold(on);}
bool FullPlayerRemoteGrabOver(){return grabOver.load(std::memory_order_relaxed);}
uint32_t FullPlayerRemoteOwnerPlaysMs(){return ownerPlays.load(std::memory_order_relaxed);}
void FullPlayerRemoteScriptedForget(uint32_t token){
    AcquireSRWLockExclusive(&frameLock);
    const bool held=remoteSnapshot.scriptedHeld&&(!token||remoteSnapshot.scriptedHold==token);
    if(held){remoteSnapshot.scriptedHeld=false;remoteSnapshot.baseline=remoteSnapshot.placed=false;privatePresented={};}
    ReleaseSRWLockExclusive(&frameLock);
    if(held)FullPlayerOwnershipPublishHeading(clone.load(),false,0);
}
void FullPlayerRemoteScriptedFailure(){
    AcquireSRWLockExclusive(&frameLock);
    if(remoteSnapshot.scriptedHeld){remote.restartRequired=true;remoteSnapshot.restartRequired=true;
        remote.latest={};privatePresented={};++inputLease;
        // A death keeps its reason: the terminal health drain starts only on it (player_channel.cpp).
        if(strcmp(remoteSnapshot.reason,"player_death_restart_required"))RemoteFailure("native_hiding_readback_failed_restart_required");}
    ReleaseSRWLockExclusive(&frameLock);
}
bool FullPlayerRemoteRetireTransition(uint64_t peerId,uint64_t epoch,uint32_t localGeneration,uint32_t revision,bool releasedHold){
    AcquireSRWLockExclusive(&frameLock);
    const bool accepted=remote.Same(peerId,epoch,localGeneration)&&localGeneration==CharacterSpawnGeneration()&&
        (remoteSnapshot.pairedHeld||remoteSnapshot.scriptedHeld||(releasedHold&&remoteSnapshot.verified&&!remote.restartRequired))&&
        revision&&revision==remoteSnapshot.transitionReceived+1;
    if(accepted){remoteSnapshot.transitionReceived=remoteSnapshot.transitionRetired=revision;++remoteSnapshot.transitionRetiredSamples;}
    ReleaseSRWLockExclusive(&frameLock);return accepted;
}
namespace {
struct NativeInputPhysicsExecution {
    CRITICAL_SECTION* section=nullptr;uintptr_t manager=0;
    NativeInputPhysicsExecution(){
        if(!base||!(manager=Word(base+0x134EF40)))return;
        auto* current=reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48);
        EnterCriticalSection(current);
        if(Word(base+0x134EF40)!=manager){LeaveCriticalSection(current);return;}
        section=current;
    }
    bool Current()const{return section&&Word(base+0x134EF40)==manager;}
    ~NativeInputPhysicsExecution(){if(section)LeaveCriticalSection(section);}
};
// The falling action (EAC1C0) rates its landing by the height it began at (+98; 2588A0): a body that is set down counts from there.
void FallFromHere(uintptr_t body,float y){const auto a=Word(body+0x36C);if(!a||Word(a)!=base+0xEAC1C0||Word(a+4)!=body)return;
    __try{*reinterpret_cast<volatile float*>(uintptr_t(a)+0x98)=y;}__except(EXCEPTION_EXECUTE_HANDLER){}}
bool RemoteReset(uintptr_t entry,const float* target){
    // Same hash-pinned native reset used by player teleport and NPC baselines:
    // RVA3ECCA0 / preferred007ECCA0, thiscall controller entry, RET4.
    __try {reinterpret_cast<void(__thiscall*)(void*,const float*)>(base+0x3ECCA0)(reinterpret_cast<void*>(entry),target);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
}
namespace {
// One step of a hold's watch: what its owner does meanwhile. Physics phase, native execution held, no lock.
copy_held::End HeldStep(copy_held::Watch& watch,copy_held::By by,const FullPlayerRemoteState& target,bool fresh,uintptr_t body,uint32_t now,float& metres){
    using Cue=full_player_input::TraversalCue;
    static uint16_t serial=0;static uint32_t cueAt=0;const auto& cue=target.input.traversal;
    if(cue.serial!=serial){serial=cue.serial;cueAt=now;}
    const bool climbs=cue.serial&&cue.kind==Cue::Catalog&&uint32_t(now-cueAt)<full_player_remote::kTraversalLatelyMs,plays=cue.serial&&cue.kind==Cue::World;
    float root[3]{};metres=0;
    if(target.rootValid&&body&&Copy(body+0x70,root,12)&&full_player_remote::Point(root))metres=full_player_remote::Distance(root,target.root);
    const bool dying=Config::Get().npcKillToTheEnd&&copy_held::Dying(by,spectate_gate::Shielded(body),watch.For(now));
    const auto end=watch.Step(by,fresh&&target.rootValid,!target.input.protection&&!climbs&&!plays,climbs||dying||(plays&&by!=copy_held::By::Grab),metres,now);
    if(end!=copy_held::End::No)
        AIMP_WARN("full-player copy: held by %s for %u ms, but %s (%.2f m away); it is let go",copy_held::Name(by),watch.For(now),copy_held::Name(end),metres);
    return end;
}
void HeldNote(const copy_held::Watch& watch,copy_held::End end,uint32_t now){
    AcquireSRWLockExclusive(&frameLock);
    remoteSnapshot.heldBy=copy_held::Name(watch.by);remoteSnapshot.heldMs=watch.For(now);
    if(end!=copy_held::End::No){++remoteSnapshot.holdsEnded;remoteSnapshot.holdEnded=copy_held::Name(end);}
    ReleaseSRWLockExclusive(&frameLock);
}
}
// A body without a floor (+267/+268, set by 3C0070 and by the end of the Alien's grab) falls out of the world; 3C0220 is the engine's own way back.
namespace {
bool Floorless(uintptr_t body){uint8_t f[2]{};return Copy(body+0x267,f,2)&&(f[0]||f[1]);}
bool GiveFloor(uintptr_t body){
    const uint8_t start[]={0x64,0xA1,0,0,0,0,0x6A,0xFF},floor[]={0x66,0x89,0x9E,0x68,0x02,0,0};
    if(!Signature(0x3C0220,start,sizeof(start))||!Signature(0x3C0262,floor,sizeof(floor)))return false;
    __try{reinterpret_cast<void(__thiscall*)(void*)>(base+0x3C0220)(reinterpret_cast<void*>(body));}__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return !Floorless(body);
}
// Havok's setMotionType (7496C0: this, type, activation, filter update; the engine's own call when a body leaves the world at about 480 m below, 3EADC0, is
// (4 = keyframed, 1, 0)). The motion from before is kept by the body itself (+1F8) and comes back with its type.
unsigned Unfreeze(const full_player_remote::Controller& live,const full_player_remote::Controller& was,const uint8_t (&motion)[14]){
    const uint8_t start[]={0x83,0xEC,0x0C,0x56,0x8B,0xF1,0x8B,0x4E,0x08,0x85,0xC9,0x74,0x3B},call[]={0x6A,0x00,0x6A,0x01,0x6A,0x04,0x8B,0xCE};
    if(!Signature(0x7496C0,start,sizeof(start))||!Signature(0x3EAE12,call,sizeof(call)))return 0;
    unsigned done=0;
    for(unsigned i=0;i<14;++i)if(live.shapes[i]&&live.vtables[i]!=was.vtables[i]&&motion[i]>=1&&motion[i]<=7){
        __try{reinterpret_cast<void(__thiscall*)(void*,uint32_t,uint32_t,uint32_t)>(base+0x7496C0)(reinterpret_cast<void*>(uintptr_t(live.shapes[i])),motion[i],1,0);++done;}
        __except(EXCEPTION_EXECUTE_HANDLER){return done;}}
    return done;
}
void TwinTakeFloor(uintptr_t body){__try{*reinterpret_cast<volatile uint8_t*>(body+0x267)=1;*reinterpret_cast<volatile uint16_t*>(body+0x268)=0x101;}__except(EXCEPTION_EXECUTE_HANDLER){}}
}
static std::atomic<uint32_t> physicsSteps{0};
uint32_t FullPlayerRemotePhysicsSteps(){return physicsSteps.load();}
void FullPlayerRemotePhysicsTick(){
    ++physicsSteps;CopyDrivePermit drive;
    if(privateInputPhase.DrainingHere()){privateInputPhase.Refuse();return;}
    // Native4031B0 also runs from CATHODE controller dispatch on a different
    // thread. Serialize native ownership first, never take a blocking native
    // lock while holding the private-input drain or frameLock.
    NativeInputPhysicsExecution execution;if(!execution.section)return;
    const uint32_t now=GetTickCount(),currentGeneration=CharacterSpawnGeneration();
    FullPlayerRemoteState target;uint32_t lease=0;bool active=false,bound=false,fresh=false;
    full_player_remote::Trail way;
    AcquireSRWLockShared(&frameLock);
    if(ownerTrail.lease==remote.lease)way=ownerTrail;
    active=remote.active&&remote.generation==currentGeneration&&!remoteSnapshot.pairedHeld&&!remoteSnapshot.scriptedHeld;fresh=remote.Fresh(currentGeneration,now);bound=remoteSnapshot.bound;
    target=remote.latest;lease=remote.lease;
    const auto by=!bound||!remote.active||remote.generation!=currentGeneration?copy_held::By::Nobody:
        remoteSnapshot.pairedHeld?copy_held::By::Grab:remoteSnapshot.scriptedHeld?copy_held::By::Cupboard:copy_held::By::Nobody;
    ReleaseSRWLockShared(&frameLock);
    if(by==copy_held::By::Nobody){if(heldWatch.by!=by){heldWatch={};HeldNote(heldWatch,copy_held::End::No,now);}grabOver=false;ownerPlays=0;}
    else if(!twinGrabStuck.load()){
        float metres=0;const auto held=clone.load();const auto end=HeldStep(heldWatch,by,target,fresh,held,now,metres);HeldNote(heldWatch,end,now);
        ownerPlays=by==copy_held::By::Grab?heldWatch.PlaysFor(now):0;
        if(end!=copy_held::End::No&&by==copy_held::By::Cupboard)PlayerHidingNativeLetGo("its_owner_is_elsewhere");
        else if(end!=copy_held::End::No){
            grabOver=true;   // whoever has the pair ends it (npc_paired_native.cpp); without one there is only the flag
            const auto mode=Word(held+0x2CF0);
            if(!(Word(held+0x294)>>24)&&mode!=5&&mode!=9)FullPlayerRemotePairedHold(false);
        }
    }
    if(!active||!bound){CopySmoothStop();return;}
    if(remotePhysics.lease!=lease){remotePhysics={};remotePhysics.lease=lease;minute.heldBy=nullptr;minute.lease=false;if(twinFall.load()>1){twinFall=0;twinOneController=false;}}
    if(remotePhysics.failed)return;
    FullPlayerRemotePhaseSnapshot phase;phase.atMs=now;phase.lease=lease;phase.fresh=fresh;phase.moduleBase=base;
    const auto selectedNeutral=[&](const FullPlayerNeutralReceipt& receipt){
        phase.neutralReturnedMs=receipt.returnedMs;phase.neutralThread=receipt.thread;
        phase.neutralReceiptSerial=receipt.serial;phase.neutralReceiptLease=receipt.lease;
        phase.neutralBody=receipt.body;phase.neutralService=receipt.service;phase.neutralLink=receipt.link;
    };
    selectedNeutral(remotePhysics.selectedNeutral);
    phase.inputDrainAcquired=remotePhysics.inputDrainAcquired;phase.inputResetOverlap=remotePhysics.inputResetOverlap;
    phase.inputThread=inputThread.load();phase.physicsThread=GetCurrentThreadId();
    phase.neutralSerial=nativeNeutralSerial.load();phase.neutralLease=nativeNeutralLease.load();
    phase.neutralObserved=remotePhysics.neutral.observed;phase.neutralPending=remotePhysics.neutral.pending;
    phase.pendingAt=remotePhysics.pendingAt;phase.pinned=remotePhysics.pinned;phase.body=clone.load();
    phase.pinnedLink=remotePhysics.link;phase.pinnedService=remotePhysics.service;
    phase.pinnedEntry=remotePhysics.controller.entry;phase.pinnedWrapper=remotePhysics.controller.wrapper;
    phase.pinnedPhysical=remotePhysics.controller.physical;
    for(unsigned i=0;i<14;++i){
        phase.pinnedShapes[i]=remotePhysics.controller.shapes[i];phase.pinnedShapeVtables[i]=remotePhysics.controller.vtables[i];
        if(remotePhysics.controller.shapes[i])phase.pinnedShapeMask|=1u<<i;
    }
    const auto hold=[&](const char* reason,bool failure=false){
        if(!minute.heldBy){minute.heldBy=reason;minute.heldAt=now;minute.heldMode=Word(clone.load()+0x2CF0);
            const auto act=Word(Word(clone.load()+0x36C));minute.heldAction=act?act-uint32_t(base):0;}
        AcquireSRWLockExclusive(&frameLock);
        if(remote.active&&remote.lease==lease){
            remoteSnapshot.phase=phase;
            remoteSnapshot.baseline=remoteSnapshot.placed=false;remoteSnapshot.rootValid=remoteSnapshot.physicsValid=false;
            if(failure){remotePhysics.failed=true;remote.restartRequired=true;}
            if(failure)RemoteFailure(reason);else RemoteReason(reason);
        }
        ReleaseSRWLockExclusive(&frameLock);
    };
    const auto body=clone.load();
    if(generation!=currentGeneration||!Bound(body)||!LocalUnchanged()){
        const char* change=LocalChange();
        AcquireSRWLockExclusive(&frameLock);
        if(remote.active&&remote.lease==lease)remoteSnapshot.localChange=change?change:(Bound(body)?"generation":"copy_binding");
        ReleaseSRWLockExclusive(&frameLock);
        hold("native_actor_ownership_changed_restart_required",true);return;
    }
    const auto read=[](uintptr_t at,uint32_t* out){return Copy(at,out,4);};
    full_player_remote::Controller live;
    const auto link=Word(body+0x7C8),service=Word(body+0x3AD0),mode=Word(body+0x2CF0);
    phase.link=link;phase.service=service;
    {   // The use of an item that will not end by itself: ended as the engine does it.
        uint32_t running=0;
        for(uint32_t at=body+0x36C;at<body+0x3A0&&!running;at+=4){const auto action=Word(at);
            if(action&&Word(action)==base+0xEACD30&&Word(action+4)==body&&!(Word(action+8)&6))running=action;}
        if(remotePhysics.use.Stuck(running,now,Config::Get().copyFollowsBusy&&FullPlayerEquipmentOwnerPutAway())){
            const bool put=remotePhysics.use.away;const uint32_t ran=now-remotePhysics.use.since;MarkFinished(running);
            remotePhysics.use={};++remoteSnapshot.usesEnded;
            AIMP_WARN("full-player copy: the use of its item did not end by itself; ended after %u ms (action %08X, busy %u%s)",ran,running,Word(body+0x294)>>24,
                put?", its owner has no item in its hand":"");}
    }
    const bool taken=copy_hands::Held(uint32_t(base),uint32_t(body),Word,Config::Get().copyFollowsBusy);
    remoteSnapshot.hands=uint32_t(copy_hands::Running(uint32_t(base),uint32_t(body),Word));
    const auto twinHeld=twinHeldUntil.load();   // 0: never asked for (and 0 - now is positive after 25 days of uptime)
    const bool living=(Word(body+0x33C)&0xFFFF)&&!taken&&mode!=5&&mode!=9&&(!twinHeld||int32_t(twinHeld-now)<=0);
    // In an authored animation here that its owner has left behind (a level, a keypad): stopped, and what does not stop is ended as the engine does it.
    const bool animated=!living&&(Word(body+0x33C)&0xFFFF)&&!(Word(body+0x294)>>24)&&(mode==5||(twinHeld&&int32_t(twinHeld-now)>0));
    if(!animated){if(animationWatch.by!=copy_held::By::Nobody){animationWatch={};HeldNote(animationWatch,copy_held::End::No,now);}}
    else{const bool again=animationWatch.ended;float metres=0;const auto end=HeldStep(animationWatch,copy_held::By::Animation,target,fresh,body,now,metres);
        HeldNote(animationWatch,end,now);
        if(end!=copy_held::End::No){FullPlayerTraversalRetire();twinHeldUntil=0;
            if(const auto action=again?Word(body+0x36C):0;action&&Word(action+4)==body)MarkFinished(action);}}
    // A correction under way ends when an animation (a ladder's next rung, a device, a cupboard, a grab) takes the body: that puts it where it belongs, and
    // measured against the old destination afterwards it "did not hold", so the recovery threw the copy back to where it came from.
    const auto overtaken=[&](const char* by){
        if(!remotePhysics.verifying&&!remotePhysics.neutral.pending&&!remotePhysics.relaxed)return false;
        AIMP_INFO("full-player copy: the correction under way (%s) ends here: %s",remotePhysics.relaxed?full_player_remote::RelocationLease::Name(remotePhysics.relocation.cause):"ordinary",by);
        remotePhysics.neutral.Clear();remotePhysics.verifying=remotePhysics.relaxed=false;remotePhysics.verifyFailures=0;
        remotePhysics.baseline=remoteSnapshot.verified>0;remotePhysics.relocation.Overtaken();return true;};
    if(!living){overtaken("an animation or a grab has its body");CopySmoothStop();hold("native_paired_or_death_holds_remote_input"); // Keep native action cleanup.
        // Held this long by an animation (a terminal, a lever), edges it took are never going to be played. Unanswered, they made
        // their owner end the session after 60 s: retired in order, like those of a grab.
        remotePhysics.desync={};   // climbing is no desync: its 3 s count only while the copy is free to walk
        if(remotePhysics.held.Retire(now)){AcquireSRWLockExclusive(&frameLock);
            if(remote.active&&remote.lease==lease&&remoteTransitionCount){NoteLostEdges(remoteTransitionCount);remoteSnapshot.transitionRetired=remoteSnapshot.transitionReceived;
                remoteSnapshot.transitionRetiredSamples+=remoteTransitionCount;remoteTransitionHead=remoteTransitionCount=0;remoteSnapshot.transitionQueued=0;}
            ReleaseSRWLockExclusive(&frameLock);}
        return;}
    remotePhysics.held.Free();CopySmoothInput(target.input.actions);
    const bool nativeIdentity=link&&link!=localLink&&service&&Word(service)==base+0xEB19F0&&Word(service+0x24)==body&&
       Word(recognition.load()+0x44)==reinterpret_cast<uintptr_t>(input)&&
       Word(reinterpret_cast<uintptr_t>(inventory)+0x3BC0)==body;
    phase.controllerRead=nativeIdentity&&live.ReadCurrent(base,body,read);
    phase.entry=live.entry;phase.wrapper=live.wrapper;phase.physical=live.physical;
    for(unsigned i=0;i<14;++i){
        phase.shapes[i]=live.shapes[i];phase.shapeVtables[i]=live.vtables[i];
        if(live.shapes[i])phase.shapeMask|=1u<<i;
        if(live.shapes[i]!=remotePhysics.controller.shapes[i])phase.shapeChangedMask|=1u<<i;
        if(live.vtables[i]!=remotePhysics.controller.vtables[i])phase.shapeVtableChangedMask|=1u<<i;
    }
    if(!phase.controllerRead){
        // A pinned controller unreadable for a few ticks (vent, ladder, a slow
        // step) holds input neutral without any native write. A replaced
        // controller below (!live.Same) remains fatal at once.
        if(remotePhysics.pinned&&!remotePhysics.unreadable.Step(true,now,full_player_remote::kControllerLostMs)){hold("native_controller_unreadable_hold");return;}
        hold(remotePhysics.pinned?"native_controller_lost_restart_required":"waiting_native_controller_shapes",remotePhysics.pinned);return;
    }
    remotePhysics.unreadable.Step(false,now);
    const char* reason=fresh?"native_input_following":"stale_input_neutral";
    if(!remotePhysics.pinned){
        remotePhysics.controller=live;remotePhysics.link=link;remotePhysics.service=service;remotePhysics.pinned=true;
        for(unsigned i=0;i<14;++i)remotePhysics.motion[i]=live.shapes[i]?uint8_t(Word(live.shapes[i]+0xE8)):0;
        remoteBoundService=service;remoteBoundLink=link;
    }else if(remotePhysics.frozenAt||!live.Same(remotePhysics.controller)||link!=remotePhysics.link||service!=remotePhysics.service){
        // Until 0.10.23 this ended the friend's session and its game.
        const auto anew=[&](float away){
            remotePhysics.baseline=remotePhysics.verifying=remotePhysics.relaxed=remotePhysics.apartLong=false;remotePhysics.neutral.Clear();
            remotePhysics.verificationTicks=remotePhysics.verifyFailures=remotePhysics.gaveUp=remotePhysics.lastCorrection=remotePhysics.frozenAt=0;
            remotePhysics.apart={};remotePhysics.hangs={};remotePhysics.haveCopy=false;remotePhysics.relocation.Again(away,now);
            AcquireSRWLockExclusive(&frameLock);if(remote.active&&remote.lease==lease)++remoteSnapshot.controllersReplaced;ReleaseSRWLockExclusive(&frameLock);};
        if(twinOneController.load()||!Config::Get().copyFallRepair){remotePhysics.failed=true;reason="native_controller_replaced_restart_required";}
        else if(live.SameObjects(remotePhysics.controller)&&link==remotePhysics.link&&service==remotePhysics.service){
            // The same controller, but its body has left the physics world (it fell, about 480 m below): the engine stops it and makes its motions keyframed, and
            // no floor holds a keyframed body: taken as it was it sank through every floor. So it is brought back first,
            // then its floor and its motions are given back. What cannot be read back as before within 5 s is a lost copy.
            if(!remotePhysics.frozenAt){remotePhysics.frozenAt=now?now:1;float at[3]{};Copy(body+0x70,at,12);
                AIMP_WARN("full-player copy: its body has left the physics world %.0f m below its owner; its motions are frozen (shapes %04X)",
                    target.rootValid?target.root[1]-at[1]:0.f,phase.shapeVtableChangedMask);}
            // (Havok puts the change off when its world is locked: then it is there one tick later.)
            unsigned given=live.Same(remotePhysics.controller)?1:0;
            if(!given&&target.rootValid){
                if(Floorless(body))GiveFloor(body);
                alignas(16) const float home[4]={target.root[0],target.root[1],target.root[2],0};
                if(RemoteReset(live.entry,home))given=Unfreeze(live,remotePhysics.controller,remotePhysics.motion);}
            full_player_remote::Controller again;
            if(given&&again.ReadCurrent(base,body,read)&&again.Same(remotePhysics.controller)){live=again;
                AIMP_WARN("full-player copy: back beside its owner after %u ms, %u motions given back, floor %d",now-remotePhysics.frozenAt,given,!Floorless(body));
                AcquireSRWLockExclusive(&frameLock);++remoteSnapshot.motionsRestored;ReleaseSRWLockExclusive(&frameLock);anew(0);}
            else if(uint32_t(now-remotePhysics.frozenAt)>full_player_remote::kLastingMs){remotePhysics.failed=true;reason="native_motion_not_restored_restart_required";}
            else{hold("native_motion_frozen_hold");return;}
        }else{
            // The same body (checked above) has another controller now. Every write below goes through what was read just now, so it is taken as the first one
            // was, and the copy placed anew.
            float at[3]{};const float away=Copy(body+0x70,at,12)&&full_player_remote::Point(at)&&target.rootValid?full_player_remote::Distance(at,target.root):0.f;
            AIMP_WARN("full-player copy: the engine gave its body another controller (entry %08X -> %08X, wrapper %08X -> %08X, body in the physics %08X -> %08X, shapes %04X, link %d, "
                "service %d, motions %04X) at height %.1f, %.1f m from its owner%s; taken over, the copy is placed anew",remotePhysics.controller.entry,live.entry,remotePhysics.controller.wrapper,live.wrapper,
                remotePhysics.controller.physical,live.physical,phase.shapeChangedMask,link!=remotePhysics.link,service!=remotePhysics.service,phase.shapeVtableChangedMask,at[1],away,!Floorless(body)?"":GiveFloor(body)?", without a floor: given back":", without a floor");
            remotePhysics.controller=live;remotePhysics.link=link;remotePhysics.service=service;
            for(unsigned i=0;i<14;++i)remotePhysics.motion[i]=live.shapes[i]?uint8_t(Word(live.shapes[i]+0xE8)):0;
            remoteBoundService=service;remoteBoundLink=link;anew(away);
        }
    }
    float root[3]{},physical[3]{};
    const bool measured=Copy(body+0x70,root,12)&&Copy(live.physical+0x120,physical,12)&&
        full_player_remote::Point(root)&&full_player_remote::Point(physical);
    if(minute.heldBy){
        if(uint32_t(now-minute.heldAt)>2000)AIMP_INFO("full-player copy: it took no input for %u ms (%s; mode %u, action %06X); %.2f m from its owner now",
            now-minute.heldAt,minute.heldBy,minute.heldMode,minute.heldAction,measured?full_player_remote::Distance(root,target.root):-1.f);
        minute.heldBy=nullptr;}
    bool diverged=false;
    if(measured)remotePhysics.blind.Step(false,now);
    else if(!remotePhysics.failed&&!remotePhysics.blind.Step(true,now,full_player_remote::kControllerLostMs)){hold("native_readback_hold");return;}
    if(!measured){if(!remotePhysics.failed)reason="native_readback_failed_restart_required";remotePhysics.failed=true;}
    else if(!full_player_remote::PhysicsAgrees(root,physical)){
        // Root and capsule can be apart for a tick at a low step rate (sprint).
        // Hold input and corrections; one that lasts is put right by placing the copy anew, which moves both (until 0.10.19 it ended the session).
        if(!remotePhysics.apartLong&&remotePhysics.apart.Step(true,now)){remotePhysics.apartLong=true;remotePhysics.baseline=remotePhysics.verifying=false;remotePhysics.neutral.Clear();
            remotePhysics.lastCorrection=0;AIMP_WARN("full-player copy: its body and its capsule have been apart for %u ms; it is placed anew",full_player_remote::kLastingMs);}
        if(!remotePhysics.apartLong){diverged=true;if(!remotePhysics.failed)reason="native_root_physics_diverged_hold";}
    }else{remotePhysics.apart.Step(false,now);remotePhysics.apartLong=false;}
    // Its owner flies through walls (player_keys.h): no walk, no correction and no fall, the body is put where its owner is, each step a part of the way.
    // Everything behind this sees it there already.
    bool flies=false;
    if(player_keys_gate::PartnerFlies(now)&&measured&&!diverged&&fresh&&target.rootValid&&!remotePhysics.failed&&remotePhysics.baseline&&!remotePhysics.verifying&&
       !remotePhysics.neutral.pending){
        alignas(16) float to[4]{};player_keys::Follow(root,target.root,float((std::min)(uint32_t(now-remotePhysics.flownAt),100u))*.001f,to);
        if(!remotePhysics.flownAt||uint32_t(now-remotePhysics.flownAt)>1000)AIMP_INFO("full-player copy: its owner flies through walls; it goes along, %.2f m from it now",full_player_remote::Distance(root,target.root));
        FallFromHere(body,to[1]);
        flies=RemoteReset(live.entry,to);remotePhysics.flownAt=now?now:1;
        if(flies){memcpy(root,to,12);memcpy(physical,to,12);remotePhysics.correctionAt=now;
            memcpy(remotePhysics.lastOwner,target.root,12);remotePhysics.lastOwnerSequence=target.input.sequence;remotePhysics.lastOwnerMs=target.input.capturedMs;remotePhysics.haveOwner=true;remotePhysics.desync={};}
    }
    // On a platform that a scene of the level has set off here (together_policy.h Ride): carried by it, as this machine's own player is.
    bool along=false;const bool rides=measured&&!diverged&&fresh&&target.rootValid&&!remotePhysics.failed&&remotePhysics.baseline&&TogetherRides(root,target.root,along);
    // Native relocations (full_player_remote::RelocationLease): the owner's
    // reported root, or this copy's own root, jumped farther than locomotion
    // can between two samples (a lift ride, a scripted teleport). The copy's
    // own guarded reset never counts.
    auto& relocation=remotePhysics.relocation;
    if(!remotePhysics.relaxed)relocation.Expire(now); // never under an issued relaxed reset
    const bool relocationEnabled=Config::Get().copyRelocation;
    if(fresh&&target.rootValid){
        if(remotePhysics.haveOwner&&target.input.sequence!=remotePhysics.lastOwnerSequence){
            const uint32_t dt=target.input.capturedMs-remotePhysics.lastOwnerMs;
            if(relocationEnabled&&dt<60000&&full_player_remote::IsRelocation(remotePhysics.lastOwner,target.root,dt)){
                const float jump=full_player_remote::Distance(remotePhysics.lastOwner,target.root);
                if(relocation.Grant(full_player_remote::RelocationLease::Cause::Owner,jump,now))
                    AIMP_INFO("full-player copy: owner relocated %.2f m in %u ms (lift/teleport); one correction outside the envelope allowed for %u ms",
                        jump,dt,full_player_remote::kRelocationLeaseMs);
            }
        }
        // An authored traversal (ladder, mantle, floor-vent drop) moves the owner
        // vertically beyond the 0.75 m envelope at walking speed. A correction into
        // the middle of it does not hold (the copy cannot stand on a rung: verification
        // fails and the relocation recovers to the foot).
        // So once the owner's root has been still for kTraversalSettleMs after a cue
        // (within kTraversalGrantMs), ONE correction outside the envelope is granted.
        constexpr uint32_t kTraversalSettleMs=800,kTraversalGrantMs=30000;
        const auto cue=target.input.traversal.serial;
        if(cue&&cue!=remotePhysics.lastTraversal){
            // A ladder, mantle or vent: until its cues end the copy is where they put it, or waits at the foot. Standing for 0.8 s
            // between two rungs is no arrival.
            remotePhysics.climbs=target.input.traversal.kind==full_player_input::TraversalCue::Catalog;remotePhysics.climbAt=now;memcpy(remotePhysics.climbFrom,target.root,12);
            if(remotePhysics.climbs){
                if(!overtaken("its owner is on its next step on a ladder"))relocation.Unspent();
            }
            remotePhysics.traversalAt=now;remotePhysics.traversalStillSince=now;remotePhysics.traversalGranted=false;}
        remotePhysics.lastTraversal=cue;
        if(remotePhysics.haveOwner&&full_player_remote::Distance(remotePhysics.lastOwner,target.root)>.03f)remotePhysics.traversalStillSince=now;
        if(remotePhysics.climbs&&!full_player_remote::StillClimbs(remotePhysics.climbFrom,target.root,uint32_t(now-remotePhysics.climbAt)))remotePhysics.climbs=false;
        if(!remotePhysics.owner.any||target.input.sequence!=remotePhysics.ownerSequence){
            remotePhysics.owner.Step(target.root,target.input.capturedMs,now);remotePhysics.ownerSequence=target.input.sequence;}
        if(relocationEnabled&&!remotePhysics.climbs&&!remotePhysics.traversalGranted&&uint32_t(now-remotePhysics.traversalAt)<=kTraversalGrantMs&&
           uint32_t(now-remotePhysics.traversalStillSince)>=kTraversalSettleMs){
            remotePhysics.traversalGranted=true;
            const float jump=remotePhysics.haveCopy?full_player_remote::Distance(remotePhysics.lastCopy,target.root):0.f;
            // Within reach of the ordinary corrections it needs none; what they do not close, DesyncWatch grants later.
            if((!remotePhysics.haveCopy||!full_player_remote::CanCorrect(remotePhysics.lastCopy,target.root,true))&&relocation.Grant(full_player_remote::RelocationLease::Cause::Owner,jump,now))
                AIMP_INFO("full-player copy: owner settled %.2f m away after traversal cue %u; one correction outside the envelope allowed",
                    jump,unsigned(cue));
        }
        memcpy(remotePhysics.lastOwner,target.root,12);remotePhysics.lastOwnerSequence=target.input.sequence;
        remotePhysics.lastOwnerMs=target.input.capturedMs;remotePhysics.haveOwner=true;
    }
    if(measured){
        if(relocationEnabled&&remotePhysics.haveCopy&&uint32_t(now-remotePhysics.correctionAt)>full_player_remote::kRelocationOwnCorrectionMs&&
           !remotePhysics.verifying&&full_player_remote::IsRelocation(remotePhysics.lastCopy,root,now-remotePhysics.lastCopyMs)){
            const float jump=full_player_remote::Distance(remotePhysics.lastCopy,root);
            if(relocation.Grant(full_player_remote::RelocationLease::Cause::Copy,jump,now))
                AIMP_INFO("full-player copy: this machine moved the copy %.2f m natively (lift/teleport) without its owner; "
                    "one correction back to the owner allowed",jump);
        }
        memcpy(remotePhysics.lastCopy,root,12);remotePhysics.lastCopyMs=now;remotePhysics.haveCopy=true;
        remotePhysics.own.Step(root,now,now);
    }
    // On a walk nothing else will bring it there: soon. Lately a ladder, a vent or an animation: its own steps may be on their way.
    // This machine's world stood still (a screen, a film, a hitch) while its owner went on: it cannot walk that, and nobody has to wait for it.
    if(remotePhysics.steppedAt&&uint32_t(now-remotePhysics.steppedAt)>=full_player_remote::kStoodStillMs){remotePhysics.resumed=true;remotePhysics.resumedAt=now;}
    remotePhysics.steppedAt=now;
    if(remotePhysics.resumed&&uint32_t(now-remotePhysics.resumedAt)>full_player_remote::kResumedMs)remotePhysics.resumed=false;
    const uint32_t desyncMs=remotePhysics.resumed?full_player_remote::kDesyncResumedMs:
        remotePhysics.lastTraversal&&uint32_t(now-remotePhysics.traversalAt)<full_player_remote::kTraversalLatelyMs?
        full_player_remote::kDesyncMs:full_player_remote::kDesyncWalkMs;
    if(relocationEnabled&&measured&&remotePhysics.desync.Step(!rides&&!remotePhysics.climbs&&fresh&&target.rootValid&&!diverged&&!remotePhysics.verifying&&!remotePhysics.neutral.pending,
        !full_player_remote::CanCorrect(root,target.root,remotePhysics.baseline),relocation.Live(now),now,desyncMs)){
        const float apart=full_player_remote::Distance(root,target.root);
        if(full_player_remote::Reaches(root,target.root)&&relocation.Grant(full_player_remote::RelocationLease::Cause::Owner,apart,now)){
            if(!remotePhysics.gaveUp)remotePhysics.lastCorrection=now-full_player_remote::CorrectionPauseMs(0);   // at once: the refusal just now is no attempt
            AIMP_INFO("full-player copy: %.2f m from its owner for %u ms; one correction outside the envelope allowed",apart,desyncMs);}
    }
    // Where a correction goes: the owner's root; while a failed relocation
    // recovers, the point the copy stood on before it.
    const bool leaseLive=relocation.Live(now);
    const float* destination=leaseLive?relocation.Destination(target.root):target.root;
    const auto allowed=[&](const float from[3],bool& relaxed){
        relaxed=false;
        if(full_player_remote::CanCorrect(from,destination,remotePhysics.baseline))return true;
        relaxed=relocation.Allows(from,destination,now);return relaxed;
    };
    const float error=measured?full_player_remote::Distance(root,destination):0;
    bool corrected=false,verified=false;
    if(fresh&&target.rootValid)remotePhysics.rest.Step(target.root,full_player_remote::AtRest(target.input),now);
    const bool restDrift=remotePhysics.rest.Due(error,now);
    const auto refused=[&](const float from[3],const full_player_remote::Trail::Place& at,const char* wanted){
        if(minute.refusedAny&&uint32_t(now-minute.refusedAt)<full_player_remote::kSayMs){++minute.refusedUnsaid;return;}
        AIMP_INFO("full-player copy: NOT placed, too far for a correction (%s): %.2f m away, height %+.2f, %.2f off its owner's path and %.2f behind on it; %u not listed",
            wanted,full_player_remote::Distance(from,destination),destination[1]-from[1],at.off,at.behind,minute.refusedUnsaid);
        minute.refusedAny=true;minute.refusedAt=now;minute.refusedUnsaid=0;};
    // Judged by its owner's way, not by the newest point of it: a copy on that way is late, not lost (full_player_remote::Trail).
    using full_player_remote::Why;
    const auto place=measured?way.Find(root):full_player_remote::Trail::Place{};
    const uint32_t ownerStill=remotePhysics.owner.Still(now);
    Why why=Why::No;
    if(!remotePhysics.baseline)why=Why::First;
    else if(Config::Get().copySteer)why=full_player_remote::Judge(leaseLive,relocation.cause==full_player_remote::RelocationLease::Cause::Recovery,
        measured&&full_player_remote::CanCorrect(root,target.root,true),remotePhysics.climbs,place,error,ownerStill);
    else if((leaseLive||!remotePhysics.climbs)&&error>full_player_remote::kOffM)why=leaseLive?Why::Moved:Why::OffPath;
    if(why==Why::No&&restDrift&&!remotePhysics.climbs)why=Why::Rest;
    if(fresh&&measured&&CopyDriveReturns(why==Why::Behind||why==Why::Stands||(why==Why::Rest&&error>full_player_remote::kWalkInFromM),(std::max)(place.behind,error),now))why=Why::No;
    if(remotePhysics.hangs.Step(!rides&&measured&&fresh&&target.rootValid&&!diverged&&remotePhysics.baseline&&!remotePhysics.verifying&&!remotePhysics.neutral.pending&&!remotePhysics.climbs&&
        error>full_player_remote::kHangsM,now,full_player_remote::kHangsMs)&&why==Why::No)why=Why::Behind;
    if(flies||rides)why=Why::No;
    const auto falls=twinFall.load();bool falling=false;
    if(falls==1&&measured&&remotePhysics.baseline&&!remotePhysics.verifying&&!remotePhysics.neutral.pending){
        alignas(16) const float deep[4]={root[0],root[1]-kTwinFallM,root[2],0};TwinTakeFloor(body);const bool put=RemoteReset(live.entry,deep);twinFall=(now+kTwinFallMs)|2u;falling=true;
        AIMP_WARN("twin: the copy loses its floor %.0f m below the world and falls (%d)",kTwinFallM,put);
    }else if(falls>1){
        // Driven on at about the 107 m/s of the live fall, by the clock and not from where it is: until the engine takes its controller away.
        const uint32_t into=kTwinFallMs-(falls-now);falling=into<=kTwinFallMs&&!remoteSnapshot.controllersReplaced;if(!falling)twinFall=0;
        else if(into<kTwinDriveMs){alignas(16) const float on[4]={target.root[0],target.root[1]-kTwinFallM-.1f*float(into),target.root[2],0};RemoteReset(live.entry,on);}
        else{twinFall=0;remotePhysics.controller.wrapper^=1;   // it never does: what this mod remembers of it is spoilt, the same way out
            AIMP_WARN("twin: the engine kept the controller %.0f m below; a replaced one is simulated",target.root[1]-root[1]);}}
    if(!remotePhysics.failed&&fresh&&!diverged&&!falling){
        if(remotePhysics.verifying){
            reason="verifying_native_physical_baseline";
            if(now-remotePhysics.correctionAt>=50){
                // A relocation that fell (destination zone not streamed in here)
                // recovers at once instead of retrying the same destination.
                const bool fell=remotePhysics.relaxed&&root[1]<remotePhysics.target[1]-1.f;
                if(fell||full_player_remote::Distance(root,physical)>.10f||full_player_remote::Distance(root,remotePhysics.target)>.35f){
                    // The capsule can still be settling at a low step rate: retry
                    // the guarded reset, at most three consecutive times.
                    if(remotePhysics.relaxed&&(fell||remotePhysics.verifyFailures+1>=3)&&relocation.BeginRecovery(now,remotePhysics.target)){
                        // Never end the session over a relocation: put the copy
                        // back where it stood (alive, desynced, as before).
                        remotePhysics.verifyFailures=0;remotePhysics.verifying=false;remotePhysics.baseline=false;
                        remotePhysics.lastCorrection=0;reason="native_relocation_unverified_recovering";
                        AIMP_WARN("full-player copy: relocation to %.2f %.2f %.2f did not hold (root %.2f %.2f %.2f%s); resetting the copy back to %.2f %.2f %.2f",
                            remotePhysics.target[0],remotePhysics.target[1],remotePhysics.target[2],root[0],root[1],root[2],fell?", fell":"",
                            relocation.origin[0],relocation.origin[1],relocation.origin[2]);
                    }else if(++remotePhysics.verifyFailures>=3){
                        // It does not hold here (a ladder, a moving floor, something in the way). The copy goes on from where it
                        // stands with its owner's input and is tried again later: a friend some metres off is no reason to end the
                        // session, which this did for a while (ladder_hub).
                        remotePhysics.verifyFailures=0;remotePhysics.verifying=false;remotePhysics.lastCorrection=now;
                        if(remotePhysics.relaxed){remotePhysics.relaxed=false;relocation.Drop(now);}
                        if(remotePhysics.gaveUp<1000)++remotePhysics.gaveUp;
                        remotePhysics.baseline=remoteSnapshot.verified>0; // never placed at all: keep placing it
                        reason="native_correction_did_not_hold";
                        AIMP_WARN("full-player copy: a correction to %.2f %.2f %.2f did not hold (root %.2f %.2f %.2f, capsule %.2f %.2f %.2f); "
                            "going on from there, dropped %u in a row",remotePhysics.target[0],remotePhysics.target[1],remotePhysics.target[2],
                            root[0],root[1],root[2],physical[0],physical[1],physical[2],remotePhysics.gaveUp);
                    }
                    else{remotePhysics.verifying=false;remotePhysics.baseline=false;reason="native_correction_readback_retry";}
                }else if(++remotePhysics.verificationTicks>=2&&now-remotePhysics.correctionAt>=100){
                    remotePhysics.verifyFailures=remotePhysics.gaveUp=0;
                    remotePhysics.verifying=false;remotePhysics.baseline=true;verified=true;
                    reason="native_physical_baseline_verified";
                    if(remotePhysics.relaxed){
                        if(relocation.cause==full_player_remote::RelocationLease::Cause::Recovery){relocation.Recovered(now);
                            reason="native_relocation_recovered_to_origin";}
                        else{relocation.Verified();reason="native_relocation_verified";}
                        remotePhysics.relaxed=false;
                    }
                }
            }
        }else if(remotePhysics.neutral.pending){
            reason="waiting_completed_native_neutral_before_correction";
            if(uint32_t(now-remotePhysics.pendingAt)>2000){
                // A stall or low fps delayed the neutral native update. No reset
                // was issued: abandon this attempt and re-queue a fresh one.
                remotePhysics.neutral.Clear();remotePhysics.lastCorrection=now;reason="native_neutral_phase_retry";
            }else if(remotePhysics.neutral.Ready(phase.neutralSerial=nativeNeutralSerial.load())){
                FullPlayerInputPhaseGate::Drain inputDrain(privateInputPhase);
                phase.inputDrainAcquired=inputDrain.held;
                if(!inputDrain.held)reason="waiting_private_input_phase_drain_before_correction";
                else{
                    // The completed service can be a different native thread.
                    // Exclusion, exact original-return identity and fresh neutral
                    // bytes replace the old (unproved) thread-ID equivalence.
                    const auto guardedNow=GetTickCount();
                    FullPlayerNeutralReceipt neutral;
                    AcquireSRWLockShared(&frameLock);
                    neutral=nativeNeutralReceipt;
                    const bool stillOwned=remote.active&&!remote.restartRequired&&remote.lease==lease&&
                        inputLease.load()==lease&&clone.load()==body&&generation==currentGeneration&&
                        !remoteSnapshot.baseline&&!remoteSnapshot.pairedHeld&&!remoteSnapshot.scriptedHeld&&
                        remote.Fresh(currentGeneration,guardedNow)&&remote.latest.input.sequence==target.input.sequence;
                    ReleaseSRWLockShared(&frameLock);
                    selectedNeutral(neutral);
                    const bool permit=stillOwned&&neutral.Matches(body,cloneId,currentGeneration,lease,service,link,
                        remotePhysics.neutral.observed,guardedNow)&&full_player_input::IsNeutral(input);
                    full_player_remote::Controller guarded;
                    const bool identity=execution.Current()&&CharacterSpawnGeneration()==currentGeneration&&
                        Bound(body)&&LocalUnchanged()&&Word(body+0x3AD0)==service&&Word(service)==base+0xEB19F0&&
                        Word(service+0x24)==body&&Word(body+0x7C8)==link&&
                        Word(recognition.load()+0x44)==reinterpret_cast<uintptr_t>(input)&&
                        Word(reinterpret_cast<uintptr_t>(inventory)+0x3BC0)==body&&
                        guarded.ReadCurrent(base,body,read)&&guarded.Same(remotePhysics.controller);
                    const auto guardedMode=identity?Word(body+0x2CF0):0;
                    const bool ordinary=identity&&(Word(body+0x33C)&0xFFFF)&&!copy_hands::Held(uint32_t(base),uint32_t(body),Word,Config::Get().copyFollowsBusy)&&
                        guardedMode!=5&&guardedMode!=9;
                    float guardedRoot[3]{},guardedPhysical[3]{};
                    // Something changed between the two looks of this tick, nothing was written: the next tick says what (another controller, or no body).
                    if(!identity){remotePhysics.neutral.Clear();remotePhysics.lastCorrection=guardedNow;reason="native_correction_owner_changed_retry";}
                    else if(twin::Has(twin::Fault::CopyStill)){remotePhysics.neutral.Clear();remotePhysics.lastCorrection=guardedNow;reason="twin_fault_copy_still";}
                    else if(uint32_t(guardedNow-remotePhysics.pendingAt)>2000){
                        remotePhysics.neutral.Clear();remotePhysics.lastCorrection=guardedNow;reason="native_neutral_phase_retry";
                    }else if(!permit||!ordinary)reason="waiting_exact_completed_native_neutral_before_correction";
                    else if(!Copy(body+0x70,guardedRoot,12)||!Copy(guarded.physical+0x120,guardedPhysical,12)){
                        remotePhysics.neutral.Clear();remotePhysics.lastCorrection=guardedNow;reason="native_correction_unreadable_retry";
                    }else if(!remotePhysics.apartLong&&!full_player_remote::PhysicsAgrees(guardedRoot,guardedPhysical)){
                        // Moved between the two looks of this tick: nothing was issued, queue it again.
                        remotePhysics.neutral.Clear();remotePhysics.lastCorrection=guardedNow;reason="native_root_physics_diverged_hold";
                    }else if(bool relaxed=false;!allowed(guardedRoot,relaxed)){
                        // The envelope still bounds every native reset: defer. Only
                        // a detected native relocation widens it, once (above).
                        remotePhysics.neutral.Clear();remotePhysics.lastCorrection=guardedNow;reason="native_correction_deferred_outside_envelope";
                        refused(guardedRoot,place,full_player_remote::WhyName(remotePhysics.cause.why));
                    }else{
                        if(relaxed){relocation.Applied(guardedRoot);remotePhysics.relaxed=true;
                            AIMP_INFO("full-player copy: relocation reset (%s) from %.2f %.2f %.2f to %.2f %.2f %.2f, %.2f m",
                                full_player_remote::RelocationLease::Name(relocation.cause),guardedRoot[0],guardedRoot[1],guardedRoot[2],
                                destination[0],destination[1],destination[2],full_player_remote::Distance(guardedRoot,destination));}
                        alignas(16) float position[4]={destination[0],destination[1],destination[2],0};
                        memcpy(remotePhysics.target,destination,12);
                        corrected=true;remotePhysics.correctionAt=remotePhysics.lastCorrection=guardedNow;
                        const auto& w=remotePhysics.cause;corrections.Add(w.why,w.error);
                        if(corrections.Say(guardedNow)){
                            AIMP_INFO("full-player copy: placed (%s): %.2f m away, %.2f off its owner's path and %.2f behind on it, height %+.2f; owner %.1f m/s "
                                "(stands %u ms), sample %u ms old; copy %.1f m/s, mode %u, action %06X; %u ms after the last one, %u not listed",
                                full_player_remote::WhyName(w.why),w.error,w.off,w.behind,w.dy,w.ownerSpeed,w.still,w.age,w.ownSpeed,w.mode,w.action,w.since,corrections.unsaid);
                            corrections.unsaid=0;}
                        remotePhysics.selectedNeutral=neutral;remotePhysics.inputDrainAcquired=true;
                        remotePhysics.verificationTicks=0;remotePhysics.neutral.Clear();
                        // Free, alive and without a floor (nothing holds it here: `ordinary`): placed like that it falls through its owner's floor
                        // again, 8 m every 0.8 s for ever.
                        if(Floorless(body)){const bool given=GiveFloor(body);
                            AIMP_WARN("full-player copy: its body has no floor (%.1f m from its owner); the floor is given back: %d",full_player_remote::Distance(guardedRoot,destination),given);}
                        const bool resetReturned=RemoteReset(guarded.entry,position);
                        phase.inputResetOverlap=!inputDrain.Undisturbed();
                        remotePhysics.inputResetOverlap=phase.inputResetOverlap;
                        // After the reset: its rays take time, and whatever asks for the input meanwhile would count as an overlap and fail the copy.
                        CopySmoothPlaced(body,guardedRoot,destination,way,w.why==Why::First,relaxed,target.input.actions);
                        AcquireSRWLockShared(&frameLock);
                        const bool current=remote.active&&!remote.restartRequired&&remote.lease==lease&&
                            inputLease.load()==lease&&clone.load()==body&&generation==currentGeneration;
                        ReleaseSRWLockShared(&frameLock);
                        if(!resetReturned){remotePhysics.failed=true;reason="native_correction_exception_no_retry_restart_required";}
                        // Somebody looked at the copy's input meanwhile and was sent away (FullPlayerInputPhaseGate): this placing does not count, the next one does.
                        else if(phase.inputResetOverlap){++overlaps;if(overlaps==1||overlaps%100==0)AIMP_WARN("full-player copy: its input was asked for while it was placed (%u so far); placed again",overlaps);
                            reason="native_input_overlap_during_correction_retry";}
                        else if(!current||!execution.Current()){
                            remotePhysics.failed=true;reason="native_correction_lifetime_changed_restart_required";
                        }else{remotePhysics.verifying=true;reason="verifying_native_physical_baseline";}
                    }
                }
            }
        }else if(why==Why::First||(why!=Why::No&&now-remotePhysics.lastCorrection>=full_player_remote::CorrectionPauseMs(remotePhysics.gaveUp))){
            if(measured)remotePhysics.cause={why,error,place.off,place.behind,target.root[1]-root[1],remotePhysics.owner.speed,remotePhysics.own.speed,
                ownerStill,now-target.input.capturedMs,mode,Word(Word(body+0x36C))?Word(Word(body+0x36C))-uint32_t(base):0,
                remotePhysics.correctionAt?now-remotePhysics.correctionAt:0};
            if(restDrift)remotePhysics.rest.Spend();
            if(bool relaxed=false;!allowed(root,relaxed)){
                // No reset outside the 8 m (16 m first baseline) / 0.75 m
                // envelope: stay offset (alive, desynced) and retry in 1 s,
                // unless a native relocation was detected (one relaxed reset).
                remotePhysics.lastCorrection=now;reason="native_correction_deferred_outside_envelope";
                refused(root,place,full_player_remote::WhyName(why));
            }else{
                // Unpublish before queuing reset, then wait a whole original
                // native input update to consume neutral and return. All input
                // callbacks after this publication see the closed baseline.
                AcquireSRWLockExclusive(&frameLock);
                if(remote.active&&remote.lease==lease){
                    remoteSnapshot.baseline=remoteSnapshot.placed=false;
                    remotePhysics.selectedNeutral={};remotePhysics.inputDrainAcquired=false;remotePhysics.inputResetOverlap=false;
                    remotePhysics.neutral.Queue(nativeNeutralSerial.load());
                    remotePhysics.pendingAt=now;
                }
                ReleaseSRWLockExclusive(&frameLock);
                reason="waiting_completed_native_neutral_before_correction";
            }
        }
    }
    {const bool leased=relocation.active;const uint32_t placed=corrections.counts[unsigned(Why::Moved)];
     if(leased&&!minute.lease){minute.leaseAt=relocation.grantedAt;minute.leaseVerified=relocation.verified;minute.leaseCorrections=placed;}
     if(leased)minute.leaseCause=full_player_remote::RelocationLease::Name(relocation.cause);
     else if(minute.lease)AIMP_INFO("full-player copy: the permission for a far correction (%s) ended after %u ms: %s, %u placements under it, %.2f m from its owner",
        minute.leaseCause,now-minute.leaseAt,relocation.verified!=minute.leaseVerified?"used":"not used",placed-minute.leaseCorrections,error);
     minute.lease=leased;}
    if(measured&&remotePhysics.baseline){minute.off.Add(place.off);minute.behind.Add(place.behind);}
    {const uint32_t dt=(std::min)(uint32_t(now-minute.last),100u);minute.last=now;minute.seenMs+=dt;
     if(remotePhysics.neutral.pending||remotePhysics.verifying)minute.closedMs+=dt;
     if(remotePhysics.owner.speed>3.3f&&remotePhysics.own.speed<2.6f)minute.sprintLostMs+=dt;}
    if(minute.every.Due(now)){
        AcquireSRWLockExclusive(&frameLock);
        const auto m=minute;const uint32_t gone=remoteSnapshot.transitionRetiredSamples,late=remoteSnapshot.transitionExpired,waits=remoteTransitionCount;
        minute.age.Clear();minute.press.Clear();minute.applied=0;minute.lostSlots=0;minute.expired=late;minute.retired=gone;
        ReleaseSRWLockExclusive(&frameLock);
        minute.off.Clear();minute.behind.Clear();minute.seenMs=minute.closedMs=minute.sprintLostMs=0;
        AIMP_INFO("full-player copy, last minute: off its owner's path %.2f m (median), %.2f at most, behind %.1f, %.1f at most; no input for corrections %.1f %%, "
            "its owner sprinted without it for %.1f s | samples used %u, %.0f ms old (95 %%: %.0f, at most %.0f) | presses and releases: %u played, %.0f ms after they were made (at most %.0f), "
            "%u never played (%u too old), %u waiting; slots of lost presses: %s",
            m.off.At(.5f),m.off.top,m.behind.At(.5f),m.behind.top,m.seenMs?m.closedMs*100.f/float(m.seenMs):0.f,m.sprintLostMs/1000.f,
            m.age.n,m.age.At(.5f),m.age.At(.95f),m.age.top,m.applied,m.press.At(.5f),m.press.top,gone-m.retired,late-m.expired,waits,copy_minute::Slots(m.lostSlots).c_str());
    }
    if(corrections.Sum(now)){
        AIMP_INFO("full-player copy: %u placements in the last minute, the longest %.2f m; since the start: %u off the path, %u too far behind, %u owner standing, "
            "%u resting beside it, %u relocations, %u first",corrections.since,corrections.worst,corrections.Of(Why::OffPath),corrections.Of(Why::Behind),
            corrections.Of(Why::Stands),corrections.Of(Why::Rest),corrections.Of(Why::Moved),corrections.Of(Why::First));
        corrections.Summed();}
    if(!flies&&!along&&fresh&&measured&&!diverged&&target.rootValid&&!remotePhysics.failed&&remotePhysics.baseline&&!remotePhysics.verifying&&!remotePhysics.neutral.pending&&!remotePhysics.climbs)
    {
        // A scene that both players are in plays its animation on the own player only (own_player_uses_it): the copy stood where the scene found it
        // while its owner was led on, 3 to 4 m. It goes where its owner goes.
        auto walker=target.input;using Cue=full_player_input::TraversalCue;
        if(Config::Get().copyFollowsScene&&walker.traversal.kind==Cue::World&&FullPlayerTraversalCannotShow(walker.traversal.serial)){walker.traversal.kind=Cue::WorldEnd;++remoteSnapshot.sceneSteps;}
        drive.Grant(body,live.wrapper,lease,root,way,walker);
    }
    AcquireSRWLockExclusive(&frameLock);
    if(remote.active&&remote.lease==lease){
        remoteSnapshot.phase=phase;
        remoteSnapshot.offPath=place.off;remoteSnapshot.ownerSpeed=remotePhysics.owner.speed;remoteSnapshot.copySpeed=remotePhysics.own.speed;remoteSnapshot.behind=place.behind;
        for(unsigned i=0;i<unsigned(Why::Count);++i)remoteSnapshot.why[i]=corrections.counts[i];
        remoteSnapshot.rootValid=remoteSnapshot.physicsValid=measured;
        memcpy(remoteSnapshot.root,root,12);memcpy(remoteSnapshot.physical,physical,12);
        remoteSnapshot.error=error;remoteSnapshot.physicsThread=GetCurrentThreadId();
        remoteSnapshot.relocationsGranted=relocation.granted;remoteSnapshot.relocationsApplied=relocation.applied;
        remoteSnapshot.relocationsVerified=relocation.verified;remoteSnapshot.relocationsRecovered=relocation.recovered;
        remoteSnapshot.relocationsExpired=relocation.expired;remoteSnapshot.relocationJump=relocation.jump;
        remoteSnapshot.relocationCause=relocation.granted?full_player_remote::RelocationLease::Name(relocation.cause):"none";
        remoteSnapshot.placed=remotePhysics.baseline&&!remotePhysics.neutral.pending&&!remotePhysics.verifying&&!remotePhysics.failed&&!diverged;
        remoteSnapshot.baseline=fresh&&remoteSnapshot.placed;
        if(corrected)++remoteSnapshot.corrections;if(verified)++remoteSnapshot.verified;
        if(remotePhysics.failed)remote.restartRequired=true;
        if(remotePhysics.failed)RemoteFailure(reason);else RemoteReason(reason);
    }
    ReleaseSRWLockExclusive(&frameLock);
}
} // namespace aimp
