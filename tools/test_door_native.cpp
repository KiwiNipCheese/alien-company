// Exercise the production queue ownership/cancellation code. No game process,
// native factory, door handler or memory mutation is simulated as live evidence.
#include "../src/game/door_trace.cpp"
#include "npc_lifecycle_test_stubs.h"
#include <cassert>
#include <cstdio>
#include <map>
namespace aimp {
bool DoorChannelHostWantsOpen(uint32_t,unsigned){return false;}
bool DoorChannelMayPredict(uint32_t,unsigned){return false;}
bool DoorChannelAllowsNativeRequest(uint32_t){assert(false);return false;}
bool DoorChannelCaptureRequest(uint32_t,const entity_path::Path&,bool,uint32_t,bool,bool,bool){assert(false);return false;}
bool AccessNativeInstall(uintptr_t){return true;}
void AccessNativePhase(uintptr_t,void*,unsigned){}
bool DoorChannelPeerRequestActive(uint64_t,uint32_t){assert(false);return false;}
bool DoorChannelWorldApplyActive(uint64_t,uint32_t){assert(false);return false;}
bool FullPlayerCopyContext(FullPlayerNativeContext&,bool){assert(false);return false;}
bool FullPlayerCopyPresentedInput(uintptr_t,full_player_input::Frame&){assert(false);return false;}
FullPlayerRemoteSnapshot FullPlayerRemoteGetSnapshot(){assert(false);return {};}
bool PickupNativeInstall(uintptr_t){assert(false);return false;}
void PickupNativePhase(uintptr_t,void*,unsigned){assert(false);}
// Unavailable integration boundaries: this fixture exercises only the door
// queue/path policy and must fail if it attempts native installation or work.
void AlienLifecycleNativeInstall(){assert(false);}
bool AlienLifecycleNativeAllowFlags(uintptr_t,uintptr_t,uintptr_t,uint32_t,uint32_t){assert(false);return false;}
bool ToolNativeInstall(uintptr_t){assert(false);return false;}
void ToolNativePhase(uintptr_t,void*,unsigned){assert(false);}
void PlayerHidingNativeInstall(){assert(false);}
void PlayerHidingNativePhase(uintptr_t,void*,unsigned){assert(false);}
void CopyHiddenPhase(uintptr_t,void*,unsigned){assert(false);}void CopyWoundPhase(uintptr_t,void*,unsigned){assert(false);}
void OwnActsPhase(uintptr_t,void*,unsigned){assert(false);}
void FullPlayerTorchPhase(uintptr_t,void*,unsigned){assert(false);}
void OwnEquipmentPhase(uintptr_t,void*,unsigned){assert(false);}
void CopyItemLookPhase(uintptr_t,void*,unsigned){assert(false);}
void FullPlayerProtectionPhase(uintptr_t,void*,unsigned){assert(false);}
void FullPlayerTraversalPhase(uintptr_t,void*,unsigned){assert(false);}
void FullPlayerSourceHiddenPhase(uintptr_t,void*,unsigned){assert(false);}
void AuthoredAlienTriggerPhase(void*,unsigned,uintptr_t,AuthoredAssignFn,AuthoredAssignFn,AuthoredCallbackFn){assert(false);}
void PlayerSwapPhase(uintptr_t,void*,unsigned){} void SessionGuardsTriggerPhase(uintptr_t,void*,unsigned){assert(false);}
void FreshCheckpointPhase(uintptr_t,void*,unsigned){assert(false);}
void JoinArrivalHostPhase(uintptr_t){assert(false);}
void TwinItemsPhase(uintptr_t,void*,unsigned){assert(false);}
namespace twin{bool Active(){return false;}}
void NpcWeaponRelayTriggerPhase(uintptr_t,void*,unsigned){assert(false);}
void PauseNativeTriggerPhase(uintptr_t){assert(false);}void RunningScreensPhase(uintptr_t){}void PingPhase(uintptr_t,void*,unsigned){} void NpcEyesPhase(uintptr_t,void*){}void SecondAlienInstall(uintptr_t){}
void NpcHearingTriggerPhase(uintptr_t,void*,unsigned){assert(false);}
void NpcVoiceTriggerPhase(uintptr_t,void*,unsigned){assert(false);}
void StoryTriggersPhase(uintptr_t,void*,unsigned){assert(false);}
void LiftRidesPhase(uintptr_t,void*,unsigned){assert(false);}
void SceneRelayPhase(uintptr_t,void*,unsigned){assert(false);}
void BeatRelayPhase(uintptr_t,void*,unsigned){assert(false);} void NpcHeldPhase(uintptr_t,void*,unsigned){assert(false);}
void MovieRelayPhase(uintptr_t,void*,unsigned){assert(false);}
void RewireRelayPhase(uintptr_t,void*,unsigned){assert(false);}
void DeviceScreensPhase(uintptr_t,void*,unsigned){}void ContainerDoorsPhase(uintptr_t,void*,unsigned){assert(false);}void EndingPhase(uintptr_t,void*,unsigned){assert(false);}void OwnDeathPhase(uintptr_t,void*,unsigned){assert(false);}void VentAmbushInstall(uintptr_t){}void VentAmbushPhase(uintptr_t,void*,unsigned){assert(false);}void GiveItemPhase(uintptr_t,void*,unsigned){}void GiveItemPromptUsed(){}void SharedRecordingsPhase(){}
void DeviceInUseInstall(uintptr_t){} void PromptMarkInstall(uintptr_t){}void DeviceInUsePressed(uintptr_t,uintptr_t){}void DeviceInUsePhase(uintptr_t,void*,unsigned){assert(false);}
void SpectatePhase(uintptr_t,void*,unsigned){assert(false);}void AfterKillPhase(uintptr_t,void*,unsigned){}void BurningPhase(uintptr_t,void*,unsigned){}void PlayerKeysPhase(uintptr_t,void*,unsigned){}
bool RewireRelayInstall(uintptr_t){return true;}
void ObjectiveMirrorPhase(uintptr_t,void*,unsigned){assert(false);}
bool LiftRidesLocalUse(uintptr_t,uintptr_t){return false;}
void DeviceLogUse(uintptr_t){}
void FullPlayerEquipmentPhase(uintptr_t,void*,unsigned){assert(false);}
uint32_t CharacterSpawnGeneration(){assert(false);return 0;}
bool HookFunction(void*,void*,void**){assert(false);return false;}
void LogWrite(const char*,const char*,...){}
std::string ModuleDir(){assert(false);return {};}
}
int main(){
    using namespace aimp;
    // An iris and the friend in its way (door_hold.h): irises 52 and 88.
    {const float door[]={45.f,18.f,0.f};const auto at=[&](float x,float y,float z){const float p[]={45.f+x,18.f+y,z};return door_hold::InWay(door,p);};
     assert(at(3.02f,0,0)&&at(0,0,-3.16f)&&at(2.f,2.f,2.f)&&!at(3.5f,0,0)&&!at(2.6f,0,2.6f)&&!at(0,3.5f,0)&&!at(NAN,0,0));
     using door_hold::Step;
     for(const uint32_t t:{1000u,0xffffff80u}){door_hold::Hold h;
        assert(door_hold::Tick(h,false,t)==Step::Close&&door_hold::Tick(h,true,t)==Step::Begin);
        for(uint32_t i=1;i<9000;i+=16)assert(door_hold::Tick(h,true,t+i)==Step::Keep);          // as long as it stands there
        assert(door_hold::Tick(h,false,t+9100)==Step::Keep&&door_hold::Tick(h,true,t+9300)==Step::Keep&&door_hold::Tick(h,false,t+9700)==Step::Keep);
        assert(door_hold::Tick(h,false,t+9802)==Step::End&&door_hold::Tick(h,false,t+9818)==Step::Close&&!h.since);
        assert(door_hold::Tick(h,true,t+20000)==Step::Begin);}}
    // Full UI path must map to an approved sibling Door; same leaf elsewhere
    // and proximity/auto-close paths confer no native use provenance.
    entity_path::Path door,icon;bool found=false;
    for(const auto& candidate:door_catalog::Paths())if(candidate.ids[candidate.count-1]==0x11C160BD){door=candidate;found=true;break;}
    assert(found);icon=door;icon.ids[icon.count-1]=0x4A4F83D5;icon.ids[icon.count++]=0x447656CD;
    entity_path::Path mapped;assert(door_use_source::DoorForIcon(icon,mapped)&&mapped.ids==door.ids&&mapped.count==door.count);
    icon.ids[1]^=1;assert(!door_use_source::DoorForIcon(icon,mapped));icon.ids[1]^=1;
    icon.ids[icon.count-1]^=1;assert(!door_use_source::DoorForIcon(icon,mapped));
    std::map<uintptr_t,uint32_t> words={{0x1024,1},{0x100C,0x2000},{0x2024,2},{0x200C,0x3000},{0x3024,1},{0x300C,0}};
    auto read=[&](uintptr_t at,uint32_t* out){auto i=words.find(at);if(i==words.end())return false;*out=i->second;return true;};
    assert(door_use_source::DescendsFrom(0x1000,0x3000,read));
    assert(!door_use_source::DescendsFrom(0x1000,0x4000,read));
    words[0x200C]=0x1000;assert(!door_use_source::DescendsFrom(0x1000,0x3000,read));
    words[0x200C]=0x3000;words[0x2024]=0;assert(!door_use_source::DescendsFrom(0x1000,0x3000,read));
    uiSourceReferences.store(1);assert(!DoorNativeReferencesIdle()&&!DoorCancelPending());
    assert(retireUiSources.load());uiSourceReferences.store(0);assert(DoorNativeReferencesIdle());
    // A native phase has claimed a queued command, then Session stops. Retire
    // pending intent immediately while retaining the in-flight drain barrier.
    openAttempt.pending=true;applying=true;
    assert(!DoorCancelPending());assert(!openAttempt.pending);
    assert(!std::strcmp(openAttempt.report.state,"cancel_pending_native_completion"));
    assert(!DoorCancelPending());
    applying=false;assert(DoorCancelPending());
    // If validation failed before dispatch, no later phase can replay that
    // retired request. An unclaimed queued request also cancels immediately.
    assert(!openAttempt.pending);
    openAttempt.pending=true;assert(DoorCancelPending());
    assert(!openAttempt.pending&&!std::strcmp(openAttempt.report.state,"cancelled"));
    // A new load cannot report a previous allocation's cached flags as fresh
    // completion. It still reports the retired identity for exact cleanup.
    openAttempt.generation=7;openAttempt.allocation=0x1234;openAttempt.path=door;
    openAttempt.report.entity=0x5678;openAttempt.report.current=0x20;openAttempt.pending=true;
    const auto stale=DoorOpenRead(8);
    assert(!stale.bindingValid&&!stale.current&&!stale.pending&&!stale.applying);
    assert(stale.generation==7&&stale.allocation==0x1234&&stale.entity==0x5678);
    assert(stale.path.ids==door.ids&&stale.path.count==door.count);
    assert(stale.referencesIdle&&!stale.referencesFailed&&!std::strcmp(stale.state,"level_changed"));
    std::puts("door native queue: queued intent retired during in-flight phase, drain barrier and ordinary cancellation PASS");
}
