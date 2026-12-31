#include "net/multiplayer_replay.h"
#include "net/player_channel.h"
#include "net/npc_position_channel.h"
#include "net/alien_channel.h"
#include "net/hiding_channel.h"
#include "net/hiding_kill_channel.h"
#include "net/load_channel.h"
#include "net/door_channel.h"
#include "net/world_channel_replay.h"
#include "game/checkpoint_identity.h"
#include "game/checkpoint_control.h"
#include "game/character_spawn.h"
#include "game/authored_alien.h"
#include "game/full_player_copy.h"
#include "game/full_player_retirement.h"
#include "game/full_player_catalog_lifetime.h"
#include "game/full_player_thrown.h"
#include "game/full_player_explosion.h"
#include "game/npc_paired_native.h"
#include "game/npc_replica_native.h"
#include "game/npc_lifecycle_native.h"
#include "game/npc_bootstrap_diagnostics.h"
#include "game/player_hiding_native.h"
#include "core/config.h"
#include "core/log.h"
#include <windows.h>
#include <fstream>
#include <sstream>
#include <cstring>

namespace aimp {namespace {
enum class Pending {None,Record,Replay,Reload};
struct State {
    MultiplayerReplaySnapshot snapshot;
    Pending pending=Pending::None;bool faults=false,ownsPlayer=false,ownsNpc=false,ownsAlien=false,ownsHiding=false,ownsHidingKill=false;
    bool ownsDoor=false,ownsWorld=false,cleanupResultRetained=false;
    bool releaseForRoomPlacement=false;
    uint32_t cleanupStarted=0;std::string cleanupResult="stopped";
    load_wire::Identity identity;
    FullPlayerCatalogLoadReservation catalogReservation{};bool catalogReserved=false,catalogCommitted=false;
} combined;
bool Active(){const auto& s=combined.snapshot;return s.pending||s.recording||s.preparing||s.replaying||s.cleaning||s.sourceAdmission||s.reloading||s.loadReady;}
std::string ReceiptPath(){return ModuleDir()+"\\aimp-agent\\multiplayer-recording.identity";}
bool StoreIdentity(){
    const auto& s=combined.snapshot;load_wire::Message message;
    message.clientNonce=s.process;message.generation=s.sourceGeneration;message.identity=combined.identity;
    uint8_t bytes[4+load_wire::Bytes]{};load_wire::Put(bytes,s.sourceStartMs,4);
    if(!load_wire::Encode(message,bytes+4,load_wire::Bytes))return false;
    std::ofstream out(ReceiptPath(),std::ios::binary|std::ios::trunc);out.write(reinterpret_cast<const char*>(bytes),sizeof(bytes));out.close();return bool(out);
}
bool ReadIdentity(uint32_t sourceStart,const load_wire::Identity& current){
    uint8_t bytes[4+load_wire::Bytes];std::ifstream in(ReceiptPath(),std::ios::binary);load_wire::Message message;
    if(!in.read(reinterpret_cast<char*>(bytes),sizeof(bytes))||in.peek()!=std::char_traits<char>::eof()||
       !load_wire::Decode(bytes+4,load_wire::Bytes,message)||message.kind!=load_wire::Kind::Hello||
       message.clientNonce!=GetCurrentProcessId()||load_wire::Get(bytes,4)!=sourceStart||!(message.identity==current))return false;
    const auto generation=CharacterSpawnGeneration();
    if(!message.generation||(message.generation!=generation&&
       (message.generation==UINT32_MAX||message.generation+1!=generation)))return false;
    combined.snapshot.sourceGeneration=message.generation;return true;
}
void StopOwned(const char* result){
    auto& s=combined.snapshot;
    // Retain the exact completed cleanup receipt across idempotent stop calls.
    if(s.cleaning||combined.cleanupResultRetained)return;
    CheckpointReplayAbandonLoad();
    if(combined.catalogReserved&&!combined.catalogCommitted)FullPlayerCatalogLifetimeCancelLoad(combined.catalogReservation);
    const bool owned=combined.ownsNpc||combined.ownsPlayer||combined.ownsAlien||combined.ownsHiding||combined.ownsHidingKill||combined.ownsDoor||combined.ownsWorld||NpcPositionReplayBootstrapActive();
    // NPC paired/request ownership may still refer to the exact remote player.
    // Revoke it before retiring that player's input. FullPlayerRemoteClear
    // revokes ingress immediately, but its native context destroy waits for
    // actual paired and movement ownership to retire in the native phases.
    if(combined.ownsWorld){WorldChannelReplayStop();combined.ownsWorld=false;}
    if(combined.ownsDoor){DoorChannelReplayStop();combined.ownsDoor=false;}
    if(combined.ownsHidingKill){HidingKillChannelReplayStop();combined.ownsHidingKill=false;}
    if(combined.ownsHiding){HidingChannelReplayStop();combined.ownsHiding=false;}
    if(combined.ownsAlien){AlienChannelReplayStop();combined.ownsAlien=false;}
    if(combined.ownsNpc||NpcPositionReplayBootstrapActive()){NpcPositionReplayStop();combined.ownsNpc=false;}
    if(combined.ownsPlayer){PlayerChannelReplayStop();combined.ownsPlayer=false;}
    s.restartRequired=FullPlayerRemoteGetSnapshot().restartRequired;
    s.cleaning=owned;combined.cleanupStarted=GetTickCount();combined.cleanupResult=result;
    s.state=owned?"waiting_native_owner_cleanup":result;
}
void Fail(const char* reason,const char* component="coordinator",const char* detail=nullptr){
    auto& failure=combined.snapshot.firstFailure;
    if(!failure.retained){
        const auto& s=combined.snapshot;
        failure.retained=true;failure.recording=s.recording||combined.pending==Pending::Record||s.sourceAdmission;
        failure.atMs=GetTickCount();failure.process=s.process;failure.generation=s.generation;failure.sourceStartMs=s.sourceStartMs;
        // Copy before Stop calls can retire/reset their component snapshots.
        failure.reason=detail&&*detail?detail:reason;failure.component=component;
    }
    if(combined.snapshot.recording||combined.pending==Pending::Record){
        const auto& s=combined.snapshot;
        if(s.alienSpawnQueued)AuthoredAlienCancelRecording(s.process,s.generation,s.sourceStartMs);
        if(WorldChannelReplayRead().recording)WorldChannelRecordStop();
        if(DoorChannelReplayRead().recording)DoorChannelRecordStop();
        if(HidingKillChannelReplayRead().recording)HidingKillChannelRecordStop();
        if(HidingChannelReplayRead().recording)HidingChannelRecordStop();
        if(PlayerChannelReplayRead().recording)PlayerChannelRecordStop();
        if(NpcPositionReplayRead().recording)NpcPositionRecordStop();
        // Before commit the source may still be a naturally running action.
        // Cancel its reservation without clearing or synthesizing that history.
        if(AlienChannelRecordAdmissionActive())AlienChannelRecordCancel();
        else if(AlienChannelReplayRead().recording)AlienChannelRecordStop();
        // Failed source closure is not a successful seal. Keep its cause even
        // though no receiver owners need asynchronous cleanup in this branch.
        combined.cleanupResult=failure.reason;combined.cleanupResultRetained=true;
    }
    else StopOwned(failure.reason.c_str());
    auto& s=combined.snapshot;s.pending=s.recording=s.preparing=s.replaying=s.reloading=s.loadReady=false;s.sourceAdmission=AlienChannelRecordAdmissionActive();s.failed=true;
    if(!s.cleaning){s.state=reason;combined.cleanupResultRetained=true;}combined.pending=Pending::None;
}
const char* Preflight(bool idle,bool network){
    const auto& cfg=Config::Get();
    if(network||cfg.mode!="off"||cfg.multiplayerAlpha||cfg.lobbyEnabled)return "combined_trial_requires_offline_mode";
    if(!idle)return "combined_trial_native_owners_busy";
    const auto npcNative=NpcReplicaNativeRead();
    if(!npcNative.available||!npcNative.headingAvailable||!npcNative.movingHeadingAvailable)return "combined_trial_native_heading_unavailable";
    // First installation may suspend native threads while hooks are placed.
    // Complete it before choosing the shared 250ms recording start window.
    if(!FullPlayerCopyInstall())return "combined_trial_native_player_consumer_unavailable";
    const auto player=PlayerChannelReplayRead();const auto npc=NpcPositionReplayRead();
    const auto alien=AlienChannelReplayRead();
    const auto hiding=HidingChannelReplayRead();
    const auto kill=HidingKillChannelReplayRead();
    const auto door=DoorChannelReplayRead();const auto world=WorldChannelReplayRead();
    if(player.recording||player.prepared||player.replaying||npc.recording||npc.prepared||npc.replaying||
       alien.recording||alien.prepared||alien.replaying||hiding.recording||hiding.prepared||hiding.replaying||kill.recording||kill.prepared||kill.replaying||
       door.recording||door.prepared||door.replaying||world.recording||world.prepared||world.replaying)return "combined_trial_component_busy";
    const auto native=FullPlayerRemoteGetSnapshot();
    if(native.active||native.constructionAttempted||native.restartRequired||CharacterSpawnGetSnapshot().requestedId)return "combined_trial_requires_unused_player_contexts";
    if(LoadChannelRead().replayActive||DoorChannelRead().replayActive)return "combined_trial_other_replay_active";
    const auto checkpoint=CheckpointRead();
    if(!checkpoint.valid||checkpoint.busy||checkpoint.pending||!checkpoint.catalogReady||checkpoint.currentSlot!=1)return "combined_trial_requires_ready_CHSV01";
    const auto scope=NpcPositionChannelRead();
    if(!scope.enabled||!scope.scopeReady||scope.peers||!scope.localActors||scope.localActors>8||
       (combined.pending!=Pending::Reload&&scope.localActors!=8))return "combined_trial_requires_eight_bound_npcs";
    return nullptr;
}
}
const char* MultiplayerRecordStart(bool spawnAuthoredAlien){
    if(Active()||NpcPositionReplayBootstrapActive())return "combined_trial_busy";
    combined={};combined.pending=Pending::Record;combined.snapshot.pending=true;
    combined.snapshot.spawnAuthoredAlien=spawnAuthoredAlien;
    combined.snapshot.state="pending_record_admission";return "queued";
}
const char* MultiplayerRecordStop(){
    auto& s=combined.snapshot;
    if(combined.pending==Pending::Record||s.sourceAdmission){
        AlienChannelRecordCancel();combined.pending=Pending::None;s.pending=false;s.sourceAdmission=AlienChannelRecordAdmissionActive();
        if(s.sourceAdmission){s.failed=true;s.state="record_source_cancel_identity_changed";return "source_cancel_failed";}
        s.state="record_cancelled_before_start";return "stopped";
    }
    if(!s.recording)return "not_recording";
    if(s.alienSpawnQueued){
        const auto spawn=AuthoredAlienRecordingRead(s.process,s.generation,s.sourceStartMs);
        s.alienSpawnObserved=s.alienSpawnObserved||(spawn.matching&&spawn.observed);s.alienSpawnState=spawn.state;
        // Revoke only our observation/request lease before closing files. The
        // native call and cancellation share an execution fence; no late spawn
        // can occur after the source journal was sealed. Existing actions run on.
        AuthoredAlienCancelRecording(s.process,s.generation,s.sourceStartMs);
    }
    const auto world=WorldChannelRecordStop();const auto door=DoorChannelRecordStop();
    const auto kill=HidingKillChannelRecordStop();const auto hiding=HidingChannelRecordStop();PlayerChannelRecordStop();const auto npc=NpcPositionRecordStop();const auto alien=AlienChannelRecordStop();s.recording=false;
    if((s.spawnAuthoredAlien&&!s.alienSpawnObserved)||PlayerChannelReplayRead().failed||std::strcmp(npc,"recorded")||std::strcmp(alien,"recorded")||std::strcmp(hiding,"recorded")||std::strcmp(kill,"recorded")||std::strcmp(door,"recorded")||std::strcmp(world,"recorded")||!CheckpointReplaySealSource(s.sourceStartMs)||!StoreIdentity()){
        Fail("combined_recording_incomplete");s.firstFailure.recording=true;return "recording_failed";
    }
    s.state="recorded_shared_source_clock";return "recorded";
}
const char* MultiplayerReplayStart(bool faults){
    if(Active()&&!combined.snapshot.loadReady)return "combined_trial_busy";
    if(combined.snapshot.loadReady&&(!NpcPositionReplayBootstrapIdle()||combined.snapshot.failed))return "combined_trial_busy";
    combined={};combined.pending=Pending::Replay;combined.faults=faults;
    combined.snapshot.pending=true;combined.snapshot.state="pending_replay_admission";return "queued";
}
const char* MultiplayerReplayLoadCheckpoint(bool releaseForRoomPlacement){
    if(Active()||NpcPositionReplayBootstrapActive())return "combined_trial_busy";
    combined={};combined.pending=Pending::Reload;combined.snapshot.pending=true;
    combined.releaseForRoomPlacement=releaseForRoomPlacement;
    combined.snapshot.state="pending_recorded_checkpoint_load";return "queued";
}
const char* MultiplayerReplayStop(){
    auto& s=combined.snapshot;
    if(s.recording||combined.pending==Pending::Record||s.sourceAdmission)return MultiplayerRecordStop();
    combined.pending=Pending::None;s.pending=false;
    StopOwned(FullPlayerRemoteGetSnapshot().constructionAttempted?"stopped_restart_required":"stopped_before_native_construction");
    s.preparing=s.replaying=s.reloading=s.loadReady=false;return s.cleaning?"stopping_native_cleanup":"stopped";
}
void MultiplayerReplayLocalTick(bool nativeOwnersIdle,bool networkActive){
    auto& s=combined.snapshot;const auto now=GetTickCount();
    if(s.cleaning){
        const auto npc=NpcReplicaNativeRead();const auto native=FullPlayerRemoteGetSnapshot();
        const auto retirement=FullPlayerRetirementRead();
        const auto spawn=CharacterSpawnGetSnapshot();
        s.restartRequired=native.restartRequired;s.elapsedMs=now-s.startedMs;
        if(!npc.activeOwners&&!npc.ownedRequests&&!NpcPairedNativeBusy()&&NpcLifecycleNativeQuiescent()&&!NpcPositionReplayBootstrapActive()&&NpcReplicaBootstrapScriptsIdle()&&AlienChannelRetireReady()&&HidingChannelRetireReady()&&HidingKillChannelRetireReady()&&DoorChannelReplayRetireReady()&&WorldChannelReplayRetireReady()&&
           !native.active&&!native.cleanupDeferredForPaired&&!native.cleanupDeferredForNpc&&!native.cleanupDeferredForEquipment&&!native.cleanupDeferredForWorld&&
           (!spawn.requestedId||native.nativeDestroyDispatched)&&(!retirement.active||retirement.failed)){
            combined.cleanupResultRetained=true;s.cleaning=false;s.state=s.cleanupTimedOut?"cleanup_completed_after_timeout_restart_required":combined.cleanupResult.c_str();return;
        }
        if(now-combined.cleanupStarted>15000){
            // Keep ownership retained and block another trial. Never force
            // destroy or restore through a still-paired/replacement actor.
            s.failed=s.cleanupTimedOut=true;s.state="native_cleanup_timeout_restart_required";
        }
        return;
    }
    if(NpcPositionReplayBootstrapFailed()){Fail("combined_npc_load_admission_failed");return;}
    if(s.reloading){
        s.elapsedMs=now-s.startedMs;const auto generation=CharacterSpawnGeneration();
        if(networkActive||Config::Get().mode!="off"||Config::Get().multiplayerAlpha||Config::Get().lobbyEnabled||
           s.process!=GetCurrentProcessId()||(generation!=s.sourceGeneration&&generation!=s.sourceGeneration+1)){
            Fail("combined_recorded_load_identity_changed");return;
        }
        if(generation==s.sourceGeneration+1&&CheckpointWorldReady(generation)&&
           NpcPositionReplayBootstrapWorldReady()&&NpcPositionReplayBootstrapIdle()){
            if(!CheckpointReplayLoadFinish(s.sourceStartMs,generation)){Fail("combined_recorded_checkpoint_native_read_unproved");return;}
            if(combined.catalogReserved&&!FullPlayerCatalogLifetimeFinishLoad(combined.catalogReservation)){
                s.state="waiting_recorded_load_catalog_native_readback";
                if(s.elapsedMs>65000)Fail("combined_recorded_catalog_load_timeout");return;
            }
            s.generation=generation;
            if(combined.releaseForRoomPlacement){
                // The explicit local encounter scenario needs its authored
                // moving anchor. Finish the same catalog transaction first,
                // then retire provisional gates and deferred script references.
                // This completes load ownership; it does not claim held NPC
                // admission or extend the production bootstrap lease.
                if(!NpcPositionReplayBootstrapCancel()||!NpcReplicaBootstrapScriptsIdle()){
                    Fail("combined_room_load_gate_retirement_failed");return;
                }
                s.reloading=s.loadReady=false;s.roomPlacementReady=true;
                s.state="recordings_reloaded_for_room_placement";return;
            }
            s.reloading=false;s.loadReady=true;s.state="recordings_reloaded_native_owners_held";return;
        }
        if(s.elapsedMs>65000)Fail("combined_recorded_load_timeout");
        return;
    }
    if(s.loadReady){
        // The held interval is still owned even between mailbox commands.
        // A peer, replacement process or another load cannot inherit it.
        if(networkActive||Config::Get().mode!="off"||Config::Get().multiplayerAlpha||Config::Get().lobbyEnabled||
           s.process!=GetCurrentProcessId()||s.generation!=CharacterSpawnGeneration())
            Fail("combined_recorded_load_identity_changed");
        return;
    }
    if(combined.pending!=Pending::None){
        const auto reason=Preflight(nativeOwnersIdle,networkActive);if(reason){Fail(reason);return;}
        const auto identity=combined.pending==Pending::Record?CheckpointIdentityRead(combined.identity,true):CheckpointReplayIdentityRead(combined.identity);
        if(std::strcmp(identity,"verified")){Fail(identity);return;}
        if(combined.pending==Pending::Record){
            s.sourceAdmission=true;s.state="waiting_native_alien_source_admission";
            const auto admission=AlienChannelRecordPrepare(s.spawnAuthoredAlien);
            if(!std::strcmp(admission,"pending"))return;
            if(std::strcmp(admission,"ready")){Fail(admission);return;}
            // Installation and native quiescence precede this clock. The
            // exact Alien hold survives all seven RecordStartAt calls.
            s.process=GetCurrentProcessId();s.generation=CharacterSpawnGeneration();s.startedMs=GetTickCount();
            s.sourceStartMs=s.startedMs;s.sourceGeneration=s.generation;
            if(!CheckpointReplayBindSource(s.sourceStartMs,s.generation)){Fail("combined_recorded_checkpoint_source_bind_failed");return;}
            auto result=NpcPositionRecordStartAt(s.sourceStartMs);
            if(std::strcmp(result,"recording")){Fail(result);return;}
            result=PlayerChannelRecordStartAt(s.sourceStartMs);
            if(std::strcmp(result,"recording_native_input")){
                Fail(result);return;
            }
            result=AlienChannelRecordStartAt(s.sourceStartMs);
            if(std::strcmp(result,"recording")){
                Fail(result);return;
            }
            result=HidingChannelRecordStartAt(s.sourceStartMs);
            if(std::strcmp(result,"recording")){
                Fail(result);return;
            }
            result=HidingKillChannelRecordStartAt(s.sourceStartMs);
            if(std::strcmp(result,"recording")){
                Fail(result);return;
            }
            result=DoorChannelRecordStartAt(s.sourceStartMs);
            if(std::strcmp(result,"recording")){Fail(result);return;}
            result=WorldChannelRecordStartAt(s.sourceStartMs);
            if(std::strcmp(result,"recording")){Fail(result);return;}
            if(!AlienChannelRecordCommit()){Fail("combined_record_native_source_commit_refused");return;}
            s.sourceAdmission=false;s.recording=true;s.state="recording_shared_source_clock";
            if(s.spawnAuthoredAlien){
                if(!AlienChannelRecordingSpawnReady(s.process,s.generation,s.sourceStartMs)){
                    Fail("combined_record_initial_alien_absence_missing");return;
                }
                const auto queued=AuthoredAlienRequestRecording(s.process,s.generation,s.sourceStartMs);
                s.alienSpawnState=queued;
                if(std::strcmp(queued,"authored_spawn_queued")){Fail(queued);return;}
                s.alienSpawnQueued=true;
            }
        }else{
            s.process=GetCurrentProcessId();s.generation=CharacterSpawnGeneration();s.startedMs=GetTickCount();
            uint32_t playerStart=0,npcStart=0,alienStart=0,hidingStart=0,killStart=0,doorStart=0,worldStart=0;
            if(!PlayerChannelRecordingSource(playerStart)){Fail("combined_player_recording_invalid");return;}
            if(!NpcPositionRecordingSource(npcStart)){Fail("combined_npc_recording_invalid");return;}
            if(!AlienChannelRecordingSource(alienStart)){Fail("combined_alien_recording_invalid");return;}
            if(!HidingChannelRecordingSource(hidingStart)){Fail("combined_hiding_recording_invalid");return;}
            if(!HidingKillChannelRecordingSource(killStart)){Fail("combined_hiding_kill_recording_invalid");return;}
            if(!DoorChannelRecordingSource(doorStart)){Fail("combined_door_recording_invalid");return;}
            if(!WorldChannelRecordingSource(worldStart)){Fail("combined_world_recording_invalid");return;}
            if(playerStart!=npcStart||playerStart!=alienStart||playerStart!=hidingStart||playerStart!=killStart||playerStart!=doorStart||playerStart!=worldStart){
                Fail("combined_recordings_source_clock_mismatch");return;}
            if(!ReadIdentity(playerStart,combined.identity)){Fail("combined_recordings_identity_mismatch");return;}
            s.sourceStartMs=playerStart;
            if(combined.pending==Pending::Reload){
                if(s.sourceGeneration!=s.generation||s.generation==UINT32_MAX||
                   !NpcPositionReplayPrimeLoad(s.sourceStartMs,s.generation+1)){
                    Fail("combined_npc_preload_prime_refused");return;
                }
                const auto retired=FullPlayerRetirementRead();
                if(retired.consumedSerial){
                    NpcReplicaBootstrapKey key;uintptr_t own=0,shared=0;
                    if(!retired.ready||retired.active||retired.failed||retired.consumedSerial!=retired.receipt.serial||
                       retired.receipt.owner.generation!=s.generation||!NpcPositionReplayBootstrapKeyRead(key)||
                       key.generation!=s.generation+1||!FullPlayerEquipmentRetiredCatalog(retired.consumedSerial,own,shared)){
                        Fail("combined_cross_load_retired_catalog_identity_unproved");return;
                    }
                    combined.catalogReservation={retired.consumedSerial,key.host,key.hostNonce,key.clientNonce,key.sequence,s.generation,s.generation+1,own,shared};
                    if(!FullPlayerCatalogLifetimePrepareLoad(combined.catalogReservation)){
                        Fail("combined_cross_load_catalog_reservation_refused");return;
                    }
                    combined.catalogReserved=true;
                    if(!FullPlayerCatalogLifetimeCommitLoad(combined.catalogReservation)){
                        Fail("combined_cross_load_catalog_commit_refused");return;
                    }
                    combined.catalogCommitted=true;
                }
                // Same provisional per-actor gates as the production network
                // load path, before any new-generation native actor decisions.
                if(!CheckpointReplayLoadArm(s.sourceStartMs,s.generation,s.generation+1)){Fail("combined_recorded_checkpoint_load_arm_failed");return;}
                const auto result=CheckpointLoadSlot(1);
                if(std::strcmp(result,"native_load_requested")){
                    if(std::strcmp(result,"native_loader_fault_restart_required"))CheckpointReplayCancelBeforeDispatch();
                    Fail(result);return;}
                s.reloading=true;s.state="loading_recorded_checkpoint_with_native_gates";
                s.pending=false;combined.pending=Pending::None;return;
            }
            // Validate all NPC fixture/rig/path coverage before consuming the
            // process's one-shot full native player backing stores.
            if(!CheckpointReplayLoadReady(s.sourceStartMs,s.generation)){Fail("combined_recorded_checkpoint_reload_required");return;}
            combined.ownsNpc=true;
            auto result=NpcPositionReplayPrepare(combined.faults);
            if(std::strcmp(result,"prepared")){Fail(result);return;}
            combined.ownsAlien=true;
            result=AlienChannelReplayPrepare(combined.faults);
            if(std::strcmp(result,"prepared")){Fail(result);return;}
            combined.ownsPlayer=true;
            result=PlayerChannelReplayPrepare(combined.faults);
            if(std::strcmp(result,"prepared_native_baseline_pending")){
                Fail(result);return;
            }
            s.preparing=true;s.state="waiting_native_player_and_equipment_baseline";
        }
        s.pending=false;combined.pending=Pending::None;return;
    }
    if(!Active())return;
    s.elapsedMs=now-s.startedMs;
    if(networkActive||Config::Get().mode!="off"||Config::Get().multiplayerAlpha||Config::Get().lobbyEnabled){Fail("combined_trial_network_admission_changed");return;}
    if(s.process!=GetCurrentProcessId()||s.generation!=CharacterSpawnGeneration()){Fail("combined_trial_process_or_generation_changed");return;}
    const auto player=PlayerChannelReplayRead();const auto npc=NpcPositionReplayRead();const auto alien=AlienChannelReplayRead();
    const auto hiding=HidingChannelReplayRead();
    const auto kill=HidingKillChannelReplayRead();
    const auto door=DoorChannelReplayRead();const auto world=WorldChannelReplayRead();
    const auto thrown=FullPlayerThrownRead();const auto explosion=FullPlayerExplosionRead();
    if(player.failed){Fail("combined_component_failed","player",player.reason.c_str());return;}
    if(npc.failed){Fail("combined_component_failed","npc",npc.reason.c_str());return;}
    if(alien.failed){Fail("combined_component_failed","alien",alien.reason.c_str());return;}
    if(hiding.failed){Fail("combined_component_failed","hiding",hiding.reason);return;}
    if(kill.failed){Fail("combined_component_failed","hidingKill",kill.reason);return;}
    if(door.failed){Fail("combined_component_failed","door",door.reason);return;}
    if(world.failed){Fail("combined_component_failed","world",world.reason);return;}
    if(s.replaying&&NpcPositionReplayBootstrapActive()){
        // Transfer only after all eight real adapters have adopted their exact
        // gates. Pending adoption remains held under the original finite lease.
        NpcPositionReplayBootstrapCommit();
        if(NpcPositionReplayBootstrapFailed()){Fail("combined_npc_load_transfer_failed");return;}
    }
    if(thrown.failed){Fail(thrown.reason);return;}
    if(explosion.failed){Fail(explosion.reason);return;}
    if(s.recording){
        if(!player.recording||!npc.recording||!alien.recording||!hiding.recording||!kill.recording||!door.recording||!world.recording){Fail("combined_recorder_stopped_early");return;}
        if(s.alienSpawnQueued){
            const auto spawn=AuthoredAlienRecordingRead(s.process,s.generation,s.sourceStartMs);s.alienSpawnState=spawn.state;
            s.alienSpawnObserved=s.alienSpawnObserved||(spawn.matching&&spawn.observed);
            if(!spawn.matching||spawn.failed){Fail(spawn.matching?spawn.state:"combined_authored_spawn_lease_changed");return;}
        }
        if(player.terminalRecorded){
            // The final actual HP0 freezes the player stream. Seal all streams
            // together only after their original native action endings have
            // entered the source journals, within the receiver death lease.
            if(now-player.terminalRecordedAt>=4500){Fail("combined_terminal_source_cleanup_timeout");return;}
            PlayerHidingState stance;
            if(NpcPositionSourceActionsEnded()&&AlienChannelSourceActionsEnded()&&HidingKillChannelSourceRetired()&&WorldChannelSourceRetired()&&
               PlayerHidingNativeSourceCurrent(stance)&&stance.phase==PlayerHidingPhase::Outside){
                MultiplayerRecordStop();return;
            }
            s.state="recording_terminal_native_drain";return;
        }
        if(s.elapsedMs>=110000)MultiplayerRecordStop();return;
    }
    if(s.preparing){
        if(s.elapsedMs>15000){Fail("combined_native_baseline_timeout");return;}
        if(!player.baselineReady||!alien.lifecycleReady)return;
        if(!combined.ownsDoor){
            combined.ownsDoor=true;
            const auto result=DoorChannelReplayPrepare();
            if(!std::strcmp(result,"awaiting_player_baseline")){combined.ownsDoor=false;return;}
            if(std::strcmp(result,"prepared")){Fail(result);return;}
        }
        if(!combined.ownsWorld){
            combined.ownsWorld=true;
            const auto result=WorldChannelReplayPrepare();
            if(!std::strcmp(result,"world_replay_dependencies_pending")){combined.ownsWorld=false;return;}
            if(std::strcmp(result,"prepared")){Fail(result);return;}
        }
        if(!DoorChannelReplayRead().baselineReady||!WorldChannelReplayRead().baselineReady){s.state="waiting_native_world_baseline";return;}
        if(!combined.ownsHiding){
            combined.ownsHiding=true;
            const auto result=HidingChannelReplayPrepare();
            if(std::strcmp(result,"prepared")){Fail(result);return;}
            s.state="waiting_native_hiding_baseline";return;
        }
        if(!hiding.baselineReady)return;
        if(!combined.ownsHidingKill){
            combined.ownsHidingKill=true;
            const auto result=HidingKillChannelReplayPrepare();
            if(std::strcmp(result,"prepared")){Fail(result);return;}
        }
        const auto sharedStart=GetTickCount();
        if(std::strcmp(PlayerChannelReplayRunAt(sharedStart),"replaying")||
           std::strcmp(NpcPositionReplayRunAt(sharedStart),"replaying")||
           std::strcmp(AlienChannelReplayRunAt(sharedStart),"replaying")||
           std::strcmp(HidingChannelReplayRunAt(sharedStart),"replaying")||
           std::strcmp(HidingKillChannelReplayRunAt(sharedStart),"replaying")||
           std::strcmp(DoorChannelReplayRunAt(sharedStart),"replaying")||
           std::strcmp(WorldChannelReplayRunAt(sharedStart),"replaying")){Fail("combined_timeline_start_failed");return;}
        s.startedMs=sharedStart;s.elapsedMs=0;s.preparing=false;s.replaying=true;s.state="replaying_shared_source_timeline";return;
    }
    s.playerFinished=player.finished;s.npcFinished=!npc.replaying&&!npc.prepared;
    s.alienFinished=alien.finished;s.hidingFinished=hiding.finished;s.hidingKillFinished=kill.finished;
    s.doorFinished=door.finished;s.worldFinished=world.finished;
    if(s.playerFinished&&s.npcFinished&&s.alienFinished&&s.hidingFinished&&s.hidingKillFinished&&s.doorFinished&&s.worldFinished){
        StopOwned("complete_native_trial_requires_evidence_review");s.replaying=false;return;
    }
    if(s.elapsedMs>125000)Fail("combined_replay_bounded_timeout");
}
MultiplayerReplaySnapshot MultiplayerReplayRead(){return combined.snapshot;}
std::string MultiplayerReplayJson(){
    const auto& s=combined.snapshot;std::ostringstream out;
    const auto door=DoorChannelReplayRead();
    const auto thrown=FullPlayerThrownRead();const auto explosion=FullPlayerExplosionRead();
    out<<"{\"state\":\""<<s.state<<"\",\"pending\":"<<(s.pending?"true":"false")<<",\"recording\":"<<(s.recording?"true":"false")
       <<",\"preparing\":"<<(s.preparing?"true":"false")<<",\"replaying\":"<<(s.replaying?"true":"false")<<",\"failed\":"<<(s.failed?"true":"false")
       <<",\"sourceAdmission\":"<<(s.sourceAdmission?"true":"false")
       <<",\"reloading\":"<<(s.reloading?"true":"false")<<",\"loadReady\":"<<(s.loadReady?"true":"false")<<",\"npcBootstrapActive\":"<<(NpcPositionReplayBootstrapActive()?"true":"false")
       <<",\"roomPlacementReady\":"<<(s.roomPlacementReady?"true":"false")
       <<",\"recordedCheckpoint\":"<<CheckpointReplayJson()
       <<",\"npcBootstrapHeld\":"<<(NpcPositionReplayBootstrapIdle()?"true":"false")
       <<",\"npcBootstrap\":"<<NpcBootstrapDiagnostics(NpcReplicaBootstrapRead())
       <<",\"spawnAuthoredAlien\":"<<(s.spawnAuthoredAlien?"true":"false")
       <<",\"alienSpawnQueued\":"<<(s.alienSpawnQueued?"true":"false")<<",\"alienSpawnObserved\":"<<(s.alienSpawnObserved?"true":"false")
       <<",\"alienSpawnState\":\""<<s.alienSpawnState<<"\""
       <<",\"pid\":"<<s.process<<",\"generation\":"<<s.generation<<",\"sourceGeneration\":"<<s.sourceGeneration<<",\"sourceStartMs\":"<<s.sourceStartMs
       <<",\"startedMs\":"<<s.startedMs<<",\"elapsedMs\":"<<s.elapsedMs<<",\"playerFinished\":"<<(s.playerFinished?"true":"false")
       <<",\"npcFinished\":"<<(s.npcFinished?"true":"false")<<",\"restartRequired\":"<<(s.restartRequired?"true":"false")
       <<",\"alienFinished\":"<<(s.alienFinished?"true":"false")<<",\"hidingFinished\":"<<(s.hidingFinished?"true":"false")
       <<",\"hidingKillFinished\":"<<(s.hidingKillFinished?"true":"false")
       <<",\"doorFinished\":"<<(s.doorFinished?"true":"false")<<",\"worldFinished\":"<<(s.worldFinished?"true":"false")
       <<",\"cleaning\":"<<(s.cleaning?"true":"false")<<",\"cleanupTimedOut\":"<<(s.cleanupTimedOut?"true":"false")
       <<",\"cleanupResult\":\""<<combined.cleanupResult<<"\""
       <<",\"firstFailure\":{\"retained\":"<<(s.firstFailure.retained?"true":"false")
       <<",\"reason\":\""<<s.firstFailure.reason<<"\",\"component\":\""<<s.firstFailure.component<<"\""
       <<",\"atMs\":"<<s.firstFailure.atMs<<",\"recording\":"<<(s.firstFailure.recording?"true":"false")
       <<",\"process\":"<<s.firstFailure.process<<",\"generation\":"<<s.firstFailure.generation
       <<",\"sourceStartMs\":"<<s.firstFailure.sourceStartMs<<"}"
       <<",\"throws\":{\"available\":"<<(thrown.available?"true":"false")<<",\"failed\":"<<(thrown.failed?"true":"false")
       <<",\"active\":"<<thrown.active<<",\"created\":"<<thrown.created<<",\"retired\":"<<thrown.retired<<",\"state\":\""<<thrown.reason<<"\"}"
       <<",\"explosions\":{\"installed\":"<<(explosion.installed?"true":"false")<<",\"failed\":"<<(explosion.failed?"true":"false")
       <<",\"active\":"<<explosion.active<<",\"collected\":"<<explosion.collected<<",\"attributed\":"<<explosion.attributed
       <<",\"excluded\":"<<explosion.excluded<<",\"retired\":"<<explosion.retired<<",\"state\":\""<<explosion.reason<<"\"}"
       <<",\"doors\":{\"recording\":"<<(door.recording?"true":"false")<<",\"prepared\":"<<(door.prepared?"true":"false")
       <<",\"replaying\":"<<(door.replaying?"true":"false")<<",\"baselineReady\":"<<(door.baselineReady?"true":"false")
       <<",\"finished\":"<<(door.finished?"true":"false")<<",\"failed\":"<<(door.failed?"true":"false")
       <<",\"sourceStartMs\":"<<door.sourceStartMs<<",\"startedMs\":"<<door.startedMs<<",\"durationMs\":"<<door.durationMs
       <<",\"paths\":"<<door.paths<<",\"rows\":"<<door.rows<<",\"applied\":"<<door.applied<<",\"coalesced\":"<<door.coalesced
       <<",\"observedChanges\":"<<door.observedChanges<<",\"nativeQueued\":"<<door.nativeQueued<<",\"state\":\""<<door.reason<<"\",\"nativeReceipts\":"<<door.nativeReceipts<<"}"
       <<",\"world\":"<<WorldChannelReplayJson()
       <<",\"alien\":"<<AlienChannelJson()<<",\"hiding\":"<<HidingChannelJson()<<",\"hidingKill\":"<<HidingKillChannelJson()<<",\"nativeBehaviorValidated\":false,\"twoPcValidated\":false}";return out.str();
}
}
