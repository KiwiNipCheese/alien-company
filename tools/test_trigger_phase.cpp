// The production 52CE20 after-original hook (door_trace.cpp) and the pure queue
// classifier (trigger_phase.h). The EntityManager layouts below mirror what the
// engine itself does around process_triggers: 530820 (immediate trigger) saves
// the current queue and installs a temporary one, 52FD30 (pause menu) switches
// to the pause queue. No game process or retail instruction runs here.
#include "../src/game/door_trace.cpp"
#include "npc_lifecycle_test_stubs.h"
#include <cassert>
#include <cstdio>
namespace {
unsigned weaponPhases=0,equipmentPhases=0,pickupPhases=0,toolPhases=0,hidingPhases=0,alienPhases=0,guardPhases=0,originals=0,freshPhases=0;
unsigned lastMode=99;
void Reset(){weaponPhases=equipmentPhases=pickupPhases=toolPhases=hidingPhases=alienPhases=guardPhases=originals=freshPhases=0;lastMode=99;}
unsigned Deferred(){return weaponPhases+equipmentPhases+pickupPhases+toolPhases+hidingPhases+alienPhases+guardPhases;}
void __fastcall OriginalProcess(void*,void*,unsigned mode){++originals;lastMode=mode;}
alignas(16) unsigned char image[0x134EF48+sizeof(CRITICAL_SECTION)];
// Manager: +0 current queue, +4 pause queue, +8 saved-queue stack object.
alignas(16) uint32_t manager[64],stack[8];
constexpr uint32_t FrameQueue=0x11110000,PauseQueue=0x22220000,TemporaryQueue=0x33330000;
void Layout(uint32_t current,uint32_t saved,bool withStack=true){
    std::memset(manager,0,sizeof(manager));std::memset(stack,0,sizeof(stack));
    manager[0]=current;manager[1]=PauseQueue;
    manager[2]=withStack?static_cast<uint32_t>(reinterpret_cast<uintptr_t>(stack)):0;
    stack[2]=saved;stack[3]=saved?0x44440000:0;
}
}
namespace aimp {
bool DoorChannelHostWantsOpen(uint32_t,unsigned){return false;}
bool DoorChannelMayPredict(uint32_t,unsigned){return false;}
bool DoorChannelAllowsNativeRequest(uint32_t){return false;}
bool DoorChannelCaptureRequest(uint32_t,const entity_path::Path&,bool,uint32_t,bool,bool,bool){assert(false);return false;}
bool AccessNativeInstall(uintptr_t){return true;}
void AccessNativePhase(uintptr_t,void*,unsigned){}
bool DoorChannelPeerRequestActive(uint64_t,uint32_t){assert(false);return false;}
bool DoorChannelWorldApplyActive(uint64_t,uint32_t){assert(false);return false;}
bool FullPlayerCopyContext(FullPlayerNativeContext&,bool){assert(false);return false;}
bool FullPlayerCopyPresentedInput(uintptr_t,full_player_input::Frame&){assert(false);return false;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){assert(false);return {};}
bool PickupNativeInstall(uintptr_t){assert(false);return false;}
void PickupNativePhase(uintptr_t,void*,unsigned){++pickupPhases;}
void AlienLifecycleNativeInstall(){assert(false);}
bool AlienLifecycleNativeAllowFlags(uintptr_t,uintptr_t,uintptr_t,uint32_t,uint32_t){assert(false);return false;}
bool ToolNativeInstall(uintptr_t){assert(false);return false;}
void ToolNativePhase(uintptr_t,void*,unsigned){++toolPhases;}
void PlayerHidingNativeInstall(){assert(false);}
void PlayerHidingNativePhase(uintptr_t,void*,unsigned){++hidingPhases;}
void CopyHiddenPhase(uintptr_t,void*,unsigned){}void CopyWoundPhase(uintptr_t,void*,unsigned){}
void OwnActsPhase(uintptr_t,void*,unsigned){}
void FullPlayerTorchPhase(uintptr_t,void*,unsigned){}
void OwnEquipmentPhase(uintptr_t,void*,unsigned){}
void CopyItemLookPhase(uintptr_t,void*,unsigned){}
void FullPlayerProtectionPhase(uintptr_t,void*,unsigned){}
void FullPlayerTraversalPhase(uintptr_t,void*,unsigned){}
void FullPlayerSourceHiddenPhase(uintptr_t,void*,unsigned){}
void AuthoredAlienTriggerPhase(void*,unsigned,uintptr_t,AuthoredAssignFn,AuthoredAssignFn,AuthoredCallbackFn){++alienPhases;}
void PlayerSwapPhase(uintptr_t,void*,unsigned){} void SessionGuardsTriggerPhase(uintptr_t,void*,unsigned){++guardPhases;}
void FreshCheckpointPhase(uintptr_t,void*,unsigned){++freshPhases;}
unsigned joinArrivalPhases=0;void JoinArrivalHostPhase(uintptr_t){++joinArrivalPhases;}
// Co-op pause (game/pause_native.h): its queued menu open/close runs in the frame AND the pause pass.
unsigned pauseMenuPhases=0;void PauseNativeTriggerPhase(uintptr_t){++pauseMenuPhases;}void RunningScreensPhase(uintptr_t){}void PingPhase(uintptr_t,void*,unsigned){} void NpcEyesPhase(uintptr_t,void*){}void SecondAlienInstall(uintptr_t){}
// Twin item levers run only in the frame pass and only with the twin runtime on.
bool twinActive=true;namespace twin{bool Active(){return twinActive;}}
unsigned itemPhases=0;void TwinItemsPhase(uintptr_t,void*,unsigned){++itemPhases;}
void NpcWeaponRelayTriggerPhase(uintptr_t,void*,unsigned){}
void NpcHearingTriggerPhase(uintptr_t,void*,unsigned){++weaponPhases;}
void NpcVoiceTriggerPhase(uintptr_t,void*,unsigned){}
void StoryTriggersPhase(uintptr_t,void*,unsigned){}
void LiftRidesPhase(uintptr_t,void*,unsigned){}
void SceneRelayPhase(uintptr_t,void*,unsigned){}
void BeatRelayPhase(uintptr_t,void*,unsigned){} void NpcHeldPhase(uintptr_t,void*,unsigned){}
void MovieRelayPhase(uintptr_t,void*,unsigned){}
void RewireRelayPhase(uintptr_t,void*,unsigned){}
void DeviceScreensPhase(uintptr_t,void*,unsigned){}void ContainerDoorsPhase(uintptr_t,void*,unsigned){}void EndingPhase(uintptr_t,void*,unsigned){}void OwnDeathPhase(uintptr_t,void*,unsigned){}void VentAmbushInstall(uintptr_t){}void VentAmbushPhase(uintptr_t,void*,unsigned){}void GiveItemPhase(uintptr_t,void*,unsigned){}void GiveItemPromptUsed(){}void SharedRecordingsPhase(){}
void DeviceInUseInstall(uintptr_t){} void PromptMarkInstall(uintptr_t){}void DeviceInUsePressed(uintptr_t,uintptr_t){}void DeviceInUsePhase(uintptr_t,void*,unsigned){}
void SpectatePhase(uintptr_t,void*,unsigned){}void AfterKillPhase(uintptr_t,void*,unsigned){}void BurningPhase(uintptr_t,void*,unsigned){}void PlayerKeysPhase(uintptr_t,void*,unsigned){}
bool RewireRelayInstall(uintptr_t){return true;}
void ObjectiveMirrorPhase(uintptr_t,void*,unsigned){}
bool LiftRidesLocalUse(uintptr_t,uintptr_t){return false;}
void DeviceLogUse(uintptr_t){}
void FullPlayerEquipmentPhase(uintptr_t,void*,unsigned){++equipmentPhases;}
uint32_t CharacterSpawnGeneration(){return 1;}
bool HookFunction(void*,void*,void**){assert(false);return false;}
void LogWrite(const char*,const char*,...){}
std::string ModuleDir(){assert(false);return {};}
}
int main(){
    using namespace aimp;using trigger_phase::Phase;
    // Pure classifier over the same reader contract the hook uses.
    auto read=[](uintptr_t at,uint32_t* out){return Copy(at,out,4);};
    const auto m=reinterpret_cast<uintptr_t>(manager);
    Layout(FrameQueue,0);assert(trigger_phase::Classify(3,trigger_phase::ReadQueues(m,read))==Phase::Frame);
    Layout(FrameQueue,0,false);assert(trigger_phase::Classify(0,trigger_phase::ReadQueues(m,read))==Phase::Frame);
    Layout(TemporaryQueue,1);auto q=trigger_phase::ReadQueues(m,read);
    assert(q.readable&&q.saved==1&&q.current==TemporaryQueue&&trigger_phase::Classify(4,q)==Phase::Immediate);
    assert(!trigger_phase::RunsDeferredWork(Phase::Immediate));
    // Classification is structural, not by mode number: a nested immediate
    // trigger inside another one, or one reached with an unexpected mode.
    Layout(TemporaryQueue,2);assert(trigger_phase::Classify(3,trigger_phase::ReadQueues(m,read))==Phase::Immediate);
    Layout(PauseQueue,1);assert(trigger_phase::Classify(5,trigger_phase::ReadQueues(m,read))==Phase::Pause);
    assert(trigger_phase::RunsDeferredWork(Phase::Pause));
    Layout(TemporaryQueue,1);assert(trigger_phase::Classify(1,trigger_phase::ReadQueues(m,read))==Phase::Inactive);
    assert(trigger_phase::Classify(2,trigger_phase::ReadQueues(m,read))==Phase::Inactive);
    Layout(TemporaryQueue,65);assert(!trigger_phase::ReadQueues(m,read).readable);
    assert(!trigger_phase::ReadQueues(0x10,read).readable&&trigger_phase::Classify(3,trigger_phase::ReadQueues(0x10,read))==Phase::Unreadable);
    assert(trigger_phase::RunsDeferredWork(Phase::Unreadable)&&trigger_phase::RunsDeferredWork(Phase::Frame));

    // The production hook. 52CE20's after-original enters the CATHODE section.
    base=reinterpret_cast<uintptr_t>(image);
    InitializeCriticalSection(reinterpret_cast<CRITICAL_SECTION*>(base+0x134EF48));
    originalProcess=reinterpret_cast<ProcessFn>(&OriginalProcess);
    // Frame pass (532040): every deferred phase runs once, after the original.
    Layout(FrameQueue,0);Reset();itemPhases=0;ProcessTriggers(manager,nullptr,3);
    assert(originals==1&&lastMode==3&&weaponPhases==1&&equipmentPhases==1&&pickupPhases==1&&
           toolPhases==1&&hidingPhases==1&&alienPhases==1&&guardPhases==1&&freshPhases==1&&itemPhases==1);
    // Twin item levers: never without the twin runtime.
    twinActive=false;Reset();itemPhases=0;ProcessTriggers(manager,nullptr,3);assert(freshPhases==1&&!itemPhases);twinActive=true;
    // 530820: saved queue pushed, temporary queue current, process_triggers(4).
    // Nothing deferred may run: its triggers would die with the temporary queue.
    Layout(TemporaryQueue,1);Reset();itemPhases=0;pauseMenuPhases=0;ProcessTriggers(manager,nullptr,4);
    assert(originals==1&&lastMode==4&&Deferred()==0&&!freshPhases&&!itemPhases&&!pauseMenuPhases);
    // An immediate trigger fired while another one's after-original runs.
    Layout(TemporaryQueue,2);Reset();ProcessTriggers(manager,nullptr,4);assert(originals==1&&Deferred()==0);
    // The work is retained, not dropped: the next frame pass runs it.
    Layout(FrameQueue,0);Reset();ProcessTriggers(manager,nullptr,3);assert(Deferred()==7);
    // Pause menu (52FD30) and the inactive modes keep their previous behaviour:
    // phases are called and apply their own mode 1/2 refusal.
    // The fresh checkpoint serializer (rejoin) runs in the frame's own pass only.
    Layout(PauseQueue,1);Reset();itemPhases=0;pauseMenuPhases=0;ProcessTriggers(manager,nullptr,5);assert(Deferred()==7&&!freshPhases&&!itemPhases&&pauseMenuPhases==1);
    Layout(FrameQueue,0);Reset();ProcessTriggers(manager,nullptr,1);assert(originals==1&&Deferred()==7&&!freshPhases);
    // Unreadable manager layout: unchanged behaviour rather than a silent stop.
    Reset();ProcessTriggers(reinterpret_cast<void*>(0x10),nullptr,3);assert(originals==1&&Deferred()==7&&!freshPhases);
    assert(phaseCounts[static_cast<unsigned>(Phase::Immediate)].load()==2);
    assert(ImmediateTriggerCaller(nullptr)==0);
    std::puts("trigger phase: frame/pause/inactive passes run deferred native phases; immediate-trigger temporary queues never do PASS");
}
